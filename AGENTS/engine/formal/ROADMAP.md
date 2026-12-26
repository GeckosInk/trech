# Formal laws and Lean verification — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Related owners: [Builds and dependencies](../../tooling/dependencies/ROADMAP.md) · [Geant4 transport and diagnostics](../simulation/ROADMAP.md) · [Lattice methods](../lattice/ROADMAP.md) · [Scenario bundles](../../scenarios/bundles/ROADMAP.md).

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

Standing constraint for every item: Lean stays optional. Each law keeps its classic C++/JS
implementation as the running path, with the Lean definition beside it for validation
([rule](AGENTS.md#rules)).

- **P1** · R8 · Law inventory, continued. Done: Compton kinematics, Beer–Lambert attenuation, lattice mass conservation, scalar-lattice conservation, `ctx.react` step probabilities, the arbiter's proper squared score. Added declared `ctx.react` count conservation, antisymmetric `ctx.interact` exchange, the energy balance of recorded Geant4 Compton steps, the Compton relation from four-momentum conservation (momentum balance checked on recorded steps) and the bounded explicit step of `ctx.evolve`/`ctx.interact` (ordered bounds enforced at the JS boundary). Also added the order independence of set networks (`ctx.lift`, set operators) with its slot-standardisation hypothesis enforced at load. Also added `ctx.lift` group assembly (one parent per element; total weight and weighted first moment kept per level). Also added the domain learner's split score (error from summed statistics, additive statistics, a split never raises training error). Also added the learner's BIC gate as a threshold and the ridge split bound. Also added the arbiter's decayed prequential scores (closed form, monotone ranking on shared calls, counterexample without them), which `ctx.evolveField` selects by. Also added stage order inside a `ctx.evolve` band (disjoint commuting stages, order-free rate-only bands, the order dependence of a read assignment). Also added `ctx.learnDomains` routing (a partition of the input; splits and merges move only their own rows). Also added `ScaleCascade` registration order (producer-first band orders agree; permuting registration permutes bands only; rivals and stale reads are order-dependent). Also added the pruned joint-coverage scan of `GenericSurrogate` (same verdict as a full scan; exact starved distance). Also added its per-feature domain verdict and occupancy bin (extrapolation is 0 exactly in domain; the corrected bin is the unique containing bin, so training values are never starved; a non-finite input is out of domain), which fixed the engine's bin rule to match `numpy.histogram`. Also added the `ctx.lift` level recursion (any depth equals one grouping of the base elements by their composed ancestor; positive weights leave no zero-weight group). Also added `ctx.lift` lineage flags (a flagged element flags its ancestors at every depth; with quiet levels a group is flagged exactly when an element under it is), which found blocked groups dropping their members' out-of-domain flags. Also added the absent slots of a set model (a mean fill standardises to exactly zero and is never out of domain; a fill value training saw is in domain and not starved; the mask fill 0 is not its mean), which found the inference handbook's "absent slots never trip coverage" wrong: a slot training never saw absent can trip the mask. Also added `GenericSurrogate`'s output transforms (an `exp` output is positive; both branches of the overflow-safe sigmoid equal Mathlib's `Real.sigmoid`; the trainer's encodings round-trip). Also added `ctx.learnDomains`'s `withhold_extrapolated` gate (flagged rows publish nothing, other rows are unchanged, idempotent; the count is the flagged rows, not the NaN rows). Also added the Dirichlet walls of `lattice_dirichlet` (the walls are the only exchange; a wall link averages to the wall's equilibrium; a field equal to its walls is a fixed point). Also added the Guo body force of the flow lattice (the forced collision keeps mass and adds exactly g of momentum with the half-step velocity, whatever the relaxation rates; without it the gain is (1 − ω₋/2) g), with its odd-moment hypotheses now recorded on every flow lattice. Also added the scalar lattice's relaxation source (one step leaves (1 − rate) of the distance to the target, never passing it for 0 ≤ rate ≤ 1; rate > 2 diverges; totals change by the summed source). Also added the flow lattice's moving walls (Ladd bounce-back: the wall term is the odd part of the equilibrium at the wall velocity, the only mass exchange, and zero for a wall moving along itself). Also added the scalar lattice's advection flux (the equilibrium's flux is v u, the collision relaxes a cell's flux toward it at ω₋, and a box at equilibrium drifts at exactly u). Also added the convective coupling's mean-reference buoyancy (the buoyancy about the mean sums to zero, so a box gains only its base force and a uniform warming changes no force; a fixed reference adds β N δ per step). Also added the convective coupling's step order (both sub-steps read the start-of-step pair, so the step is the simultaneous update and either order gives it; a scalar reading the advanced flow shifts its flux by ω₋ v (u′ − u)). Also added the lattice's stop on a nonphysical cell (a step completes or leaves the populations untouched; a stop holds the state after the counted steps, the next step fails from it, and split advances compose). Also added the moment tables of the four lattice velocity sets (D2Q9, D3Q19, D2Q5, D3Q7 proved to satisfy every moment hypothesis of the lattice laws; the engine's tables must equal the Lean tables). Also added the lattice's relaxation rates (every TRT rate the constructor builds lies in (0, 2), where collisions damp; magic product kept; default scalar ω₊ = 1; D recovered), which made the constructor refuse rates that doubles push outside (0, 2). Also added the field methods' timestep choice (τ in (½, 2], exactly 2 under the viscous bound; the Mach bound; the lattice Prandtl number equals κ/ν; the conductive lattice relaxes at exactly `conductiveTau`). Also added lattice-to-field overlap projection (exact aligned nudging, zero residual is a fixed point, shared-cell counterexample). Also added the neighbour-set field operator's conservation (antisymmetric pair basis; symmetric conductances make the pooled terms cancel, so one shared readout keeps a closed field's volume-weighted total; a relaxing cell's φ scaling breaks it). Also added the scalar lattice's increments (`Lattice::addScalar`: the scalar rises by exactly δ, the flux is kept, the increment is the resting equilibrium of δ, so at a velocity u the flux lags the shifted equilibrium flux by δ u until collisions relax it; totals add and nudges compose). Also added the arbiter's median prior before evidence (the lower median of distinct predictions is unique and one candidate's own; one more candidate moves it by at most one order statistic, with an exact stay rule, and can move it without being selected), the mechanism behind the offline field surrogate's gain. Also added the shallow-water lattice's equilibrium (`Trech.Methods.ShallowWater`: on the engine's D2Q9 table it carries the depth, the momentum and the momentum flux g h²/2 δ + h u u; its third moment h u whatever g h is why compressive waves damp 3(1 − gH) times the shear viscosity; the force adds exactly F, the source no momentum, a nudge keeps the velocity, a step rescale keeps the depth, and the resting state is non-negative under the wave-Courant bound). Also added the learned policy's hysteresis in `MethodArbiter` (`Trech.Methods.Hysteresis`: it selects the best or the leader, never a method predicted worse than the leader; leaving needs an advantage above the margin; a zero margin is the lowest predicted error; a kept leader is at most the margin worse, and can be predicted worse; a larger margin never leaves where a smaller one stays), which found the engine's margin forfeiting most of the learned gain on noisy elements (fixed: the margin is now the standard error of the predicted means). Also added the reaction-enthalpy accounting of process bindings (2026-12-08, `Trech.Methods.ReactionEnergy`, [detail](#reaction-enthalpy-accounting-2026-12-08)). Also added the arbiter's policy gate (2026-12-09, `Trech.Methods.PolicyGate`, [detail](#policy-gate-2026-12-09)). Also added the frozen arbiter (2026-12-14, `Trech.Methods.Frozen`: a frozen run keeps its gate, leader and laws; each call chooses what the restored state chooses for it alone, whatever the references and the call order; only learning changes them), and the policy gate's score step is now checked exactly with the reported floor term. Also added the capacity-weighted pair exchange (2026-12-16, `Trech.Methods.PairInteraction.capacity_receipts_preserve_weighted_sum`, [detail](#capacity-weighted-exchange-2026-12-16)). Also added the restored arbiter's unseen rule (2026-12-16, `Trech.Methods.Unseen`: every error law remote sends the element to the median prior under either policy, as an arbiter with no evidence would choose; never within the learning run; [detail](#unseen-prior-2026-12-16)). Also added the limited pair exchange (2026-12-16, `Trech.Methods.PairInteraction.limited_*`: a Zalesak-scaled exchange keeps the total and every member's bounds; [detail](#limited-exchange-2026-12-16)). Also added the running moments behind the statistical stop (2026-12-21, `Trech.Methods.Welford`: Welford's update gives the exact mean and sum of squared deviations in any order; a run of equal tallies has zero spread and no longer stops; [detail](#welford-2026-12-21)). Also added `ctx.react` detailed balance (2026-12-21, `Trech.Methods.DetailedBalance`: the Metropolis acceptance balances a channel and its equally attempted reverse, accepted odds are never renormalised, and the declared distribution is stationary under the step; [detail](#detailed-balance-2026-12-21)). Also added the choice by last errors (2026-12-23, `Trech.Methods.LastError`: where the leader abstains or an element is unseen, the method with the lowest last error there is within twice the errors' drift of the best) and the frozen, unseen and last-error checks on recorded deployments ([detail](#recorded-laws-and-last-errors-2026-12-23)). Also added the evidence start (2026-12-23, `Trech.Methods.EvidenceStart`: a count of the calls that tell the methods apart; before it, the median prior under either policy) and the two readings of own errors (2026-12-23, `Trech.Methods.ErrorReading`: the last error or the decayed geometric mean, by a decayed log-ratio score; the 2δ bound holds for the one in use; [detail](#error-reading-and-evidence-start-2026-12-23)). Also recorded the choices of the four rival-operator arbiters (2026-12-23, `record_arbitration` in `ctx.evolve`, `ctx.react`, `ctx.cascade` and `ctx.interact`; [detail](#recorded-rival-choices-2026-12-23)), checked against the frozen, unseen and evidence-start laws on learning and deployed runs. Also added the trust in a leader on unseen elements (2026-12-24, `Trech.Methods.Transfer`: the leader exactly when it beat the median prior over the whole learned run; within twice the drift of the prior; order-free totals; [detail](#transfer-2026-12-24)). Also added the choice by near laws' bound (2026-12-25, `Unseen.pick_le_of_calibrated`), message passing between pair stages and the ranges that route elements to rival laws (2026-12-26, `Trech.Methods.MessagePassing`, `Trech.Methods.DomainRoute`; [detail](#message-passing-and-rival-ranges-2026-12-26)). Next: recorded scenario runs of `ctx.evolve`, `ctx.react` and `ctx.interact` rivals: only `ctx.cascade` has a scenario with rivals, the other three are checked on the test's constructed laws. ([detail](#recorded-rival-choices-2026-12-23))
- **P3** · R3 · Balanced channels under learned attempts: `ctx.react` accepts `log_balance` channels in the weighted (`hazard` + `weight_<channel>`) and direct (`hazard_<channel>`) interfaces, where a model can learn different attempts for a channel and its reverse, and then `Trech.Methods.DetailedBalance.unequal_attempts_break` applies: the declared distribution is not stationary. Only the scenario knows which channel reverses which. Let a channel name its reverse, and have the engine report (or refuse) the attempt asymmetry of each pair per call. Also check the gas compression run's own level populations against the Lean law (the occupancy check runs on a synthetic ladder through `DiscreteTransition::react`, not through `ctx.react` or a scenario; see the [fluids queue](../../scenarios/fluids/ROADMAP.md#priority-queue)). ([detail](#detailed-balance-2026-12-21))
- **P3** · R5 · Small-count binomial stops: a 0/1 tally now needs spread before it stops, but the first miss after a long run of hits still gives a sample error that is optimistic for a rare outcome (one miss in 40 hits reports about ±2.5% on a 97.5% fraction). Decide whether fraction tallies should stop on a score or Wilson interval instead of the sample standard error, and state that interval's coverage in Lean before switching. ([detail](#welford-2026-12-21))
- **P3** · R8 · Basis output head (2026-12-05): state in Lean that a basis output is linear in each term for fixed network inputs, and that `Trech.Methods.Domain`'s in-domain verdict over the network inputs alone is the verdict the engine reports for a basis model (terms skipped, joint coordinate 0). The C++ and Python tests check both numerically today. ([detail](../../../docs/inference/ml_models.md#basis-output-head-linear-in-chosen-inputs))
- **P3** · R8 · Every-step energy balance residuals: a recorded run of a full scenario with `analytic.stepEnergyBalance` (only beam configs are measured); momentum balance on every step (today only the first Compton scatter); grading hadronic steps against an independent bound rather than Geant4's own model levels; radioactive decay and fluorescence/Auger cases under a physics list that enables them; and a Lean statement of the bookkeeping that forms `Q` (lepton, baryon and charge balance). ([every-step balance](#every-step-energy-balance-2026-12-02))
- **P2** · R8 · Conformance harness: a Lean reference evaluator (`@[export]` C symbols linked behind an opt-in `TRECH_ENABLE_LEAN`, default OFF, or a separate `lake exe` fed JSON) that checks the classic kernel on sampled or recorded inputs offline. Measure its cost; it never runs per step in production and never changes physics, RNG or emits. ([detail](#route-opened--2026-11-22))
- **P2** · R8 · Hardware acceleration contract: Lean compiles to scalar CPU code, so accelerated kernels (C++ SIMD, LibTorch, GPU) stay the compute path. Define how a proof about an algorithm's model transfers to its accelerated implementation (shared algorithm spec, sampled conformance, documented reduction-order and fused-operation differences). ([detail](#route-opened--2026-11-22))
- **P3** · R8 · More runs recording law checks: `analytic_compton_transfer` (validation and engine) and `analytic_beer_lambert` (engine, `attenuation.memoryless` at Geant4's own coefficient) record verdicts. Next: companions of `ctx.react` scenarios checking recorded per-cell probabilities with `checkProbabilityVector`, and an engine `ctx.lift` check of conserved weight per level from the recorded groups. Always observe-only and off the decision path; a companion check runs under the `validation` role. ([detail](#attenuation-at-geant4s-coefficient-2026-11-23))
- **P3** · R8 · Split inequality under the affine fallback: `split_le_parent` and `split_le_parent_ridge` cover full-basis (ridge) minimisers, but `DomainLearner` fits a side with fewer than four rows per quadratic coefficient on the affine part only, a minimiser over a subspace, so that side's error may exceed the parent's full-basis fit. Measure how often it happens on recorded learner calls and decide whether the gate should compare like with like. ([detail](#learner-gate-and-ridge-split-2026-11-23))
- **P3** · R8 · Reals vs floats: bridge Mathlib's `ℝ` theorems to IEEE-754 kernels with stated error bounds, interval arithmetic or a rounding-model proof; until then label every Lean verdict as covering the real-valued statement only. Concrete case: an `exp` model output underflows to 0 below an encoded value of about −745, so the engine can publish 0 for a quantity `Trech.Methods.OutputLink` proves positive; decide whether to refuse it like an overflow. ([detail](#route-opened--2026-11-22))
- **P3** · R3 · Leader ranking on shared calls: `decayedMean_needs_common_calls` shows that the leader (decayed mean log error over the calls each method predicted in) can rank a method that abstains on easy calls behind one it beats on every shared call; `decay.needs_common_calls` reproduces it on the engine. Measure how often methods abstain on recorded `ctx.evolveField` and operator runs, and decide whether the leader should rank on calls (or rows) every candidate predicted, as `rmse_common` already does, with a regression on the lamp and furnace either way. ([detail](#decayed-prequential-scores-2026-11-23))
- **P3** · R8 · Lean CI beyond this machine: the toolchain, cache and `trech_formal_lean_build` are verified on macOS arm64 only; check Linux and decide whether CI runs the Lean check. ([detail](#proofs-compiled-and-audited--2026-11-22))
- **P3** · R8 · Better Mathlib search now that Mathlib is built: `exact?`/`apply?`/Loogle-style queries in place of the grep, so equivalent statements under other names are found. ([detail](#route-opened--2026-11-22))
- **P3** · R5 · Geant4 secondary track: Lean statements of Geant4's basic laws (two-body kinematics, the Compton relation from four-momentum conservation, exponential attenuation, energy conservation in `SampleSecondaries`), attached through derived classes in shadow mode (inheritance preferred; `patches/geant4/` only for non-virtual code). Observation first; any replacement needs byte parity or a validated tolerance, a regression against the unpatched build and the owner's go-ahead. ([detail](AGENTS.md#geant4-secondary-track))
- **gated** · R8 · Owner decision: whether to add a physics-specific Lean library (for example PhysLean) as a further reference checkout, so physical laws are also checked against it before being declared.
- **gated** · R8 · Owner decision: when (if ever) Lean stops being optional for a given path.

<a name="message-passing-and-rival-ranges-2026-12-26"></a>

## Message passing and rival ranges (2026-12-26)

- [x] `Trech.Methods.MessagePassing` (pair `pair.message_passing`): `exchange_eq_of_agree`, an exchange
  read after k message sums depends only on elements at most k pairs from one of its two members
  (Mathlib's `SimpleGraph.edist`); `receipts_sum_zero`, opposite shares keep the total however far
  they looked; `run_relabel`, renumbering the elements renumbers the result; `sweeps_le` and
  `fixed_is_schedule`, the engine's pass numbers are the lowest valid ones.
- [x] `Trech.Methods.DomainRoute` (pair `route.rival_ranges`): `distance_eq_zero_iff`, distance zero is
  coverage; `nearest_serves`; `distance_rescale`, the choice does not depend on a fact's unit;
  `nearest_iff_midpoint` and `wrong_only_near_boundary`, two laws meet at the middle of a gap, so an
  error needs an element within half a gap of the true boundary; `narrower_gap`;
  `own_unit_shuts_out`, the fault of the earlier rule; `widen_covers`; `outside_combined_range`.
- [x] The proofs describe exact ranges. How narrow the gaps are, and whether the ranges are the right
  ones, is measured, not proved ([inference record](../inference/ROADMAP.md#routing-on-every-lattice-size-2026-12-26)).
- [x] Conformance on the engine: `messages.*` (chain reach for 0–3 sums, conservation, renumbering, 25
  random stage graphs) and `domain_route.*` (101 elements across a gap, the same in another unit,
  400 elements among three laws over two facts, non-finite facts), each with a control that fails:
  a reach of one pair, the listed stage order, the own-unit rule.
- [x] `check_lean_laws.py` 434/434 from standard axioms, 56 pairs.

<a name="comparing-only-laws-that-hold-2026-12-25"></a>

## Comparing only laws that hold (2026-12-25)

- [x] `Trech.Methods.Unseen`: `IsUnseen` now depends on the policy. Under the learned policy one remote
  law is enough, under the leader policy all must be remote. `learned_seen_iff`: on a seen element the
  learned policy compares only laws that hold. `pick_le_of_calibrated`: while every predicted error is
  within δ of the real one, the lowest is within 2δ of the best. `one_remote_law_breaks` and
  `near_only_misses`: keeping or dropping a law that does not hold gives no bound.
- [x] `Trech.Methods.Transfer`: `IsPick`, the leader if trusted, else the trusted method with the
  highest rate; `exists_isPick`, `pick_trusted`, `pick_none_iff`, `pick_leader`. `Trech.Methods.LastError`:
  `near_nonempty` follows from "not unseen" under either policy.
- [x] Mathlib searched first: `Finset.exists_max_image` and `Finset.eq_of_subset_of_card_le` are used; it
  has nothing on extrapolated comparisons. `check_lean_laws.py` 414/414 from standard axioms, 54 pairs.
- [x] Conformance: the unseen flag recomputed from the exported learners under both policies (768
  elements); on 268 of them a remote law wins although others hold (RMSE 0.30 by the rule, 2.00 by the
  remote promise). `transferPairs` has a third history: leader untrusted, another method trusted (144
  elements).

<a name="transfer-2026-12-24"></a>

## Trusting a leader on unseen elements (2026-12-24)

- [x] `Trech.Methods.Transfer` (15 declarations, `arbiter.transfer`): an unseen element without own
  errors takes the leader exactly when it is trusted, else the prior (`choice_unseen_trusted`,
  `choice_unseen_untrusted`); other elements and evidence-free arbiters are unchanged (`choice_seen`,
  `choice_no_evidence`); on the learned evidence the pick's total is never above the prior's
  (`chosen_total_le_prior`); on new contexts a trusted leader is within 2δ of the prior when neither
  mean error moves by more than δ (`trusted_le_prior_of_drift`, attained, and the hypothesis is
  needed); the totals do not depend on the order of the calls (`total_perm`), which forgetting breaks
  (`forgetting_depends_on_order`). `arbiter.unseen_prior` now states this exception.
- [x] Mathlib searched first: `List.Perm.sum_eq` is there, nothing on decisions outside the learned
  support. `check_lean_laws.py` 405/405 from standard axioms, 54 law pairs.
- [x] `transferPairs` in `test_formal_laws`: 4,000 random gates, and two learned histories. In one
  the leader is trusted (144 unseen elements), in the other it was only good recently and is not
  (208, the median).
- [x] Recorded deployments: all 16 held-out field runs pass. A trusted leader decided 324 cells (36 in
  each furnace run) and the median 3 (one each in the lamp's 312, 343 and 350 K runs).
- [x] CTest `trech_rival_records` and `trech_observer_rivals` replay the same checks on the four rival
  operators.
- [ ] Residual (queued in the P1 above): the choice by near laws has no error bound yet.

<a name="error-reading-and-evidence-start-2026-12-23"></a>

## Two readings of own errors, and the start of evidence (2026-12-23)

- [x] `Trech.Methods.ErrorReading` (12 declarations, `arbiter.error_reading`): the decayed mean is
  between any bounds of the errors it remembers and equals the last error after one interval
  (`meanReading_within`, `meanReading_one`); the 2δ bound holds for whichever reading is in use
  (`lowest_le_of_reading`, `now_inUse_le`); the score is positive exactly when the mean's picks have
  the lower decayed log error (`score_pos_iff`); and each reading has a case it loses
  (`last_beats_mean`, `mean_beats_last`).
- [x] `Trech.Methods.EvidenceStart` (13 declarations, `arbiter.evidence_start`): the start is a
  count (`started_iff`), permanent (`started_mono`), never reached by one call when two are asked
  (`one_call_never_starts`) or by methods that tie within the floor (`run_none`); before it every
  choice is the prior (`choice_before_start`).
- [x] Mathlib searched first: it has the weighted geometric mean and its inequalities and
  `Nat.count`, and nothing on moving averages or on choosing between predictors by past errors.
- [x] `errorReadingPairs` and `evidenceStartPairs` in `test_formal_laws`. The recorded check
  recomputes both readings and the score from the earlier calls' predictions and references alone:
  16 held-out runs, 2,206 calls, 313,872 cell selections, all pass.
  `check_lean_laws.py` 390/390 from standard axioms, 53 law pairs.

<a name="recorded-rival-choices-2026-12-23"></a>

## Recorded choices of rival operators (2026-12-23)

- [x] `record_arbitration: true` in `ctx.evolve`, `ctx.react`, `ctx.interact` and the options of
  `ctx.cascade` adds each rival set's key and its `trech_arbitration_record_v1` to the report.
  Without it nothing changes.
- [x] `test_formal_laws --recorded-rivals` checks a learning run (`checkLearning`:
  `learning.recorded_replay`, `learning.recorded_reference_free`, `evidence_start.recorded_started`,
  `evidence_start.recorded_prior`, `unseen.recorded_needs_restore`) or a frozen deployment (the
  checks already used for fields).
- [x] CTest `trech_rival_records` (QuickJS and V8): four operators with two laws each that swap at
  x = 0.5. Learning: 40 calls each for evolve, react and interact (39 tell the laws apart, two
  decided by the prior) and 80 for the cascade. Frozen: 12 calls each, 256 of 768 elements unseen
  (cascade 4 of 12). Forged choices and leaders fail.
- [x] On a real scenario run: the particle observer's 72 learning and 32 deployed cascade calls
  satisfy every law ([study](../inference/ROADMAP.md#rival-choices-on-real-evidence-2026-12-23)).
- [x] A law for the rule that replaces the unseen prior (2026-12-24, [record](#transfer-2026-12-24)).
- [ ] Residual (queued in the P1 above): scenario runs for the other three operators.

<a name="recorded-laws-and-last-errors-2026-12-23"></a>

## Laws on recorded deployments, and the choice by last errors (2026-12-23)

- [x] `ctx.evolveField` `options.record_arbitration` (the lamp's and the furnace's
  `record_field_arbitration`) returns each call's arbiter batch and choice as
  `trech_arbitration_record_v1`. `test_formal_laws --recorded-arbitration <emits.jsonl>
  <state.json> [report.json]` replays them through a fresh restore. The checks are in
  [`tests/recorded_arbitration.hpp`](../../../tests/recorded_arbitration.hpp), shared with
  `trech_field_evolution_cross_run`: each call alone, gate and leader, other or no references,
  reversed order, constant state, the first call of a learning restore, last errors (where, which,
  drift bound), and the median of unseen cells without a last error.
- [x] Before the rule below, the 2026-12-20 law pairs held on recorded runs at 318 K (121 calls,
  7 unseen cell selections) and 1820 K (151 calls, 19,023 unseen). With it, all checks pass on seven held-out
  runs: 967 calls and 139,176 cell selections. The number of unseen ones ranges from 5 (lamp, 325 K) to
  29,968 (furnace, 1880 K). A forged choice fails, and so does a record without its choices.
- [x] `Trech.Methods.LastError` (15 declarations, `arbiter.last_error`): `lowest_le_of_drift` and
  `sum_lowest_le_of_drift` (within 2δ of the best while errors move by at most δ),
  `drift_bound_attained`, `drift_needed`, `choice_own`, `choice_unseen_without_last`,
  `choice_leader_predicts`, `choice_no_evidence`, `near_nonempty_iff`, `near_not_remote`,
  `rule_changes_choice`. Mathlib has the minimum over a finite set and nothing on choosing by a
  previous error. `arbiter.unseen_prior` now states its exception.
- [x] `lastErrorPairs` in `test_formal_laws`: 1,216 elements the leader leaves open, RMSE 0.082
  with last errors and 0.285 without. `check_lean_laws.py` 365/365 from standard axioms, 51 law
  pairs consistent.
- [x] The rival operator arbiters record their batches since the same day (record above), and the
  evidence start got its Lean statement.

<a name="welford-2026-12-21"></a>

## Running moments and the statistical stop (2026-12-21)

- [x] `Trech.Methods.Welford` (13 declarations, `statistics.welford_moments`): over any list of
  tallies Welford's update yields the count, `mean · n = Σx` and `M2 = Σ(x − mean)²`, so
  `M2 ≥ 0` and both are invariant under permutation; `M2 = 0` exactly when all tallies equal
  the mean. The stop `meets` (at least `minEvents` and 2 events, `M2 > 0`,
  `M2/(n(n−1)) ≤ target² mean²`) is `relativeStderr ≤ target` for a non-negative target; a
  constant run never meets it, a stop has a non-zero mean, and `latch_needed` shows on 1, 3, 30
  that meeting is not monotone. No Mathlib statement had a running update or a finite sample
  form (its `variance` is measure-theoretic).
- [x] Finding and fix: `oldRule_meets_constant` showed the old stop ending a run whose first
  `minEvents` tallies were equal, with an error of exactly 0. That is common for 0/1 tallies:
  of 4,000 seeded Bernoulli(0.95) runs with 30 minimum events, 886 began with 30 equal values.
  `PrecisionTarget::observe` now also needs `m2_ > 0`; no run in the same sample stops without
  spread. Classic sources cite the module (`PrecisionTarget`, `OnlineEventStats`).
- [x] Checks: `welfordPairs` in `test_formal_laws` (8 checks, all pass): two-pass mean and M2
  on 40 lists offset by 1000, the shuffled order, the relative error formula, 200 equal tallies,
  the latch, and the Bernoulli count. `check_lean_laws.py` 350/350 from standard axioms;
  CTest `trech_formal_laws`, `trech_formal_law_pairs`, `trech_precision_target` and
  `trech_adaptive_precision` pass.

<a name="detailed-balance-2026-12-21"></a>

## `ctx.react` detailed balance (2026-12-21)

- [x] `Trech.Methods.DetailedBalance` (`transition.detailed_balance`, role `method_property`),
  paired with `detailedBalanceAcceptance` and the balance pass of `DiscreteTransition::react`
  (`src/ml/DiscreteTransition.cpp`). `acceptance L = min 1 (exp L)`; `acceptance_reverse`
  (`acceptance L = exp L · acceptance (-L)`, the log form the engine reads), `pair_balance` (equal
  attempt odds `a` from both states), `accepted_sum_le_one` and `fired_eq_accepted` (the engine's
  rebuilt event hazard is the accepted sum, so a channel fires with exactly attempt ×
  acceptance), `kernel_row_sum`, `stationary` and `metropolis_stationary` (a finite chain whose
  moves balance and that stays put otherwise keeps `π`), and `unequal_attempts_break`. Mathlib
  searched first (`lean_mathlib_search.py "IsReversible|detailed.?balance|Metropolis|reversible"`):
  it has the measure form `ProbabilityTheory.Kernel.IsReversible.invariant` and no finite
  real-matrix form or Metropolis acceptance, so `stationary` is stated directly
  (`Finset.add_sum_erase`, `Finset.mul_sum`). Lean audit 337/337 from standard axioms.
- [x] Conformance in `tests/test_formal_laws.cpp` (`detailedBalancePairs`): the identity on 801
  log ratios in [−50, 50] (2.2e-16 relative) and the non-finite cases (NaN and −∞ accept
  nothing, +∞ accepts; classic only). A six-level ladder with irregular `ln π` (0, −0.7, −0.9,
  −2.1, −2.4, −3.6) through `react` in the uniform interface (one learned hazard 0.8): every rung
  balances to 2.8e-17, each reported odd is `0.4 · acceptance(L)` to 5.6e-17, no row sums above
  1, and pushing `π` through the step's own kernel returns `π` to 1.7e-18. Engine path: 5,000
  elements all started on level 0, 150 seeded `react` steps, the top closed by `L = −∞`. The
  occupancy (0.464, 0.226, 0.195, 0.062, 0.040, 0.014) matches `π` (0.467, 0.232, 0.190, 0.057,
  0.042, 0.013) within 0.006, against 5σ = 0.035. Negative controls fail as they must: direct
  hazards 0.5 up / 0.3 down unbalance the rungs (0.099), and declared ratios of 0 relax to a flat
  occupancy (0.30 from `π`). Debug cost under 1 s of the 24 s test.
- Residual (queued P3): balanced channels under the weighted and direct interfaces are not
  checked for equal attempts; the occupancy check is synthetic, not the gas compression run.

<a name="frozen-arbiter-2026-12-14"></a>

<a name="unseen-prior-2026-12-16"></a>

## Unseen prior of a restored arbiter (2026-12-16)

- [x] `Trech.Methods.Unseen` (`arbiter.unseen_prior`, role `method_property`), paired with
  `unseen` in `MethodArbiter::step`. The per-element choice is modelled as the engine computes
  it: `leaderChoice` (prior before evidence or where unseen, else the leader order's first),
  `learnedChoice` (best predicted error unless none or unseen, then the hysteresis `keep`) and
  `choice` (learned under the learned policy). Sixteen declarations: `IsUnseen` (restored, a
  law, every law remote), `choice_unseen` (the prior under either policy, whatever the leader,
  errors and hysteresis), `choice_unseen_fresh` and `choice_unseen_evidence_free` (as an
  arbiter with no evidence), `unseen_selects_lower_median` and `unseen_selects_within` (through
  `Trech.Methods.Prior`), `unseen_needs_restore`, `near_law_not_unseen`, `no_law_not_unseen`,
  `unseen_iff_counts` (the engine's `remoteLaws == laws` is the subset test;
  `Finset.eq_of_subset_of_card_le`) and `rule_changes_choice` (without the rule the learned
  policy takes its best remote law; `decide`). Mathlib searched first (`lean_mathlib_search.py
  "unseen|remote|evidence.free|out.of.support"`: nothing). Lean audit 323/323 from standard
  axioms.
- [x] Conformance in `tests/test_formal_laws.cpp` (`unseenPriorPairs`): the frozen test's
  arbiter (50 calls on x in [0, 1]) restored frozen and learning on 12 held-out calls to x = 1.6.
  Unseen: 396 of 1,152 elements (frozen) and 33 (learning: it learns the far contexts, so their
  laws stop being remote), none inside the learned support. On all 429 the choice is the
  independently computed lower median, `learned` is 0 and the choice equals an arbiter with no
  evidence on the same batch (0 error). The trained arbiter flags none of 1,152 elements unseen,
  and on the 396 it chooses by its remote laws, away from the prior (the negative control fails
  as it must, max difference two method indices). The build embeds a hash of the formal
  sources: a new Lean file needs `cmake build/dev` before `trech_formal_laws` passes.
- Residual (queued in the law inventory): synthetic only; a recorded field deployment does not
  export its per-call arbiter batch.

## Limited exchange (2026-12-16)

- [x] `ctx.interact` `bounds: "limit"` scales each pair's exchange by `min` of its receiver's gain
  allowance and its giver's loss allowance (Zalesak). Five declarations in
  `Trech.Methods.PairInteraction` (law `pair.limited_exchange_keeps_bounds_and_total`):
  `limited_receipts_sum_zero` (pairs over members of a finite population, one factor per pair:
  receipts sum to zero, via `Finset.sum_comm` and `Finset.sum_ite_eq`), `limited_gain_within_room`
  and `limited_loss_within_room` (nonnegative factors, at most the allowance `R` on the
  contributions in that direction, `R` times the incoming total within the room `Q`: the net
  receipt is within `Q`; `Finset.mul_sum`, `Finset.sum_le_sum`), `within_upper_bound` and
  `within_lower_bound` (`div_le_iff₀`, `le_div_iff₀`). Mathlib has no flux-limiter result to reuse.
  Conformance in `trech_formal_laws`: the plain exchange's links with the first member at its
  upper bound give `{4, 3.59, 1.41}` exactly (`pair.limited_exchange_keeps_bounds`) and keep the
  total (`pair.limited_exchange_conserves_total`); the clamped version is the existing negative
  control. Rounding: the engine still clamps after limiting, which can move a member by rounding.
  328 theorems.

## Capacity-weighted exchange (2026-12-16)

- [x] `ctx.interact` fields may name a per-element `capacity`: the engine accumulates the
  exchanged quantity (capacity × field) with opposite signs and each member divides its net
  receipt by its own capacity. `capacity_exchange_preserves_weighted_sum` states it for one pair
  with nonzero capacities, `capacity_receipts_preserve_weighted_sum` for a population whose
  receipts sum to zero (Mathlib's `field_simp`, `Finset.sum_add_distrib`). Conformance in
  `trech_formal_laws`: capacities 2, 5 and 0.5 on two links sharing a member give the exact
  states (`pair.capacity_weighted_exchange`, 1.1e-16) and keep the weighted total
  (`pair.capacity_conserves_weighted_total`, 1e-15 relative); exchanging the field itself with the
  same capacities changes it (negative control, 3.7e-2). Bound clipping is outside the theorem, as
  for the plain exchange; the process binding's `energy_balance` catches it at the step.

## Frozen arbiter (2026-12-14)

- [x] `Trech.Methods.Frozen` (`arbiter.frozen`, role `method_property`), paired with
  `MethodArbiter::fromState`, `stepUntraced` and its `frozen` guards. An arbiter is a choice
  `select s b` and an update `learn s b r`; a call chooses, then learns unless frozen. Fifteen
  declarations: `selections_append` and `select_before_reference` (either mode: a call chooses
  from the state earlier calls left and its own batch, never its reference), `run_frozen`,
  `frozen_invariant` and `frozen_gate` (a frozen run keeps the state, so the gate
  `PolicyGate.Open`, the leader and the laws stay restored), `selections_frozen` (each call's
  choice is the restored state's choice for it alone), `selections_frozen_reference_free`,
  `selections_frozen_perm` (Mathlib/core `List.Perm.map`) and `selections_frozen_history_free`,
  and `learning_reference_dependent` (a learning score that adds each reference chooses
  differently on the second call when only the first reference differs; `decide` over `ℤ`).
  Mathlib was searched first (`lean_mathlib_search.py "frozen|prequential"`: nothing). Lean
  audit 305/305 from standard axioms. `tests/test_formal_law_pairs.py` now accepts a
  `structure` declaration.
- [x] Conformance in `tests/test_formal_laws.cpp` (`frozenArbiterPairs`): an arbiter trained 50
  calls, restored frozen on 24 held-out calls with swapped accuracies, contexts to x = 1.6
  (792 of 2,304 elements unseen) and `mid` abstaining on part of every third call. The policy
  stays `learned_domains` and the leader `mid`; the exported state is unchanged after every
  call; 611 selections change between calls; every call matches a fresh restore on that call
  alone, other references (the `right` prediction on even calls, none on odd calls) and the
  reversed order give identical selections, learned and unseen flags (6,912 values each); a
  learning restore's first call matches the frozen one; two learning restores given the two
  reference sets diverge on 1,626 elements (the negative control fails as it must). Identical
  in Debug and Release.
- [x] Policy gate residual closed: the arbiter's per-call `report` carries `policy_sq` and
  `policy_floor` (emitted under `ctx.evolveField`'s `arbitration`), and `policyGatePairs`
  checks the floor, the totals step and the score step with 0 error (the floor term moved a
  call's log ratio by up to 5.8e-10).
- Residual (queued in the law inventory): the conformance is synthetic. A recorded field
  deployment does not export its per-call arbiter batch, so the call-alone check cannot run on
  the lamp or the furnace yet.

<a name="policy-gate-2026-12-09"></a>

## Policy gate (2026-12-09)

- [x] `Trech.Methods.PolicyGate` (`arbiter.policy_gate`, role `method_property`), paired with
  `arbiterAppliesLearnedPolicy`, now a named function in `MethodArbiter.hpp` (the selection is
  the same expression). Nine declarations: `logRatio` and `Open` (the gate), the excess bound
  for one step and over runs (`excess_step_of_open`, `excess_le_last_call`,
  `excess_le_last_call_of_open`), the score bound (`score_ge_last_call`, strict for `λ > 0`), and
  the two counterexamples showing neither score suffices alone. Mathlib was searched first
  (`lean_mathlib_search.py`: no moving-average or gated-policy statement). Lean audit 290/290
  from standard axioms.
- [x] Conformance in `tests/test_formal_laws.cpp` (`policyGatePairs`): the rule on 20,000 random
  inputs (NaNs keep the leader); an arbiter whose methods swap accuracy at call 40, where the
  learned policy ran on exactly the 75 calls the gate allowed for the state exported before
  each call and the gate closed once after the swap; both totals and the score follow
  `λ s + x` (2e-16 and 6e-10); 77 calls run with `R ≤ L` within their own excess; 78 calls run with
  `S > 0` at least their ratio.
- Residual closed 2026-12-14: the report exports `policy_floor`, and the score step is checked
  exactly ([record](#frozen-arbiter-2026-12-14)).

<a name="reaction-enthalpy-accounting-2026-12-08"></a>

## Reaction enthalpy accounting (2026-12-08)

- [x] `Trech.Methods.ReactionEnergy` (`process.reaction_energy`, role `invariant`), paired with
  `js/trech_process_operators.js`, the first JS process contract with a Lean pair. Six theorems:
  `identify_enthalpy` (under bind's shared-delta rule the channel found from a fired channel's
  delta carries its enthalpy, so indistinguishable channels book the same energy),
  `identify_none` (no channel is a no-op, so an unchanged element books nothing),
  `coupled_element`/`coupled_total` (a thermal step accepted against `-absorbed/dt` keeps
  chemical plus thermal energy within the element tolerance and the population within the summed
  tolerance; Mathlib `Finset.abs_sum_le_sum_abs`, `Finset.sum_le_sum`), `element_budget_total`
  (element budgets imply the population budget) and `net_eq_uptake_sub_released` (Mathlib
  `max_zero_sub_eq_self`). Mathlib was searched first (`lean_mathlib_search.py`); nothing
  states the accounting itself. Conformance in `tests/test_formal_laws.cpp`
  (`reactionEnergyPairs`): 64 planned cells, exact booked enthalpies, zero for unchanged cells,
  the coupled total within `1e-12` relative of the gross exchange (a dropped cell fails on
  purpose), net = uptake − release within `1e-12`. Lean audit 281/281 from standard axioms.
- Residual (queued in the law inventory): a recorded run of a scenario that declares the
  contract does not exist yet (no scenario declares it). Since 2026-12-09 `ctx.react` names
  each element's fired channel and the classic side books it; `identify_enthalpy` now covers
  the delta fallback and shows it books what the named path books.

<a name="shallow-water-equilibrium-2026-12-05"></a>

## Shallow-water equilibrium (2026-12-05)

- [x] `Trech.Methods.ShallowWater` (`lattice.shallow_water`), with the new free-surface field
  method `lattice_shallow_water` ([lattice record](../lattice/ROADMAP.md#2026-12-05--free-surface-shallow-water-lattice)).
  Over the D2Q9 table of `Trech.Methods.VelocitySets` (the kernel's direction order), Zhou's
  equilibrium written as five coefficient tables: depth, momentum and flux moments
  (`feq_depth`, `feq_momentum_*`, `feq_flux_*`), the third moments `h uₓ` and `h u_y / 3`
  (`feq_third_xxx`, `feq_third_xxy`), the force term (`force_sum`, `force_moment_*`), the
  zero-momentum source (`source_*`), the nudge (`nudge_depth`, `nudge_momentum_x`), the step
  rescale (`rescale_depth`, `rescale_momentum_x`, as a hypothesis on the populations' depth and
  momentum) and the rest populations (`rest_nonneg` for g h ≤ 6/5, `rest_negative` above). Every
  sum is a concrete nine-term identity (`simp [Fin.sum_univ_succ]`, `ring`); no Mathlib lemma
  states lattice Boltzmann moments.
- [x] `shallowWaterPairs` (`trech_formal_laws`): the kernel's table against the Lean table, 200
  random equilibria (every moment within 3.6e-15), one forced step and one source step of a
  uniform 9 × 9 box, a nudge and a rescale of a moving state, and the rest populations at
  g h = 1 with a negative control at 1.3.
- [x] 258/258 theorems use only the standard axioms (`check_lean_laws.py`, Lean `v4.37.0-rc2`,
  Mathlib `f32678fb`).
- Not stated: the Chapman–Enskog step from the third moment to the longitudinal viscosity (the
  kernel test measures it to 0.1 %), and that free-slip specular streaming in a box is a
  permutation (the kernel test checks the volume to 1e-15).

<a name="learned-policy-hysteresis-2026-12-05"></a>

## Learned-policy hysteresis (2026-12-05)

- [x] `Trech.Methods.Hysteresis` (`arbiter.learned_hysteresis`), queued with the median prior.
  Over any candidate type, with predicted log errors `p`, best `a`, leader `l` and margin `μ`:
  `select` is `a` when `p a + μ < p l`, else `l` (`select_eq_or`); it is never predicted worse
  than the leader (`select_le_leader`); leaving needs an advantage above `μ`
  (`advantage_of_leave`, `leave_strictly_better`); `μ = 0` gives the lowest predicted error
  (`select_zero_margin`); a kept leader is at most `μ` worse (`regret_le_margin`), and
  `keeps_worse` gives an instance ({0, ½}, `μ = 1`); a larger margin never leaves where a smaller
  one stays (`leaves_antitone`, `stays_of_large_margin`); `margin = √(v a + v l)` is monotone,
  at least each learner's RMSE, and zero exactly for zero variances; the engine's raw-error best
  stays best in log units (`best_log`). Mathlib has no such rule; the proofs use
  `Real.sqrt_le_sqrt`, `Real.sqrt_eq_zero'` and `Real.log_le_log`.
- [x] The engine's rule is now `arbiterLeavesLeader` (same expression; selections unchanged),
  and `MethodArbiterResult::errorVariance` reports the variances used. `hysteresisPairs`
  (`trech_formal_laws`): 20,000 random inputs agree with `select`, including the engine's
  scope (an infinite variance or a NaN keeps the leader); on 7,040 learned-policy cells of a
  three-method arbiter the selection equals the rule recomputed from the reported values, and
  a rule without the margin disagrees (negative control).
- [x] 275/275 theorems use only the standard axioms (`check_lean_laws.py`, Lean `v4.37.0-rc2`,
  Mathlib `f32678fb`).
- Found: the margin was the spread of single-element log errors, so on noisy elements it kept
  most cells on the leader (realized RMSE 0.0451 against 0.0350 without it). Fixed the same day
  in the engine (the margin is now the standard error of the predicted means; realized 0.0349);
  the theorems hold for any margin and did not change. See the
  [inference record](../inference/ROADMAP.md#learned-policy-hysteresis-2026-12-05).

<a name="median-prior-2026-12-05"></a>

## Median prior (2026-12-05)

- [x] `Trech.Methods.Prior` (`arbiter.median_prior`), queued with the scalar increments. Over
  any linear order, through the rank of a value among the distinct predictions: the lower median
  is unique (`rank_lt_rank`, `lowerMedian_unique`) and one of the predictions
  (`lowerMedian_within`); one more value raises a rank exactly when it lies below
  (`rank_insert`), so the new prior is at most one place from the old (`newMedian_rank_near`),
  and the old stays exactly when the new value is below it with an even count or above it with
  an odd one (`median_stays_iff`). `moves_without_selection` (by `decide`): {1, 2, 4} gives 2,
  adding 0 gives 1. Mathlib has no order-statistic median (its `median` is a simplex's); the
  counting reuses `Finset.filter_insert`, `Finset.card_insert_of_notMem` and
  `Finset.card_lt_card`.
- [x] `priorPairs` (`trech_formal_laws`): 1,000 elements of fresh `MethodArbiter`s with 2–6
  random distinct candidates, then one more. The selected rank, the one-place move and the
  stay rule hold exactly; a repeated prediction leaves the prior unchanged (one vote); the prior
  moved without selecting the new candidate on 352 elements.
- [x] 238/238 theorems use only the standard axioms (`check_lean_laws.py`, Lean `v4.37.0-rc2`,
  Mathlib `f32678fb`).

<a name="scalar-increments-2026-12-05"></a>

## Scalar increments (2026-12-05)

- [x] `Trech.Methods.AddScalar` (`lattice.add_scalar`), the reconstruction queued after the
  neighbour-set law. `Lattice::addScalar` adds `w_q δ` to each population of a cell: the cell's
  scalar rises by exactly `δ` (`addScalar_value`), its flux is unchanged (`addScalar_flux`), and
  its second moment gains `cs2 δ` on the diagonal (`addScalar_second`). The increment is the
  advected equilibrium of `δ` at rest (`addScalar_rest_equilibrium`). So at a velocity `u` the
  kept flux deviates from the shifted equilibrium flux `(v + δ) u_a` by the old deviation minus
  `δ u_a` (`addScalar_flux_lag`), and one collision multiplies that by `1 − ω₋`
  (`next_flux_deviation`, composing with `Trech.Methods.Advect.scalarTRT_flux`). Totals change
  by the summed increments (`addScalar_total`) and two nudges compose (`addScalar_compose`).
  Mathlib supplies only the sum algebra (`Finset.sum_add_distrib`, `Finset.mul_sum`); no
  statement about lattice moments exists there.
- [x] Reading for the field methods: a lattice nudged to a reference keeps its own flux, so on
  the convective lattice the nudged scalar is carried by the flux it had, not by
  `(v + δ) u`, for about `1/ω₋` steps. This is the "keep its own structure" behaviour the source
  comment intended, now stated.
- [x] `addScalarPairs` (`trech_formal_laws`): D2Q5 and D3Q7 periodic lattices advected at a
  non-uniform prescribed velocity for 7 steps, then nudged by random increments. Scalar within
  4.4·10⁻¹⁶, flux within 5.6·10⁻¹⁷, total within 2.8·10⁻¹⁴, two nudges against one within
  4.4·10⁻¹⁶. Negative control: the kept flux is not the rebuilt equilibrium flux (differences
  up to 0.20). `Lattice::scalarFlux` (new, const) reads the first moments.
- [x] 228/228 theorems use only the standard axioms (`check_lean_laws.py`, Lean `v4.37.0-rc2`,
  Mathlib `f32678fb`, the pinned commits).

<a name="neighbour-set-conservation-2026-12-04"></a>

## Neighbour-set conservation (2026-12-04)

- [x] `Trech.Methods.NeighbourSet` (`field.neighbour_set_conservation`): the four pair
  functions of `neighbour_set_operator` are antisymmetric (`basis_antisymm`,
  `absBasis_antisymm`); with symmetric conductances the pooled terms of all cells cancel
  (`pooled_total_zero`), so one readout shared by every cell keeps the volume-weighted total
  of a closed field (`pooled_flux_total_zero`). `scaled_can_change_total` is the
  counterexample for a cell that scales its own pooled terms (the φ of a relaxing cell).
  No Mathlib statement covered the antisymmetric double sum.
- [x] `neighbourSetPairs` drives the registered method with a restored law using all four
  pair terms: an irregular four-cell network keeps its total within `1e-14` relative,
  swapping two cells negates the increments exactly, and a relaxing cell fails on purpose.
- [x] 219/219 theorems use only the standard axioms (`check_lean_laws.py`, Lean `v4.37.0-rc2`,
  Mathlib `f32678fb`).

<a name="overlap-projection-2026-12-04"></a>

## Overlap projection (2026-12-04)

- [x] `Trech.Methods.Projection` proves that projected means change by the weighted
  correction and reach the reference on an aligned grid. Its shared-cell example
  exhibits a finite residual after one nudge. `projectionPairs` exercises the registered
  conductive lattice with aligned, staggered, missing and already-matching references.
  The C++ method reuses its last projection and skips updates when all corrections vanish.
- [x] Updated the Lean and Mathlib pins to `89f7d2bf` and `f32678fb`. Refreshed the
  Lake manifest and cache for `v4.37.0-rc2`. All 214 theorems use only the standard axioms.
  A 200-event Geant4 Compton run recorded `lean_status: "audited"` with that report.

<a name="every-step-energy-balance-2026-12-02"></a>

## Every-step energy balance (2026-12-02)

- [x] `analytic.stepEnergyBalance: true` (conditionally serialized; round trip in
  `test_config_roundtrip`) grades `E_pre + Q = E_post + sum T_i + deposit` on every recorded step
  of every generation. `energy_balance::stepAccount` (`include/trech/sim/EnergyBalance.hpp`,
  Geant4-free) forms `Q` from electron-flavour lepton number (atomic electrons), the hadronic
  target nucleus, a residual nucleus for baryons and charge that left as no track, and nuclear
  masses (`G4NucleiProperties`); a stopped particle removed without replacement stays in the
  medium, and a particle removed with kinetic energy and nothing else is reported
  (`removed_with_kinetic_energy`). `SteppingAction` reads each step; `StepBalanceTally` (a
  `G4VAccumulable`) merges per process across workers. Run end writes the scores'
  `step_energy_balance` block and two engine checks: `energy.step_balance_all` (strict `1e-12`
  relative) and `energy.step_balance_hadronic` (each step at its model's
  `GetFatalEnergyCheckLevels`, Geant4's own re-sampling rule; `max_abs_error` in MeV).
- Measured on 30-event water runs: every non-hadronic step closes to ≤ `1.6e-16` relative for
  gamma (1, 20 MeV), e-, e+, neutron (20 MeV, 0.1 keV), proton, pi-, mu- and alpha beams;
  hadronic steps to ~`5e-10` MeV except pion/muon capture at rest (~0.17 MeV, within Geant4's
  levels); `conv`/`annihil` release `2 mₑc²` exactly. A first version that treated a stopped
  electron as gone, read G4Decay's stale post-step energy, and graded hadronic steps at `1e-12`
  produced false violations; each rule above comes from one of those measurements.
- Verification: `trech_formal_laws` (`stepAccountPairs`: conversion, annihilation, ionisation,
  stopped electron, neutron killer, sub-threshold elastic recoil, n + p → d + γ, and negative
  controls), new CTest `trech_step_energy_balance` (8 checks incl. observation-only scores and a
  two-worker merge), `trech_config_roundtrip`. Residuals queued above.

## Run-level non-finite steps (2026-11-30)

- [x] Decision for the P3 item: yes to both. `HookDispatchReport::nonFiniteStepCount` sums each
  dispatch's `ctx.evolve`/`ctx.interact` `nonFiniteSteps`; `TrechRunAction` accumulates it across
  worker threads (a `G4Accumulable`) and adds the `onInit` tally, and the run writes
  `hook_non_finite_step_count` to provenance and scores **only when non-zero**, so unaffected
  runs keep byte-identical records (config hashes never involved: it is not config). Lab
  scripts carry it in their init tally the same way. The first such step of a runtime writes one
  `warn` trace record (on stderr when tracing is off) naming the call and hook.
- [x] Tests: `trech_js_runtime` dispatches an `onRunEnd` whose `ctx.evolve` holds a NaN element
  (report count 1; the finite `onEventEnd` reports 0) and the warning prints once;
  `trech_provenance_writer` checks the key is absent at 0 and written at 4.
- Not covered: no committed scenario takes a non-finite step today, so no recorded run carries
  the key yet.

## Timestep choice (2026-11-30)

- [x] `Trech.Methods.Timestep` (law `lattice.timestep_choice`): `flowTau`,
  `flow_tau_viscous`, `flow_tau_range`, `mach_bound`, `prandtl_kept`, `conductive_tau`,
  `conductive_roundtrip`. Mathlib searched first (only the order lemmas `le_div_iff₀` and
  `div_le_iff₀` used). Audit 210/210.
- [x] Conformance (`timestepPairs`) through the registry: 18 `lattice_convective` builds over
  ν ∈ {1e-7, 1e-6, 1e-4} m²/s, κ ∈ {1e-7, 1.4e-7, 1e-5} m²/s and gravity 0 or −9.81 m/s² (9
  viscous-limited, 9 Mach-limited): τ in (½, 2], exactly 2 when viscous-limited, Mach bound
  held, lattice Prandtl number equal to κ/ν within 7e-14 relative. Nine `lattice_conductive`
  builds over `conductiveTau` ∈ {0.51, 1, 3}: τ₋ equal to it exactly and κ dt/dx² equal to D
  within 1.1e-16. Negative control: τ = 2 fails for the Mach-limited builds (off by up to 1.5).
- [x] Engine: comments tie the hard-coded `3`, `1/3` and `0.25` to the proved D3Q19/D3Q7 tables;
  no behaviour change.
- Not covered: the twin lattice (coarser cell, so its own dt) and the buoyancy coefficient
  conversion `β g dt²/dx`.

## Relaxation rates (2026-11-30)

- [x] `Trech.Methods.Rates` (law `lattice.relaxation_rates`): `damps_iff`, `rate_of_tau`,
  `paired_tau`, `paired_rate`, `magic_product`, `scalar_tau`, `scalar_rates`,
  `default_scalar_plus`, `diffusivity_roundtrip`, `viscosity_roundtrip`, `edge_undamped`.
  Mathlib searched first (no TRT rate lemmas; `abs_lt`, `div_lt_iff₀`, `div_mul_cancel₀` used).
  Audit 204/204.
- [x] Engine: `Lattice` refuses any computed rate outside (0, 2) (an `invalid_argument`, which
  the field methods record as a construction failure) and exposes `relaxationRates()`. Found
  while stating the law: a scalar diffusivity below about 1.8e-17 made the default magic 0/0
  and both scalar rates NaN or 2.
- [x] Conformance (`ratePairs`): 360 lattices over τ, Λ, D and the scalar magic: all 1,440 rates
  in (0, 2); magic product within 1.8e-15; default ω₊ exactly 1 (120); D recovered within
  1e-13 relative for D ≥ 1e-3 (1.5e-5 at D = 1e-12, measured); D = 1e-18 and Λ = 1e308 refused.
  Negative control: the unguarded default ω₊ at D = 1e-18 is NaN.
- Not covered: whether the rates give the intended viscosity and diffusivity in the continuum
  limit (a Chapman–Enskog statement), which needs an asymptotic expansion Lean does not have here.

## Velocity-set moment tables (2026-11-30)

- [x] `Trech.Methods.VelocitySets` (law `lattice.velocity_set_moments`): `LatticeSet`, the
  tables `d2q9c/w/o`, `d3q19c/w/o`, `d2q5c/w/o`, `d3q7c/w/o`, the theorems `d2q9`, `d3q19`,
  `d2q5`, `d3q7`, the negative `d3q7_not_third`, and the corollaries `d2q9_guo_step`,
  `d3q19_guo_step`, `d2q5_advEq_moment`, `d3q7_advEq_moment`. Mathlib searched first (no
  lattice velocity sets); the proofs are `fin_cases` and `norm_num` over the tables, and the
  opposites `decide`. Audit 193/193.
- [x] Conformance (`velocitySetPairs`): the engine's tables equal the Lean tables, read from the
  Lean file, bit for bit (47, 97, 27 and 37 entries including `cs2` and opposites). Changing one
  D2Q9 weight in the Lean file fails the check (tried, then reverted). Negative control: the
  engine's `checkVelocityMoments` rejects D3Q7 at `cs2 = 1/3` (error 0.083).
- Not covered: the fourth moments (isotropy needed for the Navier–Stokes limit of D2Q9/D3Q19).
  They are not a hypothesis of any current law, so they stay unstated.

## Nonphysical stop (2026-11-30)

- [x] `Trech.Methods.Stop` (law `lattice.nonphysical_stop`): `run`, `advance`,
  `advance_count_le`, `advance_state`, `advance_stopped`, `advance_resume_stopped`,
  `advance_full_iff` and `advance_add`, over any partial step `S → Option S`. Mathlib searched
  first (no lemma on iterating an `Option`-valued step with a count); the proofs are inductions
  closed by `simp` and `omega`. Audit 184/184.
- [x] Conformance (`stopPairs`): a periodic 8 × 6 D2Q9 flow coupled to a D2Q5 scalar with strong
  buoyancy (0.05) and flow τ = 0.51 stops after 153 of 5000 steps. A fresh box advanced 153
  steps holds the stopped populations bit for bit with the same peak Mach; its next step fails
  and changes nothing; resuming the stopped box completes nothing; 76 steps then the rest of the
  budget give the same state and count. Negative control: 57 of 144 `rho`/`ux`/`uy` values were
  overwritten by the failing collision.
- [x] Engine: `lattice_*` methods now report the failing step and the time of the last
  completed step (`in step k + 1 of n, after t = …`), not the start of the block.
- Not covered: the scalar-only `advanceScalarLattice` has no stop (queued in the
  [lattice roadmap](../lattice/ROADMAP.md#priority-queue)); floating-point overflow is part of
  the check only through `isfinite`.

## Coupled step order (2026-11-30)

- [x] `Trech.Methods.Splitting` (law `lattice.coupled_step_order`): `coupled`, `flowFirst_eq`,
  `scalarFirst_eq`, `gaussSeidel_differs_example` and `flux_velocity_sensitivity`. Mathlib
  searched first; the statements are definitional or one `ring` step and need no Mathlib
  lemma. Audit 178/178.
- [x] Corrected the queued wording: the scalar step does *not* read the flow's new velocity. It
  reads the half-step velocity `flowStep` records from the start-of-step populations, so the
  coupled step is simultaneous, not a sequential splitting. No engine change.
- [x] Conformance (`splittingPairs`): one coupled step on a periodic 8 × 6 D2Q9 flow and a D2Q5
  scalar with random rates, targets and constants, rebuilt from a flow-only step with the
  start-of-step forces and a scalar-only step with the recorded velocity: bit-identical (672
  values). The Gauss–Seidel variant differs by up to 0.013 (negative control), and its flux
  shift matches `ω₋ v (u′ − u)` within 7.5e-17.
- Not covered here: walls and Dirichlet links inside the coupled step; they are covered by the
  separate wall laws.

## Mean-reference buoyancy (2026-11-30)

- [x] `Trech.Methods.Buoyancy` (law `lattice.mean_buoyancy`): `buoyancy_sum`,
  `mean_buoyancy_sum_zero`, `total_force`, `steps_total_force`, `mean_shift`,
  `mean_buoyancy_shift`, `fixed_buoyancy_shift` and `fixed_reference_gains_example`. Mathlib
  searched first (only `Finset.sum_sub_distrib`, `Finset.sum_const` and `mul_div_cancel₀` were
  needed; Mathlib's `Finset.expect` has `expect_sub_distrib` but no centred-sum lemma, so the
  mean is kept as sum / card, as the kernel computes it). Audit 174/174.
- [x] Conformance (`buoyancyPairs`): a periodic 8 × 6 D2Q9/D2Q5 box heated by 1e-3 per cell
  step. With the mean reference its momentum after 400 steps is `steps × cells × base` within
  1.1e-13; one step with every scalar shifted by 0.75 gives a bit-identical flow; with a fixed
  reference the box gains the predicted `β (S_s − N r)` of every step within 1.1e-13, and the
  base-only prediction misses by 0.77 (negative control).
- [x] The rounding question of the cell-order mean is answered by measurement: the residual of
  `Σ (v_i − mean)` stays within the 1.1e-13 momentum tolerance over 400 steps, so no
  compensated mean is needed. No engine change.
- Not covered: boxes with walls, where streaming does not
  keep the box's momentum.

## Advection flux and exchange fraction (2026-11-30)

- [x] `Trech.Methods.Advect` (law `lattice.advection_flux`): `advEq_moment` (reusing
  `Trech.Methods.Force.wsum_dot` and `delta_dot`), `scalarTRT_flux` (from
  `Trech.Methods.Force.forcedTRT_moment` with a zero source), `flux_deviation`,
  `flux_rate_one` and `flux_total`. Audit 166/166.
- [x] Conformance (`advectPairs`): one step through `advanceScalarLattice` on 64 random D2Q5 and
  64 random D3Q7 cells with random velocities and constant sources: flux within 9.7e-17 of
  `J − ω₋(J − v u)`; at `ω₋ = 1` within 7.6e-17 of `v u`; assuming the flux is always `v u`
  misses by up to 0.035 (negative control). A periodic 16 × 12 blob advected at (0.07, −0.03)
  keeps its total flux at `u × total` within 2.1e-13 over 300 steps.
- [x] Explicit versus exact exchange fraction (was P3), measured on the default
  `lava_lamp --param engine_field_evolution=true` and `glass_from_sand` runs: switching the
  lattice to `1 − exp(−rate·dt)` moved `lattice_conductive`'s RMSE from 0.08643 to 0.08811 K
  (lamp) and from 74.627 to 74.802 K (furnace); arbitrated results were unchanged (the learned
  operator leads). The authored reference columns step their exchanges explicitly
  (`lava_lamp.js` adds `rate · (target − T) · dt`), so the explicit fraction is the like-for-like
  choice. Kept explicit, with the refusal above 1. Not committed: the exact-fraction variant.
- Not covered: the drift check covers a uniform velocity only (the buoyancy's net force is in
  [Mean-reference buoyancy](#mean-reference-buoyancy-2026-11-30)).

## Moving walls and the relaxation guard (2026-11-30)

- [x] `Trech.Methods.MovingWall` (law `lattice.moving_wall`): `streamWall_sum` (the wall terms are
  the only change of the total), `tangential_wall_no_mass` (via Mathlib's
  `Finset.sum_involution`), `feq_odd_part` (via `neg_dotProduct`; the wall term is the odd part of
  `Trech.Methods.Force.feq`), `wall_fixed` and `moving_wall_exchanges_example`. Audit 161/161.
- [x] `checkOddMoments` now also checks `w[opp k] = w k`, which `feq_odd_part` assumes; D2Q9 and
  D3Q19 pass exactly. The flow lattice's streaming note for moving walls now says they exchange
  momentum, and mass only where they move into or out of the fluid.
- [x] Conformance (`movingWallPairs`), on the engine's own `Lattice` (D2Q9, 8 × 8, τ = 0.8): a lid
  moving along and into the box changes the mass by the summed wall terms within 3.1e-13 per
  step over 200 steps, and ignoring them misses by up to 0.10 (negative control); a tangential lid
  keeps the mass within 2e-13; both walls and the fluid at U stay at (1, U, 0) within 1.1e-16
  over 500 steps; Couette flow settles on `U (y + ½)/ny` within 4e-16 (validation).
- [x] Unbounded relaxation fraction (was P3). Measured with a temporary print (not committed):
  the largest per-step fraction `rate · dt` is 0.030 on `lava_lamp` (`engine_field_evolution=true`)
  and 0.011 on `glass_from_sand`, both inside the law. `FieldMethods.cpp` now fails a lattice
  method whose fraction exceeds 1 in any cell, with a reason naming `Trech.Methods.Relax`;
  `test_field_evolution` covers it (a 1e6 /s exchange gives 312,500 and is refused while the
  arbitration goes on). Committed runs are unchanged because they never reach the bound.
- Not covered: curved or moving solids inside the fluid (only box walls have wall velocities);
  the explicit-versus-exact fraction choice (queued P3).

## Guo body force and relaxation source (2026-11-30)

- [x] `Trech.Methods.Force` (law `lattice.guo_force`): velocity directions `Q`, axes `D`, Mathlib's
  `dotProduct`. `guo_sum` and `guo_moment` (the forcing population has zero sum and first moment
  `g`), `feq_sum` and `feq_moment` (the second-order equilibrium carries `ρ` and `ρu`),
  `forcedTRT_sum`, `forcedTRT_moment` (general momentum `m − ω₋(m − P) + (1 − ω₋/2)G`),
  `forcedTRT_gain` (with the half-step velocity the gain is `G` for any rates),
  `no_halfStep_gain` and `guo_step` (the whole cell step). Hypotheses: lattice moments to second
  order, vanishing third moments and `c[opp k] = −c k`. Mathlib supplied `dotProduct`,
  `Finset.sum_comm`, `Finset.sum_mul_sum` and `Equiv.sum_comp`; nothing lattice-specific exists.
  Audit 148/148.
- [x] Engine hypothesis check: `formal::checkOddMoments`, recorded on every flow lattice as
  `lattice.flow.odd_moments` (citing `guo_step`) beside the existing moment, involution and
  streaming checks. D2Q9 and D3Q19 pass exactly. It adds one `law_checks` entry to flow-lattice
  runs and changes no physics, RNG, emits or config hash.
- [x] Conformance (`forcePairs`): one forced step on 64 random D2Q9 cells and 64 random D3Q19
  cells with random per-cell forces through `advanceLattice` (identity streaming, so the
  populations after the step are the collision output). Mass within 8.9e-16, momentum gain equal
  to `g` within 7e-17, recorded velocity equal to `(m + g/2)/ρ` within 2.1e-17; the uncorrected
  gain `(1 − ω₋/2) g` misses by up to 2.4e-4 (negative control). A periodic 8 × 6 D2Q9 + D2Q5 box
  with the convective coupling (buoyancy about the mean scalar plus a base force, 400 steps)
  gains steps × cells × base force within 1.1e-13.
- [x] `Trech.Methods.Relax` (law `lattice.relaxation_source`): `scalarSource_sum` (the collision
  plus `w_q · a` changes the cell's total by `a`), `relaxStep_sub_target`, `relaxStep_iterate`
  (`(1 − rate)^n` by induction with `Function.iterate_succ_apply'`), `relaxStep_between`,
  `relaxStep_dist_le`, `relaxStep_overshoot_example`, `relaxStep_diverges` and `sum_relaxStep`.
  Mathlib had nothing relaxation-specific. Audit 156/156.
- [x] Conformance (`relaxPairs`): 96 D2Q5 cells through `advanceScalarLattice` with identity
  streaming. One step with constants matches the formula within 2.4e-16; 60 steps without
  constants stay between the previous value and the target (5,760 values, 4.4e-16) and match
  `(1 − rate)^n` within 2.9e-15; rates in [0, 2) pass the target by up to 1.9 (negative control);
  a periodic 12 × 8 box's total changes by the summed source within 3.6e-15 over 50 steps.
- Not covered: moving walls (`wallTerm`) add momentum and mass by design and have no pair (next
  law); the per-cell force check covers single steps, the box only totals; the engine does not
  bound the relaxation fraction (queued P3).

## Walls and exact joint distance (2026-11-30)

- [x] `Trech.Methods.Wall` (law `lattice.dirichlet_wall`): `streamAnti` (pull streaming with
  anti-bounce-back links `-post (src l) + d l`), `streamAnti_sum` (the total after streaming is
  the post-collision total plus `d - 2 post` over the anti links), `streamAnti_closed`,
  `antiBounce_midpoint`, `antiBounce_fixed` and `wall_exchanges_example`. Mathlib supplied
  `Equiv.sum_comp` and `Finset.sum_filter`; nothing wall-specific exists there.
- [x] Conformance (`wallPairs`): a D2Q5 channel (10 × 3, periodic in y, walls at 1 and 3) built
  the way `LatticeContinuum` builds wall links and run through `advanceScalarLattice` for 4,000
  steps. Step balance within 7.1e-15, collision conservation within 7.1e-15, 1,656 midpoints
  exact, the negative control misses a 1.5e-3 exchange, the channel settles on the exact linear
  profile within 3e-14, and a field equal to both walls holds within 4.4e-16.
- [x] Covered joint distance fixed (was P3). Measured first, on the five largest committed models
  with points near their centres: the early-stopping scan took 93–1,168 ns per call and the
  exact scan 185–1,338 ns (+90 to +210 ns), while the early stop overstated the nearest distance
  by up to 3.6 standardized units (65% of the radius). `coverageVector` now scans every centre;
  `scanAll_min`, `foldl_min_le_iff` and `scanAll_covered` cover the new scan, and
  `coverage.covered_distance_exact` replaced the negative control, which now shows the old
  first-covering distance (0.20 off at worst). Only reported values change: no decision reads a
  covered input's distance. Audit 139/139.
- Not covered: the linear steady state between two walls is checked, not proved; moving or flux
  walls have no pair.

## Withhold gate and cascade waits (2026-11-29)

- [x] `Trech.Methods.Withhold` (law `domains.withhold_extrapolated`): rows `Fin n`, targets
  `Fin t`, published values `Option ℝ` (`none` is NaN). `withhold_flagged`,
  `withhold_unflagged`, `withhold_idem`, `deploy_flagged` and `deploy_unflagged` (the applied
  value is the caller's own law exactly on flagged rows), `withheld_le_absent`,
  `absent_eq_withheld` (equal when every unflagged row has a prediction) and
  `absent_ne_withheld_example` (a model-less row is NaN without being flagged). The Mathlib
  search found nothing specific; the proofs use `Finset.card_le_card`. Audit 131/131.
- [x] Conformance (`withholdPairs`): two learners on the same 60 drifting batches (two targets;
  from call 40 half the rows lie outside the trained envelope), one withholding. 154 flagged
  rows publish NaN for both targets and both standard deviations; 23,692 unflagged values match
  bit for bit; the returned and stored counts equal the flagged rows on every call; a second
  pass changes nothing; the applied value selects correctly on 23,600 values; the two learners'
  exported states (rows included) stay identical. Negative control: 354 rows have no
  prediction against 154 withheld.
- [x] Cascade stale reads fixed (was P3): `ScaleCascade::run` now treats a stage as ready only
  when its inputs are present and no unrun stage of its band still writes one of them, so a
  seeded or lower-band fact an in-band stage replaces is never read stale. The conformance
  `cascade.stale_read_negative_control` became `cascade.stale_read_waits` (both registrations
  give the producer-first result, bit for bit), and `cascade.in_place_updaters_negative_control`
  shows the order dependence that remains: two stages that each read and write one fact wait
  for each other, so the registered one runs first. Measured on the ten committed cascade
  scenarios (`--events 20`, predictive): every cascade ran and no stage was ever deferred, so
  their results are unchanged.
- Not covered: the greedy choice is still checked, not proved, producer-first (now under the
  weaker hypothesis that no band reads its own outputs through a cycle); in-place updaters
  remain registration-ordered, as before.

## Output transforms (2026-11-28)

- [x] `Trech.Methods.OutputLink` (law `model.output_link`): `exp_output_pos`, `decay_le_one`,
  `stableSigmoid_eq` (both branches equal Mathlib's `Real.sigmoid`), `stableSigmoid_mem` and
  `stableSigmoid_strictMono` (from Mathlib's `sigmoid_pos`, `sigmoid_lt_one`,
  `sigmoid_strictMono`, found by the search), `exp_log_roundtrip`, `sigmoid_logit_roundtrip`.
  Audit 123/123.
- [x] Conformance: a v2 identity model with an `exp` and a `sigmoid` output swept over −800..800
  and over 5,997 labels through the trainer's encodings (results in the
  [formal-laws guide](../../../docs/engine/formal_laws.md)). The check also requires the
  engine to refuse an overflowing `exp` output (903 values above 709.7) instead of publishing
  `inf`.
- [ ] Doubles: `exp` underflows to 0 below about −745, so an `exp` output can be published as 0,
  which is not positive. Tracked by the reals-vs-floats item (P3).

## Absent slots of a set model (2026-11-28)

- [x] `Trech.Methods.AbsentSlot` (law `set.absent_slot_coverage`): `fill_mean_zero`,
  `radius_nonneg`, `fill_mean_in_domain`, `fill_seen_in_domain`, `fill_seen_not_starved` (from
  `Domain.training_value_not_starved`), and the counterexamples `mask_unseen_out_of_domain`
  (pooled mean 3/4, slot training values {1}) and `mean_not_training_value` ({−1, 1}). The radius
  is the largest training |z|, as `train_surrogate.input_domain` measures it, and the lift
  trainer (`hierarchy.lift_np`) fills its training rows the way `GroupHierarchy::run` does.
  Audit 116/116 on the pinned Mathlib `348837d`.
- [x] Conformance (`trech_formal_laws`): every slot of the three lift fixtures filled as the
  engine fills it, through `coverageVector`. 180 mean-filled features, none out of domain; 14
  masks on slots training saw absent, all in domain and nothing starved on those slots. Of 11
  slots never trained absent, 10 masks are out of domain and one mean fill is starved
  (`cell.json` slot 0 charge). The check requires both counterexamples to occur.
- [x] Docs: the inference handbook, the group-lifting guide and the `GroupHierarchy.hpp`
  comment said absent slots never trip coverage; corrected (a one-cell block in `block.json`
  is flagged, which is the honest verdict). The handbook also said set operators fill slots
  with input means; they take the caller's values (the furnace fills zeros, as its trainer
  did).
- [ ] The 2026-11-28 `scripts/pull_lean.sh` moved Mathlib to `02a839b`; the `lake update` and
  cache fetch that a bump needs were not run, so the checkouts were returned to the committed
  pointers and the audit ran there. Bump in a change of its own (queued as P3).

## Lift lineage and weights (2026-11-26)

- [x] `Trech.Methods.Group` (law `group.lift_lineage`): `raise` (one level's flag rule: the
  group's own check or any flagged member), `liftFlag` (any depth), `liftFlag_iff` (a flag at
  any depth is a flagged base element under the group or a level's own flag),
  `flag_of_descendant`, `not_flag_no_descendant`, `liftFlag_false` and `liftFlag_no_local`.
  The same rule covers `valid`, `inDomain` and `starved`. Audit 109/109.
- [x] Classic side fixed: a group blocked by overflow or a blocked member skipped its lineage
  flags and reported `inDomain: true`, `starved: false` even with an out-of-domain or starved
  member. `GroupHierarchy::run` now sets both flags before blocking; inference counters still
  count evaluated groups only.
- [x] Weights (closes the P3 queued by the recursion record): `GroupHierarchy::run` refuses a
  non-finite or non-positive weight (`stopReason` and every level's `skipReason`
  `invalid_weight`), `ctx.lift` throws a `RangeError` naming the element, and
  `trech_torch.hierarchy.build_structure` raises `ValueError`. Measured first: no committed
  scenario passes `weight` to `ctx.lift` (`particle_observer_cascade` uses the default 1).
- [x] Conformance (`trech_formal_laws`): 3 fixture cases × 5 variants (three outliers, one
  overflowing cell, overflow plus an outlier in the same block): 4,560 element–ancestor pairs,
  129 flagged, none lost; 18 top checks with quiet upper levels exact. Reverting the engine fix
  fails three checks (3 blocked groups read in domain). Zero, negative and NaN weights refused.
  Regressions: `trech_js_runtime` (the `RangeError`), `trech_group_hierarchy_py` (the trainer).
- [x] Docs: the group-lifting contract and the inference handbook said no scenario uses
  `ctx.lift`; `particle_observer_cascade` does, corrected.

## Lift recursion to any depth (2026-11-26)

- [x] `Trech.Methods.Group` (law `group.lift_recursion`): `sum_members_comp` (two levels group
  a base element by its composed key, from Mathlib's `Finset.sum_fiberwise_eq_sum_filter`),
  `groupWeight_comp`, `groupMoment_comp` and `centroid_comp` (non-negative weights: a group of
  zero weight then has zero moment, so no nonzero-weight hypothesis is needed under Lean's
  `x / 0 = 0`). Any depth, as a list of keys over the base index type (the engine numbers a
  level's groups below its element count): `ancestor_unique`, `liftWeight_eq`,
  `sum_liftWeight`, `liftMoment_eq`, `liftPos_eq_centroid`, `sum_liftMoment` and
  `liftWeight_pos` (positive base weights leave no occurring group of zero weight, so the
  classic code never writes its NaN centroid). Audit 104/104.
- [x] Classic side unchanged; `GroupHierarchy.cpp` cites the theorems at the level loop.
- [x] Conformance (`trech_formal_laws`): the three-level fixtures and the explicit first level,
  268 groups over 18 levels. Each base element's ancestor is composed from the recorded
  parents; level weights equal the ancestor sums (2.8e-14 absolute), centroids from the
  second level up equal the base centroids (1.8e-15), all 804 position components are finite.
  Negative control: the unweighted mean of the lower centroids misses by up to 0.33.
- Not covered: zero or negative weights (refused since the lineage record above), and floating-point rounding (the
  recursion re-rounds every level; the checks bound it empirically).

## Per-feature domain and occupancy bins (2026-11-26)

- [x] `Trech.Methods.Domain`: `extrap_nonneg`, `extrap_eq_zero_iff` (with a non-negative
  tolerance, `extrapolation` is 0 exactly when every excess `|z| - radius` is within it, the
  `inDomain` verdict), `le_extrap`, `extrap_attained`, `extrap_mono`; `correct_spec` (numpy's
  one-bin correction of a guess at most one bin off gives a containing bin; no monotonicity
  needed), `bin_unique` (monotone edges) and `training_value_not_starved`.
- [x] Classic side fixed: the engine indexed bins by `(x - lo) / (hi - lo) * n` alone, which lands
  one bin up within about one ulp below an edge, while training counts with `numpy.histogram`
  (which corrects against its linspace edges). A training value there read as the next bin and,
  when that bin was empty, as starved. `GenericSurrogate::occupancyBin` now applies numpy's
  correction; `ArchitectureGenerator` (C++ trainer counts) and `validate_model.occupancy_bins`
  use the same rule. Exported models need no change.
- [x] Conformance (`trech_formal_laws`): 4,000 four-input samples, verdict, named inputs and
  extrapolation exact, scaling out never lowers it; 129,243 edge-adjacent and interior values
  over 3,000 ranges all in a containing bin, guesses never more than one off, the uncorrected
  index outside its bin on 13,393 (negative control); training values beside edges never
  starved, both empty bins flagged. `trech_occupancy_bins_numpy`: the engine's and validator's
  bins equal `numpy.histogram`'s on every sampled value.
- [x] Non-finite inputs (same day): a NaN input's excess never compared above the tolerance, so
  it read as in domain. The engine now names a non-finite input out of domain with infinite
  `extrapolation` and `maxStandardizedDeviation`; `nonfinite_out_of_domain` and
  `extrapN_eq_zero_iff` cover it (`Option ℝ` excesses, `WithTop ℝ` extrapolation). Conformance
  `domain.nonfinite`: NaN, `+∞` and `−∞` in each of four slots. Audit 94/94. The validator
  already treated NaN as outside the hull.

## Joint coverage scan (2026-11-25)

- [x] `Trech.Methods.Coverage`: `partialBreak_spec` (with non-negative terms the pruned sum is
  the full sum or lies between the best so far and it), `pruned_lt_iff`, `foldl_step_covered`,
  `scan_spec` (from a best above the radius the early-stopping scan is covered exactly when
  some centre's full distance is within it, and a starved scan's best is the minimum) and
  `covered_distance_not_min`. Audit 84/84.
- [x] Classic side unchanged; `GenericSurrogate.cpp` cites the pair at the joint check.
- [x] Conformance (`trech_formal_laws`, Debug and Release): 48 centres in 3D, 1,183 grid inputs
  (276 covered, 907 starved) against a full scan: verdicts identical, starved distances bit
  identical; covered distances differ from the minimum (negative control, 0.20 at worst).
- Not covered: a non-finite input's joint distance (a NaN distance never compares below the
  best, so the input reads as starved with an infinite distance). Since 2026-11-26 such an input
  is also out of domain per feature, so the verdicts agree.

## Cascade registration order (2026-11-25)

- [x] `Trech.Methods.Cascade`: a context maps fact names to optional values; a stage reads and
  writes declared facts and predicts only from what it reads (readiness included).
  `run_of_notMem`, `run_of_mem`, `run_comm` (disjoint writes, neither reads the other's),
  `runAll_move_front`, `runAll_perm` (two producer-first orders of a band agree, by moving the
  first stage of one order to the front of the other), `cascade_perm` (a permuted registration
  permutes each band's stages only, via `List.Perm.filter`), `rivals_order_matters` and
  `stale_read_order_matters`. No real arithmetic: every order evaluates the same models on the
  same inputs, so the agreement is exact in doubles too. Audit 79/79.
- [x] Classic side unchanged; `ScaleCascade.cpp` cites the pair at the band sort and states when
  the ready-stage choice is producer-first.
- [x] Conformance (`trech_formal_laws`, Debug and Release): nine `tanh` stages over nano, micro
  and meso with in-band and cross-band dependencies, registered in 240 orders: facts bit
  identical (2,640 values), every stage after its producers (2,160 checks); a seeded fact
  replaced in-band (stale read) and two rival writers each change the result (negative
  controls).
- Mathlib advanced to `348837d` and lean4 to `451d44e` in the same change (cache fetched; the
  earlier files compile unchanged).
- Not covered: that the greedy choice is producer-first (checked, not proved; it is not under a
  stale read, queued); rival arbitration at band end; `maxStages`/`targetOutputs` limits, which
  depend on order by design.

## Domain routing (2026-11-23)

- [x] `Trech.Methods.Route`: a routing tree of Boolean tests; `route_mem_ids`, `mem_region_iff`,
  `regions_disjoint`, `regions_cover`, `card_routed` (via `Finset.card_eq_sum_card_fiberwise`),
  `route_replace`, `split_keeps_other_rows` and `merge_keeps_other_rows`. Audit 71/71.
- [x] Classic side: `route` and the split's redistribution of buffered rows now call one
  non-inlined `goesLeft`, so a buffered row sits in the leaf a fresh copy of it is routed to
  (before, two loops computed the same dot product; the compiler was free to round them
  differently in an optimised build).
- [x] Conformance (`trech_formal_laws`, Debug and Release): 80 calls, 9 splits, 5 merges, 32,000
  rows; every check passes, and a negative control requiring every row to keep its domain fails
  on the 1,149 rerouted rows.
- Verification: Debug CTest 80/80; Release formal and learner tests 6/6. `glass_from_sand`
  (Release, budget pinned) emits and scores byte-identical before and after.
- Not covered (the reals-vs-floats item tracks it): the floating-point test itself (`direction · x ≤ threshold`), modelled as an
  arbitrary Boolean predicate; rows with a non-finite feature are not routed (domain `-1`).

## Relative tolerance in law records (2026-11-23)

- [x] `LawCheck.relativeTolerance` (C++) and `relative_tolerance` (JS records, read back by
  `__TRECH_FORMAL_RECORD`): set by `checkAgreement`, merged by maximum, written to `law_checks`
  only when nonzero so every other record keeps its bytes. Records of agreement checks with a
  relative bound (the Compton companion's `compton.edge_at_backscatter`,
  `attenuation.memoryless`) gain the field.
- [x] `trech_formal_laws` run-record section: two engine agreements merge to the larger bound, a
  bounds check has no field, and a JS Compton record carries `1e-15` through the runtime.
- Verification: Debug CTest 80/80.

## Attenuation at Geant4's coefficient (2026-11-23)

- [x] `memorylessAtCoefficients` (`include/trech/sim/AttenuationLaw.hpp`): survival memorylessness
  at each available `beer_lambert` check's Geant4 `μ` over ten cuts of its path; `RunAction`
  records it as the engine check `attenuation.memoryless` at run end. Observe-only; runs without
  a `beer_lambert` check keep their bytes.
- [x] Why the engine and not the companion: the companion runs before Geant4 builds its tables,
  so it cannot know `μ`.
- [x] `analytic_beer_lambert` family gate adds `engine_laws_recorded` and `engine_laws_hold`; a
  real Release run (μ = 0.01704/mm, 50 mm) passes 6/6 with a largest error of 5.6e-17;
  `trech_scenario_contracts` covers pass, a failed record and a missing record.
- Tests: `trech_formal_laws` (two coefficients, a split-sum negative control), Debug CTest.
- Known at landing: `checkAgreement` stored only the absolute tolerance; fixed the same day
  (record below).

## Band order (2026-11-23)

- [x] `Trech.Methods.Band`: a stage writes a set of working slots and adds rates, both computed
  from the working vector it reads. `apply_comm` (disjoint writes, neither reads the other's
  writes), `rateOnly_comm`, `foldRateOnly` (a rate-only band adds the sum of its rates),
  `rateOnly_perm` (any reordering, via `List.Perm.sum_eq`) and `order_matters` (a concrete
  assignment read by a rate). Audit 63/63.
- [x] Classic side unchanged; `StateEvolution.cpp` cites the pair at the band sort.
- [x] Conformance (`trech_formal_laws`, Debug and Release): two rate stages swapped are bit
  identical; three in four orders within `1e-15` (4.4e-16 seen, the float order of a
  three-term sum); two disjoint assigners swapped bit identical; an assignment read by a rate
  stage moves the result by up to 0.27 when swapped (negative control).
- Not covered: assignments across *different* bands (ordered by scale, not registration) and
  intermediates shared between bands, which the cascade item takes up.

## Non-finite steps counted (2026-11-23)

- [x] Decision for the P3 non-finite-rate item: count and report, never reject or repair. A NaN
  rate still yields a NaN state and an overflowing increment still lands on its bound (no
  behaviour change); `nonFiniteStep` (`ml/BoundedStep.hpp`) marks a step whose increment is not
  finite or whose result is NaN, and `ctx.evolve` and `ctx.interact` return the count as
  `nonFiniteSteps`. Rejecting would abort runs whose learned operator extrapolates; repairing
  would hide it.
- [x] Tests: `evolve.non_finite_steps_counted` (rate `1e308`, `dt` 10: both elements land on the
  upper bound of `[0, 1]`, the unbounded field goes to `-inf` and to NaN from `+inf`, count 4)
  and `pair.non_finite_steps_counted` (two links: count 2, the shared element's opposite rates
  cancel exactly before `dt` and it keeps its value) in `trech_formal_laws`; a finite
  `ctx.evolve` call reports `nonFiniteSteps: 0` at the JS boundary (`trech_js_runtime`).
- Verification: Debug CTest 80/80.
- Found in a Release (V8) build: `StateEvolution.cpp` and `PairInteraction.cpp` were not
  compiled with `-ffp-contract=off`, so `x + r·dt` fused into one FMA. That broke
  `evolve.bounded_step_within_bounds` and `evolve.unclipped_step_exact` by 1 ulp (failing in
  every optimised build since the bounded-step change; the Debug runs could not show it) and
  turned `inf − inf` into `inf`. Both sources are now pinned like the other engine ML sources.
  Release CTest 80/80, V8 focused set 4/4. Effect on `glass_from_sand` (Release, budget
  pinned): the physical state moved by at most 1 ulp (`mean_temperature_k`, once in 150
  frames); only the validation companion's field-evolution grading emits shifted further, as
  they already do between two runs of one binary. `lava_lamp` unchanged. No reference media
  regenerated.
- Queued: a run-level counter and trace warning.

## Decayed prequential scores (2026-11-23)

- [x] `Trech.Methods.Decay`: `decayed_eq_sum` (the fold of `s ← λs + x` is `Σ λ^(T−1−t) x_t`, by
  `Finset.sum_range_succ`), `decayed_mono`/`decayed_nonneg` (`λ ≥ 0`), `decayedMean_le` and
  `decayedMean_lt` (on shared calls a method no worse on every call ranks no worse, strictly
  with one strictly better weighted call and `λ > 0`, via `Finset.sum_lt_sum`), and
  `decayedMean_needs_common_calls` (a concrete inversion when the call sets differ). Mathlib has
  no moving-average statement. Audit 58/58.
- [x] Classic side routed through one function: `decayedUpdate` (`include/trech/ml/DecayedScore.hpp`)
  now advances every decayed `MethodArbiter` score (`ew_sq`, `ew_n`, `ew_log`, `ew_calls`, the
  policy score and totals, the error learners' uncertainty), with the same operations under
  `-ffp-contract=off`. `ctx.evolveField` selects its methods through this arbiter.
- [x] Conformance (`trech_formal_laws`): the fold over 120 values at four forgetting factors
  against the closed form (1.8e-14 seen); the arbiter's exported `ew_log`/`ew_calls` against the
  closed form of its recorded call RMSEs, exactly; a dominant method leads although the fallback
  is its rival; the abstaining case does not lead; an undecayed fold fails on purpose.
- Verification: Debug CTest 80/80; Lean audit 58/58; law pairs 15/15. `lava_lamp` and
  `glass_from_sand` (both select `ctx.evolveField` methods through the arbiter) byte-identical
  before and after with `TRECH_COMPUTE_BUDGET` pinned, apart from output paths and the formal
  source hashes.
- Closes the P3 "arbiter ranking across calls" item: the ranking preserves dominance on shared
  calls and nothing more. Queued: whether the leader should rank on shared calls.

## Learner gate and ridge split (2026-11-23)

- [x] `Trech.Methods.LeastSquares.split_le_parent_ridge`: with per-side ridge terms the split's
  error exceeds the parent's at a shared `β` by at most `(λL + λR)‖β‖²`.
- [x] `bicGate_iff` (`Real.log_lt_iff_lt_exp`) and `bicGate_rejects` (`Real.log_nonneg`): the
  gate is the threshold `S < S₀ exp(−pen/n)` and never accepts a split that does not lower the
  error. The gate moved into `bicSplitAccepted` (`ml/LeastSquaresStatistics.hpp`), the same
  expression. Audit 52/52.
- [x] Conformance: ridge bound on 9 cuts with the learner's per-side scale; the gate against the
  threshold on 60 grid cases (three exact-boundary cases skipped for rounding) and rejecting all
  15 non-improving ones.
- Verification: Debug CTest 80/80; Lean audit 52/52.
- Residual narrowed: the affine fallback for small sides (queued).

## Domain-learner split score (2026-11-23)

- [x] `Trech.Methods.LeastSquares`: `sse_eq_stat` (weighted error from `A`, `b`, `c` for any β,
  by `Finset.sum_comm` and `Finset.mul_sum`), `gram_union`, `moment_union`, `yy_union`
  (`Finset.sum_union`) and `split_le_parent`. Audit 49/49.
- [x] Classic side: the batched score moved from a lambda in `scoreCuts` to
  `sseFromStatistics` (`include/trech/ml/LeastSquaresStatistics.hpp`), same tensor operations.
- [x] Conformance (`trech_formal_laws`): 240 weighted rows, quadratic basis, two targets, 9 cuts
  scored in the learner's batched prefix/total form; statistic score within `1e-12·c` of the
  direct error (6.5e-16 seen), statistics additive within `1e-12 + 1e-13` relative, exact side
  fits never above the parent; a sign error fails on purpose.
- Mathlib advanced to `90e6eec` in the same change (cache fetched, no renames, manifest
  unchanged).
- Residual queued: the inequality under the learner's per-side ridge and affine fallback.

## Group assembly (2026-11-23)

- [x] `Trech.Methods.Group`: `mem_group_unique` (each element lies in the fibre of its key and no
  other), `sum_groupWeight` (Mathlib's `Finset.sum_fiberwise_of_maps_to`),
  `groupWeight_mul_centroid` and `sum_weight_centroid` (the weighted first moment carries over
  when no group weighs zero). Audit 44/44.
- [x] Conformance (`trech_formal_laws`) on `GroupHierarchy::run`: the three-level lift fixtures
  with unequal member weights, and with an explicit first level (groups of four by index), 18
  levels: parents unique and matching `memberCount`, weights within `1e-14` relative (2.8e-14
  absolute seen), moments within `1e-13` (2.3e-13 absolute on moments of order 10). A
  zero-weight group (NaN centroid, the excluded case) fails on purpose.
- Verification: Debug CTest 80/80; Lean audit 44/44. No engine behaviour changed (a citing
  comment only).
- The engine does not check these at run time; `ctx.lift` results carry the weights and
  positions, so a companion could record them (see the P3 companions item).

## Set-network order independence (2026-11-23)

- [x] `Trech.Methods.SetPool`: `sumPool_perm`, `presentCount_perm` and `meanPool_perm` (from
  Mathlib's `Equiv.sum_comp`), `presentImage_perm` (the set of present images, which a max pool
  reduces), `sumPool_update_absent`, `deepSets_perm` and `mpnnRound_perm` (one message-passing
  round is permutation equivariant; the state may carry the raw features, covering relative
  features). Presence is a predicate on each element's own features, as the engine reads it from
  the raw mask. Audit 40/40.
- [x] Hypothesis enforced: `GenericSurrogate` now fails closed on a `generic_surrogate_v3` set
  network whose element slots differ in `input_mean`/`input_std`. All nine committed set models
  (three furnace conduction models, three group-hierarchy and two set-network fixtures) tie
  them exactly.
- [x] Conformance (`trech_formal_laws`): the DeepSets and MPNN fixtures and four pool/aggregate
  variants, 11 rows under all 24 orders of four element blocks (264 samples each): DeepSets max
  exact, sums within `1e-12` relative (4.4e-16 seen); moving an absent element's features
  changes nothing, bit for bit; the untied-slot model is refused with its note.
- Verification: Debug CTest 80/80; Lean audit 40/40.
- Not covered by the proof: the float rounding of a sum pool in a different order, which the
  theorems (over a commutative monoid) leave aside; tracked by the reals-vs-floats queue item.

## Bounded explicit step (2026-11-23)

- [x] `Trech.Methods.Evolve`: `clampBounds_eq_projIcc` (the classic lower-then-upper clamp is
  Mathlib's `Set.projIcc` for `lo ≤ hi`), `boundedStep_mem` (the step lands in `[lo, hi]` from
  any start and rate), `boundedStep_of_mem` (an inside step is not clipped, from
  `Set.projIcc_of_mem`), `eulerStep_smul_dt` (the increment is linear in `dt`) and
  `eulerStep_add_dt` (two steps at one rate equal one of the summed length). Audit 33/33.
- [x] Classic side routed through one function: `boundedEulerStep`/`clampToBounds`
  (`include/trech/ml/BoundedStep.hpp`) now carry the `ctx.evolve` field step and the
  `ctx.interact` link and element clamps, with the same operations as before.
- [x] Hypothesis enforced: `ctx.evolve` fields and `ctx.interact` `fields`/`pair_fields` throw a
  `RangeError` when `min <= max` fails (inverted or NaN), tested in `trech_js_runtime`.
- [x] Conformance (`trech_formal_laws`): 41 elements driven across a two-sided and a one-sided
  bound; all in bounds and equal to the clamp, 62 unclipped steps exact, `dt` scaling within
  `1e-15` absolute plus `1e-14` relative (4.4e-16 seen), two steps of `dt` equal to one of `2dt`
  bit for bit here; a negative control shows unordered bounds breaking the lower bound.
- Verification: Debug CTest 80/80; Lean audit 33/33 at landing. `glass_from_sand` (domain and
  declared grouping) byte-identical before and after with `TRECH_COMPUTE_BUDGET` pinned (unpinned,
  only its `field_evolution` emits vary, as between two runs of one binary); `polyurethane_foam`
  and `testscenario_efflux` run without a bounds rejection.
- Residuals queued: non-finite rates, and the Mathlib pin advance whose cache refresh was not
  run.

## Compton from four-momentum (2026-11-22)

- [x] `Trech.Laws.TwoBody`: `compton_invariant` (`m(E − E′) = E E′ − ⟪k, k′⟫` from energy and
  momentum conservation and the electron's mass shell, over any real inner-product space) and
  `compton_relation` (the angle form). No Compton or four-momentum statement in Mathlib;
  `norm_sub_sq_real` does the vector step. Audit 28/28.
- [x] Classic side: `scatteredEnergyRatio` (`KleinNishina.hpp`) is the relation; the new
  `relativeMomentumResidual` (`EnergyBalance.hpp`) checks the theorem's momentum hypothesis on
  each first Compton scatter whose products are all tracks (photon survives, nothing deposited)
  and records the engine check `compton.momentum_balance` (`kind: hypothesis`).
- [x] Stated float bound `momentumRoundingBound`: the electron momentum comes from `T = E − E′`,
  so its rounding grows like `√(m / 2T)`. At `ε = 10⁻⁴` the flat `1e-12` misses (2.7e-12
  measured, 1.6e-12 predicted by the model); a negative control keeps that visible.
- Verification: Debug CTest 80/80. A 20,000-event Geant4 run checked 16,420 of 16,423 scatters
  (three deposited their electron on the spot) with a largest residual of 3.7e-15 against a
  largest bound of 1.09e-12, output otherwise unchanged. Family gate 25/25.
- Found while landing it: the previous change's new Compton family checks were not reflected in
  the `trech_scenario_contracts` fixture (the CTest run preceded the companion edit). The fixture
  now carries the fields and covers each new failure.

## Geant4 step energy balance (2026-11-22)

- [x] `Trech.Laws.EnergyBalance` states `E_pre + Q = E_post + ΣT_i + d` as a zero residual, bounds
  the outgoing particle and each secondary by `E_pre` when `Q = 0`, and proves that balanced
  steps telescope along a track (`Finset.sum_range_sub'`). Four theorems listed; the audit
  passes 26/26 with standard axioms only.
- [x] Classic side `sim/EnergyBalance.hpp` (`relativeResidual`, Neumaier sum, NaN on non-finite
  input). `SteppingAction` reads it on each primary photon's first Compton scatter; `RunAction`
  records the engine check `energy.step_balance` and two analytic-check fields only when a
  `compton_energy_transfer` check is configured.
- [x] Conformance: 410 modelled Compton steps, a gamma conversion with `Q = −2 m_e c²`, a
  41-step telescoping track, a dropped-electron negative control and non-finite input.
- Verification: Debug CTest 80/80; Lean audit 26/26. A 20,000-event Geant4 Compton run read
  16,423 scatters, largest relative residual `4.2e-17`, no violations, and differed from the
  previous build's 20,000-event output only in the new fields. The family gate passes 24/24 and
  fails the pre-change output on the six law-check entries.

## Operator conservation (2026-11-22)

- [x] Added Lean statements for declared integer conservation and atomic count bounds in
  `ctx.react`, plus exchange of equal-and-opposite rates and increments in `ctx.interact`.
  Checked all 22 theorems against the standard axioms on the pinned Mathlib toolchain.
- [x] Classic conformance covers acceptance, availability and signed 64-bit overflow, early
  rejection of an unbalanced channel, and two antisymmetric links sharing a member. Pair
  conformance uses `1e-15` relative tolerance and verifies that clipping changes the total.
- Verification: Debug CTest 80/80 and the focused V8 set 3/3. The Geant4 Compton smoke accepted
  the new audit identity for all recorded checks and kept 200-event scores byte-identical with
  and without the audit.

## Route opened — 2026-11-22

- [x] `thirds/lean4` (`5ec4e0be17`) and `thirds/mathlib4` (`6ebcce3733`) added as shallow
  submodules tracking `master`. Mathlib expects `leanprover/lean4:v4.37.0-rc1`.
- [x] [`scripts/pull_lean.sh`](../../../scripts/pull_lean.sh): pull-before-use for both checkouts
  plus the toolchain check; [`scripts/lean_mathlib_search.py`](../../../scripts/lean_mathlib_search.py):
  grep of Mathlib declaration headers.
- [x] Handbook rules: Lean optional, classic + Lean pairs, Mathlib first, building gated, Lean
  off the decision path and off the hot path, reals vs floats, Geant4 secondary track.
- [ ] Nothing is built, linked or run; every item above is open.

## First law pairs — 2026-11-22

- [x] `formal/` Lake package (Mathlib by path, `lean-toolchain` = Mathlib's `v4.37.0-rc1`) with
  `Trech.Laws.Compton` (T/E within [0, edge], equality at back-scatter), `Trech.Laws.Attenuation`
  (survival multiplicative, in (0, 1], decreasing) and `Trech.Methods.Lattice` (TRT collision,
  zero-sum source and bijective streaming conserve the total). Mathlib lemma names were checked
  against `thirds/mathlib4` `6ebcce3733`; compiled the same day (record below).
- [x] Classic side: `trech::formal` checks in `trech_core`, `js/trech_formal_laws.js`, Lean
  citations in `KleinNishina.hpp`, `AnalyticCrossCheck.cpp` and `LatticeKinetic.cpp` (comments
  only; no behaviour change), `formal/laws.json`.
- [x] Tests: `trech_formal_laws` (all pairs pass; negative controls fail as intended; C++ and
  QuickJS Compton values bit-identical) and `trech_formal_law_pairs`. Opt-in
  `TRECH_ENABLE_LEAN_CHECK` registers `trech_formal_lean_build`.
- [x] Finding: the attenuation identity is exact over `ℝ` but off by ~2 ulp in doubles; the
  check states a 2e-15 relative tolerance and an exact-equality negative control records the gap.
- [ ] Open: provenance fields, engine call sites and the
  next inventory items, all queued above.

## Proofs compiled and audited — 2026-11-22

- [x] Owner go-ahead for the toolchain gate. `brew install elan-init` (elan 4.4.0),
  `elan toolchain install leanprover/lean4:v4.37.0-rc1` (commit `0b77e12952`, the tag the pull
  script resolves), `lake exe cache get` in `formal/` (9,135 Mathlib files, 6.9 GB in ignored
  `thirds/mathlib4/.lake`; Mathlib's dependencies in ignored `formal/.lake/packages`, pinned
  by the committed `formal/lake-manifest.json`).
- [x] `lake build`: 3,197 jobs. The only failure on first build was `relaxTRT`, which divides
  reals and had to be `noncomputable`; every proof compiled as written. The files then moved
  to the module system and off the deprecated `Mathlib.Data.Real.Basic` import
  (`Mathlib.Basic.Real.Basic`); the build has no errors and no warnings.
- [x] Axiom audit (`scripts/check_lean_laws.py`): all nine declarations in `laws.json` depend
  only on `propext`, `Classical.choice`, `Quot.sound`. The opt-in CTest
  `trech_formal_lean_build` (`TRECH_ENABLE_LEAN_CHECK=ON`) passed in `build/rel` (12 s); the
  option was then set back OFF there.
- [ ] Verified on macOS arm64 only; other platforms, and the audit after the next Mathlib pull,
  are untested. The proofs cover the real-valued statements, not the float kernels (queued above).

## More law pairs and the first engine check — 2026-11-22

- [x] Pulled both Lean checkouts first (`scripts/pull_lean.sh`: no movement, lean4 `5ec4e0be17`,
  mathlib4 `6ebcce3733`). Mathlib searched for each statement: it has `Real.log_lt_log_iff` and
  the measure-theoretic `ProbabilityTheory.variance` lemmas, but no finite weighted
  "mean minimises the squared score" and nothing on the two-stage draw, so both are stated here.
- [x] `Trech.Methods.Transition` (5 theorems): `stepProbability h s c = h·s c/∑ s` is
  nonnegative, sums to `h`, leaves `1 − h ≥ 0`, equals `s c` in direct mode, and
  `channelDraw_lt_iff` is the inverse-CDF step. Classic side: the draw in
  `DiscreteTransition::react` moved verbatim into `selectTransitionChannel` (same operations in
  the same order, so RNG and results are unchanged; every CTest passed after it).
- [x] `Trech.Methods.Arbiter` (4 theorems): bias–variance split of the weighted squared score,
  the mean minimises it (strictly for positive weight), `log(error + floor)` keeps the order.
- [x] `Trech.Methods.Lattice.advectedEquilibrium_sum`: the scalar equilibrium carries the cell
  value; with the existing collision and streaming theorems it gives the scalar-lattice pair.
- [x] Engine call site: `Lattice::checkLaws` (end of `build()`), stored in `lawChecks()` and
  traced at info under `formal` (warn when a check fails). Moving walls and Dirichlet links
  record "not conservative by design".
- [x] Conformance (`trech_formal_laws`): `selectTransitionChannel` over 2^20 grid draws in four
  hazard/score cases matches `h·s_c/S` within 2/2^20 (8.7e-7 seen); the arbiter with a biased
  fallback ends with the unbiased method leading and lowest in `rmse_common`; a walled D2Q5
  lattice with an obstacle and prescribed advection keeps its total over 400 steps (1.6e-14
  relative seen, 1e-13 allowed) while a Dirichlet copy does not (negative control).
- [x] Audit: 19 distinct theorems (shared ones now audited once), all on the standard axioms;
  `--report` writes `trech_lean_audit_v1`. Full CTest in `build/rel`: 80/80 passed.
- [ ] Open: the provenance and output location (draft below), the next inventory items, and
  the arbiter's cross-call ranking, all queued above. Verified on macOS arm64 only.

## Provenance design draft — 2026-11-22

Approved by the owner and implemented the same day (record below); kept as the design of record. It answers the P1 item: what a run records
when it performs a law check, and where the records go.

1. **Run outputs.** A run that performs at least one law check writes a `law_checks` array in
   its `run_end` record of `trech_scores.jsonl`: one `LawCheck` JSON each (the current
   `toJson()` shape plus `origin`: `engine` for `Lattice::checkLaws`, `validation` for a
   companion's `TRECH_FORMAL_LAWS` call). A run without checks writes no key, so existing
   outputs keep their bytes. Lattices built several times in a run record each distinct check
   once, with a count.
2. **Provenance.** The same run adds a `formal` object to its provenance record, again only when
   a check ran: the SHA-256 of `formal/laws.json`, the declarations cited by its checks and,
   when an audit report is supplied (`--formal-audit PATH` or `TRECH_FORMAL_AUDIT`), that
   report's `lean_version`, `toolchain`, `mathlib_revision`, module hashes and `passed`. Without
   a report, `lean_status` stays `not_checked_by_this_check`; the run never invokes Lean.
3. **Config.** No config field: law checks are not a scenario choice and must not change the
   config hash. A companion's checks are part of the validation companion, which already sits
   off the decision path.
4. **Companion output.** A validation companion that wants recorded verdicts gets an
   executable hook (for example `onValidate(ctx)` beside its JSON contract) whose returned
   `LawCheck` records land in `law_checks` with `origin: "validation"`. It runs under the
   `validation` trace role and cannot emit physical fields.
5. **Tests.** Round-trip: a scenario without checks keeps its config hash and output bytes; a
   lattice scenario gains only `law_checks` and `formal`; strict replay stays byte-identical.

## Law checks in run outputs — 2026-11-22

- [x] Owner approved the design draft above. `formal::recordRunCheck`/`takeRunChecks` keep a
  thread-safe run record, merged by (origin, law, declaration) so the result does not depend on
  thread order; `TrechRunAction::EndOfRunAction` drains it after `onRunEnd` into `law_checks`
  (run_end scores) and `formal` (run_end provenance, `trech_formal_provenance_v1`). Both are
  written only when a check ran; no config field.
- [x] Identity: CMake embeds the SHA-256 of `formal/laws.json` and one hash over it and every
  Lean module (`sources_sha256`, also computed by `check_lean_laws.py`). `--formal-audit` /
  `TRECH_FORMAL_AUDIT` attach a `--report` file; `lean_status` is `audited` only when it matches
  both hashes, passed and lists every cited declaration on standard axioms
  (`audit_mismatch`, `audit_incomplete`, `audit_unreadable`, `not_checked_by_this_run` otherwise).
- [x] Sources: `Lattice::checkLaws` reports with origin `engine`; `TRECH_FORMAL_LAWS.record`
  (QuickJS and V8, `__TRECH_FORMAL_RECORD`) with origin `validation`, accepting only the
  library's own records. `analytic_compton_transfer.validation.js` records its Compton checks
  (eps grid including 662 keV) under the `validation` role; its family gate adds
  `formal_laws_recorded` and `formal_laws_hold`. The companion still loads on a binary without
  `TRECH_TRACE` (the stale `build/dev` one), where recording is a no-op.
- [x] Verified: `trech_formal_laws` (merging, provenance grading of missing, unreadable,
  stale, partial and matching audits, JS recording and rejection, embedded hash recomputed from
  the tree) and `trech_scenario_contracts` (gate passes, fails on a failing or missing record).
  A 200-event Compton run: `law_checks` has 2 validation records, `lean_status` `audited` with
  the report and `not_checked_by_this_run` without, scores byte-identical either way, and
  identical `law_checks` under V8. CTest: `build/rel` 80/80, `build/v8` 89/89 (`TRECH_JS_ENGINE=v8`).
- [ ] Open: more companions recording checks (queued above). `audited` covers the real-valued
  statements only (the reals-vs-floats item). macOS arm64 only.

