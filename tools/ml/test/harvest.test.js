'use strict';
// node --test tools/ml/test/  (CTest: trech_ml_models_js)
// Harvest descriptions (TRECH_ML.defineHarvest) and `trech-ml harvest`, run against a fake trech.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const test = require('node:test');
const { spawn, spawnSync } = require('node:child_process');

const { evaluate, summarize, library } = require('../lib/load');
const { ModelStore } = require('../lib/store');
const { Orchestrator, harvestArgs, HARVEST_RUN_FILE, HARVEST_MANIFEST_FILE } = require('../lib/orchestrate');

// VM-realm objects have foreign prototypes; compare the JSON form of both sides.
const eq = (actual, expected, message) => assert.deepEqual(JSON.parse(JSON.stringify(actual)), JSON.parse(JSON.stringify(expected)), message);
const FAKE_TRECH = [process.execPath, path.join(__dirname, 'fake_trech.cjs')];
const CLI = path.join(__dirname, '..', 'bin', 'trech-ml.cjs');

function tmp() {
  return fs.mkdtempSync(path.join(os.tmpdir(), 'trech-ml-harvest-'));
}
function write(dir, name, text) {
  const file = path.join(dir, name);
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, text);
  return file;
}
function project(harvestBody) {
  const root = tmp();
  write(root, 'scenarios/probe.js', '// a scenario stand-in\n');
  const file = write(root, 'ml/probe.harvest.js', 'const h = TRECH_ML.defineHarvest(' + harvestBody + ');\n');
  return { root, file };
}
function orchestrator(root, events = [], signal = null) {
  return new Orchestrator(new ModelStore(path.join(root, 'store')), { root, trech: FAKE_TRECH, emit: (e) => events.push(e), signal });
}
function calls(log) {
  return fs.existsSync(log) ? fs.readFileSync(log, 'utf8').trim().split('\n').filter(Boolean).map((l) => JSON.parse(l)) : [];
}
const GRID = '{name: "probe", scenario: "scenarios/probe.js", output: "runs/probe", params: {temperature_k: [300, 350], mode: "fast", piston: [0.5, 1]}, seeds: [7], events: 50}';

test('defineHarvest expands a grid of scenario values and seeds into named, hashed runs', () => {
  const ml = library();
  const h = ml.defineHarvest({ name: 'probe', scenario: 's.js', params: { b: [1, 2], a: 'x', c: [[1, 2]] }, seeds: [3, 4] });
  assert.equal(h.runs.length, 4);
  assert.equal(h.output, 'build/harvest/probe');
  eq(h.runs.map((r) => r.name), ['probe-000', 'probe-001', 'probe-002', 'probe-003']);
  eq(h.runs.map((r) => [r.params.b, r.seed]), [[1, 3], [1, 4], [2, 3], [2, 4]], 'sorted keys, seeds fastest');
  eq(h.runs[0].params, { a: 'x', b: 1, c: [1, 2] }, 'a one-point axis passes an array as one value');
  eq(h.dirs, h.runs.map((r) => r.dir));
  assert.equal(new Set(h.runs.map((r) => r.run_hash)).size, 4);
  ml.reset();
  const again = ml.defineHarvest({ seeds: [3, 4], params: { c: [[1, 2]], a: 'x', b: [1, 2] }, scenario: 's.js', name: 'probe' });
  assert.equal(again.harvest_hash, h.harvest_hash, 'key order does not change the harvest hash');
  eq(again.runs.map((r) => r.run_hash), h.runs.map((r) => r.run_hash));
  ml.reset();
  const moved = ml.defineHarvest({ name: 'probe', scenario: 's.js', params: { b: [2, 1], a: 'x', c: [[1, 2]] }, seeds: [3, 4] });
  assert.equal(moved.runs.find((r) => r.params.b === 1 && r.seed === 3).run_hash, h.runs[0].run_hash,
    'a run hash names the run, not its position in the grid');
  for (const [spec, pattern] of [
    [{ name: 'p', scenario: 's.js', params: { a: [] } }, /empty axis/],
    [{ name: 'p', scenario: 's.js', seeds: [1, 1] }, /seeds repeat/],
    [{ name: 'p', scenario: 's.js', seeds: [-1] }, /non-negative integers/],
    [{ name: 'p', scenario: 's.js', params: { 'bad name': 1 } }, /invalid scenario value name/],
    [{ name: 'p', scenario: 's.js', params: { a: [NaN] } }, /JSON cannot carry/],
    [{ name: 'p', scenario: 's.js', runs: 3 }, /unknown key 'runs'/],
    [{ name: 'p' }, /scenario must be/],
    [{ name: 'p', scenario: 's.js', params: { a: Array.from({ length: 70 }, (_, i) => i), b: Array.from({ length: 70 }, (_, i) => i) } }, /expands to 4900 runs/]
  ]) {
    ml.reset();
    assert.throws(() => ml.defineHarvest(spec), pattern);
  }
});

