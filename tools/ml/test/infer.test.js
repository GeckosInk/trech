'use strict';
// node --test tools/ml/test/  (CTest: trech_ml_models_js)
// Inference descriptions (TRECH_ML.defineInference) and `trech-ml infer`, run against a fake trech.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const test = require('node:test');
const { spawn, spawnSync } = require('node:child_process');

const { evaluate, summarize, library } = require('../lib/load');
const { ModelStore } = require('../lib/store');
const { Orchestrator, INFERENCE_RUN_FILE } = require('../lib/orchestrate');

const eq = (actual, expected, message) => assert.deepEqual(JSON.parse(JSON.stringify(actual)), JSON.parse(JSON.stringify(expected)), message);
const FAKE_TRECH = [process.execPath, path.join(__dirname, 'fake_trech.cjs')];
const CLI = path.join(__dirname, '..', 'bin', 'trech-ml.cjs');

function write(dir, name, text) {
  const file = path.join(dir, name);
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, text);
  return file;
}
// A linear generic surrogate; the fake engine only reads its feature names.
function linear(inputs, outputs, weight = 1) {
  return JSON.stringify({ model: 'generic_surrogate_v1', input_features: inputs, output_features: outputs,
    input_mean: inputs.map(() => 0), input_std: inputs.map(() => 1), output_mean: outputs.map(() => 0), output_std: outputs.map(() => 1),
    layers: [{ weights: outputs.map(() => inputs.map(() => weight)), bias: outputs.map(() => 0), activation: 'linear' }] });
}
function project(spec) {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'trech-ml-infer-'));
  write(root, 'models/low.json', linear(['a', 'b'], ['mid']));
  write(root, 'models/high.json', linear(['mid'], ['top']));
  const file = write(root, 'ml/probe.inference.js', 'TRECH_ML.defineInference(' + spec + ');\n');
  return { root, file, job: evaluate(file).inferences[0] };
}
function orchestrator(root, options = {}) {
  return new Orchestrator(new ModelStore(path.join(root, 'store')), Object.assign({ root, trech: FAKE_TRECH }, options));
}
function calls(log) {
  return fs.existsSync(log) ? fs.readFileSync(log, 'utf8').trim().split('\n').filter(Boolean).length : 0;
}
function withEnv(values, body) {
  Object.assign(process.env, values);
  const restore = () => { for (const key of Object.keys(values)) delete process.env[key]; };
  return Promise.resolve().then(body).finally(restore);
}
const PROBE = '{name: "probe", output: "out", ' +
  'models: [{name: "low", path: "models/low.json", scale: "nano"}, {name: "high", path: "models/high.json", scale: "meso"}], ' +
  'rows: [{id: "first", inputs: {a: 1, b: 2}, reference: {top: 3.1}}, {inputs: {a: 500, b: 0}, reference: {top: 501}}], maxRmse: {top: 1}}';

test('defineInference normalises models and rows and refuses what it cannot run', () => {
  const ml = library();
  const j = ml.defineInference({ name: 'grid', models: [{ path: 'm.json', name: 'm', scale: 'nano' }, { model: 'stored', version: 2 }], inputs: { b: [1, 2], a: 5 } });
  assert.equal(j.output, 'build/inference/grid');
  eq(j.rows.map((r) => r.inputs), [{ a: 5, b: 1 }, { a: 5, b: 2 }]);
  eq(j.models.map((m) => [m.name, m.model, m.path, m.version, m.scale]), [['m', null, 'm.json', null, 'nano'], ['stored', 'stored', null, 2, null]]);
  const model = { path: 'm.json', name: 'm', scale: 'nano' };
  const good = { name: 'p', models: [model], rows: [{ inputs: { a: 1 }, reference: { y: 2 } }] };
  for (const [change, pattern] of [
    [{ models: [] }, /at least one model/],
    [{ models: [{ path: 'm.json', name: 'm' }] }, /needs a scale/],
    [{ models: [{ path: 'm.json', model: 'm', scale: 'nano' }] }, /either model \(registered\) or path/],
    [{ models: [Object.assign({ version: 1 }, model)] }, /has no version/],
    [{ models: [model, model] }, /repeat the name 'm'/],
    [{ models: [Object.assign({}, model, { scale: 'human' })] }, /scale must be one of/],
    [{ inputs: { a: 1 } }, /either rows or inputs/],
    [{ rows: [] }, /non-empty array/],
    [{ rows: [{ inputs: { a: 'x' } }] }, /rows\[0\]\.inputs\.a must be a finite number/],
    [{ rows: [{ inputs: { a: 1 }, label: 3 }] }, /unknown key 'label'/],
    [{ maxRmse: { z: 1 } }, /no reference value to grade against/],
    [{ maxRmse: { y: -1 } }, /maxRmse\.y must be a finite number >= 0/]
  ]) {
    ml.reset();
    assert.throws(() => ml.defineInference(Object.assign({}, good, change)), pattern);
  }
  ml.reset();
  assert.throws(() => ml.defineInference({ name: 'p', models: [model], inputs: { a: Array.from({ length: 200 }, (_, i) => i), b: Array.from({ length: 200 }, (_, i) => i) } }), /expands to 40000 rows/);
  ml.defineInference(good);
  assert.throws(() => ml.defineInference(good), /repeats a name or an output directory/);
});

