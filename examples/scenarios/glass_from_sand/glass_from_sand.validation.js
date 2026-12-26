// Expected output contract; numerical family tolerances remain in the referenced validators.
TRECH_VALIDATIONS["glass_from_sand"] = {
  "schema": "trech_scenario_validation_v1",
  "scenario": "glass_from_sand",
  "scope": "Making glass: a material that does not exist when the run starts.",
  "checks": [
    {
      "file": "trech_scores.jsonl",
      "phase": "run_end",
      "field": "n_events",
      "op": "gt",
      "expected": 0
    },
    {
      "file": "trech_scores.jsonl",
      "phase": "run_end",
      "field": "hook_emit_dropped_count",
      "op": "eq",
      "expected": 0,
      "missing": 0
    }
  ],
  "physics_status": "operator_backed",
  "limitations": "",
  "reference": "tools/validation/trech_validation/cases.py"
};
globalThis.TRECH_CHECKS = globalThis.TRECH_CHECKS || {};
TRECH_CHECKS["glass_from_sand"] = {
"expectations0": function(CHARGE_HEIGHT_MM, KIND_MELT, allConserved, materialKinds, pairKinds, state, summary, totalInferences, conductionSource) {
  const setConduction = conductionSource === "set_network";
  const conservativeConduction = conductionSource === "conservative_set" || conductionSource === "message_passing";
  return {
        geant4_material_base_present:
          Object.keys(state.probes).length === 4 &&
          Object.values(state.probes).every((p) => p.density_g_per_cm3 > 0.0),
        cascade_supplied_conditions:
          isFinite(state.params.calcination_onset_k) &&
          state.params.calcination_onset_k > 0.0 &&
          state.params.calcination_onset_k < state.params.melt_onset_k &&
          state.params.melt_onset_k < state.params.fusion_onset_k,
        // The point of the scenario: the product did not exist at t=0.
        product_material_created:
          state.history.length > 0 && state.history[0].glass_units === 0 &&
          summary.glass_units > 0,
        material_class_changed_during_run:
          state.transitions.toMelt > 0 && state.transitions.toGlass > 0 &&
          materialKinds.length === 3,
        // Per-material inference actually happened, in all three operators.
        // With learn_domains=deploy a frozen learner, not a per-material
        // operator, drives the thermal update: only chemistry and conduction
        // select per material then.
        per_material_operator_selection:
          (state.selection.evolve.length > 0 || state.shadow.calls > 0) &&
          state.selection.react.length > 0 &&
          state.selection.interact.length > 0 &&
          (state.routing.calls > 0
            // Domain grouping: the unnamed groups the engine routed include the
            // melt operators of both families.
            ? Object.values(state.routing.groups).some((p) => p.indexOf("thermal_" + KIND_MELT) >= 0) &&
              Object.values(state.routing.groups).some((p) => p.indexOf("chemistry_" + KIND_MELT) >= 0)
            : (state.shadow.calls > 0 || state.selection.evolve.some((s) => s.indexOf(KIND_MELT) >= 0)) &&
              state.selection.react.some((s) => s.indexOf(KIND_MELT) >= 0)),
        // Pair path: several pair-material operators ran. Set path: the
        // neighbour-set models of at least two cell materials ran, in domain,
        // and their net heat error stays a small fraction of the heat moved.
        // Conservative set: the message ran in its measured domain and, applied equal and
        // opposite, left only rounding (1e-9 of the heat moved).
        per_pair_material_conduction: conservativeConduction
          ? state.conductionSet.stages > 0 && state.conductionSet.domainMeasured &&
            Math.abs(state.conductionSet.netHeatKCells) <=
              1e-9 * Math.max(1e-12, state.conductionSet.movedHeatKCells)
          : setConduction
          ? Object.keys(state.conductionSet.kinds).length >= 2 &&
            state.conductionSet.domainMeasured &&
            Math.abs(state.conductionSet.netHeatKCells) <=
              0.05 * Math.max(1e-12, state.conductionSet.movedHeatKCells)
          : pairKinds.length >= 3,
        formed_glass_has_no_further_chemistry: state.unclaimedGlassCells > 0,
        exact_atom_conservation: allConserved,
        chemistry_respects_inferred_onsets:
          state.accepted.soda_calcination > 0 && state.accepted.lime_calcination > 0 &&
          state.accepted.glass_fusion > 0 &&
          state.minCalcinationTemperatureK >= state.params.calcination_onset_k &&
          state.minFusionTemperatureK >= state.params.fusion_onset_k,
        // Heat only enters at the floor, so the first glass must appear low.
        conversion_follows_the_thermal_gradient:
          state.firstGlassHeightMm !== null &&
          state.firstGlassHeightMm < 0.5 * CHARGE_HEIGHT_MM,
        every_inference_accounted: totalInferences > 0 &&
          state.inference.draws > 0 && state.inference.draws <= state.inference.react
      }; }
};

