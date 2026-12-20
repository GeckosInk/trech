// A parameterized lava-lamp thermofluid scenario. Duration is an input, not an identity.
//
// Information discipline:
//   * Geant4 probes the configured carrier and reference wax blend: composition, density,
//     number/electron densities, and the interaction base used by TRECH's derived optics.
//   * ctx.cascade lifts those microscopic/material facts plus heater/geometry context into
//     thermophysical coefficients. It emits no cycle period, scripted phase, or target path.
//   * A deterministic persistent-parcel solver advances temperature, liquid fraction, density,
//     buoyancy, drag, cohesion, heat diffusion, and boundaries. Particle identity is conserved;
//     nothing is regenerated when motion changes direction.
//   * Geant4 does not itself solve phase change or CFD. The macro response surface and parcel
//     discretisation are explicit inferred/hook-layer approximations, not metrology-grade.
//   * The reference wax blend is a simulation material, not a consumer formulation or recipe.
//     Orange/blue/housing colours are labelled representation-only and never feed dynamics.
//
// Run with defaults:
//   build/dev/trech run examples/scenarios/lava_lamp/lava_lamp.js \
//     --output build/dev/out_lava_lamp
// README full-horizon run (ten physical minutes in ten display seconds):
//   build/dev/trech run examples/scenarios/lava_lamp/lava_lamp.js \
//     --param duration_s=600 --param playback_duration_s=10 \
//     --param simulation_ticks=100 --output build/dev/out_lava_lamp_readme_10m

TRECH_INCLUDE("../../../js/trech_helpers.js");
TRECH_INCLUDE("../../../js/trech_domain_tracking.js");
TRECH_INCLUDE("../../../js/trech_domain_learning.js");
const helpers = globalThis.TRECH_HELPERS;
if (!helpers) throw new Error("TRECH_HELPERS not available");
const geometry = helpers.geometry;

const CARRIER = "G4_WATER";
const WAX_BASE = "G4_PARAFFIN";
const WAX_DENSIFIER = "G4_TETRACHLOROETHYLENE";
const WAX_BLEND = "lava_wax_blend";
const AIR = "G4_AIR";
const GLASS = "G4_GLASS_PLATE";

// Ideal-volume density matching puts this reference blend just above water when cold. TRECH's
// cascade infers the thermal response that lets the same material cross the carrier density when
// heated. The chlorinated component is a Geant4-visible density-modifier proxy, not a product
// formulation recommendation.
const WAX_DENSIFIER_MASS_FRACTION = 0.185;
const WAX_BLEND_DENSITY_G_CM3 = 1.010;
const waxBlendMaterial = {
  name: WAX_BLEND,
  densityGcm3: WAX_BLEND_DENSITY_G_CM3,
  components: [
    { material: WAX_BASE, fraction: 1.0 - WAX_DENSIFIER_MASS_FRACTION },
    { material: WAX_DENSIFIER, fraction: WAX_DENSIFIER_MASS_FRACTION }
  ]
};

const durationS = TRECH_PARAMETER("duration_s");
const playbackDurationS = TRECH_PARAMETER("playback_duration_s");
// Precision is a named PROFILE mapped onto this scenario's own axes, not a
// global "quality" number: the four knobs below mean four different things
// (parcel discretisation, integration step, output cadence, display grid) and
// the run reports each one separately. `balanced` reproduces the historical
// defaults exactly, so the default run is byte-identical to the pre-profile
// scenario; each control still overrides its axis individually, and any
// override makes the reported profile `custom` rather than a rung only
// half-followed.
const BALANCED_TICKS = 120;
const BALANCED_PARCELS = 240;
const BALANCED_PHYSICS_STEP_S = 0.4;
const BALANCED_SURFACE_GRID_MM = 1.25;

const precisionProfile = TRECH_PARAMETER("precision_profile");
const simulationTicks = TRECH_PARAMETER("simulation_ticks");
const waxRepresentatives = TRECH_PARAMETER("wax_representatives");
const maxPhysicsStepS = TRECH_PARAMETER("max_physics_step_s");
const renderSurfaceGridMm = TRECH_PARAMETER("render_surface_grid_mm");

// A control left at its balanced default follows the profile; a user-changed
// control overrides its axis (and is reported as such).
const overrideOf = (value, balanced) => (value === balanced ? 0 : value);
const PRECISION = helpers.precision.resolve({
  profile: precisionProfile,
  note: "spatial/temporal/output axes refine the solver; the surface grid is display only",
  axes: [
    { name: "parcels", role: "spatial", control: "wax_representatives",
      unit: "parcels", balanced: BALANCED_PARCELS, min: 120, max: 480,
      direction: "higher_is_finer", integer: true,
      override: overrideOf(waxRepresentatives, BALANCED_PARCELS) },
    { name: "physics_step", role: "temporal", control: "max_physics_step_s",
      unit: "s", balanced: BALANCED_PHYSICS_STEP_S, min: 0.1, max: 1.0,
      direction: "lower_is_finer",
      override: overrideOf(maxPhysicsStepS, BALANCED_PHYSICS_STEP_S) },
    { name: "output_ticks", role: "output", control: "simulation_ticks",
      unit: "ticks", balanced: BALANCED_TICKS, min: 10, max: 2000,
      direction: "higher_is_finer", integer: true,
      override: overrideOf(simulationTicks, BALANCED_TICKS) },
    { name: "surface_grid", role: "representation", control: "render_surface_grid_mm",
      unit: "mm", balanced: BALANCED_SURFACE_GRID_MM, min: 0.75, max: 2.5,
      direction: "lower_is_finer",
      override: overrideOf(renderSurfaceGridMm, BALANCED_SURFACE_GRID_MM) }
  ]
});
const heaterTemperatureK = TRECH_PARAMETER("heater_temperature_k");
const ambientTemperatureK = TRECH_PARAMETER("ambient_temperature_k");
const detectDomains = TRECH_PARAMETER("detect_domains");
const domainMethod = TRECH_PARAMETER("domain_method");
// Online response-domain learning of the frame-scale parcel response.
const learnDomains = TRECH_PARAMETER("learn_domains");
// The validation companion may grade the engine's field methods against the authored carrier
// column (lava_lamp.validation.js, observeFrame). It owns that declaration and its parameter;
// this script declares no field and only reserves the emits the companion asks for.
const validationFrameEmits = TRECH_CHECKS["lava_lamp"].observeFrameEmits();
const domainLearnerModel = TRECH_PARAMETER("domain_learner_model");
// deploy only: the engine withholds every prediction its learner flags as extrapolating, and
// those parcels keep the authored (shadow) response for that frame. false reproduces the
// ungated closed loop of 2026-11-28, which runs away.
const deployTrustGate = TRECH_PARAMETER("deploy_trust_gate");
const LEARNER_STATE = domainLearnerModel
  ? TRECH_READ_JSON(domainLearnerModel.startsWith("/") ? domainLearnerModel : "../../../" + domainLearnerModel)
  : null;
if ((learnDomains === "evaluate" || learnDomains === "deploy") && !LEARNER_STATE) {
  throw new Error("learn_domains=" + learnDomains + " needs domain_learner_model");
}
if (heaterTemperatureK <= ambientTemperatureK) {
  throw new Error("heater_temperature_k must exceed ambient_temperature_k");
}

const RESOLVED_TICKS = PRECISION.value("output_ticks");
const APPARATUS = {
  durationS,
  playbackDurationS,
  outputTicks: RESOLVED_TICKS,
  outputTickIntervalS: durationS / RESOLVED_TICKS,
  innerRadiusMm: 30.0,
  liquidHeightMm: 180.0,
  glassHeightMm: 190.0,
  heaterTemperatureK,
  ambientTemperatureK,
  representativeWaxParcels: PRECISION.value("parcels"),
  initialDroplets: 4,
  carrierThermalCells: 24,
  physicsStepS: PRECISION.value("physics_step"),
  renderSurfaceGridMm: PRECISION.value("surface_grid"),
  precisionProfile: PRECISION.profile
};
APPARATUS.aspectRatio = APPARATUS.liquidHeightMm / (2.0 * APPARATUS.innerRadiusMm);

const REPRESENTATION = TRECH_VIEWS["lava_lamp"]["REPRESENTATION0"]();

const Z_MIN_MM = 3.0;
const Z_MAX_MM = APPARATUS.liquidHeightMm - 3.0;
const RADIAL_MAX_MM = APPARATUS.innerRadiusMm - 2.2;
const REFERENCE_WAX_PARCELS = 240;
const REFERENCE_PARCEL_SPACING_MM = 2.7;
const NOMINAL_WAX_VOLUME_MM3 = REFERENCE_WAX_PARCELS *
  REFERENCE_PARCEL_SPACING_MM * REFERENCE_PARCEL_SPACING_MM *
  REFERENCE_PARCEL_SPACING_MM;
