// The engine side of an inference job (`trech-ml infer`, TRECH_ML.defineInference).
//
// Reads one prepared job file and applies the job's models in the engine, so the predictions come
// from the engine's own inference code, and the run's provenance names every model file it loaded:
//   rows          each row's inputs through `ctx.cascade`;
//   trajectories  a state advanced step by step by its own predictions, `ctx.interact` for models
//                 that act on pairs of elements and `ctx.evolve` for models that act on one;
//   groups        a set of elements lifted level by level to one answer, `ctx.lift`.
// No particle is transported: the job's values are the only seed, and nothing here states a
// physical law or chooses between models. The step models are declared by role, so where several
// predict the same quantity the engine routes each element by what they were trained on. Reference
// values stay out of this run; `trech-ml infer` grades the predictions afterwards.
const jobFile = TRECH_VALUE.string("job", {
  default: "", label: "Inference job file", group: "Inference",
  description: "Path of the job.json that trech-ml infer prepared."
});
const job = jobFile ? TRECH_READ_JSON(jobFile) : {schema: "trech_ml_inference_job_v2", kind: "rows", models: [], rows: []};
if (job.schema !== "trech_ml_inference_job_v2") throw new Error("not an inference job file: " + jobFile);

const ROLES = {elements: "inference_job_elements", pairs: "inference_job_pairs"};
// One record per row, plus one per recorded step of a trajectory. A record holds at most every
// field of every element; 32 bytes a number leaves room for any double.
const records = job.rows.reduce((n, row) => n + 1 + (row.record ? row.record.length : 0), 1);
const largest = job.rows.reduce((n, row) => Math.max(n, (row.elements || 0) * Object.keys(row.state || {}).length * 32), 0);

globalThis.TRECH_CONFIG = {
  environment: {worldSizeMm: 10.0, worldMaterial: "G4_Galactic"},
  beam: {particle: "geantino", energyMeV: 1.0, direction: [0, 0, 1]},
  run: {nEvents: 1, seed: 1, threads: 1},
  determinism: {mode: "predictive"},
  models: job.models.map((m) => Object.assign({name: m.name, scale: m.scale, path: m.path},
    job.kind === "trajectories" ? {operator_role: ROLES[m.on]} : {})),
  hooks: {registered: ["onRunStart"], maxEmitsPerCallback: records, maxEmitPayloadBytes: Math.max(262144, largest + 65536)}
};

const spread = (value, n) => Float64Array.from(Array.isArray(value) ? value : new Array(n).fill(value));

function runRow(ctx, inputs, index) {
  const facts = ctx.cascade(inputs, job.models.map((m) => m.name));
  const report = facts && facts.__cascade;
  const values = {}, missing = {}, outside = [];
  (report ? report.trace || [] : []).forEach((stage) => {
    if (!stage.ran) missing[stage.model] = stage.missingInputs;
    else if (!stage.inDomain) outside.push(stage.model);
    (stage.outputs || []).forEach((key) => { values[key] = facts[key]; });
  });
  ctx.emit("inference_row", {row: index, values: values, extrapolating: outside, not_run: missing});
}