test('a definition file can harvest and train on the harvested directories', () => {
  const dir = tmp();
  const file = write(dir, 'both.harvest.js', `const h = TRECH_ML.defineHarvest({name: "grid", scenario: "s.js", params: {x: [1, 2, 3, 4]}});
TRECH_ML.defineModel({name: "fit", inputs: ["x"], outputs: ["y"], structure: {family: "linear"},
  training: {runs: h.dirs.slice(0, 3), validationRuns: h.dirs.slice(3)}});`);
  const loaded = evaluate(file);
  assert.ok(loaded.ok, JSON.stringify(loaded.errors));
  eq(loaded.definitions[0].training.runs, ['build/harvest/grid/grid-000', 'build/harvest/grid/grid-001', 'build/harvest/grid/grid-002']);
  const summary = summarize(loaded);
  assert.equal(summary.harvests.length, 1);
  assert.equal(summary.harvests[0].runs.length, 4);
});

test('trech-ml harvest runs every grid point with provenance, then resumes instead of rerunning', async () => {
  const { root, file } = project(GRID);
  const log = path.join(root, 'trech.log');
  process.env.FAKE_TRECH_LOG = log;
  try {
    const loaded = evaluate(file);
    const h = loaded.harvests[0];
    const events = [];
    const manifest = await orchestrator(root, events).harvest(h, { sourceFile: 'ml/probe.harvest.js' });
    assert.equal(manifest.status, 'complete');
    assert.equal(manifest.ran, 4);
    assert.equal(calls(log).length, 4);
    const first = calls(log)[0];
    eq(first.slice(0, 2), ['run', path.join(root, 'scenarios/probe.js')]);
    assert.ok(first.includes('--param') && first.includes('mode="fast"') && first.includes('piston=0.5') && first.includes('temperature_k=300'));
    assert.equal(first[first.indexOf('--events') + 1], '50');
    for (const run of h.runs) {
      const marker = JSON.parse(fs.readFileSync(path.join(root, run.dir, HARVEST_RUN_FILE), 'utf8'));
      assert.equal(marker.run_hash, run.run_hash);
      assert.equal(marker.harvest, 'probe');
      assert.match(marker.config_hash, /^[0-9a-f]{16}$/);
      assert.match(marker.scenario_sha256, /^sha256:[0-9a-f]{64}$/);
      eq(JSON.parse(fs.readFileSync(path.join(root, run.dir, 'scores.json'), 'utf8')).params, run.params);
      assert.equal(marker.status, 'complete');
      assert.ok(marker.command.includes(path.join(root, run.dir)), 'trech wrote into the final directory');
    }
    const onDisk = JSON.parse(fs.readFileSync(path.join(root, 'runs/probe', HARVEST_MANIFEST_FILE), 'utf8'));
    assert.equal(onDisk.status, 'complete');
    assert.equal(onDisk.definition_file, 'ml/probe.harvest.js');
    assert.equal(new Set(onDisk.runs.map((r) => r.config_hash)).size, 4, 'each run records its own configuration');
    assert.ok(events.some((e) => e.event === 'harvested') && events.some((e) => e.event === 'harvest_done'));

    // Same description and scenario: every run is reused, nothing runs.
    const again = await orchestrator(root).harvest(h);
    assert.equal(again.reused, 4);
    assert.equal(again.ran, 0);
    assert.equal(calls(log).length, 4);

    // An edited grid (one more temperature) runs only the new points; a run moved to a new
    // index is still reused because its run hash names it.
    const ml = library();
    const wider = ml.defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe',
      params: { temperature_k: [300, 325, 350], mode: 'fast', piston: [0.5, 1] }, seeds: [7], events: 50 });
    const grown = await orchestrator(root).harvest(wider);
    eq([grown.ran, grown.reused], [2, 4], 'only the two new points run');
    assert.equal(calls(log).length, 6);
    eq(grown.runs.filter((r) => r.relocated_from).map((r) => [r.relocated_from, r.name]),
      [['probe-001', 'probe-002'], ['probe-002', 'probe-003'], ['probe-003', 'probe-005']], 'renumbered runs move to their new names');
    for (const run of wider.runs) {
      const marker = JSON.parse(fs.readFileSync(path.join(root, run.dir, HARVEST_RUN_FILE), 'utf8'));
      assert.equal(marker.run_hash, run.run_hash, run.name + ' holds its own run');
      eq(JSON.parse(fs.readFileSync(path.join(root, run.dir, 'scores.json'), 'utf8')).params, run.params);
    }
    assert.ok(!fs.existsSync(path.join(root, 'runs/probe/.relocate')));
    eq(grown.stale, []);
    // Shrinking the grid back keeps the extra runs on disk and lists them as stale.
    const back = await orchestrator(root).harvest(h);
    eq([back.ran, back.reused], [0, 4]);
    // Wanted again: (piston 0.5, 350) moved back from probe-002 to probe-001, so the 325 K run
    // that held probe-001 moved to stale/ rather than being overwritten.
    eq(back.stale.map((d) => d.replace(/-[0-9a-f]{8}$/, '')), ['runs/probe/probe-004', 'runs/probe/stale/probe-001']);
    for (const d of back.stale) assert.equal(JSON.parse(fs.readFileSync(path.join(root, d, 'scores.json'), 'utf8')).params.temperature_k, 325);

    // A changed scenario reruns everything (its bytes are part of the identity).
    fs.appendFileSync(path.join(root, 'scenarios/probe.js'), '// edited\n');
    const rerun = await orchestrator(root).harvest(h);
    assert.equal(rerun.ran, 4);
  } finally {
    delete process.env.FAKE_TRECH_LOG;
  }
});

