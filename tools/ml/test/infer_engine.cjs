#!/usr/bin/env node
'use strict';
// node tools/ml/test/infer_engine.cjs <trech>      (CTest: trech_ml_inference_engine)
// `trech-ml infer` on the real engine: the committed observer job meets its Geant4 references, an
// unchanged job is reused, and rows the model cannot vouch for are reported as such.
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
  console.log('inference job checks passed: uncollided RMSE ' + report.grades.uncollided_fraction.rmse.toPrecision(3));
}
main().then(() => 0, (error) => { console.error(error); return 1; }).then((code) => {
  fs.rmSync(output, { recursive: true, force: true });
  process.exit(code);
});
