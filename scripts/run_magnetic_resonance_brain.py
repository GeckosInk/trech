#!/usr/bin/env python3
"""Stage-4 magnetic-resonance driver: a 2D brain MRI image.

Renders a recognizable axial-head MRI whose per-tissue brightness is the
Geant4-computed proton (1H) number density:

  1. RUN the Geant4 scenario (testscenario_magnetic_resonance_brain.js): it builds
     the brain-tissue materials (water-content proxies for the mobile-1H fraction),
     transports a real probe beam through a representative slab, and reports each
     tissue's 1H number density in trech_scores.jsonl -> material_probes. These are
     ignorant material facts (Geant4 has no idea it is for MRI).

  2. PHANTOM: build a procedural, BrainWeb-inspired axial head slice (skull ring,
     scalp/fat, subarachnoid CSF, grey-matter cortical ribbon, white-matter core,
     lateral ventricles, deep grey nuclei) as a tissue-label map.

  3. IMAGE: paint the phantom, sampled twice as finely as the scanner grid, with each tissue's
     Geant4 proton density -> rho(x,y). ACQUIRE it with a spin-warp (2D Fourier) protocol: one
     readout line per phase-encode step, the phase-encode gradient Gy stepped for a fixed time
     before each line and the readout gradient Gx on while the receiver samples at a fixed
     dwell. Every k-space sample is the explicit sum over the object's voxels of
     rho * exp(-2 pi i gamma_bar (Gx x t + Gy_n y tau)), with a uniform readout decay and
     fixed-seed complex receiver noise. RECONSTRUCT with the inverse 2D FFT on the grid the
     protocol's gradients imply (FOV = 1 / (gamma_bar Gx dwell)) -> the brain MRI. A control
     acquisition with the gradients 3% weak shows the geometry check detects a miscalibration.

  4. VOLUME: the same Geant4 densities painted onto a volumetric (3D) phantom, acquired with
     two phase-encode axes (Gy, Gz) and the same readout, reconstructed by the inverse 3D FFT
     and graded with the same per-tissue checks (payload.volume_3d); --out-gif renders the
     reconstructed volume in 3D (the README medium).

  5. Write an mr_brain_image aggregate emit under build/dev/out_mr_brain for the validation
     suite (plus a 2D validation figure in the run directory). With --radial-size, also run
     a 2D radial comparison and save its raw samples and image in a NumPy archive; with
     --radial-3d-size, the same for the volumetric phantom along 3D radial spokes, and with
     --stack-of-stars-size or --stack-of-spirals-size along 2D radial spokes or slew-limited
     spiral interleaves stacked on Cartesian kz partitions (--partition-rotation golden turns each
     partition, --stack-acceleration undersamples it). Each of these comparisons reconstructs by the density-compensated adjoint and by Toeplitz
     conjugate-gradient least squares stopped at the declared noise level. Radial samples are
     encoded and back-projected with a gridded non-uniform FFT (mr_nufft.py), checked against
     the direct voxel sums on four spokes every run; --radial-encoding direct uses the sums.
     --off-resonance-size compares the trajectories again in the field the head's own tissues disturb
     (mr_off_resonance.py), without and with correction by a measured field map.

Honest scope: the anatomy (which tissue sits where) is a digital phantom we define
(BrainWeb-inspired); the per-tissue brightness is Geant4-derived; the imaging
pipeline (gradient encoding into k-space + FFT) is signal processing with a declared
apparatus protocol (PROTOCOL below: gradients, dwell, timing, a uniform readout decay that is
not tissue relaxation). MRI signal is from mobile protons,
so each tissue's MRI proton density is modelled from its water/mobile-1H fraction
(the biological reference) and Geant4 turns it into an absolute 1H number density.

Usage:
  build/render-venv/bin/python scripts/run_magnetic_resonance_brain.py \
      --binary build/dev/trech --runs-dir build/dev
(matplotlib + numpy required; use the render venv.)
"""
from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Callable, Dict, Optional, Sequence

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from mr_nufft import DEFAULT_OVERSAMPLING, DEFAULT_WIDTH, RadialNufft  # noqa: E402
from mr_off_resonance import (StackEncoder, StackModel, encode_off_resonance, field_map, shim,  # noqa: E402
                              susceptibility_field_ppm)

# How radial samples are encoded and back-projected: "nufft" (gridded non-uniform FFT, the
# default since 2026-12-14) or "direct" (explicit voxel sums, the reference; n^6 in 3D).
RADIAL_METHODS = ("nufft", "direct")

REPO_ROOT = Path(__file__).resolve().parents[1]
# Engine flags for every scenario run. --strict-config (the validation suite's
# default) refuses a config key the engine never reads or an onInit override it
# did not apply; --no-strict-config downgrades them to warnings.
RUN_FLAGS: list = ["--strict-config"]
SCENARIO = REPO_ROOT / "examples/scenarios/testscenario_magnetic_resonance_brain/testscenario_magnetic_resonance_brain.js"
# The README medium is the volumetric 3D GIF (tools/viz/demos/render_readme_3d.py passes
# --out-gif); the 2D validation figure defaults into the run directory (derived data).

# tissue key -> proxy material name declared in the scenario
TISSUE_MATERIAL = {
    "csf": "mri_csf", "fat": "mri_fat", "grey": "mri_grey_matter",
    "muscle": "mri_muscle", "white": "mri_white_matter", "skull": "mri_skull",
    "air": "G4_AIR",
}

# Proton gyromagnetic ratio / 2 pi (CODATA 2018), the one nuclear constant the encoding needs;
# Stage 1 feeds the same constant and recovers it from the FID carrier.
GAMMA_BAR_HZ_PER_T = 42.577_478_92e6
RECEIVER_SEED = 20260705

# The acquisition apparatus: a proton-density weighted spin-warp protocol. These are machine
# settings, not tissue properties: the readout decay is one uniform T2* (field inhomogeneity)
# for every voxel, so it shapes the point-spread function without adding tissue contrast.
PROTOCOL = {
    "sequence": "2D/3D spin-warp gradient echo (Cartesian), proton-density weighted",
    "readout_bandwidth_hz": 62_500.0,   # 1 / dwell
    "phase_encode_ms": 1.0,             # tau: phase-encode gradient duration
    "echo_time_ms": 5.0,                # centre of the readout
    "readout_decay_ms": 40.0,           # uniform apparatus T2* (not tissue relaxation)
    "noise_fraction": 0.0010,           # receiver noise sigma / max |S|
    "object_oversample": 2,             # phantom voxels per scanner pixel, per axis
    # Control: gradients 3% weak. Weaker gradients reach less k-space per sample, so the head
    # reconstructs 3% smaller (stronger ones would enlarge it past the FOV and alias it).
    "miscalibration_control_scale": 0.97,
}

# The spiral readouts' own machine settings. A spiral turns its gradient continuously, so unlike a
# spoke's constant one it is limited by how fast the coils can change it. The gradient amplitude
# never exceeds the Cartesian readout gradient, so one dwell never advances k by more than 1/FOV.
SPIRAL = {
    "max_slew_t_per_m_per_s": 120.0,    # a common clinical limit
    "max_readout_ms": 5.0,              # interleaves are added until each reads out this fast
}
# What disturbs the field in the off-resonance comparison: how strongly each tissue magnetises
# (volume susceptibility, ppm, SI) and how much slower fat's protons precess than water's. The field
# itself is computed from these and the anatomy, never declared.
# Water and air: Liu et al., J. Magn. Reson. Imaging 42, 23 (2015), who put brain tissue within
# 0.1 ppm of water, so grey and white matter, CSF and muscle take water's value. Fat: 0.29 ppm above
# water, head-and-neck fatty tissue (PMC7612304; other fats 0.19 to 0.57). Skull: no value could be
# read from a source, so it takes water's. Fat's shift: Haskell et al., arXiv 2205.01028.
OFF_RESONANCE = {
    "susceptibility_ppm": {"air": 0.37, "csf": -9.035, "grey": -9.035, "white": -9.035,
                           "muscle": -9.035, "skull": -9.035, "fat": -9.035 + 0.29},
    "fat_shift_ppm": -3.5,
    # The phantom has no air inside the head. Real heads do, and their sinuses cause most of the field
    # error, so this comparison opens one cavity behind the forehead ([x, y, z] mm).
    "air_cavity_mm": {"centre": (0.0, 62.0, -22.0), "semi_axes": (14.0, 9.0, 11.0)},
    "near_cavity_mm": 30.0,             # radius around its centre that is also graded on its own
    "field_map_range_ppm": 7.8,         # the two echoes are as far apart as +-this allows without wrapping
    # Averaging the map's phase over neighbours. Unsmoothed, its noise (10 Hz) spoils readouts of 10 ms
    # and more; much smoother, it no longer follows the field near the cavity.
    "field_map_smoothing_voxels": 0.75,
}
# Rotation between neighbouring partitions of a stack: the golden angle of full spokes and of
# spiral interleaves (pi and 2 pi over the golden ratio), which never repeats an angle.
GOLDEN_RATIO = 0.5 * (1.0 + 5.0 ** 0.5)
PARTITION_ROTATIONS = ("aligned", "golden")

# integer label ids for the phantom map
LAB = {"air": 0, "muscle": 1, "fat": 2, "skull": 3, "csf": 4, "grey": 5, "white": 6}
LAB_TISSUE = {v: k for k, v in LAB.items()}


def _load_scores(run_dir: Path) -> Optional[dict]:
    path = run_dir / "trech_scores.jsonl"
    if not path.exists():
        return None
    last = None
    for line in path.read_text().splitlines():
        line = line.strip()
        if line:
            last = json.loads(line)
    return last


def run_scenario(binary: Path, out_dir: Path, events: int) -> dict:
    if out_dir.exists():
        shutil.rmtree(out_dir)
    cmd = [str(binary), "run", str(SCENARIO), *RUN_FLAGS, "--events", str(events), "--output", str(out_dir)]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout[-2000:] + "\n" + proc.stderr[-2000:] + "\n")
        raise SystemExit("trech run failed for the brain scenario")
    scores = _load_scores(out_dir)
    if scores is None:
        raise SystemExit(f"no scores produced in {out_dir}")
    return scores


def read_proton_densities(scores: dict) -> Dict[str, float]:
    probes = {m.get("name"): m for m in (scores.get("material_probes") or [])}
    out: Dict[str, float] = {}
    for tissue, mat in TISSUE_MATERIAL.items():
        m = probes.get(mat) or {}
        out[tissue] = float((m.get("numberDensityPerCm3") or {}).get("H") or 0.0)
    return out


def scanner_axis(n: int, fov_mm: float, oversample: int = 1) -> np.ndarray:
    """Pixel-centre coordinates (mm) of the grid the encoding implies: scanner pixel j sits at
    (j - n/2) * fov/n (the inverse-FFT convention); an object grid oversampled by `oversample`
    splits each pixel into equal cells centred about it."""
    pixel = fov_mm / n
    cell = pixel / oversample
    return (np.arange(n * oversample) + 0.5) * cell - (n / 2 + 0.5) * pixel


