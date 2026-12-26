# Magnetic resonance and MRI — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P1** · R3 · Magnetic-resonance forward dynamics migration (ledger row 3) and a proton density → image cascade (inference queue). (owned by the [scenarios/migrations queue](../migrations/ROADMAP.md#priority-queue))
- **P3** · R2 · T1/T2-weighted sequences (needs a Geant4-anchored relaxation proxy), real BrainWeb ingestion, non-Cartesian trajectories. Spin-warp phase encoding landed 2026-11-28, the 2D radial comparison 2026-12-04 and the 3D radial (kooshball) comparison 2026-12-08. The iterative (Toeplitz conjugate-gradient) radial reconstruction landed 2026-12-09 (3D 48³ r 0.979 against Cartesian 0.986), and the gridded non-uniform FFT for the radial encoding, adjoint and Toeplitz kernel on 2026-12-14 (48³ in 4.4 s instead of about 25 s; 64³ and 96³ now run). On 2026-12-16 the 3D radial acquisition took the Cartesian receiver noise (it had 3.9× more per sample at 96³) and the comparison gained a Cartesian reference restricted to the spokes' ball: radial is coverage-limited up to 24³ (0.965 against 0.966). The stack-of-stars comparison landed 2026-12-21: its iterative image stays within 0.001 of the Cartesian samples inside its cylinder from 48³ to 96³ (96³: 0.989 against 0.990, 7 iterations) with the same solver and about as many samples as the kooshball. Open: the kooshball's reconstruction loss from 48³ up (96³: iterative 0.977 against 0.991 within the ball, 36 iterations), which the stack shows comes from its 3D radial sampling, not from the solver (a circulant preconditioner and decay modelling were measured and rejected; try a weighted least-squares stop that accounts for the 1/r² density, or a finer reconstruction grid); grids beyond 96³ (4 GB peak memory there for both 3D trajectories: a smaller padding with a wider kernel, or single precision, each checked against the direct sums); off-resonance landed 2026-12-26 (`--off-resonance-size`: near an air cavity 5 ms spirals fall from 0.974 to 0.804, 0.855 with a measured field map, against Cartesian 0.931; residuals are the two items below); undersampled spirals (r falls to 0.94 at half the interleaves; golden-angle partitions, also landed 2026-12-23, help stars but not spirals reliably): try a variable-density spiral that keeps the centre fully sampled. ([detail](#magnetic-resonance-mrinmr-track--standing-objective))
- **P3** · R2 · Fat and water off resonance (2026-12-26). Where a voxel holds both, no single frequency describes it: at 48³ correction gains 0.004 over the volume for 5 ms spirals and loses 0.01 to 0.02 at 10 and 15 ms. Solve for a water and a fat image together (the shift is known, 3.5 ppm; the map gives the rest), from the two echoes already acquired, and grade both images. ([guide](../../../docs/scenarios/magnetic_resonance_imaging.md#a-field-the-head-disturbs))
- **P3** · R2 · Off-resonance scope (2026-12-26). Aligned stacks only (golden rotation breaks the slice separation; the kooshball has no model); skull susceptibility is water's for want of a source; the air cavity is one authored ellipsoid; the field acts through its voxel average, so the signal lost to gradients inside a voxel is not modelled (an echo earlier than 5 ms, or a model of that gradient, would recover some); the smoothing width was picked on the phantom it is graded on. The field map also doubles the scan: measure it at low resolution or from the first milliseconds of each arm. ([handbook](AGENTS.md))
- **gated** · R6 · Recapture the README brain GIF and catalog thumbnail with the spin-warp acquisition (they still show the FFT-of-phantom pipeline). ([detail](#magnetic-resonance-mrinmr-track--standing-objective))

## Magnetic-resonance (MRI/NMR) track — standing objective

Build up a magnetic-resonance experiment the TRECH way: Geant4 + material physics supply
everything that is genuinely measurable, and the "know-what" (Larmor constant, tissue relaxation)
is used only to grade the gap-to-truth.

- **[Stage 1 landed 2026-07-04]** `examples/scenarios/testscenario_magnetic_resonance/testscenario_magnetic_resonance.js`: a
  5 cm³ water cube, a static-field + swept-RF apparatus, and detection of the free-induction-decay
  "output" signal. Geant4 builds the phantom + a copper receiver-coil volume and — through the new
  **material-composition engine surface** (`materialProbe`/`ctx.materials`, `MaterialProbe.{hpp,cpp}`)
  — supplies the ¹H (proton) number density that sets the equilibrium magnetization; the deterministic
  hook layer runs the Bloch spin dynamics. The Larmor line is **discovered** from the FID carrier
  (feeding only the proton gyromagnetic ratio γ + the machine field B0 — no water-specific know-what):
  γ/2π recovered **42.5768 MHz/T** vs CODATA 42.5775 (0.001%), Geant4 water proton density
  **6.686e22/cm³** = literature (0.006%), T2* recovered to 0.1%. Guarded by `magnetic_resonance_water`
  (category `resonance`, 7/7, incl. a `material_probes`↔`ctx.materials` cross-check). Honest scope:
  Geant4 does not simulate nuclear spin — the spin dynamics are the hook-layer physics-for-comparison.
- **[Stage 2 landed 2026-07-04]** virtual tissues with **REAL Geant4 photon emission** (no C++):
  shared scenario `testscenario_magnetic_resonance_tissues.js` + multi-run driver
  `scripts/run_magnetic_resonance_tissues.py`. Per NIST tissue the driver reads the Geant4-computed
  ¹H number density (`material_probes` — an ignorant material fact) and emits a **proportional** number
  of excitation primaries; Geant4 then produces **every consequent photon** and a NaI detector shell
  scores the REAL deposited energy (`receiver_coil volume_edep_mev`). The detected per-tissue signal is
  a genuine Monte-Carlo tally whose emission count came from Geant4's own proton prediction, and it
  reproduces MRI proton-density contrast — cortical bone **0.59× water** (proton ratio 0.583; the gap is
  the radiographic photon-yield term), corr(signal, proton density) **0.9996**, byte-reproducible.
  (2026-11-10: the NaI shell's five plates were made non-overlapping after the engine overlap check
  found the side plates overlapping each other and the cap; before the fix the overlapping shell
  gave bone 0.600× and corr 0.9995. `magnetic_resonance_tissue_contrast` stays 5/5.)
  Guarded by `magnetic_resonance_tissue_contrast` (5/5). Honest scope: the excitation-per-proton is a
  labelled proxy (Geant4 can't make nuclear spins radiate RF); REAL = the Geant4-set emission count +
  the Geant4-transport detection tally.
- **[Stage 3 landed 2026-07-05]** spatial encoding → an **actual 1D image line** (no C++):
  `examples/scenarios/testscenario_magnetic_resonance_imaging/testscenario_magnetic_resonance_imaging.js`. Geant4 builds a real
  multi-tissue phantom (a row of NIST-tissue voxels along the readout axis, incl. an **air gap** →
  black and **cortical bone** → dark) with real transport, and supplies each voxel's ¹H density via
  `ctx.materials`. The hook layer applies a readout gradient (`ω(x)=γ(B0+Gx·x)`), synthesizes the
  quadrature readout and **DFT-reconstructs the proton-density profile**: positions recovered from
  peak frequency to **0.001 mm**, amplitude↔proton corr **1.0**, air gap 0.01 (black) / cortical bone
  0.59 (dark) — a recognizable image, byte-reproducible. Guarded by `magnetic_resonance_image_line`
  (6/6).
- **[Stage 4 landed 2026-07-05]** a full **2D brain MRI image** (no C++):
  `examples/scenarios/testscenario_magnetic_resonance_brain/testscenario_magnetic_resonance_brain.js` + `scripts/run_magnetic_resonance_brain.py`.
  A procedural, [BrainWeb](https://brainweb.bic.mni.mcgill.ca/brainweb/anatomic_normal_20.html)-inspired
  axial head phantom (skull, scalp/fat, CSF, cortical grey-matter ribbon, white-matter core, lateral
  ventricles, deep grey nuclei) supplies the anatomy; **each pixel's brightness is the Geant4-computed
  mobile-¹H (proton) density** of its tissue (declared as water-content proxy materials, so Geant4
  turns the biological water fraction into an absolute ¹H number density); a 2D k-space acquisition +
  FFT reconstruct the image. Result: a genuine proton-density MRI — bright CSF/ventricles, grey > white
  matter, bright fat, dark skull, black background — with per-tissue intensity↔proton-density
  **r = 0.998** and reconstruction fidelity **r = 0.966**, byte-reproducible. Rendered
  `tools/viz/demos/magnetic_resonance_brain.png` (README hero). Guarded by
  `magnetic_resonance_brain_image` (7/7). Honest scope: the anatomy is a digital phantom and the
  k-space/FFT is signal processing; the contrast is Geant4-derived.
- **[Spin-warp acquisition landed 2026-11-28]** `scripts/run_magnetic_resonance_brain.py` no longer
  takes `fft2(rho)` as its "acquisition". The phantom is drawn at twice the scanner resolution and
  acquired through a declared protocol (`PROTOCOL`: 62.5 kHz readout, 1 ms phase encode, TE 5 ms,
  one uniform 40 ms readout decay, 0.1% receiver noise): every k-space sample is the explicit voxel
  sum under Gx = 8.16 mT/m and the n-th Gy step (0.130 mT/m), the FOV follows from
  1/(γ̄·Gx·dwell) = 180 mm, and the inverse FFT reconstructs on that grid. The 3D volume phase-encodes
  y and z. New flags: `geometry_from_gradients` (head half-widths 71.82/88.17 mm vs the object's
  72.00/88.13 mm, error 0.18 mm, tolerance half a pixel 0.375 mm) and `miscalibration_detected`
  (gradients 3% weak shrink them by 2.19 mm). Contrast is unchanged (intensity↔proton r 0.999,
  reconstruction r 0.964 vs 0.966 before, air 0.095 vs 0.097; 3D r 0.999/0.989). The case is 9/9
  flags and 16/16 declared family checks; `tests/test_mr_brain_acquisition.py` (CTest
  `trech_mr_brain_acquisition`) checks the FOV, point-source registration in 2D/3D, exact FFT
  equivalence on grid and the 3% rescale. Guide: [docs/scenarios/magnetic_resonance_imaging.md](../../../docs/scenarios/magnetic_resonance_imaging.md).
  The committed README GIF/thumbnail were not recaptured (gated media).
- **[2D radial comparison landed 2026-12-04]** `--radial-size 64` encodes the 2×-oversampled
  phantom with 102 full spokes of 65 samples. The 64² image reconstructed with the
  density-compensated direct adjoint has r = 0.933 against the scanner-grid phantom.
  The run archives its samples and weights as `mr_brain_radial.npz`. The radial arrays match
  exactly on replay. The Cartesian outputs match when radial acquisition is enabled or disabled
  and pass all nine checks. [Acquisition guide](../../../docs/scenarios/magnetic_resonance_imaging.md#radial-comparison)
- **[3D radial comparison landed 2026-12-08]** `--radial-3d-size 24` encodes the 2×-oversampled
  volumetric phantom with 905 full spokes of 25 samples on a golden-angle hemisphere spiral
  (⌈π n²/2⌉ spokes; nearest neighbours at most one k step apart at the Nyquist radius, checked
  in the test). The density-compensated (r², centre 1/12) direct 3D adjoint reaches r = 0.958
  against the scanner-grid phantom, against 0.973 for the Cartesian 3D reconstruction of the
  same object and grid (16³: 0.965 / 0.976; 48³: 0.949 / 0.986, 14 s). `mr_brain_radial_3d.npz`
  archives samples, coordinates, weights and both reconstructions; the reconstruction replays
  exactly from the archive. The end-to-end driver still passes all nine checks, and the 2D
  radial r stays 0.9325. [Acquisition guide](../../../docs/scenarios/magnetic_resonance_imaging.md#3d-radial-comparison)
- **[iterative radial reconstruction landed 2026-12-09]** `reconstruct_radial_iterative` solves
  E^H E x = E^H y by conjugate gradients, applying E^H E through its Toeplitz embedding (exact
  against the explicit operator in the test, 2D and 3D), and stops by the discrepancy principle
  at the protocol's noise level, never reading the phantom. Same samples, adjoint → iterative:
  2D 64² r 0.933 → 0.985 (8 iterations); 3D 16³ 0.967 → 0.982 (Cartesian 0.976), 24³
  0.958 → 0.968 (0.973), 48³ 0.952 → 0.979 (0.986), about 25 s for the 48³ comparison. Reported in
  `radial_comparison[_3d].iterative`, archived as `iterative_reconstruction` and replayed exactly
  by `tests/test_mr_brain_acquisition.py` (15 tests). Residuals are in the priority queue.
- **[gridded non-uniform FFT landed 2026-12-14]** `scripts/mr_nufft.py` (`RadialNufft`,
  Kaiser–Bessel, 8 points per axis, 2× padding) replaces the direct voxel sums for the radial
  samples, the adjoints and the Toeplitz kernel; `--radial-encoding direct` keeps the sums as the
  reference. Each run re-checks four spokes against the direct sums
  (`radial_comparison[_3d].encoding.check`: samples 1.9e-8, adjoint 3.6e-7 relative at 48³), and
  the archives record `encoding_method`. Correlations are unchanged to four places (2D 64² 0.933
  → 0.985; 3D 24³ 0.958 → 0.968, 48³ 0.952 → 0.979). Time for the 3D comparison: 48³ 4.4 s
  (about 25 s direct), 64³ 11 s (0.945 → 0.975, Cartesian 0.987), 96³ 42 s and 4 GB peak
  memory (0.915 → 0.971, Cartesian 0.988). The end-to-end driver at 96³ still passes 9/9 checks.
  Tests: `tests/test_mr_brain_acquisition.py` (18, three new: NUFFT against direct sums on
  off-grid samples in 2D/3D with odd and even grids plus the exact-adjoint dot test; both methods
  reconstruct the same comparison; bad inputs).
- **[shared receiver noise and coverage reference landed 2026-12-16]** `receiver_noise_sigma`
  gives every acquisition one per-sample noise level (2D noise_fraction × peak; 3D × 240/√n³).
  The 3D radial path had left out the 3D scale, so its samples carried 240/√n³ times the
  Cartesian noise: 3.9× at 96³, and less than the Cartesian samples below 39³. That made the old
  16³ win and part of the 96³ gap artefacts. The 3D comparison now also reconstructs the
  Cartesian samples inside the n/2-step ball the spokes reach (`within_sphere`,
  `cartesian_within_sphere_corr`, archived). Iterative / Cartesian / ball with Geant4 proton
  densities: 16³ 0.976 / 0.976 / 0.977, 24³ 0.965 / 0.973 / 0.966, 48³ 0.980 / 0.986 / 0.990,
  64³ 0.979 / 0.987 / 0.991, 96³ 0.977 / 0.988 / 0.991 (adjoint 0.915 → 0.952 at 96³). Measured
  and rejected: a T. Chan circulant preconditioner (64³ 0.959 against 0.978; noise-free 32³
  after 100 iterations 0.974 against 0.975) and decay modelling (under ±2% across a spoke). The
  driver passes 9/9 at 24³, 48³, 64³ and 96³. Tests: `tests/test_mr_brain_acquisition.py` (20,
  two new: shared noise measured on both acquisitions, the ball and its coverage of every spoke;
  the 3D archive replay adds the ball reconstruction).
- **[stack-of-stars comparison landed 2026-12-21]** `--stack-of-stars-size n`
  (`stack_of_stars_encoding`): the 2D comparison's 2⌈πn/4⌉ spokes of n + 1 samples on each of n
  Cartesian kz partitions, phase encoded like the Cartesian 3D acquisition, 2D |r| density
  compensation, the same receiver noise, NUFFT, adjoint and Toeplitz conjugate gradients as the
  kooshball. `within_cylinder` (the Cartesian samples within n/2 steps of the kz axis, π/4 of the
  cube) is its coverage reference. The NUFFT check now includes the echo partition
  (`stack_check_spokes`), so its error is relative to the DC sample (5e-8 samples, 4e-7 adjoint).
  Adjoint / iterative (iterations) / Cartesian / cylinder with Geant4 proton densities: 16³
  0.964 / 0.983 (3) / 0.976 / 0.976, 24³ 0.956 / 0.976 (4) / 0.973 / 0.969, 48³ 0.966 / 0.989 (6)
  / 0.986 / 0.989, 64³ 0.966 / 0.988 (6) / 0.987 / 0.989, 96³ 0.966 / 0.989 (7) / 0.988 / 0.990
  (38 s, 4.2 GB). The iterative image reaches its coverage reference, where the kooshball with
  about as many samples trails its ball by 0.010–0.014 after 24–36 iterations, so that loss is
  the kooshball's 3D radial sampling. Its lead over the noisy Cartesian image at 16³ and 24³
  comes from noise, not coverage: 1.7× as many samples at the same per-sample noise (a longer
  scan) and the discrepancy stop. Without noise it stays at or below the Cartesian image (16³
  converged 0.986 against 0.989). Tests: `tests/test_mr_brain_acquisition.py` (26, six new: the
  partition layout and cylinder, samples against direct sums, point registration, the cylinder
  reference, archive replay, and stack against kooshball at equal samples with the noise-free
  Cartesian bound).
- **[off-resonance landed 2026-12-26]** `--off-resonance-size n` (`mr_off_resonance.py`): the dipole
  field of the head's own tissues around one air cavity, after a linear shim (1.5 T: −201 to
  +303 Hz, 98.6% within 1 ppm), disturbs Cartesian, star and spiral acquisitions of the same object.
  Stacks are reconstructed ignoring it and with a field map from a second echo. Near the cavity
  (48³): Cartesian 0.974 → 0.931; stars 0.980 → 0.916 → 0.920 corrected; spirals 5 / 10 / 15 ms
  0.804 / 0.741 / 0.686 → 0.855 / 0.797 / 0.757; at 3 T 5 ms spirals 0.660 → 0.725. Raw maps harm
  long readouts; 0.75-voxel smoothing fixes that. Checked against dense sums, a magnetised sphere
  and whole-pixel shifts; earlier comparisons stay byte-identical. The first version used 3D Toeplitz
  kernels; separating slices along kz gives the same images more than ten times faster.
- **[stack of spirals and golden-angle partitions landed 2026-12-23]** `--stack-of-spirals-size n`:
  interleaved Archimedean spirals on the Cartesian kz partitions, as fast as the Cartesian readout
  gradient and a 120 T/m/s slew limit allow, with interleaves added until each reads out within
  5 ms. `--partition-rotation golden` and `--stack-acceleration R` apply to both stacks. Spirals,
  iterative r (interleaves per partition, excitations against Cartesian): 16³ 0.977 (1, 16/256),
  24³ 0.970 (2, 48/576), 48³ 0.988 (6, 288/2,304), 64³ 0.986 (11, 704/4,096), 96³ 0.987 (24,
  2,304/9,216; 26 s, 5.5 GB), within 0.003 of the cylinder reference everywhere. Stars at 48³,
  aligned → golden: R = 1 0.9889 → 0.9889, 2 0.9862 → 0.9864, 4 0.9708 → 0.9731, 8 0.9462 → 0.9495.
  Spirals: R = 1 0.9875 → 0.9880, 2 0.9443 → 0.9280, 3 0.7176 → 0.8526. Measured and not kept: a
  turn by the golden fraction of the arm gap (same mixed spiral result). Tests:
  `tests/test_mr_brain_acquisition.py` (31, five new: the rotation and the kept spokes, gradient and
  slew recomputed from the samples with the arm spacing and the summed areas, samples against direct
  sums and point registration for both rotations, archive replay and quality against the stars with
  fewer excitations, golden stars at R = 1 and 4).
- **[optional future]** T1/T2-weighted sequences (relaxation contrast, needs a Geant4-anchored
  relaxation proxy) and real BrainWeb data ingestion remain open MRI extensions.
