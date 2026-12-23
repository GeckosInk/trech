// Expected output contract, comparison references and the scenario's own verdict. Every reference here
// is validation-only: measured properties of the two glasses and the textbook stress of a quenched
// plate. The physics script calls checks0 once, after the run; nothing returned feeds back.
TRECH_VALIDATIONS["glass_tumbler_flame"] = {
  "schema": "trech_scenario_validation_v1",
  "scenario": "glass_tumbler_flame",
  "scope": "A tumbler of a glass described by its batch and its cooling, full of water, on a flame. Graded: the lifted glass properties against measured values, the residual stress left by the quench against the exact cooling profile of a plate, the heat and fracture energy balances, where the break starts, and in-domain operators. The sweep grades that the same flame shatters tempered soda-lime glass, breaks annealed soda-lime glass into a few large pieces and leaves borosilicate glass whole.",
  "checks": [
    {"file": "trech_scores.jsonl", "phase": "run_end", "field": "n_events", "op": "gt", "expected": 0},
    {"file": "trech_scores.jsonl", "phase": "run_end", "field": "hook_emit_dropped_count", "op": "eq", "expected": 0, "missing": 0},
    {"tag": "glass_tumbler_summary", "field": "validation.tumbler_validated", "op": "eq", "expected": true}
  ],
  "family_case": "glass_tumbler_on_flame",
  "family_summary": "Tempered soda-lime glass: properties near measured glass, quench stress within 15 % of a plate cooled the same way, closed heat and fracture energy balances, the break on the water side of the base, operators in domain.",
  "family_checks": [
    {"id": "properties_near_measured", "tag": "glass_tumbler_summary", "field": "validation.properties_near_measured", "op": "eq", "expected": true},
    {"id": "quench_stress_matches_plate", "tag": "glass_tumbler_summary", "field": "validation.quench_stress_matches_plate", "op": "eq", "expected": true},
    {"id": "heat_balance_closed", "tag": "glass_tumbler_summary", "field": "validation.heat_balance_closed", "op": "eq", "expected": true},
    {"id": "fracture_energy_balance_closed", "tag": "glass_tumbler_summary", "field": "validation.fracture_energy_balance_closed", "op": "eq", "expected": true},
    {"id": "breaks_on_water_side", "tag": "glass_tumbler_summary", "field": "validation.breaks_on_water_side", "op": "eq", "expected": true},
    {"id": "operators_in_domain", "tag": "glass_tumbler_summary", "field": "validation.operators_in_domain", "op": "eq", "expected": true},
    {"id": "tumbler_validated", "tag": "glass_tumbler_summary", "field": "validation.tumbler_validated", "op": "eq", "expected": true}
  ],
  "family_sweeps": [
    {
      "family_case": "glass_tumbler_across_glasses",
      "summary": "The same tumbler, water and flame for soda-lime and borosilicate 3.3 glass, each tempered and annealed. Only the declared batch and cooling differ. Both soda-lime tumblers break, the annealed one first and into large pieces, the tempered one into small ones; both borosilicate tumblers hold.",
      "runs": [
        {"id": "soda_lime_tempered", "params": {}},
        {"id": "soda_lime_annealed", "params": {"cooling": "\"annealed\""}},
        {"id": "borosilicate_tempered", "params": {"glass": "\"borosilicate\""}},
        {"id": "borosilicate_annealed", "params": {"glass": "\"borosilicate\"", "cooling": "\"annealed\""}}
      ],
      "checks": [
        {"id": "validated", "each_run": true, "tag": "glass_tumbler_summary", "field": "validation.tumbler_validated", "op": "eq", "expected": true},
        {"id": "soda_lime_breaks", "each_run": ["soda_lime_tempered", "soda_lime_annealed"], "tag": "glass_tumbler_summary", "field": "broke", "op": "eq", "expected": true},
        {"id": "borosilicate_holds", "each_run": ["borosilicate_tempered", "borosilicate_annealed"], "tag": "glass_tumbler_summary", "field": "broke", "op": "eq", "expected": false},
        {"id": "tempered_shatters", "run": "soda_lime_tempered", "tag": "glass_tumbler_summary", "field": "largest_piece", "op": "lt", "expected": 0.2},
        {"id": "annealed_keeps_large_pieces", "run": "soda_lime_annealed", "tag": "glass_tumbler_summary", "field": "largest_piece", "op": "gt", "expected": 0.5},
        {"id": "tempered_holds_longer", "series_aggregate": "strictly_decreasing", "runs": ["soda_lime_tempered", "soda_lime_annealed"], "tag": "glass_tumbler_summary", "field": "failure.time_s", "op": "eq", "expected": true}
      ]
    }
  ],
  "physics_status": "experimental",
  "limitations": "The property models are distilled from published composition formulas, not trained on measurements or on Geant4 transport; the stiffness is 10-14 % below measured glass. Density, toughness, flaw depths and the fork ratio of cracks are declared. The flame is a boundary condition and the water one well-mixed parcel (authored). The water does not load the glass while it cracks. Cracks follow the mesh: pieces below about 5 mm are not resolved, piece counts and the time of the break change by several per cent with small changes of the run, and the opening cracks take only about 60 % of the toughness times their area, the rest going to mesh-scale ringing. No measured break of such a tumbler is compared: outcomes are graded as contrasts between glasses.",
  "reference": "tools/validation/trech_validation/cases.py"
};

