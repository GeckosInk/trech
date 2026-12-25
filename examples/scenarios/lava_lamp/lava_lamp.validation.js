// Expected output contract; numerical family tolerances remain in the referenced validators.
TRECH_VALIDATIONS["lava_lamp"] = {
  "schema": "trech_scenario_validation_v1",
  "scenario": "lava_lamp",
  "scope": "A parameterized lava-lamp thermofluid scenario. Duration is an input, not an identity.",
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
  "physics_status": "operator_partial",
  "limitations": "thermal, phase, pair-interface and buoyancy/drag state evolution",
  "reference": "tools/validation/trech_validation/cases.py"
};
globalThis.TRECH_CHECKS = globalThis.TRECH_CHECKS || {};
TRECH_CHECKS["lava_lamp"] = {
"expectations0": function(APPARATUS, MAX_SPEED_MM_S, NOMINAL_WAX_VOLUME_MM3, PARCEL_SPACING_MM, Z_MAX_MM, Z_MIN_MM, bitCount, g4Seeded, idChecksum, state) { return {
      geant4_material_and_composition_base_present:
        state.carrierReferenceDensityGcm3 > 0.0 && state.waxColdDensityGcm3 > 0.0 &&
        Number(state.waxProbe.electron_density_per_cm3) > 0.0 &&
        state.geant4Events === APPARATUS.outputTicks && state.geant4Steps > 0,
      cascade_supplies_integrator_coefficients:
        state.cascade.__cascade.stagesRun === 2 && g4Seeded &&
        state.params.meltingTemperatureK > APPARATUS.ambientTemperatureK &&
        state.params.waxThermalExpansionPerK > 0.0 &&
        state.params.waxHeatExchangePerS > 0.0 && state.params.cohesionAccelMmS2 >= 0.0 &&
        state.params.interfaceVelocityCouplingPerS > 0.0 &&
        state.params.carrierCirculationMmS > 0.0 && state.params.carrierAdvectionPerS > 0.0 &&
        state.params.carrierVorticityPerS > 0.0 && state.params.lateralPlumeFraction > 0.0,
      persistent_particle_identity:
        state.ids.length === state.n && idChecksum === state.identityChecksum,
      configured_duration_reached:
        Math.abs(state.lastPhysicalTimeS - APPARATUS.durationS) < 1e-8 &&
        state.lastFrame === APPARATUS.outputTicks,
      one_frame_per_geant4_tick:
        state.geant4Events === APPARATUS.outputTicks && state.lastFrame === state.geant4Events,
      bounded_step_state_integration:
        state.physicsSteps >= Math.floor(APPARATUS.durationS / APPARATUS.physicsStepS) &&
        Math.abs(state.physicsTimeS - APPARATUS.durationS) < 1e-8,
      precision_controls_are_independent:
        Math.abs(state.n * PARCEL_SPACING_MM * PARCEL_SPACING_MM * PARCEL_SPACING_MM -
          NOMINAL_WAX_VOLUME_MM3) < 1e-8 &&
        APPARATUS.physicsStepS > 0.0 && APPARATUS.outputTickIntervalS > 0.0 &&
        APPARATUS.renderSurfaceGridMm > 0.0,
      thermodynamic_phase_response:
        state.maxMeanLiquidFraction - state.minMeanLiquidFraction > 0.10,
      density_crossing_drives_buoyancy:
        state.heavierThanCarrierSteps > 0 && state.lighterThanCarrierSteps > 0,
      bidirectional_motion_emerged:
        state.upwardPhysicsSteps > 0 && state.downwardPhysicsSteps > 0,
      thermally_caused_reversal:
        state.buoyancySignChanges > 0 && state.motionSignChanges > 0 &&
        state.buoyancyAlignedSteps > state.buoyancyOpposedSteps,
      substantial_vertical_transport:
        state.maxParticleZMm > 0.55 * APPARATUS.liquidHeightMm &&
        state.maxMeanZMm - state.minMeanZMm > 0.45 * APPARATUS.liquidHeightMm,
      volumetric_convection_not_axis_locked:
        state.maxMeanXMm - state.minMeanXMm > 0.12 * APPARATUS.innerRadiusMm &&
        state.maxMeanYMm - state.minMeanYMm > 0.12 * APPARATUS.innerRadiusMm &&
        state.centroidXyPathMm > APPARATUS.innerRadiusMm &&
        bitCount(state.centroidAzimuthMask) >= 6 &&
        state.lateralPhysicsSteps > 0.5 * state.physicsSteps,
      velocity_cap_not_driving_motion: state.velocityClampCount === 0,
      bounded_continuous_motion:
        state.minParticleZMm >= Z_MIN_MM - 1e-8 &&
        state.maxParticleZMm <= Z_MAX_MM + 1e-8 &&
        state.maxSpeedMmS <= MAX_SPEED_MM_S + 1e-8 &&
        state.maxFrameDisplacementMm <=
          MAX_SPEED_MM_S * APPARATUS.outputTickIntervalS * 1.05 + 1e-6,
      topology_computed_from_neighbours:
        Number.isFinite(state.minComponents) && Number.isFinite(state.maxComponents) &&
        state.minComponents > 0 && state.maxComponents > 0,
      visible_surface_coalescence_and_fission:
        state.renderMergeEvents > 0 && state.renderSplitEvents > 0 &&
        state.minRenderComponents === 1 && state.maxRenderComponents >= 3 &&
        state.renderMergedFrames >= Math.max(6, Math.floor((state.lastFrame + 1) * 0.15)),
      parcel_surface_lineage_retained:
        state.parcelSurfaceMergeEvents > 0 && state.parcelSurfaceSplitEvents > 0 &&
        state.minParcelSurfaceComponents === 1 && state.maxParcelSurfaceComponents >= 4 &&
        state.parcelSurfaceMergedFrames >= Math.max(6, Math.floor((state.lastFrame + 1) * 0.15)),
      blob_topology_temporally_coherent:
        state.topologyChanges <= Math.ceil(APPARATUS.outputTicks * 0.45) &&
        state.maxRenderComponents <= 10
    }; }
};

