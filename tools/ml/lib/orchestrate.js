'use strict';
// Train definitions and run structure searches through the existing Python trainers
// (tools/torch/trech_torch/train_surrogate.py and evolve_structure.py), registering every
// produced checkpoint in the ModelStore. This module never fits a model itself.
//
// Honesty rules enforced here:
// - search candidates are scored on SELECTION runs (training.validationRuns) only;
// - when training.testRuns exist, the winner is re-trained with the test runs as its carried
//   holdout, so the deployed model reports untouched-test accuracy (and the report says whether
//   the re-trained weights are byte-identical to the selected candidate);
// - without test runs the winner's carried holdout is labelled `selection` (optimistic);
// - with `repeats` > 1 every candidate is trained under that many seeds and ranked on the mean
//   selection loss; the report states whether the winner is distinguishable from the runner-up
//   (selection noise) instead of presenting a single-seed ordering as settled;
// - with `runFolds` K >= 2 the pooled runs + validationRuns are dealt into K whole-run folds and
//   every candidate is scored on each held-out fold, so the spread includes run-to-run sampling
//   noise; candidates are compared PAIRED across the same folds;
// - `calibrationRuns` set the carried error bar only (never trained on, never tested on).
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { callBounded, evaluate } = require('./load');
const { StoreError } = require('./store');

function repoRoot() {
  return path.resolve(__dirname, '../../..');
}

function pythonCommand(options = {}) {
  const raw = options.python || process.env.TRECH_ML_PYTHON || process.env.TRECH_PYTHON || 'python3';
  if (Array.isArray(raw)) return raw.slice();
  const text = String(raw).trim();
  if (text.startsWith('[')) return JSON.parse(text);
  return [text];
}

// The engine a harvest runs: --trech (a command or a JSON array), $TRECH_BIN, the newest of the
// repository's Release and dev builds, else `trech` on $PATH.
function trechCommand(options = {}, root = repoRoot()) {
  const raw = options.trech || process.env.TRECH_BIN;
  if (raw) {
    if (Array.isArray(raw)) return raw.slice();
    const text = String(raw).trim();
    return text.startsWith('[') ? JSON.parse(text) : [text];
  }
  const builds = ['rel', 'dev'].map((b) => path.join(root, 'build', b, 'trech')).filter((p) => fs.existsSync(p))
    .sort((a, b) => fs.statSync(b).mtimeMs - fs.statSync(a).mtimeMs);
  return [builds[0] || 'trech'];
}

// The `trech run` arguments of one harvest run.
function harvestArgs(harvest, run, { scenario, output }) {
  const args = ['run', scenario, '--output', output, '--seed', String(run.seed)];
  for (const key of Object.keys(run.params).sort()) args.push('--param', key + '=' + JSON.stringify(run.params[key]));
  if (harvest.events !== null && harvest.events !== undefined) args.push('--events', String(harvest.events));
  if (harvest.refinement !== null && harvest.refinement !== undefined) args.push('--refinement', String(harvest.refinement));
  return args;
}

const HARVEST_RUN_FILE = 'harvest_run.json';
const HARVEST_MANIFEST_FILE = 'harvest_manifest.json';
// The scenario `trech-ml infer` runs, and the files an inference job leaves.
const INFERENCE_DRIVER = path.resolve(__dirname, '..', 'engine', 'inference_job.js');
const INFERENCE_RUN_FILE = 'inference_run.json';
const INFERENCE_REPORT_FILE = 'inference.json';

// What a finished inference run answered, in row order, from its hook emits: each row's record, and
// for a trajectory its recorded steps as `points`.
function inferenceRows(runDir, count) {
  const rows = new Array(count).fill(null), points = Array.from({ length: count }, () => []);
  for (const line of fs.readFileSync(path.join(runDir, 'trech_hook_emits.jsonl'), 'utf8').split('\n')) {
    if (!line.trim()) continue;
    const { tag, payload } = JSON.parse(line);
    if (!payload || !Number.isInteger(payload.row)) continue;
    if (tag === 'inference_row') rows[payload.row] = payload;
    else if (tag === 'inference_point') points[payload.row].push(payload);
  }
  const lost = rows.findIndex((r) => !r);
  if (lost >= 0) throw new Error('the engine returned no result for row ' + lost + ' of ' + count);
  return rows.map((r, i) => Object.assign(r, { points: points[i] }));
}

// Every reference value of a job beside what the models predicted for it (undefined when they did
// not). `outside` says a model had left its training range (or no model covered an element): on
// this row, or in this trajectory at this step or before it, because a state that went through a
// guess is a guess from there on.
function inferenceSamples(rows) {
  const samples = [];
  for (const row of rows) for (const [key, reference] of Object.entries(row.reference || {})) {
    if (!row.points) { samples.push({ key, reference, predicted: row.predicted[key], outside: row.extrapolating.length > 0 }); continue; }
    for (const [step, values] of reference) {
      const point = row.points.find((p) => p.step === step);
      for (let e = 0; e < row.elements; ++e) {
        const value = Array.isArray(values) ? values[e] : values;
        if (value === null) continue;
        samples.push({ key, reference: value, predicted: point && point.state[key][e], step, time: step * row.dt,
          outside: !!(point && (point.extrapolating.length || point.uncovered)) });
      }
    }
  }
  return samples;
}

// Predictions against the job's reference values, per output. Rows the models extrapolated on are
// graded too, and also counted apart, because an in-domain error says nothing about them. For
// trajectories the error is also given by time, which shows whether it grows as the steps add up.
function gradeInference(samples, maxRmse) {
  const grades = {}, byTime = {};
  for (const s of samples) {
    const g = grades[s.key] = grades[s.key] || { references: 0, graded: 0, errors: [], outside: [] };
    g.references += 1;
    if (s.predicted === undefined) continue;
    g.graded += 1;
    const error = s.predicted - s.reference;
    (s.outside ? g.outside : g.errors).push(error);
    if (s.time === undefined) continue;
    const times = byTime[s.key] = byTime[s.key] || new Map();
    if (!times.has(s.time)) times.set(s.time, []);
    times.get(s.time).push(error);
  }
  const rmse = (list) => list.length ? Math.sqrt(list.reduce((sum, e) => sum + e * e, 0) / list.length) : null;
  for (const [key, g] of Object.entries(grades)) {
    const all = g.errors.concat(g.outside);
    const limit = maxRmse[key] === undefined ? null : maxRmse[key];
    const value = rmse(all);
    grades[key] = Object.assign({ references: g.references, graded: g.graded, rmse: value,
      mean_error: all.length ? all.reduce((sum, e) => sum + e, 0) / all.length : null,
      max_abs_error: all.length ? all.reduce((most, e) => Math.max(most, Math.abs(e)), 0) : null,
      in_domain: { rows: g.errors.length, rmse: rmse(g.errors) }, extrapolating: { rows: g.outside.length, rmse: rmse(g.outside) },
      max_rmse: limit,
      // A reference the models could not predict fails a limit: it must not be met by leaving rows out.
      status: limit === null ? 'ungated' : g.graded === g.references && value <= limit ? 'pass' : 'fail' },
      byTime[key] ? { by_time: [...byTime[key]].sort((a, b) => a[0] - b[0]).map(([time, errors]) => ({ time, values: errors.length, rmse: rmse(errors) })) } : {});
  }
  return grades;
}

function readJson(file) {
  try { return JSON.parse(fs.readFileSync(file, 'utf8')); } catch (_) { return null; }
}

function sha256File(file) {
  return 'sha256:' + require('node:crypto').createHash('sha256').update(fs.readFileSync(file)).digest('hex');
}

// The JavaScript a run evaluated, from its provenance (`scenario_sources`, written by `trech run`
// since 2026-12-16): entry, sources and TRECH_READ_JSON data as {path, sha256}, paths relative to
// the scenario's directory. The run_end record wins (hooks may read data after run_start); null
// for provenance from an older engine, a lab, or a run that wrote none.
function provenanceSources(runDir) {
  let text;
  try { text = fs.readFileSync(path.join(runDir, 'trech_provenance.jsonl'), 'utf8'); } catch (_) { return null; }
  let found = null;
  for (const line of text.split('\n')) {
    if (!line.trim()) continue;
    try {
      const record = JSON.parse(line);
      const s = record.scenario_sources;
      if (s && Array.isArray(s.sources)) found = s;
    } catch (_) { /* unreadable line */ }
  }
  return found;
}

// SHA-256 (hex) of a file, cached by path, size and modification time: an engine binary is
// hashed once per process, not once per run.
const fileDigests = new Map();
function cachedSha(file) {
  const st = fs.statSync(file);
  const known = fileDigests.get(file);
  if (known && known.size === st.size && known.mtimeMs === st.mtimeMs) return known.sha;
  const sha = sha256File(file).replace(/^sha256:/, '');
  fileDigests.set(file, { size: st.size, mtimeMs: st.mtimeMs, sha });
  return sha;
}

// The engine a harvest runs: every part of the `trech` command that is a file (the native
// binary, or an interpreter and its script), with its SHA-256. A bare command found on PATH is
// not a file here and is left out; null when no part is. Libraries the binary loads (Geant4) and
// Geant4 data sets are not covered.
function engineIdentity(command, root) {
  const files = [];
  for (const part of command) {
    const file = path.resolve(root, String(part));
    let st;
    try { st = fs.statSync(file); } catch (_) { continue; }
    if (!st.isFile()) continue;
    files.push({ path: String(part), sha256: cachedSha(file) });
  }
  return files.length ? { files } : null;
}

