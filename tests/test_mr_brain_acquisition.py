#!/usr/bin/env python3
"""The brain MRI driver's spin-warp acquisition encodes space through its gradients.

scripts/run_magnetic_resonance_brain.py acquires k-space as explicit voxel sums under a readout
gradient and stepped phase-encode gradients, then reconstructs with an inverse FFT on the grid
the protocol implies. These checks need only numpy (no Geant4 run):

- the protocol's gradients and dwell give the requested FOV (gamma_bar Gx dwell FOV = 1);
- a point source reconstructs on its own pixel, in 2D and 3D, at any position;
- with no decay or noise, an object on the scanner grid acquires exactly its 2D FFT;
- gradients 3% weak shrink the reconstructed geometry by 3%;
- block_mean and scanner_axis put each scanner pixel at the centre of its oversampled cells;
- 2D and 3D radial spokes are direct voxel sums, their density-compensated adjoints register an
  off-centre point, and each comparison archive replays its reconstruction exactly;
- the Toeplitz embedding applies E^H E exactly (2D and 3D), and the conjugate-gradient
  reconstruction stops by the discrepancy principle and beats the density-compensated adjoint;
- 3D radial and Cartesian samples carry the same receiver noise (one receiver, one bandwidth),
  and the comparison's within-sphere Cartesian reference keeps exactly the ball the spokes cover;
- a stack of stars puts the 2D spokes on the Cartesian kz partitions, its samples are the direct
  voxel sums, its adjoint registers an off-centre point, its within-cylinder Cartesian reference
  keeps exactly the cylinder it covers, and its comparison archive replays both reconstructions;
- a golden rotation turns each partition of a stack by the golden angle and nothing else, and
  helps an undersampled stack of stars but not one at the Nyquist rate;
- spiral interleaves start at the centre, keep the Nyquist spacing between arms and between
  samples, stay within the gradient and slew limits, weight every sample by its k-space area, and
  image like the stack of stars with a fraction of its excitations;
- the gridded non-uniform FFT (mr_nufft) matches the direct sums to 1e-6 of the largest value
  on off-grid samples (2D and 3D, odd and even grids), its adjoint is the exact adjoint, and the
  comparisons record that check and reconstruct the same images as the direct sums;
- off resonance (mr_off_resonance): a magnetised sphere disturbs the field as magnetostatics says,
  disturbed samples equal explicit voxel sums, the slice-by-slice model equals a dense matrix, a
  uniform offset moves a Cartesian image by whole pixels and blurs a spiral until it is modelled, a
  measured field map needs smoothing, and near an air cavity spirals lose more than spokes.
"""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import mr_nufft  # noqa: E402
import mr_off_resonance as off  # noqa: E402
import run_magnetic_resonance_brain as mr  # noqa: E402

QUIET = dict(mr.PROTOCOL, noise_fraction=0.0, readout_decay_ms=1e12)


def arrays_truth(path):
    with np.load(path) as arrays:
        return arrays["phantom"].ravel()