def build_phantom(n: int, fov_mm: float, axis: Optional[np.ndarray] = None):
    """Procedural axial head slice -> integer tissue-label map (BrainWeb-inspired), indexed
    [y, x]. `axis` gives the sample coordinates (mm); default a closed grid over the FOV."""
    ax = np.linspace(-fov_mm / 2, fov_mm / 2, n) if axis is None else axis
    n = len(ax)
    X, Y = np.meshgrid(ax, ax)

    def ellipse(a, b, cx=0.0, cy=0.0, ang=0.0):
        t = np.deg2rad(ang)
        xr = (X - cx) * np.cos(t) + (Y - cy) * np.sin(t)
        yr = -(X - cx) * np.sin(t) + (Y - cy) * np.cos(t)
        return (xr / a) ** 2 + (yr / b) ** 2 <= 1.0

    lab = np.zeros((n, n), dtype=np.int32)  # air
    # concentric head layers (outer -> inner); constant-thickness rings via shrink
    lab[ellipse(72, 88)] = LAB["muscle"]   # scalp / skin
    lab[ellipse(69.5, 85.5)] = LAB["fat"]  # subcutaneous fat
    lab[ellipse(67, 83)] = LAB["skull"]    # cranial bone
    lab[ellipse(61, 77)] = LAB["csf"]      # subarachnoid CSF
    lab[ellipse(59, 75)] = LAB["grey"]     # cortical grey-matter ribbon
    brain = ellipse(54, 70)
    lab[brain] = LAB["white"]              # white-matter core

    # gyral/sulcal hint: shallow, irregular radial CSF in-folds at the cortical
    # surface (a few incommensurate harmonics so the folds are not periodic).
    ang = np.arctan2(Y, X)
    re = np.sqrt((X / 56.5) ** 2 + (Y / 72.5) ** 2)
    fold = (np.cos(13 * ang + 0.4) + 0.6 * np.cos(21 * ang + 1.9)
            + 0.4 * np.cos(8 * ang - 0.7))
    sulci = (fold > 1.15) & (re > 0.83) & (re < 1.03) & brain
    lab[sulci] = LAB["csf"]

    # lateral ventricles (CSF) + slit-like third ventricle, only inside the brain
    vent = (ellipse(7, 21, cx=-8, cy=6, ang=-8) | ellipse(7, 21, cx=8, cy=6, ang=8)
            | ellipse(2.2, 13, cx=0, cy=2))
    lab[vent & brain] = LAB["csf"]

    # deep grey nuclei (thalamus / basal ganglia) lateral to the ventricles
    dgm = ellipse(9, 12, cx=-17, cy=-2) | ellipse(9, 12, cx=17, cy=-2)
    lab[dgm & brain & (lab == LAB["white"])] = LAB["grey"]
    return lab


def build_phantom_3d(n: int, fov_mm: float, axis: Optional[np.ndarray] = None):
    """Procedural VOLUMETRIC head -> integer tissue-label volume, indexed [x, y, z].

    The same BrainWeb-inspired layer stack as ``build_phantom`` (scalp, fat, skull, CSF,
    cortical grey ribbon, white-matter core, sulcal in-folds, lateral ventricles, deep grey
    nuclei), extruded to ellipsoids with a superior-inferior (z) axis so the acquisition and the
    reconstruction are genuinely 3D. Anatomy is a digital phantom, like the 2D slice.
    """
    ax = np.linspace(-fov_mm / 2, fov_mm / 2, n) if axis is None else axis
    n = len(ax)
    X, Y, Z = np.meshgrid(ax, ax, ax, indexing="ij")
    zc = 0.84  # z semi-axis relative to the anterior-posterior semi-axis

    def ellipsoid(a, b, c, cx=0.0, cy=0.0, cz=0.0):
        return ((X - cx) / a) ** 2 + ((Y - cy) / b) ** 2 + ((Z - cz) / c) ** 2 <= 1.0

    lab = np.zeros((n, n, n), dtype=np.int32)
    for key, (a, b) in (("muscle", (72, 88)), ("fat", (69.5, 85.5)), ("skull", (67, 83)),
                        ("csf", (61, 77)), ("grey", (59, 75))):
        lab[ellipsoid(a, b, b * zc)] = LAB[key]
    brain = ellipsoid(54, 70, 70 * zc)
    lab[brain] = LAB["white"]
    az = np.arctan2(Y, X)
    el = np.arctan2(Z, np.hypot(X, Y))
    re = np.sqrt((X / 56.5) ** 2 + (Y / 72.5) ** 2 + (Z / (72.5 * zc)) ** 2)
    fold = (np.cos(13 * az + 0.4) + 0.6 * np.cos(21 * az + 1.9) + 0.4 * np.cos(8 * az - 0.7)
            + 0.55 * np.cos(11 * el + 0.9))
    lab[(fold > 1.2) & (re > 0.83) & (re < 1.03) & brain] = LAB["csf"]
    vent = (ellipsoid(7, 21, 13, cx=-8, cy=6, cz=6) | ellipsoid(7, 21, 13, cx=8, cy=6, cz=6)
            | ellipsoid(2.2, 13, 9, cx=0, cy=2, cz=-4))
    lab[vent & brain] = LAB["csf"]
    dgm = ellipsoid(9, 12, 10, cx=-17, cy=-2, cz=-6) | ellipsoid(9, 12, 10, cx=17, cy=-2, cz=-6)
    lab[dgm & brain & (lab == LAB["white"])] = LAB["grey"]
    return lab


def render_volume_gif(recon: np.ndarray, lab: np.ndarray, fov_mm: float, out_gif: Path,
                      lines: list, seconds: float = 9.0, fps: int = 10) -> None:
    """3D GIF of the reconstructed VOLUME: an axial slice of the reconstruction sweeping
    through the head inside the phantom's skin surface, with a turntable camera. The slice
    position and camera are display choices; every grey level is reconstructed data."""
    import pyvista as pv
    sys.path.insert(0, str(REPO_ROOT / "tools" / "viz"))
    from trech_viz.animate import write_gif

    n = recon.shape[0]
    spacing = fov_mm / n               # scanner_axis pixels: centre j at (j - n/2) * fov / n
    grid = pv.ImageData(dimensions=recon.shape, spacing=(spacing,) * 3,
                        origin=(-fov_mm / 2,) * 3)
    grid.point_data["recon"] = recon.flatten(order="F")
    grid.point_data["head"] = (lab != LAB["air"]).astype(np.float32).flatten(order="F")
    skin = grid.contour([0.5], scalars="head")
    plotter = pv.Plotter(off_screen=True, window_size=(960, 720))
    plotter.set_background("#080a11", top="#161b2a")
    plotter.add_mesh(skin, color="#d8b8a0", opacity=0.13, smooth_shading=True)
    # A fixed coronal plane of the same reconstruction (behind the centre, facing the camera),
    # so the axial sweep in front of it reads as a volume.
    coronal = grid.slice(normal="y", origin=(0.0, 20.0, 0.0))
    plotter.add_mesh(coronal, scalars="recon", cmap="gray", clim=(0.0, 1.0),
                     show_scalar_bar=False, lighting=False, opacity=0.85)
    zmax = 0.80 * 88 * 0.84
    frames = max(2, int(seconds * fps))
    images = []
    slice_actor = None
    for i in range(frames):
        phase = i / (frames - 1)
        z = -zmax * np.cos(2 * np.pi * phase)          # bottom -> top -> bottom
        if slice_actor is not None:
            plotter.remove_actor(slice_actor)
        cut = grid.slice(normal="z", origin=(0.0, 0.0, float(z)))
        slice_actor = plotter.add_mesh(cut, scalars="recon", cmap="gray", clim=(0.0, 1.0),
                                       show_scalar_bar=False, lighting=False)
        angle = np.deg2rad(-35 + 70 * phase)
        dist = 3.3 * fov_mm
        plotter.camera.focal_point = (0.0, 0.0, 0.0)
        plotter.camera.position = (dist * np.sin(angle) * 0.9, -dist * np.cos(angle) * 0.9,
                                   dist * 0.55)
        plotter.camera.up = (0.0, 0.0, 1.0)
        plotter.camera.view_angle = 24.0
        plotter.remove_actor("hud")
        plotter.add_text("\n".join(lines + [f"axial slice z = {z:+.1f} mm (reconstructed volume)"]),
                         position="upper_left", font_size=12, color="#f4d6af", name="hud")
        plotter.render()
        images.append(np.ascontiguousarray(plotter.screenshot(return_img=True)[:, :, :3]))
    plotter.close()
    out_gif.parent.mkdir(parents=True, exist_ok=True)
    write_gif(str(out_gif), images, fps)
    print(f"wrote {out_gif}")


def encoding(n: int, fov_mm: float, protocol: dict = PROTOCOL) -> dict:
    """Gradients and sample times of an n-sample Cartesian protocol over `fov_mm`.

    The readout gradient is chosen so one dwell advances k by 1/FOV
    (gamma_bar * Gx * dwell * FOV = 1), and the phase-encode step so one step of
    duration tau does the same (gamma_bar * dGy * tau * FOV = 1)."""
    fov = fov_mm * 1e-3
    dwell = 1.0 / protocol["readout_bandwidth_hz"]
    tau = protocol["phase_encode_ms"] * 1e-3
    gx = 1.0 / (GAMMA_BAR_HZ_PER_T * dwell * fov)          # T/m
    dg = 1.0 / (GAMMA_BAR_HZ_PER_T * tau * fov)            # T/m per phase-encode step
    steps = np.arange(n) - n / 2
    return {
        "n": n, "fov_mm": fov_mm, "dwell_s": dwell, "tau_s": tau, "gx_t_per_m": gx,
        "phase_step_t_per_m": dg,
        "readout_times_s": protocol["echo_time_ms"] * 1e-3 + steps * dwell,
        "readout_steps": steps, "phase_steps": steps,
    }


def encoding_matrix(k_per_m: np.ndarray, positions_mm: np.ndarray) -> np.ndarray:
    """E[k, x] = exp(-2 pi i k x): the phase each voxel's magnetization has accrued."""
    return np.exp(-2j * np.pi * np.outer(k_per_m, positions_mm * 1e-3))


def receiver_noise_sigma(peak: float, n: int, dims: int, protocol: dict = PROTOCOL) -> float:
    """Receiver noise per sample and per component (real, imaginary) for an n-pixel-wide grid.

    One receiver sampling at one readout bandwidth adds the same noise to every sample, whatever
    the trajectory, so the Cartesian and radial acquisitions of a comparison share this level. 2D:
    noise_fraction x the peak sample. 3D: scaled by 240 / sqrt(n^3), which keeps the 2D image-domain
    SNR (240^2 samples) for an n^3 Cartesian volume (sigma_img = sigma_k / sqrt(N)). A radial
    acquisition takes more samples than n^D at this level, as a longer scan would."""
    scale = 1.0 if dims == 2 else 240.0 / np.sqrt(float(n) ** 3)
    return float(protocol["noise_fraction"] * peak * scale)


def receive(samples: np.ndarray, decay: np.ndarray, n: int, dims: int, protocol: dict = PROTOCOL,
            seed: int = RECEIVER_SEED) -> np.ndarray:
    """What the receiver records of noise-free `samples` of an n-pixel-wide grid: the uniform readout
    `decay` (shaped to broadcast) and fixed-seed complex noise (`receiver_noise_sigma`)."""
    samples = samples * decay
    noise = receiver_noise_sigma(np.abs(samples).max(), n, dims, protocol)
    rng = np.random.default_rng(seed)
    return samples + noise * (rng.standard_normal(samples.shape) + 1j * rng.standard_normal(samples.shape))


def readout_decay(times_s: np.ndarray, protocol: dict = PROTOCOL) -> np.ndarray:
    return np.exp(-times_s / (protocol["readout_decay_ms"] * 1e-3))


