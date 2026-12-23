// A sealed glass vessel, partly filled with water, in a hot oven: does it burst or hold?
//
// Like glass_tumbler_flame, this scenario declares an IDEAL OBJECT (a closed capsule: radius, length,
// wall) and the MATERIAL it is made of (a batch and a cooling); here it also declares what is sealed
// inside it, water with air above. Everything else follows:
//
//   * the oven heats the glass, the glass heats the water, and the water makes steam. Nothing can leave,
//     so the pressure climbs along the water's own saturation line;
//   * that pressure pushes on the inside of the glass and stretches the wall;
//   * when the pull at the worst scratch reaches its strength, a crack starts, and the pressure drives it.
//
// The scenario never says at what pressure, when or whether the vessel bursts. A stronger cooling, a
// thicker wall or a cooler oven changes the answer.
//
// What the scenario declares (the system): the capsule, its glass, the water and air sealed in it, the
// oven (hot gas with a film coefficient), the stand and the oven floor.
//
// What the engine does: `ctx.cascade` and `ctx.evolve` lift the glass properties; `ctx.evolve` gives the
// state of the sealed water (temperature, pressure, headspace) from the heat it has taken, and the film
// between glass and water; `ctx.evolveSolid` conducts heat, solves the stress under that pressure,
// starts and runs the cracks, books the work the pressure does and moves the pieces.
//
// Authored here (debt, queued in AGENTS/scenarios/migrations/ROADMAP.md): while the glass comes apart the
// trapped gas expands without taking heat, p V^1.3 constant (reported with ctx.authored). Not modelled:
// steam escaping through the cracks, the hot water flashing to steam once the pressure is gone, and the
// 0.5 kPa the water's own weight adds. The film stops soon after the burst for that reason.
//
// Run (about a minute when the vessel bursts):
//   trech run examples/scenarios/glass_vessel_burst/glass_vessel_burst.js --output build/rel/out_glass_vessel_burst
//   ... --param cooling='"tempered"'      the same vessel, quenched: its skin is pressed together
//   ... --param oven_temperature_k=470    a cooler oven

TRECH_INCLUDE("../../../js/trech_helpers.js");
const helpers = globalThis.TRECH_HELPERS;
TRECH_INCLUDE("../../../js/trech_glass.js");
TRECH_INCLUDE("../../../js/trech_cad.js");
const GLASS = globalThis.TRECH_GLASS, CAD = globalThis.TRECH_CAD;
const SCENARIO = "glass_vessel_burst";

// ---- typed controls --------------------------------------------------------------------------------
const glassName = TRECH_PARAMETER("glass");
const coolingName = TRECH_PARAMETER("cooling");
const wallMm = TRECH_PARAMETER("wall_mm");
const fillFraction = TRECH_PARAMETER("fill_fraction");
const ovenTemperatureK = TRECH_PARAMETER("oven_temperature_k");
const ovenFilm = TRECH_PARAMETER("oven_film_w_m2k");
const heatingLimitS = TRECH_PARAMETER("heating_limit_s");
const meshMm = TRECH_PARAMETER("mesh_mm");

// ---- the object, its material and what it holds ----------------------------------------------------
const SEALED_AT_K = 293.15, OUTSIDE_MPA = 0.101325, WATER = "G4_WATER", WATER_G_CM3 = 1.0, PARCEL_MM = 3.5;
const RADIUS_MM = 22.0, FLOOR_MM = -45.0, STAND = { innerMm: 17.0, outerMm: 27.0, heightMm: 4.0 };

const glass = GLASS.define(glassName, { cooling: coolingName });
const shape = CAD.capsule({ innerRadiusMm: RADIUS_MM, bodyMm: 60.0, wallMm, spacingMm: meshMm, layers: 4, seed: 11 });
const waterLevelMm = shape.levelMm(fillFraction * shape.capacityMm3);
const waterMassKg = fillFraction * shape.capacityMm3 * WATER_G_CM3 * 1e-6;
// The round bottom sits in the stand's hole.
const standTopMm = shape.dimensions.outer_radius_mm - Math.sqrt(Math.pow(shape.dimensions.outer_radius_mm, 2) - Math.pow(STAND.innerMm, 2));
const vessel = CAD.solid({
  name: "vessel", shape, material: glass,
  contents: { material: WATER, levelMm: waterLevelMm, densityGcm3: WATER_G_CM3, parcelMm: PARCEL_MM },
  supports: [
    { shape: "plane", point_mm: [0, 0, FLOOR_MM], axis: [0, 0, 1] },
    { shape: "ring", point_mm: [0, 0, standTopMm], axis: [0, 0, 1], inner_mm: STAND.innerMm, outer_mm: STAND.outerMm, height_mm: STAND.heightMm }
  ]
});