// The environment variables that change what `trech` computes: the learners' compute budget, the
// offline field surrogates it registers (each file by its bytes) and the default JavaScript engine.
// Only the set ones are listed. The PubChem cache directory is not here: its records are checked.
const RESULT_ENVIRONMENT = ['TRECH_COMPUTE_BUDGET', 'TRECH_FIELD_MODELS', 'TRECH_JS_ENGINE'];
function engineEnvironment(root, env = process.env) {
  const out = {};
  for (const name of RESULT_ENVIRONMENT) {
    if (!env[name]) continue;
    out[name] = env[name];
    if (name !== 'TRECH_FIELD_MODELS') continue;
    const files = [];
    for (const item of env[name].split(path.delimiter).filter(Boolean)) {
      const full = path.resolve(root, item);
      let st;
      try { st = fs.statSync(full); } catch (_) { continue; }
      // In a directory the engine takes *.json and *.pt (a .pt with its .io.json sidecar).
      const found = st.isDirectory() ? fs.readdirSync(full).sort().filter((f) => /\.(json|pt)$/.test(f) && !f.endsWith('.manifest.json'))
        .map((f) => path.join(full, f)) : [full];
      for (const file of found) if (fs.statSync(file).isFile()) files.push(path.relative(root, file) + ' ' + cachedSha(file));
    }
    out[name] = { value: env[name], files };
  }
  return out;
}

// The inputs a run reached outside its scenario sources, from its provenance (the run_end record
// wins): every loaded model (`model_artifacts`: declared path, SHA-256 of the file, and of a
// TorchScript module's `.io.json` sidecar) and every PubChem cache record (`pubchem_inputs`:
// file name and SHA-256 of its bytes). null when the provenance names neither.
function provenanceInputs(runDir) {
  let text;
  try { text = fs.readFileSync(path.join(runDir, 'trech_provenance.jsonl'), 'utf8'); } catch (_) { return null; }
  let models = null;
  let pubchem = null;
  for (const line of text.split('\n')) {
    if (!line.trim()) continue;
    try {
      const record = JSON.parse(line);
      if (record.model_artifacts && Array.isArray(record.model_artifacts.models)) {
        models = record.model_artifacts.models.filter((m) => m && m.loaded && m.sha256 && m.path)
          .map((m) => Object.assign({ name: m.name, path: m.path, sha256: m.sha256 },
            m.io_sidecar_sha256 ? { io_sidecar_sha256: m.io_sidecar_sha256 } : {}));
      }
      if (record.pubchem_inputs && record.pubchem_inputs.records) {
        pubchem = Object.entries(record.pubchem_inputs.records).filter(([, r]) => r && r.file && r.sha256)
          .map(([name, r]) => ({ name, file: r.file, sha256: r.sha256 }));
      }
    } catch (_) { /* unreadable line */ }
  }
  if (!models && !pubchem) return null;
  return { models: models || [], pubchem: pubchem || [] };
}

// The configuration identity a run's provenance records (first record's `config_hash`, or a hash
// of its `config_json` for older/synthetic provenance), mirroring validate_model._provenance_hash.
// null when the run has no readable provenance.
function provenanceConfigHash(runDir) {
  let text;
  try { text = fs.readFileSync(path.join(runDir, 'trech_provenance.jsonl'), 'utf8'); } catch (_) { return null; }
  for (const line of text.split('\n')) {
    if (!line.trim()) continue;
    try {
      const record = JSON.parse(line);
      // A run that failed before Geant4 produced no data; it identifies nothing.
      if (record.phase === 'run_failed') continue;
      if (record.config_hash) return String(record.config_hash);
      if (typeof record.config_json === 'string' && record.config_json) {
        return 'sha256:' + require('node:crypto').createHash('sha256').update(record.config_json).digest('hex').slice(0, 16);
      }
    } catch (_) { /* unreadable line: no identity */ }
    return null;
  }
  return null;
}