// --- Validation field: the carrier column graded against the engine's field methods --------
// Validation only. A scenario never declares a continuum field (root AGENTS.md, "Fields emerge;
// scenarios never declare them"). This companion declares the lamp's carrier column to
// ctx.evolveField so the engine's registered methods are graded against the lamp's authored
// column (the reference, a validation teacher). The engine selects per context domain. The
// record is emitted and never fed back into the lamp.
const LAVA_LAMP_FIELD = {enabled: null, lastTimeS: 0.0};
function lavaLampFieldEnabled() {
  if (LAVA_LAMP_FIELD.enabled === null) {
    const field = LAVA_LAMP_FIELD;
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
  return LAVA_LAMP_FIELD.enabled;
}
// Reserve room for the final validation state and the arbitration records only when requested.
TRECH_CHECKS["lava_lamp"].observePayloadBytes = function() {
  if (LAVA_LAMP_FIELD.exportRows) return 134217728;  // the learners' rows as well
  return LAVA_LAMP_FIELD.exportState || LAVA_LAMP_FIELD.recordArbitration ? 16777216 : 0;
};
// Emits per output frame the observer adds (the scenario reserves them in its hook budget).
TRECH_CHECKS["lava_lamp"].observeFrameEmits = function() { return lavaLampFieldEnabled() ? 1 : 0; };
TRECH_CHECKS["lava_lamp"].observeFrame = function(ctx, observed) {
  if (!lavaLampFieldEnabled()) return;
  const {state, apparatus: APPARATUS, timeS, frameIndex, final} = observed;
  if (frameIndex === 0) LAVA_LAMP_FIELD.lastTimeS = 0.0;
  const cells = APPARATUS.carrierThermalCells, slab = APPARATUS.liquidHeightMm / cells;
  const R = APPARATUS.innerRadiusMm, interval = timeS - LAVA_LAMP_FIELD.lastTimeS;
  const rate = new Array(cells).fill(0.0), target = new Array(cells).fill(APPARATUS.ambientTemperatureK);
  rate[0] = state.params.heaterCouplingPerS; target[0] = APPARATUS.heaterTemperatureK;
  rate[cells - 1] = state.params.topCoolingPerS;
  const load = Array.from(state.carrierWaxHeatFrameK, k => (interval > 0.0 ? k / interval : 0.0));
  const spec = {name: "lamp_carrier", time_s: timeS, reference: Array.from(state.carrierTemperatureK),
    exchanges: {rate_per_s: rate, target, load_per_s: load}, report: final ? "summary" : "step"};
  if (frameIndex === 0) {
    Object.assign(spec, {
      // The reference is the lamp's own authored column: the summary labels the grading so.
      reference_kind: "teacher",
      region: {shape: "cylinder", radius_mm: R, length_mm: APPARATUS.liquidHeightMm},
      cells: {min_mm: Array.from({length: cells}, (_, c) => [-R, -R, c * slab]),
        max_mm: Array.from({length: cells}, (_, c) => [R, R, (c + 1) * slab])},
      values: Array.from(state.carrierTemperatureK),
      properties: {
        kinematic_viscosity_m2_s: state.params.effectiveDynamicViscosityPaS /
          (1000.0 * state.carrierReferenceDensityGcm3),
        diffusivity_m2_s: 1e-6 * state.params.carrierThermalDiffusivityMm2S,
        expansion_per_unit: state.params.carrierThermalExpansionPerK,
        body_acceleration_m_s2: [0.0, 0.0, -9.81]}});
    if (LAVA_LAMP_FIELD.restored) spec.options = {warm_start: LAVA_LAMP_FIELD.restored, frozen: LAVA_LAMP_FIELD.frozen};
    if (LAVA_LAMP_FIELD.recordArbitration) spec.options = Object.assign({record_arbitration: true}, spec.options);
  }
  if (final && LAVA_LAMP_FIELD.exportState) {
    spec.export_state = true;
    spec.export_rows = LAVA_LAMP_FIELD.exportRows;
  }
  const record = ctx.evolveField(spec);
  LAVA_LAMP_FIELD.lastTimeS = timeS;
  if (record) {
    ctx.emit("field_evolution", Object.assign({scenario: "lava_lamp", frame: frameIndex,
      reference_role: "validation teacher: the lamp's authored carrier column", feeds_back: false,
      property_sources: "viscosity = cascade effective dynamic viscosity / Geant4 carrier density; " +
        "diffusivity and expansion = cascade carrier outputs"}, record));
  }
};