class AcquisitionTests(unittest.TestCase):
    def test_fov_from_gradients(self):
        enc = mr.encoding(240, 180.0)
        fov = 1.0 / (mr.GAMMA_BAR_HZ_PER_T * enc["gx_t_per_m"] * enc["dwell_s"])
        self.assertAlmostEqual(fov * 1e3, 180.0, places=9)
        fov_pe = 1.0 / (mr.GAMMA_BAR_HZ_PER_T * enc["phase_step_t_per_m"] * enc["tau_s"])
        self.assertAlmostEqual(fov_pe * 1e3, 180.0, places=9)
        # A realistic clinical readout gradient (mT/m) for 62.5 kHz over 180 mm.
        self.assertTrue(5.0 < enc["gx_t_per_m"] * 1e3 < 15.0)

    def test_point_source_lands_on_its_pixel(self):
        n, fov = 32, 64.0
        for (iy, ix) in ((16, 16), (3, 27), (30, 1)):
            rho = np.zeros((n, n))
            rho[iy, ix] = 1.0
            recon = mr.reconstruct(mr.acquire(rho, fov, n, QUIET))
            self.assertEqual(np.unravel_index(recon.argmax(), recon.shape), (iy, ix))
        rho3 = np.zeros((16, 16, 16))
        rho3[4, 11, 7] = 1.0
        recon3 = mr.reconstruct(mr.acquire(rho3, 32.0, 16, QUIET))
        self.assertEqual(np.unravel_index(recon3.argmax(), recon3.shape), (4, 11, 7))

    def test_on_grid_object_acquires_its_fft(self):
        n = 24
        rng = np.random.default_rng(3)
        rho = rng.random((n, n))
        k = mr.acquire(rho, 48.0, n, QUIET)
        # Scanner pixel j sits at (j - n/2) * fov/n and k index p at (p - n/2) / fov.
        reference = np.fft.fftshift(np.fft.fft2(np.fft.ifftshift(rho)))
        self.assertLess(np.abs(k - reference).max(), 1e-9 * np.abs(reference).max())

    def test_miscalibrated_gradients_rescale_geometry(self):
        n, fov, over = 120, 180.0, 2
        axis = mr.scanner_axis(n, fov)
        fine = mr.build_phantom(n, fov, axis=mr.scanner_axis(n, fov, over))
        rho = (fine != mr.LAB["air"]).astype(float)
        level = 0.5
        nominal = mr.head_semi_axes(mr.reconstruct(mr.acquire(rho, fov, n, QUIET)), axis, level)
        weak = mr.head_semi_axes(
            mr.reconstruct(mr.acquire(rho, fov, n, QUIET, gradient_scale=0.97)), axis, level)
        for a, truth in (("x", 72.0), ("y", 88.0)):
            self.assertLess(abs(nominal[a] - truth), 0.5 * fov / n)
            # Weak gradients reach less k-space per sample: the object reconstructs smaller.
            self.assertAlmostEqual(weak[a] / nominal[a], 0.97, delta=0.004)

    def test_grids_are_centred(self):
        axis = mr.scanner_axis(8, 16.0)
        self.assertEqual(list(axis), [-8.0, -6.0, -4.0, -2.0, 0.0, 2.0, 4.0, 6.0])
        fine = mr.scanner_axis(8, 16.0, 4)
        np.testing.assert_allclose(fine.reshape(8, 4).mean(axis=1), axis)
        block = mr.block_mean(np.arange(16.0).reshape(4, 4), 2)
        np.testing.assert_allclose(block, [[2.5, 4.5], [10.5, 12.5]])

    def test_radial_spokes_match_direct_voxel_sums(self):
        n, fov = 16, 48.0
        axis = mr.scanner_axis(n, fov)
        kxy, weights, times, gradient = mr.radial_encoding(n, fov, QUIET)
        centre = n // 2
        self.assertAlmostEqual(mr.GAMMA_BAR_HZ_PER_T * gradient / QUIET["readout_bandwidth_hz"]
                               * fov * 1e-3, 1.0)
        np.testing.assert_array_equal(kxy[:, centre], 0.0)
        self.assertGreater(weights[centre], 0)
        self.assertLess(weights[centre], weights[centre + 1])
        self.assertGreater(abs(kxy[1, 0, 0] * kxy[1, 0, 1]), 0)
        rho = np.arange(n * n, dtype=float).reshape(n, n) / (n * n)
        kx, ky = kxy[1, 3]
        expected = np.sum(rho * np.exp(-2j * np.pi * 1e-3 * (kx * axis[None, :] + ky * axis[:, None])))
        for method, atol in (("direct", 1e-12), ("nufft", 1e-6 * rho.sum())):
            signal = mr.acquire_radial(rho, axis, kxy, times, QUIET, method=method)
            np.testing.assert_allclose(signal[1, 3], expected, atol=atol)
            np.testing.assert_allclose(signal[:, centre], rho.sum(), atol=atol)

    def test_radial_adjoint_registers_asymmetric_point_and_empty_image(self):
        n, fov = 24, 64.0
        axis = mr.scanner_axis(n, fov)
        kxy, weights, times, _ = mr.radial_encoding(n, fov, QUIET)
        rho = np.zeros((n, n))
        rho[5, 17] = 1.0
        signal = mr.acquire_radial(rho, axis, kxy, times, QUIET)
        recon = mr.reconstruct_radial(signal, kxy, weights, axis)
        self.assertEqual(np.unravel_index(recon.argmax(), recon.shape), (5, 17))
        np.testing.assert_array_equal(mr.reconstruct_radial(signal * 0, kxy, weights, axis), 0.0)

    def test_radial_protocol_refuses_invalid_grid(self):
        with self.assertRaisesRegex(ValueError, "even integer"):
            mr.radial_encoding(17, 180.)
        with self.assertRaisesRegex(ValueError, "before excitation"):
            mr.radial_encoding(628, 180.)

    def test_radial_comparison_archives_samples_and_phantom(self):
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        with tempfile.TemporaryDirectory() as output:
            path = Path(output) / "radial.npz"
            comparison = mr.radial_comparison(64, 180.0, proton, 1.0, path)
            self.assertEqual(comparison["role"], "validation")
            self.assertGreater(comparison["recon_phantom_corr"], .90)
            with np.load(path) as arrays:
                self.assertEqual(arrays["reconstruction"].shape, (64, 64))
                self.assertEqual(arrays["samples"].shape, arrays["kxy_per_m"].shape[:-1])
                method = str(arrays["encoding_method"])
                self.assertEqual(method, "nufft")
                actual = mr.reconstruct_radial(arrays["samples"], arrays["kxy_per_m"],
                                                arrays["radial_weights"], arrays["axis_mm"], method)
                np.testing.assert_array_equal(arrays["reconstruction"], actual)
                iterative, _ = mr.reconstruct_radial_iterative(
                    arrays["samples"], arrays["kxy_per_m"], arrays["axis_mm"],
                    mr.radial_noise_sigma(arrays["samples"]), method=method)
                np.testing.assert_array_equal(arrays["iterative_reconstruction"], iterative)
            solve = comparison["iterative"]
            self.assertEqual(solve["stopped_by"], "discrepancy")
            self.assertGreater(solve["phantom_corr"], comparison["recon_phantom_corr"] + 0.03)
            check = comparison["encoding"]["check"]
            self.assertEqual(comparison["encoding"]["method"], "nufft")
            self.assertLess(max(check["encode_max_relative_error"], check["adjoint_max_relative_error"]), 1e-6)

    def test_toeplitz_embedding_applies_the_normal_operator_exactly(self):
        rng = np.random.default_rng(11)
        for dims, n in ((2, 8), (3, 6)):
            fov = 30.0
            axis = mr.scanner_axis(n, fov)
            k = rng.normal(scale=40.0, size=(5, 7, dims))          # arbitrary non-uniform samples
            x = rng.normal(size=(n,) * dims) + 1j * rng.normal(size=(n,) * dims)
            e = [mr.encoding_matrix(k[..., d].ravel(), axis) for d in range(dims)]
            if dims == 2:     # [y, x] image
                forward = np.einsum("sy,sx,yx->s", e[1], e[0], x)
            else:             # [x, y, z] image
                forward = np.einsum("sx,sy,sz,xyz->s", e[0], e[1], e[2], x)
            want = mr.radial_normal_adjoint(forward.reshape(k.shape[:-1]), k, axis, "direct")
            padded = np.zeros((2 * n,) * dims, dtype=complex)
            padded[(slice(0, n),) * dims] = x
            for method, tolerance in (("direct", 1e-9), ("nufft", 1e-6)):
                spectrum = mr.radial_toeplitz_kernel(k, axis, method)
                got = np.fft.ifftn(spectrum * np.fft.fftn(padded))[(slice(0, n),) * dims]
                np.testing.assert_allclose(got, want, atol=tolerance * np.abs(want).max())

    def test_iterative_reconstruction_stops_on_noise_and_beats_the_adjoint(self):
        n, fov = 32, 180.0
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        kxy, weights, times, _ = mr.radial_encoding(n, fov)
        over = mr.PROTOCOL["object_oversample"]
        fine = mr.scanner_axis(n, fov, over)
        lab = mr.build_phantom(n, fov, axis=fine)
        rho = np.array([proton.get(mr.LAB_TISSUE[i], 0.0) for i in range(len(mr.LAB))])[lab]
        axis = mr.scanner_axis(n, fov)
        samples = mr.acquire_radial(rho, fine, kxy, times)
        truth = mr.block_mean(rho, over)
        adjoint = mr.reconstruct_radial(samples, kxy, weights, axis)
        image, record = mr.reconstruct_radial_iterative(samples, kxy, axis, mr.radial_noise_sigma(samples))
        self.assertEqual(record["stopped_by"], "discrepancy")
        self.assertLessEqual(record["residual_to_noise"], 1.0)
        self.assertLess(record["iterations"], 50)
        corr = lambda a: np.corrcoef(truth.ravel(), a.ravel())[0, 1]
        self.assertGreater(corr(image), corr(adjoint) + 0.02)
        # A point on the grid with no decay or noise: the solve registers it, and no signal gives 0.
        point = np.zeros((n, n))
        point[7, 20] = 1.0
        quiet = mr.acquire_radial(point, axis, kxy, times, QUIET)
        image, record = mr.reconstruct_radial_iterative(quiet, kxy, axis, 1e-6)
        self.assertEqual(np.unravel_index(image.argmax(), image.shape), (7, 20))
        empty, record = mr.reconstruct_radial_iterative(quiet * 0, kxy, axis, 1e-6)
        np.testing.assert_array_equal(empty, 0.0)
        self.assertEqual((record["iterations"], record["stopped_by"]), (0, "no signal"))

    def test_3d_radial_spokes_cover_the_sphere_at_nyquist(self):
        n, fov = 16, 48.0
        kxyz, weights, times, gradient = mr.radial_encoding_3d(n, fov, QUIET)
        centre = n // 2
        self.assertEqual(kxyz.shape, (int(np.ceil(np.pi * n * n / 2)), n + 1, 3))
        np.testing.assert_array_equal(kxyz[:, centre], 0.0)
        self.assertAlmostEqual(weights[centre], 1 / 12)
        np.testing.assert_allclose(weights[centre + 1:-1], np.arange(1, n // 2) ** 2)
        self.assertEqual(weights[-1], 0.5 * (n // 2) ** 2)
        edge = kxyz[:, -1] / np.linalg.norm(kxyz[:, -1], axis=1)[:, None]
        self.assertTrue(np.all(edge[:, 2] > 0), "one hemisphere; full spokes cover the other")
        both = np.vstack([edge, -edge])
        cosine = edge @ both.T
        cosine[np.arange(len(edge)), np.arange(len(edge))] = -2.0
        gap = np.arccos(np.clip(cosine.max(axis=1), -1.0, 1.0)) * n / 2
        self.assertLessEqual(gap.max(), 1.0, "neighbouring spokes within one step at k_max")
        k_step = mr.GAMMA_BAR_HZ_PER_T * gradient / QUIET["readout_bandwidth_hz"]
        np.testing.assert_allclose(np.linalg.norm(kxyz[:, -1], axis=1), k_step * n / 2)

    def test_3d_radial_samples_match_direct_voxel_sums(self):
        n, fov = 8, 40.0
        axis = mr.scanner_axis(n, fov)
        kxyz, _, times, _ = mr.radial_encoding_3d(n, fov, QUIET)
        rho = np.random.default_rng(3).random((n, n, n))
        kx, ky, kz = kxyz[17, 2]
        X, Y, Z = np.meshgrid(axis, axis, axis, indexing="ij")
        expected = np.sum(rho * np.exp(-2j * np.pi * 1e-3 * (kx * X + ky * Y + kz * Z)))
        for method, atol in (("direct", 1e-10), ("nufft", 1e-6 * rho.sum())):
            signal = mr.acquire_radial_3d(rho, axis, kxyz, times, QUIET, method=method)
            np.testing.assert_allclose(signal[17, 2], expected, atol=atol)
            np.testing.assert_allclose(signal[:, n // 2], rho.sum(), atol=atol)

    def test_3d_radial_adjoint_registers_asymmetric_point(self):
        n, fov = 16, 64.0
        axis = mr.scanner_axis(n, fov)
        kxyz, weights, times, _ = mr.radial_encoding_3d(n, fov, QUIET)
        rho = np.zeros((n, n, n))
        rho[3, 11, 6] = 1.0
        signal = mr.acquire_radial_3d(rho, axis, kxyz, times, QUIET)
        recon = mr.reconstruct_radial_3d(signal, kxyz, weights, axis)
        self.assertEqual(np.unravel_index(recon.argmax(), recon.shape), (3, 11, 6))
        np.testing.assert_array_equal(mr.reconstruct_radial_3d(signal * 0, kxyz, weights, axis), 0.0)
        with self.assertRaisesRegex(ValueError, "even integer"):
            mr.radial_encoding_3d(15, 180.)
        with self.assertRaisesRegex(ValueError, "before excitation"):
            mr.radial_encoding_3d(628, 180.)

    @staticmethod
    def _volume(n):
        """The comparison's 3D object (proton densities of the archive test) on its fine grid."""
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        fine = mr.scanner_axis(n, 180.0, mr.PROTOCOL["object_oversample"])
        lab = mr.build_phantom_3d(n, 180.0, axis=fine)
        return (np.array([proton.get(mr.LAB_TISSUE[i], 0.0) for i in range(len(mr.LAB))])[lab],)

    def test_3d_radial_and_cartesian_share_the_receiver_noise(self):
        # One receiver at one bandwidth: a 3D radial sample carries the Cartesian 3D sample's noise.
        n, fov = 16, 180.0
        (rho,) = self._volume(n)
        kxyz, _, times, _ = mr.radial_encoding_3d(n, fov)
        fine = mr.scanner_axis(n, fov, mr.PROTOCOL["object_oversample"])
        quiet_k = mr.acquire(rho, fov, n, dict(mr.PROTOCOL, noise_fraction=0.0))
        noisy_k = mr.acquire(rho, fov, n)
        quiet_r = mr.acquire_radial_3d(rho, fine, kxyz, times, dict(mr.PROTOCOL, noise_fraction=0.0))
        noisy_r = mr.acquire_radial_3d(rho, fine, kxyz, times)
        sigma_k = mr.receiver_noise_sigma(np.abs(quiet_k).max(), n, 3)
        sigma_r = mr.radial_noise_sigma(quiet_r, 3)
        self.assertAlmostEqual(sigma_r / sigma_k, np.abs(quiet_r).max() / np.abs(quiet_k).max(), places=12)
        self.assertLess(abs(sigma_r / sigma_k - 1.0), 0.01)   # both peaks are the DC sample at the echo
        self.assertAlmostEqual(sigma_k, mr.PROTOCOL["noise_fraction"] * np.abs(quiet_k).max() * 240 / n ** 1.5)
        for noisy, quiet, sigma in ((noisy_k, quiet_k, sigma_k), (noisy_r, quiet_r, sigma_r)):
            noise = (noisy - quiet).ravel()
            measured = np.sqrt(np.mean(noise.real ** 2 + noise.imag ** 2) / 2)
            self.assertLess(abs(measured / sigma - 1.0), 0.05)
        # 2D keeps noise_fraction x peak, and the radial 2D level follows it.
        self.assertEqual(mr.receiver_noise_sigma(2.0, 64, 2), 2.0 * mr.PROTOCOL["noise_fraction"])
        self.assertEqual(mr.radial_noise_sigma(np.full((3, 65), 2.0)), 2.0 * mr.PROTOCOL["noise_fraction"])

    def test_within_sphere_keeps_the_ball_the_spokes_cover(self):
        n = 16
        k = np.ones((n, n, n), dtype=complex)
        kept = mr.within_sphere(k)
        self.assertEqual(kept[n // 2, n // 2, n // 2], 1.0)          # centre
        self.assertEqual(kept[0, n // 2, n // 2], 1.0)               # on an axis at radius n/2
        self.assertEqual(kept[0, 0, 0], 0.0)                         # the cube's corner
        fraction = np.count_nonzero(kept) / k.size
        self.assertLess(abs(fraction - np.pi / 6), 0.03)             # ball / cube volume
        # Every 3D radial sample lies inside that ball (within half a k step).
        kxyz, _, _, _ = mr.radial_encoding_3d(n, 180.0)
        step = np.linalg.norm(kxyz[0, 1] - kxyz[0, 0])
        self.assertLessEqual(np.linalg.norm(kxyz, axis=-1).max() / step, n / 2 + 1e-9)

    def test_3d_radial_comparison_archives_samples_and_phantom(self):
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        with tempfile.TemporaryDirectory() as output:
            path = Path(output) / "radial_3d.npz"
            comparison = mr.radial_comparison_3d(16, 180.0, proton, 1.0, path)
            self.assertEqual(comparison["role"], "validation")
            self.assertGreater(comparison["recon_phantom_corr"], .94)
            self.assertGreater(comparison["cartesian_phantom_corr"], comparison["recon_phantom_corr"])
            with np.load(path) as arrays:
                self.assertEqual(arrays["reconstruction"].shape, (16, 16, 16))
                self.assertEqual(arrays["samples"].shape, arrays["kxyz_per_m"].shape[:-1])
                method = str(arrays["encoding_method"])
                actual = mr.reconstruct_radial_3d(arrays["samples"], arrays["kxyz_per_m"],
                                                   arrays["radial_weights"], arrays["axis_mm"], method)
                np.testing.assert_array_equal(arrays["reconstruction"], actual)
                iterative, _ = mr.reconstruct_radial_iterative(
                    arrays["samples"], arrays["kxyz_per_m"], arrays["axis_mm"],
                    mr.radial_noise_sigma(arrays["samples"], 3), method=method)
                np.testing.assert_array_equal(arrays["iterative_reconstruction"], iterative)
                ball = mr.reconstruct(mr.within_sphere(mr.acquire(*self._volume(16), 180.0, 16)))
                np.testing.assert_array_equal(arrays["cartesian_within_sphere_reconstruction"], ball)
            self.assertAlmostEqual(comparison["cartesian_within_sphere_corr"],
                                   np.corrcoef(arrays_truth(path), ball.ravel())[0, 1], places=12)
            solve = comparison["iterative"]
            self.assertEqual(solve["stopped_by"], "discrepancy")
            self.assertGreater(solve["phantom_corr"], comparison["recon_phantom_corr"])
            check = comparison["encoding"]["check"]
            self.assertLess(max(check["encode_max_relative_error"], check["adjoint_max_relative_error"]), 1e-6)

    def test_stack_of_stars_puts_2d_spokes_on_cartesian_partitions(self):
        n, fov = 16, 48.0
        kxyz, weights, times, gradient = mr.stack_of_stars_encoding(n, fov, QUIET)
        kxy, weights_2d, times_2d, gradient_2d = mr.radial_encoding(n, fov, QUIET)
        spokes = kxy.shape[0]
        self.assertEqual(kxyz.shape, (n * spokes, n + 1, 3))
        np.testing.assert_array_equal(weights, weights_2d)
        np.testing.assert_array_equal(times, times_2d)
        self.assertEqual(gradient, gradient_2d)
        # Partition q holds every 2D spoke at kz = (q - n/2) / FOV, the Cartesian phase-encode grid.
        k_step = 1.0 / (fov * 1e-3)
        for q in (0, n // 2, n - 1):
            block = kxyz[q * spokes:(q + 1) * spokes]
            np.testing.assert_array_equal(block[..., :2], kxy)
            np.testing.assert_allclose(block[..., 2], (q - n // 2) * k_step, rtol=1e-12)
        # The echo partition passes through k = 0; no sample leaves the cylinder of radius n/2 steps.
        np.testing.assert_array_equal(kxyz[(n // 2) * spokes:(n // 2 + 1) * spokes, n // 2], 0.0)
        radius = np.linalg.norm(kxyz[..., :2], axis=-1) / k_step
        self.assertLessEqual(radius.max(), n / 2 + 1e-9)
        with self.assertRaisesRegex(ValueError, "even integer"):
            mr.stack_of_stars_encoding(15, 180.)

    def test_stack_of_stars_samples_match_direct_voxel_sums(self):
        n, fov = 8, 40.0
        axis = mr.scanner_axis(n, fov)
        kxyz, _, times, _ = mr.stack_of_stars_encoding(n, fov, QUIET)
        rho = np.random.default_rng(4).random((n, n, n))
        X, Y, Z = np.meshgrid(axis, axis, axis, indexing="ij")
        for index in (3, 5 * (kxyz.shape[0] // n) + 2):
            kx, ky, kz = kxyz[index, 1]
            expected = np.sum(rho * np.exp(-2j * np.pi * 1e-3 * (kx * X + ky * Y + kz * Z)))
            for method, atol in (("direct", 1e-10), ("nufft", 1e-6 * rho.sum())):
                signal = mr.acquire_radial_3d(rho, axis, kxyz, times, QUIET, method=method)
                np.testing.assert_allclose(signal[index, 1], expected, atol=atol)

    def test_stack_of_stars_adjoint_registers_asymmetric_point(self):
        n, fov = 16, 64.0
        axis = mr.scanner_axis(n, fov)
        kxyz, weights, times, _ = mr.stack_of_stars_encoding(n, fov, QUIET)
        rho = np.zeros((n, n, n))
        rho[3, 11, 6] = 1.0
        signal = mr.acquire_radial_3d(rho, axis, kxyz, times, QUIET)
        recon = mr.reconstruct_radial_3d(signal, kxyz, weights, axis)
        self.assertEqual(np.unravel_index(recon.argmax(), recon.shape), (3, 11, 6))

    def test_within_cylinder_keeps_the_cylinder_the_stack_covers(self):
        n = 16
        kept = mr.within_cylinder(np.ones((n, n, n), dtype=complex))
        self.assertEqual(kept[0, n // 2, 0], 1.0)                    # on the in-plane edge, any kz
        self.assertEqual(kept[0, 0, n // 2], 0.0)                    # an in-plane corner
        np.testing.assert_array_equal(kept[..., 0], kept[..., n // 2])  # the same disc on every partition
        self.assertLess(abs(np.count_nonzero(kept) / kept.size - np.pi / 4), 0.04)  # cylinder / cube

    def test_stack_of_stars_comparison_archives_samples_and_phantom(self):
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        with tempfile.TemporaryDirectory() as output:
            path = Path(output) / "stack.npz"
            comparison = mr.stack_of_stars_comparison(16, 180.0, proton, 1.0, path)
            self.assertEqual(comparison["role"], "validation")
            self.assertEqual(comparison["samples"], 16 * comparison["spokes_per_partition"] * 17)
            self.assertGreater(comparison["recon_phantom_corr"], .94)
            with np.load(path) as arrays:
                method = str(arrays["encoding_method"])
                actual = mr.reconstruct_radial_3d(arrays["samples"], arrays["kxyz_per_m"],
                                                   arrays["radial_weights"], arrays["axis_mm"], method)
                np.testing.assert_array_equal(arrays["reconstruction"], actual)
                iterative, _ = mr.reconstruct_radial_iterative(
                    arrays["samples"], arrays["kxyz_per_m"], arrays["axis_mm"],
                    mr.radial_noise_sigma(arrays["samples"], 3), method=method)
                np.testing.assert_array_equal(arrays["iterative_reconstruction"], iterative)
                cylinder = mr.reconstruct(mr.within_cylinder(mr.acquire(*self._volume(16), 180.0, 16)))
                np.testing.assert_array_equal(arrays["cartesian_within_cylinder_reconstruction"], cylinder)
            solve = comparison["iterative"]
            self.assertEqual(solve["stopped_by"], "discrepancy")
            self.assertGreater(solve["phantom_corr"], comparison["recon_phantom_corr"])
            # The NUFFT check includes the echo partition, so its error is relative to the DC sample.
            check = comparison["encoding"]["check"]
            self.assertIn(8 * comparison["spokes_per_partition"], check["spokes"])
            self.assertLess(max(check["encode_max_relative_error"], check["adjoint_max_relative_error"]), 1e-6)

    def test_stack_of_stars_beats_the_kooshball_at_equal_samples_but_not_noise_free_cartesian(self):
        # Same object, same receiver: the stack covers pi/4 of the Cartesian cube (the kooshball
        # pi/6) with about as many samples, so its iterative image is the better one. Without
        # noise it stays at or below the Cartesian image: any lead over the noisy Cartesian image
        # comes from its 1.7x more samples and the early stop, not from its coverage.
        n, fov = 16, 180.0
        (rho,) = self._volume(n)
        fine = mr.scanner_axis(n, fov, mr.PROTOCOL["object_oversample"])
        axis = mr.scanner_axis(n, fov)
        truth = mr.block_mean(rho, mr.PROTOCOL["object_oversample"])
        corr = lambda image: np.corrcoef(truth.ravel(), image.ravel())[0, 1]
        stack_k, _, stack_t, _ = mr.stack_of_stars_encoding(n, fov)
        koosh_k, _, koosh_t, _ = mr.radial_encoding_3d(n, fov)
        self.assertLess(abs(stack_k.shape[0] * stack_k.shape[1] / (koosh_k.shape[0] * koosh_k.shape[1]) - 1), 0.05)
        images = {}
        for name, k, t in (("stack", stack_k, stack_t), ("koosh", koosh_k, koosh_t)):
            samples = mr.acquire_radial_3d(rho, fine, k, t)
            images[name], _ = mr.reconstruct_radial_iterative(samples, k, axis, mr.radial_noise_sigma(samples, 3))
        self.assertGreater(corr(images["stack"]), corr(images["koosh"]) + 0.003)
        quiet = dict(mr.PROTOCOL, noise_fraction=0.0)
        cartesian = corr(mr.reconstruct(mr.acquire(rho, fov, n, quiet)))
        samples = mr.acquire_radial_3d(rho, fine, stack_k, stack_t, quiet)
        converged, record = mr.reconstruct_radial_iterative(samples, stack_k, axis, 1e-30, max_iterations=30)
        self.assertEqual(record["stopped_by"], "max_iterations")
        self.assertLessEqual(corr(converged), cartesian)

    def test_golden_rotation_turns_each_partition_and_keeps_the_rest(self):
        n, fov = 16, 48.0
        aligned, weights, times, _ = mr.stack_of_stars_encoding(n, fov, QUIET)
        golden, weights_g, times_g, _ = mr.stack_of_stars_encoding(n, fov, QUIET, rotation="golden")
        np.testing.assert_array_equal(weights, weights_g)
        np.testing.assert_array_equal(times, times_g)
        np.testing.assert_array_equal(golden[..., 2], aligned[..., 2])
        np.testing.assert_allclose(np.linalg.norm(golden, axis=-1), np.linalg.norm(aligned, axis=-1), atol=1e-9)
        spokes = aligned.shape[0] // n
        # The last sample of partition q's first spoke lies at q golden angles (111.246 degrees).
        edge = golden[np.arange(n) * spokes, -1]
        angle = np.unwrap(np.arctan2(edge[:, 1], edge[:, 0]))
        expected = np.arange(n) * np.pi / ((1 + 5 ** .5) / 2)
        np.testing.assert_allclose(np.exp(1j * angle), np.exp(1j * expected), atol=1e-9)
        halved = mr.stack_of_stars_encoding(n, fov, QUIET, acceleration=2.0)[0]
        self.assertEqual(halved.shape[0], aligned.shape[0] // 2)
        np.testing.assert_allclose(halved[1], aligned[2], atol=1e-9)  # every other spoke
        for bad in ({"rotation": "random"}, {"acceleration": 0.5}, {"acceleration": float("nan")}):
            with self.assertRaises(ValueError):
                mr.stack_of_stars_encoding(n, fov, QUIET, **bad)

    def test_spiral_obeys_its_limits_and_covers_the_disc(self):
        for n, fov in ((16, 180.0), (64, 180.0), (32, 90.0)):
            kxy, weights, times, record = mr.spiral_encoding(n, fov, QUIET)
            step = 1.0 / (fov * 1e-3)
            k = kxy / step                                             # in Nyquist steps
            count = record["interleaves"]
            self.assertEqual(k.shape, (count, record["samples_per_interleaf"], 2))
            np.testing.assert_array_equal(k[:, 0], 0.0)                 # every arm starts at the echo
            self.assertEqual(times[0], QUIET["echo_time_ms"] * 1e-3)
            radius = np.linalg.norm(k, axis=-1)
            self.assertTrue(np.all(np.diff(radius, axis=1) > 0))
            self.assertLess(abs(radius.max() - n / 2), 1.0)
            # Gradient and slew limits, recomputed from the samples alone.
            dwell = 1.0 / QUIET["readout_bandwidth_hz"]
            gradient = np.linalg.norm(np.diff(kxy, axis=1), axis=-1) / (mr.GAMMA_BAR_HZ_PER_T * dwell)
            slew = np.linalg.norm(np.diff(kxy, n=2, axis=1), axis=-1) / (mr.GAMMA_BAR_HZ_PER_T * dwell ** 2)
            limit = mr.encoding(n, fov, QUIET)["gx_t_per_m"]
            self.assertLessEqual(gradient.max(), limit * (1 + 1e-9))    # samples at most one step apart
            self.assertGreater(slew.max(), 0.9 * mr.SPIRAL["max_slew_t_per_m_per_s"])  # and it uses them
            self.assertLessEqual(slew.max(), 1.001 * mr.SPIRAL["max_slew_t_per_m_per_s"])
            self.assertLessEqual((times[-1] - times[0]) * 1e3, mr.SPIRAL["max_readout_ms"] + 1e-9)
            # Arms are one step apart: over 2 pi, one arm moves out by `count` steps.
            theta = np.unwrap(np.arctan2(k[0, 1:, 1], k[0, 1:, 0]))
            np.testing.assert_allclose(np.diff(radius[0, 1:]) / np.diff(theta), count / (2 * np.pi), rtol=1e-6)
            # The weights are areas: together they fill the disc the arms reach.
            self.assertLess(abs(count * weights.sum() / (np.pi * radius.max() ** 2) - 1), 0.02)
        with self.assertRaisesRegex(ValueError, "even integer"):
            mr.spiral_encoding(15, 180.0)
        with self.assertRaisesRegex(ValueError, "interleave"):
            mr.spiral_encoding(16, 180.0, interleaves=0)

    def test_stack_of_spirals_samples_match_direct_voxel_sums_and_register_a_point(self):
        n, fov = 16, 64.0
        axis = mr.scanner_axis(n, fov)
        for rotation in mr.PARTITION_ROTATIONS:
            kxyz, weights, times, _ = mr.stack_of_spirals_encoding(n, fov, QUIET, rotation=rotation)
            rho = np.random.default_rng(4).random((n, n, n))
            X, Y, Z = np.meshgrid(axis, axis, axis, indexing="ij")
            index = 5 * (kxyz.shape[0] // n)
            kx, ky, kz = kxyz[index, 7]
            expected = np.sum(rho * np.exp(-2j * np.pi * 1e-3 * (kx * X + ky * Y + kz * Z)))
            signal = mr.acquire_radial_3d(rho, axis, kxyz, times, QUIET, grid=n)
            np.testing.assert_allclose(signal[index, 7], expected, atol=1e-6 * rho.sum())
            point = np.zeros((n, n, n))
            point[3, 11, 6] = 1.0
            signal = mr.acquire_radial_3d(point, axis, kxyz, times, QUIET, grid=n)
            recon = mr.reconstruct_radial_3d(signal, kxyz, weights, axis)
            self.assertEqual(np.unravel_index(recon.argmax(), recon.shape), (3, 11, 6))

    def test_stack_of_spirals_images_like_the_stars_with_fewer_excitations(self):
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        with tempfile.TemporaryDirectory() as output:
            path = Path(output) / "spirals.npz"
            spirals = mr.stack_of_spirals_comparison(32, 180.0, proton, 1.0, path)
            with np.load(path) as arrays:
                iterative, _ = mr.reconstruct_radial_iterative(
                    arrays["samples"], arrays["kxyz_per_m"], arrays["axis_mm"],
                    mr.radial_noise_sigma(arrays["samples"], 3, grid=32), method=str(arrays["encoding_method"]))
                np.testing.assert_array_equal(arrays["iterative_reconstruction"], iterative)
            stars = mr.stack_of_stars_comparison(32, 180.0, proton, 1.0, Path(output) / "stars.npz")
            # One receiver: the noise follows the grid, not the readout length.
            self.assertAlmostEqual(spirals["receiver_noise_sigma"] / stars["receiver_noise_sigma"], 1.0, delta=0.01)
            self.assertEqual(spirals["iterative"]["stopped_by"], "discrepancy")
            self.assertLess(8 * spirals["excitations"], stars["excitations"])
            self.assertLess(4 * spirals["excitations"], spirals["cartesian_excitations"])
            self.assertGreater(spirals["iterative"]["phantom_corr"], stars["iterative"]["phantom_corr"] - 0.01)
            check = spirals["encoding"]["check"]
            self.assertLess(max(check["encode_max_relative_error"], check["adjoint_max_relative_error"]), 1e-6)

    def test_golden_rotation_helps_an_undersampled_stack_of_stars_only(self):
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        corr = {}
        with tempfile.TemporaryDirectory() as output:
            for acceleration in (1.0, 4.0):
                for rotation in mr.PARTITION_ROTATIONS:
                    c = mr.stack_of_stars_comparison(32, 180.0, proton, 1.0, Path(output) / "s.npz",
                                                     rotation=rotation, acceleration=acceleration)
                    self.assertEqual((c["partition_rotation"], c["acceleration"]), (rotation, acceleration))
                    corr[acceleration, rotation] = (c["recon_phantom_corr"], c["iterative"]["phantom_corr"])
        for image in (0, 1):                                            # adjoint, iterative
            gain = {r: corr[r, "golden"][image] - corr[r, "aligned"][image] for r in (1.0, 4.0)}
            self.assertLess(abs(gain[1.0]), 0.001)
            self.assertGreater(gain[4.0], 0.001)

    def test_nufft_matches_direct_sums_and_is_its_own_exact_adjoint(self):
        rng = np.random.default_rng(5)
        for dims, n in ((2, 15), (2, 16), (3, 9), (3, 10)):
            axis = mr.scanner_axis(n, 40.0)
            nyquist = 0.5 / ((axis[1] - axis[0]) * 1e-3)
            k = rng.uniform(-nyquist, nyquist, size=(6, 5, dims))      # off-grid, up to Nyquist
            image = rng.normal(size=(n,) * dims) + 1j * rng.normal(size=(n,) * dims)
            want = mr.encode_radial(image, axis, k, "direct")
            got = mr.encode_radial(image, axis, k, "nufft")
            np.testing.assert_allclose(got, want, atol=1e-6 * np.abs(want).max())
            samples = rng.normal(size=k.shape[:-1]) + 1j * rng.normal(size=k.shape[:-1])
            back = mr.radial_normal_adjoint(samples, k, axis, "direct")
            np.testing.assert_allclose(mr.radial_normal_adjoint(samples, k, axis, "nufft"), back,
                                       atol=1e-6 * np.abs(back).max())
            plan = mr_nufft.RadialNufft(k, axis, (1, 0) if dims == 2 else (0, 1, 2))
            left = np.vdot(plan.forward(image), samples)
            right = np.vdot(image, plan.adjoint(samples))
            self.assertLess(abs(left - right), 1e-12 * abs(right), "the adjoint is exact, not approximate")

    def test_nufft_and_direct_reconstruct_the_same_comparison(self):
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        with tempfile.TemporaryDirectory() as output:
            gridded = mr.radial_comparison(32, 180.0, proton, 1.0, Path(output) / "a.npz")
            direct = mr.radial_comparison(32, 180.0, proton, 1.0, Path(output) / "b.npz", "direct")
            self.assertEqual(direct["encoding"], {"method": "direct", "description": "explicit voxel sums"})
            self.assertAlmostEqual(gridded["recon_phantom_corr"], direct["recon_phantom_corr"], places=6)
            self.assertAlmostEqual(gridded["iterative"]["phantom_corr"], direct["iterative"]["phantom_corr"], places=5)
            self.assertEqual(gridded["iterative"]["iterations"], direct["iterative"]["iterations"])
            with np.load(Path(output) / "a.npz") as a, np.load(Path(output) / "b.npz") as b:
                np.testing.assert_allclose(a["samples"], b["samples"], atol=1e-6 * np.abs(b["samples"]).max())
                np.testing.assert_allclose(a["reconstruction"], b["reconstruction"], atol=1e-6)

    def test_nufft_refuses_bad_inputs(self):
        k = np.zeros((2, 3, 2))
        with self.assertRaisesRegex(ValueError, "uniform"):
            mr_nufft.RadialNufft(k, np.array([0.0, 1.0, 3.0]), (1, 0))
        with self.assertRaisesRegex(ValueError, "width"):
            mr_nufft.RadialNufft(k, np.arange(4.0), (1, 0), width=1)
        with self.assertRaisesRegex(ValueError, "image must be"):
            mr_nufft.RadialNufft(k, np.arange(4.0), (1, 0)).forward(np.zeros((3, 3)))
        with self.assertRaisesRegex(ValueError, "radial method"):
            mr.encode_radial(np.zeros((4, 4)), np.arange(4.0), k, "fast")


class OffResonanceTests(unittest.TestCase):
    PROTON = {"csf": 1.0, "grey": 0.82, "white": 0.7, "fat": 0.9, "muscle": 0.75, "skull": 0.12, "air": 0.0}

    @staticmethod
    def spirals(n, readout_ms=5.0):
        return mr.stack_of_spirals_encoding(n, 180.0, QUIET, spiral=dict(mr.SPIRAL, max_readout_ms=readout_ms))

    def test_sphere_disturbs_the_field_like_a_dipole(self):
        n, radius, chi = 48, 9.0, -9.4
        axis = np.arange(n) - n / 2 + 0.5
        x, y, z = np.meshgrid(axis, axis, axis, indexing="ij")
        r = np.sqrt(x ** 2 + y ** 2 + z ** 2)
        field = off.susceptibility_field_ppm(np.where(r < radius, chi, 0.0))
        volume = np.count_nonzero(r < radius) / (4.0 / 3.0 * np.pi * radius ** 3)     # the voxelised sphere's
        dipole = chi / 3.0 * volume * (radius / r) ** 3 * (3.0 * (z / r) ** 2 - 1.0)
        outside = (r > radius + 2.0) & (r < 20.0)
        self.assertLess(np.abs(field - dipole)[outside].max(), 0.06 * np.abs(dipole[outside]).max())
        self.assertLess(np.abs(field[r < radius - 3.0]).max(), 0.03 * abs(chi))       # no net field inside
        # Only differences of susceptibility matter.
        np.testing.assert_allclose(off.susceptibility_field_ppm(np.where(r < radius, chi, 0.0) + 5.0), field, atol=1e-12)

    def test_shim_removes_the_centre_frequency_and_gradients(self):
        axis = mr.scanner_axis(12, 180.0)
        x, y, z = np.meshgrid(axis, axis, axis, indexing="ij")
        weight = np.where(x ** 2 + y ** 2 + z ** 2 < 70.0 ** 2, 1.0, 0.0)
        bump = np.exp(-((x - 20.0) ** 2 + y ** 2 + z ** 2) / 900.0)
        left = off.shim(3.0 + 0.01 * x - 0.02 * y + 0.03 * z + bump, weight, axis)
        np.testing.assert_allclose(left, off.shim(bump, weight, axis), atol=1e-12)
        for term in (1.0, x, y, z):
            self.assertAlmostEqual(float(np.sum(weight * left * term)), 0.0, places=6)

    def test_frequency_segments_meet_their_tolerance(self):
        times = 5e-3 + np.arange(313) * 16e-6
        for low, high in ((-200.0, 300.0), (-900.0, 900.0), (40.0, 40.0)):
            for tolerance in (1e-4, 1e-6):
                segments = off.FrequencySegments(times, low, high, tolerance)
                self.assertLessEqual(segments.max_error, tolerance)
                self.assertLessEqual(np.abs(segments.table).max(), off.FrequencySegments.LARGEST * 1.001)
                f = np.random.default_rng(1).uniform(low, high, 50)
                sums = sum(segments.modulation[l][:, None] * segments.weights(f, l)[None, :] for l in range(segments.count))
                np.testing.assert_allclose(sums, np.exp(-2j * np.pi * np.outer(times, f)), atol=2.0 * tolerance)
        self.assertEqual(off.FrequencySegments(times, 40.0, 40.0).count, 1)
        with self.assertRaises(ValueError):
            off.FrequencySegments(times, 1.0, 0.0)

    def test_disturbed_samples_and_the_slice_model_equal_dense_sums(self):
        n = 8
        k, _, times, _ = self.spirals(n)
        rng = np.random.default_rng(3)
        fine = mr.scanner_axis(n, 180.0, 2)
        rho, field = rng.uniform(0.0, 1.0, (2 * n,) * 3), rng.uniform(-150.0, 220.0, (2 * n,) * 3)

        def dense(axis, frequencies):
            r = np.stack(np.meshgrid(axis, axis, axis, indexing="ij"), axis=-1).reshape(-1, 3) * 1e-3
            shots = np.tile(times, k.shape[0])
            return np.exp(-2j * np.pi * (k.reshape(-1, 3) @ r.T + np.outer(shots, frequencies.ravel())))

        samples = off.encode_off_resonance(off.StackEncoder(k, fine, n).forward, rho, field, times)
        exact = (dense(fine, field) @ rho.ravel()).reshape(samples.shape)
        self.assertLess(np.abs(samples - exact).max(), 3e-6 * np.abs(exact).max())
        axis, coarse = mr.scanner_axis(n, 180.0), rng.uniform(-150.0, 220.0, (n,) * 3)
        model, e = off.StackModel(k, axis, times, coarse, 1e-7), dense(axis, coarse)
        x = rng.standard_normal((n,) * 3) + 1j * rng.standard_normal((n,) * 3)
        y = e @ x.ravel()
        back = (e.conj().T @ y).reshape(x.shape)
        self.assertLess(np.abs(model.adjoint(y.reshape(samples.shape)) - back).max(), 1e-6 * np.abs(back).max())
        self.assertLess(np.abs(model.normal(x) - back).max(), 1e-6 * np.abs(back).max())

    def test_slice_model_without_off_resonance_is_the_3d_reconstruction(self):
        n = 12
        k, weights, times, _ = mr.stack_of_stars_encoding(n, 180.0)
        fine, axis = mr.scanner_axis(n, 180.0, 2), mr.scanner_axis(n, 180.0)
        rho = np.array([self.PROTON[mr.LAB_TISSUE[i]] for i in range(7)])[mr.build_phantom_3d(n, 180.0, axis=fine)]
        samples = mr.acquire_radial_3d(rho, fine, k, times)
        np.testing.assert_allclose(off.StackEncoder(k, fine, n).forward(rho), mr.encode_radial(rho, fine, k),
                                   atol=1e-6 * np.abs(samples).max())
        sigma = mr.radial_noise_sigma(samples, 3)
        model = off.StackModel(k, axis, times, np.zeros((n,) * 3))
        ours, record = mr.least_squares_image(model.adjoint(samples), model.normal, samples, sigma)
        theirs, reference = mr.reconstruct_radial_iterative(samples, k, axis, sigma)
        self.assertEqual(record["iterations"], reference["iterations"])
        np.testing.assert_allclose(ours, theirs, atol=1e-5)

    def test_slice_model_refuses_turned_partitions(self):
        k, _, times, _ = mr.stack_of_stars_encoding(8, 180.0, rotation="golden")
        with self.assertRaises(ValueError):
            off.StackModel(k, mr.scanner_axis(8, 180.0), times, np.zeros((8,) * 3))

    def test_uniform_offset_moves_cartesian_by_pixels_and_blurs_an_unmodelled_spiral(self):
        n = 16
        axis = mr.scanner_axis(n, 180.0)
        rho = mr.block_mean(np.array([self.PROTON[mr.LAB_TISSUE[i]] for i in range(7)])[
            mr.build_phantom_3d(n, 180.0, axis=mr.scanner_axis(n, 180.0, 2))], 2)
        # One pixel's share of the bandwidth moves the image by one pixel along the readout: the phase
        # -2 pi f t of an offset f grows with t exactly as that of a position f / (gamma_bar Gx) does.
        offset = np.full(rho.shape, QUIET["readout_bandwidth_hz"] / n)
        times = mr.encoding(n, 180.0, QUIET)["readout_times_s"]
        moved = np.abs(np.fft.fftshift(np.fft.ifftn(np.fft.ifftshift(off.encode_off_resonance(
            lambda image: mr.encode_cartesian(image, 180.0, n, QUIET), rho, offset, times, 0)))))
        np.testing.assert_allclose(moved, np.roll(rho, 1, axis=0), atol=1e-5)
        k, _, times, _ = self.spirals(n)
        field = np.full(rho.shape, 300.0)
        samples = off.encode_off_resonance(off.StackEncoder(k, axis, n).forward, rho, field, times)
        corr = {}
        for name, assumed in (("ignored", np.zeros_like(field)), ("modelled", field)):
            model = off.StackModel(k, axis, times, assumed)
            image, _ = mr.least_squares_image(model.adjoint(samples), model.normal, samples, 0.0, max_iterations=12)
            corr[name] = np.corrcoef(rho.ravel(), image.ravel())[0, 1]
        self.assertGreater(corr["modelled"], 0.99)
        self.assertLess(corr["ignored"], corr["modelled"] - 0.05)

    def test_field_map_recovers_a_smooth_field_and_smoothing_beats_its_noise(self):
        n, step = 24, 1e-3
        axis = np.arange(n) - n / 2
        x, y, z = np.meshgrid(axis, axis, axis, indexing="ij")
        inside = x ** 2 + y ** 2 + z ** 2 < 100.0
        field = 80.0 * np.exp(-((x - 4.0) ** 2 + y ** 2 + z ** 2) / 60.0) - 20.0
        first = inside * np.exp(0.3j * y)
        second = first * np.exp(-2j * np.pi * field * step)
        np.testing.assert_allclose(off.field_map(first, second, step, floor=0.0)[inside], field[inside], atol=1e-9)
        rng = np.random.default_rng(5)
        noisy = [image + 0.05 * (rng.standard_normal(image.shape) + 1j * rng.standard_normal(image.shape))
                 for image in (first, second)]
        error = {s: float(np.median(np.abs(off.field_map(*noisy, step, s) - field)[inside])) for s in (0.0, 0.75)}
        self.assertLess(error[0.75], 0.5 * error[0.0])

    def test_near_an_air_cavity_spirals_lose_more_than_spokes_and_a_field_map_helps(self):
        n = 24
        with tempfile.TemporaryDirectory() as tmp:
            archive = Path(tmp) / "off.npz"
            result = mr.off_resonance_comparison(n, 180.0, self.PROTON, 1.0, archive, 1.5, [5.0])
            with np.load(archive) as arrays:
                self.assertEqual(arrays["tissue_field/field_hz"].shape, (n,) * 3)
                truth = arrays["phantom"]
                image = arrays["tissue_field/stack_of_spirals_5ms/corrected"]
                self.assertAlmostEqual(np.corrcoef(truth.ravel(), image.ravel())[0, 1],
                                       result["conditions"]["tissue_field"]["stack_of_spirals_5ms"]["corrected"]["phantom_corr"])
        uniform, tissue = result["uniform_field"], result["conditions"]["tissue_field"]
        fat = result["conditions"]["tissue_field_and_fat_shift"]
        near = lambda record: record["near_cavity_corr"]  # noqa: E731
        lost = {name: near(uniform[name]) - near(tissue[name]["uncorrected"]) for name in ("stack_of_stars", "stack_of_spirals_5ms")}
        lost["cartesian"] = near(uniform["cartesian"]) - near(tissue["cartesian"])
        self.assertGreater(lost["cartesian"], 0.03)     # signal lost before any readout: no trajectory escapes it
        self.assertGreater(lost["stack_of_spirals_5ms"], lost["stack_of_stars"] + 0.02)
        spiral = tissue["stack_of_spirals_5ms"]
        self.assertGreater(near(spiral["corrected"]), near(spiral["uncorrected"]) + 0.01)
        self.assertLess(near(spiral["corrected"]), near(tissue["stack_of_stars"]["uncorrected"]))
        self.assertLess(fat["stack_of_spirals_5ms"]["uncorrected"]["phantom_corr"],
                        spiral["uncorrected"]["phantom_corr"] - 0.02)
        # Most of the head stays within 1 ppm, and the largest errors sit at the air (a few ppm).
        self.assertGreater(tissue["field_hz"]["within_1ppm_fraction"], 0.95)
        ppm = 1.5 * mr.GAMMA_BAR_HZ_PER_T * 1e-6
        self.assertTrue(2.0 * ppm < max(-tissue["field_hz"]["min"], tissue["field_hz"]["max"]) < 9.4 * ppm)
        self.assertLess(fat["field_hz"]["min"], -3.0 * ppm)
        self.assertEqual(result["excitations"], {"cartesian": 576, "stack_of_stars": 912, "stack_of_spirals_5ms": 48})
        with self.assertRaises(ValueError):
            mr.off_resonance_comparison(n, 180.0, self.PROTON, 1.0, Path("unused"), 0.0)


if __name__ == "__main__":
    unittest.main()
