# Learned state and pair operators — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

## Choose a subcategory

| Scope | Context | Work remaining |
| --- | --- | --- |
| Operator migration contract | [AGENTS.md](migration/AGENTS.md) | [ROADMAP.md](migration/ROADMAP.md) |
| Operator migration prerequisites | [AGENTS.md](prerequisites/AGENTS.md) | [ROADMAP.md](prerequisites/ROADMAP.md) |

Related owners: [Reusable solution and material processes](../../scenarios/processes/AGENTS.md) · [Scenario law migration ledger](../../scenarios/migrations/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

- **`ctx.react` owns discrete invariants, not reaction knowledge.** Models predict only bounded
  hazards/channel weights. The caller declares integer species, channel deltas, and conserved
  coefficient vectors; `DiscreteTransition` validates exact conservation before inference,
  uses only hazards produced for that element (shared hazard keys cannot replace a blocked model),
  performs deterministic draws, enforces non-negative availability, and applies deltas atomically.
  A malformed/non-conserving topology or ambiguous hazard interface never draws or mutates.
- **Detailed balance belongs to the engine, not to the fit (2026-12-10).** A `ctx.react` channel
  may name `log_balance` (a `spec.aux` array of `ln π(after)/π(before)`); `DiscreteTransition`
  multiplies that channel's odds by `min(1, e^L)` after arbitration. With `hazardMode: "uniform"`
  (one learned `hazard`, split evenly, accepted only when every channel is balanced), a channel and
  its reverse share one attempt, so the stationary distribution is exactly π whatever the model's
  error. Do not learn energy-dependent up/down rates for long ladders: their errors compound into
  the equilibrium (28–135 % in the first gas-compression attempt).

- **One call may span several materials, each with its own operator.** `ctx.evolve`, `ctx.react`
  and `ctx.interact` all accept a per-element ARRAY for `element_kind`. `ctx.evolve`/`ctx.react`
  select an operator per element kind; `ctx.interact` composes the canonical unordered **pair kind**
  (`PairInteraction::pairKindName`, e.g. `melt|sand`) and selects per material *combination*. A kind
  that selects nothing is reported (`selection.groups`, run status `partial`), its elements stay
  **bit-identical**, and `ctx.react` consumes no RNG for it — never advanced (or drawn) by another
  material's law. Inference counting follows *matched* element-/pair-stages. This is what lets a
  scenario whose cells CHANGE material mid-run (`glass_from_sand.js`) keep using the right
  operator.
- **An empty population is reported only on request.** A zero-element `ctx.evolve`/`ctx.react`
  call returns `null`; with boolean `report_empty_population: true` it returns, after spec
  validation, selection and the `require_complete_selection` gate, `{ran:false,
  blockedReason:"no_elements", elementCount:0, inferenceCount:0, drawCount:0, selection}`
  (`emptyPopulationResult` in `JsRuntime.cpp`). It consumes no draw and no `ctx.react` call
  sequence index. Whether "nothing to advance" completes a process step is the caller's declared
  contract (`empty_population` in [processes](../../scenarios/processes/AGENTS.md)).
- **Independent trust evaluation counts.** Every operator result carries `starvedInferenceCount`
  (union of per-feature and joint starvation, once per successful evaluation) and
  `scaleMismatchedInferenceCount` (off-band evaluations). Both count actual matched element/pair
  stages; missing inputs and unloaded models contribute zero. These remain local checks, with
  no cross-stage/state lineage extension. Hook dispatch uses them for the independent
  [event resim policies](../inference/trust/AGENTS.md).
- **`ctx.interact` owns pair enumeration and equal-and-opposite application, not the interaction
  law.** Pairs are canonical `(a,b)`, `a < b`, enumerated in ascending index order so the
  floating-point accumulation cannot change with the cell size or hash-map layout; a declared link
  is always evaluated and never double-counted against the cutoff search; a field's declared
  symmetry applies the *same double* to both members (antisymmetric ⇒ the pair exchange cancels
  exactly); contributions accumulate and apply once, so no member sees a half-updated neighbour.
  A field's declared `capacity` (2026-12-16) makes the exchanged quantity `capacity × field`:
  members divide their net receipt by their own capacity, which keeps energy between cells of
  unequal heat capacity. It is declared by the caller like the symmetry, never inferred.
  `bounds: "limit"` (2026-12-16, `PairElementField::limit`) keeps an antisymmetric field's
  `min`/`max` by scaling each pair's exchange (a Zalesak flux limiter: the smaller of the
  receiver's gain and the giver's loss allowance, in the exchanged quantity) instead of clamping
  members, so the total is kept where a clamp would create or destroy it. Default `"clamp"` is
  unchanged. The limiter keeps bounds, it is no transport law: Lean pair `limited_*` in
  `Trech.Methods.PairInteraction`.