const PARCEL_SPACING_MM = Math.cbrt(NOMINAL_WAX_VOLUME_MM3 /
  APPARATUS.representativeWaxParcels);
const PARCEL_LENGTH_SCALE = PARCEL_SPACING_MM / REFERENCE_PARCEL_SPACING_MM;
const PARCEL_REST_MM = 2.5 * PARCEL_LENGTH_SCALE;
const PARCEL_SUPPORT_MM = 6.5 * PARCEL_LENGTH_SCALE;
const PARCEL_SUPPORT2_MM = PARCEL_SUPPORT_MM * PARCEL_SUPPORT_MM;
const TOPOLOGY_LINK_MM = 4.5 * PARCEL_LENGTH_SCALE;
// Retain the earlier parcel-scale topology contract for regression/provenance while rendering
// a wider observer-scale interface suitable for this deliberately coarse parcel discretisation.
const PARCEL_SURFACE_SIGMA_MM = 0.82 * PARCEL_SPACING_MM;
const PARCEL_SURFACE_ISO_LEVEL = 0.52;
const PARCEL_SURFACE_LINK_MM = Math.sqrt(8.0 * PARCEL_SURFACE_SIGMA_MM *
  PARCEL_SURFACE_SIGMA_MM * Math.log(2.0 / PARCEL_SURFACE_ISO_LEVEL));
const RENDER_SURFACE_SIGMA_MM = (4.2 / REFERENCE_PARCEL_SPACING_MM) * PARCEL_SPACING_MM;
const RENDER_SURFACE_ISO_LEVEL = 0.38;
// Pairwise lower bound for two equal Gaussian splats to share the emitted isosurface.
const RENDER_SURFACE_LINK_MM = Math.sqrt(8.0 * RENDER_SURFACE_SIGMA_MM *
  RENDER_SURFACE_SIGMA_MM * Math.log(2.0 / RENDER_SURFACE_ISO_LEVEL));
const FLUID_NECK_MIN_MM = (4.8 / REFERENCE_PARCEL_SPACING_MM) * PARCEL_SPACING_MM;
const FLUID_NECK_SAMPLES = 2;
const FLUID_NECK_WEIGHT = 0.35;
const MAX_SPEED_MM_S = 6.0;
const PAIR_REPULSION_MM_S2 = 22.0;
const PAIR_ACCEL_LIMIT_MM_S2 = 16.0;

const { clamp, clamp01, mix3: mixRgb, finite } = helpers.math;
function bitCount(v) {
  let x = v >>> 0, count = 0;
  while (x !== 0) { count += x & 1; x >>>= 1; }
  return count;
}
const parcelNoise01 = helpers.random.parcelNoise01;
function phaseEquilibrium(temperatureK, meltingTemperatureK) {
  const widthK = 2.4;
  return 1.0 / (1.0 + Math.exp(-(temperatureK - meltingTemperatureK) / widthK));
}
function packedDropletPoints(count) {
  const spacing = PARCEL_SPACING_MM;
  let radius = spacing * (Math.cbrt(3.0 * count / (4.0 * Math.PI)) + 0.9);
  let candidates = [];
  while (candidates.length < count) {
    candidates = [];
    const half = Math.ceil(radius / spacing);
    for (let iz = -half; iz <= half; iz += 1) {
      for (let iy = -half; iy <= half; iy += 1) {
        for (let ix = -half; ix <= half; ix += 1) {
          const x = ix * spacing, y = iy * spacing, z = iz * spacing;
          const r2 = x * x + y * y + z * z;
          if (r2 <= radius * radius) candidates.push([x, y, z, r2]);
        }
      }
    }
    radius += 0.5 * spacing;
  }
  candidates.sort((a, b) => a[3] - b[3] || a[2] - b[2] || a[1] - b[1] || a[0] - b[0]);
  return candidates.slice(0, count);
}

const opticsFor = helpers.materialFacts.optics;

function inferredParameters(cascade) {
  return {
    source: "ctx.cascade(Geant4 material seed -> nano descriptor -> macro thermofluid)",
    meltingTemperatureK: clamp(finite(cascade.macro_melting_temperature_k,
      "melting temperature"), 307.0, 322.0),
    waxThermalExpansionPerK: clamp(finite(cascade.macro_wax_thermal_expansion_per_k,
      "wax thermal expansion"), 0.00055, 0.0016),
    liquidDensityOffsetFraction: clamp(finite(cascade.macro_liquid_density_offset_fraction,
      "liquid density offset"), 0.0, 0.02),
    waxHeatExchangePerS: clamp(finite(cascade.macro_wax_heat_exchange_per_s,
      "wax heat exchange"), 0.01, 0.15),
    phaseRelaxationPerS: clamp(finite(cascade.macro_phase_relaxation_per_s,
      "phase relaxation"), 0.02, 0.25),
    carrierThermalDiffusivityMm2S: clamp(finite(
      cascade.macro_carrier_thermal_diffusivity_mm2_s,
      "carrier thermal diffusivity"), 0.2, 30.0),
    effectiveDynamicViscosityPaS: clamp(finite(
      cascade.macro_effective_dynamic_viscosity_pa_s,
      "effective dynamic viscosity"), 0.08, 1.5),
    effectiveDropletRadiusMm: clamp(finite(cascade.macro_effective_droplet_radius_mm,
      "effective droplet radius"), 1.5, 7.0),
    cohesionAccelMmS2: clamp(finite(cascade.macro_cohesion_accel_mm_s2,
      "cohesion acceleration"), 0.0, 8.0),
    velocityRelaxationPerS: clamp(finite(cascade.macro_velocity_relaxation_per_s,
      "velocity relaxation"), 0.2, 4.0),
    heaterCouplingPerS: clamp(finite(cascade.macro_heater_coupling_per_s,
      "heater coupling"), 0.02, 0.35),
    topCoolingPerS: clamp(finite(cascade.macro_top_cooling_per_s,
      "top cooling"), 0.01, 0.30),
    carrierThermalExpansionPerK: clamp(finite(
      cascade.macro_carrier_thermal_expansion_per_k,
      "carrier thermal expansion"), 0.0001, 0.0007),
    waxToCarrierHeatCapacityRatio: clamp(finite(
      cascade.macro_wax_to_carrier_heat_capacity_ratio,
      "wax/carrier heat capacity ratio"), 0.01, 0.30),
    interfaceVelocityCouplingPerS: clamp(finite(
      cascade.macro_interface_velocity_coupling_per_s,
      "interfacial velocity coupling"), 0.1, 5.0),
    carrierCirculationMmS: clamp(finite(cascade.macro_carrier_circulation_mm_s,
      "carrier circulation"), 0.0, 3.0),
    carrierAdvectionPerS: clamp(finite(cascade.macro_carrier_advection_per_s,
      "carrier advection"), 0.05, 3.0),
    carrierVorticityPerS: clamp(finite(cascade.macro_carrier_vorticity_per_s,
      "carrier vorticity"), 0.0, 0.05),
    lateralPlumeFraction: clamp(finite(cascade.macro_lateral_plume_fraction,
      "lateral plume fraction"), 0.0, 1.0)
  };
}

const frameClock = TRECH_VIEWS["lava_lamp"]["frameClock1"](APPARATUS, helpers);

function renderSurfaceHint(state) {
  return TRECH_VIEWS["lava_lamp"]["renderSurfaceHint"](state, APPARATUS, FLUID_NECK_MIN_MM, FLUID_NECK_SAMPLES, FLUID_NECK_WEIGHT, RADIAL_MAX_MM, RENDER_SURFACE_ISO_LEVEL, RENDER_SURFACE_LINK_MM, RENDER_SURFACE_SIGMA_MM, REPRESENTATION, Z_MAX_MM, Z_MIN_MM);
}

function carrierCellIndex(zMm) {
  const fraction = clamp01(zMm / APPARATUS.liquidHeightMm);
  return Math.min(APPARATUS.carrierThermalCells - 1,
    Math.floor(fraction * APPARATUS.carrierThermalCells));
}

function waxDensityGcm3(state, particleIndex) {
  const deltaT = state.temperatureK[particleIndex] - APPARATUS.ambientTemperatureK;
  const expansion = 1.0 + state.params.waxThermalExpansionPerK * deltaT;
  return state.waxColdDensityGcm3 / Math.max(0.8, expansion) *
    (1.0 - state.params.liquidDensityOffsetFraction * state.liquidFraction[particleIndex]);
}

function carrierDensityGcm3(state, cellIndex) {
  const deltaT = state.carrierTemperatureK[cellIndex] - APPARATUS.ambientTemperatureK;
  return state.carrierReferenceDensityGcm3 /
    Math.max(0.9, 1.0 + state.params.carrierThermalExpansionPerK * deltaT);
}