// --- Validation field: the charge temperature graded against the engine's field methods ----
// Validation only. A scenario never declares a continuum field (root AGENTS.md, "Fields emerge;
// scenarios never declare them"). This companion declares the furnace charge to
// ctx.evolveField so the engine's registered methods are graded against the run's own
// per-material operator temperatures (the reference, a validation teacher). The engine selects
// per context domain. The record is emitted and never fed back into the furnace.
// Property source: the cascade's per-face conduction coefficient c (1/s) on the cell pitch
// gives the diffusivity c * pitch^2; a floor or roof contact is one face at the same c.
const GLASS_CHARGE_FIELD = {enabled: null};
// The parameter is read once and declared while the script loads (the physics script calls
// observeFrameEmits to reserve the emit), so `--param engine_field_evolution=false` is a known
// override. Read only from the first hook, it was unknown when the CLI checked its overrides.
function glassChargeFieldEnabled() {
  if (GLASS_CHARGE_FIELD.enabled === null) {
    const field = GLASS_CHARGE_FIELD;
    field.enabled = !!TRECH_PARAMETER("engine_field_evolution");
    field.exportState = TRECH_PARAMETER("export_field_state");
    field.recordArbitration = TRECH_PARAMETER("record_field_arbitration");
    field.exportRows = TRECH_PARAMETER("export_field_rows");
    const frozen = TRECH_PARAMETER("frozen_field_state"), learned = TRECH_PARAMETER("continue_field_state");
    const path = frozen || learned;
    if (!field.enabled && (field.exportState || field.recordArbitration || path))
      throw new Error("Field validation state and arbitration records require engine_field_evolution=true");
    if (frozen && learned) throw new Error("Use either frozen_field_state or continue_field_state, not both");
    if (field.exportRows && !field.exportState) throw new Error("export_field_rows needs export_field_state=true");
    if (path) {
      field.restored = TRECH_READ_JSON(path.startsWith("/") ? path : "../../../" + path);
      if (!field.restored) throw new Error("Missing field validation state in " + path);
      field.frozen = !!frozen;
    }
  }
  return GLASS_CHARGE_FIELD.enabled;
}
// Reserve room for the final validation state and the arbitration records only when requested.
TRECH_CHECKS["glass_from_sand"].observePayloadBytes = function() {
  if (GLASS_CHARGE_FIELD.exportRows) return 134217728;  // the learners' rows as well
  return GLASS_CHARGE_FIELD.exportState || GLASS_CHARGE_FIELD.recordArbitration ? 16777216 : 0;
};
// Emits per tick the observer adds (the scenario reserves them in its hook budget).
TRECH_CHECKS["glass_from_sand"].observeFrameEmits = function() { return glassChargeFieldEnabled() ? 1 : 0; };
TRECH_CHECKS["glass_from_sand"].observeFrame = function(ctx, observed) {
  if (!glassChargeFieldEnabled()) return;
  const {cells, final, tick, timeS, params, geometry: g, conditions} = observed;
  const CELL_COUNT = g.cellCount, CELL_PITCH_MM = g.cellPitchMm;
  const c = params.conduction_coefficient;
  const rate = new Array(CELL_COUNT).fill(0.0), target = new Array(CELL_COUNT).fill(conditions.ambientTemperatureK);
  for (let i = 0; i < CELL_COUNT; ++i) {
    if (cells.boundary[i] === "floor") { rate[i] = c; target[i] = conditions.furnaceTemperatureK; }
    else if (cells.boundary[i] === "roof") { rate[i] = c; target[i] = conditions.ambientTemperatureK; }
  }
  const spec = {name: "glass_charge", time_s: timeS, reference: Array.from(cells.temperature_k),
    exchanges: {rate_per_s: rate, target}, report: final ? "summary" : "step"};
  if (tick === 0) {
    const half = 0.5 * g.crucibleWidthMm, pitchY = g.chargeHeightMm / g.side;
    const lo = [], hi = [];
    for (let i = 0; i < CELL_COUNT; ++i) {
      lo.push([cells.x[i] + half - 0.5 * CELL_PITCH_MM, cells.y[i] - 0.5 * pitchY, cells.z[i] + half - 0.5 * CELL_PITCH_MM]);
      hi.push([cells.x[i] + half + 0.5 * CELL_PITCH_MM, cells.y[i] + 0.5 * pitchY, cells.z[i] + half + 0.5 * CELL_PITCH_MM]);
    }
    Object.assign(spec, {
      // The reference is the run's own operator output: the summary labels the grading so.
      reference_kind: "teacher",
      region: {shape: "box", size_mm: [g.crucibleWidthMm, g.chargeHeightMm, g.crucibleWidthMm]},
      cells: {min_mm: lo, max_mm: hi},
      values: Array.from(cells.temperature_k),
      // A granular batch and a viscous melt: no flow property (viscosity, expansion, body
      // force) is inferred, so none is declared.
      properties: {diffusivity_m2_s: 1e-6 * c * CELL_PITCH_MM * CELL_PITCH_MM}});
    if (GLASS_CHARGE_FIELD.restored) spec.options = {warm_start: GLASS_CHARGE_FIELD.restored, frozen: GLASS_CHARGE_FIELD.frozen};
    if (GLASS_CHARGE_FIELD.recordArbitration) spec.options = Object.assign({record_arbitration: true}, spec.options);
  }
  if (final && GLASS_CHARGE_FIELD.exportState) {
    spec.export_state = true;
    spec.export_rows = GLASS_CHARGE_FIELD.exportRows;
  }
  const record = ctx.evolveField(spec);
  if (record) {
    ctx.emit("field_evolution", Object.assign({scenario: "glass_from_sand", tick,
      reference_role: "validation teacher: the run's per-material operator temperatures", feeds_back: false,
      property_sources: "diffusivity = cascade conduction_coefficient x cell pitch^2; floor/roof contacts " +
        "relax at the same coefficient toward the furnace/ambient temperature"}, record));
  }
};
