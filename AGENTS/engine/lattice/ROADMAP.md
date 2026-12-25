# Lattice methods and field-evolution arbitration — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Related owners: [Learned state and pair operators](../operators/ROADMAP.md) · [Water and fluid comparisons](../../scenarios/fluids/ROADMAP.md) · [Lava lamp thermofluid](../../scenarios/fluids/lava/ROADMAP.md) · [Scenario law migration ledger](../../scenarios/migrations/ROADMAP.md).

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P1** · R3 · Make the arbitration beat the best full-coverage single method in every phase, not only overall. Keep the comparisons on each method's own cells too. Since 2026-12-23 no window is lost: over 16 held-out temperatures of the lamp and the furnace, 46 of 48 windows win and two tie exactly (one method chosen everywhere). Since 2026-12-24 a trusted leader opens the frozen furnace, 7 to 11 % better overall. What keeps this open: (1) the decayed mean can still come into use one call before a jump, which cost the furnace openings up to 6 % against the last error alone, and the best possible per-cell choice at 1820 K is 10.5 K against 13.1 K now; (2) on the learned operator's own cells the arbitration still trails that operator in three of nine frozen furnace openings (1680, 1715 and 1785 K, by up to 4 %; it was eight) and at the lamp's 343 and 350 K (0.0049 vs 0.0027, 0.0078 vs 0.0041 K); (3) some wins are thin (1680 K last, 0.42060 vs 0.42066 K). Measured and rejected: letting last errors overrule a leader that predicts changes almost nothing on the furnace (own errors already decide about 95 % of its frozen cells) and hurts the lamp. Next: tell a coming jump from noise by the call's own context (the drives rise before the errors do), and grade it on temperatures not used to design it. ([detail](#2026-12-24-unseen-leader), [detail](#2026-12-23-error-reading))
- **P2** · R3 · Open question: should continuum fields emerge from the engine? Scenarios no longer declare fields (2026-11-20); only validation companions do, to grade. If fields should emerge, the engine would derive them from the declared materials, composition and structure: the region and cells from geometry volumes (the canonical config carries their shapes, placements and materials), the transport properties from the cascade over the Geant4 base, and the exchanges from contacts and conditions. The validation declarations would then grade that emergent field. Decide with the owner first. ([detail](AGENTS.md#points-to-keep-stable))
- **P2** · R4 · The `learned_operator` forgets (default `DomainLearner` forgetting), so an exported state covers only the late phase it saw last. Deployed frozen on its own regime, it predicted 14% of cells in the opening window, against 51% while it was learning; it abstained on the rest. A uniform sample of everything it met (`forgetting = 1`) was measured on 2026-12-25. It covers 90 to 96 % of a new furnace's opening instead of 16 %, and frozen furnace runs end 0 to 28 % better as a replacement (13 to 46 % better after two learning temperatures). On the lamp it doubles the first interval's error, through one cell the error laws misjudge, so it is not adopted. Fix the laws' memory of openings first ([inference queue](../inference/ROADMAP.md#priority-queue)), then adopt it and re-pin the lamp and furnace records in the same change. ([detail](#2026-12-25-two-learning-temperatures))
- **P2** · R4 · Teacher-only grading. On the lamp and the furnace, the reference is the scenario's own authored column or operator output. The `learned_operator`'s wins (0.067 K lamp, 2.3 K furnace on its cells) therefore measure how well it distils that teacher, not physical accuracy. The summary labels them since 2026-12-03 (`reference_kind: "teacher"`, `independent_anchor: false`, [record](#2026-12-03--convective-walls-and-the-reference-kind)). Remaining: add a teacher-free score next to them: twin self-consistency for every method, or a Geant4/measured anchor where one exists. Gate 4 (independent anchor) still blocks adoption until then. The last-error rule (2026-12-23) also needs a graded call one interval back: a deployment without references falls back to the median prior and the near laws, which no recorded run measures yet. ([detail](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19))
- **P2** · R4 · Twin evidence is biased high. The self-consistency twin is coarser than the main lattice (`twin_ratio` default 1.5, `FieldMethods.hpp`), so the twin-vs-main difference overstates the main lattice's own error. Where no reference exists, that biases the arbiter against the lattice methods. Estimate the main lattice's error instead, for example with a Richardson-style correction from two twin ratios or a finer twin on a sub-window, and check on the lamp that the corrected estimate tracks the reference-graded error. ([detail](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19))
- **P2** · R2 · The furnace's declared diffusivity, the cascade `conduction_coefficient` (0.0185 s⁻¹ per face) times pitch², makes the conductive lattice 74–85 K off in every window. The run's own illustrative pair law is 0.004 s⁻¹ for batch|batch. Either the cascade output or the declaration mapping is wrong; the engine's verdict says the declared property does not describe the charge. Reconcile them, and the floor/roof coupling declared at the same coefficient. Since 2026-12-04 the engine measures it: `neighbour_set_operator` infers 1.5 mm²/s from the run's own field (pair law × pitch² = 1.6 mm²/s, declared 7.4 mm²/s) and an exchange weight of 0.57 on the declared floor/roof rate. ([detail](AGENTS.md#recorded-arbitration-on-the-glass-furnace-default-150-ticks-2026-11-19))
- **P2** · R3 · Dispersive free surfaces: `lattice_shallow_water` (2026-12-05) is the long-wave limit, so a wave whose length is not much larger than the depth runs too fast (linear theory: ω² = g k tanh(k H) against g H k²; at kH = 0.8 it is 9 % fast). The glass of water's first sloshing mode has kH ≈ 3. Register a dispersive free-surface method (a Boussinesq-type or non-hydrostatic layer scheme, or a 3D free-surface lattice tracking a fill fraction) and grade both on a deep-water seiche. ([detail](#2026-12-05--free-surface-shallow-water-lattice))
- **P2** · R5 · Nonlinear free-surface verification: the shallow-water lattice is graded only against linear references at 0.5 % of the depth. At 5 % it departs from the linear seiche by about a tenth of a call's change, as nonlinear advection should, but nothing checks that departure. Add a nonlinear analytic case (Stoker's dam break over a wet bed, or Thacker's oscillation in a paraboloid once a bed is supported) to `trech_shallow_water` and to the free-surface field case. ([detail](#2026-12-05--free-surface-shallow-water-lattice))
- **P3** · R3 · Shallow-water lattice numerics: a compressive wave damps at (τ − ½)(1 − gH)k²/2, 2.7 times the shallow-water equations' ν k²/2 at the default Courant number (the equilibrium's third moment is h u whatever g h, `Trech.Methods.ShallowWater.feq_third_xxx`); a multiple-relaxation-time collision with its own bulk rate could remove it. Also: free-slip curved walls for cylinders (the no-slip staircase puts the first sloshing mode 1.3 % low at R = 24 nodes), non-flat beds, wetting and drying, and a linear sub-cell reconstruction for nudges, which today spread a cell's residual evenly over its nodes. ([detail](#2026-12-05--free-surface-shallow-water-lattice))
- **P2** · R3 · Time-varying body acceleration: `FieldProperties::bodyAccelerationM2S` is fixed when a field is created, so a shaken container (the `glass_of_water_shaken` free surface in the glass frame) cannot be declared. Accept a per-call acceleration in `ctx.evolveField` (an exchange-like input every method sees, also usable by the convective lattice), keeping the config hash of fields that do not use it. ([detail](#2026-12-05--free-surface-shallow-water-lattice))
- **P2** · R3 · A field surrogate trained on a real system. Harvest the lamp's and the furnace's transitions (`options.record_transitions` in their validation companions, emitted under a tag), train with `trech-train-surrogate --source hook_emits --expand`, commit the checkpoint, and grade it held out (lamp heater 318 K, furnace 1820 K) against the online learners. Only the test's slab trains one today. On its held-out regime it lowers the arbitrated error only through the median prior: it is selected for 0.2 % of cells, and the online neighbour-set operator predicts better (0.008 against 0.019). ([detail](#2026-12-05--offline-trained-field-surrogates))
- **P2** · R4 · Provenance of field surrogates. Checkpoints from `TRECH_FIELD_MODELS` are named by SHA-256 in the field summary (`field_surrogates`, per-method `sha256`), but not in `trech_provenance.jsonl` `models_loaded` or the trech-ml usage journal, and the config hash does not change with the variable. Record them in the run_end provenance record and the store journal. ([detail](#2026-12-05--offline-trained-field-surrogates))
- **P3** · R3 · Field surrogate edges: an input that was constant in training (`interval_s` on a fixed frame clock) has a measured radius of 0, so any other value makes the checkpoint abstain on every cell; decide whether the trainer should widen such inputs. A TorchScript checkpoint with its `.io.json` sidecar meets the contract but is not yet tested as a field method. An exported field state lists its candidates, so a state exported under another `TRECH_FIELD_MODELS` set does not restore. ([detail](#2026-12-05--offline-trained-field-surrogates))
- **P2** · R3 · Neighbour-set operator depth (landed 2026-12-04 with one global linear readout over a fixed pair basis):
  - a trained set encoder (a `generic_surrogate_v3` DeepSets/MPNN over the neighbour set) in place of the fixed antisymmetric basis, keeping the pair exchange antisymmetric so the total is still kept;
  - per-domain readouts that stay conservative (one law per link, shared by its two cells), so the furnace's post-heating windows (12–14 K with one law) can be followed;
  - a sub-stepped (integrated) readout for intervals whose diffusion number exceeds about ½ (furnace about 2.7 per tick), fitted through the rollout rather than one interval at a time; the range bound is the only guard today and never acted on the recorded runs;
  - cylinder `side` walls are not attached to any cell (`walls_not_represented`).

  ([detail](#2026-12-04--neighbour-set-operator))
- **P2** · R4 · Stale evidence for learned methods in a frozen arbiter. A restored arbiter's evidence for a method comes from the exporting run, including calls before that method had a law. In `trech_field_evolution_cross_run` the frozen arbiter therefore uses `neighbour_set_operator` too little in the opening window, which that method predicts well from call 1 once restored: arbitrated 0.136 against 0.022 for the set operator alone on its own regime, and 0.134 against 0.081 on the held-out one. The last-error rule (2026-12-23) made both frozen runs beat learning from scratch (0.163 and 0.137), and the test holds them to that, but it acts only where the leader abstains or the cell is unseen. Discount or re-grade evidence gathered before a learned method's first fit. Also decide whether frozen deployments should let learned methods keep fitting while the arbiter stays frozen. ([detail](#2026-12-04--neighbour-set-operator))
- **P3** · R4 · The arbitration context carries no exchange rate. On the cross-run held-out regime the reference's explicit exchange step (rate · dt = 1) pins the exchange cell to its target every call, where persistence is exact, and the restored evidence favours the set operator there. The last-error rule (2026-12-23) hides this in a graded run (frozen last window 0.0169 before, 0.0011 now). Without references it would return. Add the per-interval exchange fraction (rate × interval) to the context so a pinned cell is a context of its own. ([detail](#2026-12-04--neighbour-set-operator))
- **P2** · R5 · Declared walls on a real system: `lattice_dirichlet` is graded only on the exact two-wall conduction solution in `trech_field_evolution`; no validation companion declares `boundary.walls`. Declare the furnace's floor and roof (or the lamp's heater plate) where the authored model holds a face, and record whether `lattice_dirichlet` wins those cells over the exchange-driven lattices. A wall value must be a declared condition of the system, never a fitted number. ([detail](#2026-11-28--dirichlet-walls-from-declared-boundary-values))
- **P3** · R5 · Heated-floor convection in 3D: the convective lattice's held walls are graded only by conduction (no body force) in `trech_field_evolution_walls` and by the D2Q9 core lattice's Rayleigh–Bénard onset in `trech_lattice_continuum`. Grade a 3D heated-floor box through `FieldEvolution` above and below its onset (the critical Rayleigh number of a finite box with no-slip side walls is higher than 1708 and needs a published reference), in its own CTest entry, since the Mach-bounded timestep makes it slow. ([detail](#2026-12-03--held-walls-at-a-bounded-scalar-relaxation-and-a-split-test))
- **P2** · R3 · Declare continuum fields in more scenarios:
  - solute transport in `testscenario_osmotic`/`testscenario_efflux`, a particle-count field that needs a `sphere` region and noise-aware grading;
  - the `aerodynamics_reference` gas, which is strict-only today and needs a predictive switch; its compressible flow is outside every current method, so persistence or the learned operator should emerge;
  - the `glass_of_water_shaken` free surface: column heights of the particle surface in the glass frame, declared as `quantity: "free_surface_height"` (the method exists since 2026-12-05; the shaking needs the time-varying acceleration above, and its sloshing is deep water, see dispersive free surfaces).

  ([detail](AGENTS.md#goal))
- **P2** · R4 · Deterministic learner capacity. `hostComputeBudget()` times the host, so unpinned predictive arbitration varies run to run (furnace middle window 0.39–0.70 K). Recorded runs pin `TRECH_COMPUTE_BUDGET` and the summary records it. Decide whether engine-internal learners should take a declared capacity by default. ([detail](AGENTS.md#points-to-keep-stable))
- **P2** · R2 · A cascade output for the carrier's own viscosity: the lamp's declaration borrows the effective dynamic viscosity that drives wax drag. ([detail](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19))
- **P2** · R7 · Cost: the convective lattice dominates (3.9·10⁸ cell-steps on the lamp) yet is selected for 1–3 % of cells. Its free-fall timestep bound is ≈50× more conservative than the observed flow (Mach 0.0026). Add a deterministic, observed-Mach-controlled dt and kernel speed-ups (loop fusion, deterministic threading). Consider letting the arbiter's evidence pause a method that has not been selected for many calls, with a periodic probe. ([detail](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19))
- **P2** · R5 · Temporal convergence of the convective lattice (Mach target 0.15 → 0.075) since the staggered-mode fix, and an independent 3D convection anchor with uncertainty at the lamp's aspect ratio. ([detail](#promotion-gates))
- **P3** · R6 · Studio: show the per-cell selection, method fields, coverage, policies and per-method error domains from the `field_evolution` emits. ([detail](AGENTS.md#source-map))
- **P3** · R5 · Measure the residual after overlap nudging on non-aligned grids in the lamp and furnace, including the convective twin, and compare it with their graded one-step error before changing the correction. ([detail](#overlap-projection-and-nudging))
- **gated** · Adoption (owner): once the gates below pass, decide whether a scenario such as the lamp adopts the engine's arbitrated `field` instead of its authored column, retiring the column to a validation reference through the [migration ledger](../../scenarios/migrations/ROADMAP.md). ([detail](#promotion-gates))

<a name="2026-12-25-two-learning-temperatures"></a>

## 2026-12-25 — Learning at two temperatures

- [x] A field state can keep learning in a later run: save it with `export_field_state=true` and
  `export_field_rows=true`, load it with `continue_field_state`. The validator does this with
  `--train-at 1750 1600`. CTest `trech_field_evolution_invariant` covers it on both scenarios: learning
  goes on, the scenario's own output is unchanged, contradictory options stop the run.
- [x] Frozen after one or two learning temperatures, pinned budget, overall RMSE in K against the
  scenarios' own teachers. A second temperature costs accuracy at every held-out one, also at those
  nearest to it:

| Learned at | Furnace 1550 K | 1680 K | 1820 K | 1880 K | Lamp 312 K | 325 K | 343 K |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| One temperature (furnace 1750 K, lamp 333.15 K) | 5.291 | 7.212 | 7.568 | 8.613 | 0.0233 | 0.0417 | 0.0710 |
| Two in turn (then 1600 K, 350 K) | 6.655 | 8.127 | 9.881 | 10.722 | 0.0420 | 0.0854 | 0.1594 |

  After two temperatures every held-out run still beats the best full-coverage method overall, but four
  of seven opening windows lose to it: the furnace at 1550 K (11.52 against 11.35 K) and the lamp at 312,
  325 and 343 K (by 4, 10 and 20 %). After one temperature none does.
- [x] Cause: both learners forget. After the second run the learned operator holds nothing of the first,
  and the error laws describe the calm end of the second.
- [x] Learned operator variants, frozen, overall RMSE in K (experiment binaries, not in the engine,
  measured before the error laws' sparse support measure of the same day):

| State | Furnace 1550 / 1680 / 1820 / 1880 K | Lamp 312 / 325 / 343 K |
| --- | ---: | ---: |
| Forgetting operator (the engine's), one temperature | 5.29 / 7.21 / 7.57 / 8.61 | 0.023 / 0.042 / 0.071 |
| Non-forgetting instead, one temperature | 4.58 / 5.76 / 5.48 / 7.53 | 0.024 / 0.080 / 0.148 |
| Both as candidates, one temperature | 4.53 / 6.02 / 5.88 / 7.50 | 0.040 / 0.082 / 0.154 |
| Non-forgetting instead, two temperatures | 3.65 / 5.75 / 7.43 / 7.75 | 0.041 / 0.082 / 0.153 |

  The furnace gains. The lamp loses its first interval, where one cell of 24 carries the whole
  difference; its later windows improve by 15 to 50 % with both candidates.
- [ ] Residual (queued P2 above): adopt the non-forgetting operator once that cell is judged right.

<a name="2026-12-24-unseen-leader"></a>

## 2026-12-24 — A trusted leader opens the frozen runs

- [x] In a frozen run's first graded interval no cell has an error of its own yet. Every cell that is
  also unseen took the median prior there. Now it takes the leader if that method beat the median
  over the whole learned run ([rule and measurements](../inference/ROADMAP.md#trusting-the-leader-on-unseen-contexts-2026-12-24)).
- [x] Results under the pinned 300 GFLOPS budget, RMSE in K against the scenarios' own teachers. The
  middle and last windows and the two learning runs are unchanged. So are all seven lamp runs, to the
  last digit. Only one cell each of the 312, 343 and 350 K runs has neither an own error nor a
  prediction by the leader. The totals refuse the next method there (closer than the median in the
  log score, worse in the summed one), and the median was indeed closer in all three:

| Frozen run | Overall before | Overall / best full-coverage | Opening before | Opening / best full-coverage |
| --- | ---: | ---: | ---: | ---: |
| Furnace 1550 K | 5.914 | 5.290 / 10.292 | 10.240 | 9.157 / 11.607 |
| Furnace 1600 K | 6.373 | 5.749 / 10.800 | 11.038 | 9.957 / 12.495 |
| Furnace 1640 K | 7.116 | 6.526 / 11.833 | 12.310 | 11.288 / 13.654 |
| Furnace 1680 K | 7.781 | 7.212 / 12.553 | 13.463 | 12.477 / 15.137 |
| Furnace 1715 K | 7.615 | 7.002 / 13.013 | 13.178 | 12.114 / 15.960 |
| Furnace 1785 K | 8.201 | 7.575 / 14.180 | 14.201 | 13.116 / 17.999 |
| Furnace 1820 K | 8.224 | 7.568 / 14.842 | 14.242 | 13.107 / 19.180 |
| Furnace 1850 K | 7.934 | 7.224 / 15.296 | 13.741 | 12.511 / 19.919 |
| Furnace 1880 K | 9.238 | 8.612 / 13.580 | 15.954 | 14.866 / 19.998 |

- [x] 46 of 48 windows beat the best full-coverage method, 2 tie exactly and none loses
  (`scripts/validate_field_transfer.py --require-gain --require-windows`).
- [x] On the learned operator's own cells that operator alone was ahead in eight of nine furnace
  openings. It is now ahead in three (1680, 1715, 1785 K, by up to 4 %) and at the lamp's 343 and 350 K.
- [x] All 16 recorded runs pass the arbiter laws, including `transfer.recorded_*`
  ([formal record](../formal/ROADMAP.md#transfer-2026-12-24)).
- [ ] The evidence is weak for the operator itself: the leader is the learned operator, which imitates
  the law that supplies the reference. The Geant4 case is the particle observer.
- [ ] Residual (queued P1 above): the mean reading's late switch in the openings, and the operator's
  own cells at 1680, 1715, 1785 K.

<a name="2026-12-23-error-reading"></a>

## 2026-12-23 — Two readings of a method's own errors

- [x] Diagnosis: the windows still lost to persistence were nearly steady ones. There the last
  error is mostly noise, so the choice hopped between methods that each had a lucky tick.
- [x] `ErrorReading` keeps, per cell and method, the last error and a decayed geometric mean
  (forgetting = the arbiter's `policy_forgetting`, floor = its error floor; no new parameter). A
  decayed log-ratio score of the two readings' picks decides which is in use, scored only on the
  cells own errors decided in that call. Law pair `arbiter.error_reading`
  ([formal record](../formal/ROADMAP.md#error-reading-and-evidence-start-2026-12-23)).
- [x] How it was graded. The rule was designed offline on the nine runs of the record below, fixed,
  and then scored on nine further temperatures. Scoring only decided cells was chosen afterwards,
  from the design runs alone (it removes a 10 % opening cost on the learning lamp). The engine then
  reproduced the offline choices exactly on all 18 runs.
- [x] Results under the pinned 300 GFLOPS budget, RMSE in K against the scenarios' own teachers,
  **arbitrated / best full-coverage method** († designed on; the others were not):

| Run | Last error only, overall | Overall | Opening | Middle | Last |
| --- | ---: | ---: | ---: | ---: | ---: |
| Lamp 312 K | 0.02330 | 0.02330 / 0.04334 | 0.03981 / 0.06927 | 0.00598 / 0.01260 | 0.002978 / 0.008731 |
| Lamp 318 K † | 0.03184 | 0.03184 / 0.06293 | 0.05446 / 0.09838 | 0.00800 / 0.01777 | 0.003374 / 0.010625 |
| Lamp 325 K † | 0.04163 | 0.04163 / 0.08844 | 0.07131 / 0.13366 | 0.01008 / 0.02206 | 0.003650 / 0.011622 |
| Lamp 329 K | 0.04949 | 0.04949 / 0.10436 | 0.08511 / 0.15449 | 0.00945 / 0.02540 | 0.003789 / 0.013348 |
| Lamp 338 K | 0.06342 | 0.06345 / 0.14370 | 0.10855 / 0.20147 | 0.01502 / 0.03481 | 0.008375 / 0.018168 |
| Lamp 343 K † | 0.07089 | 0.07085 / 0.16496 | 0.12146 / 0.22891 | 0.01585 / 0.03961 | 0.007387 / 0.020515 |
| Lamp 350 K | 0.09800 | 0.09926 / 0.19243 | 0.17061 / 0.26807 | 0.01885 / 0.04510 | 0.009730 / 0.030930 |
| Lamp 333.15 K learning † | 0.07181 | 0.07182 / 0.12716 | 0.12370 / 0.17522 | 0.01166 / 0.03288 | 0.005854 / 0.016294 |
| Furnace 1550 K | 5.931 | 5.914 / 10.292 | 10.240 / 11.607 | 0.28826 / 0.36180 | 0.010502 / 0.010748 |
| Furnace 1600 K † | 6.373 | 6.373 / 10.800 | 11.038 / 12.495 | 0.13915 / 0.21434 | 0.001797 / 0.001837 |
| Furnace 1640 K | 7.112 | 7.116 / 11.833 | 12.310 / 13.654 | 0.61091 / 0.74349 | 0.007867 / 0.007890 |
| Furnace 1680 K † | 7.476 | 7.781 / 12.553 | 13.463 / 15.137 | 0.44908 / 0.50078 | 0.42060 / 0.42066 (was lost) |
| Furnace 1715 K | 7.317 | 7.615 / 13.013 | 13.178 / 15.960 | 0.56489 / 0.59068 | 0.10899 / 0.11022 (was lost) |
| Furnace 1785 K | 7.957 | 8.201 / 14.180 | 14.201 / 17.999 | 0.33019 / 0.34125 (was lost) | 0.004902 / 0.006355 |
| Furnace 1820 K † | 7.749 | 8.224 / 14.842 | 14.242 / 19.180 | 0.24069 / 0.25010 (was lost) | 0.00000732 (tie) |
| Furnace 1850 K | 7.934 | 7.934 / 15.296 | 13.741 / 19.919 | 0.15534 / 0.16434 (was lost) | 0.00000982 (tie) |
| Furnace 1880 K † | 9.236 | 9.238 / 13.580 | 15.954 / 19.998 | 0.97614 / 1.00614 | 0.73704 / 0.92276 |
| Furnace 1750 K learning † | 22.857 | 22.857 / 28.304 | 39.588 / 49.022 | 0.38854 / 0.49655 | 0.004765 (tie) |

- [x] Costs: furnace openings +6.1 % (1820 K), +4.1 % (1680 and 1715 K), +3.1 % (1785 K), and
  1880 K middle +5.6 % and last +1.8 %. Two calls make most of it: the mean came into use just
  before a jump (1820 K call 5: 19.4 → 38.9 K; 1680 K call 6: 12.3 → 29.2 K).
- [x] Negative results: overruling a predicting leader by its last errors (the previous next step)
  gains nothing on the furnace and loses on the lamp; gating the mean on total error too leaves the
  1820 K middle window lost.
- [x] `scripts/validate_field_transfer.py` holds out four lamp and seven furnace temperatures by
  default, and `--require-windows` fails on any window worse than the best full-coverage method.
- [ ] Residual (queued P1 above): the opening cost, the learned operator's own cells, thin wins.

<a name="2026-12-23-last-error"></a>

## 2026-12-23 — Last errors decide where the evidence cannot

- [x] Diagnosis from the recorded arbiter batches of the 2026-12-20 runs. The lost windows came
  from two kinds of cell: those where the leader abstains (the next method of the global order was
  used, whatever its record there) and, in restored runs, unseen ones (the median prior was used).
- [x] Rule in `MethodArbiter::step`, once a ranking exists, on those cells only: the predicting
  method with the lowest own error at that cell over the last interval (`MethodArbiterBatch::lastError`,
  which `FieldEvolution` supplies after a graded call). Without one, an unseen cell keeps the
  median prior, a seen cell of a restored arbiter takes the lowest predicted error among laws that
  are not remote, and any other follows the leader order. No parameter. Law pair
  `arbiter.last_error` ([formal record](../formal/ROADMAP.md#recorded-laws-and-last-errors-2026-12-23)).
- [x] Selection never changes a method's prediction (every call restarts from the reference), so the
  rule was scored exactly on recorded batches before it entered the engine, and the engine then
  reproduced those scores. It was designed on the two learning runs, 318 K and 1820 K. The other
  five temperatures were run afterwards.
- [x] Results under the pinned 300 GFLOPS budget, RMSE in K against the scenarios' own teachers,
  **arbitrated / best full-coverage method** (before → after for the run):

| Run | Overall before | Overall | Opening | Middle | Last |
| --- | ---: | ---: | ---: | ---: | ---: |
| Lamp 333.15 K learning | 0.08039 | 0.07181 / 0.12716 | 0.12369 / 0.17522 | 0.01166 / 0.03288 | 0.005854 / 0.016294 |
| Lamp 318 K frozen | 0.06424 | 0.03184 / 0.06293 | 0.05446 / 0.09838 | 0.00800 / 0.01777 | 0.003374 / 0.010625 |
| Lamp 325 K frozen | 0.08731 | 0.04163 / 0.08844 | 0.07131 / 0.13366 | 0.01008 / 0.02206 | 0.003650 / 0.011622 |
| Lamp 343 K frozen | 0.16777 | 0.07089 / 0.16496 | 0.12156 / 0.22891 | 0.01561 / 0.03961 | 0.007585 / 0.020515 |
| Furnace 1750 K learning | 23.027 | 22.857 / 28.304 | 39.588 / 49.022 | 0.38854 / 0.49655 | 0.004765 / 0.004765 (tie) |
| Furnace 1600 K frozen | 11.261 | 6.373 / 10.800 | 11.038 / 12.495 | 0.13994 / 0.21434 | 0.001797 / 0.001837 |
| Furnace 1680 K frozen | 12.653 | 7.476 / 12.553 | 12.933 / 15.137 | 0.45243 / 0.50078 | **0.44617 / 0.42066** |
| Furnace 1820 K frozen | 14.287 | 7.749 / 14.842 | 13.420 / 19.180 | **0.25364 / 0.25010** | 0.00000732 / 0.00000732 (tie) |
| Furnace 1880 K frozen | 14.997 | 9.236 / 13.580 | 15.954 / 19.998 | 0.92469 / 1.00614 | 0.72398 / 0.92276 |

- [x] Both 2026-12-20 last-window losses are now a win (lamp, learned cells) and a tie (furnace).
- [ ] Costs and what is left (queued P1 above; the record above closes the two bold losses to
  persistence). On the learned
  operator's own cells, the four frozen furnace runs and the 343 K lamp improved by 1.6 to more
  than 10 times, but still trail that operator in the furnace openings and at 343 K. (At 318 and
  325 K the arbitration already chose the operator on all its cells.) In the learning runs the
  opening own-cell error rose from 0.0401 to 0.0513 K on the lamp (operator alone 0.0548) and from
  5.947 to 5.959 K on the furnace (alone 5.949, so a win became a 0.2 % loss). The learning run of
  `trech_field_evolution_cross_run` opens at 0.1634 instead of 0.1584.
- [x] `trech_field_evolution_cross_run`, frozen, first / last window: own regime 0.1504 / 0.0024 →
  0.1362 / 0.0024, held-out regime 0.1407 / 0.0167 → 0.1338 / 0.0011. Both now beat learning from
  scratch in the opening window, and the test holds them to it.
- [x] `scripts/validate_field_transfer.py` replays several held-out temperatures side by side
  and can check each run's recorded arbiter calls against the proved laws (`--law-checker`).
- [x] Negative finding: without a pinned compute budget two identical runs differ in the twin's
  error estimates (learner capacity is timed on the host, queued above), so
  `trech_field_evolution_invariant` pins it for the pair of runs whose records it compares.

<a name="2026-12-20-field-transfer"></a>

## 2026-12-20 — Local uncertainty and frozen field transfer

- [x] A high-leverage error estimate now widens the margin for leaving the leader.
  On the lamp at 50 s the leader's error law had h ≈ 3.9·10⁸ on cell 0. The earlier
  switch to persistence cost 0.535 K vs the leader's 0.003 K. Under the pinned budget,
  default lamp opening RMSE on the learned operator's cells fell from 0.055206 to 0.040105 K
  vs 0.054796 K. Furnace opening on those cells fell from 5.96346 to 5.94726 vs 5.94886 K.
  The original furnace result rounded away a final-window loss. Ordinary emits in both
  full runs matched the pre-change baseline byte for byte.
- [x] Field exports retain the learned operator's leverage guard and each error law's fit
  statistics independently of training rows. Both validation companions support frozen
  transfer. `trech_field_evolution_invariant` verifies no feedback or change in saved
  state. The [comparison script](../../../scripts/validate_field_transfer.py) checks population,
  budget, teacher labels and exact state equality. Results in K under the pinned 300 GFLOPS
  budget, **arbitrated / best full-coverage RMSE**, one-step teacher agreement:

| Run | Overall | Opening | Middle | Last |
| --- | --- | --- | --- | --- |
| Lamp 333.15 K learning | 0.08039 / 0.12716 | 0.13825 / 0.17522 | 0.01521 / 0.03288 | 0.006701 / 0.016294 |
| Lamp 318 K frozen | 0.06424 / 0.06293 | 0.11029 / 0.09838 | 0.01227 / 0.01777 | 0.008175 / 0.010625 |
| Furnace 1750 K learning | 23.027 / 28.304 | 39.882 / 49.022 | 0.38918 / 0.49655 | 0.004844 / 0.004765 |
| Furnace 1820 K frozen | 14.287 / 14.842 | 23.176 / 19.180 | 6.886 / 0.250 | 5.273 / 0.00000732 |

- [x] Gate 2 on the whole run passes for the furnace only. The best full method in both
  frozen runs is the set operator. Persistence gives 0.1934 and 29.975 K. Both restored
  policies stayed on the recent leader with the median prior in unseen contexts (0.24%
  of lamp selections, 58.32% of furnace selections). Frozen lamp leverage abstention
  fired on 3.24% of predictions. Phase gaps remain P1 above. Neither teacher is an
  independent anchor.
- [x] Both defaults start at t = 0. A positive first timestamp now sets the thermal
  lattices' and twin's clocks. `trech_field_evolution_walls` compares a 32 s start
  with a zero start, including the twin difference and the analytic wall solution.

## 2026-12-08 — Leverage abstention of the learned operator

- [x] Diagnosis of the lamp's middle window (call 56, cell 22, the learned operator predicting
  301.37 K against about 298.4 K). Its routed domain (351 rows) held one heating-front row that
  carried the exchange, exposure and load drives together (each about 24σ out) and one lone row
  with a nonzero load drive (3.03·10⁻⁶). The ridge fit passed through the lone row (hat value
  0.998) and left the load drive a standardised weight of 370. Cell 22's load drive of
  5.09·10⁻⁶ was inside the box tolerance and near the joint support (remoteness 0.6), but its
  leverage under the fit was 5.7, and the law added +0.167 span.
- [x] `DomainLearner` keeps the inverse of each law's regularised weighted Gram matrix from its
  last fit (not exported) and `predict` reports a row's leverage under the law that predicted it
  (new optional output). `learned_operator` abstains where it exceeds 1, folds it into its
  `remoteness` descriptor and reports `leverage_abstained_share`. No other learner user reads
  it, so `ctx.learnDomains`, the arbiter's error laws and the deploy gates are unchanged.
- [x] Measured under the pinned budget: lamp run 0.0976 → 0.0819 K, windows 0.1380 / 0.0975 /
  0.0064 → 0.1407 / 0.0160 / 0.0065 K (best full-coverage single method 0.1752 / 0.0329 /
  0.0163 K), the learned operator's middle-window RMSE 0.1009 → 0.0054 K; it fired on 0.2 % of
  cell predictions. Furnace unchanged (run 23.03 K, windows 39.88 / 0.392 / 0.0048 K; it never
  fired). `trech_domain_learner` gains the lamp's geometry as a test (leverage 4.0 > 1 at
  remoteness 0.58). The field-evolution CTests pass unchanged.
- [x] Frozen leverage and the opening own-cell loss were addressed in the
  [2026-12-20 comparison](#2026-12-20-field-transfer).

## 2026-12-05 — Phase arbitration: evidence count and zero-interval calls

- [x] `MethodArbiterOptions::evidenceCalls` (default 2, exported as `evidence_calls`, with
  `distinguishing_calls`): evidence replaces the median prior once that many graded calls have
  separated the methods above the error floor. A state saved earlier restores with 1, its old
  behaviour.
- [x] `MethodArbiterBatch::ranks`: `FieldEvolution` passes `interval > 0`. A zero-interval call
  (a field's first declaration) trains the error laws but updates no leader, policy, evidence
  count, totals or `phases`.
- [x] `arbitrated_rmse_own` per method in the summary and each phase (the arbitration on that
  method's own cells).
- [x] Measured on the lamp and the furnace under the pinned budget
  ([record](AGENTS.md#phase-arbitration-evidence-count-and-zero-interval-calls-2026-12-05)):
  furnace run 25.84 → 23.02 K, heating window 44.90 → 39.87 K, and every window beats each
  method on its own cells; lamp run unchanged at 0.0976 K, middle window still 0.0975 against
  the set operator's 0.033 K.
- [x] Negative results recorded: a triangle-inequality consensus guard (removed) and dropping
  zero-interval calls entirely (broke `trech_field_evolution`'s learned-policy share).
- [x] `trech_field_evolution_cross_run`: the held-out "frozen no worse than scratch" bound
  passed only through the scratch run's blind second call. The frozen figure is unchanged
  (0.1409 → 0.1410); the bound now applies to the continued restore. The frozen method gap is
  queued (stale evidence item).
- [x] The lamp's middle window: closed 2026-12-08 by leverage abstention ([below](#2026-12-08--leverage-abstention-of-the-learned-operator)).

## 2026-12-05 — Free-surface (shallow-water) lattice

- [x] Kernel `trech::lattice::ShallowWater` ([`ShallowWater.hpp`](../../../include/trech/core/ShallowWater.hpp)):
  D2Q9 BGK with Zhou's shallow-water equilibrium, Zhou's body-force term, a zero-momentum
  relaxation/constant source, free-slip box walls (specular reflection at the half-way plane, a
  permutation because a box is a product domain) or bounce-back staircase walls, `nudgeDepth`
  (keeps each velocity) and `rescaleTime` (keeps each depth and physical velocity; the
  non-equilibrium part is scaled by the step ratio to first order). Built with
  `-ffp-contract=off`.
- [x] `trech_shallow_water` (new CTest entry, 0.3 s in Release): equilibrium moments; a lake at rest
  stays at rest (box and cylinder); a disturbed closed basin keeps its volume to 1e-15; a box
  seiche at √(gH)·π/L within 0.011 %; a cylinder's first sloshing mode at √(gH)·1.8412/R within
  1.28 % (staircase); a constant horizontal acceleration tilts the surface to a/g within 10⁻⁶;
  relaxation and constant sources exact; a nudge keeps velocities; a seiche advanced at
  alternating steps matches the fixed step within 4·10⁻⁶ of a 10⁻² amplitude.
- [x] Development finding, now a test: the seiche decays at 1.0975·10⁻⁴ per step against
  ν k²/2 = 4.02·10⁻⁵. Chapman–Enskog on this equilibrium gives a longitudinal viscosity
  (τ − ½)(1 − gH), not ν = (τ − ½)/3: 1.0964·10⁻⁴, within 0.1 % of the measurement. The test
  asserts the derived rate; the difference from the shallow-water equations is queued.
- [x] Method `lattice_shallow_water` registered in `FieldMethods.cpp` (one `registerFieldMethod`
  entry), applicable only to `properties.quantity: "free_surface_height"` (new
  `FieldProperties::quantity`, default `scalar`, unknown values refused), one cell per column,
  downward gravity, no declared walls. Columns map to nodes by horizontal overlap. The step is
  set by `options.wave_courant` (new, default 0.3, in (0, 1]) at the highest declared level; each
  call is reached exactly by the fewest steps no longer than that, rescaling when the step
  changes (uniform calls rescale once). τ = ½ + 3ν dt/dx², floored at 0.501 (stable down to
  0.5005 in a development sweep up to 30 % disturbances); the summary reports the floor and the
  viscosity the lattice runs with. Descriptors `froude`, `surface_slope`. A column that empties
  fails the method. Before the exact-time step, the lattice lagged each call by up to one step;
  the per-call step removed that lag.
- [x] `trech_field_evolution_free_surface` (case 9, about 50 s, learner-bound): a 400 × 20 mm basin, 20 columns, 20 mm deep,
  calls every 0.05 s, `reference_kind: "analytic"` (linearised shallow-water solutions with the
  declared ν, at 0.5 % of the depth):
  - seiche: shallow-water lattice 0.00009 mm against 0.0085 (persistence) and 0.0086
    (neighbour-set operator). The learned operator is exact after its first window (0.00014 over
    the run): one standing mode is a per-cell damped oscillator, an affine law over the cell's
    level and recent change;
  - a travelling pulse (100 modes): 0.0002 mm against 0.0030 (learned operator), selected for
    every cell of the later windows;
  - a basin set into constant horizontal acceleration from rest: 0.0010 mm against 0.0071, the
    last window's arbitration equal to it;
  - exclusions: a scalar field, stacked cells, no gravity; water's viscosity reports the τ floor
    (5·10⁻⁶ m²/s at 10 mm cells); an unknown quantity throws.
  - a field first declared at t = 100 s starts its lattice there (the scalar lattices start at
    0, queued above).
  At 5 % of the depth the lattice's error against the linear seiche was 0.0082 of 0.085 for
  persistence, whatever the cell size (20, 10, 5 mm): nonlinearity, not discretization. The
  references therefore stay at 0.5 %, and nonlinear verification is queued.
- [x] Lean pair `Trech.Methods.ShallowWater` ([formal roadmap](../formal/ROADMAP.md#shallow-water-equilibrium-2026-12-05)).
- [x] No scenario declares a free surface yet: the lamp's and furnace's candidates are unchanged
  (the method is excluded there, with its reason), and `trech_field_evolution_invariant` and the
  cross-run restore pass unchanged.

## 2026-12-05 — Offline-trained field surrogates

- [x] Any checkpoint `GenericSurrogate` loads is a field method when its inputs are field-call
  features (the six context drives in span units, or `interval_s`) and its one output is
  `d_field_span`, the change over the interval in span units (`FieldMethods.hpp`). It predicts
  `state + span · d_field_span`, abstains where a cell's inputs leave its measured domain
  (per-feature radius or joint starvation), contributes its standardized `remoteness` to the
  arbitration context, and learns nothing. Exported state `trech_field_surrogate_v1` is its
  content SHA-256: a restore against another checkpoint throws.
- [x] The engine registers them, never a scenario: `TRECH_FIELD_MODELS` (a path list of files or
  directories) is read once, before the first field is built. Files that break the contract are
  skipped with their reason, and the summary reports both under `field_surrogates`. The method is
  `surrogate:<file stem>`; the same content registered twice keeps one name, and different content
  under a taken name is refused.
- [x] Training rows: `FieldEvolutionOptions::recordTransitions` (`options.record_transitions` in
  `ctx.evolveField`) returns each graded call's rows (`transitions`, plus `field_span`), which
  `trech-train-surrogate --source hook_emits --expand` reads once a companion emits them. Checked
  with the real trainer (`--linear`) on synthetic rows: its JSON meets the contract and the engine
  ran it from `TRECH_FIELD_MODELS`.
- [x] `trech_field_evolution_surrogate` (new CTest entry, about 20 s), on the 8-cell slab without
  viscosity. A least-squares fit over the drives (`diffusive_drive`, `exchange_drive`,
  `load_drive`, `interval_s`) of the rows recorded at rate 0.2 s⁻¹ and target 10 is written as
  `generic_surrogate_v1` with its training hull as domain, and found by directory discovery:
  - the rows chain exactly (a row's level plus its change is the next call's level), one per
    cell and graded interval (480);
  - discovery registers it and skips a wrong output and a non-field input, each with its reason;
  - on a held-out exchange (0.15 s⁻¹, target 8) it beats persistence 8-fold (0.019 against 0.154)
    and the conductive lattice (0.083). The neighbour-set operator, learning on that regime,
    stays better (0.008), so the surrogate is selected for 0.2 % of cells. The arbitrated error
    still falls from 0.115 to 0.046 over the run and from 0.200 to 0.080 in the opening window,
    because the median prior before evidence now includes an accurate candidate. The later
    windows are unchanged (0.0043, 0.0008);
  - a load on the top cell takes its `load_drive` outside the hull: the surrogate abstains on
    that cell (share 0.139) and the arbitration still grades;
  - a frozen restore reaches it, and a state naming another checkpoint is refused.
  With no argument the test runs this case last, after case 3's foresight method, and it skips
  the selection checks then. The test clears `TRECH_FIELD_MODELS` so the caller's environment
  cannot add candidates.

## 2026-12-04 — Neighbour-set operator

- [x] `neighbour_set_operator` registered in `FieldMethods.cpp` (one `registerFieldMethod`
  entry). Each cell's face neighbours, plus any declared wall it touches, form a set. Four
  antisymmetric pair terms (d, d·m, d·m², d·|d|) are summed with the face conductances, scaled
  by interval/V and, on a relaxing cell, by φ(rate·interval) = (1 − e^(−x))/x. One ridge
  readout over them and the exchange and load drives is shared by every cell, refitted after
  each graded call from cumulative statistics. The nonlinear terms enter through the domain
  learner's BIC gate. Predictions stay within the range of the field, its targets and its walls
  before loads. Exported state `trech_neighbour_set_operator_v1`.
- [x] Lean pair `Trech.Methods.NeighbourSet` (formal roadmap): a closed field keeps its
  volume-weighted total; a relaxing cell's φ breaks it.
- [x] `trech_field_evolution_neighbour_set` (new CTest entry, about 10 s):
  - on level-dependent conduction κ(T) = κ₀(1 + T), declared at the cold κ₀, it infers
    κ = 1.48·10⁻⁶ m²/s (true 1.5·10⁻⁶) and a slope of 0.95·10⁻⁶ (true 1.0·10⁻⁶);
  - it keeps a closed field's total to 2·10⁻¹⁴ relative;
  - it beats the conductive lattice 300-fold (2·10⁻⁵ against 5.9·10⁻³) and the learned
    operator in the last window;
  - restored frozen on a held-out profile, it keeps its weights and still beats the lattice
    by 80×;
  - an over-diffusive restored law is bounded on a spike;
  - a system without shared faces excludes it.
  The core and wall cases now also check that it corrects a declared exchange the reference
  does not follow (0.015 against 0.123 for the lattice) and that it takes declared walls into
  its sets (0.0012 on the held-wall solution, as `lattice_dirichlet`).
- [x] Development measurements:
  - Without wall members it scored 1.58 on the held-wall case.
  - With exchange and load fixed at unit weight it was 19 K off on the furnace's late windows.
  - Without the BIC gate (ridge 10⁻⁸) it predicted thousands of kelvin on the furnace's
    heating front, and 1.56 K in the lamp's first window.
- [x] Lamp and furnace default runs against a same-day baseline:
  [lattice handbook](AGENTS.md#neighbour-set-operator-on-the-lamp-and-the-furnace-2026-12-04).
  The furnace run's arbitrated error drops from 28.0 to 25.8 K and its oracle from 13.8 to
  7.3 K. The lamp's run figure is unchanged (0.1007 against 0.1001 K), with its last window
  better (0.0070 against 0.0085 K).
- [x] Cross-run checks re-pinned, because the new candidate moves the oracle and the
  learning-from-scratch run.
  - Same regime: frozen beats learning from scratch in the last window (0.0026 against
    0.0053) and is within 5 % over the run. It was required to win the opening window too
    (now 0.162 against 0.160).
  - Held out: frozen is no worse than learning from scratch and beats both lattices in the
    opening window. It was required to stay within 1.15× the oracle, which dropped from 0.130
    to 0.069 while the frozen window improved from 0.142 to 0.141.
  - The two arbiter limits this exposed are queued above: stale evidence for methods that
    learned during the exporting run, and no exchange rate in the context.

## 2026-12-03 — The on/off invariant, automated

- [x] Bug found on the way: the furnace's companion read `engine_field_evolution` only in its
  first hook, so the CLI, which checks overrides once the script has loaded, refused
  `--param engine_field_evolution=false` as unknown. The furnace could not turn the companion
  off. It now declares the parameter while loading (`observeFrameEmits`, as the lamp does) and
  reserves its one emit from it: the default config is unchanged (`trech inspect` differs only
  in listing the parameter), and with the companion off the per-callback budget is one lower.
- [x] CTest `trech_field_evolution_invariant` ([`test_field_evolution_invariant.py`](../../../tests/test_field_evolution_invariant.py))
  runs the lamp (30 s, 10 ticks) and the furnace (20 ticks) with the companion on and off: the
  `false` runs write no `field_evolution` emit, the `true` runs write one per frame or tick
  (`feeds_back: false`, summary `reference_kind: "teacher"`), every other emit is byte-identical
  in order, and the scores differ only in the emit count, the emit guardrail and the lattices'
  law checks. About 20 s.
- [x] Default-horizon rerun (the open item since the 2026-11-20 move): the furnace (150 ticks,
  152 vs 151 + 1 emits) and the lamp (default duration, 123 vs 121 + 2 emits) write
  byte-identical normal-path emits with the companion on and off. With it on the furnace takes
  43 s against 4 s and the lamp 117 s against 19 s (the arbitration's cost, queued under R7).
- [x] `scripts/run_validation_suite.sh` gates on `trech_lattice_continuum` and every
  `trech_field_evolution*` entry before any scenario run (`SKIP_FIELD_GATE=1` skips it).

## Overlap projection and nudging

- [x] (2026-12-04) `synchronise` reuses the most recent projected field and skips a zero
  correction. The formal-law conformance test exercises exact aligned projection, residual
  blending across a staggered boundary, and partial references on the registered method.
  [Overlap proof and conformance](../formal/ROADMAP.md#overlap-projection-2026-12-04).

## 2026-12-03 — Held walls at a bounded scalar relaxation, and a split test

- [x] With walls declared, the convective lattice bounds its timestep so its D3Q7 scalar stays at
  τ⁻ ≤ 1 (κ·dt/dx² ≤ 1/8). The default scalar magic then gives Λ ≤ 1/4, which keeps the
  anti-bounce-back wall on the half-way plane. At the viscous bound alone the scalar ran at
  τ⁻ = 2.5 (Λ = 1) and the wall sat off that plane. On the two-wall conduction case its RMSE fell
  from 0.0073 to 0.0012, now equal to `lattice_dirichlet`'s, and the case asserts within 2×. The
  bound applies only with declared walls, so no current run changes. A smaller dt keeps every
  `Trech.Methods.Timestep` bound.
- [x] `test_field_evolution` takes a case group: `core` (cases 1–4), `walls` (case 6) and
  `cross_run` (case 5), registered as `trech_field_evolution`, `trech_field_evolution_walls`
  and `trech_field_evolution_cross_run`. In parallel they take about 23 s, against 85 s for the
  single entry. With no argument the executable still runs every case.

## 2026-12-03 — Convective walls and the reference kind

- [x] Walls for the flow lattice: `lattice_convective` now holds the declared `boundary.walls` in
  its D3Q7 scalar and in its twin's, by the anti-bounce-back links `lattice_dirichlet` uses
  (`FieldMethods.cpp`, one flag passed to both lattice builds). Without walls nothing changes, so
  the lamp and the furnace (no walls declared) are untouched. The summary records
  `lattice.dirichlet_walls` and `twin.lattice.dirichlet_walls`.
- [x] Analytic cross-check (`trech_lattice_continuum` case 12): Rayleigh–Bénard onset. A D2Q9 +
  D2Q5 layer, periodic in x over 2H (wavenumber π/H), H = 16, Pr = 1, floor held at +½ and roof
  at −½, starts from the exact conduction profile plus a 10⁻³ roll. The roll's temperature
  amplitude decays at Ra 1500 (rate −1.64 per diffusive time H²/κ) and grows at Ra 1900 (+1.43);
  the interpolated onset is Ra 1713.6 against 1708.5 from linear stability between rigid walls
  (Chandrasekhar 1961), within the 2 % the case allows. The kinetic energy is not used: the
  linear buoyancy profile leaves a steady velocity residual from the discrete hydrostatic
  balance (about 5·10⁻⁸ at Ra 1000), which hides a slow decay.
- [x] `trech_field_evolution` case 6 adds a viscous run with no body force: with walls the
  convective lattice's RMSE is 0.0073 (0.030 without walls), against `lattice_dirichlet`'s 0.0012.
  The gap is the scalar's TRT wall placement at τ⁻ = 2.5 (queued above).
- [x] Reference kind: `ctx.evolveField` takes `reference_kind` (`teacher`, `analytic`,
  `measured`, `geant4`; default `unlabelled`, others refused). Each graded call and the summary
  report it, the summary adds `independent_anchor` and, for a teacher, a `grading_note`. The lamp
  and furnace companions declare `teacher`; the exact two-wall case declares `analytic`.
  `trech_js_runtime` checks the declaration, the default and the refusal. Labels only: no method,
  selection or number changes.

## 2026-11-30 — Scalar lattices stop on a non-finite value

- [x] `advanceScalarLattice` (`lattice_conductive`, `lattice_dirichlet`) had no stop, so a
  non-finite value kept stepping and only the arbiter's error dropped the method. `scalarStep`
  now returns false, before streaming, when a cell's start-of-step value is not finite, and the
  advance flags `nonphysical`; `Lattice::advance` returns false for scalar-only lattices too, so
  the field method fails with the step and time of its last completed step. The coupled path
  checks the start-of-step scalar before the flow step, so a non-finite scalar no longer lets the
  flow stream alone: the pair stays at the last completed step, as the
  [stop law](../formal/AGENTS.md) states. Only non-finite values stop: the field methods evolve
  `value − offset`, which may be negative.
- [x] Test (`trech_lattice_continuum` case 11): an infinite constant source stops a scalar-only
  D3Q7 box after 1 of 50 steps (it previously ran all 50); a NaN added to a coupled box's scalar
  stops it with 3 completed steps and the flow's mass unchanged. Release CTest 89/89.
- Not covered: a negative value of a field that must stay non-negative (no declaration says
  which fields are).

## 2026-11-28 · Dirichlet walls from declared boundary values

- [x] Declaration: `ctx.evolveField` takes `boundary: {walls: [{face, value}]}` (box faces
  `x±`, `y±`, `z±`; cylinder `z-`, `z+`, `side`), parsed into `FieldRegion::walls`.
  `FieldEvolution` refuses an unknown or repeated face and a non-finite value; wall values
  widen the field span. Declarations without walls are unchanged apart from one new excluded
  entry in the summary (`lattice_dirichlet`, reason `no Dirichlet walls declared`).
- [x] Method: `lattice_dirichlet` (family `lattice`), the conductive D3Q7 lattice whose links
  into a declared face use the lattice's anti-bounce-back Dirichlet rule at the face value;
  undeclared faces stay zero-flux. The summary records `lattice.dirichlet_walls`. One registry
  entry: arbitration, reports and export pick it up unchanged.
- [x] Validation (`trech_field_evolution` case 6): a 120 mm box of 8 cells starting at 0 with
  walls `z-` = 1 and `z+` = 0, graded every 4 s for 240 s against the exact series solution
  averaged over each cell (400 terms). RMSE: `lattice_dirichlet` 0.0012, `lattice_conductive`
  0.031, persistence 0.024, learned operator 0.024; `lattice_dirichlet` selected for 96 % of
  cells. Arbitrated 0.021 over the run because the blind first informative call dominates
  (first window 0.036 against 0.0020); the later windows track it (0.0002 and 0.0001, oracle
  0.0001), which the case checks. `trech_js_runtime` checks the JS declaration and the refusal
  of a `side` face on a box.

## Promotion gates

A scenario may adopt the engine's arbitrated field only when all of these hold on the recorded
checkout:

1. **Verification:** `trech_lattice_continuum` and `trech_field_evolution` pass.
2. **Arbitration gain:** the arbitration beats the best full-coverage single method and
   persistence on held-out time (another condition with frozen learners), not only in later
   windows of the same run.
3. **Convergence:** halving the lattice cell or the Mach target changes the arbitrated field by
   less than 5 % of its span.
4. **Independent anchor:** the reference used for adoption is a measurement or an external
   benchmark with stated uncertainty, not only the scenario's own authored law.
5. **Property provenance:** every declared property comes from a recorded cascade output or a
   Geant4 fact, with held-out error metadata.
6. **Owner decision:** the gated item above, recorded here with the scores that justified it.

## 2026-11-20 · Field declarations moved out of the scenarios

- [x] Principle (root `AGENTS.md`, *A scenario forces nothing*): a scenario forces nothing
  about how the engine organises its system. It declares no continuum field; only a
  `.validation.js` companion may, to grade the engine's methods.
- [x] `lava_lamp` and `glass_from_sand` now call their companion's `observeFrame` with their
  observed state. The region, cells, properties, exchanges, the reference and the
  `ctx.evolveField` call live in `lava_lamp.validation.js` and
  `glass_from_sand.validation.js`. The companion owns the `engine_field_evolution` parameter, and
  the lamp reserves the companion's emit through `observeFrameEmits`.
- [x] Proof of a pure relocation, run with the pinned budget before and after: both scenarios'
  `trech_hook_emits.jsonl` (including every `field_evolution` record) and `trech_scores.jsonl`
  are byte-identical, with the same config hash. Lamp: 244 emits, `660511b1c96e29f3`. Furnace:
  303 emits, `09d20fe422851825`.
- [ ] Not rerun: the `engine_field_evolution=false` path (inspect passes; the companion returns
  before declaring).
- Residual (queued above): whether fields should emerge from the engine is an open question; the
  validation declarations still hand-write the region, cells and properties.

## 2026-11-20 · Cross-run field state and the unseen-context prior

- [x] `ctx.evolveField` carries its arbiter and the learned operator across runs: `export_state`,
  plus `options.warm_start` and `options.frozen` at creation.
- [x] A restored `MethodArbiter` uses the median prior where every candidate's error law is
  remote. Held-out first-window RMSE fell from 0.320 to 0.142 (untrained 0.141, oracle 0.130).
  Non-restored arbitration is unchanged.
- [x] Probes that were not kept:
  - falling back to the recent leader left the held-out result at 0.320 and failed the in-run
    no-viscosity case;
  - applying the median fallback in-run regressed the frozen-reference and registered-method
    cases.
- Residuals (queued above): the operator's exported support covers only its late phase; the
  scenarios' held-out runs are [recorded above](#2026-12-20-field-transfer).

## 2026-11-18 · Lattice module, native kernel and lava-lamp companion

- [x] `js/trech_lbm_reference.js` (since removed; see below): D2Q9/D3Q19 TRT flow (Guo
  forcing, link-wise bounce-back, moving walls); D2Q5/D3Q7 TRT scalar (zero-flux or
  anti-bounce-back Dirichlet walls, relaxation source); Boussinesq coupling with a per-step mean
  reference; units, applicability assessment (stability envelope, observed Mach number, maximum
  principle, staggered-mode share), sampling and dual-run scoring (`trech_lbm_comparison_v1`).
- [x] Native `TRECH_LATTICE_ADVANCE` (physics-agnostic `LatticeKinetic.cpp`, no FP contraction),
  bit-identical to the JS loop.
- [x] `trech_lbm_accuracy` CTest with ten anchors: Taylor–Green, Kolmogorov and
  advection–diffusion at second order; Poiseuille, Couette and conduction exact to ≤ 10⁻¹¹;
  closed-box conservation ≤ 10⁻¹³; de Vahl Davis Ra = 10³ Nu = 1.1195 (benchmark 1.118); native
  parity; staggered-mode guard. Development-only check: the Ra = 10⁵ cavity on 64² gives
  Nu = 4.539 (4.519) and u_max = 34.38 (34.73).
- [x] Lava-lamp dual run on by default (`lbm_companion`, `lbm_cell_mm`, `lbm_mach_target`). The
  normal path is byte-identical on/off.
- [x] Purity audit counts only normal-path lines for coefficient density, so comparison modules
  no longer dilute it. This regenerated the report for `lava_lamp`, `polyurethane_foam`,
  `testscenario_efflux` and `testscenario_h2o_electrolysis_combustion`.
- **Defect found and fixed during the confrontation:** the first scalar default (TRT Λ = 1/4)
  gave τ⁺ ≈ 36 at τ⁻ = 0.507. The scalar's staggered modes then pumped the flow lattice's
  staggered momentum invariant through buoyancy. The 6 mm lamp showed 0.1–0.2 m/s of
  non-decaying, cell-alternating u_z with negative buoyancy power. The scalar now relaxes even
  modes at τ⁺ = 1, `assess` rejects a staggered share above 5 %, and anchor 10 locks both in.
- Spatial convergence for the lava lamp (4 vs 6 mm) passes the gate-3 bands: speed within 3 %,
  temperature within 0.4 % of the span.
- Free-running lamp confrontation (600 s, 6 mm): the lattice reproduced the stratified carrier
  column (temperature score 0.96–0.99, RMS ≤ 1.4 K) and sub-mm/s circulation (0.5–0.9 mm/s
  against the authored basis's 0.24–0.34 mm/s), with flow direction disagreeing.

## 2026-11-18 · On-the-fly (learned) applicability

- [x] Applicability is learned during the run, not decided by a textbook envelope. A twin
  lattice gives each cell's observed error; lattice-intrinsic descriptors give its context;
  `ctx.learnDomains` (`lbm_applicability`) learns error domains prequentially. The verdict is the
  learned share meeting the declared demand, per target and per run. The envelope is kept as
  `reference_assessment`. Divergence is caught and recorded as `failure`.
- [x] Generic module API: `localDescriptors`, `twinDiscrepancy`, `learnApplicability`,
  `applicabilityVerdict`. Fixture anchor 11 checks the evidence half: an identical twin gives zero
  error, plus coarse-twin evidence and wall distances.
- [x] Validated on the lava lamp (A default, B defect re-injected, C coarse). B was caught two
  frames before the staggered rule; C overturned the "≥ 6 cells across" rule; A establishes the
  temperature comparison and not the velocity one. Default run: 107 s with the companion and its
  twin and learner (16.5 s without).

## 2026-11-18 · Lattice and method selection moved into the engine

- [x] The scenario-side lattice was the wrong design: the lamp imported and wired the method, so
  the scenario decided where LBM ran. Removed: `js/trech_lbm_reference.js`, its fixture and
  `test_lbm_accuracy`, the `TRECH_LATTICE_ADVANCE` global, and every `lbm_*` lamp parameter and
  function.
- [x] Engine: `trech::lattice::LatticeContinuum` (the method) and
  `trech::ml::FieldEvolution` (statistical, prequential method selection by context domain).
  Exposed only through `ctx.evolveField`, where a scenario declares the system and passes an
  optional reference.
- [x] `trech_lattice_continuum` reproduces every earlier anchor in C++ with identical values.
  `trech_field_evolution` shows the selection following the evidence: lattice share 0.75 under a
  conducting reference; under a frozen one the arbitrated RMSE is 0.0047 against 1.11 for the
  best lattice.
- [x] The lamp only declares its carrier field (normal path byte-identical on/off). The engine
  chose conduction overall, convection in the early heating and persistence near steady state
  ([superseded record](#2026-11-19--method-registry-engine-wide-arbiter-learned-operator-and-the-glass-furnace)).
- [x] The root principle *Scenarios declare systems; prediction methods emerge from the engine*
  and the scenario pitfall note now prevent the same mistake with other features.


## 2026-11-19 · Method registry, engine-wide arbiter, learned operator and the glass furnace

- [x] **Registry.** `FieldMethod` interface and `registerFieldMethod`. `FieldEvolution` builds
  every registered method for the declared system, excludes those that cannot represent it
  (with the reason) and never names a method. A method added later joins without code changes;
  `trech_field_evolution` registers a test method and checks that it emerges.
- [x] **Domain-free `MethodArbiter`**, shared by every future multi-method path:
  - one error learner per method, learning log errors from the elements that method predicted;
  - learned-domain and recent-leader policies, scored by decayed log-ratio and total squared
    error;
  - evidence-set hysteresis toward the leader, and the median prior;
  - common-element RMSE, coverage and phase windows in the summary.

  Its test learns complementary methods per context domain (100 % correct late selections).
- [x] **`learned_operator`**, the first learned (non-lattice) field method. It is a
  `DomainLearner` with affine laws over the method-independent context, predicts each cell's
  increment per interval, and abstains where it is remote from its support.
  `DomainLearner::predict` (no side effects, with remoteness) supports it.
- [x] **Fixed:** an inapplicable method used to empty every arbitration row, because rows needed
  all methods. Now one learner per method, and exclusion at build time.
- [x] **`glass_from_sand` declares its charge temperature** (216 cells, box, no flow property).
  Normal-path emits are byte-identical on and off, and no emits are dropped. The engine
  excluded the convective lattice (no viscosity declared) and rejected the conductive lattice
  built from the cascade conduction coefficient ([record](AGENTS.md#recorded-arbitration-on-the-glass-furnace-default-150-ticks-2026-11-19)).
- [x] **Lava lamp re-recorded** under a pinned budget: the arbitration now beats the best
  full-coverage single method over the run (0.100 vs 0.127 K; it was 0.164 vs 0.127 K)
  ([record](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19)).
- **Superseded record (2026-11-18, three methods, one joint learner):** conductive 0.127,
  convective 0.292 and persistence 0.358 K; arbitrated 0.164 K, oracle 0.094 K. The selection
  moved from convection (early heating) to conduction to persistence (near steady state).
- **Development findings,** each now a common mistake in the handbook:
  - absolute-error regression gave negative predicted errors;
  - squared-sum policies froze after a transient;
  - a quadratic basis made the learned increment jump 55×;
  - abstaining methods looked best on their own cells;
  - the unpinned budget changed results under load.
