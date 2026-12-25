// Typed inputs for CLI, libraries and Studio. Factories resolve at the physics declaration.
TRECH_PARAMETERS({
"duration_s": function() { return Object.assign({}, {
  label: "Physical duration", group: "Time", unit: "s",
  description: "How long the same stateful thermofluid solver advances.",
  default: 600.0, min: 30.0, max: 3600.0, step: 30.0
}, {type: "number"}); },
"playback_duration_s": function() { return Object.assign({}, {
  label: "Playback duration", group: "Time", unit: "s",
  description: "Display time paired with the retained physical clock.",
  default: 10.0, min: 1.0, max: 120.0, step: 1.0
}, {type: "number"}); },
"precision_profile": function() { return Object.assign({}, {
  label: "Precision profile", group: "Precision",
  description: "Moves every declared axis one rung; individual controls below still override it.",
  default: "balanced", choices: helpers.precision.names()
}, {type: "choice"}); },
"simulation_ticks": function() { return Object.assign({}, {
  label: "Output / Geant4 ticks", group: "Precision", unit: "ticks",
  description: "Geant4 events and emitted states; internal physics uses bounded finer steps.",
  default: BALANCED_TICKS, min: 10, max: 2000, step: 10
}, {type: "integer"}); },
"wax_representatives": function() { return Object.assign({}, {
  label: "Persistent wax parcels", group: "Precision", unit: "parcels",
  description: "Spatial solver resolution; inventory volume stays fixed as parcel count changes.",
  default: BALANCED_PARCELS, min: 120, max: 480, step: 60
}, {type: "integer"}); },
"max_physics_step_s": function() { return Object.assign({}, {
  label: "Maximum physics step", group: "Precision", unit: "s",
  description: "Temporal solver resolution; smaller steps refine heat, phase, and motion updates.",
  default: BALANCED_PHYSICS_STEP_S, min: 0.1, max: 1.0, step: 0.1
}, {type: "number"}); },
"render_surface_grid_mm": function() { return Object.assign({}, {
  label: "Wax surface grid", group: "Representation", unit: "mm",
  description: "Metaball display precision only; changes no simulated parcel state.",
  default: BALANCED_SURFACE_GRID_MM, min: 0.75, max: 2.5, step: 0.25
}, {type: "number"}); },
"heater_temperature_k": function() { return Object.assign({}, {
  label: "Heater temperature", group: "Conditions", unit: "K",
  description: "Lower thermal boundary condition; changing it changes the inferred response.",
  default: 333.15, min: 310.0, max: 350.0, step: 1.0
}, {type: "number"}); },
"detect_domains": function() { return Object.assign({}, {
  label: "Detect statistical domains", group: "Inference",
  description: "Record spatial subdivisions of the wax population at each output frame.",
  default: false
}, {type: "boolean"}); },
"domain_method": function() { return {
  type: "choice", label: "Domain detector", group: "Inference", default: "projected",
  choices: ["projected", "density"],
  description: "Choose projected gaps or density-connected parcels for recorded subdivisions."
}; },
"learn_domains": function() { return Object.assign({}, {
  label: "Learn response domains", group: "Inference",
  description: "learn = the engine grows unlabelled response domains of the frame-scale parcel " +
               "response (heating rate and vertical velocity over one output interval) from the " +
               "fine physics steps, graded prequentially against a pooled law; evaluate = a frozen " +
               "learner (domain_learner_model) is graded on this run; both leave the lamp unchanged. " +
               "deploy = the frozen learner drives each parcel's temperature, height and vertical " +
               "velocity every output frame; the authored step laws from the same state run as a shadow.",
  default: "off", choices: ["off", "learn", "evaluate", "deploy"]
}, {type: "choice"}); },
"domain_learner_model": function() { return {
  type: "string", default: "", group: "Inference", label: "Domain learner state",
  description: "trech_domain_learner_v1 state: warm start for learn, the frozen model for evaluate and deploy. " +
               "Repository-relative unless absolute."
}; },
"deploy_trust_gate": function() { return {
  type: "boolean", label: "Deploy trust gate", group: "Inference", default: true,
  description: "deploy only: the engine withholds predictions its frozen learner flags as " +
               "extrapolating, and those parcels keep the authored response for that frame. Off " +
               "lets the learner drive every parcel (the ungated closed loop runs away)."
}; },
"export_field_state": function() { return {
  type: "boolean", label: "Export field validation state", group: "Inference", default: false,
  description: "Include the learned field state without training rows in the final field_evolution record."
}; },
"frozen_field_state": function() { return {
  type: "string", label: "Frozen field validation state", group: "Inference", default: "",
  description: "Grade using a saved trech_field_evolution_v1 JSON file. Repository-relative or absolute. Validation only."
}; },
"continue_field_state": function() { return {
  type: "string", label: "Field validation state to go on learning from", group: "Inference", default: "",
  description: "Start from a saved trech_field_evolution_v1 JSON file and keep learning, so one state can learn " +
               "several conditions in turn. Save it with export_field_rows=true. Repository-relative or absolute. Validation only."
}; },
"export_field_rows": function() { return {
  type: "boolean", label: "Export the field state's training rows", group: "Inference", default: false,
  description: "Add the learners' stored rows to the exported state, so a later run can keep learning from them " +
               "(continue_field_state). A frozen run does not need them. Validation only."
}; },
"record_field_arbitration": function() { return {
  type: "boolean", label: "Record field arbitration", group: "Inference", default: false,
  description: "Include each call's arbitration record (the exact batch the engine's arbiter saw and what it chose) " +
               "in the field_evolution records, for offline replay. Validation only."
}; },
"engine_field_evolution": function() { return {
  type: "boolean", label: "Validate engine field methods", group: "Inference", default: true,
  description: "Validation only: the validation companion declares the carrier column to " +
               "ctx.evolveField, and the engine's methods are graded against the lamp's authored " +
               "column (the reference). The scenario declares no field. Never feeds back."
}; },
"ambient_temperature_k": function() { return Object.assign({}, {
  label: "Ambient temperature", group: "Conditions", unit: "K",
  description: "Upper/wall thermal boundary and initial carrier temperature.",
  default: 296.15, min: 285.0, max: 310.0, step: 1.0
}, {type: "number"}); }
});
globalThis.TRECH_UI_DESCRIPTOR = undefined;
