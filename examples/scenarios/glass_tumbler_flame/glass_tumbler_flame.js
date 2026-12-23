// A glass full of water on a flame, until the glass breaks.
//
// TRECH lifts behaviour from small scales to large ones. This scenario uses that lift the other way
// round, as a designer does: it declares an IDEAL OBJECT (a tumbler: radius, height, wall) and the
// MATERIAL it is made of, described from its chemistry (a batch of sand, soda ash and limestone)
// and its making (formed hot, then cooled fast or slowly). Everything the tumbler then does follows
// from that description:
//
//   batch -> oxides -> element densities (Geant4) -> packing and bond energy (nano) ->
//   stiffness, expansion, conductivity, heat capacity, viscosity (micro) -> this tumbler
//
//   * cooling from the forming temperature leaves residual stress in THIS shape: fast cooling puts
//     the skin in compression (tempered glass), slow cooling leaves almost none;
//   * the flame heats the outside of the base while the water holds the inside near its own
//     temperature; the difference bends the glass and pulls on its inner skin;
//   * when that pull reaches the strength of the worst flaw it meets, a crack starts. How far it
//     runs, how it branches and how many pieces fly is decided by the stored elastic energy.
//
// The scenario never says when or whether the glass breaks. Change the glass or its cooling and the
// answer changes: that is the point.
//
// What the scenario declares (the system): the tumbler, its glass, the water, the flame as a
// boundary condition (gas temperature, film coefficient, width), the tripod and the bench.
//
// What the engine does: `ctx.cascade` and `ctx.evolve` lift the glass properties; `ctx.evolveSolid`
// conducts heat, relaxes stress where the glass is soft, solves the thermal stress, starts and runs
// the cracks, then moves pieces and water; `ctx.evolve` (role water_wall_film) gives the film
// between glass and water.
//
// Authored here (debt, queued in AGENTS/scenarios/processes/ROADMAP.md): the water is one well-mixed
// parcel with a first-law balance and boils off at 373.15 K (reported with ctx.authored). Not
// modelled: the water's weight and pressure on the glass while it cracks, steam bubbles, water
// boiling on hot fragments, and the flame after the break.
//
// Run (about a minute):
//   trech run examples/scenarios/glass_tumbler_flame/glass_tumbler_flame.js \
//        --output build/rel/out_glass_tumbler_flame
//   ... --param cooling='"annealed"'      the same glass, cooled slowly
//   ... --param glass='"borosilicate"'    laboratory glass

TRECH_INCLUDE("../../../js/trech_helpers.js");
const helpers = globalThis.TRECH_HELPERS;
TRECH_INCLUDE("../../../js/trech_glass.js");
TRECH_INCLUDE("../../../js/trech_cad.js");
const GLASS = globalThis.TRECH_GLASS, CAD = globalThis.TRECH_CAD;
const SCENARIO = "glass_tumbler_flame";

// ---- typed controls --------------------------------------------------------------------------------
const glassName = TRECH_PARAMETER("glass");
const coolingName = TRECH_PARAMETER("cooling");
const flameTemperatureK = TRECH_PARAMETER("flame_temperature_k");
const flameFilm = TRECH_PARAMETER("flame_film_w_m2k");
const flameRadiusMm = TRECH_PARAMETER("flame_radius_mm");
const wallMm = TRECH_PARAMETER("wall_mm");
const waterLevelMm = TRECH_PARAMETER("water_level_mm");
const waterStartK = TRECH_PARAMETER("water_temperature_k");
const heatingLimitS = TRECH_PARAMETER("heating_limit_s");
const meshMm = TRECH_PARAMETER("mesh_mm");

// ---- the object and its material -------------------------------------------------------------------
const AIR_K = 300.0, WATER = "G4_WATER", WATER_G_CM3 = 1.0, PARCEL_MM = 4.0;
const BENCH_MM = -95.0;                       // bench height below the tumbler's base
const RING = { innerMm: 27.0, outerMm: 38.0, heightMm: 4.0 };
const BURNER = { radiusMm: 11.0, topMm: -32.0 };