globalThis.TRECH_CHECKS = globalThis.TRECH_CHECKS || {};
TRECH_CHECKS["glass_tumbler_flame"] = Object.assign(TRECH_CHECKS["glass_tumbler_flame"] || {}, {
// Measured room-temperature properties and the 10^12 Pa s temperature. Soda-lime container glass and
// "3.3" glass from the glass property tables; conductivity and heat capacity from the DURAN data sheet.
"measured": {
  soda_lime: { young_modulus_gpa: 72, expansion_ppm_per_k: 9.0, transition_temperature_k: 846 },
  borosilicate: { young_modulus_gpa: 64, expansion_ppm_per_k: 3.3, transition_temperature_k: 809,
                  conductivity_300k_w_mk: 1.2, heat_capacity_300k_j_kgk: 830 }
},
"tolerance": { young_modulus_gpa: 0.2, expansion_ppm_per_k: 0.05, transition_temperature_k: 0.035,
               conductivity_300k_w_mk: 0.2, heat_capacity_300k_j_kgk: 0.1 },
// A plate cooled on both faces settles into the profile cos(l z / half), where l tan l is the Biot
// number film * half / k. Its middle freezes last, at the transition temperature; from there it has
// further to shrink than the plate's mean, by (1 - sin l / l) of the way down to the air, and that
// difference stays in the cold plate as tension in its middle.
"quenchTensionMpa": function(d) {
  const m = d.material, biot = d.forming.filmWM2K * 0.5e-3 * d.shape.base_mm / m.conductivity_transition_w_mk;
  let low = 0, high = Math.PI / 2;
  for (let i = 0; i < 60; i++) {
    const l = 0.5 * (low + high);
    if (l * Math.tan(l) < biot) low = l; else high = l;
  }
  const extraK = (m.transition_temperature_k - d.forming.airK) * (1 - Math.sin(low) / low);
  return m.young_modulus_gpa * 1e3 * m.expansion_ppm_per_k * 1e-6 / (1 - m.poisson_ratio) * extraK;
},
"checks0": function(d) {
  const measured = this.measured[d.glass] || {}, m = d.material;
  const properties = Object.keys(measured).map((name) => {
    const error = m[name] / measured[name] - 1;
    return { name, lifted: m[name], measured: measured[name], relative_error: error, pass: Math.abs(error) <= this.tolerance[name] };
  });
  const near = properties.length > 0 && properties.every((p) => p.pass);
  // Half a megapascal of room: slow cooling leaves next to nothing, set by the shape rather than the plate formula.
  const tension = d.residual.base_middle_tension_mpa, plate = this.quenchTensionMpa(d);
  const quench = Math.abs(tension - plate) <= 0.15 * plate + 0.5 && d.residual.base_skin_compression_mpa > 0;
  const heat = Math.abs(d.heating.glass_balance_residual_j) < 1e-6 * Math.abs(d.heating.glass_heat_j);
  const volume = Math.abs(d.shape.mesh_volume_mm3 / d.shape.exact_volume_mm3 - 1) < 0.02;
  const f = d.fracture;
  const balance = f ? (f.elastic_j + f.kinetic_j + f.cohesion_j + f.contact_j + f.damping_j) / f.stored_j - 1 : null;
  const fracture = f ? Math.abs(balance) < 3e-3 && f.cohesion_j > 0 : null;
  const waterSide = d.broke ? d.failure.position_mm[2] > 0.5 * d.shape.base_mm : null;
  const o = d.operators;
  const inDomain = o.glass_out_of_domain === 0 && o.film_out_of_domain <= 0.01 * o.film_inferences;
  return {
    properties, properties_near_measured: near,
    plate_quench_tension_mpa: plate, quench_stress_relative_error: tension / plate - 1, quench_stress_matches_plate: quench,
    heat_balance_closed: heat, mesh_volume_matches_shape: volume,
    fracture_energy_balance_error: balance, fracture_energy_balance_closed: fracture,
    cohesion_over_toughness_area: f ? f.cohesion_j / f.surface_j : null,
    breaks_on_water_side: waterSide, operators_in_domain: inDomain,
    // Null means the glass held, so there was no break to grade.
    tumbler_validated: near && quench && heat && volume && fracture !== false && waterSide !== false && inDomain
  };
}
});