function gridKey(ix, iy, iz) { return ix + "," + iy + "," + iz; }
function buildSpatialGrid(state, cellSizeMm) {
  const grid = new Map();
  const inv = 1.0 / cellSizeMm;
  for (let i = 0; i < state.n; i += 1) {
    const ix = Math.floor((state.px[i] + APPARATUS.innerRadiusMm) * inv);
    const iy = Math.floor((state.py[i] + APPARATUS.innerRadiusMm) * inv);
    const iz = Math.floor(state.pz[i] * inv);
    const key = gridKey(ix, iy, iz);
    let cell = grid.get(key);
    if (!cell) { cell = []; grid.set(key, cell); }
    cell.push(i);
  }
  return grid;
}

function forEachNeighbourPair(state, grid, cellSizeMm, maximumDistance2, callback) {
  const inv = 1.0 / cellSizeMm;
  for (let i = 0; i < state.n; i += 1) {
    const ix = Math.floor((state.px[i] + APPARATUS.innerRadiusMm) * inv);
    const iy = Math.floor((state.py[i] + APPARATUS.innerRadiusMm) * inv);
    const iz = Math.floor(state.pz[i] * inv);
    for (let dxCell = -1; dxCell <= 1; dxCell += 1) {
      for (let dyCell = -1; dyCell <= 1; dyCell += 1) {
        for (let dzCell = -1; dzCell <= 1; dzCell += 1) {
          const cell = grid.get(gridKey(ix + dxCell, iy + dyCell, iz + dzCell));
          if (!cell) continue;
          for (let q = 0; q < cell.length; q += 1) {
            const j = cell[q];
            if (j <= i) continue;
            const dx = state.px[j] - state.px[i];
            const dy = state.py[j] - state.py[i];
            const dz = state.pz[j] - state.pz[i];
            const distance2 = dx * dx + dy * dy + dz * dz;
            if (distance2 < maximumDistance2) callback(i, j, dx, dy, dz, distance2);
          }
        }
      }
    }
  }
}

function advanceCarrierThermalField(state, dt) {
  TRECH_TRACE.authored("lava_lamp.advanceCarrierThermalField");  // residual authored law (migration ledger)
  const cells = APPARATUS.carrierThermalCells;
  const dz = APPARATUS.liquidHeightMm / cells;
  const diffusion = state.params.carrierThermalDiffusivityMm2S * dt / (dz * dz);
  const old = state.carrierTemperatureK;
  const next = state.carrierNextTemperatureK;
  for (let c = 0; c < cells; c += 1) {
    const below = c > 0 ? old[c - 1] : old[c];
    const above = c + 1 < cells ? old[c + 1] : old[c];
    next[c] = old[c] + diffusion * (below - 2.0 * old[c] + above);
  }
  next[0] += state.params.heaterCouplingPerS *
    (APPARATUS.heaterTemperatureK - next[0]) * dt;
  next[cells - 1] += state.params.topCoolingPerS *
    (APPARATUS.ambientTemperatureK - next[cells - 1]) * dt;
  state.carrierTemperatureK = next;
  state.carrierNextTemperatureK = old;
}

function applyThermalAndPhaseState(state, dt) {
  TRECH_TRACE.authored("lava_lamp.applyThermalAndPhaseState");  // residual authored law (migration ledger)
  state.carrierHeatDeltaK.fill(0.0);
  const parcelCapacityShare = state.params.waxToCarrierHeatCapacityRatio / state.n;
  for (let i = 0; i < state.n; i += 1) {
    const cell = carrierCellIndex(state.pz[i]);
    const exchange = state.params.waxHeatExchangePerS * state.heatBias[i];
    const dT = exchange * (state.carrierTemperatureK[cell] - state.temperatureK[i]) * dt;
    state.temperatureK[i] += dT;
    state.carrierHeatDeltaK[cell] -= dT * parcelCapacityShare;
    const equilibrium = phaseEquilibrium(state.temperatureK[i],
      state.params.meltingTemperatureK);
    const relax = 1.0 - Math.exp(-state.params.phaseRelaxationPerS * dt);
    state.liquidFraction[i] = clamp01(state.liquidFraction[i] +
      (equilibrium - state.liquidFraction[i]) * relax);
    state.densityGcm3[i] = waxDensityGcm3(state, i);
  }
  for (let c = 0; c < APPARATUS.carrierThermalCells; c += 1) {
    state.carrierTemperatureK[c] += state.carrierHeatDeltaK[c];
  }
  // Observation: the wax heat each carrier cell received during the current output frame.
  if (state.carrierWaxHeatFrameK) {
    for (let c = 0; c < APPARATUS.carrierThermalCells; c += 1) {
      state.carrierWaxHeatFrameK[c] += state.carrierHeatDeltaK[c];
    }
  }
}

function applyPairDynamics(state, dt) {
  TRECH_TRACE.authored("lava_lamp.applyPairDynamics");  // residual authored law (migration ledger)
  state.ax.fill(0.0); state.ay.fill(0.0); state.az.fill(0.0);
  state.mixVx.fill(0.0); state.mixVy.fill(0.0); state.mixVz.fill(0.0);
  state.neighbourCount.fill(0);
  const grid = buildSpatialGrid(state, PARCEL_SUPPORT_MM);
  forEachNeighbourPair(state, grid, PARCEL_SUPPORT_MM, PARCEL_SUPPORT2_MM,
    (i, j, dx, dy, dz, distance2) => {
    if (distance2 < 1e-12) return;
    const distance = Math.sqrt(distance2);
    const nx = dx / distance, ny = dy / distance, nz = dz / distance;
    const liquidPair = 0.30 + 0.70 * Math.min(state.liquidFraction[i],
      state.liquidFraction[j]);
    let acceleration = 0.0;
    if (distance < PARCEL_REST_MM) {
      acceleration = -PAIR_REPULSION_MM_S2 *
        (PARCEL_REST_MM - distance) / PARCEL_REST_MM;
    } else {
      const q = (distance - PARCEL_REST_MM) /
        (PARCEL_SUPPORT_MM - PARCEL_REST_MM);
      acceleration = state.params.cohesionAccelMmS2 * liquidPair * q * (1.0 - q);
    }
    acceleration = clamp(acceleration, -PAIR_ACCEL_LIMIT_MM_S2, PAIR_ACCEL_LIMIT_MM_S2);
    const fx = acceleration * nx, fy = acceleration * ny, fz = acceleration * nz;
    state.ax[i] += fx; state.ay[i] += fy; state.az[i] += fz;
    state.ax[j] -= fx; state.ay[j] -= fy; state.az[j] -= fz;
    state.neighbourCount[i] += 1; state.neighbourCount[j] += 1;

    const kernel = (1.0 - distance / PARCEL_SUPPORT_MM) * liquidPair;
    const weight = 1.0 - Math.exp(-state.params.interfaceVelocityCouplingPerS * kernel * dt);
    const dvx = (state.vx[j] - state.vx[i]) * weight;
    const dvy = (state.vy[j] - state.vy[i]) * weight;
    const dvz = (state.vz[j] - state.vz[i]) * weight;
    state.mixVx[i] += dvx; state.mixVy[i] += dvy; state.mixVz[i] += dvz;
    state.mixVx[j] -= dvx; state.mixVy[j] -= dvy; state.mixVz[j] -= dvz;
  });
}

function carrierFlowAt(state, i) {
  const heightFraction = clamp01(state.pz[i] / APPARATUS.liquidHeightMm);
  const radial = Math.sqrt(state.px[i] * state.px[i] + state.py[i] * state.py[i]);
  const radialFraction = clamp01(radial / RADIAL_MAX_MM);
  const circulation = state.params.carrierCirculationMmS;
  const rotation = state.convectionHandedness * state.params.carrierVorticityPerS *
    state.physicsTimeS;
  const cosRotation = Math.cos(rotation), sinRotation = Math.sin(rotation);
  const axisX = state.convectionAxisX * cosRotation -
    state.convectionAxisY * sinRotation;
  const axisY = state.convectionAxisX * sinRotation +
    state.convectionAxisY * cosRotation;
  // A 3-D cylindrical convection basis: radial turnover, a microstate-oriented lateral roll,
  // and azimuthal vorticity. Magnitudes come from the cascade; initial thermal fluctuations set
  // the orientation and handedness. It contains no blob target, cycle timing, or parcel path.
  const radialSpeed = -0.55 * circulation * Math.sin(2.0 * Math.PI * heightFraction) *
    (1.0 - 0.35 * radialFraction);
  const lateralSpeed = state.params.lateralPlumeFraction * circulation *
    Math.cos(Math.PI * heightFraction) * (1.0 - 0.55 * radialFraction * radialFraction);
  const swirlSpeed = state.convectionHandedness * state.params.carrierVorticityPerS * radial *
    Math.sin(Math.PI * heightFraction);
  const plumeProjection = (state.px[i] * axisX + state.py[i] * axisY) / RADIAL_MAX_MM;
  const verticalSpeed = 0.30 * circulation * Math.sin(Math.PI * heightFraction) *
    (1.0 - 2.0 * radialFraction * radialFraction +
      state.params.lateralPlumeFraction * plumeProjection);
  const invRadial = radial > 1e-9 ? 1.0 / radial : 0.0;
  const radialX = state.px[i] * invRadial, radialY = state.py[i] * invRadial;
  return {
    vx: radialSpeed * radialX + lateralSpeed * axisX - swirlSpeed * radialY,
    vy: radialSpeed * radialY + lateralSpeed * axisY + swirlSpeed * radialX,
    vz: verticalSpeed
  };
}