test('resume reruns a run whose included or read files changed, not only its scenario', async () => {
  const root = tmp();
  write(root, 'scenarios/lib/material.js', 'const K = 1;\n');
  write(root, 'scenarios/table.json', '{"k": 1}\n');
  write(root, 'scenarios/probe.js', 'TRECH_INCLUDE("lib/material.js");\nconst t = TRECH_READ_JSON("table.json");\n');
  const ml = library();
  const h = ml.defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe', params: { a: [1, 2] }, seeds: [7] });
  const log = path.join(root, 'trech.log');
  process.env.FAKE_TRECH_LOG = log;
  try {
    const first = await orchestrator(root).harvest(h);
    eq([first.ran, first.reused], [2, 0]);
    const marker = JSON.parse(fs.readFileSync(path.join(root, h.runs[0].dir, HARVEST_RUN_FILE), 'utf8'));
    eq(marker.scenario_sources.sources.map((s) => s.path), ['probe.js', 'lib/material.js'], 'the marker keeps the evaluated sources');
    eq(marker.scenario_sources.data.map((s) => s.path), ['table.json']);

    const same = await orchestrator(root).harvest(h);
    eq([same.ran, same.reused], [0, 2]);
    eq(same.runs.map((r) => r.source_check), ['sources', 'sources']);

    // Only an included file changed: the scenario's own bytes are the same, yet every run reruns.
    fs.appendFileSync(path.join(root, 'scenarios/lib/material.js'), 'const K2 = 2;\n');
    const events = [];
    const included = await orchestrator(root, events).harvest(h);
    eq([included.ran, included.reused], [2, 0]);
    eq(included.runs.map((r) => r.rerun_because), ['lib/material.js changed', 'lib/material.js changed']);
    assert.ok(events.some((e) => e.event === 'progress' && /rerun: lib\/material\.js changed/.test(e.message)));

    // A data file the scenario reads counts too; touching it with the same bytes does not.
    fs.writeFileSync(path.join(root, 'scenarios/table.json'), '{"k": 1}\n');
    eq([(await orchestrator(root).harvest(h)).ran], [0], 'same bytes: reused');
    fs.writeFileSync(path.join(root, 'scenarios/table.json'), '{"k": 2}\n');
    const data = await orchestrator(root).harvest(h);
    eq([data.ran, data.runs[0].rerun_because], [2, 'table.json changed']);
    assert.equal(calls(log).length, 6);

    // Runs from an engine that records no sources fall back to the scenario's bytes.
    fs.rmSync(path.join(root, 'runs'), { recursive: true });
    process.env.FAKE_TRECH_NO_SOURCES = '1';
    await orchestrator(root).harvest(h);
    delete process.env.FAKE_TRECH_NO_SOURCES;
    fs.appendFileSync(path.join(root, 'scenarios/lib/material.js'), 'const K3 = 3;\n');
    const old = await orchestrator(root).harvest(h);
    eq([old.ran, old.reused], [0, 2]);
    eq(old.runs.map((r) => r.source_check), ['scenario_bytes', 'scenario_bytes']);
  } finally {
    delete process.env.FAKE_TRECH_LOG;
    delete process.env.FAKE_TRECH_NO_SOURCES;
  }
});

