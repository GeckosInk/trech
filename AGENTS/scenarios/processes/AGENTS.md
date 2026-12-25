# Reusable solution and material processes — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [Learned state and pair operators](../../engine/operators/AGENTS.md) · [Independent process references](../references/AGENTS.md) · [Recorded process and scalar views](../../studio/processes/AGENTS.md).

**Declared objects.** `glass_tumbler_flame` ([guide](../../../docs/scenarios/glass_tumbler_flame.md)) declares
a tumbler by shape, batch and cooling. Two shared modules own the reusable part:
[`trech_glass.js`](../../../js/trech_glass.js) (chemistry, melt, cascade properties, cooling) and
[`trech_cad.js`](../../../js/trech_cad.js) (shapes, Geant4 volumes, `solid`). Keep flame, water and tripod in the
scenario, and keep any new material behind the interface at the top of `trech_cad.js`. The mechanics are
[engine-owned](../../engine/solids/AGENTS.md). The one authored law is the water's first law, reported as
`glass_tumbler_flame.water_first_law`; its wall exchange is linearised around the wall temperature because
the boiling film is steep.

`glass_vessel_burst` ([guide](../../../docs/scenarios/glass_vessel_burst.md)) seals the water in. Pressure,
temperature and free space of the contents are one learned `ctx.evolve` assignment on the heat they have
taken (role `sealed_water_state`), so there is no first law in the scenario; the pressure goes to the engine as
`loads` on `inside`. Its one authored law, `glass_vessel_burst.gas_expansion`, acts only while the glass comes
apart. The heating step follows the pressure (about 1 % per step): a fixed step overshoots the burst.

