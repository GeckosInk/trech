// Expected output contract, comparison references and the scenario's own verdict. Every reference here
// is validation-only: the textbook stress of a tube with round ends under pressure, and the steam table.
// The physics script calls checks0 once, after the run; nothing returned feeds back.
TRECH_VALIDATIONS["glass_vessel_burst"] = {
  "schema": "trech_scenario_validation_v1",
  "scenario": "glass_vessel_burst",
  "scope": "A sealed glass capsule, half full of water, in a hot oven. Graded: the pressure and the heat of the sealed water against the steam table, the pressure at which the glass gives way (or the one it holds) against the closed-form stress of a thick tube with round ends, the heat balance of the glass, the fracture energy balance with the work the steam does, and in-domain operators. The sweep grades that the same vessel holds when tempered or in a cooler oven and that a thicker wall bursts at a higher pressure.",
  "checks": [
    {"file": "trech_scores.jsonl", "phase": "run_end", "field": "n_events", "op": "gt", "expected": 0},
    {"file": "trech_scores.jsonl", "phase": "run_end", "field": "hook_emit_dropped_count", "op": "eq", "expected": 0, "missing": 0},
    {"tag": "glass_vessel_summary", "field": "validation.vessel_validated", "op": "eq", "expected": true}
  ],
  "family_case": "glass_vessel_under_steam",
  "family_summary": "Annealed soda-lime glass, 2 mm wall, half full of water, 525 K oven: the steam bursts the vessel within 12 % of the closed-form pressure, the water follows the steam table, and the heat and fracture energy balances close with the work of the steam booked.",
  "family_checks": [
    {"id": "bursts", "tag": "glass_vessel_summary", "field": "burst", "op": "eq", "expected": true},
    {"id": "burst_pressure_matches_closed_form", "tag": "glass_vessel_summary", "field": "validation.verdict_matches_closed_form", "op": "eq", "expected": true},
    {"id": "water_follows_steam_table", "tag": "glass_vessel_summary", "field": "validation.water_follows_steam_table", "op": "eq", "expected": true},
    {"id": "heat_balance_closed", "tag": "glass_vessel_summary", "field": "validation.heat_balance_closed", "op": "eq", "expected": true},
    {"id": "fracture_energy_balance_closed", "tag": "glass_vessel_summary", "field": "validation.fracture_energy_balance_closed", "op": "eq", "expected": true},
    {"id": "operators_in_domain", "tag": "glass_vessel_summary", "field": "validation.operators_in_domain", "op": "eq", "expected": true},
    {"id": "vessel_validated", "tag": "glass_vessel_summary", "field": "validation.vessel_validated", "op": "eq", "expected": true}
  ],
  "family_sweeps": [
    {
      "family_case": "glass_vessel_across_walls_and_ovens",
      "summary": "The same capsule and water with one declaration changed at a time. The annealed 2 mm vessel bursts in a 525 K oven; it holds when it is tempered or when the oven is at 470 K; with a 3 mm wall it bursts later, at a higher pressure.",
      "runs": [
        {"id": "annealed", "params": {}},
        {"id": "tempered", "params": {"cooling": "\"tempered\""}},
        {"id": "cooler_oven", "params": {"oven_temperature_k": "470"}},
        {"id": "thicker_wall", "params": {"wall_mm": "3"}}
      ],
      "checks": [
        {"id": "validated", "each_run": true, "tag": "glass_vessel_summary", "field": "validation.vessel_validated", "op": "eq", "expected": true},
        {"id": "annealed_bursts", "each_run": ["annealed", "thicker_wall"], "tag": "glass_vessel_summary", "field": "burst", "op": "eq", "expected": true},
        {"id": "tempered_or_cooler_holds", "each_run": ["tempered", "cooler_oven"], "tag": "glass_vessel_summary", "field": "burst", "op": "eq", "expected": false},
        {"id": "thicker_wall_bursts_higher", "series_aggregate": "strictly_increasing", "runs": ["annealed", "thicker_wall"], "tag": "glass_vessel_summary", "field": "at_burst.gauge_mpa", "op": "eq", "expected": true}
      ]
    }
  ],
  "physics_status": "experimental",
  "limitations": "The glass and water operators are distilled from published formulas and the steam table, not trained on Geant4 transport; the film of the steam and air on the glass (25 W/m2K) is declared. Flaws are drawn, not measured, so another vessel of the same kind bursts at another pressure. After the glass gives way the trapped gas expands by an authored law, it does not enter the cracks or leak through them, and the hot water does not flash to steam, so the speed of the pieces is not a prediction of a real steam explosion. The pieces are as small as the mesh allows: their number follows the mesh and is not a prediction. No measured burst is compared.",
  "reference": "tools/validation/trech_validation/cases.py"
};