test('resume reruns a run whose engine, loaded model or PubChem record changed', async () => {
  const root = tmp();
  write(root, 'scenarios/probe.js', '// models and PubChem come from the config and the cache\n');
  write(root, 'models/m.json', '{"w": 1}\n');
  write(root, 'models/net.pt', 'module bytes');
  write(root, 'models/net.pt.io.json', '{"inputs": ["x"]}\n');
  write(root, 'data/pubchem/water.json', '{"cid": 962}\n');
  // The engine is a copy of the fake, so the test can change its bytes.
  const engineScript = write(root, 'engine/trech.cjs', fs.readFileSync(FAKE_TRECH[1], 'utf8'));
  const trech = [process.execPath, engineScript];
  const run = (options = {}, events = []) => new Orchestrator(new ModelStore(path.join(root, 'store')),
    Object.assign({ root, trech, emit: (e) => events.push(e) }, options));
  const ml = library();
  const h = ml.defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe', params: { a: [1, 2] }, seeds: [7] });
  const log = path.join(root, 'trech.log');
  Object.assign(process.env, { FAKE_TRECH_LOG: log, FAKE_TRECH_PUBCHEM: 'water',
    FAKE_TRECH_MODELS: JSON.stringify([{ name: 'm', path: 'models/m.json' }, { name: 'net', path: 'models/net.pt' }]) });
  try {
    const first = await run().harvest(h);
    eq([first.ran, first.reused], [2, 0]);
    eq(first.engine.files.map((f) => f.path), [process.execPath, engineScript], 'the manifest names the engine files');
    const marker = JSON.parse(fs.readFileSync(path.join(root, h.runs[0].dir, HARVEST_RUN_FILE), 'utf8'));
    eq(marker.inputs.models.map((m) => [m.path, !!m.io_sidecar_sha256]), [['models/m.json', false], ['models/net.pt', true]]);
    eq(marker.inputs.pubchem.map((r) => r.file), ['water.json']);
    eq(marker.engine, first.engine);

    const same = await run().harvest(h);
    eq([same.ran, same.reused], [0, 2]);
    eq(same.runs[0].inputs_checked, { engine: true, models: 2, pubchem: 1, environment: true });

    // Each input outside the scenario sources: a changed byte reruns and says which input.
    const rerunBecause = async (change, expected) => {
      change();
      const events = [];
      const result = await run({}, events).harvest(h);
      eq([result.ran, result.reused], [2, 0], expected);
      eq(result.runs.map((r) => r.rerun_because), [expected + ' changed', expected + ' changed']);
      assert.ok(events.some((e) => e.event === 'progress' && e.message.includes('rerun: ' + expected + ' changed')));
    };
    await rerunBecause(() => write(root, 'models/m.json', '{"w": 2}\n'), 'model models/m.json');
    await rerunBecause(() => write(root, 'models/net.pt.io.json', '{"inputs": ["y"]}\n'), 'model sidecar models/net.pt.io.json');
    await rerunBecause(() => write(root, 'data/pubchem/water.json', '{"cid": 962, "x": 1}\n'), 'PubChem record water.json');
    await rerunBecause(() => fs.appendFileSync(engineScript, '// rebuilt\n'), 'the trech engine (' + engineScript + ')');
    // Rewriting a file with the same bytes is not a change.
    write(root, 'models/m.json', '{"w": 2}\n');
    eq([(await run().harvest(h)).ran], [0]);

    // A deleted model is a change too; restoring it brings the run back only after a rerun.
    fs.rmSync(path.join(root, 'models/m.json'));
    process.env.FAKE_TRECH_MODELS = JSON.stringify([{ name: 'net', path: 'models/net.pt' }]);
    const missing = await run().harvest(h);
    eq(missing.runs.map((r) => r.rerun_because), ['model models/m.json changed', 'model models/m.json changed']);

    // --reuse-engine-change keeps runs of an older engine and marks them.
    fs.appendFileSync(engineScript, '// rebuilt again\n');
    const kept = await run({ reuseAcrossEngine: true }).harvest(h);
    eq([kept.ran, kept.reused], [0, 2]);
    eq(kept.runs.map((r) => r.engine_changed), [true, true]);
    assert.equal(calls(log).length, 12);
  } finally {
    for (const key of ['FAKE_TRECH_LOG', 'FAKE_TRECH_PUBCHEM', 'FAKE_TRECH_MODELS']) delete process.env[key];
  }
});