def encode_cartesian(rho: np.ndarray, fov_mm: float, n: int, protocol: dict = PROTOCOL,
                     gradient_scale: float = 1.0) -> np.ndarray:
    """Noise- and decay-free spin-warp samples: 2D S[phase n, readout m], 3D S[readout m, phase p, q]."""
    enc = encoding(n, fov_mm, protocol)
    pos = scanner_axis(n, fov_mm, rho.shape[0] // n)
    gamma = GAMMA_BAR_HZ_PER_T * gradient_scale
    kx = gamma * enc["gx_t_per_m"] * enc["readout_steps"] * enc["dwell_s"]
    kp = gamma * enc["phase_step_t_per_m"] * enc["phase_steps"] * enc["tau_s"]
    ex = encoding_matrix(kx, pos)
    ep = encoding_matrix(kp, pos)
    if rho.ndim == 2:          # [y, x]
        return ep @ rho @ ex.T
    k = np.tensordot(ex, rho, axes=(1, 0))             # [m, y, z]
    k = np.tensordot(k, ep, axes=(1, 1))               # [m, z, p]
    return np.tensordot(k, ep, axes=(1, 1))            # [m, p, q]


def acquire(rho: np.ndarray, fov_mm: float, n: int, protocol: dict = PROTOCOL,
            gradient_scale: float = 1.0, seed: int = RECEIVER_SEED) -> np.ndarray:
    """Spin-warp acquisition of a 2D [y, x] or 3D [x, y, z] proton-density object.

    `rho` is sampled on scanner_axis(n, fov_mm, oversample) along every axis. 2D: x is read out
    (Gx on during sampling) and y is phase encoded (Gy stepped for tau before each line). 3D: x
    is read out and y, z are phase encoded. Each sample is the explicit voxel sum
    sum rho * exp(-2 pi i gamma_bar (Gx x t + Gy_n y tau [+ Gz_q z tau])), times the uniform
    readout decay exp(-t / T2*), plus fixed-seed complex receiver noise. `gradient_scale` makes
    the physical gradients differ from the nominal ones the reconstruction assumes."""
    decay = readout_decay(encoding(n, fov_mm, protocol)["readout_times_s"], protocol)
    along_readout = decay[None, :] if rho.ndim == 2 else decay[:, None, None]
    return receive(encode_cartesian(rho, fov_mm, n, protocol, gradient_scale), along_readout, n, rho.ndim,
                   protocol, seed)


def reconstruct(k: np.ndarray) -> np.ndarray:
    """Inverse FFT on the nominal encoding grid (k = (index - n/2) / FOV) -> magnitude image on
    scanner_axis pixels, normalised to its maximum. 3D output is [x, y, z]; 2D is [y, x]."""
    recon = np.abs(np.fft.fftshift(np.fft.ifftn(np.fft.ifftshift(k))))
    m = recon.max()
    return recon / m if m > 0 else recon


def radial_encoding(
    n: int, fov_mm: float, protocol: dict = PROTOCOL
) -> tuple[np.ndarray, np.ndarray, np.ndarray, float]:
    """Full spokes through the echo, with (kx, ky) in cycles per metre."""
    if n < 8 or n % 2:
        raise ValueError("radial grid size must be an even integer of at least 8")
    if not np.isfinite(fov_mm) or fov_mm <= 0:
        raise ValueError("radial field of view must be finite and positive")
    echo_s = protocol["echo_time_ms"] * 1e-3
    if echo_s < n / (2 * protocol["readout_bandwidth_hz"]):
        raise ValueError("radial readout would start before excitation at this grid size")
    enc = encoding(n, fov_mm, protocol)
    # Use both Nyquist endpoints and round up to an even spoke count so x and y are sampled.
    steps = np.arange(-n // 2, n // 2 + 1)
    spokes = 2 * int(np.ceil(np.pi * n / 4))
    angles = np.arange(spokes) * np.pi / spokes
    directions = np.column_stack((np.cos(angles), np.sin(angles)))
    k_step = GAMMA_BAR_HZ_PER_T * enc["gx_t_per_m"] * enc["dwell_s"]
    kxy = directions[:, None, :] * (k_step * steps)[None, :, None]
    weights = np.abs(steps).astype(float)
    weights[n // 2] = 0.25  # integral of |r| over the central interval of width one
    weights[[0, -1]] *= 0.5
    times = echo_s + steps * enc["dwell_s"]
    return kxy, weights, times, enc["gx_t_per_m"]


def _components(dims: int) -> tuple:
    """The k component each image axis pairs with: [y, x] images in 2D, [x, y, z] volumes in 3D."""
    return (1, 0) if dims == 2 else (0, 1, 2)


def _check_method(method: str) -> None:
    if method not in RADIAL_METHODS:
        raise ValueError(f"radial method must be one of {RADIAL_METHODS}, got {method!r}")


def encode_radial(rho: np.ndarray, axis_mm: np.ndarray, k_per_m: np.ndarray,
                  method: str = "nufft") -> np.ndarray:
    """Noise- and decay-free radial samples sum_j rho_j exp(-2 pi i k . r_j) of a 2D [y, x] or 3D
    [x, y, z] object on `axis_mm`, shaped like the spokes. "direct" sums every voxel explicitly;
    "nufft" computes the same sums with the gridded non-uniform FFT (mr_nufft)."""
    _check_method(method)
    if method == "nufft":
        return RadialNufft(k_per_m, axis_mm, _components(rho.ndim)).forward(rho)
    samples = np.empty(k_per_m.shape[:-1], dtype=complex)
    for index, spoke in enumerate(k_per_m):
        ex = encoding_matrix(spoke[:, 0], axis_mm)
        ey = encoding_matrix(spoke[:, 1], axis_mm)
        if rho.ndim == 2:
            samples[index] = np.einsum("sx,sx->s", ey @ rho, ex)
        else:
            ez = encoding_matrix(spoke[:, 2], axis_mm)
            partial = np.tensordot(ex, rho, axes=(1, 0))            # [s, y, z]
            partial = np.einsum("syz,sy->sz", partial, ey)
            samples[index] = np.einsum("sz,sz->s", partial, ez)
    return samples


def acquire_radial(rho: np.ndarray, axis_mm: np.ndarray, kxy: np.ndarray,
                   times_s: np.ndarray, protocol: dict = PROTOCOL, seed: int = RECEIVER_SEED,
                   method: str = "nufft") -> np.ndarray:
    """Acquire each radial sample by Fourier encoding of the [y, x] object (`encode_radial`)."""
    samples = encode_radial(rho, axis_mm, kxy, method)
    samples *= np.exp(-times_s / (protocol["readout_decay_ms"] * 1e-3))
    rng = np.random.default_rng(seed)
    noise = protocol["noise_fraction"] * np.abs(samples).max()
    return samples + noise * (rng.standard_normal(samples.shape) + 1j * rng.standard_normal(samples.shape))


def reconstruct_radial(samples: np.ndarray, kxy: np.ndarray, weights: np.ndarray,
                       axis_mm: np.ndarray, method: str = "nufft") -> np.ndarray:
    """Density-compensated adjoint on the scanner grid, returned as a normalised magnitude."""
    return normalised_magnitude(radial_normal_adjoint(samples * weights, kxy, axis_mm, method))


def radial_normal_adjoint(samples: np.ndarray, k_per_m: np.ndarray, axis_mm: np.ndarray,
                          method: str = "nufft") -> np.ndarray:
    """E^H y for 2D ([y, x], k = (kx, ky)) or 3D ([x, y, z]) radial samples, unweighted and complex.

    E is the scanner-grid encoding E[s, j] = exp(-2 pi i k_s . x_j) of `encoding_matrix`;
    "nufft" applies its adjoint with the gridded non-uniform FFT, "direct" sums it explicitly."""
    _check_method(method)
    dims = k_per_m.shape[-1]
    if method == "nufft":
        return RadialNufft(k_per_m, axis_mm, _components(dims)).adjoint(samples)
    size = axis_mm.size
    image = np.zeros((size,) * dims, dtype=complex)
    for signal, spoke in zip(samples, k_per_m):
        e = [encoding_matrix(spoke[:, d], axis_mm).conj() for d in range(dims)]
        if dims == 2:
            image += e[1].T @ (signal[:, None] * e[0])
        else:
            image += np.tensordot((e[0] * signal[:, None])[:, :, None] * e[1][:, None, :], e[2], axes=(0, 0))
    return image


def radial_toeplitz_kernel(k_per_m: np.ndarray, axis_mm: np.ndarray, method: str = "nufft") -> np.ndarray:
    """Spectrum of E^H E embedded in a circulant of twice the grid along every axis.

    (E^H E)[j, l] = sum_s exp(2 pi i k_s . (x_j - x_l)) depends only on j - l on a uniform grid,
    so it is a Toeplitz operator T(j - l) with lags -(n-1)..n-1. Placing T at those lags (mod 2n)
    in a (2n)^D array makes it a circular convolution that equals E^H E exactly on the zero-padded
    image, so one forward and one inverse FFT apply E^H E (the Toeplitz embedding of non-uniform
    least squares). T itself is E^H applied to unit samples on the lag grid (by `method`)."""
    dims = k_per_m.shape[-1]
    size = axis_mm.size
    step = axis_mm[1] - axis_mm[0]
    lags = np.arange(-(size - 1), size)
    kernel = radial_normal_adjoint(np.ones(k_per_m.shape[:-1]), k_per_m, lags * step, method)
    circulant = np.zeros((2 * size,) * dims, dtype=complex)
    index = lags % (2 * size)
    circulant[np.ix_(*([index] * dims))] = kernel
    return np.fft.fftn(circulant)


def least_squares_image(rhs: np.ndarray, normal: Callable[[np.ndarray], np.ndarray], samples: np.ndarray,
                        noise_sigma: float, max_iterations: int = 200) -> tuple[np.ndarray, dict]:
    """Conjugate gradients on E^H E x = E^H y (`rhs`), with `normal` applying E^H E.

    Least squares without density weights is the maximum-likelihood image for the white receiver
    noise, and conjugate gradients regularise by stopping early: the iteration stops by the
    discrepancy principle, as soon as the data residual |E x - y|^2 falls to the expected noise energy
    2 sigma^2 per complex sample (`noise_sigma` per component, the level the protocol declares),
    and never uses the object. Returns the normalised magnitude and the stopping record."""
    data_energy = float(np.vdot(samples, samples).real)
    noise_energy = 2.0 * noise_sigma ** 2 * samples.size
    x = np.zeros_like(rhs)
    residual = rhs.copy()
    direction = residual.copy()
    rr = float(np.vdot(residual, residual).real)
    iterations, misfit, stopped = 0, data_energy, "no signal"
    while rr > 0.0 and iterations < max_iterations:
        applied = normal(direction)
        alpha = rr / float(np.vdot(direction, applied).real)
        x = x + alpha * direction
        residual = residual - alpha * applied
        iterations += 1
        # |E x - y|^2 = x^H E^H E x - 2 Re x^H E^H y + |y|^2, with E^H E x = rhs - residual.
        misfit = float(np.vdot(x, rhs - residual).real - 2.0 * np.vdot(x, rhs).real) + data_energy
        if misfit <= noise_energy:
            stopped = "discrepancy"
            break
        rr_next = float(np.vdot(residual, residual).real)
        direction = residual + (rr_next / rr) * direction
        rr = rr_next
    else:
        if rr > 0.0:
            stopped = "max_iterations"
    record = {"iterations": iterations, "stopped_by": stopped,
              "residual_to_noise": misfit / noise_energy if noise_energy > 0 else None}
    return normalised_magnitude(x), record


def normalised_magnitude(image: np.ndarray) -> np.ndarray:
    magnitude = np.abs(image)
    peak = magnitude.max()
    return magnitude / peak if peak > 0 else magnitude


def reconstruct_radial_iterative(samples: np.ndarray, k_per_m: np.ndarray, axis_mm: np.ndarray,
                                 noise_sigma: float, max_iterations: int = 200,
                                 method: str = "nufft") -> tuple[np.ndarray, dict]:
    """Least-squares radial reconstruction (`least_squares_image`), with E^H E applied through
    `radial_toeplitz_kernel` (two FFTs of (2n)^D per iteration)."""
    dims = k_per_m.shape[-1]
    size = axis_mm.size
    rhs = radial_normal_adjoint(samples, k_per_m, axis_mm, method)
    spectrum = radial_toeplitz_kernel(k_per_m, axis_mm, method)
    crop = (slice(0, size),) * dims

    def normal(x: np.ndarray) -> np.ndarray:
        padded = np.zeros((2 * size,) * dims, dtype=complex)
        padded[crop] = x
        return np.fft.ifftn(spectrum * np.fft.fftn(padded))[crop]

    return least_squares_image(rhs, normal, samples, noise_sigma, max_iterations)


def radial_noise_sigma(samples: np.ndarray, dims: int = 2, protocol: dict = PROTOCOL,
                       grid: Optional[int] = None) -> float:
    """The receiver noise per component the protocol declares for `dims`-dimensional radial
    samples [spokes, n + 1] of an n-wide grid (`receiver_noise_sigma` of their peak). Spiral
    readouts have another length, so their grid n is given as `grid`."""
    return receiver_noise_sigma(np.abs(samples).max(), grid or samples.shape[-1] - 1, dims, protocol)


def within_sphere(k: np.ndarray) -> np.ndarray:
    """Cartesian k-space [m, p, q] (index - n/2 per axis) keeping only the samples no further from
    the centre than n/2 steps: the ball the 3D radial spokes cover. The cube's corners beyond it
    hold 48% of the Cartesian samples."""
    n = k.shape[0]
    steps = np.arange(n) - n // 2
    radius2 = steps[:, None, None] ** 2 + steps[None, :, None] ** 2 + steps[None, None, :] ** 2
    return np.where(radius2 <= (n / 2) ** 2, k, 0.0)


def radial_encoding_record(rho: np.ndarray, fine_axis: np.ndarray, axis: np.ndarray,
                           k_per_m: np.ndarray, method: str, spokes: int = 4,
                           indices: Optional[np.ndarray] = None) -> dict:
    """How a comparison encoded its samples and, for the NUFFT, its measured error.

    The NUFFT is checked on every run against the direct sums it replaces, on `spokes` spokes
    spread over the trajectory (or the given spoke `indices`): the noise-free encoding of the
    object, and E^H applied to those samples on the scanner grid. Errors are relative to the
    largest direct value, so the checked spokes should include one through the echo (k = 0)."""
    if method == "direct":
        return {"method": "direct", "description": "explicit voxel sums"}
    chosen = (np.unique(np.asarray(indices, dtype=int)) if indices is not None else
              np.unique(np.linspace(0, k_per_m.shape[0] - 1, spokes).round().astype(int)))
    subset = k_per_m[chosen]
    direct = encode_radial(rho, fine_axis, subset, "direct")
    gridded = encode_radial(rho, fine_axis, subset, "nufft")
    back = radial_normal_adjoint(direct, subset, axis, "direct")
    back_gridded = radial_normal_adjoint(direct, subset, axis, "nufft")
    return {
        "method": "nufft", "description": "gridded non-uniform FFT (Kaiser-Bessel interpolation)",
        "kernel_width": DEFAULT_WIDTH, "oversampling": DEFAULT_OVERSAMPLING,
        "check": {"spokes": [int(i) for i in chosen],
                  "encode_max_relative_error": float(np.abs(gridded - direct).max() / np.abs(direct).max()),
                  "adjoint_max_relative_error": float(np.abs(back_gridded - back).max() / np.abs(back).max())},
    }


def radial_comparison(n: int, fov_mm: float, proton: dict, ref: float, archive: Path,
                      method: str = "nufft") -> dict:
    kxy, weights, times, gradient = radial_encoding(n, fov_mm)
    over = PROTOCOL["object_oversample"]
    fine_axis = scanner_axis(n, fov_mm, over)
    lab = build_phantom(n, fov_mm, axis=fine_axis)
    rho = np.array([proton.get(LAB_TISSUE[i], 0.0) / ref for i in range(len(LAB))])[lab]
    axis = scanner_axis(n, fov_mm)
    samples = acquire_radial(rho, fine_axis, kxy, times, method=method)
    recon = reconstruct_radial(samples, kxy, weights, axis, method)
    iterative, solve = reconstruct_radial_iterative(samples, kxy, axis, radial_noise_sigma(samples), method=method)
    truth = block_mean(rho, over)
    np.savez_compressed(archive, reconstruction=recon, phantom=truth, axis_mm=axis,
                        kxy_per_m=kxy, samples=samples, radial_weights=weights, readout_times_s=times,
                        iterative_reconstruction=iterative, encoding_method=method)
    return {
        "role": "validation", "trajectory": "2D full radial spokes",
        "reconstruction": "density-compensated adjoint", "grid": n, "object_grid": n * over,
        "encoding": radial_encoding_record(rho, fine_axis, axis, kxy, method),
        "fov_mm": fov_mm, "spokes": int(kxy.shape[0]), "samples_per_spoke": int(kxy.shape[1]),
        "readout_gradient_mt_per_m": gradient * 1e3, "gamma_bar_hz_per_t": GAMMA_BAR_HZ_PER_T,
        "readout_bandwidth_hz": PROTOCOL["readout_bandwidth_hz"], "echo_time_ms": PROTOCOL["echo_time_ms"],
        "readout_decay_ms": PROTOCOL["readout_decay_ms"], "noise_fraction": PROTOCOL["noise_fraction"],
        "receiver_seed": RECEIVER_SEED,
        "recon_phantom_corr": float(np.corrcoef(truth.ravel(), recon.ravel())[0, 1]),
        "iterative": dict(solve, reconstruction="Toeplitz conjugate-gradient least squares",
                          phantom_corr=float(np.corrcoef(truth.ravel(), iterative.ravel())[0, 1])),
        "archive": archive.name,
    }


def radial_encoding_3d(
    n: int, fov_mm: float, protocol: dict = PROTOCOL
) -> tuple[np.ndarray, np.ndarray, np.ndarray, float]:
    """Full 3D radial ("kooshball") spokes through the echo, with (kx, ky, kz) in cycles per metre.

    Spoke directions cover the upper hemisphere with equal area each (a golden-angle spiral:
    uniform cos(polar angle), azimuth stepped by the golden angle); every full spoke also samples
    the opposite direction. ceil(pi n^2 / 2) spokes put adjacent spokes one k-space step apart at
    the Nyquist radius n/2, the 3D counterpart of the 2D comparison's pi n / 2. The sampling
    density of full spokes falls as 1/r^2, so the density compensation is r^2, with the centre
    weighted by the volume of the central sphere of diameter one shared by every spoke (1/12)."""
    if n < 8 or n % 2:
        raise ValueError("radial grid size must be an even integer of at least 8")
    if not np.isfinite(fov_mm) or fov_mm <= 0:
        raise ValueError("radial field of view must be finite and positive")
    echo_s = protocol["echo_time_ms"] * 1e-3
    if echo_s < n / (2 * protocol["readout_bandwidth_hz"]):
        raise ValueError("radial readout would start before excitation at this grid size")
    enc = encoding(n, fov_mm, protocol)
    steps = np.arange(-n // 2, n // 2 + 1)
    spokes = int(np.ceil(np.pi * n * n / 2))
    index = np.arange(spokes)
    cos_polar = (index + 0.5) / spokes
    sin_polar = np.sqrt(1.0 - cos_polar ** 2)
    azimuth = index * np.pi * (3.0 - np.sqrt(5.0))
    directions = np.column_stack((sin_polar * np.cos(azimuth), sin_polar * np.sin(azimuth), cos_polar))
    k_step = GAMMA_BAR_HZ_PER_T * enc["gx_t_per_m"] * enc["dwell_s"]
    kxyz = directions[:, None, :] * (k_step * steps)[None, :, None]
    weights = (steps ** 2).astype(float)
    weights[n // 2] = 1.0 / 12.0  # integral of r^2 over the central interval of width one
    weights[[0, -1]] *= 0.5
    times = echo_s + steps * enc["dwell_s"]
    return kxyz, weights, times, enc["gx_t_per_m"]


def acquire_radial_3d(rho: np.ndarray, axis_mm: np.ndarray, kxyz: np.ndarray,
                      times_s: np.ndarray, protocol: dict = PROTOCOL,
                      seed: int = RECEIVER_SEED, method: str = "nufft",
                      grid: Optional[int] = None) -> np.ndarray:
    """Acquire each 3D radial or spiral sample by Fourier encoding of the [x, y, z] object
    (`encode_radial`). `grid` is the scanner grid n; a full spoke of n + 1 samples implies it.

    The receiver noise is the Cartesian 3D acquisition's per-sample level on the same grid
    (`receiver_noise_sigma`; until 2026-12-16 it omitted the 3D scale, about 4x the Cartesian
    noise per sample at 96^3)."""
    return receive(encode_radial(rho, axis_mm, kxyz, method), readout_decay(times_s, protocol),
                   grid or kxyz.shape[1] - 1, 3, protocol, seed)


def reconstruct_radial_3d(samples: np.ndarray, kxyz: np.ndarray, weights: np.ndarray,
                          axis_mm: np.ndarray, method: str = "nufft") -> np.ndarray:
    """Density-compensated 3D adjoint on the scanner grid ([x, y, z]), as a normalised magnitude."""
    return normalised_magnitude(radial_normal_adjoint(samples * weights, kxyz, axis_mm, method))


def radial_comparison_3d(n: int, fov_mm: float, proton: dict, ref: float, archive: Path,
                         method: str = "nufft") -> dict:
    """The volumetric phantom acquired along 3D radial spokes and reconstructed by the adjoint."""
    kxyz, weights, times, gradient = radial_encoding_3d(n, fov_mm)
    over = PROTOCOL["object_oversample"]
    fine_axis = scanner_axis(n, fov_mm, over)
    lab = build_phantom_3d(n, fov_mm, axis=fine_axis)
    rho = np.array([proton.get(LAB_TISSUE[i], 0.0) / ref for i in range(len(LAB))])[lab]
    axis = scanner_axis(n, fov_mm)
    samples = acquire_radial_3d(rho, fine_axis, kxyz, times, method=method)
    recon = reconstruct_radial_3d(samples, kxyz, weights, axis, method)
    iterative, solve = reconstruct_radial_iterative(samples, kxyz, axis, radial_noise_sigma(samples, 3),
                                                    method=method)
    truth = block_mean(rho, over)
    # The Cartesian 3D acquisition of the same object on the same grid, for scale, and the same
    # samples restricted to the ball the spokes cover, which separates what the radial coverage
    # loses from what its reconstruction loses.
    cartesian_k = acquire(rho, fov_mm, n)
    cartesian = reconstruct(cartesian_k)
    cartesian_ball = reconstruct(within_sphere(cartesian_k))
    np.savez_compressed(archive, reconstruction=recon, phantom=truth, axis_mm=axis,
                        kxyz_per_m=kxyz, samples=samples, radial_weights=weights,
                        readout_times_s=times, cartesian_reconstruction=cartesian,
                        cartesian_within_sphere_reconstruction=cartesian_ball,
                        iterative_reconstruction=iterative, encoding_method=method)
    return {
        "role": "validation", "trajectory": "3D full radial spokes (golden-angle hemisphere)",
        "reconstruction": "density-compensated adjoint", "grid": n, "object_grid": n * over,
        "encoding": radial_encoding_record(rho, fine_axis, axis, kxyz, method),
        "fov_mm": fov_mm, "spokes": int(kxyz.shape[0]), "samples_per_spoke": int(kxyz.shape[1]),
        "samples": int(samples.size), "cartesian_samples": int(n ** 3),
        "readout_gradient_mt_per_m": gradient * 1e3, "gamma_bar_hz_per_t": GAMMA_BAR_HZ_PER_T,
        "readout_bandwidth_hz": PROTOCOL["readout_bandwidth_hz"], "echo_time_ms": PROTOCOL["echo_time_ms"],
        "readout_decay_ms": PROTOCOL["readout_decay_ms"], "noise_fraction": PROTOCOL["noise_fraction"],
        "receiver_seed": RECEIVER_SEED,
        "recon_phantom_corr": float(np.corrcoef(truth.ravel(), recon.ravel())[0, 1]),
        "cartesian_phantom_corr": float(np.corrcoef(truth.ravel(), cartesian.ravel())[0, 1]),
        "cartesian_within_sphere_corr": float(np.corrcoef(truth.ravel(), cartesian_ball.ravel())[0, 1]),
        "receiver_noise_sigma": radial_noise_sigma(samples, 3),
        "iterative": dict(solve, reconstruction="Toeplitz conjugate-gradient least squares",
                          phantom_corr=float(np.corrcoef(truth.ravel(), iterative.ravel())[0, 1])),
        "archive": archive.name,
    }


def _partition_kz(n: int, fov_mm: float, protocol: dict) -> np.ndarray:
    """The Cartesian phase-encode positions along z: (q - n/2) / FOV in cycles per metre."""
    enc = encoding(n, fov_mm, protocol)
    return GAMMA_BAR_HZ_PER_T * enc["phase_step_t_per_m"] * enc["phase_steps"] * enc["tau_s"]


def _stack(kxy: np.ndarray, kz: np.ndarray, turn: float) -> np.ndarray:
    """[partition x shot, sample, 3]: the in-plane shots repeated on every partition, partition q
    turned by q x `turn` radians about kz (0 keeps the same angles everywhere)."""
    shots = kxy.shape[0]
    kxyz = np.empty((kz.size * shots, kxy.shape[1], 3))
    for q in range(kz.size):
        block = kxyz[q * shots:(q + 1) * shots]
        if turn == 0.0 or q == 0:
            block[..., :2] = kxy
        else:
            c, sn = np.cos(q * turn), np.sin(q * turn)
            block[..., 0] = c * kxy[..., 0] - sn * kxy[..., 1]
            block[..., 1] = sn * kxy[..., 0] + c * kxy[..., 1]
        block[..., 2] = kz[q]
    return kxyz


def _check_stack(rotation: str, acceleration: float) -> None:
    if rotation not in PARTITION_ROTATIONS:
        raise ValueError(f"partition rotation must be one of {PARTITION_ROTATIONS}, got {rotation!r}")
    if not np.isfinite(acceleration) or acceleration < 1.0:
        raise ValueError("stack acceleration must be a finite factor of at least 1")


def stack_of_stars_encoding(
    n: int, fov_mm: float, protocol: dict = PROTOCOL, rotation: str = "aligned", acceleration: float = 1.0
) -> tuple[np.ndarray, np.ndarray, np.ndarray, float]:
    """Stack-of-stars: the 2D comparison's radial spokes in (kx, ky) on n Cartesian kz partitions.

    Each partition is phase encoded along z exactly as the Cartesian 3D acquisition encodes it
    (Gz stepped for tau: kz = (q - n/2) / FOV, q = 0..n-1), then read out along every in-plane
    spoke of `radial_encoding` (2 ceil(pi n / 4) spokes of n + 1 samples through the echo).
    Samples are partition-major ([q * spokes + s]) with (kx, ky, kz) in cycles per metre. The
    sampling density is the 2D radial one in-plane and uniform along kz, so the density
    compensation is the 2D |r| weight of each spoke sample. The coverage is the cylinder
    kx^2 + ky^2 <= (n/2)^2 over the whole kz range (`within_cylinder`), pi/4 of the Cartesian cube
    against pi/6 for a kooshball.

    `rotation` "aligned" keeps the spoke angles on every partition; "golden" turns each partition by
    the golden angle (pi / golden ratio, 111.25 degrees) from the one before, so neighbouring
    partitions sample different angles. `acceleration` R keeps 1/R of the spokes, evenly spread."""
    _check_stack(rotation, acceleration)
    kxy, weights, times, gradient = radial_encoding(n, fov_mm, protocol)
    if acceleration > 1.0:
        spokes = max(1, int(round(kxy.shape[0] / acceleration)))
        angles = np.arange(spokes) * np.pi / spokes
        along = kxy[0, :, 0]  # spoke 0 lies on kx
        kxy = np.stack((np.outer(np.cos(angles), along), np.outer(np.sin(angles), along)), axis=-1)
    turn = np.pi / GOLDEN_RATIO if rotation == "golden" else 0.0
    return _stack(kxy, _partition_kz(n, fov_mm, protocol), turn), weights, times, gradient


def spiral_encoding(
    n: int, fov_mm: float, protocol: dict = PROTOCOL, spiral: dict = SPIRAL, interleaves: Optional[int] = None
) -> tuple[np.ndarray, np.ndarray, np.ndarray, dict]:
    """Interleaved Archimedean spirals from the centre of k-space out to its edge, as fast as the
    gradient system allows.

    k(theta) = lambda theta e^(i theta) with lambda = interleaves / (2 pi FOV): the N interleaves are
    turned by 2 pi / N, so neighbouring arms lie 1/FOV apart radially (the Nyquist spacing) out to
    n/2 steps. The speed along the arm obeys two limits: |k'| <= gamma_bar Gx, the Cartesian
    readout gradient, so one dwell advances at most 1/FOV, and |k''| <= gamma_bar S, the slew rate.
    With arc length s and curvature kappa the acceleration splits into v dv/ds along the arm and
    v^2 kappa across it, so each arm starts at rest and speeds up by
    v dv/ds = sqrt((gamma_bar S)^2 - (v^2 kappa)^2). Without `interleaves`, the fewest that read
    out within `max_readout_ms` are used.

    Returns k [interleave, sample, 2], the density compensation per sample (the k-space area it
    stands for, in steps^2: arm spacing x the tangential path of one dwell, the centre by its
    disc), the readout times (the spiral starts at the echo time) and the gradient record."""
    if n < 8 or n % 2:
        raise ValueError("spiral grid size must be an even integer of at least 8")
    if not np.isfinite(fov_mm) or fov_mm <= 0:
        raise ValueError("spiral field of view must be finite and positive")
    if interleaves is not None and interleaves < 1:
        raise ValueError("a spiral needs at least one interleave")
    enc = encoding(n, fov_mm, protocol)
    step = 1.0 / (fov_mm * 1e-3)                       # one k-space step, 1/m
    dwell = enc["dwell_s"]
    # In k-space steps and dwells: speed limit 1, acceleration limit `slew`.
    slew = GAMMA_BAR_HZ_PER_T * spiral["max_slew_t_per_m_per_s"] * dwell ** 2 / step

    def arm(count: int) -> np.ndarray:
        """theta at every dwell, for `count` interleaves."""
        pitch = count / (2.0 * np.pi)                  # steps per radian
        end = 0.5 * n / pitch
        theta = np.linspace(0.0, 1.0, 20001) ** 2 * end  # fine at the centre, where the arm turns fastest
        path = pitch * np.sqrt(1.0 + theta ** 2)       # ds/dtheta
        curvature = (2.0 + theta ** 2) / (pitch * (1.0 + theta ** 2) ** 1.5)
        top = np.minimum(1.0, np.sqrt(slew / curvature))
        s = np.concatenate(([0.0], np.cumsum(0.5 * (path[1:] + path[:-1]) * np.diff(theta))))
        half_square = np.zeros_like(theta)             # v^2 / 2
        for i in range(theta.size - 1):
            across = 2.0 * half_square[i] * curvature[i]
            along = np.sqrt(max(0.0, slew ** 2 - across ** 2))
            half_square[i + 1] = min(half_square[i] + along * (s[i + 1] - s[i]), 0.5 * top[i + 1] ** 2)
        speed = np.sqrt(2.0 * half_square)
        # dt = 2 ds / (v0 + v1): exact for constant acceleration, finite from rest.
        t = np.concatenate(([0.0], np.cumsum(2.0 * np.diff(s) / (speed[1:] + speed[:-1]))))
        return np.interp(np.arange(int(np.floor(t[-1])) + 1), t, theta)

    longest = spiral["max_readout_ms"] * 1e-3 / dwell
    count = interleaves or 1
    theta = arm(count)
    while interleaves is None and theta.size - 1 > longest:
        count = max(count + 1, int(np.ceil(count * (theta.size - 1) / longest * 0.9)))
        theta = arm(count)
    pitch = count / (2.0 * np.pi)
    start = 2.0 * np.pi * np.arange(count) / count
    radius = pitch * theta
    kxy = np.stack((np.cos(start[:, None] + theta) * radius, np.sin(start[:, None] + theta) * radius), axis=-1)
    # Area per sample: `count` steps of radius are shared by `count` arms, so one arm owns a radial
    # width of 1 step, times the tangential path radius x d(theta) of its dwell.
    edges = np.concatenate(([0.0], 0.5 * (theta[1:] + theta[:-1]), [theta[-1]]))
    weights = radius * np.diff(edges)
    weights[0] = np.pi * (pitch * edges[1]) ** 2 / count
    path = np.linalg.norm(np.diff(kxy[0], axis=0), axis=1)
    turn = np.linalg.norm(np.diff(kxy[0], n=2, axis=0), axis=1)
    record = {
        "interleaves": int(count), "samples_per_interleaf": int(theta.size),
        "readout_ms": float((theta.size - 1) * dwell * 1e3),
        "max_gradient_mt_per_m": float(path.max() * enc["gx_t_per_m"] * 1e3),
        "max_slew_t_per_m_per_s": float(turn.max() * step / (GAMMA_BAR_HZ_PER_T * dwell ** 2)),
        "limits": {"gradient_mt_per_m": enc["gx_t_per_m"] * 1e3, "slew_t_per_m_per_s": spiral["max_slew_t_per_m_per_s"],
                   "readout_ms": spiral["max_readout_ms"]},
    }
    times = protocol["echo_time_ms"] * 1e-3 + np.arange(theta.size) * dwell
    return kxy * step, weights, times, record


def stack_of_spirals_encoding(
    n: int, fov_mm: float, protocol: dict = PROTOCOL, rotation: str = "aligned", acceleration: float = 1.0,
    spiral: dict = SPIRAL
) -> tuple[np.ndarray, np.ndarray, np.ndarray, dict]:
    """`spiral_encoding` on the n Cartesian kz partitions of `stack_of_stars_encoding`, over the
    same cylinder. "golden" turns each partition by 2 pi / golden ratio (222.5 degrees);
    `acceleration` R keeps 1/R of the interleaves, evenly spread, each unchanged."""
    _check_stack(rotation, acceleration)
    kxy, weights, times, record = spiral_encoding(n, fov_mm, protocol, spiral)
    if acceleration > 1.0:
        full = kxy.shape[0]
        kept = max(1, int(round(full / acceleration)))
        angles = 2.0 * np.pi * np.arange(kept) / kept
        c, sn = np.cos(angles)[:, None], np.sin(angles)[:, None]
        x, y = kxy[0, :, 0], kxy[0, :, 1]
        kxy = np.stack((c * x - sn * y, sn * x + c * y), axis=-1)
        record = dict(record, interleaves=kept, interleaves_at_nyquist=full)
    turn = 2.0 * np.pi / GOLDEN_RATIO if rotation == "golden" else 0.0
    return _stack(kxy, _partition_kz(n, fov_mm, protocol), turn), weights, times, record


def stack_check_spokes(n: int, spokes: int) -> np.ndarray:
    """Spokes the stack's NUFFT check compares with the direct sums: two in the echo partition
    (kz = 0, through k = 0), the first partition's first spoke and one in the last partition."""
    centre = (n // 2) * spokes
    return np.array([0, centre, centre + spokes // 2, (n - 1) * spokes + spokes // 4])


def within_cylinder(k: np.ndarray) -> np.ndarray:
    """Cartesian k-space [m, p, q] keeping only samples within n/2 steps of the kz axis: the
    cylinder a stack-of-stars covers (every kz partition, in-plane radius up to n/2). The
    cube's edges beyond it hold about 21% of the Cartesian samples."""
    n = k.shape[0]
    steps = np.arange(n) - n // 2
    radius2 = steps[:, None, None] ** 2 + steps[None, :, None] ** 2
    return np.where(radius2 <= (n / 2) ** 2, k, 0.0)


def stack_comparison(shape: str, n: int, fov_mm: float, proton: dict, ref: float, archive: Path,
                     method: str = "nufft", rotation: str = "aligned", acceleration: float = 1.0) -> dict:
    """The volumetric phantom acquired as a stack of stars or of spirals (`shape`) and reconstructed
    by the adjoint and by Toeplitz conjugate gradients, beside the Cartesian acquisition of the same
    object and that acquisition restricted to the cylinder the stack covers."""
    encode = {"stars": stack_of_stars_encoding, "spirals": stack_of_spirals_encoding}[shape]
    kxyz, weights, times, readout = encode(n, fov_mm, rotation=rotation, acceleration=acceleration)
    over = PROTOCOL["object_oversample"]
    fine_axis = scanner_axis(n, fov_mm, over)
    lab = build_phantom_3d(n, fov_mm, axis=fine_axis)
    rho = np.array([proton.get(LAB_TISSUE[i], 0.0) / ref for i in range(len(LAB))])[lab]
    axis = scanner_axis(n, fov_mm)
    # One receiver: the 3D Cartesian per-sample noise level (acquire_radial_3d).
    samples = acquire_radial_3d(rho, fine_axis, kxyz, times, method=method, grid=n)
    recon = reconstruct_radial_3d(samples, kxyz, weights, axis, method)
    sigma = radial_noise_sigma(samples, 3, grid=n)
    iterative, solve = reconstruct_radial_iterative(samples, kxyz, axis, sigma, method=method)
    truth = block_mean(rho, over)
    cartesian_k = acquire(rho, fov_mm, n)
    cartesian = reconstruct(cartesian_k)
    cartesian_cylinder = reconstruct(within_cylinder(cartesian_k))
    np.savez_compressed(archive, reconstruction=recon, phantom=truth, axis_mm=axis,
                        kxyz_per_m=kxyz, samples=samples, radial_weights=weights,
                        readout_times_s=times, cartesian_reconstruction=cartesian,
                        cartesian_within_cylinder_reconstruction=cartesian_cylinder,
                        iterative_reconstruction=iterative, encoding_method=method)
    shots = int(kxyz.shape[0]) // n
    if shape == "stars":
        described = {"trajectory": "stack of stars (2D radial spokes on Cartesian kz partitions)",
                     "spokes_per_partition": shots, "samples_per_spoke": int(kxyz.shape[1]),
                     "readout_gradient_mt_per_m": readout * 1e3}
    else:
        described = {"trajectory": "stack of spirals (2D spiral interleaves on Cartesian kz partitions)",
                     "interleaves_per_partition": shots, "samples_per_interleaf": int(kxyz.shape[1]),
                     "spiral": readout}
    return {
        "role": "validation", **described,
        "reconstruction": "density-compensated adjoint", "grid": n, "object_grid": n * over,
        "encoding": radial_encoding_record(rho, fine_axis, axis, kxyz, method,
                                           indices=stack_check_spokes(n, shots)),
        "fov_mm": fov_mm, "partitions": n, "partition_rotation": rotation, "acceleration": acceleration,
        # One excitation per shot: the scan time at a fixed repetition time.
        "excitations": int(kxyz.shape[0]), "cartesian_excitations": int(n ** 2),
        "samples": int(samples.size), "cartesian_samples": int(n ** 3),
        "gamma_bar_hz_per_t": GAMMA_BAR_HZ_PER_T,
        "readout_bandwidth_hz": PROTOCOL["readout_bandwidth_hz"], "echo_time_ms": PROTOCOL["echo_time_ms"],
        "readout_decay_ms": PROTOCOL["readout_decay_ms"], "noise_fraction": PROTOCOL["noise_fraction"],
        "receiver_seed": RECEIVER_SEED,
        "recon_phantom_corr": float(np.corrcoef(truth.ravel(), recon.ravel())[0, 1]),
        "cartesian_phantom_corr": float(np.corrcoef(truth.ravel(), cartesian.ravel())[0, 1]),
        "cartesian_within_cylinder_corr": float(np.corrcoef(truth.ravel(), cartesian_cylinder.ravel())[0, 1]),
        "receiver_noise_sigma": sigma,
        "iterative": dict(solve, reconstruction="Toeplitz conjugate-gradient least squares",
                          phantom_corr=float(np.corrcoef(truth.ravel(), iterative.ravel())[0, 1])),
        "archive": archive.name,
    }


def stack_of_stars_comparison(n: int, fov_mm: float, proton: dict, ref: float, archive: Path,
                              method: str = "nufft", rotation: str = "aligned", acceleration: float = 1.0) -> dict:
    return stack_comparison("stars", n, fov_mm, proton, ref, archive, method, rotation, acceleration)


def stack_of_spirals_comparison(n: int, fov_mm: float, proton: dict, ref: float, archive: Path,
                                method: str = "nufft", rotation: str = "aligned", acceleration: float = 1.0) -> dict:
    return stack_comparison("spirals", n, fov_mm, proton, ref, archive, method, rotation, acceleration)


def off_resonance_object(n: int, fov_mm: float, proton: dict, ref: float) -> dict:
    """The volumetric phantom with one air cavity, on the object grid, and the field error its own
    tissues cause (ppm, relative to water at the shimmed centre frequency; the magnet points along z)."""
    axis = scanner_axis(n, fov_mm, PROTOCOL["object_oversample"])
    lab = build_phantom_3d(n, fov_mm, axis=axis)
    cavity = OFF_RESONANCE["air_cavity_mm"]
    grids = np.meshgrid(axis, axis, axis, indexing="ij", sparse=True)
    lab[sum(((g - c) / a) ** 2 for g, c, a in zip(grids, cavity["centre"], cavity["semi_axes"])) <= 1.0] = LAB["air"]
    tissues = [LAB_TISSUE[i] for i in range(len(LAB))]
    rho = np.array([proton.get(t, 0.0) / ref for t in tissues])[lab]
    chi = np.array([OFF_RESONANCE["susceptibility_ppm"][t] for t in tissues])[lab]
    return {"axis_mm": axis, "lab": lab, "rho": rho,
            "field_ppm": shim(susceptibility_field_ppm(chi), rho, axis)}


def off_resonance_comparison(n: int, fov_mm: float, proton: dict, ref: float, archive: Path,
                             tesla: float = 1.5, spiral_readouts_ms: Sequence[float] = (5.0,)) -> dict:
    """Cartesian, stack-of-stars and stack-of-spirals acquisitions of one head in the field its own
    tissues disturb, against the same acquisitions in a uniform field.

    Each stack is reconstructed twice from its disturbed samples: as if the field were uniform, and
    with a field map measured by repeating the same stack at a slightly later echo. No reconstruction
    reads the true field, except `corrected_with_true_field`, which shows what a perfect map would give.
    "tissue_field" lets fat precess at water's frequency; "tissue_field_and_fat_shift" does not."""
    if not np.isfinite(tesla) or tesla <= 0:
        raise ValueError("off-resonance needs a finite positive field strength")
    thing = off_resonance_object(n, fov_mm, proton, ref)
    rho, fine, axis = thing["rho"], thing["axis_mm"], scanner_axis(n, fov_mm)
    over = PROTOCOL["object_oversample"]
    truth, lit = block_mean(rho, over), rho > 0
    hz_per_ppm = tesla * GAMMA_BAR_HZ_PER_T * 1e-6
    echo_step = 1.0 / (2.0 * OFF_RESONANCE["field_map_range_ppm"] * hz_per_ppm)
    cavity = OFF_RESONANCE["air_cavity_mm"]
    grids = np.meshgrid(axis, axis, axis, indexing="ij", sparse=True)
    near = sum((g - c) ** 2 for g, c in zip(grids, cavity["centre"])) <= OFF_RESONANCE["near_cavity_mm"] ** 2

    def score(image: np.ndarray) -> dict:
        return {"phantom_corr": float(np.corrcoef(truth.ravel(), image.ravel())[0, 1]),
                "near_cavity_corr": float(np.corrcoef(truth[near], image[near])[0, 1])}

    times_c = encoding(n, fov_mm)["readout_times_s"]
    decay_c = readout_decay(times_c)[:, None, None]
    stacks = {"stack_of_stars": stack_of_stars_encoding(n, fov_mm)}
    for readout in spiral_readouts_ms:
        stacks[f"stack_of_spirals_{readout:g}ms"] = stack_of_spirals_encoding(
            n, fov_mm, spiral=dict(SPIRAL, max_readout_ms=float(readout)))

    arrays = {"phantom": truth, "axis_mm": axis}
    uniform = {"cartesian": score(reconstruct(acquire(rho, fov_mm, n)))}
    ready = {}
    for name, (k, weights, times, _) in stacks.items():
        encoder = StackEncoder(k, fine, n)
        level = StackModel(k, axis, times, np.zeros((n,) * 3))
        samples = receive(encoder.forward(rho), readout_decay(times), n, 3)
        image, solve = least_squares_image(level.adjoint(samples), level.normal, samples,
                                           radial_noise_sigma(samples, 3, grid=n))
        uniform[name] = dict(solve, **score(image), adjoint=score(normalised_magnitude(level.adjoint(samples * weights))))
        ready[name] = (encoder, level)

    conditions = {}
    for condition, shift in (("tissue_field", 0.0), ("tissue_field_and_fat_shift", OFF_RESONANCE["fat_shift_ppm"])):
        field = hz_per_ppm * (thing["field_ppm"] + np.where(thing["lab"] == LAB["fat"], shift, 0.0))
        signal = block_mean(rho, over)
        true_map = block_mean(rho * field, over) / np.where(signal > 0, signal, 1.0)
        cartesian = reconstruct(receive(encode_off_resonance(
            lambda image: encode_cartesian(image, fov_mm, n), rho, field, times_c, 0), decay_c, n, 3))
        arrays[f"{condition}/field_hz"] = true_map
        arrays[f"{condition}/cartesian"] = cartesian
        record = {
            "field_hz": {"min": float(field[lit].min()), "max": float(field[lit].max()),
                         "rms": float(np.sqrt(np.mean(field[lit] ** 2))),
                         "within_1ppm_fraction": float(np.mean(np.abs(field[lit]) <= hz_per_ppm))},
            "cartesian": score(cartesian),
        }
        for name, (k, weights, times, _) in stacks.items():
            encoder, level = ready[name]
            echoes = [receive(encode_off_resonance(encoder.forward, rho, field, times + later),
                              readout_decay(times + later), n, 3, seed=RECEIVER_SEED + index)
                      for index, later in enumerate((0.0, echo_step))]
            measured = field_map(level.adjoint(echoes[0] * weights), level.adjoint(echoes[1] * weights), echo_step,
                                 OFF_RESONANCE["field_map_smoothing_voxels"])
            sigma = radial_noise_sigma(echoes[0], 3, grid=n)
            result = {}
            for label, model in (("uncorrected", level), ("corrected", StackModel(k, axis, times, measured)),
                                 ("corrected_with_true_field", StackModel(k, axis, times, true_map))):
                image, solve = least_squares_image(model.adjoint(echoes[0]), model.normal, echoes[0], sigma)
                result[label] = dict(solve, **score(image), segments=model.segments.count, adjoint=score(
                    normalised_magnitude(model.adjoint(echoes[0] * weights))))
                arrays[f"{condition}/{name}/{label}"] = image
            error = (measured - true_map)[truth > 0.3]
            arrays[f"{condition}/{name}/field_map_hz"] = measured
            record[name] = dict(result, field_map={"rms_error_hz": float(np.sqrt(np.mean(error ** 2))),
                                                   "median_abs_error_hz": float(np.median(np.abs(error)))})
        conditions[condition] = record
    np.savez_compressed(archive, **arrays)
    return {
        "role": "validation", "grid": n, "object_grid": n * over, "fov_mm": fov_mm, "b0_tesla": float(tesla),
        "declared": OFF_RESONANCE,
        "field_source": "dipole field of the object's own susceptibility map, after centre-frequency and linear shims",
        "echo_time_ms": PROTOCOL["echo_time_ms"], "field_map_echo_step_ms": echo_step * 1e3,
        "excitations": dict({"cartesian": n * n}, **{name: int(k.shape[0]) for name, (k, *_) in stacks.items()}),
        "field_map_excitations": {name: int(k.shape[0]) for name, (k, *_) in stacks.items()},
        "readout_ms": dict({"cartesian": float(np.ptp(times_c) * 1e3)},
                           **{name: float(np.ptp(times) * 1e3) for name, (_, _, times, _) in stacks.items()}),
        "uniform_field": uniform, "conditions": conditions, "archive": archive.name,
    }


def _pair(score: dict) -> str:
    return f"{score['phantom_corr']:.4f} / {score['near_cavity_corr']:.4f}"


def _encoding_note(radial: dict) -> str:
    check = radial["encoding"].get("check")
    if not check:
        return "direct encoding"
    return (f"NUFFT encoding (max error vs direct: samples {check['encode_max_relative_error']:.1e}, "
            f"adjoint {check['adjoint_max_relative_error']:.1e})")


def block_mean(fine: np.ndarray, oversample: int) -> np.ndarray:
    """The object at scanner resolution: the mean of each pixel's oversampled cells."""
    shape = []
    for size in fine.shape:
        shape += [size // oversample, oversample]
    return fine.reshape(shape).mean(axis=tuple(range(1, 2 * fine.ndim, 2)))


def head_semi_axes(recon: np.ndarray, axis_mm: np.ndarray, level: float) -> Dict[str, float]:
    """Half-widths (mm) of the reconstructed head along the central row (x) and column (y) of a
    [y, x] image: where the profile first rises through `level` from the background, linearly
    interpolated, averaged over both sides."""
    c = len(axis_mm) // 2

    def half_width(profile: np.ndarray) -> float:
        above = np.nonzero(profile >= level)[0]
        if len(above) == 0:
            return 0.0
        edges = []
        for i, j in ((above[0], above[0] - 1), (above[-1], above[-1] + 1)):
            if j < 0 or j >= len(profile):
                edges.append(abs(axis_mm[i]))
                continue
            f = (level - profile[j]) / (profile[i] - profile[j])
            edges.append(abs(axis_mm[j] + f * (axis_mm[i] - axis_mm[j])))
        return float(np.mean(edges))

    return {"x": half_width(recon[c, :]), "y": half_width(recon[:, c])}


def render(recon, lab, kspace, proton, out_png: Path, metrics: dict) -> None:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from matplotlib.colors import ListedColormap

    BG, FG, GRIDC = "#080b11", "#e8edf2", "#3a414c"
    plt.rcParams.update({
        "figure.facecolor": BG, "axes.facecolor": BG, "savefig.facecolor": BG,
        "text.color": FG, "axes.labelcolor": FG, "xtick.color": FG, "ytick.color": FG,
        "axes.edgecolor": GRIDC, "font.size": 10,
    })
    fig = plt.figure(figsize=(14.5, 7.2))
    gs = fig.add_gridspec(2, 3, width_ratios=[1.5, 1, 1], height_ratios=[1, 1],
                          left=0.02, right=0.98, top=0.9, bottom=0.13, wspace=0.14, hspace=0.16)

    fig.suptitle(
        "TRECH magnetic resonance (Stage 4): a 2D brain MRI — proton-density image of a "
        "virtual head, brightness = Geant4 ¹H density",
        color=FG, fontsize=13.5, y=0.98)

    # main reconstructed MRI
    axm = fig.add_subplot(gs[:, 0])
    axm.imshow(recon, cmap="gray", vmin=0, vmax=1, origin="lower")
    axm.set_title("Reconstructed brain MRI (proton-density weighted)", fontsize=11)
    axm.axis("off")

    # tissue label map (anatomy)
    tissue_colors = {
        "air": "#080b11", "muscle": "#8a4b4b", "fat": "#e6c67a", "skull": "#4a5560",
        "csf": "#7fe3ff", "grey": "#9aa0a6", "white": "#e8edf2",
    }
    order = ["air", "muscle", "fat", "skull", "csf", "grey", "white"]
    cmap = ListedColormap([tissue_colors[k] for k in order])
    axl = fig.add_subplot(gs[0, 1])
    axl.imshow(lab, cmap=cmap, vmin=0, vmax=6, origin="lower")
    axl.set_title("Phantom anatomy (BrainWeb-inspired)", fontsize=9.5)
    axl.axis("off")

    # k-space (log magnitude)
    axk = fig.add_subplot(gs[1, 1])
    axk.imshow(np.log1p(np.abs(kspace) / np.abs(kspace).max() * 1e4), cmap="magma", origin="lower")
    axk.set_title("Acquired k-space (log |S|; rows = phase-encode steps)", fontsize=9.5)
    axk.axis("off")

    # per-tissue intensity vs Geant4 proton density
    axb = fig.add_subplot(gs[:, 2])
    rows = metrics["tissues"]
    keys = [r for r in ["csf", "fat", "grey", "muscle", "white", "skull", "air"] if r in rows]
    yy = np.arange(len(keys))[::-1]
    pd = [rows[k]["proton_rel"] for k in keys]
    inten = [rows[k]["mean_intensity"] for k in keys]
    axb.barh(yy + 0.18, pd, 0.36, color="#5cc8ff", label="Geant4 ¹H density (rel)")
    axb.barh(yy - 0.18, inten, 0.36, color="#7fdc7f", label="reconstructed intensity")
    axb.set_yticks(yy)
    axb.set_yticklabels(keys, fontsize=9)
    axb.set_xlim(0, 1.1)
    axb.set_title("Intensity ↔ Geant4 proton density", fontsize=9.8)
    axb.legend(loc="lower right", fontsize=7.6, facecolor="#161b22", edgecolor=GRIDC, labelcolor=FG)
    axb.grid(True, axis="x", color=GRIDC, alpha=0.3, lw=0.5)

    fig.text(
        0.5, 0.06,
        f"per-tissue intensity↔proton-density r = {metrics['corr_intensity_proton']:.3f}  ·  "
        f"reconstruction fidelity r = {metrics['recon_phantom_corr']:.3f}  ·  "
        f"CSF/ventricles bright · grey > white matter · fat bright · skull dark · air black",
        color="#c7d0da", fontsize=8.5, ha="center")
    fig.text(
        0.5, 0.022,
        "Anatomy is a procedural BrainWeb-inspired phantom; the per-tissue brightness is the "
        "Geant4-computed mobile-¹H density; gradient-encoded k-space + 2D FFT reconstruction are signal processing.",
        color="#9aa3ad", fontsize=7.9, ha="center", style="italic")

    fig.savefig(out_png, dpi=135)
    print(f"wrote {out_png}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--binary", type=Path, default=REPO_ROOT / "build" / "dev" / "trech")
    ap.add_argument("--runs-dir", type=Path, default=REPO_ROOT / "build" / "dev")
    ap.add_argument("--events", type=int, default=200)
    ap.add_argument("--out-png", type=Path, default=None,
                    help="2D validation figure (default: <runs-dir>/out_mr_brain/...png)")
    ap.add_argument("--n", type=int, default=240, help="phantom grid size")
    ap.add_argument("--fov-mm", type=float, default=180.0)
    ap.add_argument("--out-gif", type=Path, default=None,
                    help="3D volumetric acquisition GIF (needs pyvista); not rendered unless given")
    ap.add_argument("--n3d", type=int, default=112, help="volumetric phantom grid size")
    ap.add_argument("--radial-size", type=int, help="also save a 2D radial comparison on an even grid (at least 8)")
    ap.add_argument("--radial-3d-size", type=int,
                    help="also save a 3D radial (kooshball) comparison on an even grid (at least 8)")
    ap.add_argument("--stack-of-stars-size", type=int,
                    help="also save a 3D stack-of-stars comparison (2D radial spokes on Cartesian kz "
                         "partitions) on an even grid (at least 8)")
    ap.add_argument("--stack-of-spirals-size", type=int,
                    help="also save a 3D stack-of-spirals comparison (slew-limited spiral interleaves on "
                         "Cartesian kz partitions) on an even grid (at least 8)")
    ap.add_argument("--partition-rotation", choices=PARTITION_ROTATIONS, default="aligned",
                    help="angles of a stack's spokes or interleaves: the same on every partition (default), "
                         "or turned by the golden angle from one partition to the next")
    ap.add_argument("--stack-acceleration", type=float, default=1.0,
                    help="undersample a stack: keep 1/R of its spokes or interleaves (default 1: Nyquist)")
    ap.add_argument("--off-resonance-size", type=int,
                    help="also compare Cartesian, stack-of-stars and stack-of-spirals images of a head with an air "
                         "cavity in the field its tissues disturb, on an even grid (at least 8)")
    ap.add_argument("--off-resonance-tesla", type=float, default=1.5,
                    help="field strength of the off-resonance comparison (default 1.5)")
    ap.add_argument("--off-resonance-readout-ms", type=float, nargs="+", default=[SPIRAL["max_readout_ms"]],
                    help="longest spiral readouts to compare: a longer one needs fewer excitations and blurs more")
    ap.add_argument("--radial-encoding", choices=RADIAL_METHODS, default="nufft",
                    help="radial encoding and adjoint: the gridded non-uniform FFT (default) or the "
                         "direct voxel sums it is checked against (n^6 in 3D: 48 takes about 15 s)")
    ap.add_argument("--strict-config", action=argparse.BooleanOptionalAction, default=True,
                    help="pass --strict-config to every trech run (default: on)")
    args = ap.parse_args()
    if args.radial_size is not None:
        try:
            radial_encoding(args.radial_size, args.fov_mm)
        except ValueError as exc:
            ap.error(str(exc))
    if args.radial_3d_size is not None:
        try:
            radial_encoding_3d(args.radial_3d_size, args.fov_mm)
        except ValueError as exc:
            ap.error(str(exc))
    stacks = {"stack_of_stars": (args.stack_of_stars_size, stack_of_stars_encoding, stack_of_stars_comparison),
              "stack_of_spirals": (args.stack_of_spirals_size, stack_of_spirals_encoding, stack_of_spirals_comparison)}
    stack_options = {"rotation": args.partition_rotation, "acceleration": args.stack_acceleration}
    try:
        _check_stack(**stack_options)
        for size, encode, _ in stacks.values():
            if size is not None:
                encode(size, args.fov_mm, **stack_options)
        if args.off_resonance_size is not None:
            if not (np.isfinite(args.off_resonance_tesla) and args.off_resonance_tesla > 0):
                raise ValueError("--off-resonance-tesla must be a finite positive field strength")
            for readout in args.off_resonance_readout_ms:
                if not (np.isfinite(readout) and readout > 0):
                    raise ValueError("--off-resonance-readout-ms needs finite positive durations")
                stack_of_spirals_encoding(args.off_resonance_size, args.fov_mm, spiral=dict(SPIRAL, max_readout_ms=readout))
    except ValueError as exc:
        ap.error(str(exc))
    RUN_FLAGS[:] = ["--strict-config"] if args.strict_config else []

    binary = args.binary.resolve()
    runs_dir = args.runs_dir.resolve()
    out_run = runs_dir / "out_mr_brain"
    if not binary.exists():
        raise SystemExit(f"trech binary not found: {binary}")

    scores = run_scenario(binary, out_run, args.events)
    proton = read_proton_densities(scores)
    ref = proton.get("csf", 0.0) or max(proton.values() or [1.0])
    if ref <= 0:
        raise SystemExit("could not read CSF/water proton density from the run")

    # The object is the phantom sampled `object_oversample` times finer than the scanner grid,
    # so the acquisition integrates sub-pixel anatomy instead of reproducing its own grid.
    over = int(PROTOCOL["object_oversample"])
    axis = scanner_axis(args.n, args.fov_mm)
    lab = build_phantom(args.n, args.fov_mm, axis=axis)           # grading masks, pixel centres
    lab_fine = build_phantom(args.n, args.fov_mm, axis=scanner_axis(args.n, args.fov_mm, over))
    rho_fine = np.zeros(lab_fine.shape, dtype=float)
    for lid, tissue in LAB_TISSUE.items():
        rho_fine[lab_fine == lid] = proton.get(tissue, 0.0) / ref
    rho = block_mean(rho_fine, over)                               # the object at scanner resolution
    kspace = acquire(rho_fine, args.fov_mm, args.n)
    recon = reconstruct(kspace)

    # per-tissue reconstructed intensity + proton density
    tissues = {}
    for lid, tissue in LAB_TISSUE.items():
        mask = lab == lid
        if not mask.any():
            continue
        tissues[tissue] = {
            "proton_rel": proton.get(tissue, 0.0) / ref,
            "proton_per_cm3": proton.get(tissue, 0.0),
            "mean_intensity": float(recon[mask].mean()),
            "pixels": int(mask.sum()),
        }
    keys = list(tissues.keys())
    pr = np.array([tissues[k]["proton_rel"] for k in keys])
    it = np.array([tissues[k]["mean_intensity"] for k in keys])
    corr_ip = float(np.corrcoef(pr, it)[0, 1]) if len(keys) > 1 else 0.0
    recon_phantom_corr = float(np.corrcoef(rho.ravel(), recon.ravel())[0, 1])

    # Geometry: the head's half-widths in the reconstruction (where the profile rises through
    # half the scalp level) against the same measurement on the scanner-resolution object.
    # The FOV comes only from the protocol's gradients and timing, so a miscalibrated gradient
    # (the control) rescales the head.
    pixel_mm = args.fov_mm / args.n
    level_rel = 0.5 * proton.get("muscle", 0.0) / ref
    scale = tissues["csf"]["mean_intensity"]                        # recon units per proton_rel
    truth_axes = head_semi_axes(rho / rho.max(), axis, level_rel / rho.max())
    recon_axes = head_semi_axes(recon, axis, level_rel * scale)
    control = reconstruct(acquire(rho_fine, args.fov_mm, args.n,
                                  gradient_scale=PROTOCOL["miscalibration_control_scale"]))
    control_scale = float(np.mean(control[lab == LAB["csf"]]))
    control_axes = head_semi_axes(control, axis, level_rel * control_scale)
    geometry_error = max(abs(recon_axes[a] - truth_axes[a]) for a in ("x", "y"))
    control_error = max(abs(control_axes[a] - truth_axes[a]) for a in ("x", "y"))
    enc = encoding(args.n, args.fov_mm)
    acquisition = {
        "protocol": dict(PROTOCOL),
        "gamma_bar_hz_per_t": GAMMA_BAR_HZ_PER_T,
        "readout_gradient_mt_per_m": enc["gx_t_per_m"] * 1e3,
        "phase_encode_step_mt_per_m": enc["phase_step_t_per_m"] * 1e3,
        "max_phase_encode_mt_per_m": enc["phase_step_t_per_m"] * 1e3 * args.n / 2,
        "readout_duration_ms": args.n * enc["dwell_s"] * 1e3,
        "fov_mm_from_gradients": 1e3 / (GAMMA_BAR_HZ_PER_T * enc["gx_t_per_m"] * enc["dwell_s"]),
        "pixel_mm": pixel_mm,
        "object_grid": [int(v) for v in rho_fine.shape],
        "kspace_samples": int(kspace.size),
        "head_semi_axes_mm": {"phantom_definition": {"x": 72.0, "y": 88.0},
                              "object_at_scanner_resolution": truth_axes,
                              "reconstruction": recon_axes,
                              "control_reconstruction": control_axes},
        "geometry_error_mm": geometry_error,
        "control_geometry_error_mm": control_error,
        "geometry_tolerance_mm": 0.5 * pixel_mm,
    }

    t = tissues
    validation = {
        "intensity_tracks_proton_density": corr_ip >= 0.95,
        "csf_brightest_soft_tissue": all(
            t["csf"]["mean_intensity"] >= t[k]["mean_intensity"] - 1e-6
            for k in ("grey", "white", "muscle") if k in t),
        "grey_brighter_than_white": ("grey" in t and "white" in t
                                     and t["grey"]["mean_intensity"] > t["white"]["mean_intensity"]),
        "skull_dark": ("skull" in t and "grey" in t
                       and t["skull"]["mean_intensity"] < 0.5 * t["grey"]["mean_intensity"]),
        "background_black": ("air" in t and t["air"]["mean_intensity"] < 0.12),
        "reconstruction_faithful": recon_phantom_corr >= 0.9,
        "no_engine_spin_rule": True,
        # The FOV follows from the gradients: the head reconstructs at its true size within half
        # a pixel, and a 3% gradient miscalibration moves it by more than that.
        "geometry_from_gradients": geometry_error <= 0.5 * pixel_mm,
        "miscalibration_detected": control_error > 0.5 * pixel_mm,
    }
    metrics = {
        "tissues": tissues,
        "corr_intensity_proton": corr_ip,
        "recon_phantom_corr": recon_phantom_corr,
    }

    # Rendering needs matplotlib; the validation aggregate below only needs numpy,
    # so degrade gracefully when matplotlib is unavailable (the suite still grades
    # the run; use the render venv to also produce the README figure).
    out_png = args.out_png or (out_run / "magnetic_resonance_brain_2d.png")
    try:
        out_png.parent.mkdir(parents=True, exist_ok=True)
        render(recon, lab, kspace, proton, out_png, metrics)
    except ImportError as exc:
        print(f"[warn] skipping figure render (matplotlib unavailable: {exc})")

    # Volumetric acquisition: the same Geant4 densities painted onto a 3D phantom, a 3D
    # k-space acquisition and an inverse 3D FFT, graded with the same per-tissue checks.
    axis3 = scanner_axis(args.n3d, args.fov_mm)
    lab3 = build_phantom_3d(args.n3d, args.fov_mm, axis=axis3)
    lab3_fine = build_phantom_3d(args.n3d, args.fov_mm, axis=scanner_axis(args.n3d, args.fov_mm, over))
    rho3_fine = np.zeros(lab3_fine.shape, dtype=float)
    for lid, tissue in LAB_TISSUE.items():
        rho3_fine[lab3_fine == lid] = proton.get(tissue, 0.0) / ref
    del lab3_fine
    rho3 = block_mean(rho3_fine, over)
    recon3 = reconstruct(acquire(rho3_fine, args.fov_mm, args.n3d))
    del rho3_fine
    tissues3 = {}
    for lid, tissue in LAB_TISSUE.items():
        mask = lab3 == lid
        if mask.any():
            tissues3[tissue] = {"proton_rel": proton.get(tissue, 0.0) / ref,
                                "mean_intensity": float(recon3[mask].mean()),
                                "voxels": int(mask.sum())}
    k3 = list(tissues3.keys())
    corr_ip3 = float(np.corrcoef([tissues3[k]["proton_rel"] for k in k3],
                                 [tissues3[k]["mean_intensity"] for k in k3])[0, 1])
    recon_corr3 = float(np.corrcoef(rho3.ravel(), recon3.ravel())[0, 1])
    volume = {"grid": args.n3d, "fov_mm": args.fov_mm, "tissues": tissues3,
              "encoding": "x read out, y and z phase encoded", "object_oversample": over,
              "corr_intensity_proton": corr_ip3, "recon_phantom_corr": recon_corr3}
    if args.out_gif is not None:
        try:
            render_volume_gif(recon3, lab3, args.fov_mm, args.out_gif, [
                "TRECH 3D  |  volumetric brain MRI (Stage 4)",
                "voxel brightness = Geant4 mobile-1H density; 3D phase-encoded k-space -> inverse 3D FFT",
                f"intensity~proton r = {corr_ip3:.3f}   reconstruction fidelity r = {recon_corr3:.3f}",
            ])
        except ImportError as exc:
            print(f"[warn] skipping 3D GIF (pyvista unavailable: {exc})")

    payload = {
        "scenario": "magnetic_resonance_brain",
        "volume_3d": volume,
        "phantom": "procedural BrainWeb-inspired axial head slice",
        "contrast": "proton-density weighted (Geant4 mobile-1H density per tissue)",
        "honest_scope": (
            "anatomy is a procedural digital phantom; per-tissue brightness is Geant4-derived; "
            "gradient-encoded k-space (declared protocol) + 2D FFT reconstruction are signal "
            "processing; MRI proton density modelled "
            "from mobile-1H (water) content and turned into an absolute 1H density by Geant4"),
        "geant4_drive": (scores.get("volume_edep_mev") or {}),
        "corr_intensity_proton": corr_ip,
        "recon_phantom_corr": recon_phantom_corr,
        "acquisition": acquisition,
        "tissues": tissues,
        "validation": validation,
    }
    if args.radial_size is not None:
        payload["radial_comparison"] = radial_comparison(
            args.radial_size, args.fov_mm, proton, ref, out_run / "mr_brain_radial.npz", args.radial_encoding)
    if args.radial_3d_size is not None:
        payload["radial_comparison_3d"] = radial_comparison_3d(
            args.radial_3d_size, args.fov_mm, proton, ref, out_run / "mr_brain_radial_3d.npz",
            args.radial_encoding)
    for name, (size, _, compare) in stacks.items():
        if size is not None:
            payload[name + "_comparison"] = compare(size, args.fov_mm, proton, ref, out_run / f"mr_brain_{name}.npz",
                                                    args.radial_encoding, **stack_options)
    if args.off_resonance_size is not None:
        payload["off_resonance_comparison"] = off_resonance_comparison(
            args.off_resonance_size, args.fov_mm, proton, ref, out_run / "mr_brain_off_resonance.npz",
            args.off_resonance_tesla, args.off_resonance_readout_ms)
    emit = {"hook": "driver", "tag": "mr_brain_image", "event_id": -1,
            "step_index": -1, "payload": payload}
    (out_run / "trech_hook_emits.jsonl").write_text(json.dumps(emit) + "\n")
    (out_run / "mr_brain_image.json").write_text(json.dumps(payload, indent=2) + "\n")

    print("\n=== brain MRI (per-tissue) ===")
    for k in ["csf", "fat", "grey", "muscle", "white", "skull", "air"]:
        if k in tissues:
            r = tissues[k]
            print(f"  {k:8s} proton_rel={r['proton_rel']:.3f}  intensity={r['mean_intensity']:.3f}")
    print(f"\ncorr(intensity, proton) = {corr_ip:.4f}  recon fidelity r = {recon_phantom_corr:.4f}")
    print(f"geometry: recon {recon_axes} vs object {truth_axes} (error {geometry_error:.3f} mm, "
          f"control {control_error:.3f} mm, tolerance {0.5 * pixel_mm:.3f} mm)")
    print(f"validation = {validation}")
    if "radial_comparison" in payload:
        radial = payload["radial_comparison"]
        print(f"radial fidelity r = {radial['recon_phantom_corr']:.4f}, iterative "
              f"{radial['iterative']['phantom_corr']:.4f}; {_encoding_note(radial)}; archive {out_run / radial['archive']}")
    if "radial_comparison_3d" in payload:
        radial = payload["radial_comparison_3d"]
        print(f"3D radial fidelity r = {radial['recon_phantom_corr']:.4f} "
              f"(Cartesian on the same grid {radial['cartesian_phantom_corr']:.4f}, within the spokes' "
              f"ball {radial['cartesian_within_sphere_corr']:.4f}), iterative "
              f"{radial['iterative']['phantom_corr']:.4f}; {_encoding_note(radial)}; archive {out_run / radial['archive']}")
    for name in stacks:
        stack = payload.get(name + "_comparison")
        if stack:
            print(f"{name.replace('_', '-')} fidelity r = {stack['recon_phantom_corr']:.4f} "
                  f"(Cartesian on the same grid {stack['cartesian_phantom_corr']:.4f}, within the stack's "
                  f"cylinder {stack['cartesian_within_cylinder_corr']:.4f}), iterative "
                  f"{stack['iterative']['phantom_corr']:.4f}; {stack['excitations']} excitations against "
                  f"{stack['cartesian_excitations']}; {_encoding_note(stack)}; archive {out_run / stack['archive']}")
    if "off_resonance_comparison" in payload:
        off = payload["off_resonance_comparison"]
        for condition, record in off["conditions"].items():
            print(f"off-resonance {off['b0_tesla']:g} T, {condition}: field {record['field_hz']['min']:.0f} to "
                  f"{record['field_hz']['max']:.0f} Hz; r over the volume / near the air cavity")
            print(f"  {'cartesian':24s} uniform {_pair(off['uniform_field']['cartesian'])}  disturbed {_pair(record['cartesian'])}")
            for name in off["field_map_excitations"]:
                print(f"  {name:24s} uniform {_pair(off['uniform_field'][name])}  disturbed "
                      f"{_pair(record[name]['uncorrected'])}  corrected {_pair(record[name]['corrected'])}  "
                      f"({off['excitations'][name]} excitations, field map as many again)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
