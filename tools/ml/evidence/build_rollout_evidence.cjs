#!/usr/bin/env node
'use strict';
// Rebuild what two committed trajectory jobs start from and are graded with:
//
//   node tools/ml/evidence/build_rollout_evidence.cjs [--trech BIN]      (about a minute)
//
//   data/polyurethane_cascade/rollout_evidence.json      the foam's reference reaction law on nine
//     isolated parcels at two starting temperatures no training or validation run used;
//   data/glass_furnace_conduction_passes/rollout_state.json   the cell temperatures and contents of
//     two furnaces, each half-way through its melt, at temperatures no training run used.
//
// The foam needs its three molecule records: TRECH_PUBCHEM_CACHE_DIR, else build/pubchem_cache.
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const { trechCommand, repoRoot } = require('../lib/orchestrate');

const root = repoRoot();
const at = process.argv.indexOf('--trech');
const trech = trechCommand(at < 0 ? {} : { trech: process.argv[at + 1] }, root);
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'trech-rollout-'));

function run(name, scenario, params, tag) {
  const output = path.join(work, name);
  const args = trech.slice(1).concat(['run', scenario, '--output', output, '--seed', '20261226'],
    ...Object.entries(params).map(([k, v]) => ['--param', k + '=' + JSON.stringify(v)]));
  const done = spawnSync(trech[0], args, { cwd: root, encoding: 'utf8', maxBuffer: 1 << 28,
    env: Object.assign({ TRECH_PUBCHEM_CACHE_DIR: path.join(root, 'build/pubchem_cache') }, process.env) });
  if (done.status !== 0) throw new Error(name + ': trech exit ' + done.status + '\n' + done.stderr.slice(-2000));
  return fs.readFileSync(path.join(output, 'trech_hook_emits.jsonl'), 'utf8').split('\n').filter((l) => l.includes('"' + tag + '"'))
    .map((l) => JSON.parse(l)).filter((e) => e.tag === tag).map((e) => e.payload);
}
function write(file, value) {
  fs.writeFileSync(path.join(root, file), JSON.stringify(value) + '\n');
  console.log(file + '  ' + fs.statSync(path.join(root, file)).size + ' bytes');
}

try {
  const SCENARIO = 'examples/scenarios/glass_from_sand/glass_from_sand.js';
  write('data/polyurethane_cascade/rollout_evidence.json', { schema: 'trech_rollout_evidence_v1', builder: 'tools/ml/evidence/build_rollout_evidence.cjs',
    reference: 'the reduced foaming law authored in examples/scenarios/polyurethane_foam/polyurethane_foam.js, on isolated parcels (no heat between parcels); not measured foam',
    held_out: 'starting temperatures 290 and 303 K; the operator was trained at 285, 292, 296, 300 and 310 K and validated at 288, 296, 300 and 306 K',
    runs: [290, 303].map((kelvin) => run('foam_' + kelvin, 'tools/ml/evidence/foam_parcel_teacher.js',
      { initial_temperature_k: kelvin, emit_operator_samples: false }, 'foam_parcel_teacher')[0]) });

  const lattices = [[1725, 6], [1675, 7]].map(([kelvin, cells]) => {
    const steps = run('furnace_' + kelvin, SCENARIO, { furnace_temperature_k: kelvin, cells_per_side: cells, sub_steps_per_tick: 1,
      conduction_source: 'pair', grouping: 'declared', emit_training_rows: true, engine_field_evolution: false }, 'conduction_step_sample');
    // The lattice with the most even mix of batch, melt and glass: the smallest share is largest.
    const share = (s) => Math.min(...['batch_solid', 'melt', 'glass'].map((k) => s.kind.filter((x) => x === k).length));
    const best = steps.reduce((a, b) => (share(b) > share(a) ? b : a));
    return { furnace_temperature_k: kelvin, cells_per_side: cells, tick: best.tick, kind: best.kind, temperature_k: best.temperature_before_k,
      melt_fraction: best.melt_fraction, glass_silica_fraction: best.glass_silica_fraction };
  });
  write('data/glass_furnace_conduction_passes/rollout_state.json', { schema: 'trech_rollout_state_v1', builder: 'tools/ml/evidence/build_rollout_evidence.cjs',
    source: SCENARIO + ' with declared materials and pair conduction, before a conduction step', held_out: 'furnace temperatures 1725 and 1675 K are in no split of build_record.json', lattices });
} finally {
  fs.rmSync(work, { recursive: true, force: true });
}