test('a harvest refuses foreign directories and keeps a failed run for inspection', async () => {
  const { root, file } = project(GRID);
  const h = evaluate(file).harvests[0];
  write(root, h.runs[0].dir + '/notes.txt', 'someone else\'s run');
  await assert.rejects(orchestrator(root).harvest(h), /exists and is not a run of this harvest/);
  assert.ok(fs.existsSync(path.join(root, h.runs[0].dir, 'notes.txt')), 'the foreign directory is untouched');
  fs.rmSync(path.join(root, h.runs[0].dir), { recursive: true });

  const ml = library();
  const seeds = ml.defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe', params: { a: 1 }, seeds: [1, 2, 3] });
  process.env.FAKE_TRECH_FAIL_SEED = '2';
  try {
    await assert.rejects(orchestrator(root).harvest(seeds), /probe-001 failed \(trech exit 9\)/);
  } finally {
    delete process.env.FAKE_TRECH_FAIL_SEED;
  }
  assert.ok(fs.existsSync(path.join(root, seeds.runs[0].dir, HARVEST_RUN_FILE)), 'the finished run is kept');
  assert.ok(fs.existsSync(path.join(root, seeds.runs[1].dir + '.failed', 'progress.txt')), 'the failed run is kept as .failed');
  assert.equal(JSON.parse(fs.readFileSync(path.join(root, seeds.runs[1].dir + '.failed', HARVEST_RUN_FILE), 'utf8')).status, 'failed');
  assert.ok(!fs.existsSync(path.join(root, seeds.runs[1].dir)));
  assert.ok(!fs.existsSync(path.join(root, seeds.runs[2].dir)), 'the harvest stops at the failure');
  const manifest = JSON.parse(fs.readFileSync(path.join(root, 'runs/probe', HARVEST_MANIFEST_FILE), 'utf8'));
  assert.equal(manifest.status, 'failed');
  eq(manifest.runs.map((r) => r.status), ['ran', 'failed']);
});

