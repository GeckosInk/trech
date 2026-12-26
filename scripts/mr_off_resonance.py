"""Off-resonance for the brain MRI driver: the field error a head causes in a uniform magnet, how it
enters the samples, and how a reconstruction accounts for it (numpy only).

A proton precesses at a frequency set by the field where it sits. The driver's other comparisons give
every voxel the scanner's nominal field. Real tissue magnetises slightly in the field and disturbs it,
mostly where it meets air, and fat protons precess about 3.5 ppm slower than water's. A voxel that is
f Hz off resonance adds the phase exp(-2 pi i f t) to every sample taken at time t after excitation:

    s(t) = sum_j rho_j exp(-2 pi i f_j t) exp(-2 pi i k(t) . r_j).

Nothing here is fitted: `susceptibility_field_ppm` derives f from the object's own tissues, and the
reconstruction reads f from a measured field map, never from the object.

Direct sums cost (samples x voxels). `FrequencySegments` splits the extra phase into a few Fourier
transforms (multifrequency interpolation: Man, Pauly and Macovski 1997), and because its frequencies are
evenly spaced, E^H E stays a small set of convolutions (Fessler et al. 2005).
"""
from __future__ import annotations

from typing import Callable

import numpy as np

from mr_nufft import RadialNufft


def susceptibility_field_ppm(chi_ppm: np.ndarray) -> np.ndarray:
    """Relative field change (ppm) along the last axis, the magnet's, for a susceptibility map (ppm).

    First-order magnetostatics with the Lorentz-sphere correction, in Fourier space:
    dB/B0 = (1/3 - kz^2 / k^2) chi(k) (Salomir et al. 2003; Marques and Bowtell 2005). The map is
    taken relative to its corner voxel (the surrounding air) and padded to twice its size, so the
    object is surrounded by that medium and not by copies of itself."""
    n = chi_ppm.shape
    padded = np.zeros(tuple(2 * s for s in n))
    padded[tuple(slice(0, s) for s in n)] = chi_ppm - chi_ppm.flat[0]
    k = np.meshgrid(*(np.fft.fftfreq(2 * s) for s in n), indexing="ij", sparse=True)
    k2 = sum(axis ** 2 for axis in k)
    k2.flat[0] = 1.0
    kernel = 1.0 / 3.0 - k[-1] ** 2 / k2
    kernel.flat[0] = 0.0
    return np.fft.ifftn(np.fft.fftn(padded) * kernel).real[tuple(slice(0, s) for s in n)]


def shim(field: np.ndarray, weight: np.ndarray, axis_mm: np.ndarray) -> np.ndarray:
    """The field left after the scanner sets its centre frequency and its three linear shims: the
    constant and gradients that fit the signal-weighted field best are removed everywhere."""
    grids = np.meshgrid(*([axis_mm] * field.ndim), indexing="ij", sparse=True)
    terms = [np.ones((1,) * field.ndim), *grids]
    flat = [np.broadcast_to(term, field.shape) for term in terms]
    normal = np.array([[float(np.sum(weight * a * b)) for b in flat] for a in flat])
    right = np.array([float(np.sum(weight * a * field)) for a in flat])
    return field - sum(c * term for c, term in zip(np.linalg.solve(normal, right), terms))


