# Reusable solution and material processes — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Related owners: [Learned state and pair operators](../../engine/operators/ROADMAP.md) · [Independent process references](../references/ROADMAP.md) · [Recorded process and scalar views](../../studio/processes/ROADMAP.md).

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P2** · R3 · The glass furnace's charge temperature is declared to `ctx.evolveField` for validation by `glass_from_sand.validation.js` (2026-11-19; moved out of the physics script 2026-11-20). Its arbitration items (heating-phase selection, declared exchange coupling, the cascade conduction coefficient that the lattice verdict contradicts) are tracked in the [lattice roadmap](../../engine/lattice/ROADMAP.md#priority-queue). ([detail](../../engine/lattice/AGENTS.md#recorded-arbitration-on-the-glass-furnace-default-150-ticks-2026-11-19))
- **P2** · R3 · The furnace conducts with one explicit step per sub-step, which is too long. At the default 15 s its cell temperatures sit 9.4 K rms (up to 69 K) from the same run resolved in 64 steps, and 35 K at 1605 K (2026-12-26). `conduction_inner_steps=3` already brings 9.4 to 3.3 K for little time. Changing the default moves every furnace result, so do it together with refitting what was trained on one-step runs (set conduction, field and chemistry learners, frozen arbiters) and re-recording the affected cases. ([detail](../../../docs/inference/ml_models.md#message-passing-between-elements))
- **P2** · R3 · Extend the refined furnace operator study to other grid/time profiles and migrate historical recheck recipes to the call-boundary harvest before promoting the refreshed checkpoints. ([detail](#deep-reusable-js-process-libraries))
- **P2** · R3 · No scenario declares `model_units`, so no recipe checks a loaded model's IO units: the solution library (the only process library a scenario drives) has run `dimensional_check` on its declared labels since 2026-12-03, but with no expected model IO declared its audit has no `d_/set_/hazard_` rule to apply. Declare `model_units` once a validated solution response model and its IO exist; spatial pair outputs and non-`d_/set_/hazard_` outputs are only parsed, and no value is ever converted. ([detail](#2026-12-03-the-solution-library-audits-its-units))
- **P2** · R3 · Contract extensions: persistent-link/pair-state bindings, process pins for separate loaders, artifact signatures. ([detail](#deep-reusable-js-process-libraries))
- **P2** · R3 · Spatial process completion: empty populations for per-kind/spatial bindings and per-domain evidence that "no neighbour" means "no change". ([detail](#deep-reusable-js-process-libraries))
- **P2** · R2 · Train composition/concentration-conditioned dissolution, thermal and phase-change operators from particle-derived context with labelled independent anchors. ([detail](#deep-reusable-js-process-libraries))
- **P2** · R2 · Glass stiffness reads 14 % low (soda-lime) and 10 % low (borosilicate), and borosilicate conductivity 17 % low, because the property models are distilled from published formulas. Train them on measured glasses (for example SciGlass; the download needs the owner's permission) with a held-out composition split, then on a particle-derived input beyond number densities. ([detail](#a-tumbler-declared-from-its-batch-2026-12-23))
- **P3** · R2 · Declared glass inputs that should be inferred or measured: density, fracture toughness, scratch depth and the stress intensity at which a crack forks; and the viscosity, heat-capacity and Poisson coefficients that were entered from memory and still need checking against the original papers. ([detail](#a-tumbler-declared-from-its-batch-2026-12-23))
- **P3** · R3 · The tumbler's flame is hot gas with a film coefficient. Let a combustion source set the gas temperature and film, and check the pair against a measured heating curve. ([detail](#a-tumbler-declared-from-its-batch-2026-12-23))
- **P2** · R2 · The sealed-water operators of `glass_vessel_burst` are distilled from the IAPWS SR1-86 equations and film correlations, with saturated-water transport properties entered from memory. Check that table against a source, then derive the state from a particle- or molecule-trained water model. ([detail](#water-sealed-in-glass-2026-12-23))
- **P3** · R3 · The steam and air above the sealed water hand their heat over with a declared 25 W/m²K, and the water is one parcel at one temperature. Learn the gas film from pressure and wall temperature, and let the water stratify: both set how much hotter the dry wall runs, which costs the vessel about 6 % of its burst pressure. ([detail](#water-sealed-in-glass-2026-12-23))
- **P3** · R3 · Coupled thermal/latent energy, mass transport and 3D solution state; the `energy_balance` contract (2026-11-28) refuses steps whose sensible and latent energy do not balance, `react` bindings account reaction enthalpy per channel and pass their heat to a thermal binding through an aux power source (2026-12-08; the engine names each element's fired channel since 2026-12-09), and `interact` bindings transport a capacity-weighted quantity between elements, keeping energy or solute amount between members of unequal capacity (2026-12-16). Still open: no recipe or furnace binding declares any of these contracts; only synthetic maps emit a heat or molar flow for a capacity-weighted field (no trained transport operator, no particle-derived conductance); a bound that clips a carried exchange is limited rather than refused since 2026-12-16 (`bounds: "limit"`, [detail](#2026-12-16-bounds-that-keep-the-exchange)), but no binding chooses a step short enough that it rarely bites; supersaturation, nucleation and reversible faceted growth; generalize the domain libraries across families. ([detail](#2026-12-16-energy-transport-between-elements))
- **gated** · R5 · Calibrated microscope-scale interface data (no calibrated 3D sequence is bundled; external data needed). ([detail](#deep-reusable-js-process-libraries))

## Water sealed in glass (2026-12-23)

- [x] `glass_vessel_burst`: a capsule from `js/trech_cad.js`, glass from `js/trech_glass.js`, water and air sealed
  in it. Two `ctx.evolve` assignments give the contents' state and the wet film; the pressure loads the glass
  through [`ctx.evolveSolid`](../../engine/solids/ROADMAP.md#a-pressure-on-a-declared-solid-2026-12-23).
- [x] Against the steam table at the end of each run: pressure within 0.6 %, heat taken within 0.3 %. The state
  operator's own error is 0.29 K and 0.018 MPa on its holdout.
- [x] The film operator's first form took the absolute wall temperature and reached R² 0.957; with the wall's
  excess over the water as its input it reaches 0.9996.
- Residuals: the queue above, the [solid-body queue](../../engine/solids/ROADMAP.md#priority-queue) and the authored
  gas law in the [migration ledger](../migrations/ROADMAP.md#priority-queue).

## A tumbler declared from its batch (2026-12-23)

- [x] `js/trech_glass.js` and `js/trech_cad.js`: batch → melt → Geant4 composition → cascade properties →
  formed object. First scenario `glass_tumbler_flame`; the object is evolved by
  [`ctx.evolveSolid`](../../engine/solids/ROADMAP.md).
- [x] Two suite cases (four runs), 7/7 and 15/15 checks: tempered soda-lime breaks at 20.0 s (3480 pieces),
  annealed at 3.5 s (one piece keeps 87.5 %), borosilicate holds 60 s in both states.
- [x] Seven models in `data/glass_material/`, teachers named, `measured:false`; no out-of-domain inference.
- Residuals: the queue above, the [solid-body queue](../../engine/solids/ROADMAP.md#priority-queue) and the
  authored water law in the [migration ledger](../migrations/ROADMAP.md#priority-queue).

## 2026-12-16 bounds that keep the exchange

- [x] Engine: `PairElementField::limit` (`ctx.interact` field `bounds: "limit"`, default
  `"clamp"`). Each pair's exchange on a limited field is recorded (increment + rate × dt) and
  scaled before the members' totals are formed: member `e` may take the fraction `R⁺ₑ` of its
  incoming exchange that fits below `max` and give `R⁻ₑ` of its outgoing that fits above `min`
  (with its capacity, when declared); a pair is scaled by `min(R⁺ receiver, R⁻ giver)`. Same factor
  for both members, so the exchange is still antisymmetric. `limitedExchanges`, `minLimitFactor`
  and `invalidLimits` (a limit on a shared field refuses the request; `TypeError` at the JS
  boundary). Additive: existing calls, emits and config hashes are unchanged.
- [x] Binding: `trech_process_operators.js` accepts `bounds: "clamp" | "limit"` on writable fields,
  `"limit"` only on antisymmetric `interact` fields, and an accepted step reports
  `limited: {exchanges, min_factor}`.
- [x] Validation: `trech_pair_interaction` (a 0.1 L cell holding 0.1 mol drains 0.3 mol into each
  of two neighbours: clamped, the population ends with 0.6 mol; limited, each exchange is scaled
  by 1/6 and the amount is kept to 1e-15; receivers capped at an upper bound; no change inside the
  bounds; an unweighted field; refusal), `trech_process_energy` (a 10 J/K cell at 400 K against a
  1000 J/K cell at 300 K over 30 s at 2 W/K: clamped at 0 K the step is `energy_imbalance`; limited
  it ends at 0 K and 304 K, moves 4000 J, factor 2/3, and strict mode limits nothing),
  `trech_formal_laws` (`pair.limited_exchange_keeps_bounds`, `pair.limited_exchange_conserves_total`)
  and the Lean pair in [the formal roadmap](../../engine/formal/ROADMAP.md#limited-exchange-2026-12-16).
- Not covered: the engine clamps after limiting, so a member can move by rounding; the limiter
  only redistributes within a step (a binding that needs it often is stepping too long for its
  operator, and nothing yet chooses a shorter step); no scenario declares it.

## 2026-12-16 energy transport between elements

- [x] `ctx.interact` fields declare an optional per-element `capacity` (`PairElementField::capacity`,
  `JsRuntime.cpp`): the pair's output is the exchanged quantity's flow (W for a temperature with a
  heat capacity in J/K), accumulated with opposite signs, and each member divides its net receipt
  by its own capacity. An undeclared, non-positive or shared-field capacity is refused before
  inference (`invalidCapacities` in C++, a `TypeError`/`RangeError` at the JS boundary).
- [x] `trech_process_operators.js` `interact` bindings declare `capacity` on antisymmetric fields
  (a declared aux array, never declared negative), the dimensional audit expects the rate output in
  unit(capacity) × unit(field)/s, a zero capacity is `invalid_binding` before the engine runs,
  `energy_balance` terms are marked `carried`, and an accepted step reports `transported`.
- [x] Validation: `trech_pair_interaction` (a light, a heavy and a medium cell keep `Σ C T` to
  1e-12 relative where the plain exchange creates energy; a volume-weighted concentration keeps the
  solute amount; refusals), `trech_process_energy` through the real `ctx.interact` (cells at 400,
  300, 350 K with 10, 1000, 50 J/K move 75 J and end at 395, 300.075, 349.5 K; the plain
  temperature exchange is refused as `energy_imbalance`; strict mode moves nothing) and the Lean
  pair in [the formal roadmap](../../engine/formal/ROADMAP.md#capacity-weighted-exchange-2026-12-16).
  Synthetic conductance: this tests transport bookkeeping, not a heat-transport law.

## 2026-12-03 the solution library audits its units

- [x] `TRECH_SOLUTION_PROCESSES` binds its four operators (mix, heat, evaporate, crystallize)
  with `dimensional_check: true`, so every declared label parses at compile: inventories in
  `parcel` (counted, dimensionless), `temperature_k` and `bath_temperature_k` in `K`,
  `parcel_amount_mol` in `mol/parcel` (an amount). A label that does not parse now fails the
  recipe when it is compiled rather than when a model is matched. The plan carries the reports as
  `operator_dimensions` (`trech_process_dimensions_v1`), and each operator contract records
  `dimensional_check: true`, so `water_salt_recipe`'s config (and hash) changes; its run and
  emits are otherwise unchanged (still blocked: no solution response model is bundled).
  `trech_process_references` checks the four reports and the declared dimensions.
- Not covered: `model_units` (queued above), so the audit applies no output rule yet.

## 2026-12-09 the engine names each fired channel

- [x] `ctx.react` takes `report_channels: true` (boolean, else `TypeError`) and then returns
  `elementChannels`: per element, the name of the channel that fired and was applied this call,
  or `null` (no draw, or a draw rejected for availability). C++ `DiscreteTransitionResult::
  elementChannels` records the index for every call; without the flag the JS result, every
  existing emit and the RNG sequence are unchanged.
- [x] `react` bindings with reaction enthalpy ask for it and book the named channel's enthalpy
  (`energy.attribution: "engine"`), refusing an element that changed by anything but its named
  channel's delta, changed while unnamed, or names an undeclared channel. Bind no longer refuses
  channels that share a delta but differ in enthalpy; only the delta fallback (an engine report
  without `elementChannels`, `attribution: "delta"`) refuses such a change at the step.
- Verification: CTest `trech_discrete_transition` (256 weighted draws: each named channel's delta
  is the element's change, counts agree with the channel trace, same seed same names),
  `trech_js_runtime` (`["electrolysis", null]` for an accepted and an availability-rejected
  draw; a non-boolean flag throws), `trech_process_energy` (same-delta twins with different
  enthalpies booked by name, refused under the fallback; a mismatched, missing, undeclared or
  short `elementChannels` refused), `trech_formal_laws`/`trech_formal_law_pairs` (the Lean
  description now names both paths; `identify_enthalpy` covers the fallback).
- Not covered: still no scenario or recipe declares the contract, so no real `ctx.react` run has
  booked reaction enthalpy (queued above).

## 2026-12-08 reaction enthalpy and reaction-heat coupling

- [x] `energy_balance` on `react` bindings (`trech_process_operators.js`): `channels:
  [{channel, enthalpy}]` names an aux energy per firing for every declared channel. After the
  engine's proposal each element's integer delta identifies its channel (one firing per element
  per call); a delta that matches no channel is `invalid_proposal`. Accepted steps report
  `energy {absorbed[], net_absorbed, uptake, released, per_channel{fired, energy}, supplied,
  max_excess}`. With a context or aux power `source`, absorption beyond source × dt (per element
  or total) is `energy_imbalance` with nothing committed. Continuous bindings accept an aux
  power array as `source` (element: own value; total: the sum), so `-absorbed/dt` feeds a thermal
  binding. Bind refuses missing/duplicate/unknown channels, non-energy enthalpies, no-op channels
  and equal deltas with different enthalpies. CTest `trech_process_energy` (eight new refusals,
  reported per element/channel energy, element and total sources, an aux source per cell, kJ
  scaling, a rogue delta, and a thermal step balanced by — and refused without — the reaction
  heat). Synthetic fake-engine steps: this tests the contract, not a reaction response.
- Residuals (queued above): adoption by a recipe or the furnace, energy transport between
  elements. The fired channel named by the engine report landed 2026-12-09.

## 2026-11-28 coupled energy accounting

- [x] `energy_balance` on continuous process bindings (`trech_process_operators.js`): terms
  `{field, per_unit}` with per-element aux energies per unit (J/K for temperature, J for a melt
  fraction), an optional context power `source`, `scope` element (default for `evolve`) or total
  (the only scope for spatial bindings), `relative_tolerance` (1e-9 of the gross exchange) and
  `absolute_tolerance`. Labels are parsed and scaled (`kJ` → 1000), and bind fails on a non-energy
  product, a non-power source, a `react` binding or an element scope on a spatial binding. After
  the engine's proposal, an unbalanced step returns `energy_imbalance` (`ran:true`, runtime status
  `rejected`) with nothing committed; an accepted step reports `energy {scope, unit, max_residual,
  gross_exchange}`. CTest `trech_process_energy`: bind refusals, a balanced sensible/latent step,
  kJ scaling, an unbalanced melt refused with state untouched, a 100 W source that pays for it,
  total scope, an undeclared contract unchanged, strict mode. Synthetic constant-rate maps:
  this tests the contract, not a phase-change response.
- Residuals (queued above): adoption by a recipe or the furnace, energy transport between
  elements (reaction enthalpy per `react` channel landed 2026-12-08).

## 2026-11-18 unlabelled thermal domains

- [x] `learn_domains=learn|evaluate|deploy` learns the thermal law's response domains from the
  operator's pre-bound rates (no material label). A five-run campaign produced
  [`data/glass_furnace_domain_learner/thermal.json`](../../../data/glass_furnace_domain_learner/thermal.json).
  Deployed at held-out 1560 and 1820 K, it reproduced glass units, glass cells and the first glass
  tick exactly, and every furnace check passed. Since 2026-11-20 the learner may drive only the
  fields the replaced operator rates (no melt rate for glass). At 1820 K this exposed its
  compounding temperature bias (+16 K). The committed state was rebuilt with two passes over
  the same training points: 1820 K is now within tolerance, and at 1560 K the first glass forms
  6 ticks early (queued). Temperature gaps and transfer residuals are owned
  by the [inference queue](../../engine/inference/ROADMAP.md#priority-queue).

## 2026-12-20 — Frozen field validation

- [x] Export the validation state at the default temperature and grade it frozen at 1820 K.
  The invariant test checks that the scenario's own emits stay byte-identical.
  [Results and phase gaps](../../engine/lattice/ROADMAP.md#2026-12-20-field-transfer);
  since 2026-12-23 [more temperatures and a better choice](../../engine/lattice/ROADMAP.md#2026-12-23-last-error).

## Deep reusable JS process libraries

- [x] Declared chemistry classifies cells after their thermal prediction. At 1820 K both
  routing modes agree on all eight observables and all 259,200 classified cells. The validation
  suite exercises that exact pair.
- [x] Refinement allocates integral stoichiometric batches with an invariant total inventory.
  At 1,728 cells, the declared run preserves 12,960 silica and 2,160 units of each carbonate,
  passes all 11 scenario checks and produces 547 formed-glass cells. Separate per-species rounding
  had capped converted silica at 75% in every refined cell, below the class threshold.
- [x] The refined candidate captures operator inputs at the correct call boundaries. It restores
  coverage for fully converted glass and matches the declared observables at two held-out
  high-precision settings. [Study and recipe](../../../docs/inference/multiscale_domain_study.md).


- [x] Observe statistical subdivisions within the furnace thermal groups across successive
  frames. Live feature membership agrees with NumPy at 1750 K and 1560 K, and paired furnace
  outputs replay exactly after excluding the extra discovery emits. Further specialist-model
  promotion is tracked in the [inference queue](../../engine/inference/ROADMAP.md#priority-queue).

- [x] Generic JS process runtime: strict gating, detached state, stage completion, blocked
  operator reports and invariant-checked proposal commits. Domain solution library supplies
  units, state, H/O/Na/Cl conservation, channels and contextual engine operator roles.
- [x] Small `water_salt_recipe.js`: take water and salt, mix, heat, evaporate, crystallize.
  Plan enters config/hash; operators remain engine-owned. No validated process models are
  bundled, so the example blocks honestly and reports no spatial state.
- [x] Material-independent `trech_process_operators.js`: explicit state/aux/context units,
  role/kind binding, authored provenance, exact discrete topology/conservation checks and
  transactional continuous/discrete proposals. Solution plans include detached contracts;
  bound reports retain the engine trace/accounting plus stable error codes. C++ read-only
  `ctx.operatorCatalog()` exposes declared paths, loaded IO, scale and carried validation
  metadata in strict and predictive modes without inference, RNG or operator selection.
- [x] Loaded-model byte identities and optional process artifact pins: C++ hashes the exact
  loader snapshot once; detached catalog IDs persist across file replacement and change on
  reload. JS pins the complete loaded role/kind group before inference, records observed IDs
  in bound reports and blocks on changed/missing/additional artifacts without state/clock/RNG
  changes. FNV-1a-64 identities are explicitly noncryptographic and do not certify validity.
- [x] Loaded model `feature_units` and optional process `model_units`: complete named-IO
  labels validated in C++, exposed as detached catalog metadata and compared against the
  complete loaded role/kind group's IO union before invocation. Missing/mismatched labels
  block without state/clock/RNG changes; strict and legacy unchecked paths remain unchanged.
  Intermediate and overlapping state/aux/context labels must agree. This checks authored
  labels, not dimensional correctness, conversion, physical origin or measured accuracy.
- [x] SHA-256 identities and byte sizes from the same loader snapshot, alongside compatible
  FNV pins; process contracts can pin either algorithm without fallback. A sorted
  `trech_model_artifacts_v1` manifest covers every scenario-registry model (point/cascade/operator,
  including failed loads) in both provenance phases and run-end scores. Studio displays recorded
  load status, digest and byte size without reopening artifacts. No-model output shape and
  config hashes remain unchanged; hashes do not certify authenticity or physical validity.
- [x] Separate optics/stratifier loaders now enter the same manifest in sorted `loaders` entries,
  with exact loaded-byte FNV/SHA-256/size, failures and intentional strict/disabled statuses.
  Isolated stratifier workers load one captured byte snapshot; legacy run-boundary FNV hashes
  use it rather than reopening paths. JSON rejects trailing/malformed artifacts; both backends
  reset identities after failed reloads. Strict mode now also gates the optics surrogate
  override, retaining the independent extractor. Studio displays recorded loader status/identity.
- [x] Unit labels parse to SI dimensions/scale with multiplicative conversion
  (`TRECH_PROCESS_OPERATORS.units`), and opt-in `dimensional_check` derives the required
  `d_<field>_dt` / `set_<field>` / `hazard_<channel>` units from the declared state at bind time
  (`trech_process_units` CTest). Residual: ~~runtime model matching still compares exact labels~~
  (equivalent spellings match by dimension and scale since 2026-11-17, `trech_process_operators`
  covers `K s^-1`/`K/s` acceptance and `K/ms` / `K` refusals with named reasons); no
  value is converted automatically, affine temperatures are rejected, spatial pair outputs and
  non-`d_/set_/hazard_` outputs are only parsed, and only the solution library has adopted the
  flag (2026-12-03), without `model_units`.
- [ ] Contract extensions: persistent-link/pair-state bindings,
  process pins for separate loaders, artifact signatures and general measured
  response/error requirements remain open. The catalog describes artifacts; it does not certify
  physical origin, runtime input completeness or validity.
  Stratifier capture retains one full artifact byte snapshot and validates it before per-worker
  instantiation; streaming model loading and automatic memory budgeting remain open.
- [x] Declared empty-neighbourhood completion (2026-11-09): C++ `PairInteractionResult::noPairs`
  (JS `blockedReason:"no_pairs"`) separates a well-formed call with no pair from a malformed
  block. Spatial contracts may declare `empty_neighbourhood: "complete"` (default `"block"`):
  only that verdict, after complete selection, an untruncated search and zero inference, yields a
  `no_op` report; the process runtime commits unchanged state, advances the clock and reports
  `no_op`, and Studio's recipe view counts these commits apart from inference.
  `test_pair_interaction`/`test_process_spatial` cover the verdict, malformed blocks, default
  blocking, populated neighbourhoods, incomplete selection staying blocked and replay.
- [x] Declared empty-population completion (2026-11-09): `ctx.evolve`/`ctx.react` accept boolean
  `report_empty_population`; a zero-element call then returns `blockedReason:"no_elements"` with
  its selection (zero inference/draws, no `react` sequence index) instead of `null`. Scalar-kind
  bindings may declare `empty_population: "complete"` (default `"block"` keeps zero-element arrays
  `invalid_binding`); only that verdict with a `selected` operator yields
  `no_op:"empty_population"`, committed like the empty-neighbourhood no-op.
  `test_process_empty_population` covers the raw verdict and legacy `null`, flag typing, default
  blocking, unavailable-role blocking, populated execution, runtime commit, strict mode and that a
  later `react` replays identically with or without the empty call.
- [ ] Spatial process completion residuals: persistent topology/pair-state contracts, empty
  populations for per-element-kind and spatial bindings (no kind to select over zero elements),
  and per-domain evidence that "no neighbour"/"no element" really means "no change" for a given
  material process. No shipped scenario declares `empty_population` yet.
- [x] Shared per-element material bindings: a declared state field supplies dynamic kinds
  within an explicit allowed set. Numeric state/aux arrays remain isolated; kind arrays are
  detached from engine proposals. Pins check the union of all declared kinds and unit IO
  unions are checked separately per kind. C++ `require_complete_selection` blocks incomplete
  active-kind selection before inference/reaction sequence allocation; raw calls retain partial
  execution by default. This is selection completeness, not a guarantee of model input readiness.
- [x] Spatial neighbour process bindings over explicit, read-only x/y/z arrays, unit-declared
  cutoff, optional pair budget and explicit field symmetry. C++ `ctx.interact` now supports
  the complete-selection gate and rejects incomplete/nonfinite supplied coordinates instead
  of filling absent axes with zeros. Pins/units cover canonical material-combination groups;
  truncated proposals roll back state/clock while retaining inference reports. Synthetic host
  tests cover 3D neighbour selection, dynamic kinds, strict mode, rollback and exact replay.
  This supplies an execution boundary, not validated thermal/mass transport or interface physics.
- [ ] Train/validate composition/concentration-conditioned dissolution, thermal and phase-change
  operators from particle-derived context plus labelled independent response anchors. No reference
  fixture should be relabelled as microscopic training truth.
- [ ] Coupled thermal/latent-energy, mass transport and spatial 3D solution state; local
  supersaturation, nucleation, faceted interfaces and reversible crystal growth/dissolution.
  Sequential thermal preparation and single-channel parcel counts do not implement these.
- [ ] Generalize the domain libraries across materials/process families on the shared unit,
  capability, provenance and error contracts; additional physical families, parallel/coupled
  process scheduling and persistent-link/pair-state binding remain missing. Spatial neighbour
  binding is implemented, without validated transport laws. Heterogeneous bindings
  currently share numeric state/topology and expected model IO; per-kind schemas and validated
  cross-material response models remain open. Tests use synthetic operators only.
- [x] Retire the salt trays/parcel cluster from active playback and the README gallery. C++
  `TRECH_INTERFACE_SEQUENCE` checks calibrated measured meshes, timestamps, uncertainties and
  documented validation declarations. Native-um interfaces enter config/provenance and replay as
  held triangles; format inspection explicitly does not verify physical accuracy. Missing data
  reports unavailable and media drivers skip the animation. The supplied Wikimedia photograph
  is retained as an attributed visual reference, without invented specimen calibration or depth.
- [x] Reference beams start where authored (2026-11-15). `aerodynamics_reference.js` and
  `nacl_dehydration_reference.js` gave the beam `positionMm`, a key the engine never read, so the
  Geant4 probe beam started at the origin inside `body_material_probe` / `salt_probe`; the engine's
  new unknown-key report ([config roadmap](../../engine/core/ROADMAP.md)) found it. Both now use
  `originMm` (250 mm / 40 mm upstream), and the meaningless `hooks.enable` was dropped from them and
  `water_salt_recipe.js`. `scripts/validate_process_references.py` passes before and after; the only
  emit field that changes is the Geant4 deposit `geant4_event_edep_mev` (NaCl run total
  0.433 → 0.821 MeV, aerodynamics 0.393 → 1.012 MeV); every inventory, Euler field, balance
  residual and replay comparison is byte-identical. `scripts/validate_euler3d.py` also passes (grid orders 0.68–0.87, time orders 1.03–1.11, as recorded). Residual: the committed
  Studio/engine previews of both scenarios predate the fix (media gates apply; not refreshed).
- [ ] Supply/review validated microscope-scale interface data: no calibrated 3D time sequence is
  bundled. Photo-based appearance, inventory bookkeeping and synthetic parser tests do not
  establish solution transport, faceted growth or physical accuracy. Reconstruction review,
  experimentally quantified uncertainty and conserved liquid/solute exchange remain open.
- [x] Genuine 3D **independent Euler comparison**: five conservative variables, x/y/z face flux,
  spherical stair-step obstacle, physical-volume integrals and measured numerical residuals.
  JS-authored camera, field/linear-gradient range, slices, opacity, surfaces and volume mode feed
  the same Studio live/export path. Masked voxels do not create false obstacle isosurfaces.
  Historical 2D media keeps its original identity; transparency remains representation.
- [x] Verify smooth 3D periodic entropy/shear transport against independent exact conservative
  cell averages, with 6/12/24 grid refinement and fixed-grid CFL refinement at common physical
  time. Generic C++ field norms reject invalid/mismatched arrays without interpolation.
  `scripts/validate_euler3d.py` records exact replay, source/binary hashes and common-time
  obstacle grid/CFL diagnostics. Scenario `cfl` and optional `duration_s` expose these controls.
  Smooth-anchor orders are 0.68–0.87 spatial and 1.03–1.11 temporal; the latter uses a smaller-CFL
  same-grid numerical reference, not a claim that spatial error disappears. These anchors are
  numerical verification only and are never Geant4 training labels.
- [x] Recorded perspective/orthographic orbit projection shared by Studio live/export, including
  parallel volume/section rays, sprite/ribbon facing and surface shading. Legacy records default
  to perspective; display projection does not alter fields or simulation precision.
- [ ] Validate aerodynamic accuracy on independent 3D obstacle anchors, shocks/acoustics, wall
  geometry and longer-time grid/time refinement, then train the particle-derived lift. Smooth
  periodic checks and unanchored obstacle diagnostics do not close this gate. Inviscid comparison
  is not Geant4-trained flow; viscosity, turbulence, boundary layers, solid heat transfer and
  structural response remain unavailable. One regular isotropic scalar grid per stream,
  axis-aligned sections, positive isovalues, bounded full-frame payloads and float16 display precision are
  current limits; oblique sections and streaming/reconstruction review remain open. No external
  obstacle dataset with quantified uncertainty or particle-derived aerodynamic training corpus
  is bundled. First-order coarse-grid diffusion can saturate longer-time entropy errors; the
  present exact-anchor gate covers t=0.04 s on a unit periodic cube only.

Interface/3D reference verification: Debug and Release CTest 35/35 and native Metal Studio
pytest 146/146 pass. Seven process-reference runs plus seven exact/common-time Euler runs
pass positive-state, conservation, replay and zero inference/dropped-emits checks. Orthographic
volume/slice/surface GPU tests pass. Historical full-3D Metal captures also verified a
2664-triangle surface. These are implementation/numerical checks, not external physical
validation. Synthetic interface fixtures remain test-only.

See `docs/scenarios/solution_processes.md`. Current visual/data limitations are stated above the folded historical README
diagnostic gallery. No new preview is substituted for unavailable physical/spatial models.
Spatial-binding verification: Debug and Release CTest 34/34 pass. Synthetic host coverage
includes 3D cutoff geometry, scalar/dynamic pair kinds, both field symmetries, Float64Array
positions, Unicode pair ordering, unit/pin/selection gates, strict mode and rollback/replay.
The eight-event Geant4 recipe retains `e492145ebbf38567`, unchanged blocked inventories/clock
and zero inference, transition draws or dropped emits. This uses the existing local Geant4
installation and does not validate the newer dependency checkout or any transport response model.
Earlier verification: Release CTest 29/29; the recipe's real eight-event Geant4 run reports
`no_compatible` dissolution operators, unchanged inventories and zero inference/dropped emits.
QuickJS tests exercise sequencing with explicit operator test doubles, strict gating, detached
metadata, blocked stages and rejection of invalid proposals. These tests do not validate kinetics.
`test_process_operators.cpp` adds host-backed continuous/discrete synthetic fixtures, catalog
load/IO/metric/strict parity, exact replay, explicit zero vs missing inputs, auxiliary isolation,
contract detachment and rollback. Its carried metrics are test data, not physical validation.
Current contract verification: Release and Debug CTest 32/32 pass. The real eight-event
Geant4 recipe preserves inventories/clock, records all four contracts in provenance, reports
`operator_blocked` / engine `no_compatible` on every event and has zero inference/dropped emits.
Catalog-read/no-read paired stochastic transfers preserve exact results and inference/RNG counts.
Artifact-pin verification: loader tests cover path-independent exact-byte IDs, replacement,
whitespace changes, full JSON parsing and failure reset. Host tests cover relative-path snapshot
identity, pinned continuous/discrete calls, complete-group mismatch/strict gates and identical
stochastic results with/without rejected pin checks. Optional Torch stream loading uses the
same byte snapshot; the later [optional-backend gate](../../tooling/dependencies/ROADMAP.md#dependency-checkout-refresh--2026-10-27) now exercises snapshot identity,
replacement and failed-load reset with real synthetic TorchScript modules.
The artifact-pin change passes Release and Debug CTest 32/32 each. A fresh eight-event Geant4
recipe run retains the prior `e492145ebbf38567` config hash and the same blocked inventories/clock,
with zero inference, transition draws or dropped emits.
Unit-label verification: Release and Debug CTest 32/32 each, plus focused loader/host checks for
malformed/legacy metadata, loaded-snapshot persistence, v2 decoded-output units, multistage unions,
detachment, combined pins/units and strict gates. Rejected continuous/discrete unit checks leave
subsequent stochastic results and counters identical. A fresh eight-event recipe run keeps
`e492145ebbf38567`, blocked state/clock and zero inference/draws/dropped emits. This uses the
existing local Geant4 installation; it does not validate the newer dependency checkout.
Per-element binding verification: Release and Debug CTest 33/33 each. The new host test covers
changed material assignments, distinct synthetic hazards, kind-array isolation, proposal rollback,
per-kind unit unions and pins, missing/ambiguous/partial selection gates, strict mode and identical
stochastic replay with/without rejected preflights. Raw partial continuous/discrete calls retain
their prior behavior. Per-kind IO schemas and measured physical response remain open; spatial
neighbour binding is covered by the subsequent `test_process_spatial.cpp` host gate.
The eight-event recipe smoke retains `e492145ebbf38567`, unchanged inventories/clock and zero
inference, transition draws or dropped emits.

SHA-256/manifest verification: Debug and Release CTest 33/33 each; Studio pytest 105 passed,
one Metal-adapter check skipped in the sandbox. Known SHA-256 vectors cover empty/short inputs,
padding boundaries, all byte values and a million-byte input. Loader/host tests cover snapshot
persistence after replacement/deletion, failed-load reset, non-operator/missing registry entries,
catalog/manifest parity, detached reads, FNV/SHA pin compatibility, missing-digest refusal and exact
stochastic replay with rejected SHA checks. Twelve fresh-output Geant4 runs (six repeated cases:
point, cascade, operators, strict, missing model, blocked recipe) verify manifest start/end/scores
parity and hashes against Python hashlib, exact score/emit replay and zero dropped emits. The
no-model recipe keeps `e492145ebbf38567` and matches the prior score/emit bytes. Studio's real-run
summary layout was visually inspected. These checks use the existing local Geant4 installation;
they do not validate the newer dependency checkout, optional Torch or the full family physics suite.

Separate-loader/discovery verification (2026-11-02): Debug and Release CTest 36/36 each;
optional Torch loader/snapshot/backend gates 4/4; Studio pytest 157 passed, five GPU checks skipped
because the sandbox exposes no graphics adapter. Seven fresh Geant4 runs verify registry/loader
manifest parity across start/end/scores, Python hashlib digests/byte sizes, predictive exact replay,
strict optics equality with an omitted-surrogate baseline, failed/disabled status and no-model
omission. Two persistent lab batches retain both loader manifests, classifier predictions and
legacy FNV hashes after both files are replaced. The real-run summary was visually inspected.
Synthetic classifier/backend fixtures verify execution contracts, not physical accuracy; the
full manual family-validation suite and newer dependency checkout were not validated.

## 2026-08-15 material creation: a run that makes a new material

- **[landed] `examples/scenarios/glass_from_sand/glass_from_sand.js`.** Every other scenario simulates materials
  that exist at t=0. This one creates one: a crucible of silica sand, soda ash and limestone is
  held in a furnace until the carbonates calcine, the batch melts and silicate fusion produces
  soda-lime glass — an inventory that is exactly **zero in the first frame**. Geant4 builds and
  probes all four materials (the three raw components *and* the declared product, so the cascade
  can read the product's real composition); a nano→macro cascade turns those facts into this
  batch's calcination/melt/fusion onsets and its conduction coefficient — **no onset is typed into
  the scenario**; and three engine operators advance the crucible using the material class each
  cell holds *at that moment*: per-material thermal `ctx.evolve`, per-material discrete
  `ctx.react`, and per-pair-material `ctx.interact` conduction. Cells migrate
  `batch_solid → melt → glass`, so the selected operator changes as the run proceeds — the concrete
  case the [per-kind selection workstream](../../engine/inference/ROADMAP.md#workstreams-rotate-through-these-each-iteration-should-push-at-least-one) exists for.
- **[landed] Real stoichiometry, engine-enforced.** The declared channels are
  `Na2CO3 → Na2O + CO2`, `CaCO3 → CaO + CO2` and `6 SiO2 + Na2O + CaO → Na2O·CaO·6SiO2`, with
  Si/Na/Ca/C/O conservation vectors the engine validates *before* any inference, draw or mutation.
  The nominal 150-tick run creates 108 glass units from zero, releases 433 CO2, and closes with all
  five element balances exactly 0. Chemistry never fires below its inferred onset (coldest
  calcination 1139.8 K vs inferred 1132 K; coldest fusion 1430.0 K vs inferred 1414 K), the first
  glass appears at the bottom of the charge (10 mm) because heat only enters at the floor, five of
  the six material combinations actually conduct, and a formed glass cell — which has no declared
  chemistry left — is reported *unclaimed* rather than kept reacting.
- **[landed] Accounting and honesty.** The run reports 73,846 operator inferences plus 2 cascade
  stages = the engine's own `hook_predict_count` (73,848) with **zero** out-of-domain inferences;
  the models declare their intended operating range as mean/std, so a furnace run far outside it
  would be flagged rather than silently extrapolated. Guarded by the new
  `glass_from_sand_material_creation` validation case (20/20 checks) and registered in
  `tools/validation/js_law_audit.json` under a new **`operator_native`** status: the scenario was
  born operator-backed, so there is no teacher to retire and no reference switch to keep — and the
  audit test now *forbids* one for that status instead of requiring it.
- **[landed] The five per-material operators are now trained artefacts.** `physics_source`
  (`operator` promoted default / `reference` teacher) selects between the distilled family in
  `data/glass_furnace_operators_trained/` and the hand-authored illustrative family it came from.
  A deterministic harvest sideband (`emit_training_rows`) records the teacher's exact inputs and
  outputs — through `ctx.predict`, so no law is re-implemented in JS — for the states the run
  actually visits; five independent furnace operating points (1500/1600/1700-fine/1750/1880 K,
  8,528 / 2,927 / 3,515 rows per family) were fitted and two never-fitted ones
  (1820 K with a hotter ambient, 1560 K at a coarser discretisation, 757–2,211 rows) held out by
  **whole run**. Each committed model carries a measured meso hull, an occupancy histogram, its
  trained scale band and its held-out metrics; the paired
  `glass_operator_matches_reference` case passes 8/8 observer gaps and 22/22 trust checks (glass
  units, CO2, carbonates, first-glass tick and cell count identical; mean temperature within
  0.001 K), with exact run-level inference accounting (73,846 operator + 2 cascade = the engine's
  73,848) and zero out-of-domain inferences. The run stays byte-reproducible.
- **[honest reading] What the training did and did not buy.** The teacher is a hand-authored
  **linear** map, so a linear distillation reproduces it to ~1e-6 and its near-unit held-out R² is
  *expected* — it is evidence of migration fidelity, **not** of physical accuracy. What the trained
  family genuinely adds is the trust profile the illustrative maps could not have: a measured
  domain and occupancy taken from the states the system actually visits (so a furnace run outside
  them is flagged rather than silently extrapolated), a trained scale band, and carried held-out
  accuracy. Cell-to-cell conduction was deliberately **not** distilled: its law is exactly linear
  in the temperature difference, so a distilled twin would carry the same coefficient plus fit
  error and no new signal — both sources keep the reference conduction family and the summary says
  so.
- **[landed 2026-11-11] Conduction through a set network (opt-in).** `conduction_source`
  (`pair` default / `set_network`). The set path replaces the six per-pair-material maps by one
  DeepSets model per CELL material (`data/glass_furnace_conduction_set/`, generic_surrogate_v3)
  evaluated with `ctx.evolve` over the cell's face-neighbour set — present, temperature offset and
  one-hot material per neighbour, permutation invariant by construction. The models are distilled
  from the pair path's own per-cell conduction rates (`conduction_set_sample_<kind>` harvest rows,
  `tools/torch/build_glass_conduction_set_models.py`, every run recorded). At default conditions
  it matches the pair run's glass units (648), glass cells (72) and first-glass tick; mean T
  +0.98 K; the learned conduction's net heat is 0.29% of the heat it moves and is reported in the
  summary (`conduction.net_to_moved_ratio`). Guarded by `glass_set_conduction_matches_pair`
  (17/17). The pair path stays the default: it is exactly equal-and-opposite.
- **[open] Real measurements, not a distilled teacher.** The onsets, hazard slopes and
  conductances remain illustrative: nothing here is trained on measured calcination/fusion data.
  Closing that needs a harvested or literature-anchored panel over temperature, batch ratio and
  grain size, promoted through the same paired gate — and `data/glass_furnace_cascade/` (the two
  property stages) is still hand-authored too. Equal cell heat capacity is assumed, which is what
  makes conduction exactly equal-and-opposite.