test('a run left unfinished by a crash (marker still running) is run again, not refused', async () => {
  const { root, file } = project(GRID);
  const h = evaluate(file).harvests[0];
  write(root, h.runs[0].dir + '/' + HARVEST_RUN_FILE, JSON.stringify({ harvest: 'probe', status: 'running', run_hash: h.runs[0].run_hash }));
  write(root, h.runs[0].dir + '/half_written.jsonl', '{');
  const manifest = await orchestrator(root).harvest(h);
  eq([manifest.ran, manifest.reused], [4, 0]);
  assert.ok(!fs.existsSync(path.join(root, h.runs[0].dir, 'half_written.jsonl')), 'the unfinished run restarts clean');
});

test('trech-ml harvest --dry-run prints the trech commands and runs nothing', () => {
  const { root, file } = project(GRID);
  const result = spawnSync(process.execPath, [CLI, 'harvest', file, '--dry-run', '--json', '--root', root,
    '--store', path.join(root, 'store'), '--trech', JSON.stringify(FAKE_TRECH)], { encoding: 'utf8' });
  assert.equal(result.status, 0, result.stderr);
  const plan = JSON.parse(result.stdout.trim());
  assert.equal(plan[0].runs.length, 4);
  const h = evaluate(file).harvests[0];
  eq(plan[0].runs[0].command, FAKE_TRECH.concat(harvestArgs(h, h.runs[0], { scenario: path.join(root, 'scenarios/probe.js'),
    output: path.join(root, h.runs[0].dir) })));
  assert.ok(!fs.existsSync(path.join(root, 'runs')), 'a dry run creates nothing');
});

test('trech-ml harvest exits 130 on SIGTERM, stops trech, removes the unfinished run and keeps finished ones', async () => {
  const { root, file } = project('{name: "probe", scenario: "scenarios/probe.js", output: "runs/probe", params: {a: 1}, seeds: [1, 2, 3]}');
  const child = spawn(process.execPath, [CLI, 'harvest', file, '--json', '--root', root, '--store', path.join(root, 'store'),
    '--trech', JSON.stringify(FAKE_TRECH)], { env: Object.assign({}, process.env, { FAKE_TRECH_SLEEP_MS: '20000', FAKE_TRECH_SLEEP_SEED: '2' }) });
  let stdout = '';
  const started = Date.now();
  const code = await new Promise((resolve) => {
    child.stdout.on('data', (chunk) => {
      stdout += chunk;
      if (stdout.includes('fake trech started') && !child.killed) child.kill('SIGTERM');
    });
    child.on('close', resolve);
  });
  assert.equal(code, 130, stdout);
  assert.ok(Date.now() - started < 15000, 'the held trech was stopped, not waited for');
  const last = JSON.parse(stdout.trim().split('\n').pop());
  assert.equal(last.event, 'cancelled');
  assert.match(last.message, /cancelled during probe-001; 1 run\(s\) finished/);
  const h = evaluate(file).harvests[0];
  assert.ok(fs.existsSync(path.join(root, h.runs[0].dir, HARVEST_RUN_FILE)), 'the finished run is kept');
  assert.ok(!fs.existsSync(path.join(root, h.runs[1].dir)), 'the unfinished run is removed');
  const manifest = JSON.parse(fs.readFileSync(path.join(root, 'runs/probe', HARVEST_MANIFEST_FILE), 'utf8'));
  assert.equal(manifest.status, 'cancelled');
  eq(manifest.runs.map((r) => r.status), ['ran', 'cancelled']);
  // A cancelled harvest resumes: the finished run is reused, the rest run.
  const resumed = await orchestrator(root).harvest(h);
  eq([resumed.reused, resumed.ran, resumed.status], [1, 2, 'complete']);
});

test('an aborted signal before a run starts cancels the harvest without running trech', async () => {
  const { root, file } = project(GRID);
  const controller = new AbortController();
  controller.abort();
  const h = evaluate(file).harvests[0];
  await assert.rejects(orchestrator(root, [], controller.signal).harvest(h), (error) => error.code === 'cancelled');
  assert.ok(!fs.existsSync(path.join(root, h.runs[0].dir)));
});