const glass = GLASS.define(glassName, { cooling: coolingName });
const shape = CAD.vessel({ innerRadiusMm: 30.0, heightMm: 90.0, wallMm, baseMm: wallMm, spacingMm: meshMm, layers: 4, seed: 11 });
const tumbler = CAD.solid({
  name: "tumbler", shape, material: glass,
  contents: { material: WATER, levelMm: waterLevelMm, densityGcm3: WATER_G_CM3, parcelMm: PARCEL_MM },
  supports: [
    { shape: "plane", point_mm: [0, 0, BENCH_MM], axis: [0, 0, 1] },
    { shape: "ring", point_mm: [0, 0, 0], axis: [0, 0, 1], inner_mm: RING.innerMm, outer_mm: RING.outerMm, height_mm: RING.heightMm },
    { shape: "ring", point_mm: [0, 0, BURNER.topMm], axis: [0, 0, 1], inner_mm: 0, outer_mm: BURNER.radiusMm, height_mm: BURNER.topMm - BENCH_MM }
  ]
});

// ---- schedule: one Geant4 event per observation ----------------------------------------------------
// How often each stage is looked at. The stages' lengths are not declared: the engine's state ends
// the forming and the break, and the glass itself decides when the heating stops.
// The cracks cross the glass in the first tenth of a millisecond, so that is looked at more closely.
const HEATING_DT_S = 0.5, CRACKING_DT_S = 4e-6, CRACKING_S = 1.2e-4, OPENING_DT_S = 2.5e-5, DEBRIS_DT_S = 5e-3, DEBRIS_S = 0.4;
const FORMING_DROP_K = 60.0, FORMING_EVENTS = 24, FRACTURE_EVENTS = 70;
const TOTAL_EVENTS = FORMING_EVENTS + Math.ceil(heatingLimitS / HEATING_DT_S) + FRACTURE_EVENTS + Math.ceil(DEBRIS_S / DEBRIS_DT_S) + 2;
const FILM_ROLE = "water_wall_film";

// ---- boundary conditions on the glass --------------------------------------------------------------
const vertices = shape.mesh.vertices_mm;
const surfaceVertices = (name) => Array.from(new Set(shape.mesh.surfaces[name].flat())).sort((a, b) => a - b);
const inside = surfaceVertices("inside"), outside = surfaceVertices("outside");
const wetLevelMm = wallMm + waterLevelMm;
const wet = inside.filter((v) => vertices[v][2] <= wetLevelMm);
const insideAir = inside.filter((v) => vertices[v][2] > wetLevelMm);
const fill = (value) => vertices.map(() => value);

// The flame: hot gas under the base, spreading as a plume that cools as it climbs the wall.
const flame = { film: fill(0), gas: fill(AIR_K) };
for (const v of outside) {
  const [x, y, z] = vertices[v], r = Math.hypot(x, y);
  const spread = Math.exp(-0.5 * Math.pow(r / flameRadiusMm, 2)) * Math.exp(-z / 30.0);
  flame.film[v] = 10.0 + (flameFilm - 10.0) * spread;
  flame.gas[v] = AIR_K + (flameTemperatureK - AIR_K) * spread;
}
const airInside = fill(0);
for (const v of insideAir) airInside[v] = 10.0;

// ---- water: one parcel, first law ------------------------------------------------------------------
const WATER_J_KGK = 4186.0, LATENT_J_KG = 2.257e6, BOILING_K = 373.15;
const waterMassKg = shape.contentVolumeMm3(waterLevelMm) * WATER_G_CM3 * 1e-6;
function warmWater(ctx, st, joules) {
  ctx.authored("glass_tumbler_flame.water_first_law");
  st.water.heatJ += joules;
  let next = st.water.temperatureK + joules / (st.water.massKg * WATER_J_KGK);
  if (next > BOILING_K) {
    st.water.boiledKg += (next - BOILING_K) * st.water.massKg * WATER_J_KGK / LATENT_J_KG;
    next = BOILING_K;
  }
  st.water.temperatureK = next;
}