function runTrajectory(ctx, t, index) {
  const n = t.elements, names = Object.keys(t.state);
  const calls = ["pairs", "elements"].filter((on) => job.models.some((m) => m.on === on));
  const state = {}, aux = {}, shared = {};
  names.forEach((f) => { state[f] = spread(t.state[f], n); });
  // A held or driven value belongs to each element; one that all share is also a fact of the step.
  const hold = (key, value) => {
    aux[key] = spread(value, n);
    if (!Array.isArray(value)) shared[key] = value;
    else delete shared[key];
  };
  Object.keys(t.inputs).forEach((key) => hold(key, t.inputs[key]));
  const field = (f, keys) => {
    const out = {name: f};
    keys.forEach((k) => { if ((job.fields[f] || {})[k] !== undefined) out[k] = job.fields[f][k]; });
    return out;
  };
  const spec = {
    pairs: {fields: names.map((f) => field(f, ["min", "max", "symmetry", "capacity", "bounds"])),
      links: {a: t.links.map((p) => p[0]), b: t.links.map((p) => p[1])}, operator_role: ROLES.pairs},
    elements: {fields: names.map((f) => field(f, ["min", "max"])), operator_role: ROLES.elements}
  };
  const recorded = new Set(t.record);
  // Per model: the first step it was used outside its training range, on how many steps, the most
  // elements or pairs at once, and how far out.
  const leftRange = {};
  // Elements or pairs no model of the job covers: the engine leaves them unchanged by that step.
  const uncovered = {steps: 0, first: null, most: 0};
  let step = 0, inferences = 0, missing = null, stopped = null;
  while (step < t.steps && !missing && !stopped) {
    Object.keys(t.drives).forEach((key) => hold(key, t.drives[key][step]));
    for (const on of calls) {
      const call = Object.assign({dt: t.dt, state: state, aux: aux, context: shared}, spec[on]);
      const report = on === "pairs" ? ctx.interact(call) : ctx.evolve(call);
      const trace = (report && report.trace) || [];
      const lacking = {};
      trace.forEach((s) => { if ((s.missingInputs || []).length) lacking[s.model] = s.missingInputs; });
      if (!report || !report.ran || Object.keys(lacking).length) {
        if (!Object.keys(lacking).length) {
          const why = report && report.selection ? report.selection.status : report ? report.blockedReason : "no report";
          job.models.forEach((m) => { if (m.on === on) lacking[m.name] = ["(not selected: " + why + ")"]; });
        }
        missing = lacking;
        break;
      }
      inferences += report.inferenceCount || 0;
      trace.forEach((s) => {
        const out = (on === "pairs" ? s.pairsOutOfDomain : s.elementsOutOfDomain) || 0;
        if (!out) return;
        const seen = leftRange[s.model] || (leftRange[s.model] = {first_step: step + 1, steps: 0, most_at_once: 0, max_extrapolation: 0});
        seen.steps += 1;
        seen.most_at_once = Math.max(seen.most_at_once, out);
        // An infinite distance (a non-finite input) has no JSON number: null.
        if (seen.max_extrapolation !== null)
          seen.max_extrapolation = Number.isFinite(s.maxExtrapolation) ? Math.max(seen.max_extrapolation, s.maxExtrapolation) : null;
      });
      const left = ((report.routing || {}).sets || []).reduce((most, set) => Math.max(most, set.elementsUncovered || 0), 0);
      if (left) {
        uncovered.steps += 1;
        uncovered.most = Math.max(uncovered.most, left);
        if (uncovered.first === null) uncovered.first = step + 1;
      }
    }
    if (missing) break;
    step += 1;
    for (const f of names) {
      const bad = state[f].findIndex((v) => !Number.isFinite(v));
      if (bad >= 0) { stopped = {step: step, field: f, element: bad, reason: "not a finite number"}; break; }
    }
    if (!stopped && recorded.has(step)) {
      const values = {};
      names.forEach((f) => { values[f] = Array.from(state[f]); });
      ctx.emit("inference_point", {row: index, step: step, state: values, extrapolating: Object.keys(leftRange), uncovered: uncovered.first !== null});
    }
  }
  ctx.emit("inference_row", {row: index, steps_done: stopped ? step - 1 : step, inferences: inferences, extrapolating: Object.keys(leftRange),
    left_range: leftRange, uncovered: uncovered.steps ? {steps: uncovered.steps, first_step: uncovered.first, most_at_once: uncovered.most} : null,
    not_run: missing || {}, stopped: stopped});
}

function runGroup(ctx, g, index) {
  const spec = {features: g.features, context: g.context,
    levels: job.models.map((m) => Object.assign({model: m.name}, g.members[m.name] ? {groups: g.members[m.name]} : {}))};
  if (g.positions) spec.positions = g.positions;
  if (g.weight) spec.weight = g.weight;
  const report = ctx.lift(spec);
  const levels = (report && report.levels) || [];
  const last = levels[levels.length - 1];
  const missing = {}, outside = [], blocked = [];
  levels.forEach((level) => {
    const lacking = (level.missingMemberFeatures || []).concat(level.missingContext || []);
    if (!level.ran) missing[level.model] = lacking.length ? lacking : ["(" + (level.skipReason || "not run") + ")"];
    if (level.localOutOfDomain) outside.push(level.model);
    if (level.overflow) blocked.push({model: level.model, groups_over_capacity: level.overflow, capacity: level.capacity, most_members: level.maxMembers});
  });
  // The answer is the last level's one valid group; a level's learned channels are no quantities.
  const values = {};
  const top = report && report.top;
  if (top) Object.keys(last.features).forEach((key) => { if ((last.latentOutputs || []).indexOf(key) < 0) values[key] = last.features[key][0]; });
  else if (last && last.ran && !blocked.length) missing[last.model] = ["(" + last.groups + " groups at the last level, not one)"];
  ctx.emit("inference_row", {row: index, values: values, extrapolating: outside, not_run: missing, blocked: blocked,
    groups: levels.map((level) => level.groups)});
}

globalThis.TRECH_HOOKS = {
  onRunStart(ctx) {
    const run = {rows: runRow, trajectories: runTrajectory, groups: runGroup}[job.kind];
    job.rows.forEach((row, index) => run(ctx, row, index));
  }
};