// Runs `body` with these environment variables set, then restores them.
async function withEnv(values, body) {
  const before = Object.fromEntries(Object.keys(values).map((k) => [k, process.env[k]]));
  Object.assign(process.env, values);
  try { return await body(); } finally {
    for (const [k, v] of Object.entries(before)) if (v === undefined) delete process.env[k]; else process.env[k] = v;
  }
}
const eight = (root) => library().defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe', params: { a: [1, 2, 3, 4] }, seeds: [1, 2] });
function parallel(root, jobs, events = [], signal = null) {
  return new Orchestrator(new ModelStore(path.join(root, 'store')), { root, trech: FAKE_TRECH, emit: (e) => events.push(e), signal, jobs });
}

test('--jobs runs grid points at the same time, never more than asked, with the serial results', async () => {
  const { root } = project(GRID);
  const serialRoot = project(GRID).root;
  const h = eight(root);
  const gate = path.join(root, 'gate');
  fs.mkdirSync(gate);
  const events = [];
  const manifest = await withEnv({ FAKE_TRECH_BARRIER: gate + '|3' }, () => parallel(root, 3, events).harvest(h));
  eq([manifest.ran, manifest.reused, manifest.status, manifest.jobs], [8, 0, 'complete', 3]);
  const alive = fs.readFileSync(path.join(gate, 'alive.log'), 'utf8').trim().split('\n').map(Number);
  assert.equal(Math.max(...alive), 3, 'three runs were alive together, and never four');
  eq(manifest.runs.map((r) => r.name), h.runs.map((r) => r.name), 'the manifest keeps grid order');
  eq(events.filter((e) => e.event === 'progress').map((e) => e.total), Array(8).fill(8));
  const serial = await parallel(serialRoot, 1).harvest(h);
  eq(manifest.runs.map((r) => r.config_hash), serial.runs.map((r) => r.config_hash));
  for (const run of h.runs)
    assert.equal(fs.readFileSync(path.join(root, run.dir, 'scores.json'), 'utf8'), fs.readFileSync(path.join(serialRoot, run.dir, 'scores.json'), 'utf8'));
  // Either run resumes the other way round.
  eq([(await parallel(root, 1).harvest(h)).reused, (await parallel(serialRoot, 4).harvest(h)).reused], [8, 8]);
  // One at a time, the barrier for two never opens: the overlap above was real.
  const alone = project(GRID).root;
  fs.mkdirSync(path.join(alone, 'gate'));
  const pair = library().defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe', seeds: [1, 2] });
  await withEnv({ FAKE_TRECH_BARRIER: path.join(alone, 'gate') + '|2|400' }, () => assert.rejects(parallel(alone, 1).harvest(pair), /trech exit 8/));
  for (const bad of [0, 1.5, -2, 1000, NaN]) assert.throws(() => parallel(root, bad), /jobs must be a whole number/);
});

test('a failed run beside others stops new ones, and the ones already running finish and are kept', async () => {
  const { root } = project(GRID);
  const h = library().defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe', seeds: [1, 2, 3, 4] });
  // Seed 1 holds for a second; seed 2 fails at once beside it.
  await withEnv({ FAKE_TRECH_SLEEP_MS: '1000', FAKE_TRECH_SLEEP_SEED: '1', FAKE_TRECH_FAIL_SEED: '2' },
    () => assert.rejects(parallel(root, 2).harvest(h), /probe-001 failed \(trech exit 9\)/));
  const manifest = JSON.parse(fs.readFileSync(path.join(root, 'runs/probe', HARVEST_MANIFEST_FILE), 'utf8'));
  eq([manifest.status, manifest.runs.map((r) => [r.name, r.status])], ['failed', [['probe-000', 'ran'], ['probe-001', 'failed']]]);
  assert.ok(!fs.existsSync(path.join(root, h.runs[2].dir)), 'no run started after the failure');
  const resumed = await parallel(root, 2).harvest(h);
  eq([resumed.reused, resumed.ran, resumed.status], [1, 3, 'complete']);
});

