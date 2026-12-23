// Output integrity only. Held-out response/Monte Carlo acceptance lives in the
// dedicated particle-observer validator, not in production inference.
TRECH_VALIDATIONS.particle_observer_cascade = {
  schema: "trech_scenario_validation_v1", scenario: "particle_observer_cascade",
  scope: "An experimental Geant4-trained atomic/nano/meso candidate predicts before an independent Monte Carlo run; model acceptance remains gated by independent holdouts.",
  checks: [
    {file: "trech_scores.jsonl", phase: "run_end", field: "n_events", op: "gt", expected: 0},
    {file: "trech_scores.jsonl", phase: "run_end", field: "hook_emit_dropped_count", op: "eq", expected: 0, missing: 0}
  ],
  physics_status: "learned_geant4_transport_candidate",
  limitations: "Unit-density CHNO homogeneous cube, central gamma +z, QBBC_LIV, 10–30 keV. Not measured matter density, chemical bonding or independently validated experimental physics.",
  reference: "scripts/validate_particle_observer.py"
};

// --- Rival study: two trained observers graded against independent Geant4 runs ----------------
// Validation only, off by default. The default run uses one meso observer. This companion can also
// declare the archived first-campaign observer (data/particle_observer/attempt1), a rival: same
// band, same two outputs, fewer training runs. `rival_rows` names stored Geant4 Monte Carlo
// tallies of conditions neither model was trained on (scripts/validate_observer_rivals.py). Each
// row is one ctx.cascade call whose `reference` is the tally, so the evidence is not one of the
// rivals, and the engine's arbiter learns which observer, or their mean, to use where. With
// `rival_state` (an earlier run's exported arbiters) the choice is deployed frozen: the rows grade
// it and teach nothing. Nothing feeds back into the scenario's own prediction.
const OBSERVER_RIVALS = {rows: null};
globalThis.TRECH_CHECKS = globalThis.TRECH_CHECKS || {};
TRECH_CHECKS["particle_observer_cascade"] = {
  // Extra model declarations, emits and payload bytes; all empty when the study is off, so the
  // default configuration is unchanged.
  rivalSetup() {
    const path = TRECH_PARAMETER("rival_rows"), state = TRECH_PARAMETER("rival_state");
    const read = name => TRECH_READ_JSON(name.startsWith("/") ? name : "../../../" + name);
    if (!path) {
      if (state) throw new Error("rival_state needs rival_rows");
      return {models: [], emits: 0, payloadBytes: 0};
    }
    const evidence = read(path);
    if (evidence.schema !== "trech_observer_rival_evidence_v1" || !evidence.rows.length)
      throw new Error("rival_rows must hold a trech_observer_rival_evidence_v1 table");
    OBSERVER_RIVALS.rows = evidence.rows;
    OBSERVER_RIVALS.state = state ? read(state) : null;
    return {models: [{name: "particle_observer_first", scale: "meso",
        path: "data/particle_observer/attempt1/observer_response.json"}],
      emits: evidence.rows.length + 1, payloadBytes: 16777216};
  },
  gradeRivals(ctx) {
    if (!OBSERVER_RIVALS.rows) return;
    const names = ["particle_observer", "particle_observer_first"];
    const frozen = OBSERVER_RIVALS.state !== null;
    if (frozen && !ctx.restoreArbitration(OBSERVER_RIVALS.state, {frozen: true}))
      throw new Error("The rival study needs predictive mode");
    for (const row of OBSERVER_RIVALS.rows) {
      const facts = ctx.cascade(row.inputs, names, {reference: row.labels, record_arbitration: true});
      if (!facts) throw new Error("The rival study needs predictive mode");
      ctx.emit("observer_rivals", {id: row.id, frozen, reference_role: "independent Geant4 Monte Carlo tallies",
        feeds_back: false, chosen: {uncollided_fraction: facts.uncollided_fraction,
          deposited_energy_fraction: facts.deposited_energy_fraction},
        arbitration: facts.__cascade.rival_arbitration.sets[0]});
    }
    if (!frozen) ctx.emit("observer_rival_state", ctx.arbitrationState());
  }
};
