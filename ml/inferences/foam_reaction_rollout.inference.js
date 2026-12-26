// The learned foam reaction operator, stepped through a whole rise, against the law it learned from.
//
//   node tools/ml/bin/trech-ml.cjs infer ml/inferences/foam_reaction_rollout.inference.js
//
// Nine isolated parcels (three reactivities, three exposures to the room) react for three minutes
// at two starting temperatures the operator was not trained on. Its one-step error is small; here
// every step starts from the operator's own last answer, 4,500 times.
// The reference is the reduced foaming law authored in polyurethane_foam.js, run by
// tools/ml/evidence/build_rollout_evidence.cjs. It is the operator's teacher, not measured foam, so
// this grades how well the operator repeats its teacher and says nothing about real foam.
// Measured 2026-12-26, rms over the rise: temperature 0.9 K, gel conversion 0.010, blowing 0.014,
// rigidity 0.052 (single parcels up to 0.29 off, against 0.007 rms in one step). The limits are
// about twice that, so they catch a broken model or engine, not a small drift.
const evidence = TRECH_READ_JSON("../../data/polyurethane_cascade/rollout_evidence.json");
TRECH_ML.defineInference({
  name: "foam_reaction_rollout",
  description: "Foam reaction operator over a whole rise, against its teacher law",
  models: [{ name: "foam_reaction", scale: "meso", path: "data/polyurethane_cascade/meso_reaction_operator.json" }],
  // The bounds the scenario itself declares for these fields.
  fields: Object.fromEntries(evidence.runs[0].fields.map((f) => [f.name, f.max === undefined ? { min: f.min } : { min: f.min, max: f.max }])),
  trajectories: evidence.runs.map((run) => ({
    id: run.context.initial_temperature_k + "K",
    state: run.points[0].state,
    inputs: Object.assign({}, run.inputs, run.context),
    dt: run.dt, steps: run.steps,
    reference: Object.fromEntries(Object.keys(run.points[0].state).map((field) =>
      [field, run.points.slice(1).map((point) => [point.step, point.state[field]])]))
  })),
  maxRmse: { gel: 0.02, blow: 0.03, temperature_k: 2, dissolved_co2: 0.15, trapped_gas: 0.5, local_expansion: 2, rigidity: 0.1, inverse_relative_viscosity: 0.03 }
});
