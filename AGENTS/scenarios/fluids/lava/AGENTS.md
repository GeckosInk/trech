# Lava lamp thermofluid — context and contracts

[Root principles](../../../../AGENTS.md) · [Root roadmap](../../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

This branch covers lava lamp thermofluid. Use the linked parent and related owners for implementation contracts and source maps; the paired roadmap records its delivery and validation requirements.

Lava-lamp summaries include the cascade’s final output error metrics. The illustrative
macro outputs report `null` until the model carries held-out RMSE or interval metadata.

`detect_domains=true` records statistical subdivisions of the wax parcel positions once per
frame. `domain_method=density` uses a shared spatial scale. Each frame records
mutual-majority persistent IDs and predecessor overlaps for the wax inventory. The [domain emit](../../../../docs/engine/output_schema.md#statistical-domain-discovery-emits)
uses parcel order and carries call-local assignments.

`engine_field_evolution=true` (the default) makes the validation companion
(`lava_lamp.validation.js`, `observeFrame`) declare the carrier column to the engine through
[`ctx.evolveField`](../../../engine/lattice/AGENTS.md). The physics script declares no field:
- at each output frame it hands its observed state to the companion;
- it keeps one neutral observation, the wax heat each carrier cell received during the frame
  (`carrierWaxHeatFrameK`, accumulated in `applyThermalAndPhaseState`).

The companion's declaration covers the cylinder, the 24 cells, the cascade-inferred viscosity,
diffusivity and expansion, the heater and top exchanges, and that heat load. The engine chooses
its prediction method per context domain against the authored column, which is passed only as
the validation reference. Nothing feeds back, and the normal-path emits are byte-identical with
`false`.

For field validation, `export_field_state=true` adds the learned state to the final
`field_evolution` emit. `frozen_field_state` loads a JSON file for replay with learning
disabled. `continue_field_state` loads one and goes on learning; it needs a state saved with
`export_field_rows=true`. `record_field_arbitration=true` adds the arbiter's exact inputs and choice
to every record. All of them require `engine_field_evolution=true` and leave the lamp's own state
untouched. The [transfer check](../../../engine/lattice/ROADMAP.md#2026-12-23-last-error)
grades against the lamp's teacher at 318, 325 and 343 K.

`learn_domains=learn|evaluate` drives `ctx.learnDomains` on the frame-scale parcel response:
features at the start of an output interval (height, radius, wax temperature, molten fraction,
carrier temperature at the parcel, vertical velocity, and the heater temperature as run context)
and targets averaged over the fine physics
steps of that interval (heating rate, mean vertical velocity). It is a coarse-grained meso lift of
the authored step laws; `learn` and `evaluate` never feed it back into the lamp. Agreement is
reported against a molten/solid split applied afterwards. Campaign:
`tools/torch/study_domain_learning.py --scenario lamp`.

`learn_domains=deploy` (with `domain_learner_model`, normally
`data/lava_lamp_domain_learner/parcels.json`) closes the loop. Each output frame the authored step
laws advance the deployed state first; their temperature and height for each parcel are the
shadow. The frozen learner (`lamp_parcels_deployed`) then predicts the interval's heating rate and
mean vertical velocity from the frame-start features, and those predictions set each parcel's
temperature, height (lamp bounds) and vertical velocity (speed cap); density follows. Horizontal
motion, the carrier column, phase relaxation and the fine-step metrics stay authored. The summary
gains `domain_learning.shadow` (per parcel-frame RMSE and signed gap of temperature and height, the
same as interval rates, by run third, and `unbalanced_carrier_heat_k`: the carrier-equivalent heat
the learned temperatures added beyond the authored exchange) and `parcel_response_driver:
"learned_domains"`. Frame observers for paired grading are in
`tools/validation/trech_validation/lamp_observers.py`; the suite case is
`lava_lamp_domain_learner_deploy_closed_loop` (340 K, held out). Other modes' emits are unchanged.
`deploy_trust_gate` (default `true`) passes `withhold_extrapolated` to the learner: parcels whose
rows it flags as extrapolating keep the shadow response for that frame and are counted
`handed_back`. `false` reproduces the ungated run that runs away to 407 K.