#### [`src/ml/StateEvolution.cpp`](../../../src/ml/StateEvolution.cpp) · [`StateEvolution.hpp`](../../../include/trech/ml/StateEvolution.hpp)

The per-element inference **operator**: where `ScaleCascade` answers "given this context, what are
the properties?", this answers "given this state, how does it CHANGE over dt?" — the half of the
physics scenarios used to hand-write as JavaScript per-element loops (reaction rate laws, relaxation
laws). Chains scale-tagged `GenericSurrogate` models over N elements in one deterministic pass.

- **Key symbols:** `EvolutionField` (name + the caller's declared bounds), `EvolutionRequest`
  (element-major `state`/`aux` blocks, `shared` context, `dt`, optional per-element
  `elementKindNames`/`elementKindIndex` for a multi-material pass), `EvolutionResult`
  (`inferenceCount` = stagesRun × elements, `outOfDomainInferenceCount`, per-stage
  `EvolutionStageTrace`), `StateEvolution::evolve`, `rateOutputName`/`assignOutputName`.
- **Naming convention (the whole domain interface):** `d_<field>_dt` → rate, accumulated across
  stages and integrated once per call; `set_<field>` → assignment applied immediately (visible to
  higher stages); anything else → intermediate merged into the per-element context. No domain name
  enters C++.
- **Tests:** [`tests/test_state_evolution.cpp`](../../../tests/test_state_evolution.cpp) (Geant4-free) +
  the `ctx.evolve` case in [`tests/test_js_runtime.cpp`](../../../tests/test_js_runtime.cpp), including
  contextual role/kind selection and ambiguous/no-compatible no-mutation.
- **Common mistakes:** resolving input names per element (plan once — the inner loop must be index
  arithmetic); applying rates immediately instead of accumulating (two stages must be able to drive
  one field); reporting one inference per call instead of stagesRun × elements.

#### [`src/ml/DiscreteTransition.cpp`](../../../src/ml/DiscreteTransition.cpp) · [`DiscreteTransition.hpp`](../../../include/trech/ml/DiscreteTransition.hpp)

The discrete learned operator behind `ctx.react`: N integer-state elements, declared
stoichiometric channels and conserved linear quantities, evaluated through scale-tagged
`GenericSurrogate` stages. It supports direct `hazard_<channel>` outputs or `hazard` plus
`weight_<channel>`, never both.

- **Key invariants:** topology/conservation validate before inference or RNG; hazards/weights clamp
  to [0,1]; competing direct hazards above unity renormalize deterministically; at most one channel
  is attempted per element per call; availability is checked before an atomic delta; integer state
  remains in the supported signed 64-bit count range. The [Lean pair](../formal/AGENTS.md)
  and classic conformance cover declared linear totals and the atomic count check.
  `inferenceCount` is N×K model evaluations while `drawCount`,
  `transitionAttempts`, `transitionsAccepted`, and `rejectedAvailability` remain distinct.
  `DiscreteTransitionResult::elementChannels` (2026-12-09) holds each element's applied channel
  index or -1 (sized to the elements once the topology is valid); `ctx.react` returns it by name
  only with `report_channels: true`, so existing results and emits are unchanged.
  `channelProbabilities` (2026-12-09) holds each element's per-channel odds as drawn (NaN where no
  stage claimed the element, 0 where it cannot draw); `ctx.react` returns them as `hazards` only
  with `report_hazards: true`. Neither consumes RNG.
  `DiscreteTransitionRequest::drivenProbabilities` (2026-12-10, `ctx.react` `odds`) replaces the
  final odds (after clamping, renormalisation, arbitration and detailed balance, so a law that
  learned the drawn odds is not balanced twice) of every claimed element whose channel row is all
  finite: clamped to [0, 1], renormalised above a sum of 1. Non-finite rows, unclaimed elements and
  a block of the wrong size leave the stages' odds. The stages' odds are kept in
  `operatorProbabilities` (`operatorHazards` with `report_hazards`); `elementsDriven`,
  `drivenClamped`, `drivenRenormalized` count. Driven draws use the same seeded stream, so odds
  equal to the stages' reproduce the undriven call exactly (tested).
