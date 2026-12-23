#!/usr/bin/env node
'use strict';
// Test double for `trech run <scenario> --output DIR --seed N [--param k=<json>]... [--events N]
// [--refinement X] [--strict-config]`: writes trech_provenance.jsonl (a config_hash that is a deterministic function
// of the scenario bytes and the arguments) and scores.json echoing the parameters. Every call is
// appended to $FAKE_TRECH_LOG when set. FAKE_TRECH_FAIL_SEED=<n> exits 9 for that seed after
// writing a partial file; FAKE_TRECH_SLEEP_MS=<ms> holds after printing "fake trech started"
// (a long run to cancel), with FAKE_TRECH_SLEEP_SEED limiting the hold to one seed. Like the
// engine, provenance records `scenario_sources`: the scenario plus every TRECH_INCLUDE("...") and
// TRECH_READ_JSON("...") it names, relative to its directory, unless FAKE_TRECH_NO_SOURCES is set
// (an engine older than 2026-12-16). FAKE_TRECH_MODELS='[{"name","path"}]' records each model
// as loaded in `model_artifacts` with the SHA-256 of its file (resolved from the working
// directory, then the scenario's directory, like the engine; a `.io.json` sidecar beside it adds
// `io_sidecar_sha256`), and FAKE_TRECH_PUBCHEM='name,...' records `pubchem_inputs` for each
// data/pubchem/<name>.json under the working directory. FAKE_TRECH_BARRIER='<dir>|<n>[|<ms>]' proves that
// runs overlap: the run holds until n runs have been alive in <dir> at the same time (exit 8 after
// ms, default 10 s) and appends how many it saw to <dir>/alive.log. With --param job="<file>" (an
// inference job, `trech-ml infer`) it "runs" every model of the job file on every row: each of a
// model's output_features is the sum of its input_features, a row with an |input| above 100 is out
// of domain, and a model whose inputs are missing does not run. FAKE_TRECH_SWAP_MODEL=1 reports
// other bytes than the file's, as if it had been replaced while the engine started.
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');

const argv = process.argv.slice(2);
if (argv[0] !== 'run' || !argv[1]) process.exit(64);
const scenario = argv[1];
const opts = { params: {} };
for (let i = 2; i < argv.length; ++i) {
  const key = argv[i];
  if (key === '--strict-config') continue;
  const value = argv[++i];
  if (key === '--param') {
    const at = value.indexOf('=');
    opts.params[value.slice(0, at)] = JSON.parse(value.slice(at + 1));
  } else {
    opts[key.slice(2)] = value;
  }
}
if (process.env.FAKE_TRECH_LOG) fs.appendFileSync(process.env.FAKE_TRECH_LOG, JSON.stringify(argv) + '\n');
const out = opts.output;
fs.mkdirSync(out, { recursive: true });
fs.writeFileSync(path.join(out, 'progress.txt'), 'started\n');
if (process.env.FAKE_TRECH_SLEEP_MS && (!process.env.FAKE_TRECH_SLEEP_SEED || process.env.FAKE_TRECH_SLEEP_SEED === opts.seed)) {
  fs.writeSync(1, 'fake trech started\n');
  Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, Number(process.env.FAKE_TRECH_SLEEP_MS));
}
if (process.env.FAKE_TRECH_BARRIER) {
  const [dir, count, limit] = process.env.FAKE_TRECH_BARRIER.split('|');
  const mine = path.join(dir, 'alive-' + process.pid);
  const open = path.join(dir, 'open');
  const alive = () => fs.readdirSync(dir).filter((f) => f.startsWith('alive-')).length;
  const pause = (ms) => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);
  fs.writeFileSync(mine, '');
  const until = Date.now() + Number(limit || 10000);
  while (!fs.existsSync(open)) {
    if (alive() >= Number(count)) fs.writeFileSync(open, '');
    else if (Date.now() > until) { fs.rmSync(mine); process.exit(8); }
    else pause(10);
  }
  for (let i = 0; i < 5; ++i) { fs.appendFileSync(path.join(dir, 'alive.log'), alive() + '\n'); pause(10); }
  fs.rmSync(mine);
}
if (process.env.FAKE_TRECH_FAIL_SEED && process.env.FAKE_TRECH_FAIL_SEED === opts.seed) {
  console.error('fake trech failure for seed ' + opts.seed);
  process.exit(9);
}
const identity = JSON.stringify({ scenario: crypto.createHash('sha256').update(fs.readFileSync(scenario)).digest('hex'),
  params: opts.params, seed: opts.seed, events: opts.events || null, refinement: opts.refinement || null });