// ---- schedule: one Geant4 event per observation ----------------------------------------------------
// How often each stage is looked at. The engine's state ends the forming and the break; the heating stops
// when the glass breaks, or when the water is as hot as the oven can make it and nothing changes any more.
// Heating is looked at each time the pressure has risen by about 1 %, at least every 20 s (the water takes
// its heat step by step, which stays smooth below 30 s) and at most every 2 s.
const HEATING_DT_S = { least: 2.0, most: 20.0 }, PRESSURE_STEP = 0.01, SETTLED_K = 1.0, CRACKING_DT_S = 4e-6, CRACKING_S = 1.2e-4, OPENING_DT_S = 1.5e-5, DEBRIS_DT_S = 1e-4, DEBRIS_S = 1.5e-3;
const FORMING_DROP_K = 60.0, FORMING_EVENTS = 24, FRACTURE_EVENTS = 90;
const TOTAL_EVENTS = FORMING_EVENTS + Math.ceil(heatingLimitS / HEATING_DT_S.least) + FRACTURE_EVENTS + Math.ceil(DEBRIS_S / DEBRIS_DT_S) + 2;
const STATE_ROLE = "sealed_water_state", FILM_ROLE = "sealed_water_film";
const GAS_FILM_W_M2K = 25.0;                  // glass to the steam and air above the water: convection and radiation

// ---- the glass's inner surface ---------------------------------------------------------------------
const vertices = shape.mesh.vertices_mm;
const inside = Array.from(new Set(shape.mesh.surfaces.inside.flat())).sort((a, b) => a - b);
const fill = (value) => vertices.map(() => value);

// ---- the sealed contents: one parcel ---------------------------------------------------------------
// The heat it has taken is the engine's own (what left the glass through its inner surface). The learned
// operator turns that into temperature, pressure and the share of the vessel the water leaves free.
function lookInside(ctx, st) {
  const state = { temperature_k: [SEALED_AT_K], pressure_mpa: [OUTSIDE_MPA], headspace_fraction: [1 - fillFraction] };
  const report = ctx.evolve({
    dt: 0, fields: [{ name: "temperature_k", min: 273.16, max: 640 }, { name: "pressure_mpa", min: 0, max: 22 }, { name: "headspace_fraction", min: 0, max: 1 }],
    state, aux: { heat_kj_kg: [st.contents.heatJ / waterMassKg * 1e-3], fill_fraction: [fillFraction], seal_temperature_k: [SEALED_AT_K] },
    operator_role: STATE_ROLE
  });
  if (!report || !report.ran) throw new Error("glass_vessel_burst needs the ctx.evolve sealed water operator (predictive mode)");
  st.operators.inferences += report.inferenceCount || 0;
  st.operators.outOfDomain += report.outOfDomainInferences || 0;
  Object.assign(st.contents, { temperatureK: state.temperature_k[0], pressureMpa: state.pressure_mpa[0], headspace: state.headspace_fraction[0] });
}

// Below the water line the learned film, above it the gas's. The water swells as it warms, so the line moves.
function insideExchange(ctx, st) {
  const line = wallMm + shape.levelMm((1 - st.contents.headspace) * shape.capacityMm3), water = st.contents.temperatureK;
  const wet = inside.filter((v) => vertices[v][2] <= line), film = wet.map(() => 500.0);
  const report = ctx.evolve({
    dt: 0, fields: [{ name: "film_w_m2k", min: 1, max: 2e4 }], state: { film_w_m2k: film },
    aux: { wall_excess_k: wet.map((v) => st.temperatures[v] - water), water_temperature_k: wet.map(() => water) }, operator_role: FILM_ROLE
  });
  if (!report || !report.ran) throw new Error("glass_vessel_burst needs the ctx.evolve sealed water film operator (predictive mode)");
  st.operators.inferences += report.inferenceCount || 0;
  st.operators.outOfDomain += report.outOfDomainInferences || 0;
  const conductance = fill(GAS_FILM_W_M2K);
  wet.forEach((v, i) => { conductance[v] = film[i]; });
  return { surface: "inside", film_w_m2k: conductance, ambient_k: water };
}

// What the steam and air still push with once the glass gives way.
function pressureWhileBreaking(ctx, st) {
  ctx.authored("glass_vessel_burst.gas_expansion");
  const b = st.burst, swept = st.solid.fracture && st.solid.fracture.swept_cm3 ? st.solid.fracture.swept_cm3.inside || 0 : 0;
  st.contents.pressureMpa = b.pressure_mpa * Math.pow(b.headspace_cm3 / (b.headspace_cm3 + Math.max(0, swept)), 1.3);
  return st.contents.pressureMpa;
}
const pushOutward = (absoluteMpa) => [{ surface: "inside", pressure_mpa: absoluteMpa - OUTSIDE_MPA }];