test('a directory that is not a run of the harvest is refused only after the runs beside it finish', async () => {
  const { root } = project(GRID);
  const h = library().defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe', seeds: [1, 2, 3] });
  write(root, h.runs[1].dir + '/notes.txt', 'mine');
  await withEnv({ FAKE_TRECH_SLEEP_MS: '300' }, () => assert.rejects(parallel(root, 3).harvest(h), /is not a run of this harvest/));
  assert.equal(fs.readFileSync(path.join(root, h.runs[1].dir, 'notes.txt'), 'utf8'), 'mine');
  const manifest = JSON.parse(fs.readFileSync(path.join(root, 'runs/probe', HARVEST_MANIFEST_FILE), 'utf8'));
  eq([manifest.status, manifest.runs.map((r) => [r.name, r.status])], ['failed', [['probe-000', 'ran']]]);
});

test('cancelling a parallel harvest stops every running trech and removes their directories', async () => {
  const { root, file } = project('{name: "probe", scenario: "scenarios/probe.js", output: "runs/probe", params: {a: 1}, seeds: [1, 2, 3, 4]}');
  const child = spawn(process.execPath, [CLI, 'harvest', file, '--json', '--jobs', '3', '--root', root, '--store', path.join(root, 'store'),
    '--trech', JSON.stringify(FAKE_TRECH)], { env: Object.assign({}, process.env, { FAKE_TRECH_SLEEP_MS: '20000' }) });
  let stdout = '';
  const started = Date.now();
  const code = await new Promise((resolve) => {
    child.stdout.on('data', (chunk) => {
      stdout += chunk;
      if (stdout.split('fake trech started').length === 4 && !child.killed) child.kill('SIGTERM');
    });
    child.on('close', resolve);
  });
  assert.equal(code, 130, stdout);
  assert.ok(Date.now() - started < 15000, 'the held runs were stopped, not waited for');
  assert.match(JSON.parse(stdout.trim().split('\n').pop()).message, /cancelled during probe-000, probe-001, probe-002; 0 run\(s\) finished/);
  const h = evaluate(file).harvests[0];
  for (const run of h.runs) assert.ok(!fs.existsSync(path.join(root, run.dir)), run.name + ' left nothing behind');
  const usage = spawnSync(process.execPath, [CLI, 'harvest', file, '--jobs', 'many', '--root', root], { encoding: 'utf8' });
  assert.equal(usage.status, 64, usage.stderr);
});

test('resume reruns when an environment variable that changes results changed', async () => {
  const { root } = project(GRID);
  write(root, 'fields/f.json', '{"w": 1}\n');
  write(root, 'fields/notes.txt', 'ignored');
  const h = library().defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe', seeds: [1] });
  const because = async (env, events = []) => { const m = await withEnv(env, () => parallel(root, 2, events).harvest(h)); return m.reused ? 'reused' : m.runs[0].rerun_because || 'ran'; };
  const clean = { TRECH_COMPUTE_BUDGET: '', TRECH_FIELD_MODELS: '', TRECH_JS_ENGINE: '' };
  const events = [];
  assert.equal(await because(clean, events), 'ran');
  assert.ok(events.some((e) => e.event === 'warning' && /TRECH_COMPUTE_BUDGET is not set/.test(e.message)), 'parallel runs with an unpinned budget say so');
  const pinned = Object.assign({}, clean, { TRECH_COMPUTE_BUDGET: '{"gflops": 300}' });
  const quiet = [];
  assert.equal(await because(pinned, quiet), 'the environment (TRECH_COMPUTE_BUDGET) changed');
  assert.ok(!quiet.some((e) => e.event === 'warning'));
  assert.equal(await because(pinned), 'reused');
  const fields = Object.assign({}, pinned, { TRECH_FIELD_MODELS: 'fields' });
  assert.equal(await because(fields), 'the environment (TRECH_FIELD_MODELS) changed');
  write(root, 'fields/notes.txt', 'still ignored');
  assert.equal(await because(fields), 'reused');
  write(root, 'fields/f.json', '{"w": 2}\n');
  assert.equal(await because(fields), 'the environment (TRECH_FIELD_MODELS) changed', 'the same path with other bytes');
  // A marker from before the environment was recorded is reused as it was.
  const marker = path.join(root, h.runs[0].dir, HARVEST_RUN_FILE);
  const old = JSON.parse(fs.readFileSync(marker, 'utf8'));
  delete old.environment;
  fs.writeFileSync(marker, JSON.stringify(old));
  assert.equal(await because(clean), 'reused');
});
