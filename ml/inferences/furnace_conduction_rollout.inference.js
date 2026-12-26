// Heat conduction through a furnace load, many long steps in a row, against the exact answer.
//
//   node tools/ml/bin/trech-ml.cjs infer ml/inferences/furnace_conduction_rollout.inference.js --inference message_passing_30s
//
// Two furnace loads (6 and 7 cells per side) start half-way through their melt, at temperatures no
// training run used: data/glass_furnace_conduction_passes/rollout_state.json. Their materials are
// held fixed and only conduction acts, so the exact answer is known: the network of face
// conductances solved in time without steps, computed below. No model sees it.
// Every job starts from the same loads, covers the same 20 minutes and must stay within 5 K rms.
// Measured 2026-12-26:
//   message_passing_30s   learned step, 30 s at a time        passes, 0.5 K
//   message_passing_60s   the same model, 60 s at a time      passes, 1.8 K; its first version
//                         FAILED here: from step 8 it amplified a checkerboard of hot and cold
//                         cells, to over 1,000 K, although its first step was only 3.7 K off
//   pair_laws_7s5         one face at a time, 7.5 s           passes, 0.7 K
//   pair_laws_60s         one face at a time, 60 s            FAILS: overshoots, as expected
// The last job is there to fail: it shows what the learned step is for.
// The engine picks the law of each face from the two cells' contents; the job names no material.
const { lattices } = TRECH_READ_JSON("../../data/glass_furnace_conduction_passes/rollout_state.json");
const PAIRS = ["batch_solid__batch_solid", "batch_solid__glass", "batch_solid__melt", "glass__glass", "glass__melt", "melt__melt"];
const LAWS = "data/glass_furnace_operators/conduction_", PASSES = "data/glass_furnace_conduction_passes/";

// Cells are numbered as the scenario numbers them; `links` are the faces two cells share.
function faces(n) {
  const out = [];
  for (let c = 0; c < n * n * n; ++c) {
    if (c % n + 1 < n) out.push([c, c + 1]);
    if (Math.floor(c / n) % n + 1 < n) out.push([c, c + n]);
    if (Math.floor(c / (n * n)) + 1 < n) out.push([c, c + n * n]);
  }
  return out;
}
// Rate of each material pair, per second and kelvin of difference, read from the pair laws.
const conductance = {};
PAIRS.forEach((pair) => {
  const law = TRECH_READ_JSON("../../" + LAWS + pair + ".json");
  conductance[pair] = law.layers[0].weights[0][1] / law.input_std[1];
});
// exp(-L t) T: the exact temperatures after `seconds`, by a Taylor series over short sub-intervals.
function conduct(lattice, links, start, seconds) {
  const rate = links.map(([a, b]) => conductance[[lattice.kind[a], lattice.kind[b]].sort().join("__")]);
  const parts = Math.ceil(seconds * 12 * Math.max.apply(null, rate));
  let now = start;
  for (let p = 0; p < parts; ++p) {
    let term = now, sum = now.slice();
    for (let k = 1; k <= 30; ++k) {
      const next = new Array(now.length).fill(0);
      links.forEach(([a, b], i) => {
        const flow = rate[i] * (term[b] - term[a]) * seconds / parts / k;
        next[a] += flow;
        next[b] -= flow;
      });
      next.forEach((v, c) => { sum[c] += v; });
      term = next;
    }
    now = sum;
  }
  return now;
}

const RECORD_S = 60, TOTAL_S = 1200;
const loads = lattices.map((lattice) => {
  const links = faces(lattice.cells_per_side), exact = [];
  for (let t = RECORD_S, now = lattice.temperature_k; t <= TOTAL_S; t += RECORD_S) exact.push([t, now = conduct(lattice, links, now, RECORD_S)]);
  return { id: lattice.furnace_temperature_k + "K_" + lattice.cells_per_side, links, exact, lattice };
});
function job(name, description, dt, models) {
  TRECH_ML.defineInference({
    name, description, output: "build/inference/furnace_conduction/" + name, models, maxRmse: { temperature_k: 5 },
    fields: { temperature_k: { symmetry: "antisymmetric", min: 0, max: 4000 } },
    trajectories: loads.map(({ id, links, exact, lattice }) => ({
      id, links, dt, steps: TOTAL_S / dt,
      state: { temperature_k: lattice.temperature_k },
      inputs: { melt_fraction: lattice.melt_fraction, glass_silica_fraction: lattice.glass_silica_fraction },
      reference: { temperature_k: exact.map(([t, value]) => [t / dt, value]) }
    }))
  });
}
const passes = ["send_1", "send_2", "exchange"].map((n) => ({ name: n, path: PASSES + n + ".json", scale: "micro", on: "pairs" }));
const laws = PAIRS.map((n) => ({ name: "conduction_" + n, path: LAWS + n + ".json", scale: "micro", on: "pairs" }));
job("message_passing_30s", "Learned message-passing conduction, forty steps of 30 s", 30, passes);
job("message_passing_60s", "The same model, twenty steps of 60 s", 60, passes);
job("pair_laws_7s5", "One-face-at-a-time laws at 7.5 s", 7.5, laws);
job("pair_laws_60s", "One-face-at-a-time laws at 60 s", 60, laws);