// Heat from the wetted glass to the water: the learned wall-film operator, per vertex. A boiling
// film grows steeply with the wall temperature, so a film taken from the last step's temperature
// makes the wall ring. The flux q(T) = h(T) (T - Tw) is therefore linearised around the wall's
// temperature, from the film there and half a kelvin above, and handed over as an equivalent
// exchange: film dq/dT towards the temperature where the linearised flux vanishes.
const FILM_STEP_K = 0.5;
function waterExchange(ctx, st) {
  const wall = wet.map((v) => st.temperatures[v]), water = st.water.temperatureK, n = wall.length;
  const film = new Array(2 * n).fill(500.0);
  const report = ctx.evolve({
    dt: 0, fields: [{ name: "film_w_m2k", min: 1, max: 2e5 }], state: { film_w_m2k: film },
    aux: { wall_temperature_k: wall.concat(wall.map((t) => t + FILM_STEP_K)), water_temperature_k: film.map(() => water) },
    operator_role: FILM_ROLE
  });
  if (!report || !report.ran) throw new Error("glass_tumbler_flame needs the ctx.evolve water film operator (predictive mode)");
  st.film.inferences += report.inferenceCount || 0;
  st.film.outOfDomain += report.outOfDomainInferences || 0;
  const conductance = fill(0), ambient = fill(water);
  for (let i = 0; i < n; i++) {
    const q = film[i] * (wall[i] - water), slope = (film[n + i] * (wall[i] + FILM_STEP_K - water) - q) / FILM_STEP_K;
    conductance[wet[i]] = slope > film[i] ? slope : film[i];
    ambient[wet[i]] = wall[i] - q / conductance[wet[i]];
  }
  return { surface: "inside", film_w_m2k: conductance, ambient_k: ambient };
}

const r = (x, d) => Math.round(x * Math.pow(10, d)) / Math.pow(10, d);

function start(ctx) {
  const first = tumbler.create(ctx);
  return {
    stage: "forming", timeS: 0, frame: 0, event: 0, temperatures: null, solid: first,
    water: { temperatureK: waterStartK, massKg: waterMassKg, heatJ: 0, boiledKg: 0 },
    film: { inferences: 0, outOfDomain: 0 }, flameJ: 0, glassJ: 0, balanceJ: 0, trace: [], residual: null, failure: null, breakS: 0, debrisS: 0, observation: 0
  };
}

// The state of the finished, cold object: what its cooling left in it.
function inspectForming(ctx, st, timeS) {
  const seen = tumbler.advance(ctx, { dt_s: 0, report: ["vertices"] }).vertices;
  const layer = vertices.length / 5, stress = seen.principal_stress_mpa, least = seen.least_principal_stress_mpa;
  const middle = [], skin = [];
  for (let i = 0; i < layer; i++) {
    const [x, y] = vertices[i], base = Math.hypot(x, y) < 0.6 * 30.0 && vertices[i][2] <= wallMm + 1e-6;
    if (!base) continue;
    skin.push(0.5 * (least[i] + least[i + 4 * layer]));
    middle.push(stress[i + 2 * layer]);
  }
  const mean = (a) => a.reduce((s, x) => s + x, 0) / a.length;
  st.residual = { forming_time_s: timeS, base_middle_tension_mpa: mean(middle), base_skin_compression_mpa: -mean(skin),
                  largest_tension_mpa: Math.max(...stress) };
}

function heatStep(ctx, st) {
  if (st.temperatures === null) st.temperatures = tumbler.advance(ctx, { dt_s: 0, report: ["vertices"] }).vertices.temperature_k;
  const out = tumbler.advance(ctx, {
    dt_s: HEATING_DT_S, report: ["vertices"],
    exchanges: [
      { surface: "outside", film_w_m2k: flame.film, ambient_k: flame.gas },
      waterExchange(ctx, st),
      { surface: "inside", film_w_m2k: airInside, ambient_k: AIR_K },
      { surface: "rim", film_w_m2k: 10.0, ambient_k: AIR_K }
    ]
  });
  st.timeS += HEATING_DT_S;
  st.temperatures = out.vertices.temperature_k;
  st.flameJ += out.heat_in_j[0];
  st.glassJ += out.stored_j;
  st.balanceJ += out.heat_in_j.reduce((a, b) => a + b, 0) - out.stored_j;
  warmWater(ctx, st, -out.heat_in_j[1]);
  st.trace.push({ time_s: r(st.timeS, 3), glass_max_k: r(out.temperature_max_k, 2), water_k: r(st.water.temperatureK, 2),
                  failure_index: r(out.failure_index, 4), stress_mpa: r(out.principal_stress_mpa, 2) });
  return out;
}

