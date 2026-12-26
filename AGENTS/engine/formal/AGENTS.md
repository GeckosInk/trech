# Formal laws and Lean verification — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [Builds and dependencies](../../tooling/dependencies/AGENTS.md) · [Geant4 transport and diagnostics](../simulation/AGENTS.md) · [Lattice methods](../lattice/AGENTS.md) · [Scenario bundles](../../scenarios/bundles/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

**Maturity (2026-12-26): 56 law pairs, 434 proofs verified. Lean stays optional.** The pairs
([`formal/laws.json`](../../../formal/laws.json)) are Compton kinematics, the Compton relation
from four-momentum conservation, the energy balance of a recorded step, Beer–Lambert attenuation, lattice mass conservation, the flow lattice's Guo body force, its moving walls, the convective coupling's mean-reference buoyancy and its step order, the lattice's stop on a nonphysical cell, the moment tables of its four velocity sets, its relaxation rates, the field methods' timestep choice and overlap projection, the neighbour-set operator's pair conservation, scalar-lattice conservation, the scalar lattice's Dirichlet walls, its relaxation source and its advection flux, `ctx.react` step
probabilities, declared count conservation and the detailed balance of its `log_balance` channels (`Trech.Methods.DetailedBalance`), the running moments behind the statistical stop (`Trech.Methods.Welford`), antisymmetric `ctx.interact` exchange, its capacity-weighted form and its bound-keeping limiter, its message passing (`Trech.Methods.MessagePassing`), the ranges that route elements to rival laws (`Trech.Methods.DomainRoute`), the bounded explicit step of `ctx.evolve` and `ctx.interact`, the order independence of set networks, the coverage of `ctx.lift`'s absent slots, learned models' `exp`/`sigmoid` output transforms, `ctx.lift` group assembly, its recursion to any depth and its lineage flags, the domain learner's split score, the
method arbiter's proper squared score, its decayed prequential scores, its policy gate, its frozen deployment (`Trech.Methods.Frozen`), its unseen rule for restored laws (`Trech.Methods.Unseen`) its choice by last errors (`Trech.Methods.LastError`), its trust in a leader on unseen elements (`Trech.Methods.Transfer`), its two readings of those errors (`Trech.Methods.ErrorReading`) and the start of its evidence (`Trech.Methods.EvidenceStart`), stage order inside a `ctx.evolve` band, `ctx.learnDomains` routing and its `withhold_extrapolated` gate, the registration order of `ctx.cascade`, the pruned joint-coverage scan of learned models, their per-feature domain verdict and occupancy bin, and the reaction-enthalpy accounting of process bindings (`Trech.Methods.ReactionEnergy`, classic side in `js/trech_process_operators.js`). Their classic C++/JS code is
checked against each Lean statement by `trech_formal_laws`, and the pair links by
`trech_formal_law_pairs` (both in the normal suite, no Lean needed). The 434 Lean theorems
compile with Lean `v4.37.0-rc2` and Mathlib `f32678fb` and depend only on the standard
axioms (`propext`, `Classical.choice`, `Quot.sound`), checked by the opt-in
`trech_formal_lean_build`. The count proof uses mathematical integers. The exchange proof uses
reals, with classic conformance tested before bound clipping at `1e-15` relative. The
engine runs four classic checks itself: `Lattice` checks its pair's hypotheses once per build
(`lawChecks()`, trace category `formal`), a run with a `beer_lambert` analytic check records
`attenuation.memoryless` at Geant4's own attenuation coefficient (`sim/AttenuationLaw.hpp`,
2e-15 relative), and a run with a `compton_energy_transfer` analytic
check records `energy.step_balance` over every first Compton scatter and
`compton.momentum_balance` (the `Trech.Laws.TwoBody` hypothesis) over those whose products are all
tracks, read from Geant4's step record in `SteppingAction` (`sim/EnergyBalance.hpp`; relative
tolerance `1e-12`, plus the stated `momentumRoundingBound` for momentum). With
`analytic.stepEnergyBalance` (2026-12-02) every recorded step of every generation is graded:
`energy_balance::stepAccount` forms `Q` from lepton/baryon/charge bookkeeping and nuclear
masses, `StepBalanceTally` merges per process, and run end records `energy.step_balance_all`
(non-hadronic, `1e-12`) and `energy.step_balance_hadronic` (Geant4's model levels) plus the
scores' `step_energy_balance` block. Runs record their checks (2026-11-22): `law_checks`
in the `run_end` scores (origins `engine` and `validation`) and a provenance `formal` object
with the build-embedded law-source hashes and, with `--formal-audit`, the Lean audit identity.
No config field. One bundled companion records checks (`analytic_compton_transfer`).
Classic C++/JavaScript implementations stay the running path (see the first rule). The plan and
every open item are in the [roadmap](ROADMAP.md#priority-queue). User guide:
[`docs/engine/formal_laws.md`](../../../docs/engine/formal_laws.md).

## Purpose

Describe the laws and the mathematics TRECH relies on in [Lean 4](https://lean-lang.org), a
programming language and proof assistant, so that a statement (a conservation law, an
invariant, a kinematic identity, a method's property) carries a machine-checked proof instead
of a comment. The aim is more reinforcement for the validation math the engine and the
scenarios already contain: a Lean theorem says exactly what holds, under which hypotheses.

## Sources

| Checkout | Upstream | Role |
| --- | --- | --- |
| [`thirds/lean4`](../../../thirds/lean4) | [leanprover/lean4](https://github.com/leanprover/lean4) | Compiler, kernel, runtime and the C FFI headers (`src/include/lean/lean.h`). Reference source and the from-source toolchain. |
| [`thirds/mathlib4`](../../../thirds/mathlib4) | [leanprover-community/mathlib4](https://github.com/leanprover-community/mathlib4) | The community mathematics library. **Check it before declaring any theorem**, so TRECH never restates what Mathlib already proves. |

Both are shallow submodules (`shallow = true`, `branch = master` in [`.gitmodules`](../../../.gitmodules)).

## Rules

- **Lean is optional for now: implement every law twice.** Until the owner decides otherwise,
  no build, CTest entry, scenario run or Studio path may require Lean, `lake` or Mathlib. Each
  law or method that gets a Lean description keeps its **classic implementation** (C++ in the
  engine, JavaScript in the scenario or its `.validation.js` companion), and that classic
  implementation is the one that runs. The **Lean definition** sits next to it, for validation:
  1. a proof that the stated law or invariant holds under its hypotheses;
  2. conformance: the classic implementation's results, on sampled or recorded inputs, agree
     with the Lean reference evaluator within a stated tolerance;
  3. a hypothesis check: the classic code's preconditions (units, domains, signs, limits) match
     the theorem's.
  Without the Lean toolchain, Lean-backed checks skip with a recorded reason and the classic
  path is unchanged. A classic implementation is never deleted because a Lean one exists, and a
  Lean definition never replaces the engine's method selection. Name the pair so each side
  finds the other: the classic source cites the Lean declaration in a comment, and the Lean
  docstring cites the classic source path.
- **Pull before use.** Every task that reads, searches or builds either checkout first runs
  [`scripts/pull_lean.sh`](../../../scripts/pull_lean.sh). It fast-forwards both to upstream
  `master` (`git pull --ff-only`, deepening the shallow clone as needed), prints the new
  heads and the toolchain Mathlib expects (`thirds/mathlib4/lean-toolchain`), and warns when
  `thirds/lean4` is not at that release. Commit the moved submodule pointers in the same change
  as the work that needed them, and update the pins below.
- **Mathlib first.** Before writing a `theorem`, `lemma` or `def`, search Mathlib for it:
  `python3 scripts/lean_mathlib_search.py <regex>` greps declaration headers under
  `thirds/mathlib4/Mathlib`. Grep finds names and statement text, not equivalent statements, so
  after the toolchain gate also try `exact?`/`apply?` in Lean. Reuse or specialise a Mathlib
  result; a new declaration states only what Mathlib lacks, and its docstring names the
  Mathlib results it builds on.
- **Building is heavy and gated.** Pulling is light; building is not. Compiling `thirds/lean4`
  (CMake, tens of minutes) or all of Mathlib from source needs an explicit go-ahead, like
  Geant4 and V8. The toolchain of record is Mathlib's `lean-toolchain`, installed through
  `elan` (Homebrew `elan-init`, done 2026-11-22 on macOS arm64) or built from `thirds/lean4`
  at that tag. Mathlib's prebuilt cache (`lake exe cache get` in `formal/`, about 9,100 files
  and 6.9 GB under `thirds/mathlib4/.lake`, ignored by Mathlib's `.gitignore`) is fetched
  again after each Mathlib pull; the TRECH package itself then builds in seconds.
- **After a Mathlib pull:** copy `thirds/mathlib4/lean-toolchain` to `formal/lean-toolchain`
  (`trech_formal_law_pairs` fails until they match), run `lake update` and
  `lake exe cache get` in `formal/`, then `python3 scripts/check_lean_laws.py`; fix any proof a
  Mathlib rename breaks, and commit `formal/lake-manifest.json` with the new pointer.
- **Lean states and checks; it never becomes a classical-formula engine.** A Lean-stated law
  follows the root principles: a closed-form physical law stays a validation or comparison
  reference (`reference`, `validation` roles), fed from Geant4's own particle-level data, and
  stays off the decision path. What Lean may prove for the engine itself is the correctness of
  engine methods and invariants (for example that a lattice collision conserves mass and
  momentum, that a probability vector stays normalised, that the arbiter's prequential score is
  a proper scoring rule). A scenario may cite a Lean law only from its `.validation.js`
  companion.
- **Hardware acceleration stays on the hot path.** Lean compiles to single-threaded scalar C
  with reference counting; it has no SIMD, GPU or Torch backend. Large computations stay in the
  engine's accelerated kernels (C++, LibTorch, Metal/WebGPU in Studio). Lean contributes the
  specification and proofs, and at most a slow reference evaluator used to check an
  accelerated kernel on sampled inputs (conformance), never per step in a production run. A
  Lean check must not change physics, RNG consumption or emitted fields, and its cost is
  measured and budgeted.
- **Reals are not floats.** Mathlib proves over `ℝ`; the engine computes in IEEE-754 doubles.
  A theorem over `ℝ` does not certify the floating-point kernel. Bridge the two explicitly
  (stated error bounds, interval arithmetic, or a proof over the rounding model) and label the
  gap otherwise.
- **Provenance.** A run that performs a law check records it: every check goes through
  `formal::recordRunCheck` (engine code with origin `engine`; companions through
  `TRECH_FORMAL_LAWS.record`, origin `validation`), the CLI drains it at each run end into
  `law_checks` and the provenance `formal` object, and a run without checks writes neither.
  The law-source identity (`formal::manifestSha256`, `formal::sourcesSha256`) is embedded by
  CMake; the Lean identity (version, toolchain, Mathlib revision) comes only from a
  `check_lean_laws.py --report` file named by `--formal-audit`/`TRECH_FORMAL_AUDIT`, and
  `lean_status: "audited"` requires that report to match the embedded hashes. Law checks never
  enter the config or its hash, and never feed back into a run.

## Geant4 secondary track

Secondary objective: express Geant4's own basic physical laws in Lean, starting from the
simplest (relativistic two-body kinematics, the Compton relation from four-momentum
conservation, exponential attenuation from a constant interaction rate, energy conservation in
`SampleSecondaries`), then attach those statements to the Geant4 models that implement them.

- **C++ inheritance is preferred.** Derive from the Geant4 class (for example
  `G4KleinNishinaCompton`, `G4BetheBlochModel`, a `G4VEmModel`), delegate to the base, and
  check or compare the result against the Lean statement in shadow mode. Register the derived
  model through the physics list or `G4EmConfigurator`, never by editing `thirds/geant4`.
- **A git patch only when inheritance cannot reach the code** (a non-virtual or private
  method). Patches live under `patches/geant4/` with the reason, the upstream revision they
  apply to and the build step that applies them. The submodule checkout stays pristine.
- **Geant4 stays the base of truth.** A derived model first observes. It may replace a Geant4
  computation only with byte parity (strict mode) or a validated, documented tolerance, a
  regression run against the unpatched build, and the owner's go-ahead. Any rebuild of Geant4
  for a patch is a heavy, gated build.

## Points to keep stable

- **Float tolerances are stated, not hidden.** `attenuation.memoryless` holds exactly over `ℝ`
  but `exp(-μ(x+y))` and `exp(-μx)·exp(-μy)` differ by about 2 ulp in doubles (2.3e-16
  relative seen on macOS arm64), so the check allows 2e-15 relative and an exact-equality
  negative control shows the gap. The lattice check allows 1e-13 relative over 300 steps (2.1e-14
  seen). Tighten a tolerance only with evidence; never loosen one to make a check pass.
- **Run the conformance test in an optimised build too.** A Debug build never fuses
  multiply-add, so it cannot show a source that does. Every source that calls a proved function
  (`BoundedStep.hpp`, `DecayedScore.hpp`, the lattice kernels, the arbiter) is compiled with
  `-ffp-contract=off` (`CMakeLists.txt`); `StateEvolution.cpp` and `PairInteraction.cpp` were
  missing until 2026-11-23, and in Release a fused `x + r·dt` broke the bounded-step checks by
  1 ulp and turned `inf − inf` into `inf`.
- **Engine methods route through the proved function.** `ctx.react` draws only through
  `selectTransitionChannel`, `ctx.evolve` and `ctx.interact` step and clamp only through
  `boundedEulerStep`/`clampToBounds` (`ml/BoundedStep.hpp`) and count steps outside the
  theorems (non-finite increment or NaN result) as `nonFiniteSteps` without repairing them, the arbiter grades by squared
  error ranked through `log(error + floor)`, and every decayed arbiter score advances only
  through `decayedUpdate` (`ml/DecayedScore.hpp`). Changing either changes what `Trech.Methods.Transition`,
  `Trech.Methods.Evolve`, `Trech.Methods.Arbiter` or `Trech.Methods.Decay` covers: update the Lean pair and its conformance check in the same change.
- **Balanced odds are scaled last, from equal attempts.** `DiscreteTransition::react` multiplies
  a `log_balance` channel's final odds (after clamping, renormalisation and rival arbitration) by
  `detailedBalanceAcceptance`, and driven odds replace them after that. `Trech.Methods.DetailedBalance`
  covers exactly this order: the accepted odds never sum above 1, so the rebuilt event hazard
  is their sum (`accepted_sum_le_one`) and `π` is stationary (`metropolis_stationary`). It
  needs a channel and its reverse attempted alike, which only the uniform interface guarantees
  (`unequal_attempts_break`); scaling before renormalisation, or a weighted or direct model
  whose up and down attempts differ, breaks the balance (`detailedBalancePairs`).
- **A statistical stop needs spread.** `PrecisionTarget::observe` stops only when the Welford
  `m2_` is positive as well as the relative error being under target
  (`Trech.Methods.Welford.meets`): equal tallies give an error of exactly 0, which is no evidence.
  Keep the latch (`latch_needed`), and keep `OnlineEventStats` on the same update; both are
  checked against two-pass moments in `welfordPairs`, which also counts how often a Bernoulli
  tally starts with `minEvents` equal values.
- **`ctx.cascade` order is covered only for producer-first bands.** `Trech.Methods.Cascade`
  assumes each fact has one writer per band and that no stage runs before an in-band producer
  of its inputs. Since 2026-11-29 `ScaleCascade::run` counts a stage ready only when its inputs
  are present and no unrun stage of its band still writes one of them, so a seeded or
  lower-band fact an in-band stage replaces is never read stale; only a band whose stages read
  their own outputs through a cycle (two in-place updaters of one fact) falls back to
  registration order. Changing readiness or the band sort changes what the pair covers: update
  it and `cascadePairs` in the same change.
- **`withhold_extrapolated` acts after the update.** `withholdExtrapolated`
  (`ml/DomainLearner.hpp`) only rewrites the published predictions of flagged rows to NaN, and
  `JsRuntime` calls it after `DomainLearner::update`, so routing, grading and learner state do
  not see the flag (`Trech.Methods.Withhold`, checked by `withholdPairs`). Its `withheld` count is
  the flagged rows, not the NaN rows: a row with no model yet is NaN and not flagged.
- **The joint scan is exact.** Since 2026-11-30 `GenericSurrogate::coverageVector` scans every
  joint centre (partial-sum pruning only), so `jointDistance` is the nearest-centre distance for
  covered and starved inputs alike (`scanAll_min`). Reintroducing an early stop keeps the verdict
  but breaks `coverage.covered_distance_exact`.
- **Dirichlet links exchange only at the wall.** `scalarStep` streams an anti link as
  `-post[src] + dirichlet` with `dirichlet = 2 w v` (`LatticeContinuum.cpp`); `Trech.Methods.Wall`
  covers exactly that form. A different wall term (a moving or flux wall) needs its own pair and
  `wallPairs` check.
- **Guo forcing needs the half-step velocity and odd velocity sets.** `flowStep` builds the
  equilibrium and the source at `u = (m + g/2) / rho`, and `Trech.Methods.Force.guo_step` proves
  the cell then gains exactly `g` of momentum and no mass, whatever `omegaPlus`/`omegaMinus`.
  Dropping the `0.5 * g` term leaves a gain of `(1 - omegaMinus/2) g` (`no_halfStep_gain`). The
  proof also needs `c[opp[k]] = -c[k]` and vanishing third moments, which every flow lattice
  records as `lattice.flow.odd_moments` (`checkOddMoments`); a new flow velocity set must pass it.
- **The relaxation source is explicit.** The scalar kernels add `rate * (target - value) +
  constant` from the value at the start of the step (`Trech.Methods.Relax`). It moves a value
  toward its target without passing it only for `0 <= rate <= 1` (`relaxStep_between`); above 2
  it diverges (`relaxStep_diverges`). `FieldMethods.cpp` sets `rate` to the weighted `rate * dt`
  of the exchange input and, since 2026-11-30, fails the lattice method with a reason naming the
  law when any cell's fraction exceeds 1, rather than overshoot. Measured fractions: 0.030 on the
  lava lamp, 0.011 on the glass furnace. The fraction stays the explicit `rate * dt`: the exact
  `1 - exp(-rate * dt)` was measured worse against both references (lamp 0.0864 to 0.0881 K,
  furnace 74.63 to 74.80 K), whose authored columns step their exchanges explicitly.
- **The scalar is carried at the flow velocity.** `scalarStep`'s equilibrium has flux `v u`
  (`Trech.Methods.Advect.advEq_moment`) and the collision relaxes a cell's flux toward it at
  `omegaMinus`, so only `omegaMinus = 1` sets it exactly; a box started at equilibrium drifts at
  exactly `u` (`flux_total`). The source adds no flux because `sum w c = 0`.
- **The median prior moves by one place.** Before evidence `MethodArbiter` selects the lower
  median of the distinct predictions (`Trech.Methods.Prior`): always one candidate's prediction,
  moved by at most one order statistic when a candidate is added, and possibly to an old
  neighbour (`moves_without_selection`). A gain that appears when a method is registered can
  therefore come from the prior, not from selecting that method; the field surrogate's slab
  case is the recorded instance.
- **The learned policy never picks worse than the leader.** `arbiterLeavesLeader` leaves the
  leader only when the best predicted log error beats it by more than √(v_best + v_leader)
  (`Trech.Methods.Hysteresis`). That holds for any margin: the engine's v is now the squared
  standard error of each predicted mean (2026-12-05; it was the single-row prequential
  variance), and a kept leader is at most the margin worse (`regret_le_margin`). Infinite variances (no evidence) and NaNs keep the leader: Lean's
  reals have neither, so `hysteresisPairs` checks them.
- **The policy gate needs both scores.** `arbiterAppliesLearnedPolicy` runs the learned policy
  only while its decayed log-ratio score is positive and its decayed squared-error total is no
  larger than the leader's (`Trech.Methods.PolicyGate`, 2026-12-09). Behind that gate a call
  can push the learned total above the leader's by at most its own excess
  (`excess_le_last_call`); the two counterexamples show either score alone admits a policy the
  other rejects. Since 2026-12-14 each graded call's `report` carries its raw policy sums
  (`policy_sq`) and the floor term (`policy_floor`, `logRatio`'s `tiny`), so `policyGatePairs`
  recomputes the score and total steps exactly (0 error in Debug and Release); before, it
  rebuilt the sums from the rounded RMSE and dropped `tiny`, within 1e-8.
- **A frozen arbiter chooses from its restored state and the call alone.** With `frozen` set,
  `stepUntraced` updates no score, total, ranking, evidence flag or learner, and
  `DomainLearner::predict` is `const`, so the exported state never changes and each call's
  selection equals a fresh restore's selection on that call (`Trech.Methods.Frozen`,
  2026-12-14): no dependence on the call's reference, earlier calls or their order. Any new
  per-call state that influences selection (a cache, a counter, a time-dependent policy) breaks
  `frozen.call_alone`; keep it out of the frozen path or update the pair.
- **A restored arbiter's unseen elements take the prior, unless last errors are known there or a
  method earned trust (`Trech.Methods.Transfer`, below).** Which elements are unseen depends on the
  policy since 2026-12-25: one remote law is enough under the learned policy, all must be remote under
  the leader policy (`IsUnseen`). `unseen` in `MethodArbiter::step` sets both the leader choice and the
  learned choice to the same pick, so hysteresis and the policy gate cannot move it
  (`Trech.Methods.Unseen`, 2026-12-16; `unseenPriorPairs`). `unseenPriorPairs` recomputes the flag from
  the exported learners, so a change of the test must change the Lean definition too. Since 2026-12-23 a caller that supplies
  the methods' errors of the last interval (`MethodArbiterBatch::lastError`) decides the element
  first (next point). A change that lets a learned law, the leader order or hysteresis act on
  an unseen element, or that marks elements unseen in the run that learned the laws, breaks
  `unseen.lower_median`, `unseen.fresh_choice` or `unseen.needs_restore`. The law covers the
  arbiter only: under `ctx.evolveField` the frozen methods still step the field, so their
  predictions depend on earlier calls.
- **A method is trusted on unseen elements by the whole learned run, never by its recent part.**
  `Trech.Methods.Transfer` (2026-12-24, `transferPairs`): `arbiterTrustsUnseen` is the policy
  gate with the median prior in the leader's place, on the undecayed `versus_prior` sums in the
  exported state. Only ranking, non-frozen graded calls add to them. Adding forgetting breaks
  `transfer.order_free`; updating them in a frozen run breaks the frozen law. The leader comes first if
  trusted, then the trusted method with the best mean log ratio per call (`IsPick`, 2026-12-25);
  `by_trusted` marks the decided elements. The drift bound is a hypothesis about the new contexts, not a result: do not
  write that the rule is safe outside the learned support.
- **Last errors decide where the leader abstains or the element is unseen.**
  `Trech.Methods.LastError` (2026-12-23): the predicting method with the lowest error at that
  element over the last interval, whatever the policy; then a trusted leader or the prior (unseen) or the lowest
  predicted error among near laws (restored, seen); then the leader order. `lastError` is an input
  of the call, like the context, so the frozen law still holds. Never fill it from the call's own
  reference. `last_error.leader_predicts` fails if the rule reaches an element the leader predicts.
- **Which own error counts is evidence, not a setting.** `Trech.Methods.ErrorReading` (2026-12-23):
  the last interval's error or the decayed geometric mean, by the sign of a decayed log-ratio score
  of their picks. `useMeanError` is an input of the call, fixed before its reference is seen. A
  frozen arbiter still updates the score: it is context, like the last error, and is not exported.
  Both proved counterexamples (`last_beats_mean`, `mean_beats_last`) must keep failing in
  `errorReadingPairs`, so neither reading can be hard-wired.
- **Evidence starts by count.** `Trech.Methods.EvidenceStart` (2026-12-23): `distinguishingCalls`
  counts ranked calls whose methods' mean squared errors differ by more than the squared floor.
  Weighting a call by how far apart the methods were would break `evidence_start.started`.
- **Laws are also checked on recorded deployments.** `test_formal_laws --recorded-arbitration
  <emits.jsonl> <state.json> [report.json]` replays every `arbitration_record`
  ([`recorded_arbitration.hpp`](../../../tests/recorded_arbitration.hpp), shared with
  `trech_field_evolution_cross_run`, which also forges a choice and expects the check to fail). A new
  arbiter input must enter the record, or `frozen.recorded_call_alone` breaks. Rival operators have
  the same through `--recorded-rivals <emits.jsonl> <state.json | -> [report.json]` (2026-12-23),
  which finds every report with an `arbitration_record` wherever an emit nests it and groups them by
  `set`. `-` means a run that learned from its first call: `checkLearning` replays it from a fresh
  arbiter (choice before the reference, evidence start, median prior before it, nothing unseen).
  CTest `trech_rival_records` drives all four operators and forges records of both kinds.
- **A nudge keeps the flux.** `Lattice::addScalar` adds `w_q δ` (the resting equilibrium of
  `δ`), so a cell's scalar rises by exactly `δ` and its flux is unchanged
  (`Trech.Methods.AddScalar`). At a velocity `u` the kept flux lags the shifted equilibrium flux
  by `δ u` (`addScalar_flux_lag`) until collisions relax it at `ω₋`. Rebuilding populations as
  the equilibrium of the nudged value would discard each cell's non-equilibrium part; checked
  against that in `addScalarPairs`.
- **The mean-reference buoyancy has no net force.** With `meanReference` (set by
  `lattice_convective`) the coupling's buoyancy `beta (v_i - mean)` sums to zero
  (`Trech.Methods.Buoyancy.mean_buoyancy_sum_zero`), so a periodic box gains exactly
  `steps * cells * base` of momentum and a uniform shift of the scalar changes no force
  (`mean_buoyancy_shift`). The mean is summed in cell order, so the cancellation holds to
  rounding only; measured residual: within 1.1e-13 over 400 steps of a 48-cell box. A fixed
  reference adds `beta N delta` per step for a uniform warming `delta` (`fixed_buoyancy_shift`).
- **A coupled step is a simultaneous update.** `advanceLattice` builds the force from the
  start-of-step scalar, and the scalar step reads the half-step velocity `flowStep` recorded
  from the start-of-step populations, not the streamed flow (`Trech.Methods.Splitting`). So the
  order of the two sub-steps does not matter (`flowFirst_eq`, `scalarFirst_eq`). A change that
  lets the scalar read the advanced flow is a different scheme: it shifts each cell's flux by
  `omegaMinus v (u' - u)` (`flux_velocity_sensitivity`) and needs `splittingPairs` rerun.
- **A nonphysical stop keeps the last completed step.** `flowStep` checks every cell (positive
  density, finite momentum) while it collides into `post` and streams into `f` only after all
  passed, so `advanceLattice` either completes a step or leaves `f` and `g` untouched
  (`Trech.Methods.Stop`). After a stop the populations are those after `steps` completed steps
  (`advance_state`), the next step fails from there (`advance_stopped`), resuming completes
  nothing (`advance_resume_stopped`) and a block split across calls equals one call
  (`advance_add`). The scratch arrays `post`, `rho`, `ux`, `uy`, `uz` keep part of the failing
  collision (57 of 144 values in `stopPairs`), so never read them as the last state. A change
  that streams or writes `f` per cell before every cell is checked breaks this law. The scalar
  lattice stops the same way on a non-finite start-of-step value (2026-11-30): alone in
  `scalarStep`, and in the coupled step before the flow streams.
- **The velocity tables are proved, not assumed.** `Trech.Methods.VelocitySets` writes the
  D2Q9, D3Q19, D2Q5 and D3Q7 tables as Lean data and proves the moment hypotheses the lattice
  laws take (`LatticeSet`: weights, first to third moments, opposites), so `d2q9_guo_step`,
  `d3q19_guo_step` and the scalar `advEq_moment` corollaries hold for the engine's tables with
  no remaining hypothesis. `velocitySetPairs` parses the `-- table <set> <field>` literals from
  the Lean file and requires `sets()` in `LatticeContinuum.cpp` to equal them bit for bit
  (velocities, weights, `cs2`, opposites); edit both together. The runtime
  `checkVelocityMoments` per built lattice stays as a cheap guard. A 2D set spans two axes
  (`Fin 2`), and D3Q7's sound speed is 1/4 (`d3q7_not_third`).
- **Every relaxation rate is in (0, 2), and the constructor enforces it.** `Trech.Methods.Rates`
  proves that the TRT rates `Lattice` builds from `tau`, the magic parameters and the
  diffusivity lie in (0, 2), where a collision damps every mode (`damps_iff`), with the magic
  product `(τ₊ − ½)(τ₋ − ½) = Λ`, the default scalar `ω₊ = 1` and `cs2 (τ₋ − ½) = D`. Doubles
  break the real statement in two places, so the constructor now refuses any computed rate
  outside (0, 2): `½ + D/cs2` rounds to ½ for `D/cs2` below about 5.5e-17 (the default magic is
  then 0/0, a NaN rate), and a huge `flowMagic` overflows `Λ/(τ − ½)` to a rate of 0. The rates
  are readable through `Lattice::relaxationRates()`. Near `τ₋ = ½` the diffusivity is recovered
  only to about 1.5e-5 relative at `D = 1e-12` (measured in `ratePairs`).
- **The field methods' timestep keeps the declared physics.** `buildLattice` picks
  `dt = min(dx²/(2ν), M cs dx/U)` (`Trech.Methods.Timestep`): the viscous bound alone gives
  `τ = 2` exactly, any smaller `dt` keeps `½ < τ ≤ 2`, the Mach bound keeps the free-fall
  velocity at or below `M cs` in lattice units, and the lattice diffusivity over the lattice
  viscosity is `κ/ν` whatever `dt` was chosen (`prandtl_kept`). The conductive path's `0.25` is
  D3Q7's `cs2`, so it relaxes at exactly `conductiveTau`. The hard-coded `3`, `1/3` and `0.25`
  are tied to the proved tables (`Trech.Methods.VelocitySets`); a change of lattice must change
  them. `timestepPairs` builds the registered methods themselves and reads their summaries.
- **Moving walls are Ladd bounce-back.** A wall link of a flow lattice with `wallVelocity` streams
  the opposite population plus `rho * 2 w (c . u_w) / cs2` (`Trech.Methods.MovingWall`): that term
  is exactly the odd part of the equilibrium at the wall velocity (`feq_odd_part`), the only mass
  exchange (`streamWall_sum`), and zero over a cell's links for a wall moving along itself
  (`tangential_wall_no_mass`). The term uses the cell's density from the start of the step; a
  change to that density or to the wall-link construction needs `movingWallPairs` rerun.
- **Occupancy bins follow `numpy.histogram` exactly.** Training counts each value with
  `numpy.histogram`, and the engine's `GenericSurrogate::occupancyBin` applies numpy's one-bin
  correction against the linspace edges `k * ((hi - lo) / n) + lo`. The C++ trainer
  (`ArchitectureGenerator`) and the validator (`validate_model.occupancy_bins`) use the same
  rule. Changing any of them changes what `Trech.Methods.Domain` covers: keep
  `trech_occupancy_bins_numpy` and `domainPairs` passing in the same change.
- **Engine-side checks observe only.** `Lattice::checkLaws` runs once per build, touches no
  population, RNG stream, emit or output, and reports through the trace; a failed check is a
  warning, never an exception. Moving walls and Dirichlet links pass the bijection check with a
  "not conservative by design" detail; they are not failures. The Compton energy balance reads
  `GetSecondaryInCurrentStep` and `GetTotalEnergyDeposit` without touching the track; its
  accumulables merge by sum and maximum, and it writes only when a `compton_energy_transfer`
  check is configured, so other runs keep their bytes. Its `max_abs_error` is relative to the
  step's largest energy term. The momentum check's tolerance is per scatter
  (`momentumRoundingBound`, growing like `√(m / 2T)` for a small transfer `T`); the record
  reports the largest bound used.
- **One law-source hash, two implementations.** CMake (`TRECH_FORMAL_SOURCES_SHA256`) and
  `check_lean_laws.py` (`sources_sha256`) hash the same files the same way; `trech_formal_laws`
  recomputes it from the tree. Adding a Lean file outside `formal/Trech.lean` or
  `formal/Trech/**.lean` needs all three updated.
- **Projection depends on the overlap.** `Trech.Methods.Projection` covers the normalised
  overlap weights in `fieldOf` and `synchronise`. When each contributing lattice cell takes the
  same residual, the projected field cell reaches its reference in real arithmetic. A shared
  lattice cell can blend different residuals. The registered conductive method is checked on
  aligned and staggered grids, including an unchanged reference and a missing observation.
- **Neighbour-set conservation needs a shared, unscaled readout.** `Trech.Methods.NeighbourSet`
  holds when the conductances are symmetric, every pair function is antisymmetric and one
  readout serves every cell. `neighbour_set_operator` keeps all three on interior pairs; a
  declared wall, an exchange or a load is a source, and a relaxing cell's φ scaling of its own
  pooled terms breaks the cancellation (`scaled_can_change_total`). A per-domain readout would
  need the same weights on both sides of each pair to stay conservative.
- **The shallow-water law is about its own table and coefficients.** `Trech.Methods.ShallowWater`
  states Zhou's equilibrium on `VelocitySets`' D2Q9 table in the kernel's direction order, so a
  reordered `kShallowCx`/`kShallowCy` must change both; `shallow_water.table` compares them. Its
  third moment explains a measured artifact (compressive waves damp 3(1 − gH) times the shear
  viscosity) rather than proving the shallow-water equations' viscous term.
- **Hypothesis checks matter as much as invariants.** `relaxTRT_sum_eq` assumes `∑ feq = ∑ f`,
  which the classic kernel gets from the velocity-set moments; `stream_sum_eq` assumes `src` is a
  bijection, which moving-wall and anti-bounce-back links break (they are not conservative by
  design). A new lattice configuration that should conserve mass must pass these checks.

## Current pins

The TRECH git tree records the revisions (`git submodule status thirds/lean4 thirds/mathlib4`).
Current checkout (2026-12-04): lean4 `89f7d2bf` (`master`), mathlib4 `f32678fb` (`master`),
whose `lean-toolchain` is `leanprover/lean4:v4.37.0-rc2`. The from-source toolchain build
requires that release tag.

## Source map

| Path | Contents |
| --- | --- |
| [`scripts/pull_lean.sh`](../../../scripts/pull_lean.sh) | Fast-forward both checkouts, print heads, check the toolchain Mathlib expects. |
| [`scripts/lean_mathlib_search.py`](../../../scripts/lean_mathlib_search.py) | Grep Mathlib declaration headers (`theorem`, `lemma`, `def`, `structure`, …) by regex. |
| [`docs/engine/formal_laws.md`](../../../docs/engine/formal_laws.md) | User guide: what the route is for, how to pull and search, what is not done yet. |
| [`formal/`](../../../formal) | Lake package `trech_formal` (Mathlib by path from `thirds/mathlib4`, with the same toolchain). The [module index](../../../formal/README.md) links each proof to the running C++ or JavaScript implementation. |
| [`formal/laws.json`](../../../formal/laws.json) | `trech_formal_laws_v1` pair manifest: id, role, statement, Lean file + declarations, classic sources and the namespace each cites, conformance checks. |
| [`include/trech/core/FormalLaws.hpp`](../../../include/trech/core/FormalLaws.hpp) · [`src/core/FormalLaws.cpp`](../../../src/core/FormalLaws.cpp) | `trech::formal::LawCheck` and the physics-agnostic classic checks: `checkConservedTotal` (Neumaier sums), `checkWithinBounds`, `checkProbabilityVector`, `checkAgreement`, and the hypothesis checks `checkPermutation`, `checkInvolution`, `checkVelocityMoments`. `toJson()` records `lean_status: "not_checked_by_this_check"`. In `trech_core`; the engine calls the three hypothesis checks from `Lattice::checkLaws` ([`LatticeContinuum.cpp`](../../../src/core/LatticeContinuum.cpp)). |
| [`DiscreteTransition.hpp`](../../../include/trech/ml/DiscreteTransition.hpp) · [`MethodArbiter.cpp`](../../../src/ml/MethodArbiter.cpp) | `selectTransitionChannel` (the `ctx.react` draw, pair `Trech.Methods.Transition`) and the arbiter's squared-error grading (pair `Trech.Methods.Arbiter`); its decayed scores advance through [`DecayedScore.hpp`](../../../include/trech/ml/DecayedScore.hpp) (pair `Trech.Methods.Decay`). |
| [`GenericSurrogate.cpp`](../../../src/ml/GenericSurrogate.cpp) | `predictSet` (DeepSets and message passing behind `ctx.lift` and set operators), pair `Trech.Methods.SetPool`. A `generic_surrogate_v3` set network whose element slots do not share their feature's `input_mean`/`input_std` fails to load (the theorems' hypothesis); every committed set model ties them exactly. |
| [`GroupHierarchy.cpp`](../../../src/ml/GroupHierarchy.cpp) | `partition` and the per-group weight and weighted centroid of `ctx.lift`, pair `Trech.Methods.Group`; its level loop is covered by the recursion pair `group.lift_recursion` (any depth equals one grouping of the base elements by their composed ancestor). Lineage flags (blocked, out of domain, starved) follow `group.lift_lineage`, blocked groups included. The run refuses a non-finite or non-positive weight (`invalid_weight`), the hypothesis of `liftWeight_pos`. |
| [`LeastSquaresStatistics.hpp`](../../../include/trech/ml/LeastSquaresStatistics.hpp) | `sseFromStatistics` (the batched `c − 2β·b + β·Aβ` that `DomainLearner`'s `scoreCuts` uses to score candidate splits) and `bicSplitAccepted` (its BIC gate), pair `Trech.Methods.LeastSquares`. |
| [`BoundedStep.hpp`](../../../include/trech/ml/BoundedStep.hpp) | `boundedEulerStep`, `clampToBounds` and `boundsOrdered`: the explicit step and declared-bounds clamp of `ctx.evolve` (`StateEvolution.cpp`) and `ctx.interact` (`PairInteraction.cpp`), pair `Trech.Methods.Evolve`. `JsRuntime.cpp` throws a `RangeError` for a field whose bounds fail `boundsOrdered` (the theorems' hypothesis). |
| [`js/trech_formal_laws.js`](../../../js/trech_formal_laws.js) | `TRECH_FORMAL_LAWS` (QuickJS, V8, Node): classic `compton` and `attenuation` references for validation companions, each naming its Lean declaration, the same check contract as C++ (`role: "validation"`), and `checkComptonBounds`/`checkAttenuationMemoryless`. Calls are reported as authored laws in the engine trace. |
| [`tests/test_formal_laws.cpp`](../../../tests/test_formal_laws.cpp) | CTest `trech_formal_laws`: classic C++ and JS against each statement, hypothesis checks on a periodic D2Q9 lattice driven through `advanceLattice` with a body force, the engine's own `lawChecks()` on a walled scalar lattice (400 advected steps) and a walled D3Q19 flow lattice, `selectTransitionChannel` over 2^20 draws, the arbiter on noisy references with biased rivals, the arbiter's decayed scores against their closed form and its leader under dominance and under abstention, bit-identical C++/JS Compton values (`-ffp-contract=off`), the run record (merging, provenance grading of missing/stale/partial/matching audits, JS recording and rejection), and a negative control per check kind. |
| [`tests/test_formal_law_pairs.py`](../../../tests/test_formal_law_pairs.py) | CTest `trech_formal_law_pairs`: each Lean file declares its listed theorems, has no `sorry`, cites its classic sources; each classic source cites the Lean namespace; `formal/lean-toolchain` equals Mathlib's. |
| Run record | `formal::recordRunCheck`/`takeRunChecks`/`provenanceBlock` ([`FormalLaws.cpp`](../../../src/core/FormalLaws.cpp)); drained in `TrechRunAction::EndOfRunAction` ([`RunAction.cpp`](../../../src/sim/RunAction.cpp)) after `onRunEnd`; `--formal-audit` in [`RunOptions.cpp`](../../../src/core/RunOptions.cpp); `__TRECH_FORMAL_RECORD` in [`JsRuntime.cpp`](../../../src/js/JsRuntime.cpp) (QuickJS and V8); law-source hashes embedded by [`CMakeLists.txt`](../../../CMakeLists.txt). |
| [`scripts/check_lean_laws.py`](../../../scripts/check_lean_laws.py) | `lake build` of `formal/`, then `#print axioms` for every declaration in `laws.json`; fails on a build error, a missing report or any axiom beyond `propext`, `Classical.choice`, `Quot.sound` (so `sorryAx` fails). Shared theorems are audited once. `--report PATH` writes `trech_lean_audit_v1` JSON (Lean version, toolchain, Mathlib revision, SHA-256 of `laws.json` and each module, `sources_sha256` computed exactly as CMake embeds it, per-declaration laws and axioms). |
| `TRECH_ENABLE_LEAN_CHECK` | Opt-in (OFF) CMake option registering `trech_formal_lean_build`, which runs `check_lean_laws.py` (needs `lake` and the Mathlib cache; about 12 s once cached). |
| [`formal/lake-manifest.json`](../../../formal/lake-manifest.json) | Lake's pins of Mathlib's own dependencies (batteries, aesop, Qq, ProofWidgets, plausible, …), cloned into ignored `formal/.lake/packages`. |