function projectBoundary(state, i) {
  const radial2 = state.px[i] * state.px[i] + state.py[i] * state.py[i];
  if (radial2 > RADIAL_MAX_MM * RADIAL_MAX_MM) {
    const radial = Math.sqrt(radial2);
    const nx = state.px[i] / radial, ny = state.py[i] / radial;
    state.px[i] = nx * RADIAL_MAX_MM;
    state.py[i] = ny * RADIAL_MAX_MM;
    const outward = state.vx[i] * nx + state.vy[i] * ny;
    if (outward > 0.0) {
      state.vx[i] -= 1.35 * outward * nx;
      state.vy[i] -= 1.35 * outward * ny;
    }
    state.vx[i] *= 0.72; state.vy[i] *= 0.72;
  }
  if (state.pz[i] < Z_MIN_MM) {
    state.pz[i] = Z_MIN_MM;
    if (state.vz[i] < 0.0) state.vz[i] *= -0.12;
    state.vx[i] *= 0.82; state.vy[i] *= 0.82;
  } else if (state.pz[i] > Z_MAX_MM) {
    state.pz[i] = Z_MAX_MM;
    if (state.vz[i] > 0.0) state.vz[i] *= -0.12;
    state.vx[i] *= 0.82; state.vy[i] *= 0.82;
  }
}

function advanceParcelDynamics(state, dt) {
  TRECH_TRACE.authored("lava_lamp.advanceParcelDynamics");  // residual authored law (migration ledger)
  applyPairDynamics(state, dt);
  const velocityRelax = 1.0 - Math.exp(-state.params.velocityRelaxationPerS * dt);
  const carrierAdvection = 1.0 - Math.exp(-state.params.carrierAdvectionPerS * dt);
  const radiusM = state.params.effectiveDropletRadiusMm * 1e-3;
  for (let i = 0; i < state.n; i += 1) {
    const cell = carrierCellIndex(state.pz[i]);
    const carrierDensity = carrierDensityGcm3(state, cell);
    const densityDifferenceKgM3 = (carrierDensity - state.densityGcm3[i]) * 1000.0;
    const terminalMps = (2.0 / 9.0) * densityDifferenceKgM3 * 9.80665 *
      radiusM * radiusM / state.params.effectiveDynamicViscosityPaS;
    const carrierFlow = carrierFlowAt(state, i);
    const targetVz = clamp(terminalMps * 1000.0 + carrierFlow.vz,
      -MAX_SPEED_MM_S, MAX_SPEED_MM_S);
    state.vz[i] += (targetVz - state.vz[i]) * velocityRelax;
    state.vx[i] += (carrierFlow.vx - state.vx[i]) * carrierAdvection;
    state.vy[i] += (carrierFlow.vy - state.vy[i]) * carrierAdvection;
    const neighbourScale = 1.0 / Math.max(1, state.neighbourCount[i]);
    state.vx[i] += state.ax[i] * neighbourScale * dt +
      state.mixVx[i] * neighbourScale;
    state.vy[i] += state.ay[i] * neighbourScale * dt +
      state.mixVy[i] * neighbourScale;
    state.vz[i] += state.az[i] * neighbourScale * dt +
      state.mixVz[i] * neighbourScale;
    let speed = Math.sqrt(state.vx[i] * state.vx[i] + state.vy[i] * state.vy[i] +
      state.vz[i] * state.vz[i]);
    if (speed > MAX_SPEED_MM_S) {
      state.velocityClampCount += 1;
      const scale = MAX_SPEED_MM_S / speed;
      state.vx[i] *= scale; state.vy[i] *= scale; state.vz[i] *= scale;
      speed = MAX_SPEED_MM_S;
    }
    state.px[i] += state.vx[i] * dt;
    state.py[i] += state.vy[i] * dt;
    state.pz[i] += state.vz[i] * dt;
    projectBoundary(state, i);
    state.maxSpeedMmS = Math.max(state.maxSpeedMmS, speed);
  }
}

function updateStepMetrics(state) {
  let meanVz = 0.0, meanDensityDifference = 0.0, meanLiquid = 0.0;
  let meanX = 0.0, meanY = 0.0, meanZ = 0.0, meanHorizontalSpeed = 0.0;
  let minZ = Infinity, maxZ = -Infinity;
  for (let i = 0; i < state.n; i += 1) {
    const cell = carrierCellIndex(state.pz[i]);
    meanVz += state.vz[i];
    meanDensityDifference += carrierDensityGcm3(state, cell) - state.densityGcm3[i];
    meanLiquid += state.liquidFraction[i];
    meanX += state.px[i];
    meanY += state.py[i];
    meanZ += state.pz[i];
    meanHorizontalSpeed += Math.sqrt(state.vx[i] * state.vx[i] +
      state.vy[i] * state.vy[i]);
    minZ = Math.min(minZ, state.pz[i]);
    maxZ = Math.max(maxZ, state.pz[i]);
  }
  meanVz /= state.n;
  meanDensityDifference /= state.n;
  meanLiquid /= state.n;
  meanX /= state.n;
  meanY /= state.n;
  meanZ /= state.n;
  meanHorizontalSpeed /= state.n;
  if (meanVz > 0.03) state.upwardPhysicsSteps += 1;
  if (meanVz < -0.03) state.downwardPhysicsSteps += 1;
  if (meanDensityDifference > 0.001) state.lighterThanCarrierSteps += 1;
  if (meanDensityDifference < -0.001) state.heavierThanCarrierSteps += 1;
  const buoyancySign = meanDensityDifference > 0.001 ? 1 :
    (meanDensityDifference < -0.001 ? -1 : 0);
  const motionSign = meanVz > 0.03 ? 1 : (meanVz < -0.03 ? -1 : 0);
  if (buoyancySign !== 0 && state.lastBuoyancySign !== 0 &&
      buoyancySign !== state.lastBuoyancySign) state.buoyancySignChanges += 1;
  if (motionSign !== 0 && state.lastMotionSign !== 0 &&
      motionSign !== state.lastMotionSign) state.motionSignChanges += 1;
  if (buoyancySign !== 0) state.lastBuoyancySign = buoyancySign;
  if (motionSign !== 0) state.lastMotionSign = motionSign;
  if (buoyancySign !== 0 && motionSign !== 0) {
    if (buoyancySign === motionSign) state.buoyancyAlignedSteps += 1;
    else state.buoyancyOpposedSteps += 1;
  }
  state.minMeanLiquidFraction = Math.min(state.minMeanLiquidFraction, meanLiquid);
  state.maxMeanLiquidFraction = Math.max(state.maxMeanLiquidFraction, meanLiquid);
  state.minMeanZMm = Math.min(state.minMeanZMm, meanZ);
  state.maxMeanZMm = Math.max(state.maxMeanZMm, meanZ);
  state.minMeanXMm = Math.min(state.minMeanXMm, meanX);
  state.maxMeanXMm = Math.max(state.maxMeanXMm, meanX);
  state.minMeanYMm = Math.min(state.minMeanYMm, meanY);
  state.maxMeanYMm = Math.max(state.maxMeanYMm, meanY);
  state.maxMeanHorizontalSpeedMmS = Math.max(state.maxMeanHorizontalSpeedMmS,
    meanHorizontalSpeed);
  if (meanHorizontalSpeed > 0.05) state.lateralPhysicsSteps += 1;
  if (state.previousMeanX !== null) {
    state.centroidXyPathMm += Math.sqrt((meanX - state.previousMeanX) *
      (meanX - state.previousMeanX) + (meanY - state.previousMeanY) *
      (meanY - state.previousMeanY));
  }
  state.previousMeanX = meanX;
  state.previousMeanY = meanY;
  const centroidRadius = Math.sqrt(meanX * meanX + meanY * meanY);
  if (centroidRadius > 1.0) {
    const angle01 = (Math.atan2(meanY, meanX) + Math.PI) / (2.0 * Math.PI);
    const bin = Math.min(11, Math.floor(angle01 * 12.0));
    state.centroidAzimuthMask |= (1 << bin);
  }
  state.minParticleZMm = Math.min(state.minParticleZMm, minZ);
  state.maxParticleZMm = Math.max(state.maxParticleZMm, maxZ);
}

function physicsStep(state, dt) {
  advanceCarrierThermalField(state, dt);
  applyThermalAndPhaseState(state, dt);
  advanceParcelDynamics(state, dt);
  state.physicsTimeS += dt;
  state.physicsSteps += 1;
  updateStepMetrics(state);
}