const r = (x, d) => Math.round(x * Math.pow(10, d)) / Math.pow(10, d);

function start(ctx) {
  const first = vessel.create(ctx);
  return {
    stage: "forming", timeS: 0, solid: first, temperatures: null, residual: null, failure: null, burst: null,
    contents: { heatJ: 0, temperatureK: SEALED_AT_K, pressureMpa: OUTSIDE_MPA, headspace: 1 - fillFraction },
    operators: { inferences: 0, outOfDomain: 0 }, ovenJ: 0, glassJ: 0, balanceJ: 0, heatingDtS: 5.0, trace: [], breakS: 0, debrisS: 0, observation: 0
  };
}

// What the cooling left in the finished, cold vessel, over the skin of its straight part.
function inspectForming(ctx, st, timeS) {
  const seen = vessel.advance(ctx, { dt_s: 0, report: ["vertices"] }).vertices, layer = vertices.length / 5;
  const straight = Array.from({ length: layer }, (_, i) => i).filter((i) => Math.abs(vertices[i][2] - shape.heightMm / 2) < 20);
  const mean = (values, k) => straight.reduce((s, i) => s + values[i + k * layer], 0) / straight.length;
  st.residual = { forming_time_s: timeS, middle_tension_mpa: mean(seen.principal_stress_mpa, 2),
                  skin_stress_mpa: 0.5 * (mean(seen.least_principal_stress_mpa, 0) + mean(seen.least_principal_stress_mpa, 4)) };
}

function heatStep(ctx, st) {
  if (st.temperatures === null) st.temperatures = vessel.advance(ctx, { dt_s: 0, report: ["vertices"] }).vertices.temperature_k;
  const pressureMpa = st.contents.pressureMpa;
  const out = vessel.advance(ctx, {
    dt_s: st.heatingDtS, report: ["vertices"], loads: pushOutward(pressureMpa),
    exchanges: [{ surface: "outside", film_w_m2k: ovenFilm, ambient_k: ovenTemperatureK }, insideExchange(ctx, st)]
  });
  st.timeS += st.heatingDtS;
  st.temperatures = out.vertices.temperature_k;
  st.ovenJ += out.heat_in_j[0];
  st.glassJ += out.stored_j;
  st.balanceJ += out.heat_in_j[0] + out.heat_in_j[1] - out.stored_j;
  st.contents.heatJ -= out.heat_in_j[1];
  st.loadedMpa = pressureMpa;
  st.trace.push({ time_s: r(st.timeS, 3), water_k: r(st.contents.temperatureK, 2), glass_max_k: r(out.temperature_max_k, 2), pressure_mpa: r(pressureMpa, 4),
                  failure_index: r(out.failure_index, 4), stress_mpa: r(out.principal_stress_mpa, 2) });
  return out;
}

globalThis.TRECH_HOOKS = {
  onRunStart(ctx) { ctx.state.vessel = null; },
  onEventEnd(ctx) {
    const st = ctx.state.vessel || (ctx.state.vessel = start(ctx));
    if (st.stage === "done") return;
    let emit = true;
    if (st.stage === "forming") {
      const out = vessel.form(ctx, FORMING_DROP_K);
      st.solid = out;
      st.formingS = out.forming_time_s;
      if (out.phase !== "intact") throw new Error("the vessel broke while it was cooled: " + JSON.stringify(out.failure) + "; this cooling is too fast for this shape");
      if (out.done) {
        inspectForming(ctx, st, out.forming_time_s);
        st.stage = "heating";
      }
    } else if (st.stage === "heating") {
      st.solid = heatStep(ctx, st);
      emit = st.trace.length % 6 === 0;
      if (st.solid.phase !== "intact") {
        const headspace = st.contents.headspace * shape.capacityMm3 * 1e-3;
        st.burst = { time_s: st.timeS, pressure_mpa: st.loadedMpa, gauge_mpa: st.loadedMpa - OUTSIDE_MPA, water_temperature_k: st.contents.temperatureK,
                     headspace_cm3: headspace };
        st.failure = st.solid.failure;
        st.stage = "breaking";
        emit = true;
      } else {
        lookInside(ctx, st);
        const rise = st.contents.pressureMpa / st.loadedMpa - 1;
        st.heatingDtS = Math.max(HEATING_DT_S.least, Math.min(HEATING_DT_S.most, st.heatingDtS * Math.max(0.5, Math.min(1.5, PRESSURE_STEP / Math.max(rise, 1e-6)))));
        if (st.timeS >= heatingLimitS - 1e-9 || ovenTemperatureK - st.contents.temperatureK < SETTLED_K) {
          st.stage = "held";
          emit = true;
        }
      }
    } else if (st.stage === "breaking" || st.stage === "falling") {
      const cracking = st.stage === "breaking" && st.breakS < CRACKING_S - 1e-9;
      const request = { dt_s: { fracturing: cracking ? CRACKING_DT_S : OPENING_DT_S, debris: DEBRIS_DT_S } };
      if (st.stage === "breaking") request.loads = pushOutward(pressureWhileBreaking(ctx, st));
      st.solid = vessel.advance(ctx, request);
      st.timeS += st.solid.advanced_s;
      st.breakS += st.solid.advanced_s;
      if (st.stage === "falling") st.debrisS += st.solid.advanced_s;
      st.observation++;
      emit = cracking || st.stage === "falling" || st.observation % 2 === 0;
      if (st.solid.phase === "debris" && st.stage === "breaking") {
        st.stage = "falling";
        emit = true;
      }
    }
    if (emit) TRECH_VIEWS[SCENARIO].emitFrame(ctx, st, { helpers, vessel, glass, wallMm, STAND, standTopMm, FLOOR_MM, PARCEL_MM, OUTSIDE_MPA, ovenTemperatureK });
    if (st.stage === "held" || (st.stage === "falling" && st.debrisS >= DEBRIS_S - 1e-9)) {
      summarise(ctx, st);
      st.stage = "done";
    }
  }
};

