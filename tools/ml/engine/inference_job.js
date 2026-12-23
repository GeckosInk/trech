// The engine side of an inference job (`trech-ml infer`, TRECH_ML.defineInference).
//
// Reads one prepared job file and passes each row's inputs through the job's models with
// `ctx.cascade`, so the predictions come from the engine's own inference code, and the run's
// provenance names every model file it loaded. No particle is transported: a row's inputs are the
// only seed, and nothing here states a physical law. A row's reference values stay out of this
// run; `trech-ml infer` grades the predictions afterwards.
const jobFile = TRECH_VALUE.string("job", {
  default: "", label: "Inference job file", group: "Inference",
  description: "Path of the job.json that trech-ml infer prepared."
});
const job = jobFile ? TRECH_READ_JSON(jobFile) : {schema: "trech_ml_inference_job_v1", models: [], rows: []};
if (job.schema !== "trech_ml_inference_job_v1") throw new Error("not an inference job file: " + jobFile);

globalThis.TRECH_CONFIG = {
  environment: {worldSizeMm: 10.0, worldMaterial: "G4_Galactic"},
  beam: {particle: "geantino", energyMeV: 1.0, direction: [0, 0, 1]},
  run: {nEvents: 1, seed: 1, threads: 1},
  determinism: {mode: "predictive"},
  models: job.models,
  hooks: {registered: ["onRunStart"], maxEmitsPerCallback: job.rows.length + 1, maxEmitPayloadBytes: 262144}
};

globalThis.TRECH_HOOKS = {
  onRunStart(ctx) {
    const names = job.models.map(function (m) { return m.name; });
    job.rows.forEach(function (inputs, index) {
      const facts = ctx.cascade(inputs, names);
      const report = facts && facts.__cascade;
      const values = {};
      if (report) (report.trace || []).forEach(function (stage) {
        (stage.outputs || []).forEach(function (key) { values[key] = facts[key]; });
      });
      ctx.emit("inference_row", {row: index, values: values, cascade: report || null});
    });
  }
};