function advanceTo(state, targetTimeS) {
  const epsilon = 1e-10;
  while (state.physicsTimeS + APPARATUS.physicsStepS <= targetTimeS + epsilon) {
    physicsStep(state, APPARATUS.physicsStepS);
  }
  const remainder = targetTimeS - state.physicsTimeS;
  if (remainder > epsilon) physicsStep(state, remainder);
  state.physicsTimeS = targetTimeS;
}

// --- Validation observer ---------------------------------------------------------------
// At each output frame the lamp hands its observed state to its validation companion, which
// may grade engine methods against it (lava_lamp.validation.js). Nothing returned feeds back.
// The frame's wax-heat observation is then cleared.
function observeValidationFrame(ctx, state, timeS, frameIndex, final) {
  TRECH_CHECKS["lava_lamp"].observeFrame(ctx, {state, apparatus: APPARATUS, timeS, frameIndex, final});
  state.carrierWaxHeatFrameK.fill(0.0);
}

function componentLabels(state, linkMm) {
  const parent = new Int32Array(state.n);
  for (let i = 0; i < state.n; i += 1) parent[i] = i;
  function root(a) {
    let x = a;
    while (parent[x] !== x) { parent[x] = parent[parent[x]]; x = parent[x]; }
    return x;
  }
  function unite(a, b) {
    const ra = root(a), rb = root(b);
    if (ra !== rb) parent[rb] = ra;
  }
  const grid = buildSpatialGrid(state, linkMm);
  const link2 = linkMm * linkMm;
  forEachNeighbourPair(state, grid, linkMm, link2, (i, j, dx, dy, dz, distance2) => {
    if (distance2 <= link2) unite(i, j);
  });
  const canonical = new Map();
  const labels = new Int32Array(state.n);
  let next = 0;
  for (let i = 0; i < state.n; i += 1) {
    const r = root(i);
    if (!canonical.has(r)) canonical.set(r, next++);
    labels[i] = canonical.get(r);
  }
  return { labels, count: next };
}

function lineageTransitions(previous, current) {
  if (!previous || previous.length !== current.length) return { merges: 0, splits: 0 };
  const priorByCurrent = new Map();
  const currentByPrior = new Map();
  for (let i = 0; i < current.length; i += 1) {
    if (!priorByCurrent.has(current[i])) priorByCurrent.set(current[i], new Set());
    priorByCurrent.get(current[i]).add(previous[i]);
    if (!currentByPrior.has(previous[i])) currentByPrior.set(previous[i], new Set());
    currentByPrior.get(previous[i]).add(current[i]);
  }
  let merges = 0, splits = 0;
  for (const sources of priorByCurrent.values()) if (sources.size > 1) merges += 1;
  for (const destinations of currentByPrior.values()) if (destinations.size > 1) splits += 1;
  return { merges, splits };
}

function frameState(state) {
  return TRECH_VIEWS["lava_lamp"]["frameState"](state, APPARATUS, PARCEL_SURFACE_LINK_MM, RENDER_SURFACE_LINK_MM, REPRESENTATION, TOPOLOGY_LINK_MM, clamp01, componentLabels, mixRgb);
}

function observedPhase(state, frame) {
  return TRECH_VIEWS["lava_lamp"]["observedPhase"](state, frame);
}

function emitFrame(ctx, state, frameIndex) {
  TRECH_VIEWS["lava_lamp"]["emitFrame"](ctx, state, frameIndex, APPARATUS, Float64Array, Int32Array, REPRESENTATION, TRECH_VIEWS, frameClock, frameState, lineageTransitions, observedPhase, renderSurfaceHint);
  if (detectDomains) {
    const features = { x_mm: state.px, y_mm: state.py, z_mm: state.pz };
    const shared_distance_scale = domainMethod === "density";
    const report = ctx.detectDomains({ features, method: domainMethod, shared_distance_scale });
    if (report) {
      state.statisticalDomains = globalThis.TRECH_TRACK_DOMAINS(report, state.statisticalDomains);
      ctx.emit("domain_discovery", {
        frame: frameIndex, method: domainMethod, shared_distance_scale, report,
        lineage: state.statisticalDomains.groups.map(({id, predecessors}) => ({id, predecessors}))
      });
    }
  }
}

// --- online response-domain learning (ctx.learnDomains) ----------------------
// The learner sees each parcel's state at the start of an output interval --
// height, radius, temperature, molten fraction, the carrier temperature around
// it, its vertical velocity and the heater temperature (run context) -- and the
// interval-averaged heating rate and
// vertical velocity the fine physics steps produced. Domains emerge where one
// frame-scale law stops explaining the parcels; no phase or droplet label is
// read. It is a coarse-grained (meso) lift of the authored step laws and never
// feeds back into the lamp.
function parcelSnapshot(state) {
  const n = state.n;
  const carrier = new Float64Array(n), radius = new Float64Array(n);
  for (let i = 0; i < n; i += 1) {
    carrier[i] = state.carrierTemperatureK[carrierCellIndex(state.pz[i])];
    radius[i] = Math.sqrt(state.px[i] * state.px[i] + state.py[i] * state.py[i]);
  }
  return {
    time: state.physicsTimeS,
    z_mm: Float64Array.from(state.pz), radius_mm: radius,
    temperature_k: Float64Array.from(state.temperatureK),
    liquid_fraction: Float64Array.from(state.liquidFraction),
    carrier_temperature_k: carrier, vz_mm_s: Float64Array.from(state.vz)
  };
}

// The heater temperature is run context: constant within a run, it lets
// domains learned across a campaign condition on the operating point.
function learnerFeatures(start, n) {
  return {
    z_mm: start.z_mm, radius_mm: start.radius_mm, temperature_k: start.temperature_k,
    liquid_fraction: start.liquid_fraction, carrier_temperature_k: start.carrier_temperature_k,
    vz_mm_s: start.vz_mm_s,
    heater_temperature_k: new Float64Array(n).fill(APPARATUS.heaterTemperatureK)
  };
}

// --- closed-loop deployment (learn_domains=deploy) ------------------------------
// The authored step laws first advance the lamp over the output interval from the DEPLOYED
// state; what they give each parcel's temperature and height is the shadow. The frozen learner
// (warm start + frozen) then predicts the interval's heating rate and mean vertical velocity
// from the frame-start features, and those predictions DRIVE the parcels: temperature, height
// and vertical velocity are replaced by the learned values (explicit Euler over the interval,
// the lamp's height bounds and speed cap), density follows. Horizontal motion, the carrier
// column, phase relaxation and the fine-step metrics stay authored, so the learner owns the
// thermal/vertical response and its error feeds back into every later frame. The per-frame gap
// to the shadow, by run third, shows whether it compounds. The heat the learned temperatures
// add beyond the authored exchange is not taken from the carrier and is reported.
// With the trust gate (deploy_trust_gate, default on) the engine publishes no prediction for a
// row its learner flags as extrapolating; that parcel is handed back to the shadow law for the
// frame and counted, so the learner drives only states inside its own support.
function deployParcelResponse(ctx, state, start, target, frameIndex) {
  const dt = target - start.time;
  if (!(dt > 0)) return;
  const n = state.n;
  const features = learnerFeatures(start, n);
  const report = ctx.learnDomains({
    name: "lamp_parcels_deployed",
    time: target,
    features,
    options: { warm_start: LEARNER_STATE, frozen: true },
    withhold_extrapolated: deployTrustGate,
    report: "summary"
  });
  if (!report) throw new Error("learn_domains=deploy requires determinism.mode=predictive");
  const d = state.deploy;
  const withheld = Number(report.withheld || 0);
  const third = Math.min(2, Math.floor(3 * (frameIndex - 1) / APPARATUS.outputTicks));
  const phase = d.phases[third];
  const heating = report.predictions.heating_k_per_s || [];
  const rise = report.predictions.mean_vz_mm_s || [];
  const capacityShare = state.params.waxToCarrierHeatCapacityRatio / n;
  for (let i = 0; i < n; i += 1) {
    const h = heating[i], v = rise[i];
    if (h === null || v === null || !Number.isFinite(h) || !Number.isFinite(v)) {
      d.untouched += 1;
      continue;
    }
    const shadowT = state.temperatureK[i], shadowZ = state.pz[i];
    const vz = clamp(v, -MAX_SPEED_MM_S, MAX_SPEED_MM_S);
    state.temperatureK[i] = start.temperature_k[i] + h * dt;
    state.pz[i] = clamp(start.z_mm[i] + vz * dt, Z_MIN_MM, Z_MAX_MM);
    state.vz[i] = vz;
    state.densityGcm3[i] = waxDensityGcm3(state, i);
    const eT = state.temperatureK[i] - shadowT, eZ = state.pz[i] - shadowZ;
    d.sq.temperature_k += eT * eT; phase.sq.temperature_k += eT * eT;
    d.sq.z_mm += eZ * eZ; phase.sq.z_mm += eZ * eZ;
    d.signed.temperature_k += eT; phase.signed.temperature_k += eT;
    d.signed.z_mm += eZ; phase.signed.z_mm += eZ;
    d.maxAbs.temperature_k = Math.max(d.maxAbs.temperature_k, Math.abs(eT));
    d.maxAbs.z_mm = Math.max(d.maxAbs.z_mm, Math.abs(eZ));
    d.unbalancedCarrierK += eT * capacityShare;
    d.applied += 1;
    phase.n += 1;
  }
  d.calls += 1;
  d.elements += n;
  d.extrapolated += Number(report.extrapolated || 0);
  // Withheld rows are the untouched ones the trust gate produced: handed back, not missing.
  d.handedBack += withheld;
  d.untouched -= withheld;
  phase.handedBack += withheld;
  if (frameIndex % 10 === 0 || frameIndex >= APPARATUS.outputTicks) {
    ctx.emit("domain_learning", TRECH_DOMAIN_LEARNING.summarize(report,
      { scenario: "lava_lamp", frame: frameIndex, mode: "deploy" },
      { samples: { features, count: 48 } }));
  }
}