function summarise(ctx, st) {
  const record = vessel.record(), c = st.contents;
  const data = {
    glass: glassName, cooling: coolingName, label: glass.label + ", " + glass.coolingLabel, burst: st.burst !== null, material: record, forming: glass.forming,
    shape: Object.assign({ mesh_mm: meshMm, mesh_vertices: vertices.length, mesh_tetrahedra: shape.mesh.tetrahedra.length, mesh_volume_mm3: shape.mesh.volumeMm3,
                           exact_volume_mm3: shape.exactVolumeMm3, capacity_cm3: shape.capacityMm3 * 1e-3 }, shape.dimensions),
    residual: st.residual, at_burst: st.burst, failure: st.failure, fracture: st.solid.fracture || null,
    pieces: st.solid.pieces || 1, largest_piece: st.solid.largest_piece || 1, gas_pressure_left_mpa: st.burst ? c.pressureMpa : null,
    heating: { time_s: st.burst ? st.burst.time_s : st.timeS, steps: st.trace.length, oven_temperature_k: ovenTemperatureK, oven_heat_j: st.ovenJ, glass_heat_j: st.glassJ, contents_heat_j: c.heatJ,
               glass_balance_residual_j: st.balanceJ, trace: st.trace },
    contents: { water_kg: waterMassKg, fill_fraction: fillFraction, sealed_at_k: SEALED_AT_K, temperature_k: c.temperatureK, headspace_fraction: c.headspace,
                pressure_mpa: st.burst ? st.burst.pressure_mpa : c.pressureMpa },
    operators: { glass_inferences: record.inferences, glass_out_of_domain: record.out_of_domain,
                 water_inferences: st.operators.inferences, water_out_of_domain: st.operators.outOfDomain }
  };
  data.validation = TRECH_CHECKS[SCENARIO].checks0(data, { vertices, flawDepthUm: vessel.flawDepthUm, temperatures: st.temperatures });
  ctx.emit("glass_vessel_summary", data);
}

globalThis.TRECH_CONFIG = {
  environment: { worldSizeMm: 400.0, worldMaterial: "G4_AIR", temperatureK: SEALED_AT_K },
  beam: { particle: "geantino", energyMeV: 0.0, direction: [0, 0, 1] },
  run: { nEvents: TOTAL_EVENTS, seed: 20261224, threads: 1 },
  determinism: { mode: "predictive" },
  system: { enable: true, mode: "steady_state", frame: "point_agnostic", ensemble: SCENARIO },
  materials: [vessel.geant4Material()],
  materialProbe: { enable: true, materials: [glass.name, WATER] },
  geometry: { volumes: vessel.volumes() },
  models: vessel.models().concat([
    { name: "sealed_water_state_operator", scale: "meso", operator_role: STATE_ROLE, path: "data/sealed_water/sealed_water_state_operator.json" },
    { name: "sealed_water_film_operator", scale: "meso", operator_role: FILM_ROLE, path: "data/sealed_water/sealed_water_film_operator.json" }
  ]),
  hooks: { maxStepCallbacks: 1, maxEmitsPerCallback: 8, maxEmitPayloadBytes: 16777216 }
};
