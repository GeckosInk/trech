# Magnetic resonance imaging: how the brain image is acquired

[Scenario documentation](README.md) · [Documentation index](../README.md)

The brain phantom ([scenario](../../examples/scenarios/testscenario_magnetic_resonance_brain/testscenario_magnetic_resonance_brain.js),
[driver](../../scripts/run_magnetic_resonance_brain.py)) produces a proton-density MRI of a
procedural head. Each tissue's brightness is the ¹H (proton) number density that Geant4 computes
for that tissue's material. This page explains how the driver turns those densities into k-space
and back into an image, and what the validation checks on the result.

## What comes from where

| Part | Source |
| --- | --- |
| Which tissue sits where | A procedural, BrainWeb-inspired digital phantom (the driver draws it). |
| How bright each tissue is | Geant4: the scenario reports each tissue material's ¹H number density in `material_probes`. |
| How the scanner encodes position | A declared acquisition protocol (`PROTOCOL` in the driver): gradients, timing, a uniform readout decay and receiver noise. |
| How the image is formed | An inverse FFT of the acquired k-space. |

The acquisition and reconstruction are signal processing. They are not engine physics, and
Geant4 does not simulate nuclear spin. The protocol's readout decay is a single apparatus value
for every voxel (field inhomogeneity), so it blurs the image slightly but adds no tissue contrast.
T1/T2 weighting is not implemented.

## Spin-warp acquisition

Since 2026-11-28 the driver acquires k-space the way a 2D Fourier (spin-warp) scanner does.
Before that, it took the FFT of the phantom image, so the "acquisition" could only reproduce
its own grid.

- **The object is finer than the scanner.** The phantom is drawn on a grid twice as fine as the
  240 × 240 image along each axis. Each scanner pixel therefore covers four object cells, and
  edges fall inside pixels as they do in a real head.
- **Readout (x).** While the receiver samples every dwell time Δt (62.5 kHz bandwidth, so
  Δt = 16 µs), a readout gradient Gx is on. A spin at position x accrues phase at the rate
  γ̄·Gx·x, where γ̄ = 42.577 MHz/T is the proton gyromagnetic ratio over 2π.
- **Phase encoding (y).** Before each readout line, a phase-encode gradient Gy is switched on for
  τ = 1 ms. Each line uses the next step of Gy, from −120 to +119 steps.
- **Each sample is an explicit sum over voxels.** For phase step n and sample time t,

  S(n, t) = Σ ρ(x, y) · exp(−2πi γ̄ (Gx·x·t + Gyₙ·y·τ)) · exp(−t / T2*) + noise.

  Here ρ is the proton density relative to CSF, T2* = 40 ms is the uniform readout decay, and the
  receiver noise is fixed-seed complex Gaussian noise at 0.1 % of the largest sample.
- **The gradients set the field of view.** Gx is chosen so one dwell advances k by 1/FOV, which
  gives FOV = 1 / (γ̄·Gx·Δt). For a 180 mm FOV, Gx = 8.16 mT/m. The phase-encode step is
  0.130 mT/m, and the largest phase-encode gradient is 15.7 mT/m.
- **Reconstruction** is an inverse 2D FFT on that nominal grid. Pixel j sits at
  (j − n/2)·FOV/n.
- **The volume (3D)** uses the same readout along x, phase-encodes both y and z, and is
  reconstructed with an inverse 3D FFT on a 112³ grid.

## What the validation checks

The suite case `magnetic_resonance_brain_image` grades the driver's `mr_brain_image` emit. It
checks the tissue contrast (intensity tracks proton density, r ≥ 0.95; CSF brightest; grey matter
brighter than white; skull dark; air below 0.12) and that the reconstruction is faithful to the
object at scanner resolution (r ≥ 0.9). Two checks grade the encoding itself:

- **`geometry_from_gradients`.** The driver measures the head's half-widths where the central row
  and column first rise through half the scalp level. In the reconstruction they must be within
  half a pixel (0.375 mm) of the same measurement on the object. Measured: 71.82 and 88.17 mm
  against 72.00 and 88.13 mm, an error of 0.18 mm.
- **`miscalibration_detected`.** A control acquisition runs with the gradients 3 % weak, while the
  reconstruction still assumes the nominal ones. Weaker gradients reach less k-space per sample,
  so the head reconstructs about 3 % smaller (70.29 and 85.93 mm). That 2.19 mm error must exceed
  the tolerance, which shows the geometry check would catch a scaling mistake.

