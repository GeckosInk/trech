#!/usr/bin/env node
'use strict';
// node tools/ml/test/infer_engine.cjs <trech>      (CTest: trech_ml_inference_engine)
// `trech-ml infer` on the real engine: the committed observer job meets its Geant4 references, an
// unchanged job is reused, and rows the model cannot vouch for are reported as such. Trajectories
// are checked against states worked out by hand and against the exact solution of a conduction
// network, groups against the NumPy reference of the hierarchy fixture.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const { evaluate } = require('../lib/load');
const { ModelStore } = require('../lib/store');
const { Orchestrator } = require('../lib/orchestrate');

const root = path.resolve(__dirname, '../../..');
const output = fs.mkdtempSync(path.join(os.tmpdir(), 'trech-ml-infer-engine-'));

async function main() {
  const job = Object.assign({}, evaluate(path.join(root, 'ml/inferences/observer_held_out.inference.js')).inferences[0], { output });
  const orchestrator = new Orchestrator(new ModelStore(path.join(output, 'store')), { root, trech: path.resolve(process.argv[2]) });
  const report = await orchestrator.infer(job);
  assert.equal(report.status, 'pass', JSON.stringify(report.grades));
  assert.deepEqual([report.summary.rows, report.summary.incomplete, report.run.reused], [32, 0, false]);
  assert.match(report.run.config_hash, /^[0-9a-f]{16}$/);
  // The references never reach the engine.
  const prepared = fs.readFileSync(path.resolve(root, report.run.dir, 'job.json'), 'utf8');
  assert.ok(!/reference|uncollided_fraction/.test(prepared));
  const again = await orchestrator.infer(job);
  assert.equal(again.run.reused, true);
  assert.deepEqual(again.rows, report.rows);

  // A photon energy far outside the training range is flagged; a row without it is not predicted.
  const row = job.rows[0].inputs;
  const { photon_energy_kev: _, ...without } = row;
  const odd = await orchestrator.infer(Object.assign({}, job, { name: 'odd', output: path.join(output, 'odd'), max_rmse: {},
    rows: [{ index: 0, inputs: row }, { index: 1, inputs: Object.assign({}, row, { photon_energy_kev: 5000 }) }, { index: 2, inputs: without }] }));
  assert.deepEqual(odd.rows[0].predicted, report.rows[0].predicted, 'a row does not depend on the rows beside it');
  assert.deepEqual(odd.rows.map((r) => r.extrapolating), [[], ['particle_observer'], []]);
  assert.deepEqual(odd.rows[2].not_run, { particle_observer: ['photon_energy_kev'] });
  assert.deepEqual(odd.rows[2].predicted, {});
  assert.deepEqual([odd.summary.incomplete, odd.summary.extrapolating, odd.status], [1, 1, 'ungated']);
  await trajectories(orchestrator);
  await groups(orchestrator);
  console.log('inference job checks passed: uncollided RMSE ' + report.grades.uncollided_fraction.rmse.toPrecision(3));
}

// Evaluate the jobs of a JavaScript text; `path` values in it are absolute.
function jobsOf(name, source) {
  const file = path.join(output, name + '.inference.js');
  fs.writeFileSync(file, source);
  const loaded = evaluate(file);
  assert.ok(loaded.ok, JSON.stringify(loaded.errors));
  return loaded.inferences;
}
// A linear model of known weights, trained (it says) within `radius` of zero.
function linear(name, inputs, out, weights, radius) {
  const file = path.join(output, name + '.json');
  fs.writeFileSync(file, JSON.stringify({ model: 'generic_surrogate_v1', input_features: inputs, output_features: [out],
    input_domain: { standardized_radius: inputs.map(() => radius) }, layers: [{ weights: [weights], bias: [0], activation: 'none' }] }));
  return JSON.stringify({ path: file, name, scale: 'meso' });
}
const near = (a, b, tolerance, what) => a.forEach((v, i) => assert.ok(Math.abs(v - b[i]) <= tolerance * Math.max(1, Math.abs(b[i])), what + '[' + i + ']: ' + v + ' instead of ' + b[i]));