For field validation, `export_field_state=true` adds the learned state to the final
`field_evolution` emit. `frozen_field_state` loads a JSON file for replay with learning
disabled. `continue_field_state` loads one and goes on learning; it needs a state saved with
`export_field_rows=true`. `record_field_arbitration=true` adds the arbiter's exact inputs and choice
to every record. All of them require `engine_field_evolution=true` and leave the furnace's own state
untouched. The [transfer check](../../engine/lattice/ROADMAP.md#2026-12-23-last-error)
grades against the furnace's teacher at 1600, 1680, 1820 and 1880 K.

The glass furnace can emit `domain_discovery` per frame with `detect_domains=true`. It uses
the last thermal substep's input temperature, melt fraction and converted-silica fraction. With
`grouping=domain` the detector subdivides the thermal router's per-cell assignments.
Declared chemistry uses the post-thermal class. Refined meshes conserve the exact total charge
by distributing whole stoichiometric batches. Experimental `operator_checkpoints` directories
can supply an independently fitted operator family. The harvest captures each model's inputs at
its call boundary, after conduction for thermal and after the thermal update for chemistry.

`learn_domains` drives `ctx.learnDomains` on the thermal law (features: start-of-step
temperature, melt fraction, converted-silica fraction, contact temperature, melt onset; targets:
the operator's pre-bound rates from `ctx.evolve` `report_rates`). `learn` grades it beside the
operators (state unchanged, stationary reservoirs); `evaluate` grades a frozen
`domain_learner_model` on the declared trajectory; `deploy` lets the frozen learner drive the
thermal update and runs the declared operator on a copy as a shadow. No mode reads the material
class; agreement with it is computed afterwards. Learning runs raise `maxEmitPayloadBytes`
(the final state carries reservoir rows). The committed state
[`data/glass_furnace_domain_learner/`](../../../data/glass_furnace_domain_learner) comes from
`tools/torch/study_domain_learning.py --scenario furnace`; validation cases
`glass_domain_learning_unlabelled` and `glass_domain_learner_deploy_held_out_1820k`. The chemistry
step odds have their own state, `chemistry.json` (`chemistry_learner_model`, 2026-12-10, built by
`tools/torch/build_furnace_chemistry_learner.py`): `learn` warm-starts from it, and `deploy` lets it
drive the `ctx.react` draws through `odds`, with the learner's trust gate handing extrapolating
cells back to the operator and the operator's own odds of the same call as the shadow
(`glass_chemistry_learner_deploy_held_out_1820k`; its negative control,
`glass_chemistry_learner_deploy_negative_control_1820k`, shows the gates reject the learner with its
odds scaled by 0.9 or 1.1, and `glass_chemistry_learner_deploy_wrong_teacher_1820k` deploys a learner
taught by `physics_source=reference`, which the per-tick glass band and the signed-odds gate reject). Its odds gates
are the committed learner's own steady training error, recorded as `own_error` in
`chemistry.build_record.json` (2026-12-21), and since 2026-12-23 its mean signed error as well
(`chemistry_shadow.signed_error`, with a standard error over batches of calls); rebuild the learner with the builder (or
`--annotate`) so the record and gates follow the state. `deploy` drives whichever laws it is given.

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

**Reusable process authoring:** `trech_process_runtime.js` owns generic validated sequencing;
`trech_process_operators.js` binds unit-declared continuous/discrete process contracts to engine
operators, isolates auxiliary arrays and commits only valid proposals. An optional
`energy_balance` converts declared state changes into energy through
per-element aux quantities (sensible: field × heat capacity; latent: melt fraction × latent heat),
compares the total with a declared context power × dt per element or for the whole population,
and refuses an unbalanced proposal as `energy_imbalance` before commit (CTest
`trech_process_energy`). The source may be a context power or (2026-12-08) a per-element aux power.
On `react` bindings it instead declares an aux reaction enthalpy per channel: the binding asks
`ctx.react` for `report_channels` and books each element's engine-named channel, refusing a change
that is not that channel's delta (2026-12-09); an engine report without `elementChannels` falls
back to identifying the channel from the integer delta, refusing a delta two channels with
different enthalpies share. The step reports
absorbed/released energy per element and per channel, and with a source refuses absorption
beyond source × dt; `-absorbed/dt` handed to a thermal binding's aux source couples the two.
**Energy transport between elements (2026-12-16):** an `interact` binding's antisymmetric field
may declare `capacity` (a declared aux array, never declared negative). The engine exchanges
`capacity × field` between pair members and each member divides its own receipt by its own
capacity, so a heat flow between cells of unequal heat capacity keeps energy. With
`dimensional_check` the rate output must be unit(capacity) × unit(field)/s (W for K with J/K). A
total-scope `energy_balance` term whose `per_unit` is the field's capacity is reported
`carried: true`, and an accepted step reports `transported` (half the gross exchange: each joule
leaves one member and enters another). A zero or negative capacity is `invalid_binding` before the
engine runs. Without a capacity, a temperature exchange between unequal capacities creates energy
and the total-scope balance refuses it (`energy_imbalance`, CTest `trech_process_energy`). A
bound that bites (a cell drained below 0 K, a concentration below 0) is clamped by default, which
also breaks the balance and is refused. A field declared `bounds: "limit"` (2026-12-16,
antisymmetric `interact` fields only) has the engine scale the exchange instead, so the step keeps
its energy and is accepted, and reports `limited: {exchanges, min_factor}`. It is
accounting and transport bookkeeping, not a heat-transport law; no scenario declares it yet. C++ `ctx.operatorCatalog()`
exposes detached role/kind/IO/load/training metadata without inference or RNG, including strict mode;
catalog presence is not proof of compatible inputs or physical validity. Solution plans record
their operator contracts in `hooks.inputs`; bound reports retain the raw report under `engine`.
Loaded catalog `content_id` values fingerprint the exact loader bytes once (FNV-1a-64,
noncryptographic); file replacement cannot relabel already-loaded weights. Optional shared
`model_artifacts` pins require the complete loaded role/kind group before inference and report
observed identities. Mismatches block without state/clock/RNG changes; unpinned bindings keep
engine contextual selection. The same loader snapshot now also carries SHA-256 and byte size;
process pins accept `sha256:<64 lowercase hex digits>` alongside legacy FNV IDs. A name-sorted
`trech_model_artifacts_v1` registry manifest enters both provenance phases and run-end scores,
including failed loads and point/cascade models; Studio displays recorded identities/load failures.
The optional sorted `loaders` array also records separate optics/stratifier snapshots, failures
and intentional strict/disabled statuses. Stratifier workers load isolated classifiers from one
captured byte snapshot; run-boundary legacy hashes use it too. Strict mode prevents the optics
surrogate override. No-model runs omit the manifest and config hashes retain FNV. Artifact
signatures and physical-validation requirements remain roadmap work.
Optional JSON model `feature_units` carries complete named input/output unit labels from the
loaded snapshot; malformed declarations fail loading and legacy metadata stays unknown/null.
Process `model_units` checks the entire loaded role/kind group's IO union before inference,
including intermediate labels and overlapping state/aux/context declarations. Missing/mismatched
units block without state/clock/RNG changes. At run time a model label matches the contract when
the strings are equal or both parse to the same SI dimension AND scale (`Hz` = `1/s`, `N m` = `J`,
`K s^-1` = `K/s`; 2026-11-17); nothing is converted, so `ms` vs `s` or an affine/unknown label
still blocks with a `unit_mismatch` message that names both labels and the dimension or scale
factor. Matching is not a conversion or physical-validation proof. Unchecked bindings retain
prior behavior. `units.equivalent(a, b)` exposes the same test.
`TRECH_PROCESS_OPERATORS.units` parses labels (SI base/derived symbols and prefixes, integer and
superscript powers, left-to-right `/`, counted nouns such as `parcels` as dimensionless, `1`) into
seven SI base dimensions plus a scale, and offers `compatible`, `factor` and `convert` for
multiplicative conversion; affine temperatures (`degC`) and unknown symbols throw. Opt-in
`dimensional_check: true` audits at bind time: every declared label must parse, `d_<field>_dt`
must equal unit(field)/s and `set_<field>` unit(field) in dimension and scale (the engine
integrates with `dt` in seconds and converts nothing), and react `hazard_<channel>` must be 1/s
for a declared channel. The bound object then carries a `trech_process_dimensions_v1` report;
without the flag nothing is parsed and contracts are unchanged. The audit checks declared labels,
never the physical units a model was actually trained in. Test:
[`tests/test_process_units.cpp`](../../../tests/test_process_units.cpp).
Bindings may instead declare `element_kinds: {field, allowed}` to read a detached per-element
kind array from process state on each call. Pins cover the union of all declared kinds; unit
IO unions must match separately for every kind, including inactive declarations. These calls
enable C++ `require_complete_selection`: missing/ambiguous active-kind selection blocks the
batch before inference or reaction sequence allocation. This gate checks selection, not model
input completeness; raw operators retain partial execution by default. Kind fields are never
committed by numeric bindings. Spatial neighbour `interact` bindings declare read-only x/y/z
arrays, a common coordinate unit/cutoff, optional pair budget and explicit field symmetry.
Pins/units cover canonical material-combination groups; C++ complete-selection gating precedes
pair inference. Supplied raw positions require complete finite x/y/z arrays, with no zero-filled
missing axes. Truncated neighbour proposals reject state/clock commits and retain engine counts.
An empty neighbourhood blocks by default; `spatial.empty_neighbourhood: "complete"` turns only
the engine's explicit `no_pairs` verdict (complete selection, untruncated, zero inference) into
a `no_op` report that `TRECH_PROCESS_RUNTIME` commits with unchanged state and an advanced clock.
Scalar-kind `evolve`/`react` bindings may likewise declare `empty_population: "complete"`
(default `"block"`, where zero-element arrays stay `invalid_binding`): an empty step then asks
the engine with `report_empty_population` and `require_complete_selection`, and only its
`no_elements` verdict (selected, zero inference/draws) becomes `no_op:"empty_population"`.
Spatial and per-element-kind bindings reject the declaration. Test:
[`tests/test_process_empty_population.cpp`](../../../tests/test_process_empty_population.cpp).
Persistent-link/pair-state bindings, coupled processes and validated cross-material laws remain open.
`tests/test_process_operators.cpp` exercises catalog metadata and synthetic continuous/discrete
bindings through the real host, including strict gating, proposal rollback and exact replay.
`tests/test_process_spatial.cpp` adds synthetic 3D neighbour selection and material-pair dispatch,
geometry/aux isolation, pin/unit/selection gates, truncation rollback and replay; no transport
response is physically validated by these fixtures.
`trech_solution_processes.js` owns H2O/NaCl units, inventories, atom conservation, process roles
and operator specifications. `water_salt_recipe.js` declares mix/heat/evaporate/crystallize intent.
It currently blocks on missing operators, emits no invented spatial motion, and records its plan
in `hooks.inputs`. The old NaCl display trays are retired from active playback; inventory emits remain diagnostics.
C++ `TRECH_INTERFACE_SEQUENCE` validates calibrated external measured mesh recordings and rejects
missing units/uncertainty/time/triangle/source/validation declarations. Inspection verifies format,
never experimental accuracy. Native-um held triangle replay needs supplied data; none is bundled.
The microscope photograph in `hooks.inputs.visual_reference` is attributed appearance only.

**Author-notes foundations:** `nacl_dehydration_reference.js` +
`trech_crystallization_reference.js` and `aerodynamics_reference.js` +
`trech_euler_reference.js` are explicitly independent comparison fixtures, not particle-trained
phase-change/aerodynamic predictions. They preserve serial execution and snapshot comparison assumptions in `hooks.inputs`. Scope/tests:
[`docs/scenarios/process_references.md`](../../../docs/scenarios/process_references.md). Do not promote illustrative salt
capacity/attachment or ideal-gas Euler laws into Geant4 truth or claim metal temper/fracture.
`JsRuntime::authoringMetadataJson` supplies inspected source inventories and optional
`TRECH_STUDIO` descriptions outside the physics config; Studio edits included modules and applies
these declarative panels/process descriptions on Save. [`docs/studio/studio_authoring.md`](../../../docs/studio/studio_authoring.md).