const hash = crypto.createHash('sha256').update(identity).digest('hex').slice(0, 16);
let jobModels = null;
if (opts.params.job) {
  const job = JSON.parse(fs.readFileSync(opts.params.job, 'utf8'));
  const models = job.models.map((m) => Object.assign({}, m, JSON.parse(fs.readFileSync(path.resolve(m.path), 'utf8'))));
  jobModels = job.models;
  fs.writeFileSync(path.join(out, 'trech_hook_emits.jsonl'), job.rows.map((inputs, row) => {
    const facts = Object.assign({}, inputs), values = {};
    const trace = models.map((m) => {
      const missingInputs = m.input_features.filter((k) => facts[k] === undefined);
      const ran = !missingInputs.length;
      const inDomain = m.input_features.every((k) => !(Math.abs(facts[k]) > 100));
      const sum = m.input_features.reduce((total, k) => total + facts[k], 0);
      if (ran) for (const k of m.output_features) values[k] = facts[k] = sum;
      return { model: m.name, scale: m.scale, ran, inDomain, missingInputs, outputs: ran ? m.output_features : [] };
    });
    return JSON.stringify({ tag: 'inference_row', payload: { row, values, cascade: { trace } } });
  }).join('\n') + '\n');
}
const record = { phase: 'run_end', config_hash: hash, seed: Number(opts.seed) };
if (!process.env.FAKE_TRECH_NO_SOURCES) {
  const base = path.dirname(path.resolve(scenario));
  const digest = (file) => crypto.createHash('sha256').update(fs.readFileSync(path.resolve(base, file))).digest('hex');
  const text = fs.readFileSync(scenario, 'utf8');
  const named = (fn) => [...text.matchAll(new RegExp(fn + '\\("([^"]+)"\\)', 'g'))].map((m) => m[1]);
  const sources = [path.basename(scenario)].concat(named('TRECH_INCLUDE')).map((p) => ({ path: p, sha256: digest(p) }));
  const data = named('TRECH_READ_JSON').map((p) => ({ path: p, sha256: digest(p) }));
  record.scenario_sources = Object.assign({ entry: scenario, sources_sha256: 'fake' }, { sources }, data.length ? { data } : {});
}
if (jobModels || process.env.FAKE_TRECH_MODELS) {
  const base = path.dirname(path.resolve(scenario));
  const sha = (file) => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
  record.model_artifacts = { schema: 'trech_model_artifacts_v1', models: (jobModels || JSON.parse(process.env.FAKE_TRECH_MODELS)).map((m) => {
    const file = [path.resolve(m.path), path.resolve(base, m.path)].find((f) => fs.existsSync(f));
    const entry = { name: m.name, path: m.path, loaded: !!file, sha256: file ? sha(file) : null };
    if (process.env.FAKE_TRECH_SWAP_MODEL) entry.sha256 = '0'.repeat(64);
    if (file && fs.existsSync(file + '.io.json')) entry.io_sidecar_sha256 = sha(file + '.io.json');
    return entry;
  }) };
}
if (process.env.FAKE_TRECH_PUBCHEM) {
  const records = {};
  for (const name of process.env.FAKE_TRECH_PUBCHEM.split(',')) {
    const bytes = fs.readFileSync(path.resolve('data', 'pubchem', name + '.json'));
    records[name] = { file: name + '.json', bytes: bytes.length, sha256: crypto.createHash('sha256').update(bytes).digest('hex') };
  }
  record.pubchem_inputs = { schema: 'trech_pubchem_input_snapshot_v1', records, snapshot_sha256: 'fake' };
}
fs.writeFileSync(path.join(out, 'trech_provenance.jsonl'), JSON.stringify(record) + '\n');
fs.writeFileSync(path.join(out, 'scores.json'), JSON.stringify({ params: opts.params, seed: Number(opts.seed) }));
console.log('fake trech wrote ' + out);