test('infer chains the models in the engine, grades the rows and reuses an unchanged job', async () => {
  const { root, job } = project(PROBE);
  const log = path.join(root, 'trech.log');
  await withEnv({ FAKE_TRECH_LOG: log }, async () => {
    const events = [];
    const report = await orchestrator(root, { emit: (e) => events.push(e) }).infer(job, { sourceFile: 'ml/probe.inference.js' });
    eq(report.rows.map((r) => [r.id || null, r.predicted, r.extrapolating]), [['first', { mid: 3, top: 3 }, []], [null, { mid: 500, top: 500 }, ['low', 'high']]]);
    const g = report.grades.top;
    assert.ok(Math.abs(g.rmse - Math.sqrt((0.01 + 1) / 2)) < 1e-12);
    eq([g.in_domain.rows, g.extrapolating.rows, g.status, report.status], [1, 1, 'pass', 'pass']);
    assert.ok(Math.abs(g.in_domain.rmse - 0.1) < 1e-12 && g.extrapolating.rmse === 1);
    eq(report.models.map((m) => [m.name, m.source, m.path, /^[0-9a-f]{64}$/.test(m.sha256)]), [['low', 'file', 'models/low.json', true], ['high', 'file', 'models/high.json', true]]);
    eq(JSON.parse(fs.readFileSync(path.join(root, 'out/inference.json'), 'utf8')), report);
    assert.ok(!fs.readFileSync(path.join(root, report.run.dir, 'job.json'), 'utf8').includes('3.1'), 'a reference never reaches the engine');
    assert.ok(events.some((e) => e.event === 'inferred' && /top RMSE 0.711 \(limit 1: pass\)/.test(e.message)));

    // Same models and rows: reused. Only the references or limits changed: reused and graded again.
    assert.equal((await orchestrator(root).infer(job)).run.reused, true);
    const stricter = await orchestrator(root).infer(Object.assign({}, job, { max_rmse: { top: 0.5 } }));
    eq([stricter.run.reused, stricter.status, calls(log)], [true, 'fail', 1]);

    // Another model behind the same path is another run; the first one's files stay.
    write(root, 'models/high.json', linear(['mid'], ['top'], 2));
    const changed = await orchestrator(root).infer(job);
    assert.equal(changed.run.reused, false);
    assert.notEqual(changed.run.dir, report.run.dir);
    assert.ok(fs.existsSync(path.join(root, report.run.dir, INFERENCE_RUN_FILE)));
    assert.equal(calls(log), 2);
  });
});

test('a row without a needed input is reported and fails a limit it cannot be graded on', async () => {
  const { root, job } = project('{name: "probe", output: "out", models: [{name: "low", path: "models/low.json", scale: "nano"}], ' +
    'rows: [{inputs: {a: 1, b: 2}, reference: {mid: 3}}, {inputs: {a: 1}, reference: {mid: 1}}], maxRmse: {mid: 1}}');
  const events = [];
  const report = await orchestrator(root, { emit: (e) => events.push(e) }).infer(job);
  eq(report.rows[1].not_run, { low: ['b'] });
  eq([report.summary.incomplete, report.grades.mid.references, report.grades.mid.graded, report.grades.mid.rmse, report.status], [1, 2, 1, 0, 'fail']);
  assert.ok(events.some((e) => e.event === 'warning' && /1 of 2 row\(s\) lack inputs/.test(e.message)));
});

