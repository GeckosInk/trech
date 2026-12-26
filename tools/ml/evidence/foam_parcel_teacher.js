// The polyurethane foam's reference reaction law on isolated parcels (evidence for the job
// ml/inferences/foam_reaction_rollout.inference.js, built by build_rollout_evidence.cjs).
//
// Includes the scenario and calls its own `stepChemistryReference`, so no formula is copied here.
// In the scenario, parcels also trade heat through their bonds after every step; the learned
// reaction operator has no part in that, so this run switches it off (`diffuseAlongBonds` does
// nothing) and each parcel stands alone. The law is an authored reduced one, not measured foam.
TRECH_INCLUDE("../../../examples/scenarios/polyurethane_foam/polyurethane_foam.js");
const scenarioStart = globalThis.TRECH_HOOKS.onRunStart;
const parcelReactivity = [0.8, 1.0, 1.25], parcelExposure = [0.0, 0.5, 1.0];
const recordEveryS = 10.0;

globalThis.TRECH_HOOKS = {
  onRunStart(ctx) {
    scenarioStart(ctx);  // for the coefficients its cascade infers and the operator's context
    const foam = ctx.state.puFoam;
    const parcels = [];
    parcelReactivity.forEach((r) => parcelExposure.forEach((e) => parcels.push([r, e])));
    const n = parcels.length, zeros = () => new Float64Array(n);
    const s = Object.assign({}, foam, {
      foam: {n: n, exposure: Float64Array.from(parcels.map((p) => p[1])), growthRatePerS: zeros(), relaxRatePerS: zeros(),
        dragPerS: zeros(), strengthScale: zeros(), diffuseAlongBonds() {}},
      reactivity: Float64Array.from(parcels.map((p) => p[0])),
      temperatureK: zeros().fill(APPARATUS.initialTemperatureK), gel: zeros(), blow: zeros(), dissolvedCo2: zeros(), trappedGas: zeros(),
      localExpansion: zeros().fill(1.0), rigidity: zeros(), inverseRelativeViscosity: zeros().fill(1.0), escapedGas: 0, trappedGasTotal: 0
    });
    const dt = APPARATUS.physicsStepS, every = Math.round(recordEveryS / dt), steps = Math.round(APPARATUS.durationS / dt);
    const snapshot = (step) => ({step: step, state: {gel: Array.from(s.gel), blow: Array.from(s.blow), temperature_k: Array.from(s.temperatureK),
      dissolved_co2: Array.from(s.dissolvedCo2), trapped_gas: Array.from(s.trappedGas), local_expansion: Array.from(s.localExpansion),
      rigidity: Array.from(s.rigidity), inverse_relative_viscosity: Array.from(s.inverseRelativeViscosity)}});
    const points = [snapshot(0)];
    for (let step = 1; step <= steps; step += 1) {
      stepChemistryReference(s, dt, null);
      if (step % every === 0) points.push(snapshot(step));
    }
    ctx.emit("foam_parcel_teacher", {dt: dt, steps: steps, context: foam.operatorContext, fields: OPERATOR_FIELDS,
      inputs: {reactivity: parcels.map((p) => p[0]), exposure: parcels.map((p) => p[1])}, points: points});
  }
};
