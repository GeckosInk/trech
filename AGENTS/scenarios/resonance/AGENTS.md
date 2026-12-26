# Magnetic resonance and MRI — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

### Magnetic resonance / MRI — Shipped (4 stages)

Stage 1 discovers the Larmor line (γ/2π 42.5768 vs CODATA 42.5775 MHz/T) from Geant4 proton
density; Stage 2 makes the output photons real Geant4 tallies (cortical bone 0.59× water); Stages
3–4 reconstruct a 1D line and a 2D brain image. Geant4 supplies proton density + transport; spin
dynamics/FFT are hook-layer.

Stage 4's driver (`scripts/run_magnetic_resonance_brain.py`) acquires k-space by spin-warp
encoding (2026-11-28): `PROTOCOL` declares the apparatus (bandwidth, phase-encode time, TE, one
uniform readout decay, noise, object oversampling, the control's gradient scale); `acquire` sums
the 2×-oversampled object under Gx and stepped Gy (3D: Gy, Gz) with γ̄ = 42.57747892 MHz/T;
`reconstruct` inverts on `scanner_axis` (pixel j at (j − n/2)·FOV/n). The emit's `acquisition`
block and the `geometry_from_gradients` / `miscalibration_detected` flags grade the encoding;
`tests/test_mr_brain_acquisition.py` checks it without Geant4. User guide:
[docs/scenarios/magnetic_resonance_imaging.md](../../../docs/scenarios/magnetic_resonance_imaging.md).

The Stage 4 driver also supports `--radial-size` (2026-12-04). It uses the Geant4-derived proton
densities in a second 2D acquisition made of full radial spokes. The density-compensated adjoint
uses the sampled coordinates directly. The optional `radial_comparison` reports what was acquired,
and `mr_brain_radial.npz` holds the complex data, coordinates, weights, phantom and reconstruction.
The acquisition test checks an off-axis spoke, point registration and replay from the archive.
`--radial-3d-size` (2026-12-08) acquires the volumetric phantom along full 3D radial spokes
(`radial_encoding_3d`: ⌈π n²/2⌉ golden-angle hemisphere directions, r² density compensation with
centre weight 1/12) and reconstructs with the density-compensated 3D adjoint. `radial_comparison_3d` reports
its correlation beside the Cartesian 3D reconstruction of the same object and grid (24³:
0.958 vs 0.973 at landing, before the shared receiver noise below; 0.955 vs 0.973 since), and `mr_brain_radial_3d.npz` archives samples, coordinates, weights, both
reconstructions and the phantom.

Radial samples, adjoints and the Toeplitz kernel use a gridded non-uniform FFT (2026-12-14,
[`scripts/mr_nufft.py`](../../../scripts/mr_nufft.py) `RadialNufft`: Kaiser–Bessel kernel of 8
points per axis, 2× padding, Beatty β; numpy only). Its adjoint is the exact adjoint of its
forward (dot-product test 1e-12). Every `method` argument defaults to `"nufft"`; `"direct"` keeps
the explicit voxel sums as the reference (`--radial-encoding direct`). `radial_encoding_record`
re-checks the NUFFT against the direct sums on four spokes per run and reports it as
`radial_comparison[_3d].encoding.check` (samples about 2e-8, adjoint about 3e-7 relative), and
the archives store `encoding_method`. Samples are visited sorted along the first grid axis so
the adjoint's spreading touches one slab of the padded grid per chunk. Correlations are
unchanged to four places; 3D 48³ takes 4.4 s instead of about 25 s, 64³ 11 s and 96³ 42 s with
4 GB peak memory.

Both radial comparisons also reconstruct iteratively (2026-12-09,
`reconstruct_radial_iterative`): unweighted least squares by conjugate gradients, with E^H E
applied through its Toeplitz embedding (`radial_toeplitz_kernel`, a (2n)^D FFT per iteration;
the kernel costs one adjoint on the 2n−1 lag grid). It stops by the discrepancy principle, when
the data residual falls to the protocol's declared noise energy (`radial_noise_sigma(samples,
dims)`, the receiver level below), and never reads the phantom. Results go to
`radial_comparison[_3d].iterative` (`iterations`, `stopped_by`, `residual_to_noise`,
`phantom_corr`) and the archives' `iterative_reconstruction`. Measured: 2D 64² r 0.933 → 0.985
(8 iterations); 3D 16³ 0.967 → 0.982 (Cartesian 0.976), 24³ 0.958 → 0.968 (0.973), 48³
0.952 → 0.979 (0.986). The adjoint stays the archived `reconstruction`; its replay is unchanged.

One receiver noise level (2026-12-16): `receiver_noise_sigma(peak, n, dims)` is the per-sample,
per-component noise of every acquisition (2D: noise_fraction × peak; 3D: × 240/√n³, the
Cartesian 3D convention). `acquire` and `acquire_radial_3d` both use it; the 3D radial path
had omitted the 3D scale (3.9× the Cartesian noise per sample at 96³), so radial results before
that date are not comparable. The 3D comparison also reports `cartesian_within_sphere_corr`
(`within_sphere`: the Cartesian samples inside the n/2-step ball the spokes reach, archived as
`cartesian_within_sphere_reconstruction`) and `receiver_noise_sigma`. With the shared noise,
iterative / Cartesian / ball: 16³ 0.976 / 0.976 / 0.977, 24³ 0.965 / 0.973 / 0.966, 48³
0.980 / 0.986 / 0.990, 64³ 0.979 / 0.987 / 0.991, 96³ 0.977 / 0.988 / 0.991. So up to 24³ the
radial image is coverage-limited, and from 48³ up the 0.010–0.014 below the ball is a
reconstruction loss. Rejected remedies (measured): a T. Chan circulant preconditioner (fits
high-frequency noise before the discrepancy stop; 64³ 0.959 against 0.978) and decay modelling
(the readout decay varies by under ±2% across a spoke).

`--stack-of-stars-size` (2026-12-21) acquires the volume as a stack of stars
(`stack_of_stars_encoding`: the 2D comparison's spokes, same angles, on n Cartesian kz
partitions phase encoded like the Cartesian 3D acquisition; partition-major samples; 2D |r|
weights). It reuses `acquire_radial_3d`, the NUFFT, the adjoint and the Toeplitz conjugate
gradients unchanged. `stack_of_stars_comparison` reports adjoint, iterative, Cartesian and
`cartesian_within_cylinder_corr` (`within_cylinder`: the Cartesian samples within n/2 steps of
the kz axis) and archives `mr_brain_stack_of_stars.npz`. `radial_encoding_record` takes explicit
spoke `indices`; the stack checks two spokes of the echo partition (`stack_check_spokes`),
because a check without the DC sample reports errors relative to a small maximum (1e-6 instead
of 5e-8). Iterative / Cartesian / cylinder: 16³ 0.983 / 0.976 / 0.976, 24³ 0.976 / 0.973 /
0.969, 48³ 0.989 / 0.986 / 0.989, 64³ 0.988 / 0.987 / 0.989, 96³ 0.989 / 0.988 / 0.990 in 6–7
iterations (38 s and 4.2 GB at 96³). So with about as many samples as the kooshball the same
solver reaches the coverage limit, and the kooshball's 0.010–0.014 is its sampling's loss. The
lead over the noisy Cartesian image at small grids is noise (1.7× more samples at one
per-sample level, plus the discrepancy stop); noise-free it stays at or below Cartesian.

`--stack-of-spirals-size` (2026-12-23, `spiral_encoding`, `stack_of_spirals_encoding`): slew-limited
Archimedean interleaves on the same partitions. Limits are in `SPIRAL` (120 T/m/s, 5 ms readout);
the amplitude limit is the Cartesian readout gradient, so one dwell never exceeds 1/FOV. The speed
profile integrates v dv/ds = sqrt(slew² − (v²κ)²) along the arm (from rest at the centre), and
interleaves are added until the readout fits. Weights are k-space areas (arm spacing × tangential
path per dwell); they sum to the disc. `stack_comparison(shape, …)` is the shared comparison of both
stacks. A spiral readout has no n + 1 samples, so pass `grid=n` to `acquire_radial_3d` and
`radial_noise_sigma`, or the receiver noise takes the wrong scale. Iterative / Cartesian /
cylinder: 16³ 0.977 / 0.976 / 0.976, 24³ 0.970 / 0.973 / 0.969, 48³ 0.988 / 0.986 / 0.989, 64³
0.986 / 0.987 / 0.989, 96³ 0.987 / 0.988 / 0.990 in 3–4 iterations, with 1, 2, 6, 11 and 24
interleaves per partition. This comparison has no off-resonance, which favours long spiral readouts (next block).

`--partition-rotation golden` turns partition q by q golden angles (π/φ for spokes, 2π/φ for
interleaves) and `--stack-acceleration R` keeps 1/R of the shots; both apply to either stack. Golden
rotation gains 0.002–0.003 on undersampled stars and nothing at R = 1. On undersampled spirals it is
mixed (48³: −0.016 at R = 2, +0.135 at R = 3). A golden fraction of the arm gap was tried and did no
better.

`--off-resonance-size` (2026-12-26, [`scripts/mr_off_resonance.py`](../../../scripts/mr_off_resonance.py),
`off_resonance_comparison`) repeats Cartesian, aligned stars and aligned spirals in the field the
object's own tissues disturb. Rules to keep:

- The field is computed: `OFF_RESONANCE["susceptibility_ppm"]` → `susceptibility_field_ppm` (dipole
  kernel, Lorentz-corrected, padded) → `shim` (signal-weighted constant and three gradients). Do not
  declare a field shape. The phantom gains one air cavity here only; the other comparisons keep theirs.
- A reconstruction reads the field map it measured (`field_map` from the same stack at a second
  echo), never the true field. `corrected_with_true_field` is the labelled exception. It is not an upper
  bound: it averages the true field per voxel, and the smoothed map can score slightly higher.
- `FrequencySegments` needs evenly spaced frequencies: `StackModel` uses the spacing to write E^H E
  as `count` convolution kernels. It bounds |c_l| (`LARGEST`), or NUFFT error is amplified.
- `StackEncoder`/`StackModel` separate slices along kz, so they need the same shots on every
  partition and refuse golden rotation. The kooshball is not covered.
- Map smoothing (0.75 voxels) was chosen from seven widths on this phantom's score at 1.5 and 3 T.
  Unsmoothed maps (10 Hz median error) make 10 and 15 ms spirals worse than no correction.
- `receive`, `encode_cartesian` and `least_squares_image` are shared by all comparisons; the split
  left every earlier record and archive byte-identical.

Measured at 48³, 1.5 T, volume / within 30 mm of the cavity: Cartesian 0.977 / 0.931 (0.986 / 0.974
in a uniform field); 5 ms spirals 0.970 / 0.804 ignored, 0.971 / 0.855 corrected. The remaining loss
is dephasing inside voxels before and during the readout. Fat's shift defeats a one-frequency map
wherever fat and water share a voxel (48³), and is corrected at 96³.