class FrequencySegments:
    """exp(-2 pi i f t) = sum_l exp(-2 pi i f_l tau) c_l(f), tau = t - tc, for every readout time t and
    every f between two bounds, to `tolerance`.

    The f_l are evenly spaced and c_l(f) is the least-squares combination over the readout times, so
    the error is the smallest these frequencies allow. The fewest segments are used that keep the
    worst error, measured between tabulated frequencies, below the tolerance and every |c_l| below
    `LARGEST`: frequencies confined to the band need large opposing weights at its edges, which would
    amplify the Fourier transforms' own errors, so up to two may lie beyond each edge."""

    LARGEST = 10.0

    def __init__(self, times_s: np.ndarray, low_hz: float, high_hz: float, tolerance: float = 1e-6):
        times = np.asarray(times_s, dtype=float)
        if times.ndim != 1 or times.size < 1 or not np.all(np.isfinite([low_hz, high_hz])) or high_hz < low_hz:
            raise ValueError("off-resonance needs readout times and a finite frequency band")
        self.centre_s = 0.5 * float(times.min() + times.max())
        tau = times - self.centre_s
        span = float(np.ptp(tau))
        middle, band = 0.5 * (low_hz + high_hz), high_hz - low_hz
        wave = lambda hz: np.exp(-2j * np.pi * np.outer(tau, hz))  # noqa: E731
        probes = np.linspace(low_hz, high_hz, 257)
        wanted = wave(probes)

        def fits(count: int, beyond: int) -> bool:
            self.step_hz = band / (count - 1 - 2 * beyond) if count > 1 else 0.0
            self.frequencies_hz = middle + self.step_hz * (np.arange(count) - 0.5 * (count - 1))
            self.basis = wave(self.frequencies_hz)
            self.solve = np.linalg.pinv(self.basis, rcond=1e-10)
            c = self.solve @ wanted
            return bool(np.abs(self.basis @ c - wanted).max() <= 0.5 * tolerance and np.abs(c).max() <= self.LARGEST)

        if not any(fits(count, beyond) for count in range(1, 257) for beyond in range(3)
                   if count == 1 and beyond == 0 or count > 2 * beyond + 1):
            raise ValueError("off-resonance band too wide for this readout")
        basis, solve = self.basis, self.solve
        # c_l(f) is tabulated and interpolated linearly: at spacing h that is off by (pi h span)^2 / 8.
        nodes = int(np.ceil(band * np.pi * span / np.sqrt(4.0 * tolerance))) + 3
        self.table_hz = np.linspace(low_hz, high_hz, nodes) if band > 0 else middle + 1e-6 * np.array([-1.0, 0.0, 1.0])
        self.table = solve @ wave(self.table_hz)             # [segment, tabulated frequency]
        between = np.unique(np.linspace(0, nodes - 2, 257).round().astype(int))
        halfway = 0.5 * (self.table[:, between] + self.table[:, between + 1])
        self.max_error = float(np.abs(basis @ halfway - wave(0.5 * (self.table_hz[between] + self.table_hz[between + 1]))).max())
        self.modulation = basis.T                       # [segment, readout time]
        self.tau = tau

    @property
    def count(self) -> int:
        return int(self.frequencies_hz.size)

    def weights(self, field_hz: np.ndarray, segment: int) -> np.ndarray:
        """c_l(f) exp(-2 pi i f tc) for every voxel: what multiplies the image before transform l."""
        values = self.table[segment]
        return ((np.interp(field_hz, self.table_hz, values.real) + 1j * np.interp(field_hz, self.table_hz, values.imag))
                * np.exp(-2j * np.pi * field_hz * self.centre_s))


def encode_off_resonance(encode: Callable[[np.ndarray], np.ndarray], rho: np.ndarray, field_hz: np.ndarray,
                         times_s: np.ndarray, readout_axis: int = -1, tolerance: float = 1e-6) -> np.ndarray:
    """Samples of an object whose voxel j precesses f_j Hz off resonance. `encode` maps an image to its
    on-resonance samples; `times_s` are the readout times along `readout_axis` of those samples."""
    lit = field_hz[rho != 0]
    if lit.size == 0:
        return encode(rho.astype(complex))
    low, high = float(lit.min()), float(lit.max())
    segments = FrequencySegments(times_s, low, high, tolerance)
    inside = np.clip(field_hz, low, high)               # voxels without signal need no accuracy
    total = 0.0
    for index in range(segments.count):
        part = encode(rho * segments.weights(inside, index))
        shape = [1] * part.ndim
        shape[readout_axis] = -1
        total = total + part * segments.modulation[index].reshape(shape)
    return total


class StackEncoder:
    """On-resonance samples of an [x, y, z] image along an aligned stack (the same in-plane shots on
    every Cartesian partition), and the adjoint. One Fourier sum along z and one 2D non-uniform FFT per
    partition give the same sums as a 3D transform of all samples at a fraction of its cost."""

    def __init__(self, k_per_m: np.ndarray, axis_mm: np.ndarray, partitions: int):
        self.shots = k_per_m.shape[0] // partitions
        self.plane = k_per_m[:self.shots, :, :2]
        stacked = k_per_m[..., :2].reshape(partitions, self.shots, -1, 2)
        if np.abs(stacked - self.plane).max() > 1e-9:
            raise ValueError("an aligned stack needs the same shots on every partition")
        self.partitions = partitions
        self.along_z = np.exp(-2j * np.pi * np.outer(k_per_m[::self.shots, 0, 2], axis_mm * 1e-3))
        self.nufft = RadialNufft(self.plane, axis_mm, (0, 1))

    def forward(self, image: np.ndarray) -> np.ndarray:
        planes = np.tensordot(image, self.along_z, axes=(2, 1))                 # [x, y, partition]
        return np.concatenate([self.nufft.forward(planes[..., q]) for q in range(self.partitions)])

    def slices(self, samples: np.ndarray) -> np.ndarray:
        """The adjoint along kz only: [z, shot, readout time]."""
        return np.tensordot(self.along_z.conj(), samples.reshape(self.partitions, self.shots, -1), axes=(0, 0))

    def in_plane(self, slices: np.ndarray) -> np.ndarray:
        """The in-plane adjoint of every slice, as an [x, y, z] image."""
        return np.stack([self.nufft.adjoint(one) for one in slices], axis=-1)

    def adjoint(self, samples: np.ndarray) -> np.ndarray:
        return self.in_plane(self.slices(samples))