function expandRuns(list, root) {
  const out = [];
  for (const item of list) {
    const full = path.isAbsolute(item) ? item : path.join(root, item);
    if (/[*?[]/.test(item) && typeof fs.globSync === 'function') {
      const hits = fs.globSync(full).sort();
      if (!hits.length) throw new Error('no run directories match ' + item);
      out.push(...hits);
    } else {
      out.push(full);
    }
  }
  return out;
}

function trainerArgs(definition, { root, outJson, outPt, manifest, holdoutRuns, seed = null, calibrate = true }) {
  const t = definition.training;
  if (!t.runs.length) throw new Error('definition ' + definition.name + ' has no training.runs');
  const args = ['-m', 'trech_torch.train_surrogate', '--runs', ...expandRuns(t.runs, root)];
  if (holdoutRuns && holdoutRuns.length) args.push('--validation-runs', ...expandRuns(holdoutRuns, root));
  args.push('--source', t.source);
  if (t.tag) args.push('--tag', t.tag);
  if (t.expand) args.push('--expand', t.expand);
  args.push('--inputs', definition.inputs.join(','), '--outputs', definition.outputs.join(','));
  const logOut = definition.outputs.filter((_, i) => definition.links[i] === 'exp');
  const logitOut = definition.outputs.filter((_, i) => definition.links[i] === 'sigmoid');
  if (logOut.length) args.push('--log-outputs', logOut.join(','));
  if (logitOut.length) args.push('--logit-outputs', logitOut.join(','));
  const s = definition.structure;
  if (s.family === 'deepsets' || s.family === 'mpnn') {
    args.push('--network', s.family, '--set-elements', String(s.elements), '--set-context', String(s.context),
      '--pool', s.pool, '--phi-widths', s.phi.join(','), '--rho-widths', s.rho.join(','), '--activation', s.activation);
    if (s.mask !== null) args.push('--mask-feature', String(s.mask));
    if (s.family === 'mpnn') {
      args.push('--message-widths', s.message.join(','), '--rounds', String(s.rounds), '--aggregate', s.aggregate);
      if (s.relative.length) args.push('--relative-features', s.relative.join(','));
    }
  } else if (s.family === 'linear') args.push('--linear', '--l2', String(s.l2));
  else if (s.widths) args.push('--widths', s.widths.join(','), '--activations', s.activations.join(','));
  else {
    args.push('--hidden', String(s.width), '--depth', String(s.depth));
    if (s.activation && s.activation !== 'silu') args.push('--activation', s.activation);
  }
  args.push('--epochs', String(t.epochs), '--lr', String(t.lr), '--seed', String(seed === null ? t.seed : seed), '--holdout', String(t.holdout));
  if (t.lrFinalFactor !== 1) args.push('--lr-final-factor', String(t.lrFinalFactor));
  if (calibrate && t.calibrationRuns && t.calibrationRuns.length)
    args.push('--calibration-runs', ...expandRuns(t.calibrationRuns, root), '--interval-coverage', String(t.intervalCoverage));
  if (t.teacher) args.push('--teacher', t.teacher);
  if (t.measured !== null) args.push('--measured', t.measured ? 'true' : 'false');
  if (t.note) args.push('--note', t.note);
  args.push('--out-json', outJson, '--manifest', manifest);
  if (outPt) args.push('--out', outPt);
  return args;
}

function evolvoArgs(search, { root, outJson }) {
  const t = search.training;
  const args = ['-m', 'trech_torch.evolve_structure', '--runs', ...expandRuns(t.runs, root),
    '--validation-runs', ...expandRuns(t.validationRuns, root), '--test-runs', ...expandRuns(t.testRuns, root),
    '--inputs', search.inputs.join(','), '--outputs', search.outputs.join(','), '--source', t.source];
  if (t.tag) args.push('--tag', t.tag);
  args.push('--epochs', String(t.epochs), '--generations', String(search.budget.generations),
    '--population', String(search.budget.population), '--max-depth', String(Math.max(...search.space.depth)),
    '--max-width', String(Math.max(...search.space.width)), '--max-parameters', String(search.budget.maxParameters),
    '--time-budget', String(search.budget.seconds), '--seed', String(search.seed), '--out-json', outJson);
  return args;
}

// A job stopped by its AbortSignal (CLI: SIGINT/SIGTERM; Studio: Stop). The trainer child is
// terminated, staging is removed and nothing the job had not finished is registered or activated.
class JobCancelled extends Error {
  constructor(message = 'job cancelled') {
    super(message);
    this.code = 'cancelled';
  }
}

// Grace period between SIGTERM and SIGKILL for a trainer child that ignores the first.
const KILL_GRACE_MS = 3000;

function runProcess(command, args, { cwd, onLine, signal = null }) {
  return new Promise((resolve) => {
    if (signal && signal.aborted) { resolve({ code: -1, tail: 'cancelled before start', cancelled: true }); return; }
    const env = Object.assign({}, process.env);
    const torchPath = path.join(repoRoot(), 'tools', 'torch');
    env.PYTHONPATH = env.PYTHONPATH ? torchPath + path.delimiter + env.PYTHONPATH : torchPath;
    let child;
    try {
      child = spawn(command[0], command.slice(1).concat(args), { cwd, env, stdio: ['ignore', 'pipe', 'pipe'] });
    } catch (error) {
      resolve({ code: -1, tail: String(error.message) });
      return;
    }
    let tail = '';
    const relay = (stream) => {
      let buffer = '';
      stream.on('data', (chunk) => {
        buffer += chunk.toString('utf8');
        const lines = buffer.split('\n');
        buffer = lines.pop();
        for (const line of lines) { tail = (tail + line + '\n').slice(-4000); if (onLine && line.trim()) onLine(line); }
      });
      stream.on('end', () => { if (buffer.trim()) { tail = (tail + buffer).slice(-4000); if (onLine) onLine(buffer); } });
    };
    relay(child.stdout);
    relay(child.stderr);
    let cancelled = false, killer = null;
    const abort = () => {
      cancelled = true;
      child.kill('SIGTERM');
      killer = setTimeout(() => child.kill('SIGKILL'), KILL_GRACE_MS);
    };
    if (signal) signal.addEventListener('abort', abort, { once: true });
    const done = (result) => {
      if (killer) clearTimeout(killer);
      if (signal) signal.removeEventListener('abort', abort);
      resolve(Object.assign(result, cancelled ? { cancelled: true } : {}));
    };
    child.on('error', (error) => done({ code: -1, tail: tail + String(error.message) }));
    child.on('close', (code) => done({ code, tail }));
  });
}

class Orchestrator {
  constructor(store, options = {}) {
    this.store = store;
    this.root = path.resolve(options.root || repoRoot());
    this.python = pythonCommand(options);
    this.trech = trechCommand(options, this.root);
    this.emit = options.emit || (() => {});
    this.now = options.now || (() => new Date());
    this.signal = options.signal || null;
    // Reuse a finished harvest run even when the engine's files changed since (the manifest
    // marks it `engine_changed`); by default such a run is run again.
    this.reuseAcrossEngine = !!options.reuseAcrossEngine;
    // Harvest runs at once (2026-12-23). 1 runs the grid one after another.
    this.jobs = options.jobs === undefined ? 1 : Number(options.jobs);
    if (!Number.isInteger(this.jobs) || this.jobs < 1 || this.jobs > 256) throw new Error('jobs must be a whole number from 1 to 256');
  }

  // A terminal Ctrl-C reaches the trainer's process group too, so the child may exit before the
  // abort is seen: an aborted signal after the run counts as a cancel, not a trainer failure.
  _wasCancelled(result) {
    return !!result.cancelled || !!(this.signal && this.signal.aborted);
  }

  _checkCancelled() {
    if (this.signal && this.signal.aborted) throw new JobCancelled();
  }

  _run(args, onLine) {
    return runProcess(this.python, args, { cwd: this.root, onLine, signal: this.signal });
  }

  plan(definition, holdoutRuns) {
    const staging = '<staging>';
    return this.python.concat(trainerArgs(definition, { root: this.root, outJson: path.join(staging, 'model.json'),
      outPt: definition.training.torchscript ? path.join(staging, 'model.pt') : null,
      manifest: path.join(staging, 'manifest.json'), holdoutRuns }));
  }

  // Train one definition into staging; returns {files, manifest, staging} or throws.
  async _train(definition, holdoutRuns, label, seed = null, { calibrate = true } = {}) {
    const staging = this.store.stagingDir();
    const outJson = path.join(staging, 'model.json');
    const outPt = definition.training.torchscript ? path.join(staging, 'model.pt') : null;
    const manifestPath = path.join(staging, 'manifest.json');
    const args = trainerArgs(definition, { root: this.root, outJson, outPt, manifest: manifestPath, holdoutRuns, seed, calibrate });
    this.emit({ event: 'stage', stage: 'train', message: label + ': ' + definition.structure_label + ' (' + definition.structure_id + ')' });
    const result = await this._run(args, (line) => this.emit({ event: 'trainer', line }));
    if (this._wasCancelled(result)) {
      fs.rmSync(staging, { recursive: true, force: true });
      throw new JobCancelled('cancelled while training ' + definition.name);
    }
    if (result.code !== 0 || !fs.existsSync(outJson)) {
      fs.rmSync(staging, { recursive: true, force: true });
      throw new Error('trainer failed (exit ' + result.code + ') for ' + definition.name + ' ' + definition.structure_label + ':\n' + result.tail.slice(-1500));
    }
    const manifest = fs.existsSync(manifestPath) ? JSON.parse(fs.readFileSync(manifestPath, 'utf8')) : null;
    const files = [{ format: 'generic_surrogate', source: outJson }];
    if (outPt && fs.existsSync(outPt)) files.push({ format: 'torchscript', source: outPt });
    return { files, manifest, staging };
  }

  _register(definition, trained, { role, holdoutSource, search = null, sourceFile = null }) {
    try {
      return this.store.register({ definition, files: trained.files, role, manifest: trained.manifest,
        metrics: trained.manifest ? trained.manifest.metrics_holdout : null, holdoutSource,
        trainedFrom: trained.manifest ? trained.manifest.training : null, search, sourceFile, move: true });
    } finally {
      fs.rmSync(trained.staging, { recursive: true, force: true });
    }
  }

  // Plain training of a fixed structure. The carried holdout is the test runs when declared,
  // else the validation runs, else the trainer's random row split.
  // With `activate`, a validated checkpoint becomes active only after its validation passes or
  // warns (safe activation): a failed validation leaves the previously active checkpoint in place.
  async train(definition, { role = 'final', activate = false, sourceFile = null, validate = false } = {}) {
    const t = definition.training;
    const holdoutRuns = t.testRuns.length ? t.testRuns : t.validationRuns;
    const holdoutSource = t.testRuns.length ? 'test_runs' : t.validationRuns.length ? 'validation_runs' : 'random_rows';
    this._checkCancelled();
    if (activate) for (const ref of definition.acceptance || []) this._acceptanceJobs(ref, definition.name);
    const trained = await this._train(definition, holdoutRuns, 'train');
    const record = this._register(definition, trained, { role, holdoutSource, sourceFile });
    this.emit({ event: 'registered', checkpoint: record.id, structure_id: record.structure_id, duplicate: !!record.duplicate, metrics: record.metrics });
    if (validate) record.validation = await this.validate(record.id, { definition });
    if (activate) record.activation = await this._activate(record.id, { duplicate: !!record.duplicate, validation: record.validation || null });
    return record;
  }

  // Run the inference jobs a checkpoint must pass on that checkpoint, and record each outcome on it.
  // `refs` ("file.inference.js" or "file.inference.js#job") default to its definition's `acceptance`.
  // A job must use the model by name and set limits: a job without a limit accepts nothing. The
  // job's own report is left alone; this one is written beside it.
  async accept(id, refs = null) {
    const hit = this.store.find(this.store.read(), id);
    if (!hit) throw new Error('no checkpoint ' + id);
    const { name, version } = hit.checkpoint;
    const wanted = refs && refs.length ? refs : hit.checkpoint.acceptance_required || [];
    if (!wanted.length) throw new Error(id + ' has no acceptance jobs: name one, or give the model definition an acceptance list');
    const reportName = 'accept-' + name + '-v' + String(version).padStart(4, '0') + '.json';
    const results = [];
    for (const ref of wanted) {
      const { jobs, file } = this._acceptanceJobs(ref, name);
      const reports = [];
      for (const job of jobs) reports.push(await this.infer(job, { sourceFile: file, candidate: { name, version }, reportName }));
      const outcome = { status: reports.every((r) => r.status === 'pass') ? 'pass' : 'fail', jobs: reports.map((r, i) => ({ name: r.name, status: r.status,
        inference_hash: r.inference_hash, report: path.join(jobs[i].output, reportName),
        failed: Object.keys(r.grades).filter((k) => r.grades[k].status === 'fail') })) };
      this.store.recordAcceptance(id, ref, outcome);
      results.push(Object.assign({ ref }, outcome));
      this.emit({ event: 'accepted', checkpoint: id, ref, status: outcome.status, message: id + ' ' + (outcome.status === 'pass' ? 'passes ' : 'does not pass ') + ref });
    }
    return results;
  }

  // The jobs an acceptance reference names, read now; each must be able to accept model `name`.
  // Training and searches that will activate look first, before the time is spent.
  _acceptanceJobs(ref, name) {
    const [file, jobName] = ref.split('#');
    const absolute = path.resolve(this.root, file);
    if (!fs.existsSync(absolute)) throw new Error('acceptance file ' + file + ' not found');
    const loaded = evaluate(absolute);
    if (!loaded.ok) throw new Error(file + ': ' + loaded.errors.map((e) => e.message).join('; '));
    const jobs = loaded.inferences.filter((j) => !jobName || j.name === jobName);
    if (!jobs.length) throw new Error(ref + ' names no inference job');
    for (const job of jobs) {
      if (!job.models.some((m) => m.model === name)) throw new Error(ref + ': job ' + job.name + ' does not use the model ' + name);
      if (!Object.keys(job.max_rmse).length) throw new Error(ref + ': job ' + job.name + ' sets no maxRmse, so it cannot accept a model');
    }
    return { jobs, file };
  }

  // Activate a checkpoint the user picked. A pass counts only while the job is the one it passed.
  activate(id, { force = false } = {}) {
    const hit = this.store.find(this.store.read(), id);
    for (const ref of !force && hit ? hit.checkpoint.acceptance_required || [] : []) {
      const recorded = (hit.checkpoint.acceptance || {})[ref];
      if (!recorded || recorded.status !== 'pass') continue; // the store refuses it, with the reason
      const now = this._acceptanceJobs(ref, hit.checkpoint.name).jobs.map((j) => j.inference_hash).join();
      if (now !== recorded.jobs.map((j) => j.inference_hash).join())
        throw new StoreError('acceptance', ref + ' changed since ' + id + ' passed it. Run trech-ml accept ' + id + ', or pass --force to activate it anyway');
    }
    return this.store.activate(id, { force });
  }

  // Activate `id` unless its validation or one of its acceptance jobs failed; returns what happened and why.
  async _activate(id, { duplicate = false, validation = null } = {}) {
    let result;
    const hit = this.store.find(this.store.read(), id);
    const required = hit && hit.checkpoint.acceptance_required || [];
    if (duplicate) result = { activated: false, reason: 'identical bytes to an existing checkpoint; activation unchanged' +
      (hit && this.store.acceptanceProblems(hit.checkpoint).length ? '. It has not passed the jobs its definition names: run trech-ml accept ' + id : '') };
    else if (validation && validation.status === 'fail')
      result = { activated: false, reason: 'validation failed (' + validation.failed.join(', ') + '); the active checkpoint is unchanged' };
    else {
      if (required.length) await this.accept(id);
      const problems = this.store.acceptanceProblems(this.store.find(this.store.read(), id).checkpoint);
      if (problems.length) result = { activated: false, reason: problems.join('; ') + '; the active checkpoint is unchanged' };
      else {
        this.store.activate(id);
        const checks = (validation ? ['validation ' + validation.status] : []).concat(required.map((ref) => 'passed ' + ref));
        result = { activated: true, reason: checks.length ? checks.join(', ') : 'not validated (run with --validate to gate activation)' };
      }
    }
    this.emit(Object.assign({ event: 'activation', checkpoint: id, message: id + (result.activated ? ' activated: ' : ' not activated: ') + result.reason }, result));
    return result;
  }

  // Run the independent validator (trech_torch.validate_model) on a stored checkpoint and record
  // its verdict on the checkpoint. Test runs default to the definition's testRuns, else its
  // validationRuns; training runs come from the definition so the linear baseline and the
  // run-leakage check see the same data the trainer saw.
  async validate(ref, { definition = null, testRuns = null, minR2 = null } = {}) {
    const index = this.store.read();
    const hit = this.store.find(index, ref);
    if (!hit) throw new Error('no checkpoint ' + ref);
    const checkpoint = hit.checkpoint;
    const file = (f) => path.join(this.store.dir, f.path);
    const json = checkpoint.files.find((f) => f.format === 'generic_surrogate');
    const pt = checkpoint.files.find((f) => f.format === 'torchscript');
    const t = definition ? definition.training : null;
    const tests = testRuns || (t ? (t.testRuns.length ? t.testRuns : t.validationRuns) : []);
    const args = ['-m', 'trech_torch.validate_model', '--model', file(json)];
    if (pt) args.push('--torchscript', file(pt));
    if (tests.length) {
      args.push('--test-runs', ...expandRuns(tests, this.root));
      if (t && t.runs.length) args.push('--training-runs', ...expandRuns(t.runs, this.root));
      const source = t ? t.source : (checkpoint.trained_from && checkpoint.trained_from.source) || 'scores';
      args.push('--source', source);
      const tag = t ? t.tag : checkpoint.trained_from && checkpoint.trained_from.tag;
      const expand = t ? t.expand : checkpoint.trained_from && checkpoint.trained_from.expand;
      if (tag) args.push('--tag', tag);
      if (expand) args.push('--expand', expand);
    }
    if (minR2 !== null && minR2 !== undefined) args.push('--min-r2', String(minR2));
    const staging = this.store.stagingDir();
    const out = path.join(staging, 'validation.json');
    args.push('--out', out);
    this.emit({ event: 'stage', stage: 'validate', message: 'validate ' + checkpoint.id + (tests.length ? ' on ' + tests.length + ' test run spec(s)' : ' (static checks only)') });
    const result = await this._run(args, (line) => this.emit({ event: 'trainer', line }));
    try {
      if (this._wasCancelled(result)) throw new JobCancelled('cancelled while validating ' + checkpoint.id);
      if (!fs.existsSync(out)) throw new Error('validator failed (exit ' + result.code + ') for ' + checkpoint.id + ':\n' + result.tail.slice(-1500));
      const report = JSON.parse(fs.readFileSync(out, 'utf8'));
      const summary = this.store.recordValidation(checkpoint.id, report);
      this.emit({ event: 'validated', checkpoint: checkpoint.id, status: summary.status, failed: summary.failed, warned: summary.warned });
      return summary;
    } finally {
      fs.rmSync(staging, { recursive: true, force: true });
    }
  }

  // A cancelled search removes the candidate checkpoints it registered, registers no best model,
  // activates nothing and records no report.
  async search(loaded, search, options = {}) {
    if (search.activate) for (const ref of search.acceptance || []) this._acceptanceJobs(ref, search.name);
    const registered = [];
    try {
      return await this._search(loaded, search, Object.assign({ registered }, options));
    } catch (error) {
      if (error instanceof JobCancelled) {
        for (const id of registered) {
          try { this.store.remove(id, { force: true }); } catch (_) { /* already discarded */ }
        }
        this.emit({ event: 'cancelled', stage: 'search', name: search.name, removed_candidates: registered.length,
          message: search.name + ' cancelled; ' + registered.length + ' candidate checkpoint(s) removed' });
      }
      throw error;
    }
  }

  async _search(loaded, search, { sourceFile = null, validate = false, registered = [] } = {}) {
    const started = this.now();
    const repeats = search.repeats || 1;
    const seeds = Array.from({ length: repeats }, (_, k) => search.training.seed + k);
    const report = { schema: 'trech_ml_search_report_v1', name: search.name, strategy: search.strategy, search_hash: search.search_hash,
      objective: search.objective, complexity_penalty: search.complexityPenalty, started_at: started.toISOString(), definition_file: sourceFile,
      selection_runs: search.training.validationRuns, test_runs: search.training.testRuns, repeats, seeds,
      selection_rule: search.selectionRule || 'min_loss', results: [], skipped: [], evaluated: 0 };
    if (search.strategy === 'evolvo') return this._evolvo(loaded, search, report, sourceFile);
    // Whole-run selection folds (absolute run directories), or the one fixed selection split.
    const rel = (p) => path.relative(this.root, p) || '.';
    let folds = null;
    if (search.runFolds) {
      const pool = expandRuns(search.training.runs.concat(search.training.validationRuns), this.root);
      // Runs that replay one configuration (same provenance config_hash, i.e. same events) are
      // dealt as one unit: otherwise a fold would select on a copy of its own training data.
      const groups = {};
      for (const run of pool) { const h = provenanceConfigHash(run); if (h) groups[run] = h; }
      folds = loaded.ml.runFolds(pool, search.runFolds, search.seed, groups);
      report.run_folds = folds.map((f) => ({ fold: f.fold, selection: f.selection.map(rel), training: f.training.map(rel) }));
      report.run_fold_groups = {
        hashed_runs: Object.keys(groups).length, runs: pool.length,
        merged: (folds[0].merged_groups || []).map((g) => g.map(rel)),
        note: Object.keys(groups).length < pool.length
          ? 'some runs carry no provenance config_hash: a replayed configuration among them cannot be detected'
          : 'every run carries a provenance config_hash; runs replaying one configuration share a fold'
      };
    }
    const splits = folds || [{ fold: 0, selection: search.training.validationRuns, training: null }];
    const plan = callBounded(loaded, () => loaded.ml.candidates(search));
    report.skipped = plan.skipped;
    this.emit({ event: 'stage', stage: 'search', message: search.name + ': ' + plan.candidates.length + ' candidate structures (' + plan.skipped.length + ' skipped)' });
    const deadline = search.budget.seconds > 0 ? Date.now() + search.budget.seconds * 1000 : Infinity;
    for (let i = 0; i < plan.candidates.length; ++i) {
      const candidate = plan.candidates[i];
      this._checkCancelled();
      this.emit({ event: 'progress', stage: 'search', done: i, total: plan.candidates.length,
        message: search.name + ': candidate ' + (i + 1) + ' of ' + plan.candidates.length });
      if (Date.now() >= deadline && report.evaluated > 0) {
        report.skipped.push(...plan.candidates.slice(i).map((c) => ({ structure: c.structure_label, reason: 'time budget' })));
        break;
      }
      const row = { structure: candidate.structure, structure_label: candidate.structure_label, structure_id: candidate.structure_id,
        parameter_count: candidate.parameter_count, loss: null, loss_std: null, loss_stderr: null, losses: [], metrics: null,
        metrics_by_seed: [], checkpoint: null, error: null };
      if (folds) Object.assign(row, { fold_losses: [], fold_means: null, seed_std: null });
      try {
        // Seed 0 of fold 0 is the definition's own seed: that checkpoint is kept, so a re-train of
        // the winner with the same seed can still be compared byte-for-byte (without folds).
        // Extra seeds and folds only measure spread.
        for (const split of splits) {
          const trainDef = split.training
            ? Object.assign({}, candidate, { training: Object.assign({}, candidate.training, { runs: split.training }) })
            : candidate;
          const foldLosses = [];
          for (let k = 0; k < seeds.length; ++k) {
            const label = 'candidate ' + (i + 1) + '/' + plan.candidates.length + (folds ? ' fold ' + split.fold : '') +
              (seeds.length > 1 ? ' seed ' + seeds[k] : '');
            const trained = await this._train(trainDef, split.selection, label, seeds[k], { calibrate: false });
            const metrics = trained.manifest ? trained.manifest.metrics_holdout : null;
            const loss = callBounded(loaded, () => loaded.ml.score(search, metrics, candidate));
            row.losses.push(loss);
            foldLosses.push(loss);
            row.metrics_by_seed.push(folds ? { fold: split.fold, seed: seeds[k], metrics, loss } : { seed: seeds[k], metrics, loss });
            if (k === 0 && split.fold === 0) {
              row.metrics = metrics;
              const record = this._register(candidate, trained, { role: 'candidate', holdoutSource: 'selection_runs',
                search: { name: search.name, search_hash: search.search_hash }, sourceFile });
              row.checkpoint = record.id;
              if (!record.duplicate) registered.push(record.id);
            } else {
              fs.rmSync(trained.staging, { recursive: true, force: true });
            }
          }
          if (folds) row.fold_losses.push(foldLosses);
        }
        const stats = folds ? loaded.ml.foldStats(row.fold_losses) : loaded.ml.lossStats(row.losses);
        row.loss = stats.mean;
        row.loss_std = stats.std;
        row.loss_stderr = stats.stderr;
        if (folds) { row.fold_means = stats.fold_means; row.seed_std = stats.seed_std; }
      } catch (error) {
        if (error instanceof JobCancelled) throw error;
        row.error = String(error.message || error);
        row.loss = null;
      }
      report.evaluated += 1;
      report.results.push(row);
      this.emit(Object.assign({ event: 'candidate', index: i + 1, total: plan.candidates.length }, row));
    }
    const ranked = loaded.ml.rank(report.results.filter((r) => r.loss !== null && r.checkpoint));
    report.ranking = ranked.map((r, i) => Object.assign({ rank: i + 1, structure_label: r.structure_label, structure_id: r.structure_id, loss: r.loss,
      loss_stderr: r.loss_stderr, parameter_count: r.parameter_count, checkpoint: r.checkpoint },
      folds ? { fold_means: r.fold_means, seed_std: r.seed_std } : {}));
    const chosen = loaded.ml.select(search, ranked);
    report.selection = {
      rule: chosen.rule,
      noise_measured: chosen.measured,
      noise_source: folds ? 'whole-run folds (' + folds.length + ') x seeds (' + seeds.length + ')' : seeds.length > 1 ? 'seeds only (fixed selection runs)' : 'none',
      paired_comparison: !!chosen.paired,
      distinguishable_from_runner_up: chosen.distinguishable,
      gap_to_runner_up: chosen.gap_to_runner_up,
      noise_band_to_runner_up: chosen.band_to_runner_up,
      tied_with_best: (chosen.tied || []).map((r) => ({ structure_label: r.structure_label, structure_id: r.structure_id, loss: r.loss,
        loss_stderr: r.loss_stderr, parameter_count: r.parameter_count })),
      lowest_mean_loss: chosen.best_mean ? chosen.best_mean.structure_label : null,
      note: !chosen.measured ? 'one seed per candidate on fixed selection runs: selection noise not measured (set repeats >= 2 or runFolds >= 2)'
        : chosen.distinguishable === false ? 'winner and runner-up are within the noise band (' + (chosen.paired ? 'two standard errors of the paired per-fold difference' : 'two combined standard errors') + '): the ordering is not settled by this data'
        : 'winner is separated from the runner-up by more than the noise band' + (folds ? '' : ' (seed noise only: whole-run sampling noise not measured, set runFolds)')
    };
    if (!ranked.length) {
      report.best = null;
      report.finished_at = this.now().toISOString();
      report.report = this.store.recordSearch(report);
      throw Object.assign(new Error('no candidate of ' + search.name + ' produced a rankable selection score'), { report });
    }
    const winner = chosen.winner;
    const winnerDef = plan.candidates.find((c) => c.structure_id === winner.structure_id && c.structure_label === winner.structure_label);
    let best;
    let refitDef = null;
    if (search.training.testRuns.length) {
      // With folds the winner is refit on every rotation run (training + selection pool): the
      // folds chose the structure, the untouched test runs grade the refit.
      const finalDef = folds ? Object.assign({}, winnerDef, { training: Object.assign({}, winnerDef.training,
        { runs: expandRuns(search.training.runs.concat(search.training.validationRuns), this.root) }) }) : winnerDef;
      const trained = await this._train(finalDef, search.training.testRuns, folds ? 'winner refit on all fold runs, test runs held out' : 'winner on test runs');
      if (folds) refitDef = finalDef;
      const candidateModel = this._layers(winner.checkpoint);
      const retrainedModel = JSON.parse(fs.readFileSync(trained.files[0].source, 'utf8'));
      const identical = folds ? null : JSON.stringify(candidateModel) === JSON.stringify(networkOf(retrainedModel));
      best = this._register(winnerDef, trained, { role: 'best', holdoutSource: 'test_runs', sourceFile,
        search: { name: search.name, search_hash: search.search_hash, selection_loss: winner.loss, selection_loss_stderr: winner.loss_stderr,
          selection_rule: chosen.rule, distinguishable: chosen.distinguishable, selected_from: winner.checkpoint, retrain_identical: identical,
          run_folds: folds ? folds.length : 0 } });
      report.retrain_identical = identical;
      if (folds) report.refit = 'winner refit on all ' + finalDef.training.runs.length + ' fold runs; retrain identity not applicable';
    } else {
      const source = this._file(winner.checkpoint);
      best = this.store.register({ definition: winnerDef, files: [{ format: 'generic_surrogate', source }], role: 'best',
        holdoutSource: 'selection_runs', metrics: winner.metrics || null, sourceFile, note: 'no test runs declared: carried accuracy is the selection score (optimistic)',
        search: { name: search.name, search_hash: search.search_hash, selection_loss: winner.loss, selection_loss_stderr: winner.loss_stderr,
          selection_rule: chosen.rule, distinguishable: chosen.distinguishable, selected_from: winner.checkpoint } });
    }
    report.best = { checkpoint: best.id, structure_label: best.structure_label, structure_id: best.structure_id, selection_loss: winner.loss,
      selection_loss_stderr: winner.loss_stderr, holdout_source: best.holdout_source, metrics: best.metrics };
    if (!best.duplicate) registered.push(best.id);  // until the search completes, a cancel removes it too
    // Disk hygiene: keep only the best `keepCandidates` candidate checkpoints of this search
    // (plus the selected one when a parsimony rule picked a lower-ranked candidate).
    const keep = new Set(ranked.slice(0, search.keepCandidates).map((r) => r.checkpoint));
    if (search.keepCandidates > 0) keep.add(winner.checkpoint);
    report.discarded_candidates = [];
    for (const r of report.results) {
      if (r.checkpoint && !keep.has(r.checkpoint)) {
        this.store.remove(r.checkpoint, { force: true });
        report.discarded_candidates.push(r.checkpoint);
      }
    }
    // The validator's leakage and linear-baseline gates must see the runs the deployed weights
    // were actually fitted on (all fold runs after a fold refit).
    if (validate) report.validation = await this.validate(best.id, { definition: refitDef || winnerDef });
    this._checkCancelled();
    // Safe activation: only after validation (when requested) has passed or warned.
    if (search.activate) report.activation = await this._activate(best.id, { validation: report.validation || null });
    report.finished_at = this.now().toISOString();
    report.report = this.store.recordSearch(report);
    this.emit({ event: 'search_done', name: search.name, message: search.name + ' best ' + (report.best ? report.best.checkpoint : 'none'), best: report.best, report: report.report });
    return report;
  }

  _file(id) {
    const index = this.store.read();
    const hit = this.store.find(index, id);
    return path.join(this.store.dir, hit.checkpoint.files.find((f) => f.format === 'generic_surrogate').path);
  }
  _layers(id) {
    return networkOf(JSON.parse(fs.readFileSync(this._file(id), 'utf8')));
  }

  async _evolvo(loaded, search, report, sourceFile) {
    const staging = this.store.stagingDir();
    const outJson = path.join(staging, 'model.json');
    this.emit({ event: 'stage', stage: 'search', message: search.name + ': Evolvo structure search (bounded MLP width/depth)' });
    const result = await this._run(evolvoArgs(search, { root: this.root, outJson }), (line) => this.emit({ event: 'trainer', line }));
    if (this._wasCancelled(result)) {
      fs.rmSync(staging, { recursive: true, force: true });
      throw new JobCancelled('cancelled during the Evolvo search ' + search.name);
    }
    if (result.code !== 0 || !fs.existsSync(outJson)) {
      fs.rmSync(staging, { recursive: true, force: true });
      throw new Error('evolvo search failed (exit ' + result.code + '):\n' + result.tail.slice(-1500));
    }
    const model = JSON.parse(fs.readFileSync(outJson, 'utf8'));
    const structure = loaded.ml.structureFromPlan(loaded.ml.checkpointSignature(model).layers);
    const definition = instantiate(loaded, search, structure);
    const meta = model.trained_from && model.trained_from.structure_search || {};
    try {
      const best = this.store.register({ definition, files: [{ format: 'generic_surrogate', source: outJson }], role: 'best',
        holdoutSource: 'test_runs', metrics: model.holdout || null, sourceFile, move: true,
        search: { name: search.name, search_hash: search.search_hash, selection_loss: meta.selection_loss, backend: 'evolvo',
          evaluated_structures: meta.evaluated_structures } });
      report.evaluated = meta.evaluated_structures || 0;
      report.evolvo = meta;
      report.best = { checkpoint: best.id, structure_label: best.structure_label, structure_id: best.structure_id,
        selection_loss: meta.selection_loss, holdout_source: 'test_runs', metrics: best.metrics };
      if (search.activate) report.activation = await this._activate(best.id);
    } finally {
      fs.rmSync(staging, { recursive: true, force: true });
    }
    report.finished_at = this.now().toISOString();
    report.report = this.store.recordSearch(report);
    this.emit({ event: 'search_done', name: search.name, message: search.name + ' best ' + (report.best ? report.best.checkpoint : 'none'), best: report.best, report: report.report });
    return report;
  }

  // The `trech run` command of every run of a harvest (dry run).
  harvestPlan(harvest) {
    const scenario = path.resolve(this.root, harvest.scenario);
    return harvest.runs.map((run) => ({ name: run.name, dir: run.dir, run_hash: run.run_hash,
      command: this.trech.concat(harvestArgs(harvest, run, { scenario, output: path.join(this.root, run.dir) })) }));
  }

  // Run a harvest: one `trech run` per grid point, straight into its directory (so the run's own
  // provenance names where it lives), behind a `harvest_run.json` marker that says `running`
  // until `trech` exits 0 and `complete` after. A finished run whose marker carries the same run
  // hash and scenario bytes, and whose recorded sources (every file its `trech run` included or
  // read, from the run's provenance) still have the same bytes, is reused, not run again
  // (resume), and moved to its new directory when
  // an edited grid renumbered it. A finished run of this harvest that the grid no longer names is
  // never deleted: it moves to `<output>/stale/` when its name is needed, and the manifest lists
  // every such run as `stale`. A directory with this harvest's marker but no reusable finished run
  // (an older scenario's, one a crash left `running`) starts clean; any other existing directory
  // is refused. Cancel (the AbortSignal) stops the running `trech` (SIGTERM, then SIGKILL),
  // removes its unfinished directory and keeps the finished runs. A failed run is kept as
  // `<dir>.failed` (marker `failed`) and stops the harvest; runs already started beside it
  // (`jobs` > 1) finish and are kept. Every outcome writes
  // `<output>/harvest_manifest.json`. Harvested runs are engine outputs (Geant4 where the
  // scenario transports particles), not model predictions.
  async harvest(harvest, { sourceFile = null } = {}) {
    const scenario = path.resolve(this.root, harvest.scenario);
    if (!fs.existsSync(scenario)) throw new Error('harvest ' + harvest.name + ': scenario ' + harvest.scenario + ' not found');
    const scenarioSha = sha256File(scenario);
    const engine = engineIdentity(this.trech, this.root);
    const environment = engineEnvironment(this.root);
    const jobs = this.jobs;
    const outputDir = path.resolve(this.root, harvest.output);
    fs.mkdirSync(outputDir, { recursive: true });
    const manifestPath = path.join(outputDir, HARVEST_MANIFEST_FILE);
    const manifest = { schema: 'trech_ml_harvest_v1', name: harvest.name, harvest_hash: harvest.harvest_hash,
      definition_file: sourceFile, scenario: harvest.scenario, scenario_sha256: scenarioSha, trech: this.trech.slice(), engine, environment, jobs,
      axes: harvest.axes, seeds: harvest.seeds, events: harvest.events, refinement: harvest.refinement,
      started_at: this.now().toISOString(), finished_at: null, status: 'running', ran: 0, reused: 0, runs: [] };
    const save = (status) => {
      manifest.status = status;
      manifest.finished_at = this.now().toISOString();
      fs.writeFileSync(manifestPath, JSON.stringify(manifest, null, 2) + '\n');
    };
    const total = harvest.runs.length;
    const wanted = new Map(harvest.runs.map((r) => [r.run_hash, r]));
    // Include-aware resume (2026-12-16): a finished run whose marker carries the sources its
    // `trech run` evaluated (`scenario_sources`, from its provenance) is reusable only while every
    // one of them, and every TRECH_READ_JSON data file, still has the bytes it read. A marker from
    // an older engine has no source list and falls back to the scenario file's bytes alone.
    const scenarioDir = path.dirname(scenario);
    const digests = new Map();
    const currentSha = (file) => {
      if (!digests.has(file)) digests.set(file, fs.existsSync(file) ? sha256File(file).replace(/^sha256:/, '') : null);
      return digests.get(file);
    };
    const changedSource = (marker) => {
      const recorded = marker.scenario_sources;
      if (!recorded) return null;
      for (const item of recorded.sources.concat(recorded.data || []))
        if (currentSha(path.resolve(scenarioDir, item.path)) !== item.sha256) return item.path;
      return null;
    };
    // Inputs outside the scenario sources (2026-12-21): the engine's files, every model file the
    // run loaded and every PubChem record it read must still have the bytes the run used. Models
    // resolve as the engine resolves them (the harvest root, which is trech's working directory,
    // then the scenario's directory); PubChem records through the engine's cache directories.
    const pubchemDirs = [process.env.TRECH_PUBCHEM_CACHE_DIR, path.join(scenarioDir, '..', '..', 'data', 'pubchem'),
      path.join(this.root, 'data', 'pubchem')].filter(Boolean).map((d) => path.resolve(this.root, d));
    const firstExisting = (candidates) => candidates.find((file) => fs.existsSync(file)) || null;
    const engineChanged = (marker) => {
      if (!marker.engine || !engine) return null;
      const now = new Map(engine.files.map((f) => [f.path, f.sha256]));
      const before = marker.engine.files || [];
      const differs = before.find((f) => now.get(f.path) !== f.sha256) ||
        (engine.files.length !== before.length ? engine.files[0] : null);
      return differs ? 'the trech engine (' + differs.path + ')' : null;
    };
    const changedInput = (marker) => {
      const inputs = marker.inputs;
      if (inputs) {
        for (const model of inputs.models || []) {
          const file = firstExisting([path.resolve(this.root, model.path), path.resolve(scenarioDir, model.path)]);
          if (!file || cachedSha(file) !== model.sha256) return 'model ' + model.path;
          if (model.io_sidecar_sha256) {
            const sidecar = file + '.io.json';
            if (!fs.existsSync(sidecar) || cachedSha(sidecar) !== model.io_sidecar_sha256) return 'model sidecar ' + model.path + '.io.json';
          }
        }
        for (const record of inputs.pubchem || []) {
          const file = firstExisting(pubchemDirs.map((d) => path.join(d, record.file)));
          if (!file || cachedSha(file) !== record.sha256) return 'PubChem record ' + record.file;
        }
      }
      // A marker from before 2026-12-23 recorded no environment and is not checked for it.
      if (marker.environment) {
        const names = new Set(Object.keys(marker.environment).concat(Object.keys(environment)));
        for (const name of [...names].sort())
          if (JSON.stringify(marker.environment[name]) !== JSON.stringify(environment[name])) return 'the environment (' + name + ')';
      }
      return this.reuseAcrossEngine ? null : engineChanged(marker);
    };
    const ours = (marker) => marker && marker.harvest === harvest.name && marker.status === 'complete' &&
      marker.scenario_sha256 === scenarioSha && changedSource(marker) === null && changedInput(marker) === null;
    // Finished runs of this harvest sitting under another name move aside first, so a renumbered
    // grid can swap names without overwriting a run it still wants.
    const relocate = path.join(outputDir, '.relocate');
    const parked = (hash) => path.join(relocate, hash.replace(/[^A-Za-z0-9]/g, '_'));
    const names = new Set(harvest.runs.map((r) => path.resolve(this.root, r.dir)));
    for (const name of fs.readdirSync(outputDir)) {
      const d = path.join(outputDir, name);
      if (name === '.relocate' || name === 'stale' || !fs.statSync(d).isDirectory()) continue;
      const m = readJson(path.join(d, HARVEST_RUN_FILE));
      if (ours(m) && !wanted.has(m.run_hash) && names.has(d)) {
        const keep = path.join(outputDir, 'stale', name + '-' + m.run_hash.replace(/^[^:]*:/, '').slice(0, 8));
        fs.mkdirSync(path.dirname(keep), { recursive: true });
        if (!fs.existsSync(keep)) fs.renameSync(d, keep);
        continue;
      }
      const run = ours(m) ? wanted.get(m.run_hash) : null;
      if (!run || path.resolve(this.root, run.dir) === d || fs.existsSync(parked(m.run_hash))) continue;
      fs.mkdirSync(relocate, { recursive: true });
      fs.renameSync(d, parked(m.run_hash));
    }
    // Up to `jobs` runs at once (2026-12-23). Everything before a run's `trech` starts is
    // synchronous, so runs are prepared one after another in grid order, and only the engine
    // processes overlap; each writes its own directory. The manifest lists runs in grid order.
    // A failed run stops the harvest from starting more; the ones already running finish and
    // are kept. A cancel stops every running `trech`.
    const entries = new Array(harvest.runs.length);
    const running = new Set();
    const cancelledRuns = [];
    let failure = null;
    let finished = 0;
    const aborted = () => !!(this.signal && this.signal.aborted);
    const finish = async (status, error) => {
      await Promise.all(running);
      manifest.runs = entries.filter(Boolean);
      save(status);
      throw error;
    };
    const foreign = (run) => new Error('harvest ' + harvest.name + ': ' + run.dir + ' exists and is not a run of this harvest; move it or change output');
    const cancelError = () => new JobCancelled('harvest ' + harvest.name + ' cancelled' + (cancelledRuns.length ? ' during ' + cancelledRuns.sort().join(', ') +
      '; ' + manifest.ran + ' run(s) finished, ' + manifest.reused + ' reused' : ''));
    // One engine run, from its fresh directory to its final marker. Never rejects.
    const execute = async (run, entry, dir, args, markerOf) => {
      const markerFile = path.join(dir, HARVEST_RUN_FILE);
      const result = await runProcess(this.trech, args, { cwd: this.root, signal: this.signal,
        onLine: (line) => this.emit({ event: 'trech', run: run.name, line }) });
      if (this._wasCancelled(result)) {
        fs.rmSync(dir, { recursive: true, force: true });
        cancelledRuns.push(run.name);
        entries[run.index] = Object.assign(entry, { status: 'cancelled' });
        return;
      }
      if (result.code !== 0) {
        const failed = dir + '.failed';
        fs.rmSync(failed, { recursive: true, force: true });
        fs.writeFileSync(markerFile, markerOf('failed', { exit: result.code, finished_at: this.now().toISOString() }));
        fs.renameSync(dir, failed);
        entries[run.index] = Object.assign(entry, { status: 'failed', exit: result.code, kept: path.relative(this.root, failed) });
        failure = failure || new Error('harvest ' + harvest.name + ': ' + run.name + ' failed (trech exit ' + result.code + '), kept in ' +
          path.relative(this.root, failed) + ':\n' + result.tail.slice(-1500));
        return;
      }
      const configHash = provenanceConfigHash(dir);
      const sources = provenanceSources(dir);
      const inputs = provenanceInputs(dir);
      fs.writeFileSync(markerFile, markerOf('complete', Object.assign({ config_hash: configHash, finished_at: this.now().toISOString() },
        sources ? { scenario_sources: sources } : {}, inputs ? { inputs } : {})));
      entries[run.index] = Object.assign(entry, { status: 'ran', config_hash: configHash });
      manifest.ran += 1;
      finished += 1;
      this.emit({ event: 'harvested', run: run.name, dir: run.dir, config_hash: configHash,
        message: run.name + ' → ' + run.dir + (configHash ? ' (' + configHash + ')' : ' (no provenance config hash)') });
    };
    if (jobs > 1 && !environment.TRECH_COMPUTE_BUDGET)
      this.emit({ event: 'warning', message: harvest.name + ': ' + jobs + ' runs at once share this machine, and TRECH_COMPUTE_BUDGET is not set: ' +
        'a scenario whose learners size themselves by timing the host can come out different. Pin it (trech budget prints this machine\'s) for repeatable learned results.' });
    for (const run of harvest.runs) {
      while (running.size >= jobs && !failure && !aborted()) await Promise.race(running);
      if (aborted() || failure) break;
      const dir = path.resolve(this.root, run.dir);
      let marker = readJson(path.join(dir, HARVEST_RUN_FILE));
      const entry = { name: run.name, dir: run.dir, run_hash: run.run_hash, params: run.params, seed: run.seed };
      let movedFrom = null;
      if (!(ours(marker) && marker.run_hash === run.run_hash) && fs.existsSync(parked(run.run_hash))) {
        if (fs.existsSync(dir) && !(marker && marker.harvest === harvest.name)) { failure = foreign(run); break; }
        fs.rmSync(dir, { recursive: true, force: true });
        fs.renameSync(parked(run.run_hash), dir);
        marker = readJson(path.join(dir, HARVEST_RUN_FILE));
        movedFrom = marker.run;
        fs.writeFileSync(path.join(dir, HARVEST_RUN_FILE), JSON.stringify(Object.assign({}, marker,
          { run: run.name, index: run.index, relocated_from: marker.run }), null, 2) + '\n');
      }
      if (ours(marker) && marker.run_hash === run.run_hash) {
        const check = marker.scenario_sources ? 'sources' : 'scenario_bytes';
        const inputsChecked = { engine: !!(marker.engine && engine),
          models: marker.inputs ? (marker.inputs.models || []).length : 0,
          pubchem: marker.inputs ? (marker.inputs.pubchem || []).length : 0, environment: !!marker.environment };
        entries[run.index] = Object.assign(entry, { status: 'reused', config_hash: marker.config_hash || null, source_check: check,
          inputs_checked: inputsChecked }, movedFrom ? { relocated_from: movedFrom } : {},
          this.reuseAcrossEngine && engineChanged(marker) ? { engine_changed: true } : {});
        manifest.reused += 1;
        this.emit({ event: 'progress', done: finished, total, message: run.name + ' reused (same run hash and ' +
          (check === 'sources' ? 'the same bytes in every evaluated source' : 'scenario bytes; its run recorded no source list') + ')' +
          (movedFrom ? ', moved from ' + movedFrom : '') });
        finished += 1;
        continue;
      }
      // A finished run of this point whose evaluated sources changed since: say which, then rerun.
      const changed = marker && marker.harvest === harvest.name && marker.status === 'complete' &&
        marker.run_hash === run.run_hash ? (marker.scenario_sha256 !== scenarioSha ? harvest.scenario :
          changedSource(marker) || changedInput(marker)) : null;
      if (changed) entry.rerun_because = changed + ' changed';
      if (fs.existsSync(dir) && !(marker && marker.harvest === harvest.name)) { failure = foreign(run); break; }
      const startedAt = this.now().toISOString();
      const args = harvestArgs(harvest, run, { scenario, output: dir });
      const markerOf = (status, extra = {}) => JSON.stringify(Object.assign({ schema: 'trech_ml_harvest_run_v1', status,
        harvest: harvest.name, harvest_hash: harvest.harvest_hash, run: run.name, run_hash: run.run_hash, index: run.index,
        scenario: harvest.scenario, scenario_sha256: scenarioSha, params: run.params, seed: run.seed, events: harvest.events,
        refinement: harvest.refinement, command: this.trech.concat(args), engine, environment, jobs, definition_file: sourceFile,
        started_at: startedAt }, extra), null, 2) + '\n';
      // An unfinished or outdated run of this harvest: start it clean.
      fs.rmSync(dir, { recursive: true, force: true });
      fs.mkdirSync(dir, { recursive: true });
      fs.writeFileSync(path.join(dir, HARVEST_RUN_FILE), markerOf('running'));
      this.emit({ event: 'progress', done: finished, total, message: run.name + ' ' + JSON.stringify(run.params) + ' seed ' + run.seed +
        (entry.rerun_because ? ' (rerun: ' + entry.rerun_because + ')' : '') });
      const task = execute(run, entry, dir, args, markerOf).catch((error) => { failure = failure || error; }).then(() => { running.delete(task); });
      running.add(task);
    }
    await Promise.all(running);
    if (aborted() || cancelledRuns.length) await finish('cancelled', cancelError());
    if (failure) await finish('failed', failure);
    manifest.runs = entries.filter(Boolean);
    fs.rmSync(relocate, { recursive: true, force: true });
    // This harvest's finished runs that the current grid no longer names: kept, listed.
    const staleDir = path.join(outputDir, 'stale');
    manifest.stale = fs.readdirSync(outputDir).map((name) => path.join(outputDir, name))
      .concat(fs.existsSync(staleDir) ? fs.readdirSync(staleDir).map((name) => path.join(staleDir, name)) : [])
      .filter((d) => fs.statSync(d).isDirectory())
      .filter((d) => { const m = readJson(path.join(d, HARVEST_RUN_FILE)); return m && m.harvest === harvest.name && !wanted.has(m.run_hash); })
      .map((d) => path.relative(this.root, d)).sort();
    save('complete');
    this.emit({ event: 'harvest_done', name: harvest.name, ran: manifest.ran, reused: manifest.reused, manifest: path.relative(this.root, manifestPath),
      message: harvest.name + ': ' + manifest.ran + ' run(s) ran, ' + manifest.reused + ' reused' });
    return manifest;
  }
  // The model files an inference job loads, each with its bytes' SHA-256 and where it came from.
  // `candidate` ({name, version}) stands in for the registered model of that name, whatever the job
  // or the active checkpoint says.
  _inferenceModels(job, candidate = null) {
    let index = null;
    return job.models.map((m) => {
      if (candidate && m.model === candidate.name) m = Object.assign({}, m, { version: candidate.version, structure_id: null });
      if (m.path !== null) {
        const file = path.resolve(this.root, m.path);
        if (!fs.existsSync(file)) throw new Error('inference ' + job.name + ': model file ' + m.path + ' not found');
        return this._loadable({ name: m.name, scale: m.scale, source: 'file' }, file);
      }
      index = index || this.store.read();
      const c = this.store.ml.resolve(index, m.model, { version: m.version === null ? undefined : m.version, structure_id: m.structure_id || undefined });
      const stored = c.files.find((f) => f.format === m.format);
      if (!stored) throw new Error('inference ' + job.name + ': checkpoint ' + c.id + ' has no ' + m.format + ' file');
      const scale = m.scale || c.scale;
      if (!scale) throw new Error('inference ' + job.name + ': checkpoint ' + c.id + ' records no scale; give models[].scale');
      const entry = this._loadable({ name: m.name, scale, source: 'registry', checkpoint: c.id, version: c.version, resolved_by: c.resolved_by,
        role: c.role, structure_id: c.structure_id, validation: c.validation ? c.validation.status : null }, path.join(this.store.dir, stored.path));
      if (entry.sha256 !== stored.sha256) throw new Error('inference ' + job.name + ': ' + c.id + ' on disk is not the file that was registered (trech-ml verify)');
      return entry;
    });
  }

  _loadable(entry, file) {
    const relative = path.relative(this.root, file);
    const sidecar = file + '.io.json';
    return Object.assign(entry, { path: relative.startsWith('..') ? file : relative, sha256: cachedSha(file) },
      file.endsWith('.pt') && fs.existsSync(sidecar) ? { io_sidecar_sha256: cachedSha(sidecar) } : {});
  }

  // What an inference job would run: its models resolved to files, and the engine command. A run's
  // directory is named after everything its predictions depend on (model bytes, row inputs, the
  // engine, the driver scenario, the environment), so an unchanged job is reused and a changed one
  // never overwrites an earlier result.
  inferencePlan(job, { candidate = null } = {}) {
    const models = this._inferenceModels(job, candidate);
    const engine = engineIdentity(this.trech, this.root);
    const environment = engineEnvironment(this.root);
    // The engine gets a row without its references: only the steps to record say where they are.
    const prepared = { schema: 'trech_ml_inference_job_v2', name: job.name, kind: job.kind, fields: job.fields || {},
      models: models.map((m, i) => Object.assign({ name: m.name, scale: m.scale, path: m.path }, job.models[i].on ? { on: job.models[i].on } : {})),
      rows: job.rows.map((r) => { if (job.kind === 'rows') return r.inputs; const { reference: _, id: __, index: ___, ...given } = r; return given; }) };
    const key = this.store.ml.fnv1a64(this.store.ml.canonical({ models: models.map((m, i) => [m.name, m.scale, m.sha256, m.io_sidecar_sha256 || null, job.models[i].on || null]),
      kind: job.kind, fields: prepared.fields, rows: prepared.rows, engine, environment, driver: cachedSha(INFERENCE_DRIVER) }));
    const dir = path.join(path.resolve(this.root, job.output), 'runs', key);
    const args = ['run', INFERENCE_DRIVER, '--strict-config', '--output', dir, '--param', 'job=' + JSON.stringify(path.join(dir, 'job.json'))];
    return { name: job.name, inference_hash: job.inference_hash, output: job.output, kind: job.kind, rows: job.rows.length, models, key,
      dir: path.relative(this.root, dir), command: this.trech.concat(args), engine, environment, prepared, args };
  }

  // Run an inference job: one `trech run` over every row, then `<output>/<report>` with the
  // predictions, how far each row lies outside what the models were trained on, the models'
  // identities, and the errors against the job's references. A cancelled run is removed and a
  // failed one kept as `<dir>.failed`; both leave the last report as it was.
  async infer(job, { sourceFile = null, candidate = null, reportName = INFERENCE_REPORT_FILE } = {}) {
    const plan = this.inferencePlan(job, { candidate });
    const dir = path.resolve(this.root, plan.dir);
    const markerFile = path.join(dir, INFERENCE_RUN_FILE);
    const known = readJson(markerFile);
    const reused = !!(known && known.status === 'complete' && known.key === plan.key);
    if (!reused) {
      this._checkCancelled();
      if (fs.existsSync(dir) && !(known && known.key === plan.key)) throw new Error('inference ' + job.name + ': ' + plan.dir + ' exists and is not a run of this job; move it or change output');
      fs.rmSync(dir, { recursive: true, force: true });
      fs.mkdirSync(dir, { recursive: true });
      const marker = (status, extra = {}) => fs.writeFileSync(markerFile, JSON.stringify(Object.assign({ schema: 'trech_ml_inference_run_v1', status,
        inference: job.name, key: plan.key, models: plan.models, rows: plan.rows, engine: plan.engine, environment: plan.environment,
        command: plan.command, started_at: startedAt }, extra), null, 2) + '\n');
      const startedAt = this.now().toISOString();
      marker('running');
      fs.writeFileSync(path.join(dir, 'job.json'), JSON.stringify(plan.prepared) + '\n');
      this.emit({ event: 'progress', done: 0, total: 1, message: job.name + ': ' + counted(plan.rows, plan.kind) + ' through ' + plan.models.map((m) => m.checkpoint || m.path).join(', ') });
      const result = await runProcess(this.trech, plan.args, { cwd: this.root, signal: this.signal,
        onLine: (line) => this.emit({ event: 'trech', run: job.name, line }) });
      if (this._wasCancelled(result)) {
        fs.rmSync(dir, { recursive: true, force: true });
        throw new JobCancelled('inference ' + job.name + ' cancelled; its last report is unchanged');
      }
      try {
        if (result.code !== 0) throw new Error('trech exit ' + result.code + ':\n' + result.tail.slice(-1500));
        inferenceRows(dir, plan.rows);
        // The engine must have loaded exactly the bytes resolved above.
        const loaded = new Map(((provenanceInputs(dir) || {}).models || []).map((m) => [m.name, m]));
        for (const m of plan.models) {
          const got = loaded.get(m.name);
          if (!got) throw new Error('the engine did not load model ' + m.name + ' (' + m.path + ')');
          if (got.sha256 !== m.sha256 || (got.io_sidecar_sha256 || null) !== (m.io_sidecar_sha256 || null))
            throw new Error('model ' + m.name + ' changed while the job was starting');
        }
      } catch (error) {
        const failed = dir + '.failed';
        marker('failed', { error: error.message, finished_at: this.now().toISOString() });
        fs.rmSync(failed, { recursive: true, force: true });
        fs.renameSync(dir, failed);
        throw new Error('inference ' + job.name + ' failed, kept in ' + path.relative(this.root, failed) + ': ' + error.message);
      }
      marker('complete', { config_hash: provenanceConfigHash(dir), finished_at: this.now().toISOString() });
      if (plan.models.some((m) => m.source === 'registry')) this.store.touchRun(dir);
    }
    const rows = inferenceRows(dir, plan.rows).map((result, i) => {
      const { row: _, points, values, extrapolating, not_run: missing, ...more } = result;
      const given = job.rows[i];
      // A trajectory's or group's own inputs stay in the job file and the run's job.json.
      const kept = job.kind === 'rows' ? given : Object.assign({ index: given.index }, given.id === undefined ? {} : { id: given.id },
        { elements: given.elements }, job.kind === 'trajectories' ? { dt: given.dt, steps: given.steps } : {}, given.reference ? { reference: given.reference } : {});
      return Object.assign({}, kept, job.kind === 'trajectories' ? { points: points.map(({ row: __, ...point }) => point) } : { predicted: values },
        { extrapolating }, more, Object.keys(missing).length ? { not_run: missing } : {});
    });
    const grades = gradeInference(inferenceSamples(rows), job.max_rmse);
    const report = { schema: 'trech_ml_inference_v1', name: job.name, kind: job.kind, description: job.description, definition_file: sourceFile,
      inference_hash: job.inference_hash, run: Object.assign({ dir: plan.dir, key: plan.key, reused }, { config_hash: provenanceConfigHash(dir) }),
      engine: plan.engine, environment: plan.environment, models: plan.models,
      summary: { rows: rows.length, incomplete: rows.filter((r) => r.not_run || r.stopped || (r.blocked || []).length).length, extrapolating: rows.filter((r) => r.extrapolating.length).length },
      grades, status: Object.values(grades).some((g) => g.status === 'fail') ? 'fail' : Object.values(grades).some((g) => g.status === 'pass') ? 'pass' : 'ungated',
      written_at: this.now().toISOString(), rows };
    const file = path.resolve(this.root, job.output, reportName);
    const staged = file + '.' + process.pid + '.tmp';
    fs.writeFileSync(staged, JSON.stringify(report, null, 2) + '\n');
    fs.renameSync(staged, file);
    if (report.summary.incomplete) this.emit({ event: 'warning', message: job.name + ': ' + report.summary.incomplete + ' of ' + rows.length +
      ' ' + UNITS[job.kind] + (job.kind === 'rows' ? ' lack inputs a model needs (see not_run in the report)' : ' did not finish (see not_run, stopped or blocked in the report)') });
    this.emit({ event: 'inferred', name: job.name, status: report.status, reused, report: path.relative(this.root, file), message: inferenceLine(report) });
    return report;
  }
}

const UNITS = { rows: 'row(s)', trajectories: 'trajectory(ies)', groups: 'group(s)' };
const counted = (count, kind) => count + ' ' + UNITS[kind];

function inferenceLine(report) {
  return report.name + ': ' + counted(report.summary.rows, report.kind) + (report.run.reused ? ' (reused)' : '') +
    (report.summary.extrapolating ? ', ' + report.summary.extrapolating + ' outside the training range' : '') +
    Object.entries(report.grades).map(([key, g]) => '; ' + key + ' RMSE ' + (g.rmse === null ? 'n/a' : g.rmse.toPrecision(3)) +
      (g.max_rmse === null ? '' : ' (limit ' + g.max_rmse + ': ' + g.status + ')')).join('');
}

// The weights block of an exported model: v1 `layers`, v2 `network.layers`, v3 `network`.
function networkOf(model) {
  if (model.model === 'generic_surrogate_v3') return model.network;
  return model.network ? model.network.layers : model.layers;
}

// A candidate definition for an arbitrary structure of a search (Evolvo's pick).
function instantiate(loaded, search, structure) {
  const custom = Object.assign({}, search, { strategy: 'custom' });
  Object.defineProperty(custom, 'generateFunction', { value: () => [structure] });
  Object.defineProperty(custom, 'objectiveFunction', { value: null });
  custom.budget = Object.assign({}, search.budget, { maxCandidates: 1, maxParameters: 1e9 });
  const plan = callBounded(loaded, () => loaded.ml.candidates(custom));
  return plan.candidates[0];
}

module.exports = { Orchestrator, JobCancelled, trainerArgs, evolvoArgs, pythonCommand, trechCommand, harvestArgs, provenanceSources,
  provenanceInputs, engineIdentity, repoRoot, expandRuns,
  provenanceConfigHash, HARVEST_RUN_FILE, HARVEST_MANIFEST_FILE,
  gradeInference, inferenceLine, INFERENCE_DRIVER, INFERENCE_RUN_FILE, INFERENCE_REPORT_FILE };