function deploySummary(state) {
  const d = state.deploy;
  const dt = APPARATUS.outputTickIntervalS;
  const block = (sq, signed, count) => ({
    temperature_k: Math.sqrt(sq.temperature_k / Math.max(count, 1)),
    z_mm: Math.sqrt(sq.z_mm / Math.max(count, 1)),
    mean_signed_temperature_k: signed.temperature_k / Math.max(count, 1),
    mean_signed_z_mm: signed.z_mm / Math.max(count, 1)
  });
  const all = block(d.sq, d.signed, d.applied);
  return {
    calls: d.calls, element_steps: d.elements, applied: d.applied, untouched: d.untouched,
    extrapolated: d.extrapolated, interval_s: dt,
    trust_gate: deployTrustGate ? "withhold_extrapolated" : "none",
    // Parcel-frames the gate handed back to the authored law, and the learner's share.
    handed_back: d.handedBack,
    learned_share: d.applied / Math.max(d.elements, 1),
    // Per parcel and output frame: learner minus the authored shadow from the same state.
    rmse: { temperature_k: all.temperature_k, z_mm: all.z_mm },
    // The same gaps as interval rates, comparable with the learner's target RMSE.
    rate_rmse: { heating_k_per_s: all.temperature_k / dt, mean_vz_mm_s: all.z_mm / dt },
    mean_signed: { temperature_k: all.mean_signed_temperature_k, z_mm: all.mean_signed_z_mm },
    max_abs: d.maxAbs,
    // RMSE over the parcel-frames the learner drove; handed_back counts the rest of the third.
    rmse_by_third: d.phases.map((ph) => Object.assign({ element_steps: ph.n, handed_back: ph.handedBack },
      block(ph.sq, ph.signed, ph.n))),
    // Carrier-equivalent kelvin the learned temperatures added beyond the authored exchange
    // (wax heat capacity share), summed over the run: heat the deployment did not conserve.
    unbalanced_carrier_heat_k: d.unbalancedCarrierK
  };
}

function learnParcelResponse(ctx, state, start, target, frameIndex) {
  const dt = target - start.time;
  if (!(dt > 0)) return;
  const n = state.n;
  const heating = new Float64Array(n), rise = new Float64Array(n);
  for (let i = 0; i < n; i += 1) {
    heating[i] = (state.temperatureK[i] - start.temperature_k[i]) / dt;
    rise[i] = (state.pz[i] - start.z_mm[i]) / dt;
  }
  const finalFrame = frameIndex >= APPARATUS.outputTicks;
  const features = learnerFeatures(start, n);
  const report = ctx.learnDomains({
    name: "lamp_parcels",
    time: target,
    features,
    targets: { heating_k_per_s: heating, mean_vz_mm_s: rise },
    options: LEARNER_STATE ? { warm_start: LEARNER_STATE, frozen: learnDomains === "evaluate" }
                           : { min_elements: 24, forgetting: 1.0 },
    report: finalFrame ? "full" : "summary",
    export_rows: finalFrame
  });
  if (!report) return;
  const labels = Array.from(start.liquid_fraction, (f) => (f >= 0.5 ? "molten" : "solid"));
  const agreement = TRECH_DOMAIN_LEARNING.agreement(report.elementDomains, labels);
  state.learning = state.learning || TRECH_DOMAIN_LEARNING.accumulator();
  TRECH_DOMAIN_LEARNING.accumulate(state.learning, report, agreement.contingency);
  ctx.emit("domain_learning", TRECH_DOMAIN_LEARNING.summarize(report,
    { scenario: "lava_lamp", frame: frameIndex, mode: learnDomains },
    { labels, allTendencies: finalFrame, samples: { features, count: 48 } }));
}

function initParticles(state) {
  const n = state.n;
  let particle = 0;
  for (let droplet = 0; droplet < APPARATUS.initialDroplets; droplet += 1) {
    const remaining = n - particle;
    const dropletsRemaining = APPARATUS.initialDroplets - droplet;
    const count = Math.ceil(remaining / dropletsRemaining);
    const angle = 2.0 * Math.PI * droplet / APPARATUS.initialDroplets;
    const centerRadius = 14.0;
    const centerX = centerRadius * Math.cos(angle);
    const centerY = centerRadius * Math.sin(angle);
    const packed = packedDropletPoints(count);
    for (let local = 0; local < packed.length; local += 1) {
      const i = particle++;
      const point = packed[local];
      state.px[i] = centerX + point[0];
      state.py[i] = centerY + point[1];
      state.pz[i] = clamp(11.5 + point[2], Z_MIN_MM, 24.0);
      state.temperatureK[i] = APPARATUS.ambientTemperatureK +
        0.3 + 0.7 * parcelNoise01(i, 0);
      state.heatBias[i] = 0.85 + 0.30 * parcelNoise01(i, 1);
      state.liquidFraction[i] = phaseEquilibrium(state.temperatureK[i],
        state.params.meltingTemperatureK);
      state.densityGcm3[i] = waxDensityGcm3(state, i);
    }
  }
}

function initializeConvectionOrientation(state) {
  let meanTemperature = 0.0, meanHeatBias = 0.0;
  for (let i = 0; i < state.n; i += 1) {
    meanTemperature += state.temperatureK[i];
    meanHeatBias += state.heatBias[i];
  }
  meanTemperature /= state.n;
  meanHeatBias /= state.n;
  let thermalX = 0.0, thermalY = 0.0, heatX = 0.0, heatY = 0.0;
  for (let i = 0; i < state.n; i += 1) {
    const thermalDelta = state.temperatureK[i] - meanTemperature;
    const heatDelta = state.heatBias[i] - meanHeatBias;
    thermalX += thermalDelta * state.px[i];
    thermalY += thermalDelta * state.py[i];
    heatX += heatDelta * state.px[i];
    heatY += heatDelta * state.py[i];
  }
  let norm = Math.sqrt(thermalX * thermalX + thermalY * thermalY);
  if (norm < 1e-9) {
    const angle = 2.0 * Math.PI * parcelNoise01(state.n, 7);
    thermalX = Math.cos(angle);
    thermalY = Math.sin(angle);
    norm = 1.0;
  }
  state.convectionAxisX = thermalX / norm;
  state.convectionAxisY = thermalY / norm;
  const cross = thermalX * heatY - thermalY * heatX;
  state.convectionHandedness = Math.abs(cross) > 1e-12 ? (cross > 0.0 ? 1.0 : -1.0) :
    (parcelNoise01(state.n, 8) >= 0.5 ? 1.0 : -1.0);
}

