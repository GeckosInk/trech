# Lattice methods and field-evolution arbitration — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [Learned state and pair operators](../operators/AGENTS.md) · [JavaScript host and live lab](../runtime/AGENTS.md) · [Water and fluid comparisons](../../scenarios/fluids/AGENTS.md) · [Lava lamp thermofluid](../../scenarios/fluids/lava/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

## Goal

The engine must find out, by itself and from evidence, which of its methods predicts the
internal evolution of a declared system best, per context domain. Lattice Boltzmann methods
(LBM) are one family of candidates, beside learned operators, baselines and any method
registered later. Scenarios declare systems; they never choose, import or wire a method (root
principle
[*Scenarios declare systems*](../../../AGENTS.md#scenarios-declare-systems-prediction-methods-emerge-from-the-engine)).
LBM is a mesoscale kinetic method whose relaxation times come from properties the cascade lifts
from the Geant4 base. It is a candidate for the meso rung of the engine thesis, used where the
statistics favour it.

## Points to keep stable

1. **Engine-owned methods in a registry.** Field methods implement `FieldMethod` in
   [`FieldMethods.hpp`](../../../include/trech/ml/FieldMethods.hpp) and are registered in
   `fieldMethodRegistry()`. Built-ins:
   - `lattice_convective` (declared `boundary.walls` held in its scalar and its twin's, with the
     scalar bounded at τ⁻ ≤ 1 so the walls sit on the half-way plane, 2026-12-03; Rayleigh–Bénard onset checked in `trech_lattice_continuum` case 12),
     `lattice_conductive` and `lattice_dirichlet` (conduction with the
     declared `boundary.walls` held by anti-bounce-back links; excluded when none is declared,
     2026-11-28; the walls are its only exchange, `Trech.Methods.Wall`, 2026-11-30; the flow
     lattice's Guo force adds exactly the body force's momentum per step, `Trech.Methods.Force`,
     2026-11-30; a lattice method fails rather than overshoot when an exchange's per-step
     fraction `rate * dt` exceeds 1, `Trech.Methods.Relax`, 2026-11-30), from
     [`LatticeContinuum`](../../../include/trech/core/LatticeContinuum.hpp) and its kernel
     [`LatticeKinetic`](../../../include/trech/core/LatticeKinetic.hpp);
   - `lattice_shallow_water` (2026-12-05): a free-surface method, a candidate only for a field
     declared as a free-surface height (`properties.quantity: "free_surface_height"`, one cell per
     column, downward gravity, no declared walls). A D2Q9 shallow-water lattice
     ([`ShallowWater`](../../../include/trech/core/ShallowWater.hpp), Zhou 2004) carries each
     column's depth and depth-averaged velocity; the velocity is hidden state kept through depth
     nudges, so it carries waves between calls. Free-slip box walls, no-slip cylinder staircase,
     flat bed, τ floor 0.501, time step from `wave_courant` (default 0.3) and rescaled so each call
     is reached exactly. Lean pair `Trech.Methods.ShallowWater` (moments, force, source, nudge,
     rescale, rest positivity). Long-wave only (no dispersion) and verified against linear
     references only;
   - `learned_operator`;
   - `neighbour_set_operator` (2026-12-04): an order-free operator over each cell's face
     neighbours and touched declared walls. Four antisymmetric pair terms are sum-pooled with
     the face conductances (scaled by φ(rate·interval) on relaxing cells). One ridge readout
     over them and the exchange and load drives is shared by every cell, with the nonlinear
     terms behind the learner's BIC gate. It keeps a closed field's total
     (`Trech.Methods.NeighbourSet`), bounds predictions by the field's range, infers a
     diffusivity, and abstains before its first fit or when remote;
   - `persistence`;
   - offline-trained field surrogates (2026-12-05), registered after the built-ins as
     `surrogate:<file stem>`, family `surrogate`. Any checkpoint `GenericSurrogate` loads
     qualifies when its inputs are field-call features (the context drives or `interval_s`) and
     its one output is `d_field_span` (change per interval in span units). It is frozen,
     abstains outside its measured input domain and reports its content SHA-256. The engine
     registers them from `TRECH_FIELD_MODELS` before the first field is built
     (`discoverFieldSurrogatesFromEnvironment`), never from a scenario. Training rows come from
     `options.record_transitions` (`FieldEvolutionOptions::recordTransitions`).

   A new method, whether an algorithm (another lattice, a free-surface or a non-fluid solver)
   or a learned model, is one `registerFieldMethod` call. Arbitration, accounting and reports
   pick it up with no change to `FieldEvolution`, the hook or any scenario. Methods name no
   material, scenario or domain. No scenario or `js/` module may contain or construct a method.
2. **Scenarios do not declare fields; validation may.** A scenario forces nothing about how
   the engine organises its system (root principle *A scenario forces nothing*). Only a
   `<name>.validation.js` companion calls `ctx.evolveField`, to grade the engine's methods
   against a reference. Whether fields should also emerge from the declared materials,
   composition and structure is an open question in the [roadmap](ROADMAP.md#priority-queue).
   The companion declares:
   - the region, the cells and values;
   - the transport properties and their source;
   - the exchanges and the reference, with what that reference is (`reference_kind`:
     `teacher`, `analytic`, `measured`, `geant4`; 2026-12-03). The summary reports it and
     `independent_anchor`, so a teacher-graded figure is never read as physical accuracy.

   A companion's grading never changes the scenario: CTest `trech_field_evolution_invariant`
   (2026-12-03) requires the lamp's and the furnace's own emits to be byte-identical with
   `engine_field_evolution` on and off, with `export_field_state` and with `frozen_field_state`.
   Frozen replay must preserve the exported state. The validation suite gates on this.
   Options carry method numerics (cell size, Mach target, twin ratio), never a method choice. A
   method that cannot represent the declared system is excluded, with its reason recorded.
3. **Selection is statistical, prequential and engine-wide.** The domain-free
   [`MethodArbiter`](../../../include/trech/ml/MethodArbiter.hpp) works as follows:
   - **Context.** The method-independent drives (diffusive, exchange and load drives, recent
     change, level, exposure, all in field-span units) plus the descriptors candidates
     contribute (lattice-local Mach, Reynolds and Péclet numbers, scalar step, curvature and
     wall distance; the learned operator's remoteness; the neighbour-set operator's remoteness
     and conductance-weighted neighbour contrast).
   - **Error learning.** One `DomainLearner` per method learns its log error from the cells it
     predicted, before the call is learned. Local leverage raises the standard error where
     the estimate rests on poorly constrained coefficients (2026-12-20).
   - **Two policies.** The learned per-domain selection leaves the recent leader only when the
     predicted advantage exceeds the error learners' own uncertainty (`Trech.Methods.Hysteresis`). It is applied while it
     beats the recent leader (lowest decayed log error) on both the decayed log-ratio and the
     decayed total squared error.
   - **Prior.** Before any evidence, the lower median of distinct candidate predictions is used.
   - **Last errors.** Where the leader abstains, or a restored arbiter meets an unseen cell, the
     predicting method with the lowest own error at that cell over the last interval is chosen under
     either policy (`Trech.Methods.LastError`, 2026-12-23,
     [results](ROADMAP.md#2026-12-23-last-error)). A cell is *unseen* when one compared law is remote
     under the learned policy, or all are under the leader policy (2026-12-25). An unseen cell without
     an own error takes a method that beat the median over the learned run, else the median
     ([rule](../inference/ROADMAP.md#comparing-only-laws-that-hold-2026-12-25)).

   No textbook threshold decides anything.
4. **Common reference, same horizon.** After grading, every method observes the reference:
   - lattices nudge their scalar by overlap-weighted residuals and keep their flow. A nudge
     (`Lattice::addScalar`) also keeps each cell's scalar flux, so on the convective lattice the
     nudged value lags its equilibrium flux by `δ u` until collisions relax it
     (`Trech.Methods.AddScalar`, 2026-12-05). Aligned grids recover the reference means up to rounding. Shared lattice cells can blend
     different residuals and leave a mismatch. A matching reference requires no update.
   - the learned operator and the neighbour-set operator learn the transition.

   The first observation sets each lattice clock, including the twin. Even at positive
   `time_s` it takes zero steps. Each method competes one interval ahead. A free-running method has a different horizon from
   a one-step method.
5. **Failures and abstention are evidence.** A diverging lattice is marked `failed` with a
   reason and then predicts its last valid state. The learned operators abstain (NaN) where
   their input is far from the support of their law. The only bound is the neighbour-set
   operator's maximum principle (a transport-and-relaxation step stays within the range of the
   field, its exchange targets and its walls, before loads), reported as `bounded_share`, and
   it has not acted on the recorded runs. The scenario never aborts, and the arbiter routes to
   the methods that do predict.
6. **Self-consistency without a reference.** A coarser twin of the convective lattice
   (`twin_ratio`) gives local error evidence. A second learner predicts it prequentially; this
   is reported, and is the signal available when no reference exists.
7. **No feedback by default.** `ctx.evolveField` writes nothing back. A scenario that adopts the
   returned `field` must say so in code and handbook, behind a documented switch. Neither the
   lava lamp nor the glass furnace adopts it. Their normal-path emits are byte-identical with
   `engine_field_evolution` on or off; re-check this whenever either side changes.
8. **Verification before arbitration.** `trech_lattice_continuum` must pass:
   - Taylor–Green, Kolmogorov and advection–diffusion converge at second order;
   - Poiseuille (TRT Λ = 3/16), Couette and Dirichlet conduction are exact;
   - closed-box mass and scalar are conserved;
   - the de Vahl Davis Ra = 10³ cavity is within 1 %;
   - the staggered-mode guard holds (the scalar's even modes relax at τ⁺ = 1);
   - wall distances follow the lattice.

   `trech_field_evolution` must show that:
   - the domain-free arbiter learns which method wins in which context domain;
   - on a conducting reference an evolving method emerges and later windows match the best
     full-coverage method and stay within 2.5× the oracle;
   - a frozen reference removes most of the lattice error;
   - an inapplicable method is excluded with its reason;
   - a method registered later emerges where it is best;
   - on a declared free-surface height (`trech_field_evolution_free_surface`), the shallow-water
     lattice emerges on a travelling pulse and on an accelerated basin, and beats the
     first-order methods 20-fold on a seiche, against analytic linear references at 0.5 % of the
     depth. `trech_shallow_water` checks its kernel against the seiche frequency, the cylinder's
     first sloshing mode, the tilt a/g and its derived longitudinal damping.

   Never loosen a tolerance to absorb a regression.
9. **Deterministic numerics, budgeted learners.** The lattice, method and arbitration sources are
   built with `-ffp-contract=off`. The only lattice perturbation is a seed-derived horizontal
   tilt (10⁻⁵ of the field span) that breaks mirror symmetry. Learner capacities come from
   `hostComputeBudget()`, which times the host. Recorded results therefore pin
   `TRECH_COMPUTE_BUDGET`, and the summary carries the `compute_budget` used.

## Source map

| Piece | File | Notes |
| --- | --- | --- |
| Shallow-water kernel | [`ShallowWater.hpp`](../../../include/trech/core/ShallowWater.hpp) · [`.cpp`](../../../src/core/ShallowWater.cpp) | D2Q9 shallow-water BGK (Zhou 2004): equilibrium, Zhou force, zero-momentum source, free-slip box or bounce-back walls, `nudgeDepth` (keeps velocity), `rescaleTime` (keeps depth and physical velocity). Lean pair `Trech.Methods.ShallowWater`. |
| Kernel | [`LatticeKinetic.hpp`](../../../include/trech/core/LatticeKinetic.hpp) · [`.cpp`](../../../src/core/LatticeKinetic.cpp) | TRT collide-and-stream with Guo forcing; scalar advection–diffusion with a relaxation source; per-cell force fields; scalar-only advance. |
| Lattice | [`LatticeContinuum.hpp`](../../../include/trech/core/LatticeContinuum.hpp) · [`.cpp`](../../../src/core/LatticeContinuum.cpp) | D2Q9/D3Q19 flow and D2Q5/D3Q7 scalar; domain compaction, bounce-back and moving walls, Dirichlet links, Boussinesq coupling (mean reference), `addScalar`, sampling, local descriptors, staggered fraction; `lawChecks()`: the Lean pair's hypotheses (velocity moments, `opp` involution, streaming bijection) checked once per build and traced under `formal`, observation only. |
| Methods and registry | [`FieldMethods.hpp`](../../../include/trech/ml/FieldMethods.hpp) · [`.cpp`](../../../src/ml/FieldMethods.cpp) | `FieldMethod`, `FieldSystem` (face adjacency, span, context names), `registerFieldMethod`. Built-ins: lattice methods (overlap mapping, twin, descriptors), `lattice_shallow_water` (`ShallowWaterFieldMethod`: column mapping by horizontal overlap, per-call step, `froude` and `surface_slope` descriptors), `learned_operator` (affine domain laws over the context, abstains when remote), `neighbour_set_operator` (`NeighbourSetMethod`: pooled antisymmetric pair basis, shared ridge readout, BIC-gated nonlinear terms, range bound; Lean pair `Trech.Methods.NeighbourSet`), `persistence`. Offline surrogates: `SurrogateFieldMethod`, `registerFieldSurrogate`, `discoverFieldSurrogates` (contract check `fieldSurrogateContractViolation`). |
| Arbiter | [`MethodArbiter.hpp`](../../../include/trech/ml/MethodArbiter.hpp) · [`.cpp`](../../../src/ml/MethodArbiter.cpp) | Domain-free; one error learner per method, policies, prior, phases. Owned with the [inference handbook](../inference/AGENTS.md). |
| Field evolution | [`FieldEvolution.hpp`](../../../include/trech/ml/FieldEvolution.hpp) · [`.cpp`](../../../src/ml/FieldEvolution.cpp) | Builds the system and every registered method, computes the context, runs the arbiter, reports. |
| Hook | `jsHookEvolveField` in [`JsRuntime.cpp`](../../../src/js/JsRuntime.cpp) | `ctx.evolveField`, predictive only, persistent by name. Contract in [scenario hooks](../../../docs/engine/scenario_hooks.md#engine-field-evolution); emits in [output schema](../../../docs/engine/output_schema.md#engine-field-evolution-emits). |
| Tests | [`test_lattice_continuum.cpp`](../../../tests/test_lattice_continuum.cpp) · [`test_shallow_water.cpp`](../../../tests/test_shallow_water.cpp) · [`test_field_evolution.cpp`](../../../tests/test_field_evolution.cpp) | Pure C++; about 3 s, 0.3 s and 30 s in Release. Case 9 (`free_surface`) takes about 50 s in Release and Debug alike: its cost is the learners' per-call budget, not the lattice. Case 8 (`surrogate`) registers checkpoints in the process-wide registry, so it runs last and clears `TRECH_FIELD_MODELS`. |
| Validation declarations | `observeFrame` in [`lava_lamp.validation.js`](../../../examples/scenarios/lava_lamp/lava_lamp.validation.js) · `observeFrame` in [`glass_from_sand.validation.js`](../../../examples/scenarios/glass_from_sand/glass_from_sand.validation.js) | Validation only; the physics scripts declare no field and only hand over observed state. The authored column and the furnace's operator temperatures are the references. |

## Recorded arbitration on the lava lamp (default 600 s, 2026-11-19)

Recorded under a pinned budget: `TRECH_COMPUTE_BUDGET` with 300 GFLOPS, 8 hardware and 6 torch
threads, 16 GiB, memory fraction 0.05 and 0.05 s per call. The lamp's validation companion declares its 24-cell carrier
column (cylinder R = 30 mm, H = 180 mm). Properties come from the cascade:

- ν = 258 mm²/s, from the effective dynamic viscosity and the Geant4 density;
- κ = 18.1 mm²/s;
- β = 3.04·10⁻⁴ K⁻¹.

Exchanges are the heater and top relaxations and the replayed wax load. The engine built a 6 mm
convective lattice (τ = 0.579, dt = 3.7 ms), a 6 mm conductive lattice and a 9 mm twin. None
failed.

| Method | RMSE vs reference (K) | Coverage | Share selected |
| --- | --- | --- | --- |
| `lattice_conductive` | 0.127 (best full-coverage) | 1.00 | 0.13 |
| `lattice_convective` | 0.292 | 1.00 | 0.01 |
| `learned_operator` | 0.067 on its cells | 0.84 | 0.83 |
| `persistence` | 0.358 | 1.00 | 0.03 |
| **arbitrated** | **0.100** | 1.00 | — |
| oracle (best per cell) | 0.075 | — | — |

By window (RMSE in K):

| Calls | Time (s) | Arbitrated | Oracle | Best full-coverage | Learned operator (coverage) |
| --- | --- | --- | --- | --- | --- |
| 1–40 | 0–195 | **0.143** | 0.128 | conductive 0.174 | 0.054 (0.70) |
| 41–80 | 200–395 | 0.099 | 0.020 | conductive 0.100 | 0.101 (0.90) |
| 81–121 | 400–600 | **0.0085** | 0.0079 | persistence 0.056 | 0.0012 (0.93) |

The learned policy was applied on 65 % of calls. Normal-path emits are byte-identical with the
declaration on or off. Wall time is 103 s with it (17 s without, earlier record). Of the
cell-steps, 3.9·10⁸ belong to the convective lattice, which was selected for 1 % of cells.

Reading:

- The arbitration now beats the best full-coverage single method over the run. Before the
  registry it was 0.164 K against 0.127 K.
- The gain comes from the learned operator, which distils the authored column; the lattices
  keep the cells where the operator is remote from its support.
- The middle window only ties conduction: the oracle (0.020 K) shows the gain still available.
- The reference is the authored column, so this grades agreement with a teacher, not
  experimental accuracy. A learned operator trained on a teacher can at best reproduce it.

## Recorded arbitration on the glass furnace (default 150 ticks, 2026-11-19)

Same pinned budget; two runs gave byte-identical emits. The furnace's validation companion declares its 6³ = 216-cell
charge (box 120 mm, 20 mm pitch) with:

- κ = c·pitch² = 7.4 mm²/s, from the cascade conduction coefficient c = 0.0185 s⁻¹;
- floor and roof contacts relaxing at c toward the furnace (1750 K) and ambient (300 K)
  temperatures;
- no flow property.

The reference is the run's own per-material operator temperatures. The convective lattice was
excluded ("no positive kinematic viscosity declared").

| Method | RMSE (K) | Coverage | Share selected |
| --- | --- | --- | --- |
| `lattice_conductive` (6 mm, dt = 0.61 s) | 78.4 | 1.00 | 0.003 |
| `learned_operator` | 2.33 on its cells | 0.83 | 0.79 |
| `persistence` | 28.2 (best full-coverage) | 1.00 | 0.21 |
| **arbitrated** | **28.1** | 1.00 | — |
| oracle | 13.8 | — | — |

| Ticks | Time (s) | Arbitrated | Oracle | Persistence | Lattice | Learned operator (coverage) |
| --- | --- | --- | --- | --- | --- | --- |
| 1–50 | 0–2940 | 48.8 | 24.0 | 49.0 | 84.5 | 5.19 (0.49) |
| 51–100 | 3000–5940 | **0.400** | 0.351 | 0.519 | 75.8 | 0.511 (1.00) |
| 101–151 | 6000–9000 | **0.0183** | 0.0134 | 0.030 | 74.6 | 0.0214 (1.00) |

Reading:

- The engine rejected the lattice built from the declared property in every window. The
  cascade coefficient makes conduction about 4.6× faster than the run's own batch|batch pair
  law (0.004 s⁻¹). That is a finding about the declaration or the cascade output, queued in the
  roadmap.
- After the heating front, the arbitration beats every single method.
- While heating, it only ties persistence. The learned operator abstains on half the cells
  there, and the first steep step (448 K in one tick) is a blind call.

Earlier development findings (the free-running confrontation, 4/6 mm spatial convergence, the
staggered-mode defect and the superseded 2026-11-18 record) are in the
[roadmap history](ROADMAP.md#2026-11-18--lattice-module-native-kernel-and-lava-lamp-companion).

## Neighbour-set operator on the lamp and the furnace (2026-12-04)

Default runs (lamp 600 s, furnace 150 ticks) under the same pinned budget as the records
above, against a same-day baseline: the same tree with the method left out of the registry
("before"). Every other method's own figures are identical in both. The furnace's learned
operator is at 2.75 K in both, not the 2.33 K of the 2026-11-19 record, so that record is not
the baseline here. Both references are the scenarios' own outputs (`teacher`).

| Run | Inferred κ (declared) | Exchange weight | Set operator RMSE by window | Best lattice by window | Arbitrated by window (before) | Run arbitrated (before) | Oracle (before) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Lamp | 14.1 mm²/s (18.1) | 0.81 | 0.234 / **0.034** / **0.016** K | 0.174 / 0.100 / 0.089 K | 0.145 (0.143) / 0.098 (0.099) / **0.0070** (0.0085) K | 0.1007 (0.100) K | 0.061 (0.075) K |
| Furnace | 1.5 mm²/s (7.4) | 0.57 | **17.4** / 13.8 / 12.3 K | 84.5 / 75.8 / 74.6 K | **44.9** (48.7) / **0.41** (0.71) / 0.0050 (0.0050) K | **25.8** (28.0) K | 7.3 (13.8) K |

Reading:

- On the lamp the set operator is the best full-coverage method in the middle and last
  windows. In the middle window the arbitration ignores it: 0.098 K against its 0.034 K, so
  the per-phase P1 item now fails by a factor of three there.
- On the furnace it is the best full-coverage method while the charge heats. It lowers that
  window's arbitrated error by 3.8 K and the run's by 2.2 K, and the middle window's from
  0.71 to 0.41 K. The set operator is not selected in the middle window, so that gain comes
  from how the arbiter now divides the cells between the learned operator and persistence. After
  heating, one global law cannot follow the per-material operators (12–14 K), and the
  arbitration routes to the learned operator.
- The inferred κ is a measurement on the teacher. The furnace's 1.5 mm²/s agrees with its own
  batch|batch pair law (0.004 s⁻¹ × 20² mm² = 1.6 mm²/s), not with the declared cascade value,
  which supports the queued diffusivity finding. The lamp's BIC gate kept the law linear.
- The range bound never acted (`bounded_share` 0 on both). An earlier draft without the BIC
  gate and with a 10⁻⁸ ridge fitted large cancelling nonlinear weights on the furnace's
  heating front and predicted thousands of kelvin.

## Phase arbitration: evidence count and zero-interval calls (2026-12-05)

Two arbiter rules, measured under the same pinned budget as the records above against the
unchanged tree of the same day:

- **Evidence needs two distinguishing calls.** The median prior gives way to evidence once
  `evidence_calls` (default 2) graded calls have separated the methods: their mean squared
  errors differ by more than the error floor. Until then the arbiter was informative after a
  single such call, so a ranking with no spread across calls decided the next one.
- **A zero-interval call ranks nothing.** `FieldEvolution` sets `MethodArbiterBatch::ranks`
  to `interval > 0`. A field's first declaration has no elapsed interval, so every method
  answers the observed state up to its mapping round-off. That call's rows still train the error
  laws (their zero-drive limit), but it updates no leader, policy or evidence count and stays
  out of the run totals and `phases`.

`summary.methods.*.arbitrated_rmse_own` (and each phase's) is the arbitrated error on the cells
that method predicted: the fair comparison with a partial-coverage method.

| Run | Arbitrated by window (unchanged tree) | Run arbitrated (unchanged) | Arbitrated on a method's own cells against the method |
| --- | --- | --- | --- |
| Lamp | **0.1380** (0.1387) / 0.0975 (0.0978) / 0.0064 (0.0064) K | 0.0976 (0.0976) K | middle window: 0.0975 on the set operator's cells against its 0.0329; first window: learned operator 0.0538 against 0.0546 |
| Furnace | **39.87** (44.90) / **0.392** (0.401) / **0.0048** (0.0050) K | **23.02** (25.84) K | heating: 14.34 on the set operator's cells against its 17.40, 5.79 on the learned operator's against 5.95; middle: 0.389 against the learned operator's 0.391; last: tie at 0.0048 |

Reading:

- The furnace now beats every method on that method's own cells in every window, and every
  full-coverage method outright (heating 39.9 K against persistence 49.0 K). The gain comes from
  the zero-interval rule. The evidence-count rule alone left the furnace at 25.84 K.
- The lamp's middle window still loses to the set operator by a factor of three. Its error is
  concentrated in call 56, where the learned operator's routed leaf law extrapolates at cell 22,
  as the load drive first appears there (about 10⁻⁵).
- **Negative result:** a consensus guard that sent an element to the median prior when its
  chosen method's predicted error was contradicted by the triangle inequality between method
  predictions fired on 18–25 % of selections. It took the furnace's middle window from 0.40 to
  3.41 K and its last from 0.005 to 3.90 K, so it was removed.
- Dropping a zero-interval call entirely, error-law training included, broke
  `trech_field_evolution`: the learned-policy share fell to 0.07, below its 0.1 bound. The
  furnace's learned-policy share also fell from 0.24 to 0.01. Keep training on it and only stop
  it ranking.
- The cross-run held-out check "frozen no worse than learning from scratch in the opening window"
  passed only because the scratch run's second call was chosen blind, from call 1's round-off
  (scratch 0.1439). Once that call ranks nothing, scratch gives the median prior to calls 2–3
  (0.1391), while the frozen window is unchanged (0.1410). The difference is the frozen
  `neighbour_set_operator`, which does not adapt to the stronger exchange (call 5: 0.061 frozen
  against 0.054 learning). The arbiter picks it for the same rows in both runs. The check now
  holds a restored arbiter that keeps learning (0.1387) to no worse than scratch.

## Leverage abstention (2026-12-08)

`learned_operator` abstains where a cell's leverage under its law's fit exceeds 1
(`DomainLearner::predict`'s optional `leverage`, from the Gram inverse each law keeps from its
last fit). Under the pinned budget, against the 2026-12-05 tree:

| Run | Arbitrated by window (before) | Run (before) | Best full-coverage single method by window | Arbitrated on the learned operator's cells against it |
| --- | --- | --- | --- | --- |
| Lamp | 0.1407 (0.1380) / **0.0160** (0.0975) / 0.0065 (0.0064) K | **0.0819** (0.0976) K | 0.1752 / 0.0329 / 0.0163 K | 0.0552 vs 0.0548 / 0.0054 vs 0.0054 / 0.0013 vs 0.0012 K |
| Furnace | 39.88 / 0.392 / 0.0048 K (unchanged) | 23.03 K (23.02) | 49.02 / 0.497 / 0.0048 K | unchanged |

Reading:

- These historical figures round away the furnace's final-window loss. Use the
  [current comparisons](ROADMAP.md#priority-queue) for phase and own-cell gaps.
- The test fired on 0.2 % of the lamp's cell predictions and never on the furnace. Leverage is
  the hat value a new row would have in the law's last fit (at the newest row's weight); every
  training row has h ≤ 1. It sees extrapolation along a direction the rows do not span, which
  the per-feature box and the joint-support distance cannot.
- Since 2026-12-20 the field state includes `gram_inverse` for the learned operator and the
  arbiter's error laws. The former abstains above 1. The latter use local leverage with the
  average variance factor as a floor. Legacy states without the inverse retain the average
  and skip leverage abstention until refit. [Replay and results](../../../docs/engine/field_evolution.md#grade-a-frozen-state-at-another-temperature).

## Cross-run state (2026-11-20)

`FieldEvolution::exportState`/`restore` (`trech_field_evolution_v1`) carry the `MethodArbiter`
state and each candidate's `FieldMethod::exportState`. `learned_operator` (its `DomainLearner`)
and `neighbour_set_operator` (its least-squares statistics and fitted ranges,
`trech_neighbour_set_operator_v1`, since 2026-12-04) override it. Lattice physical state and the twin's diagnostic learner are not carried. A
pending restore is applied when the system is built on the first step. A mismatch in cells,
candidates or context features throws and resets the build, and the JS host then drops the
just-created field. Frozen: the arbiter and the learned operator select, predict and grade, but
learn nothing (`observe` returns early); lattices still synchronise to references. A frozen
arbiter's per-cell choice is therefore a function of its restored state and the call's batch
alone (`Trech.Methods.Frozen`, 2026-12-14): the graded reference never feeds the choice, so the
held-out numbers below are honest tests of the carried evidence. The candidates' predictions
still depend on earlier calls through the methods' own field state.

Restored arbiters treat unseen contexts as unseen. Where every candidate's error law is remote
(remoteness > 1 from the support learned in the earlier run), the element takes the method with
the lowest own error there (the last one or the decayed mean, whichever `ErrorReading` finds has
picked better, [record](ROADMAP.md#2026-12-23-error-reading)). Where none is known it takes the
leader if that method beat the median prior over the whole learned run, else the median prior
([record](ROADMAP.md#2026-12-24-unseen-leader)). Within the run that learns them, remote laws keep
extrapolating the system's own evidence, so non-restored arbitration is unchanged and the pinned
lamp and furnace records stand. The summary reports `unseen_context_share` when it happened.

Historical baseline before the neighbour-set operator and local uncertainty changes,
recorded in `trech_field_evolution` case 5 (CTest `trech_field_evolution_cross_run` since 2026-12-03) (8-cell slab, 61 frames, first/last window arbitrated
RMSE):

| Run | First window | Last window |
| --- | --- | --- |
| Learning from scratch | 0.194 | 0.012 |
| Same regime, frozen restore | 0.159 | 0.008 |
| Held-out regime (0.5 s⁻¹ / target 4), untrained | 0.141 | 0.000 |
| Held-out regime, frozen restore | 0.142 (oracle 0.130) | 0.002 |
| Held-out regime, continued restore | 0.140 | 0.001 |

Reading:

- On its own regime, the carried choice beats learning from scratch (0.092 vs 0.111 over the
  run).
- Held out, it now ties an untrained arbiter (0.082 vs 0.081 over the run). The fallback was
  needed on 1.2% of cell selections (`unseen_context_share`), at the opening step of the stronger
  exchange.
- Before the fallback, that single step cost 1.42 RMSE and drove the window to 0.320, while calls
  3–13 were already better than untrained (for example call 4: 0.021 vs 0.089).
- Falling back to the recent leader instead does not help (the leader order also lands on
  persistence there). Applying either fallback within a learning run worsens existing in-run
  cases, which is why it is limited to restored arbiters.
- A frozen operator cannot follow the new regime late (0.002 vs 0.000); a continued restore
  does (0.001).
- The frozen operator's exported support covers only the late phase (see the
  [roadmap](ROADMAP.md#priority-queue)).

## Common mistakes

- **Expecting a second learning run to broaden a state.** `continue_field_state` goes on learning, but
  the operator and the error laws forget, so the state describes the last run's end
  ([measurements](ROADMAP.md#2026-12-25-two-learning-temperatures)). Grade such a state at held-out
  temperatures before using it.
- **Reading the global order at a cell its leader skips.** A leader that abstains says nothing about
  the next method there. On the frozen furnace this and the median prior made up about 40 % of the run's
  error until 2026-12-23. Use evidence from the cell itself before any run-wide ranking.
- **Wiring a method in a scenario.** The first lattice companion (commit `916a60d`) imported the
  JavaScript lattice into `lava_lamp.js` and decided there where it ran. Move the method into the
  engine and declare the system instead.
- **Declaring a field in a scenario.** The lamp and the furnace declared their fields in the
  physics script until 2026-11-20. A scenario forces nothing about how the engine organises
  the system: keep any validation declaration in the `.validation.js` companion, and let the
  scenario hand over only its observed state.
- **Comparing free-running methods with one-step methods.** Persistence of the last reference
  then wins everywhere. Synchronise every method to the same observed state.
- **Lambda = 1/4 for a weakly diffusive scalar.** It makes τ⁺ ≈ 0.25/(τ⁻ − ½) huge, and the
  scalar's period-2 modes then pump the flow's staggered momentum invariant, which no viscosity
  damps. The result is cell-alternating u_z with *negative* buoyancy power. Keep τ⁺ = 1; an
  energy budget is the fastest check.
- **Choosing dt from viscosity alone** for a buoyant flow. The free-fall velocity bound sets
  the Mach number.
- **A fixed buoyancy reference in a warming closed region.** It launches acoustic pulses; use
  the mean reference, whose buoyancy sums to zero, so a uniform warming adds no force
  (proved in `Trech.Methods.Buoyancy`; a fixed reference adds `beta N delta` per step).
- **Mapping declared cells onto lattice layers without overlap weights.** The exchange power
  then changes with the cell size.
- **Hard-coding the candidate list.** A method added by name in `FieldEvolution` would need code
  changes for every later method and invites special cases. Register it, and let the arbiter
  treat it like every other method.
- **Regressing absolute errors.** Local error laws go negative near zero, and a negative
  predicted error then wins every selection (persistence once got −0.08 for a true +0.008).
  Learn log errors.
- **One error learner for all methods.** A row then needs every method's prediction. A method
  that abstains at the active cells blinds the arbiter exactly where it matters. Keep one
  learner per method.
- **Squared sums or plain log scores alone for policies.** Squared sums let one early transient
  freeze the choice for many calls. A log-ratio alone trades rare large losses for many small
  wins. Require both.
- **A quadratic basis for learned increments.** On the lamp it turned a 0.01 increment into 0.53
  of the span inside the learned box: the joint support was sparse and the context shifted.
  The drives are linear in the physics, so an affine law per domain is enough; nonlinearity
  enters through domain splits.
- **Ranking an abstaining method by its own cells.** It looks best because it skips the hard
  cells. Compare against full-coverage methods and the oracle (`rmse_common`, `coverage`), and
  compare the arbitration with it on those cells (`arbitrated_rmse_own`).
- **Ranking methods on a call with no elapsed interval.** Every method then answers the observed
  state, and only mapping round-off differs. A leader chosen on it decides the next call blind
  (the furnace's heating window cost 44.9 K against 39.9 K). Let such a call train the error laws
  and rank nothing.
- **Overriding evidence with a consensus guard.** Sending an element to the median prior when
  the method predictions contradict its predicted error fired on a fifth of the selections and
  wrecked the furnace's later windows (2026-12-05).
- **Reading a surrogate's gain as its own selection.** On the slab's held-out regime the
  checkpoint was selected for 0.2 % of cells, yet the arbitrated error fell from 0.115 to 0.046:
  an extra accurate candidate moves the median prior used before evidence, possibly to another
  method's prediction (`Trech.Methods.Prior.moves_without_selection`). Compare against a run
  without the method, and read `selected_share` before crediting it.
- **A stray `TRECH_FIELD_MODELS`.** Every checkpoint it names becomes a candidate in every
  field of the process, so recorded runs must state it (the summary lists `field_surrogates`)
  and tests must clear it.
- **Unpinned compute budget.** Learner capacities follow the timed host budget. The same code
  then gives different arbitration under load (glass middle window 0.39–0.70 K across three
  runs). Pin `TRECH_COMPUTE_BUDGET` for recorded results.