test('a registered model resolves to its checkpoint, is recorded and counts as used', async () => {
  const { root, job } = project('{name: "probe", output: "out", models: [{model: "stored", scale: "nano"}], inputs: {a: [1, 2], b: 1}}');
  const store = new ModelStore(path.join(root, 'store'));
  const register = (weight) => store.register({ name: 'stored', files: [{ format: 'generic_surrogate',
    source: write(root, 'new/' + weight + '.json', linear(['a', 'b'], ['mid'], weight)) }], role: 'final', holdoutSource: 'carried' });
  const first = register(1), second = register(2);
  const newest = await orchestrator(root).infer(job);
  eq([newest.models[0].checkpoint, newest.models[0].resolved_by, newest.status], [second.id, 'newest', 'ungated']);
  assert.equal(store.find(store.read(), second.id).checkpoint.use_count, 1);
  store.activate(first.id, { force: true });
  const active = await orchestrator(root).infer(job);
  eq([active.models[0].checkpoint, active.models[0].resolved_by, active.run.reused], [first.id, 'active', false]);
  // A stored file edited in place is not the checkpoint the index names.
  fs.appendFileSync(path.join(store.dir, first.files[0].path), '\n');
  await assert.rejects(orchestrator(root).infer(job), /not the file that was registered/);
  await assert.rejects(orchestrator(root).infer(Object.assign({}, job, { models: [Object.assign({}, job.models[0], { scale: null, version: 2 })] })), /records no scale/);
});

test('a failed or swapped run is kept aside and the last report stays', async () => {
  const { root, job } = project(PROBE);
  const report = path.join(root, 'out/inference.json');
  await orchestrator(root).infer(job);
  const before = fs.readFileSync(report, 'utf8');
  const other = Object.assign({}, job, { rows: job.rows.slice(0, 1) });
  await withEnv({ FAKE_TRECH_SWAP_MODEL: '1' }, () => assert.rejects(orchestrator(root).infer(other), /model low changed while the job was starting/));
  await assert.rejects(orchestrator(root, { trech: [process.execPath, '-e', 'process.exit(3)'] }).infer(other), /trech exit 3/);
  assert.equal(fs.readFileSync(report, 'utf8'), before);
  const kept = fs.readdirSync(path.join(root, 'out/runs')).filter((d) => d.endsWith('.failed'));
  assert.equal(kept.length, 2);
  assert.equal(JSON.parse(fs.readFileSync(path.join(root, 'out/runs', kept[0], INFERENCE_RUN_FILE), 'utf8')).status, 'failed');
  fs.rmSync(path.join(root, 'models/low.json'));
  await assert.rejects(orchestrator(root).infer(other), /model file models\/low\.json not found/);
});

test('trech-ml infer: inspect, dry run, exit codes and SIGTERM', async () => {
  const { root, file } = project(PROBE);
  const cli = (...args) => [CLI, ...args, '--json', '--root', root, '--store', path.join(root, 'store')];
  const trech = ['--trech', JSON.stringify(FAKE_TRECH)];
  eq(summarize(evaluate(file)).inferences.map((i) => [i.name, i.rows.length]), [['probe', 2]]);
  const dry = spawnSync(process.execPath, cli('infer', file, '--dry-run', ...trech), { encoding: 'utf8' });
  assert.equal(dry.status, 0, dry.stderr);
  const plan = JSON.parse(dry.stdout)[0];
  eq([plan.rows, plan.models.length, plan.command.slice(0, 3)], [2, 2, FAKE_TRECH.concat('run')]);
  assert.ok(!fs.existsSync(path.join(root, 'out')), 'a dry run writes nothing');

  // Cancelled before it ever finished: nothing is left behind.
  const child = spawn(process.execPath, cli('infer', file, ...trech), { env: Object.assign({}, process.env, { FAKE_TRECH_SLEEP_MS: '20000' }) });
  let stdout = '';
  await new Promise((resolve, reject) => {
    child.stdout.on('data', (chunk) => { stdout += chunk; if (/fake trech started/.test(stdout)) resolve(); });
    child.on('close', () => reject(new Error('ended early: ' + stdout)));
  });
  const closed = new Promise((resolve) => child.removeAllListeners('close').on('close', resolve));
  child.kill('SIGTERM');
  assert.equal(await closed, 130);
  eq(fs.readdirSync(path.join(root, 'out/runs')), []);
  assert.ok(!fs.existsSync(path.join(root, 'out/inference.json')));

  const pass = spawnSync(process.execPath, cli('infer', file, ...trech), { encoding: 'utf8' });
  assert.equal(pass.status, 0, pass.stderr + pass.stdout);
  eq(JSON.parse(pass.stdout.trim().split('\n').pop()).inferences.map((i) => [i.name, i.status]), [['probe', 'pass']]);
  write(root, 'ml/probe.inference.js', fs.readFileSync(file, 'utf8').replace('{top: 1}', '{top: 0.1}'));
  assert.equal(spawnSync(process.execPath, cli('infer', file, ...trech)).status, 1, 'missing its limit exits 1');
});