The emit's `acquisition` block records the protocol, γ̄, the gradients, the readout duration
(3.84 ms), the FOV the gradients imply, the object grid, and every measured half-width.

To run it:

```sh
build/render-venv/bin/python scripts/run_magnetic_resonance_brain.py \
    --binary build/dev/trech --runs-dir build/dev
```

`tests/test_mr_brain_acquisition.py` (CTest `trech_mr_brain_acquisition`, numpy only) checks the
encoding without a Geant4 run. It checks that the gradients give the requested FOV, that a point
source reconstructs on its own pixel in 2D and 3D, and that an object on the scanner grid
acquires exactly its FFT. It also checks that 3 %-weak gradients shrink the head by 3 %.

## Radial comparison

Add `--radial-size 64` to the same command to acquire a second 2D image on an
even grid. The driver rotates the readout gradient across evenly spaced angles,
sampling each spoke through the echo at the centre of k-space. It calculates
complex samples from the oversampled phantom with a
[gridded non-uniform FFT](#gridded-non-uniform-fft). The reconstruction uses a
density-compensated adjoint, which sums the samples back onto the image grid with
weights proportional to radius away from the centre. This accounts for the wider
spacing between spokes at higher spatial frequencies. [Sampling Density Compensation in MRI](https://doi.org/10.1002/%28SICI%291522-2594%28199901%2941%3A1%3C179%3A%3AAID-MRM25%3E3.0.CO%3B2-V)

The run directory gains `mr_brain_radial.npz` with the complex samples, their
`(kx, ky)` coordinates in cycles per metre, readout times, radial weights, the
phantom and the reconstructed image. The `radial_comparison` block in
`mr_brain_image.json` reports the grid, acquisition settings and correlation
with the phantom. This is a proton-density comparison with uniform readout decay.
The usual 2D and 3D Cartesian checks still grade the spin-warp output.

The NumPy test checks an off-axis spoke against direct voxel sums, verifies that
an off-centre point reconstructs on its own pixel and rebuilds the image from the
saved radial data.

### Gridded non-uniform FFT

Each radial sample is a Fourier sum over every voxel of the object, at a k-space point that
does not lie on a grid. Until 2026-12-14 the driver computed these sums one by one, so a 3D
radial comparison cost about n⁶ operations and grids beyond 48³ were impractical. It now uses a
*gridded non-uniform FFT* (NUFFT), the standard fast method for non-Cartesian MRI, in
[`scripts/mr_nufft.py`](../../scripts/mr_nufft.py):

1. divide the image by the Fourier transform of a small interpolation kernel,
2. zero-pad it to twice its size along every axis and take one FFT,
3. interpolate each sample from the 8 nearest grid points per axis with a Kaiser–Bessel kernel.

The back-projection used by the reconstructions (the adjoint, E^H) runs the same steps
backwards and is the exact mathematical adjoint of the forward NUFFT, so the iterative
reconstruction's normal equations stay consistent. The Toeplitz kernel is one more adjoint, on
the lag grid. With an 8-point kernel and 2× padding, the NUFFT matches the direct sums to about
3 × 10⁻⁸ of the largest sample, far below the receiver noise the protocol adds (`noise_fraction`).

Every run checks this rather than assuming it. Each radial block in `mr_brain_image.json` gains
an `encoding` record with the method, kernel width and padding, and a `check` that recomputes
four spokes by direct voxel sums. It reports the largest relative error of the samples
(`encode_max_relative_error`, about 2 × 10⁻⁸) and of their back-projection
(`adjoint_max_relative_error`, about 3 × 10⁻⁷). For example:

```json
"encoding": {"method": "nufft", "kernel_width": 8, "oversampling": 2.0,
             "check": {"spokes": [0, 1206, 2413, 3619],
                       "encode_max_relative_error": 1.9e-08, "adjoint_max_relative_error": 3.6e-07}}
```

`--radial-encoding direct` restores the explicit sums, for example to reproduce an older archive
or to check a change to the NUFFT. The archives record the method as `encoding_method`. The
correlations below are the same to four decimal places with either method.

### Iterative radial reconstruction

Since 2026-12-09 both radial comparisons also reconstruct each image iteratively. An adjoint
only sums the samples back onto the grid, so the radial point-spread function stays in the
image as blur. The iterative reconstruction instead finds the image whose simulated samples
best match the measured ones in the least-squares sense. It solves the normal equations
E^H E x = E^H y by conjugate gradients, where E maps an image on the scanner grid to the
sampled k-space points.

Two choices keep it fast and honest:

- **Toeplitz embedding.** On a uniform grid, E^H E depends only on the offset between two
  pixels, so it is a convolution. The driver computes that convolution kernel once, embeds it in
  a grid twice as large along every axis and applies it with two FFTs per iteration. The test
  checks that this equals the explicit E^H E on random non-uniform samples, in 2D and 3D.
- **Stopping on the noise level (the discrepancy principle).** More iterations fit finer detail
  and, eventually, the receiver noise. The solver stops as soon as the remaining data mismatch
  |E x − y|² falls to the noise energy the protocol declares (the receiver's σ per component,
  2σ² per complex sample; see [one receiver noise level](#one-receiver-noise-level)). The
  phantom is never consulted.

The `radial_comparison` and `radial_comparison_3d` blocks gain an `iterative` record
(`iterations`, `stopped_by`, `residual_to_noise`, `phantom_corr`), and the archives gain
`iterative_reconstruction`. The adjoint image stays the archived `reconstruction`. With the
Geant4-derived proton densities, the 2D 64² image improves from r = 0.933 to 0.985 after 8
iterations.

### 3D radial comparison

Add `--radial-3d-size 24` to acquire the volumetric phantom along 3D radial spokes, often
called a *kooshball* trajectory because the spokes radiate from the centre of k-space in every
direction. Each spoke passes through the echo at the centre of k-space, like the 2D spokes.
Spoke directions spread evenly over a hemisphere on a golden-angle spiral, and every full spoke
also samples the opposite direction. The driver uses ⌈π n²/2⌉ spokes, so neighbouring spokes
lie at most one k-space step apart at the edge of k-space (the Nyquist radius). For n = 24 that
is 905 spokes of 25 samples. Samples crowd together near the centre as 1/r², so the
density-compensated adjoint weights each sample by r². The centre sample, which every spoke
shares, gets 1/12, the integral of r² over the central interval.

The run directory gains `mr_brain_radial_3d.npz` with the complex samples, their
`(kx, ky, kz)` coordinates, readout times, weights, the phantom at scanner resolution, the
radial reconstruction, the Cartesian reconstruction of the same object on the same grid, and
that Cartesian acquisition restricted to the ball the spokes cover
(`cartesian_within_sphere_reconstruction`, below). The `radial_comparison_3d` block in
`mr_brain_image.json` reports every correlation with the phantom and the receiver noise
(`receiver_noise_sigma`). With the Geant4-derived proton densities (2026-12-16, adjoint and
[iterative](#iterative-radial-reconstruction) reconstructions of the same samples, encoded with
the [NUFFT](#gridded-non-uniform-fft); time is for the whole comparison on one Apple-silicon
core):

| Grid | Spokes | Radial samples | Adjoint r | Iterative r (iterations) | Cartesian r | Cartesian within the ball r | Time |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 16³ | 403 | 6,851 | 0.964 | 0.976 (8) | 0.976 | 0.977 | 0.2 s |
| 24³ | 905 | 22,625 | 0.955 | 0.965 (12) | 0.973 | 0.966 | 0.6 s |
| 48³ | 3,620 | 177,380 | 0.955 | 0.980 (24) | 0.986 | 0.990 | 4.5 s |
| 64³ | 6,434 | 418,210 | 0.955 | 0.979 (27) | 0.987 | 0.991 | 12 s |
| 96³ | 14,477 | 1,404,269 | 0.952 | 0.977 (36) | 0.988 | 0.991 | 46 s, 4 GB peak memory |

The adjoint trails the Cartesian inverse FFT, because it leaves the blur of the radial
point-spread function in place. The iterative reconstruction removes most of that blur. The
last column says how much of the remaining gap the trajectory itself causes:

- **What the spokes can reach.** Full spokes of n + 1 samples reach n/2 k-space steps from the
  centre in every direction, a ball. A Cartesian acquisition also samples the cube's corners
  outside that ball, 48% of its samples. `within_sphere` zeroes those corners in the Cartesian
  samples, and the inverse FFT of the rest is what a perfect reconstruction of the radial
  coverage could give. At 16³ and 24³ the iterative image is within 0.001 of it: the radial
  acquisition is limited by its coverage there, not by its reconstruction.
- **What the reconstruction still loses.** From 48³ up the ball reference beats even the full
  Cartesian image (dropping the corners also drops their noise), and the iterative image trails
  it by 0.010–0.014. That loss is the reconstruction's. Two remedies were measured and rejected
  on 2026-12-16: a circulant (T. Chan) preconditioner for the conjugate gradients, and modelling
  the readout decay. The preconditioner reaches the noise level sooner by fitting high-frequency
  noise, which plain conjugate gradients' early stop holds back (64³: 0.959 against 0.978); even
  without noise it gains nothing (32³ after 100 iterations: 0.974 against 0.975). The readout
  decay varies by under ±2% over a spoke, too little to matter.

Larger grids became practical with the NUFFT: the run time grows roughly as the number of
samples (n³) times the kernel's 8³ points, plus FFTs of twice the grid. The test checks
that the spokes meet the Nyquist spacing, that an off-axis sample equals its voxel sum (with
both methods), that an off-centre point reconstructs on its own voxel, that the archive replays
both reconstructions, and that the NUFFT matches the direct sums on off-grid samples in 2D and 3D
and is the exact adjoint of itself.

### Stack-of-stars comparison

Add `--stack-of-stars-size 48` to acquire the volumetric phantom as a *stack of stars*, a
common clinical 3D trajectory (for example in free-breathing abdominal scans). It mixes the two
acquisitions above:

- along z it is Cartesian: a phase-encode gradient Gz, stepped for a fixed time before each
  readout, selects one of n k-space *partitions* (kz planes), exactly as the Cartesian 3D
  acquisition does;
- within each partition it is radial: the same 2⌈πn/4⌉ full spokes through the centre as the
  2D radial comparison, at the same angles on every partition.

So every partition is a 2D radial image of one kz plane. Samples crowd near the kz axis as 1/r,
not 1/r² as in a kooshball, and the density compensation is the 2D weight |r|. The spokes reach
n/2 steps from the kz axis on every partition, a cylinder that holds π/4 (79%) of the Cartesian
cube, against π/6 (52%) for the kooshball's ball. The comparison reuses the kooshball's
machinery unchanged: the shared receiver noise, the NUFFT, the density-compensated adjoint and
the Toeplitz conjugate gradients with the discrepancy stop.

The run directory gains `mr_brain_stack_of_stars.npz` (samples, `(kx, ky, kz)` coordinates,
weights, readout times, the phantom, both reconstructions, the Cartesian reconstruction and the
Cartesian samples restricted to the cylinder, `cartesian_within_cylinder_reconstruction`). The
`stack_of_stars_comparison` block in `mr_brain_image.json` reports every correlation, the
partition and spoke counts and the NUFFT check. That check now includes two spokes of the
partition through the echo (kz = 0). Errors are relative to the largest value checked, and
without the centre sample that value is small, which inflates them (1e-6 instead of 5e-8 at
24³). With the Geant4-derived proton densities (2026-12-21, one Apple-silicon core):

| Grid | Spokes per partition | Samples | Adjoint r | Iterative r (iterations) | Cartesian r | Cartesian within the cylinder r | Time |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 16³ | 26 | 7,072 | 0.964 | 0.983 (3) | 0.976 | 0.976 | 0.2 s |
| 24³ | 38 | 22,800 | 0.956 | 0.976 (4) | 0.973 | 0.969 | 0.5 s |
| 48³ | 76 | 178,752 | 0.966 | 0.989 (6) | 0.986 | 0.989 | 4.1 s |
| 64³ | 102 | 424,320 | 0.966 | 0.988 (6) | 0.987 | 0.989 | 11 s |
| 96³ | 152 | 1,415,424 | 0.966 | 0.989 (7) | 0.988 | 0.990 | 38 s, 4.2 GB peak memory |

What the table shows:

- **The solver is not what limits the kooshball.** With about as many samples as the kooshball
  (1,415,424 against 1,404,269 at 96³), the same conjugate gradients bring the stack within
  0.001 of its coverage reference in 6 or 7 iterations. The kooshball stays 0.010–0.014 below
  its ball after 24–36. Its loss therefore comes from sampling k-space along 3D spokes, which
  leave the outer shells sparse (density 1/r²), not from the reconstruction method.
- **The lead over Cartesian at 16³ and 24³ is noise, not coverage.** The stack takes about 1.7
  times as many samples as the Cartesian volume, each with the same receiver noise (a longer
  scan), and the early stop of the conjugate gradients filters noise. Without noise the
  converged stack image stays at or below the Cartesian one (16³: 0.986 against 0.989).

The test checks that each partition carries the 2D spokes at the Cartesian kz, that samples equal
their voxel sums with both methods, that an off-centre point reconstructs on its own voxel, that
`within_cylinder` keeps exactly the cylinder, that the archive replays both reconstructions, and
that the stack beats the kooshball at equal samples while staying below the noise-free Cartesian
image.

### Turning the partitions and skipping spokes

Two options change how a stack is sampled. Both work for the stack of stars above and for the
stack of spirals below.

- `--partition-rotation golden` turns each partition by the *golden angle* from the one before it
  (111.25° for spokes, 222.5° for spirals), an angle that never repeats. Neighbouring partitions
  then sample different directions. The default, `aligned`, uses the same angles everywhere.
- `--stack-acceleration 4` keeps one spoke in four, evenly spread. Clinical scans skip spokes to
  save time. The missing ones show up as streaks in the image. With aligned partitions the streaks
  fall in the same place on every slice; with golden ones they differ and partly average out.

Measured at 48³ with the Geant4-derived proton densities (2026-12-23). *Excitations* counts the
readouts, which sets the scan time; the Cartesian volume needs 2,304 of them and reaches r = 0.986:

| Trajectory | Kept | Excitations | Iterative r, aligned | Iterative r, golden |
| --- | --- | --- | --- | --- |
| Stars | all | 3,648 | 0.9889 | 0.9889 |
| Stars | 1/2 | 1,824 | 0.9862 | 0.9864 |
| Stars | 1/4 | 912 | 0.9708 | 0.9731 |
| Stars | 1/8 | 480 | 0.9462 | 0.9495 |
| Spirals | all (6 per partition) | 288 | 0.9875 | 0.9880 |
| Spirals | 1/2 (3) | 144 | 0.9443 | 0.9280 |
| Spirals | 1/3 (2) | 96 | 0.7176 | 0.8526 |

- **For stars the golden angle helps a little, and only when spokes are missing.** The gain is
  0.002–0.003 at a quarter and an eighth of the spokes, and nothing at full sampling.
- **For spirals the result is mixed.** At half the interleaves the aligned stack is better by
  0.016; at a third the golden one is better by 0.135. At 64³ the golden stack wins at half.
  Turning each partition by the golden fraction of the *gap* between arms instead did no better.
  Skipping spiral arms costs far more than skipping spokes, so sample spirals fully here.

### Stack-of-spirals comparison

Add `--stack-of-spirals-size 48` to read out each partition along *spirals* instead of spokes. A
spiral starts at the centre of k-space and winds outwards, so one readout covers far more of the
plane than one straight spoke. This is why fast clinical protocols use them.

A spiral keeps turning, so its gradient changes all the time. Two machine limits then set how fast
it can go (`SPIRAL` and `PROTOCOL` in the driver):

- the gradient never exceeds the Cartesian readout gradient, so consecutive samples are never more
  than one k-space step (1/FOV) apart;
- the *slew rate*, how fast the gradient changes, stays below 120 T/m/s, a common clinical limit.

The driver speeds each arm up as fast as both limits allow. It starts slowly at the centre, where
the arm turns tightly. Several arms, called *interleaves*, are turned against each other so that
neighbouring ones lie one k-space step apart. The driver adds interleaves until each reads out
within 5 ms. Every sample is weighted by the k-space area it stands for. Everything else is shared
with the stack of stars: the partitions, the receiver noise, the NUFFT and both reconstructions.

With the Geant4-derived proton densities (2026-12-23, one Apple-silicon core):

| Grid | Interleaves per partition | Excitations (Cartesian) | Samples | Adjoint r | Iterative r (iterations) | Cartesian r | Cartesian within the cylinder r |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 16³ | 1 | 16 (256) | 3,552 | 0.943 | 0.977 (3) | 0.976 | 0.976 |
| 24³ | 2 | 48 (576) | 11,472 | 0.948 | 0.970 (3) | 0.973 | 0.969 |
| 48³ | 6 | 288 (2,304) | 89,280 | 0.976 | 0.988 (3) | 0.986 | 0.989 |
| 64³ | 11 | 704 (4,096) | 211,904 | 0.978 | 0.986 (3) | 0.987 | 0.989 |
| 96³ | 24 | 2,304 (9,216) | 718,848 | 0.985 | 0.987 (4) | 0.988 | 0.990 |

The spirals come within 0.003 of what their coverage allows, with 4 to 16 times fewer excitations
than the Cartesian volume and 6 to 26 times fewer than the stack of stars. The 96³ run takes 26 s
and 5.5 GB. **What this table does not show:** its magnet is perfectly uniform, which favours
spirals. The [next section](#a-field-the-head-disturbs) repeats the comparison without that favour.

The archive is `mr_brain_stack_of_spirals.npz`, and the `stack_of_spirals_comparison` block in
`mr_brain_image.json` reports the readout time and the gradient and slew actually reached, next to
their limits. The tests recompute both limits from the sampled positions, check that the arms are
one step apart and that the weights add up to the sampled disc, compare samples with direct voxel
sums, and place an off-centre point.

### A field the head disturbs

A scanner's field is only uniform until someone lies in it. Tissue magnetises slightly and air does
not, so the field bends where the two meet, above all around the sinuses. A proton in a field that
is off by a little precesses at a slightly wrong rate: it is *off resonance* by f Hz. Every sample
taken t seconds after the excitation then carries an extra phase of f · t turns. A short readout
barely notices. A spiral that reads for 5 ms turns 100 Hz into half a turn between its first and
last sample, and the image blurs.

```bash
build/render-venv/bin/python scripts/run_magnetic_resonance_brain.py --off-resonance-size 48
```

`--off-resonance-size` (since 2026-12-26) images one head with three trajectories, each in a uniform
field and in the field that head itself disturbs. `--off-resonance-tesla` sets the magnet (1.5 T by
default), and `--off-resonance-readout-ms 5 10 20` compares several spiral lengths.

**The field error is computed, not declared.** The driver declares how strongly each tissue
magnetises (its *susceptibility*, in `OFF_RESONANCE`) and applies the law of a small magnetic dipole
to the anatomy. It then subtracts the average and the three linear gradients, as a scanner's
centre-frequency and shim adjustments do.

- The values are water −9.035 ppm and air +0.37 ppm
  ([review](https://pmc.ncbi.nlm.nih.gov/articles/PMC4406874)), with brain tissue within 0.1 ppm of water,
  and fat 0.29 ppm above water ([head-and-neck study](https://pmc.ncbi.nlm.nih.gov/articles/PMC7612304)).
  No sourced value for skull was found, so it takes water's.
- The phantom had no air inside the head. This comparison opens one cavity the size of a sinus
  behind the forehead (28 × 18 × 22 mm).
- At 1.5 T the error runs from −201 to +303 Hz. 98.6% of the head stays within 1 ppm (64 Hz), and the
  extremes, 3 to 5 ppm, touch the cavity. A
  [review of off-resonance](https://arxiv.org/abs/2205.01028) gives under 1 ppm for most of the brain and
  about 2 ppm at air interfaces, so this cavity is on the hard side.

**The correction uses a measured map.** Each stack is acquired twice, the second time 1 ms later. The
phase a voxel gains in between gives its frequency. The reconstruction then includes that frequency
in its model of every sample. It never reads the true field. The price is a second scan.

Results at 48³ with the Geant4-derived proton densities. Each cell gives the correlation with the
phantom over the whole volume, then within 30 mm of the cavity's centre:

| 1.5 T | Excitations | Uniform field | Disturbed, ignored | Disturbed, corrected |
| --- | ---: | --- | --- | --- |
| Cartesian (0.8 ms readout) | 2,304 | 0.986 / 0.974 | 0.977 / 0.931 | – |
| Stars (0.8 ms) | 3,648 | 0.989 / 0.980 | 0.979 / 0.916 | 0.980 / 0.920 |
| Spirals, 5 ms | 288 | 0.987 / 0.974 | 0.970 / 0.804 | 0.971 / 0.855 |
| Spirals, 10 ms | 144 | 0.985 / 0.967 | 0.964 / 0.741 | 0.965 / 0.797 |
| Spirals, 15 ms | 96 | 0.985 / 0.966 | 0.961 / 0.686 | 0.963 / 0.757 |

- **Every trajectory loses signal at the cavity.** The field changes so fast there that protons
  inside one voxel fall out of step before the readout starts, 5 ms after the excitation. The
  Cartesian image drops from 0.974 to 0.931 near the cavity for this reason alone, and no
  reconstruction can bring that signal back.
- **Spirals pay for their speed near air.** They lose four times as much there as the Cartesian
  image, and more with every extra millisecond. Correction recovers 0.05 to 0.07 but does not catch
  up. Far from the cavity the difference is small, which is why the whole-volume numbers look mild.
- **At 3 T everything doubles.** The field error scales with the magnet: near the cavity the
  Cartesian image falls to 0.822, and the 5 ms spirals to 0.660, or 0.725 corrected.
- **Finer grids suffer less.** At 96³ the corrected 5 ms spirals reach 0.928 near the cavity against
  0.964 for Cartesian, because the field changes less across a smaller voxel.
- **The map must be smoothed.** A voxel's raw map is off by about 10 Hz, and over a 15 ms readout that
  error does more harm than the field: the corrected image fell from 0.961 to 0.903 over the volume.
  Averaging the phase over neighbours (a Gaussian of 0.75 voxels, chosen from seven widths on this
  phantom) removes most of the noise. Using the object's true field instead of the map gives about
  the same images, so the map no longer limits the result.

**Fat is a harder case.** Protons in fat precess 3.5 ppm slower than in water, 224 Hz at 1.5 T. The runs above
ignore that. With it, the 5 ms spirals drop to 0.918 over the volume, and correction barely helps
(0.922); at 10 ms and longer it makes the image worse. The scalp's fat is thinner than a voxel here, so one voxel
holds both frequencies and no single map value is right. At 96³, where voxels are finer than the fat,
correction works (0.953 to 0.975). Clinical spiral scans suppress fat or separate it from
water for the same reason.

The `off_resonance_comparison` block of `mr_brain_image.json` holds every number for both cases
(`tissue_field`, `tissue_field_and_fat_shift`), and `mr_brain_off_resonance.npz` the images and field
maps. A run takes about 25 s at 48³, and about 4 minutes and 4 GB at 96³.
[`mr_off_resonance.py`](../../scripts/mr_off_resonance.py) splits the extra phase into a few Fourier
transforms, and handles each slice on its own. The tests compare it with explicit sums over every voxel, the
dipole field of a magnetised sphere with magnetostatics, and a uniform offset with the whole-pixel
shift it must cause in a Cartesian image.

### One receiver noise level

Both acquisitions of a comparison use one receiver sampling at one readout bandwidth, so every
sample carries the same receiver noise whatever the trajectory (`receiver_noise_sigma`). In 2D
it is `noise_fraction` × the peak sample, per component. In 3D it is scaled by 240/√n³, which
keeps the image-domain signal-to-noise ratio of a 240² Cartesian image for an n³ Cartesian
volume. A radial acquisition takes more samples than n³ at that level (about 1.6 times as many
at 96³), as a longer scan would.

Before 2026-12-16 the 3D radial acquisition used the 2D level without the 3D scale. Its samples
therefore carried 240/√n³ times the Cartesian noise: about 3.9 times as much at 96³, and less
than the Cartesian samples below 39³. The table above uses the shared level. At 96³ the
adjoint rose from 0.915 to 0.952 and the iterative image from 0.971 to 0.977. At 16³ the
iterative image no longer beats the Cartesian one (0.982 → 0.976). It had won only because it
was given less noise.

## Remaining work

The README brain GIF and the catalog thumbnail were rendered with the earlier FFT-of-phantom
acquisition; recapturing them is a gated media task. T1/T2-weighted sequences (they need a
Geant4-anchored relaxation proxy), real BrainWeb ingestion, the remaining 3D reconstruction
loss from 48³ up (0.010–0.014 below the within-the-ball reference, which the stack of stars
shows to be the kooshball's sampling), grids beyond 96³ (memory), and separating fat from water
off resonance are queued in the
[resonance roadmap](../../AGENTS/scenarios/resonance/ROADMAP.md#priority-queue).