globalThis.TRECH_HOOKS = {
  onRunStart(ctx) { ctx.state.tumbler = null; },
  onEventEnd(ctx) {
    const st = ctx.state.tumbler || (ctx.state.tumbler = start(ctx));
    if (st.stage === "done") return;
    st.event++;
    let emit = true;
    if (st.stage === "forming") {
      const out = tumbler.form(ctx, FORMING_DROP_K);
      st.solid = out;
      st.formingS = out.forming_time_s;
      if (out.phase !== "intact") throw new Error("the tumbler broke while it was cooled: " + JSON.stringify(out.failure) +
        " after " + out.forming_time_s.toFixed(1) + " s, hottest point " + Math.round(out.temperature_max_k) + " K; this cooling is too fast for this shape");
      if (out.done) {
        inspectForming(ctx, st, out.forming_time_s);
        st.stage = "heating";
      }
    } else if (st.stage === "heating") {
      st.solid = heatStep(ctx, st);
      emit = st.trace.length % 2 === 0;
      if (st.solid.phase !== "intact") {
        st.failure = Object.assign({ time_s: st.timeS, water_temperature_k: st.water.temperatureK }, st.solid.failure);
        st.stage = "breaking";
        emit = true;
      } else if (st.timeS >= heatingLimitS - 1e-9) {
        st.stage = "survived";
      }
    } else if (st.stage === "breaking" || st.stage === "falling") {
      const cracking = st.stage === "breaking" && st.breakS < CRACKING_S - 1e-9;
      st.solid = tumbler.advance(ctx, { dt_s: { fracturing: cracking ? CRACKING_DT_S : OPENING_DT_S, debris: DEBRIS_DT_S } });
      st.timeS += st.solid.advanced_s;
      st.breakS += st.solid.advanced_s;
      if (st.stage === "falling") st.debrisS += st.solid.advanced_s;
      st.observation++;
      emit = cracking || st.observation % (st.stage === "falling" ? 2 : 4) === 0;
      if (st.solid.phase === "debris" && st.stage === "breaking") {
        st.stage = "falling";
        emit = true;
      }
    }
    if (emit) TRECH_VIEWS[SCENARIO].emitFrame(ctx, st, { helpers, tumbler, glass, wallMm, waterLevelMm, flameRadiusMm,
                                                         RING, BURNER, BENCH_MM, PARCEL_MM });
    if (st.stage === "survived" || (st.stage === "falling" && st.debrisS >= DEBRIS_S - 1e-9)) {
      summarise(ctx, st);
      st.stage = "done";
    }
  }
};

function summarise(ctx, st) {
  const record = tumbler.record();
  const data = {
    glass: glassName, cooling: coolingName, label: glass.label + ", " + glass.coolingLabel,
    broke: st.failure !== null, material: record, forming: glass.forming,
    shape: Object.assign({ mesh_vertices: vertices.length, mesh_tetrahedra: shape.mesh.tetrahedra.length,
                           mesh_volume_mm3: shape.mesh.volumeMm3, exact_volume_mm3: shape.exactVolumeMm3 }, shape.dimensions),
    residual: st.residual, failure: st.failure, fracture: st.solid.fracture || null,
    pieces: st.solid.pieces || 1, largest_piece: st.solid.largest_piece || 1,
    heating: { time_s: st.trace.length * HEATING_DT_S, flame_heat_j: st.flameJ, glass_heat_j: st.glassJ, water_heat_j: st.water.heatJ,
               glass_balance_residual_j: st.balanceJ, water_temperature_k: st.water.temperatureK, water_mass_kg: st.water.massKg,
               boiled_kg: st.water.boiledKg, trace: st.trace },
    operators: { glass_inferences: record.inferences, glass_out_of_domain: record.out_of_domain,
                 film_inferences: st.film.inferences, film_out_of_domain: st.film.outOfDomain }
  };
  data.validation = TRECH_CHECKS[SCENARIO].checks0(data);
  ctx.emit("glass_tumbler_summary", data);
}

globalThis.TRECH_CONFIG = {
  environment: { worldSizeMm: 400.0, worldMaterial: "G4_AIR", temperatureK: AIR_K },
  beam: { particle: "geantino", energyMeV: 0.0, direction: [0, 0, 1] },
  run: { nEvents: TOTAL_EVENTS, seed: 20261223, threads: 1 },
  determinism: { mode: "predictive" },
  system: { enable: true, mode: "steady_state", frame: "point_agnostic", ensemble: SCENARIO },
  materials: [tumbler.geant4Material()],
  materialProbe: { enable: true, materials: [glass.name, WATER] },
  geometry: { volumes: tumbler.volumes() },
  models: tumbler.models().concat([
    { name: "water_wall_film_operator", scale: "meso", operator_role: FILM_ROLE, path: "data/glass_material/water_wall_film_operator.json" }
  ]),
  hooks: { maxStepCallbacks: 1, maxEmitsPerCallback: 8, maxEmitPayloadBytes: 16777216 }
};