- **Tests:** [`tests/test_discrete_transition.cpp`](../../../tests/test_discrete_transition.cpp) +
  the `ctx.react` boundary/strict-mode case in [`tests/test_js_runtime.cpp`](../../../tests/test_js_runtime.cpp).

#### [`src/ml/PairInteraction.cpp`](../../../src/ml/PairInteraction.cpp) · [`PairInteraction.hpp`](../../../include/trech/ml/PairInteraction.hpp)

The pair/neighbour **interaction** operator behind `ctx.interact`: where `StateEvolution` answers
"how does THIS element change?", this answers "what does one element do TO ANOTHER" — the shape of
every remaining authored solver loop (MD force loops, bonded foam networks, PBF neighbourhood sums,
parcel cohesion/collision). The engine builds a deterministic uniform cell list, evaluates
scale-tagged `GenericSurrogate` stages over each canonical pair, and accumulates the result back
onto both members. Antisymmetric fields apply opposite rates and increments through the
same accumulator for ordinary outputs and arbitration corrections. The
[Lean pair](../formal/AGENTS.md) covers real-valued conservation without bound clipping.

- **Naming convention:** `d_<element field>_dt` → rate contribution to both members (integrated once
  over `dt`); `add_<element field>` → direct increment (neighbourhood sum, no `dt`);
  `d_<pair field>_dt` / `set_<pair field>` → the pair's own persistent state (bond rest length,
  damage); `to_a_<x>` + `to_b_<x>` → a message to each member, summed per element and read back by a
  later stage as `a_<x>`/`b_<x>` (message passing, 2026-12-26); anything else → intermediate. Members are read as `a_<name>`/`b_<name>`, geometry through
  reserved `r`, `dx/dy/dz`, `ux/uy/uz`, `dt`. `set_<element field>` is refused
  (`unappliedFieldOutputs`) — many pairs cannot assign one element one value.
- **Key symbols:** `PairElementField` (name + caller-declared `PairSymmetry` + bounds + optional
  `capacity` aux name; an unknown, non-positive or shared-field capacity refuses the request and
  counts `invalidCapacities`; `limit` on a shared field counts `invalidLimits`; the result reports
  `limitedExchanges` and `minLimitFactor`),
  `PairStateField`, `PairLink`, `PairInteractionRequest` (element-major state/aux, positions,
  `cutoff`, `maxNeighborPairs`, links + pair state, shared, `dt`), `PairInteractionResult`
  (`pairCount`/`linkPairCount`/`neighborPairCount`, `neighborPairsSkipped`, `noPairs` for a
  well-formed request with an empty pair list — exposed as `blockedReason:"no_pairs"` —, `invalidLinks`,
  `duplicateLinks`, `inferenceCount` = pairs × stages, per-stage `PairStageTrace`),
  `passes` and `messageSums` (`PairMessageSum`: senders, `elementsIncomplete`), per-stage `pass` and
  `messageOutputs`,
  `PairInteraction::interact`, `PairInteraction::pairKindName` (canonical unordered material
  combination; a stage's `pairKindIndex` binds it to one combination).
- **Message passing:** when some stage sends messages, `interact` first plans the passes (longest path
  over "reads a sum of", per-pair slots kept in stage order, rivals of one routed set in one pass),
  then runs the pair loop once per pass. `PairCarry` keeps each pair's intermediates, pair state,
  rates and routing/arbitration bookkeeping between passes. A sum is available only when every pair
  of the element sent a message. Without messages there is one pass and the old arithmetic, bit for
  bit. `DomainRouter::suspend`/`resume` carry one element's routing decisions across passes.
- **Tests:** [`tests/test_pair_interaction.cpp`](../../../tests/test_pair_interaction.cpp) (Geant4-free) +
  the `ctx.interact` case in [`tests/test_js_runtime.cpp`](../../../tests/test_js_runtime.cpp).
- **Common mistakes:** letting the cell map or the cutoff decide accumulation order (sort/enumerate
  by index instead); applying a bond only when it is inside the cutoff (a stretched bond is exactly
  the interesting case); scaling an `add_` neighbourhood sum by `dt`; reading `add_<field>` in the
  same call (it is applied at the end: a value a later stage must read is a message); reporting one inference per
  call instead of pairs × stages.