async function trajectories(orchestrator) {
  const relax = linear('relax', ['t', 'bath'], 'd_t_dt', [-0.1, 0.1], 1000), swap = linear('swap', ['a_t', 'b_t'], 'd_t_dt', [-0.05, 0.05], 1000);
  const [one, both] = jobsOf('steps', `
    TRECH_ML.defineInference({ name: "one", output: ${JSON.stringify(path.join(output, 'one'))}, models: [${relax}], trajectories: [
      { id: "held", state: { t: [10, 20] }, inputs: { bath: 0 }, dt: 2, steps: 5, record: 2, reference: { t: [[5, [1, null]]] } },
      { id: "driven", state: { t: 10 }, drives: { bath: [0, 0, 50, 50] }, dt: 1, steps: 4, record: 1 },
      { id: "far", state: { t: [990, 0] }, inputs: { bath: 1000 }, drives: { unused: [1, 2, 3] }, dt: 60, steps: 3, record: 1, reference: { t: [[1, [0, null]], [3, [0, null]]] } },
      { id: "starved", state: { t: 1 }, dt: 1, steps: 2, reference: { t: [[2, 1]] } }] });
    TRECH_ML.defineInference({ name: "both", output: ${JSON.stringify(path.join(output, 'both'))}, fields: { t: { symmetry: "antisymmetric", max: 28 } },
      models: [Object.assign(${swap}, { on: "pairs" }), ${relax}],
      trajectories: [{ state: { t: [10, 20, 30] }, inputs: { bath: [0, 5, 0] }, links: [[0, 1], [1, 2]], dt: 1, steps: 3, record: 1 }] });`);
  const r = await orchestrator.infer(one);
  const [held, driven, far, starved] = r.rows;
  assert.deepEqual(held.points.map((p) => p.step), [2, 4, 5]);
  held.points.forEach((p) => near(p.state.t, [10 * 0.8 ** p.step, 20 * 0.8 ** p.step], 1e-14, 'held step ' + p.step));
  let t = 10;
  near(driven.points.map((p) => p.state.t[0]), [0, 0, 50, 50].map((bath) => (t += 0.1 * (bath - t))), 1e-14, 'driven');
  // 990 → 1050 leaves the range (1000) for the second step on; the reference of step 1 is still in range.
  assert.deepEqual([far.left_range.relax.first_step, far.left_range.relax.steps, far.extrapolating], [2, 2, ['relax']]);
  assert.deepEqual(far.points.map((p) => p.extrapolating.length), [0, 1, 1]);
  assert.deepEqual([starved.not_run, starved.points, starved.steps_done], [{ relax: ['bath'] }, [], 0]);
  // graded: held step 5 (one null left out), far steps 1 and 3; the starved reference is missing.
  assert.deepEqual([r.grades.t.references, r.grades.t.graded, r.grades.t.in_domain.rows, r.grades.t.extrapolating.rows, r.summary.incomplete], [4, 3, 2, 1, 1]);
  assert.deepEqual(r.grades.t.by_time.map((b) => [b.time, b.values]), [[10, 1], [60, 1], [180, 1]]);

  const b = await orchestrator.infer(both);
  let state = [10, 20, 30];
  b.rows[0].points.forEach((p) => {
    const [x, y, z] = state, flow = [0.05 * (y - x), 0.05 * (z - y)];
    state = [x + flow[0], y - flow[0] + flow[1], z - flow[1]].map((v) => Math.min(28, v)).map((v, i) => v + 0.1 * ([0, 5, 0][i] - v));
    near(p.state.t, state, 1e-14, 'pairs then elements, step ' + p.step);
  });

  // The committed conduction jobs: the exact solution is worked out in the job file, not in the engine.
  const furnace = evaluate(path.join(root, 'ml/inferences/furnace_conduction_rollout.inference.js')).inferences;
  const run = (name) => orchestrator.infer(Object.assign({}, furnace.find((j) => j.name === name), { output: path.join(output, name) }));
  const laws = await run('pair_laws_7s5');
  assert.equal(laws.status, 'pass', JSON.stringify(laws.grades.temperature_k));
  // The learned step holds at 60 s too, and its error shrinks as the load evens out: its first
  // version met the limit after one step and diverged after ten.
  const passes = await run('message_passing_60s');
  assert.equal(passes.status, 'pass', JSON.stringify(passes.grades.temperature_k));
  const byTime = passes.grades.temperature_k.by_time;
  assert.ok(byTime[byTime.length - 1].rmse < byTime[0].rmse, JSON.stringify(byTime));
  // Overshooting laws end where none was trained: those pairs are left alone, and the report says so.
  const wild = await run('pair_laws_60s');
  assert.equal(wild.status, 'fail');
  assert.ok(wild.rows.every((row) => row.uncovered && row.uncovered.first_step > 1) && wild.grades.temperature_k.extrapolating.rows > 0);
  for (const row of laws.rows.concat(passes.rows)) {
    const total = (p) => p.state.temperature_k.reduce((sum, v) => sum + v, 0);
    row.points.forEach((p) => near([total(p)], [total(row.points[0])], 1e-12, 'heat of ' + row.id + ' at step ' + p.step));
  }
}

async function groups(orchestrator) {
  const dir = path.join(root, 'tests/fixtures/ml_group_hierarchy');
  const { cases } = JSON.parse(fs.readFileSync(path.join(dir, 'expected.json'), 'utf8'));
  const levels = [['cell', 'nano'], ['block', 'micro'], ['system', 'meso']].map(([name, scale]) => ({ name, scale, path: path.join(dir, name + '.json') }));
  const row = (c) => ({ features: c.features, positions: c.positions, context: c.context, reference: { energy: c.levels[2].features[0][0] } });
  const [lift] = jobsOf('lift', 'TRECH_ML.defineInference(' + JSON.stringify({ name: 'lift', output: path.join(output, 'lift'), models: levels,
    groups: cases.map(row).concat({ features: cases[0].features, positions: cases[0].positions, reference: { energy: 0 } }), maxRmse: { energy: 1e-9 } }) + ');');
  const r = await orchestrator.infer(lift);
  cases.forEach((c, i) => {
    near([r.rows[i].predicted.energy], [c.levels[2].features[0][0]], 1e-9, 'case ' + i);
    assert.deepEqual(Object.keys(r.rows[i].predicted), ['energy'], 'learned channels are not reported as quantities');
  });
  // Without its context fact the last level cannot run, and a reference it leaves open fails the limit.
  assert.deepEqual(r.rows[cases.length].not_run, { system: ['g'] });
  assert.deepEqual([r.grades.energy.graded, r.grades.energy.status, r.summary.incomplete], [cases.length, 'fail', 1]);
}
main().then(() => 0, (error) => { console.error(error); return 1; }).then((code) => {
  fs.rmSync(output, { recursive: true, force: true });
  process.exit(code);
});