function initState(ctx) {
  const carrierProbe = ctx.materials && ctx.materials[CARRIER];
  const waxProbe = ctx.materials && ctx.materials[WAX_BLEND];
  if (!carrierProbe || !waxProbe) throw new Error("Geant4 material probes missing lamp media");
  const cascade = ctx.cascade({
    "context.temperature_span_k": APPARATUS.heaterTemperatureK - APPARATUS.ambientTemperatureK,
    "context.lamp_aspect_ratio": APPARATUS.aspectRatio
  });
  if (!cascade || !cascade.__cascade || cascade.__cascade.stagesRun !== 2) {
    throw new Error("lava-lamp cascade requires predictive mode and two loaded stages");
  }
  const params = inferredParameters(cascade);
  const n = APPARATUS.representativeWaxParcels;
  const cells = APPARATUS.carrierThermalCells;
  const state = {
    carrierProbe,
    waxProbe,
    carrierOptics: opticsFor(ctx, CARRIER),
    waxOptics: opticsFor(ctx, WAX_BLEND),
    cascade,
    params,
    n,
    ids: Array.from({ length: n }, (_, i) => i),
    identityChecksum: n * (n - 1) / 2,
    carrierReferenceDensityGcm3: Number(carrierProbe.density_g_per_cm3),
    waxColdDensityGcm3: Number(waxProbe.density_g_per_cm3),
    px: new Float64Array(n), py: new Float64Array(n), pz: new Float64Array(n),
    vx: new Float64Array(n), vy: new Float64Array(n), vz: new Float64Array(n),
    ax: new Float64Array(n), ay: new Float64Array(n), az: new Float64Array(n),
    mixVx: new Float64Array(n), mixVy: new Float64Array(n), mixVz: new Float64Array(n),
    neighbourCount: new Int32Array(n),
    temperatureK: new Float64Array(n), liquidFraction: new Float64Array(n),
    densityGcm3: new Float64Array(n), heatBias: new Float64Array(n),
    carrierTemperatureK: new Float64Array(cells),
    carrierNextTemperatureK: new Float64Array(cells),
    carrierHeatDeltaK: new Float64Array(cells),
    physicsTimeS: 0.0,
    physicsSteps: 0,
    geant4Events: 0,
    geant4Steps: 0,
    geant4TrackLengthMm: 0.0,
    lastGeant4EventId: -1,
    lastFrame: 0,
    lastPhysicalTimeS: 0.0,
    lastMeanLiquidFraction: 0.0,
    lastEmittedPx: null,
    lastEmittedPy: null,
    lastEmittedPz: null,
    previousComponents: null,
    minComponents: Infinity,
    maxComponents: -Infinity,
    topologyChanges: 0,
    previousRenderLabels: null,
    minRenderComponents: Infinity,
    maxRenderComponents: -Infinity,
    renderMergeEvents: 0,
    renderSplitEvents: 0,
    renderMergedFrames: 0,
    previousParcelSurfaceLabels: null,
    minParcelSurfaceComponents: Infinity,
    maxParcelSurfaceComponents: -Infinity,
    parcelSurfaceMergeEvents: 0,
    parcelSurfaceSplitEvents: 0,
    parcelSurfaceMergedFrames: 0,
    convectionAxisX: 1.0,
    convectionAxisY: 0.0,
    convectionHandedness: 1.0,
    previousMeanX: null,
    previousMeanY: null,
    minMeanXMm: Infinity,
    maxMeanXMm: -Infinity,
    minMeanYMm: Infinity,
    maxMeanYMm: -Infinity,
    centroidXyPathMm: 0.0,
    centroidAzimuthMask: 0,
    maxMeanHorizontalSpeedMmS: 0.0,
    lateralPhysicsSteps: 0,
    maxFrameDisplacementMm: 0.0,
    maxSpeedMmS: 0.0,
    velocityClampCount: 0,
    upwardPhysicsSteps: 0,
    downwardPhysicsSteps: 0,
    lighterThanCarrierSteps: 0,
    lastBuoyancySign: 0,
    lastMotionSign: 0,
    buoyancySignChanges: 0,
    motionSignChanges: 0,
    buoyancyAlignedSteps: 0,
    buoyancyOpposedSteps: 0,
    heavierThanCarrierSteps: 0,
    minMeanLiquidFraction: Infinity,
    maxMeanLiquidFraction: -Infinity,
    minMeanZMm: Infinity,
    maxMeanZMm: -Infinity,
    minParticleZMm: Infinity,
    maxParticleZMm: -Infinity
  };
  state.carrierTemperatureK.fill(APPARATUS.ambientTemperatureK);
  state.carrierNextTemperatureK.fill(APPARATUS.ambientTemperatureK);
  initParticles(state);
  initializeConvectionOrientation(state);
  if (learnDomains === "deploy") {
    const gaps = () => ({ temperature_k: 0, z_mm: 0 });
    state.deploy = { calls: 0, elements: 0, applied: 0, untouched: 0, extrapolated: 0,
      sq: gaps(), signed: gaps(), maxAbs: gaps(), unbalancedCarrierK: 0, handedBack: 0,
      phases: [0, 1, 2].map(() => ({ n: 0, handedBack: 0, sq: gaps(), signed: gaps() })) };
  }
  ctx.state.lavaLamp = state;
  return state;
}

globalThis.TRECH_HOOKS = {
  onRunStart(ctx) {
    const state = initState(ctx);
    state.carrierWaxHeatFrameK = new Float64Array(APPARATUS.carrierThermalCells);
    ctx.emit("lava_lamp_scenario", {
      name: "lava_lamp",
      apparatus: APPARATUS,
      configured_materials: {
        carrier: CARRIER,
        wax_blend: WAX_BLEND,
        wax_base: WAX_BASE,
        density_modifier_proxy: WAX_DENSIFIER,
        density_modifier_mass_fraction: WAX_DENSIFIER_MASS_FRACTION,
        formulation_scope: "simulation reference blend; not a product recipe"
      },
      geant4_materials: [CARRIER, WAX_BLEND, AIR, GLASS],
      geant4_optics: { carrier: state.carrierOptics, wax_blend: state.waxOptics },
      cascade_trace: state.cascade.__cascade,
      inferred_thermofluid_parameters: state.params,
      solver: {
        kind: "persistent thermofluid material parcels",
        physics_step_s: APPARATUS.physicsStepS,
        nominal_wax_volume_mm3: NOMINAL_WAX_VOLUME_MM3,
        parcel_spacing_mm: PARCEL_SPACING_MM,
        particle_identity_conserved: true,
        scheduled_cycle_or_trajectory: false
      },
      representation: renderSurfaceHint(state),
      honest_scope: "Geant4 material/optics base -> TRECH cascade thermophysical coefficients -> persistent hook-layer phase/heat/buoyancy/cohesion solver; macro model is illustrative, not metrology-grade",
      representation_override: REPRESENTATION
    });
    emitFrame(ctx, state, 0);
    observeValidationFrame(ctx, state, 0.0, 0, false);
  },
  onEventEnd(ctx) {
    const state = ctx.state && ctx.state.lavaLamp;
    if (!state) return;
    state.geant4Events += 1;
    state.geant4Steps += Number(ctx.event.totalStepCount || 0);
    state.geant4TrackLengthMm += Number(ctx.event.totalTrackLengthMm || 0.0);
    state.lastGeant4EventId = Number(ctx.event.id);
    const frameIndex = Math.min(APPARATUS.outputTicks, Number(ctx.event.id) + 1);
    const target = frameClock(frameIndex).physicalTimeS;
    const start = learnDomains !== "off" ? parcelSnapshot(state) : null;
    advanceTo(state, target);
    if (learnDomains === "deploy") deployParcelResponse(ctx, state, start, target, frameIndex);
    else if (start) learnParcelResponse(ctx, state, start, target, frameIndex);
    emitFrame(ctx, state, frameIndex);
    observeValidationFrame(ctx, state, target, frameIndex, frameIndex >= APPARATUS.outputTicks);
  },
  onRunEnd(ctx) {
    const state = ctx.state && ctx.state.lavaLamp;
    if (!state) return;
    const seedKeys = state.cascade.__cascade.seedKeys || [];
    const g4Seeded = seedKeys.indexOf("material.G4_WATER.density_g_per_cm3") >= 0 &&
      seedKeys.indexOf("material.lava_wax_blend.density_g_per_cm3") >= 0 &&
      seedKeys.indexOf("material.lava_wax_blend.electron_density_per_cm3") >= 0;
    const frameEnd = frameClock(APPARATUS.outputTicks);
    const idChecksum = state.ids.reduce((sum, id) => sum + id, 0);
    const validation = TRECH_CHECKS["lava_lamp"]["expectations0"](APPARATUS, MAX_SPEED_MM_S, NOMINAL_WAX_VOLUME_MM3, PARCEL_SPACING_MM, Z_MAX_MM, Z_MIN_MM, bitCount, g4Seeded, idChecksum, state);
    ctx.emit("lava_lamp_summary", {
      scenario: "lava_lamp",
      configured_duration_s: APPARATUS.durationS,
      frames: state.lastFrame + 1,
      conditions: {
        heater_temperature_k: APPARATUS.heaterTemperatureK,
        ambient_temperature_k: APPARATUS.ambientTemperatureK,
        wax_representatives: APPARATUS.representativeWaxParcels,
        max_physics_step_s: APPARATUS.physicsStepS,
        render_surface_grid_mm: APPARATUS.renderSurfaceGridMm
      },
      geant4: {
        carrier_density_g_per_cm3: state.carrierReferenceDensityGcm3,
        wax_blend_density_g_per_cm3: state.waxColdDensityGcm3,
        wax_blend_electron_density_per_cm3: state.waxProbe.electron_density_per_cm3,
        events: state.geant4Events,
        steps: state.geant4Steps,
        track_length_mm: state.geant4TrackLengthMm
      },
      cascade: state.cascade.__cascade,
      domain_learning: learnDomains === "off" ? undefined : {
        mode: learnDomains,
        note: "Frame-scale parcel response domains learned online by ctx.learnDomains from the " +
              "fine physics steps; no phase or droplet label is read. Prequential (predict-then-" +
              "learn) error against a pooled single-domain law fed the same parcels; agreement " +
              "with the molten/solid split is computed afterwards. deploy: a frozen learner drives " +
              "each parcel's temperature, height and vertical velocity every output frame; the " +
              "authored step laws from the same state are the shadow.",
        learner_state: domainLearnerModel || null,
        online: state.learning ? TRECH_DOMAIN_LEARNING.finish(state.learning) : null,
        shadow: learnDomains === "deploy" ? deploySummary(state) : undefined
      },
      // Which law advanced the parcels' temperature and height: the authored step laws, or
      // (deploy) the frozen learner with the authored laws as a shadow.
      parcel_response_driver: learnDomains === "deploy" ? "learned_domains" : undefined,
      inferred_thermofluid_parameters: state.params,
      precision: {
        profile: PRECISION.profile,
        requested_profile: PRECISION.requested,
        axes: PRECISION.axes,
        spatial: {
          persistent_parcels: state.n,
          parcel_spacing_mm: PARCEL_SPACING_MM,
          nominal_wax_volume_mm3: NOMINAL_WAX_VOLUME_MM3,
          invariant: "parcel_count * parcel_spacing_mm^3 is constant"
        },
        temporal: { max_physics_step_s: APPARATUS.physicsStepS },
        output: {
          geant4_ticks: APPARATUS.outputTicks,
          interval_s: APPARATUS.outputTickIntervalS
        },
        representation_only: renderSurfaceHint(state)
      },
      dynamics: {
        persistent_parcels: state.n,
        identity_checksum: idChecksum,
        physics_steps: state.physicsSteps,
        max_speed_mm_per_s: state.maxSpeedMmS,
        velocity_clamp_count: state.velocityClampCount,
        max_frame_displacement_mm: state.maxFrameDisplacementMm,
        upward_physics_steps: state.upwardPhysicsSteps,
        downward_physics_steps: state.downwardPhysicsSteps,
        heavier_than_carrier_steps: state.heavierThanCarrierSteps,
        lighter_than_carrier_steps: state.lighterThanCarrierSteps,
        buoyancy_sign_changes: state.buoyancySignChanges,
        motion_sign_changes: state.motionSignChanges,
        buoyancy_aligned_steps: state.buoyancyAlignedSteps,
        buoyancy_opposed_steps: state.buoyancyOpposedSteps,
        mean_liquid_fraction_range: [state.minMeanLiquidFraction,
          state.maxMeanLiquidFraction],
        mean_z_range_mm: [state.minMeanZMm, state.maxMeanZMm],
        particle_z_range_mm: [state.minParticleZMm, state.maxParticleZMm],
        connected_component_range: [state.minComponents, state.maxComponents],
        topology_changes: state.topologyChanges,
        rendered_surface_component_range: [state.minRenderComponents,
          state.maxRenderComponents],
        rendered_surface_merge_events: state.renderMergeEvents,
        rendered_surface_split_events: state.renderSplitEvents,
        rendered_surface_merged_frames: state.renderMergedFrames,
        parcel_surface_component_range: [state.minParcelSurfaceComponents,
          state.maxParcelSurfaceComponents],
        parcel_surface_merge_events: state.parcelSurfaceMergeEvents,
        parcel_surface_split_events: state.parcelSurfaceSplitEvents,
        parcel_surface_merged_frames: state.parcelSurfaceMergedFrames,
        centroid_x_range_mm: [state.minMeanXMm, state.maxMeanXMm],
        centroid_y_range_mm: [state.minMeanYMm, state.maxMeanYMm],
        centroid_xy_path_mm: state.centroidXyPathMm,
        centroid_azimuth_bins_occupied: bitCount(state.centroidAzimuthMask),
        max_mean_horizontal_speed_mm_per_s: state.maxMeanHorizontalSpeedMmS,
        lateral_physics_steps: state.lateralPhysicsSteps,
        convection_initial_axis_xy: [state.convectionAxisX, state.convectionAxisY],
        convection_handedness: state.convectionHandedness
      },
      observer_clock: {
        physical_duration_s: APPARATUS.durationS,
        playback_duration_s: APPARATUS.playbackDurationS,
        acceleration: frameEnd.timeScale,
        geant4_ticks: APPARATUS.outputTicks,
        emitted_frames: state.lastFrame + 1,
        output_tick_interval_s: APPARATUS.outputTickIntervalS,
        physics_step_s: APPARATUS.physicsStepS
      },
      honest_scope: "Geant4 does not solve phase change or CFD; its probed material base feeds a TRECH-inferred thermofluid response whose coefficients drive every step of a persistent parcel solver",
      representation_override: REPRESENTATION,
      validation
    });
  }
};