class StackModel:
    """The encoding E of an aligned stack for an image on the scanner grid with a known off-resonance map.

    The partitions sample kz fully, so a Fourier transform along kz separates the volume into n slices
    with nothing shared: E^H E is n times one 2D operator per slice. In-plane it is

        sum over segments l, m of  conj(d_l) T_(l-m) d_m,  d_l = c_l(f) exp(-2 pi i f tc),

    where T_p is the convolution with the kernel sum_s exp(2 pi i (k_s . x + p step tau_s)), because the
    segment frequencies are evenly spaced. Each T_p is applied exactly on a grid of twice the size."""

    def __init__(self, k_per_m: np.ndarray, axis_mm: np.ndarray, times_s: np.ndarray, field_hz: np.ndarray,
                 tolerance: float = 1e-4):
        n = axis_mm.size
        self.n = n
        self.encoder = StackEncoder(k_per_m, axis_mm, n)
        self.segments = FrequencySegments(times_s, float(field_hz.min()), float(field_hz.max()), tolerance)
        self.weights = [self.segments.weights(field_hz, l) for l in range(self.segments.count)]
        plane, lags = self.encoder.plane, np.arange(-(n - 1), n)
        lag_nufft = RadialNufft(plane, lags * (axis_mm[1] - axis_mm[0]), (0, 1))
        self.kernels = []                               # spectra of T_p for p = 0 .. count - 1
        for p in range(self.segments.count):
            phase = np.exp(2j * np.pi * p * self.segments.step_hz * self.segments.tau)
            circulant = np.zeros((2 * n, 2 * n), dtype=complex)
            circulant[np.ix_(lags % (2 * n), lags % (2 * n))] = lag_nufft.adjoint(np.broadcast_to(phase, plane.shape[:-1]))
            self.kernels.append(np.fft.fft2(circulant)[:, :, None])

    def adjoint(self, samples: np.ndarray) -> np.ndarray:
        """E^H y. With density-weighted samples this is conjugate-phase reconstruction."""
        slices = self.encoder.slices(samples)
        image = np.zeros((self.n,) * 3, dtype=complex)
        for l, weight in enumerate(self.weights):
            image += weight.conj() * self.encoder.in_plane(slices * self.segments.modulation[l].conj())
        return image

    def normal(self, image: np.ndarray) -> np.ndarray:
        """E^H E x."""
        pad = (2 * self.n, 2 * self.n)
        spectra = [np.fft.fft2(weight * image, s=pad, axes=(0, 1)) for weight in self.weights]
        out = np.zeros_like(image, dtype=complex)
        for l, weight in enumerate(self.weights):
            mixed = 0.0
            for m, spectrum in enumerate(spectra):
                kernel = self.kernels[l - m] if l >= m else self.kernels[m - l].conj()
                mixed = mixed + kernel * spectrum
            out += weight.conj() * np.fft.ifft2(mixed, axes=(0, 1))[:self.n, :self.n]
        return self.n * out


def field_map(first: np.ndarray, second: np.ndarray, echo_step_s: float, smoothing_voxels: float = 0.0,
              floor: float = 0.01) -> np.ndarray:
    """Off-resonance (Hz) from two complex images whose echoes are `echo_step_s` apart: the phase each
    voxel gained in between. Frequencies beyond +-1 / (2 echo_step_s) would wrap.

    The phase is averaged with a Gaussian of `smoothing_voxels` standard deviation, as conj(first) *
    second, so bright voxels count more and no phase wraps in the average. Where there is no signal
    the phase is noise; adding `floor` of the largest squared magnitude along the mean phase pulls
    those voxels to the mean frequency."""
    product = np.conj(first) * second
    if smoothing_voxels > 0:
        for axis in range(product.ndim):
            shape = [1] * product.ndim
            shape[axis] = -1
            size = product.shape[axis]
            # Zero-padded to twice the size: the far edge does not leak in.
            falloff = np.exp(-2.0 * (np.pi * smoothing_voxels * np.fft.fftfreq(2 * size)) ** 2).reshape(shape)
            product = np.take(np.fft.ifft(np.fft.fft(product, 2 * size, axis) * falloff, axis=axis), range(size), axis)
    mean = np.exp(1j * np.angle(product.sum()))
    return -np.angle(product + floor * np.abs(product).max() * mean) / (2.0 * np.pi * echo_step_s)
