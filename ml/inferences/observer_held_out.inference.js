// The committed particle observer, applied to conditions it was not trained on, against Geant4.
//
//   node tools/ml/bin/trech-ml.cjs infer ml/inferences/observer_held_out.inference.js
//
// The rows are the 32 held-out Geant4 measurements of data/particle_observer/rival_evidence.json
// (two materials, four photon energies, four thicknesses, 60,000 photons each). A row's `labels`
// only grade the prediction; the model never sees them. The errors were 0.0074 and 0.0068 on
// 2026-12-23. The limits are nearly three times that, so they catch a broken model or engine, not a
// small drift.
const evidence = TRECH_READ_JSON("../../data/particle_observer/rival_evidence.json");
TRECH_ML.defineInference({
  name: "observer_held_out",
  description: "Particle observer on held-out materials, energies and thicknesses",
  models: [{ name: "particle_observer", scale: "meso", path: "data/particle_observer/observer_response.json" }],
  rows: evidence.rows.filter((row) => row.split === "held_out")
    .map((row) => ({ id: row.id, inputs: row.inputs, reference: row.labels })),
  maxRmse: { uncollided_fraction: 0.02, deposited_energy_fraction: 0.02 }
});