globalThis.TRECH_CONFIG = {
  environment: {
    worldSizeMm: 500.0,
    worldMaterial: AIR,
    temperatureK: APPARATUS.ambientTemperatureK,
    pressureAtm: 1.0
  },
  beam: { particle: "geantino", energyMeV: 0.0, direction: [0, 1, 0] },
  run: { nEvents: APPARATUS.outputTicks, seed: 20260716, threads: 1 },
  determinism: { mode: "predictive" },
  precision: PRECISION.config,
  materials: [waxBlendMaterial],
  materialProbe: { enable: true, materials: [CARRIER, WAX_BLEND, AIR, GLASS] },
  optics: {
    enable: true,
    derive: {
      enable: true,
      mode: "microscale_geant4",
      energyMinEv: 1.6,
      energyMaxEv: 3.2,
      nEnergyBins: 16,
      kkIntegrationMinEv: 50.0,
      kkIntegrationMaxEv: 200000.0,
      kkIntegrationBins: 256,
      writeSpectrum: true
    }
  },
  models: [
    { name: "macro_thermofluid_response", scale: "macro",
      path: "data/lava_lamp_cascade/macro_thermofluid_response.json" },
    { name: "nano_material_response", scale: "nano",
      path: "data/lava_lamp_cascade/nano_material_response.json" }
  ],
  system: { enable: true, mode: "transient", frame: "observer", ensemble: "lava_lamp" },
  hooks: { maxStepCallbacks: 1,
           maxEmitsPerCallback: (learnDomains === "off" ? 4 : 6) + validationFrameEmits,
           // The final learner state carries its reservoir rows.
           maxEmitPayloadBytes: learnDomains === "off" ? Math.max(524288, TRECH_CHECKS["lava_lamp"].observePayloadBytes()) : 268435456 },
  viz: TRECH_VIEWS["lava_lamp"]["viz1"](),
  geometry: {
    volumes: [
      geometry.tubeVolume({
        name: "carrier_liquid", material: CARRIER,
        innerRadiusMm: 0.0, outerRadiusMm: APPARATUS.innerRadiusMm,
        lengthMm: APPARATUS.liquidHeightMm,
        positionMm: [0, APPARATUS.liquidHeightMm / 2.0, 0], rotationDeg: [90, 0, 0],
        tags: TRECH_VIEWS["lava_lamp"]["tags2"]()
      }),
      geometry.tubeVolume({
        name: "glass_envelope", material: GLASS,
        innerRadiusMm: APPARATUS.innerRadiusMm,
        outerRadiusMm: APPARATUS.innerRadiusMm + 3.0,
        lengthMm: APPARATUS.glassHeightMm,
        positionMm: [0, APPARATUS.glassHeightMm / 2.0, 0], rotationDeg: [90, 0, 0],
        tags: TRECH_VIEWS["lava_lamp"]["tags3"]()
      }),
      geometry.tubeVolume({
        name: "lamp_base", material: GLASS,
        innerRadiusMm: 29.0, outerRadiusMm: 41.0, lengthMm: 34.0,
        positionMm: [0, -17.0, 0], rotationDeg: [90, 0, 0],
        tags: TRECH_VIEWS["lava_lamp"]["tags4"]()
      }),
      geometry.tubeVolume({
        name: "heater_light", material: GLASS,
        innerRadiusMm: 0.0, outerRadiusMm: 29.0, lengthMm: 34.0,
        positionMm: [0, -17.0, 0], rotationDeg: [90, 0, 0],
        tags: TRECH_VIEWS["lava_lamp"]["tags5"]()
      }),
      geometry.tubeVolume({
        name: "lamp_cap", material: GLASS,
        innerRadiusMm: 0.0, outerRadiusMm: 37.0, lengthMm: 26.0,
        positionMm: [0, APPARATUS.glassHeightMm + 13.0, 0], rotationDeg: [90, 0, 0],
        tags: TRECH_VIEWS["lava_lamp"]["tags6"]()
      }),
      geometry.boxVolume({
        name: "wax_material_probe", material: WAX_BLEND,
        sizeMm: [4, 4, 4], positionMm: [120, 0, 0], tags: TRECH_VIEWS["lava_lamp"]["tags7"]()
      })
    ]
  }
};