globalThis.TRECH_CHECKS = globalThis.TRECH_CHECKS || {};
TRECH_CHECKS["glass_vessel_burst"] = Object.assign(TRECH_CHECKS["glass_vessel_burst"] || {}, {
// Saturated water from the steam table: temperature (K), pressure (MPa), specific volumes of the liquid
// and the steam (m3/kg), internal energies of the liquid and the steam (kJ/kg).
"steamTable": [
  [293.15, 0.0023392, 0.001002, 57.762, 83.913, 2402.3],
  [323.15, 0.012352, 0.001012, 12.026, 209.33, 2442.7],
  [373.15, 0.10142, 0.001043, 1.6720, 419.06, 2506.0],
  [423.15, 0.47616, 0.001091, 0.39248, 631.66, 2559.1],
  [473.15, 1.5549, 0.001157, 0.12721, 850.46, 2594.2],
  [523.15, 3.9762, 0.001252, 0.050085, 1080.7, 2601.8],
  [573.15, 8.5879, 0.001404, 0.021659, 1332.7, 2563.6]
],
"saturated": function(temperatureK) {
  const rows = this.steamTable, i = Math.max(1, rows.findIndex((row, k) => k === rows.length - 1 || row[0] >= temperatureK)), a = rows[i - 1], b = rows[i];
  const line = (temperatureK - a[0]) / (b[0] - a[0]), inverse = (1 / temperatureK - 1 / a[0]) / (1 / b[0] - 1 / a[0]);
  const mix = (k) => a[k] + line * (b[k] - a[k]), power = (k) => a[k] * Math.pow(b[k] / a[k], inverse);  // pressure and steam volume are straight against 1/T
  return { pressureMpa: power(1), liquidM3Kg: mix(2), steamM3Kg: power(3), liquidKjKg: mix(4), steamKjKg: mix(5) };
},
// Water, steam and the air sealed in with them share a rigid vessel at one temperature: the volumes fix
// how much is steam, the air follows the gas law, and the heat taken is the rise in internal energy.
"sealedWater": function(d) {
  const c = d.contents, volume = d.shape.capacity_cm3 * 1e-6, airVolume = (1 - c.fill_fraction) * volume;
  const at = (temperatureK) => {
    const s = this.saturated(temperatureK), steamKg = Math.max(0, (volume - c.water_kg * s.liquidM3Kg) / (s.steamM3Kg - s.liquidM3Kg)), liquidKg = c.water_kg - steamKg;
    return { headspace: volume - liquidKg * s.liquidM3Kg, energyKj: liquidKg * s.liquidKjKg + steamKg * s.steamKjKg, pressureMpa: s.pressureMpa };
  };
  const now = at(c.temperature_k), then = at(c.sealed_at_k);
  return { pressureMpa: now.pressureMpa + 0.101325 * airVolume / now.headspace * c.temperature_k / c.sealed_at_k, heatJ: 1e3 * (now.energyKj - then.energyKj) };
},
// The pressure at which the first scratch gives way, over all scratches of the vessel:
//   (strength - stress left by the cooling - stress from uneven warming) / (stress per unit of pressure).
// Per unit of pressure: Lame's thick tube and thick sphere, each corrected near the seam, where the tube
// wants to widen twice as much as the round end (bending decays over 1/beta).
// Uneven warming: the wall above the water is hotter than the wall below it, so a long shell with the
// run's own temperature profile along its height (membrane and bending), and the difference between the
// outer and the inner face, which pulls the cooler inner face.
"closedForm": function(d, seen) {
  const m = d.material, s = d.shape, Ri = s.inner_radius_mm, Ro = s.outer_radius_mm, t = s.wall_mm, R = 0.5 * (Ri + Ro), low = Ro, high = Ro + s.body_mm;
  const E = m.young_modulus_gpa * 1e3, nu = m.poisson_ratio, alpha = m.expansion_ppm_per_k * 1e-6, beta = Math.pow(3 * (1 - nu * nu), 0.25) / Math.sqrt(R * t);
  const layers = 4, n = seen.vertices.length / (layers + 1), T = (i, l) => seen.temperatures[i + l * n];
  const middle = [], difference = [];
  for (let i = 0; i < n; i++) {
    middle.push((T(i, 0) / 2 + T(i, 1) + T(i, 2) + T(i, 3) + T(i, 4) / 2) / layers);
    difference.push(T(i, layers) - T(i, 0));
  }
  // Temperature along the tube, averaged around it, one value per row of the mesh; flat beyond the ends.
  const rows = Math.max(2, Math.round(s.body_mm / (0.87 * s.mesh_mm))), step = s.body_mm / rows, sums = Array.from({ length: rows + 1 }, () => [0, 0]);
  for (let i = 0; i < n; i++) {
    const z = seen.vertices[i][2], k = Math.round((z - low) / step);
    if (z > low - 0.3 * step && z < high + 0.3 * step) { sums[k][0] += middle[i]; sums[k][1]++; }
  }
  const along = (z) => {
    const x = Math.max(0, Math.min(rows, (z - low) / step)), k = Math.min(rows - 1, Math.floor(x)), mean = (j) => sums[j][0] / sums[j][1];
    return mean(k) + (x - k) * (mean(k + 1) - mean(k));
  };
  // The shell evens out the free widening alpha R T over a length 1/beta.
  const even = (z) => {
    let sum = 0;
    const h = 0.05;
    for (let u = -8 + h / 2; u < 8; u += h) sum += 0.5 * h * Math.exp(-Math.abs(u)) * (Math.cos(u) + Math.sin(Math.abs(u))) * along(z + u / beta);
    return sum;
  };
  const strength = (depthUm) => m.toughness_mpa_sqrt_m / (1.12 * Math.sqrt(Math.PI * depthUm * 1e-6));
  let best = null, cold = Infinity;
  for (const [layer, r, side] of [[0, Ri, 1], [layers, Ro, -1]]) {
    for (let i = 0; i < n; i++) {
      const z = seen.vertices[i + layer * n][2], away = beta * Math.max(low - z, z - high), depth = seen.flawDepthUm[i + layer * n];
      const seam = Math.exp(-Math.abs(away)) * Math.cos(away);
      const perPressure = away < 0
        ? Ri * Ri / (Ro * Ro - Ri * Ri) * (1 + Ro * Ro / (r * r)) * (1 - 0.25 * seam)
        : Math.pow(Ri, 3) / (Math.pow(Ro, 3) - Math.pow(Ri, 3)) * (1 + 0.5 * Math.pow(Ro / r, 3)) * (1 + 0.5 * seam);
      const least = strength(depth) / perPressure;
      cold = Math.min(cold, least);
      let warming = side * E * alpha * difference[i] / (2 * (1 - nu));
      if (least < 1.6 * cold && away < 0) {  // the profile only matters where the scratch is a candidate
        const e = even(z), bend = (even(z + 1) - 2 * e + even(z - 1)) * alpha * R;
        warming += E * alpha * (e - middle[i]) + side * nu * E * t / (2 * (1 - nu * nu)) * bend;
      }
      const pressure = (strength(depth) - d.residual.skin_stress_mpa - warming) / perPressure;
      if (!best || pressure < best.gauge_mpa) best = { gauge_mpa: pressure, warming_stress_mpa: warming, stress_per_mpa: perPressure, strength_mpa: strength(depth), position_mm: seen.vertices[i + layer * n], face: layer ? "outside" : "inside" };
    }
  }
  const tube = middle.filter((_, i) => seen.vertices[i][2] > low && seen.vertices[i][2] < high);
  best.cold_vessel_gauge_mpa = cold;          // pressure alone: no residual stress, evenly warm
  best.wall_spread_k = Math.max(...tube) - Math.min(...tube);
  return best;
},
"checks0": function(d, seen) {
  const water = this.sealedWater(d), form = this.closedForm(d, seen), gauge = d.contents.pressure_mpa - 0.101325;
  const pressureError = d.contents.pressure_mpa / water.pressureMpa - 1, heatError = d.heating.contents_heat_j / water.heatJ - 1;
  const steam = Math.abs(pressureError) < 0.06 && Math.abs(heatError) < 0.03;
  // Burst: at the closed-form pressure. Held: below it.
  const ratio = gauge / form.gauge_mpa, verdict = d.burst ? Math.abs(ratio - 1) < 0.12 : ratio < 1.12;
  const heat = Math.abs(d.heating.glass_balance_residual_j) < 1e-6 * Math.abs(d.heating.glass_heat_j);
  const volume = Math.abs(d.shape.mesh_volume_mm3 / d.shape.exact_volume_mm3 - 1) < 0.02;
  const f = d.fracture, given = f ? f.stored_j + f.pressure_work_j : 0;
  const balance = f ? (f.elastic_j + f.kinetic_j + f.cohesion_j + f.contact_j + f.damping_j) / given - 1 : null;
  const fracture = f ? Math.abs(balance) < 3e-3 && f.cohesion_j > 0 : null;
  const origin = d.failure ? Math.hypot(...d.failure.position_mm.map((v, k) => v - form.position_mm[k])) : null;
  const o = d.operators, inDomain = o.glass_out_of_domain === 0 && o.water_out_of_domain <= 0.01 * o.water_inferences;
  return {
    steam_table_pressure_mpa: water.pressureMpa, pressure_relative_error: pressureError, heat_relative_error: heatError, water_follows_steam_table: steam,
    closed_form: form, gauge_over_closed_form: ratio, origin_distance_mm: origin, verdict_matches_closed_form: verdict,
    heat_balance_closed: heat, mesh_volume_matches_shape: volume,
    fracture_energy_balance_error: balance, fracture_energy_balance_closed: fracture, cohesion_over_toughness_area: f ? f.cohesion_j / f.surface_j : null,
    operators_in_domain: inDomain,
    // Null means the vessel held, so there was no break to grade.
    vessel_validated: steam && verdict && heat && volume && fracture !== false && inDomain
  };
}
});
