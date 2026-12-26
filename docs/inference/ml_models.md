# ML model definitions, structure searches and the checkpoint store

[Inference index](README.md) · [Model training and LibTorch](libtorch.md) · [Multi-scale walkthrough](multiscale.md)

TRECH exposes learned-model *definitions* to JavaScript. A definition file states what a model is:
named inputs/outputs, dimension band, network structure and the Geant4 runs it learns from. A search
file states how to choose a structure. A [harvest](#harvests-the-engine-runs-a-model-learns-from)
file states which engine runs produce the training data. An
[inference job](#inference-jobs-applying-models-to-a-table-of-inputs) states which models to apply
to which inputs. The offline `trech-ml` CLI trains both through the existing
Python trainers. It keeps every produced checkpoint in a typed, versioned store. Scenarios
resolve a stored checkpoint into an ordinary `models[]` entry. Studio's **Models** dock edits the
files live and manages the store.

Every checkpoint is a **learned comparison model**. Its predictions are not Geant4 results, and the
store never upgrades a model's trust: carried accuracy is whatever the trainer measured, labelled
with the data it was measured on.

| Piece | Source | Runs in |
| --- | --- | --- |
| Definition/search library, structure IDs, registry resolution | [`js/trech_ml.js`](../../js/trech_ml.js) | QuickJS (`TRECH_INCLUDE`) and Node |
| Sandboxed evaluation of definition files | [`tools/ml/lib/load.js`](../../tools/ml/lib/load.js) | Node |
| Checkpoint store (`trech_model_registry_v1`, only writer) | [`tools/ml/lib/store.js`](../../tools/ml/lib/store.js) | Node |
| Training / search / harvest / inference orchestration | [`tools/ml/lib/orchestrate.js`](../../tools/ml/lib/orchestrate.js) → `trech_torch.train_surrogate` / `evolve_structure`, `trech run` | Node + Python + engine |
| The scenario an inference job runs | [`tools/ml/engine/inference_job.js`](../../tools/ml/engine/inference_job.js) | engine |
| CLI | [`tools/ml/bin/trech-ml.cjs`](../../tools/ml/bin/trech-ml.cjs) | Node ≥ 18 |
| Definitions shipped with the repo | [`ml/`](../../ml) | — |
| Studio dock | `studio/trech_studio/{models.py,engine/models.py,ui/models.py}` | PySide6 |

## Fixed-structure definitions

```js
TRECH_ML.defineModel({
  name: "event_step_count",              // store directory + scenario model name
  scale: "nano",                         // atomic | nano | micro | meso | macro
  inputs: ["total_edep_mev", "total_track_length_mm"],
  outputs: ["total_step_count"],
  links: { total_step_count: "identity" },   // identity | exp | sigmoid (v2 output links)
  structure: { family: "mlp", width: 16, depth: 2 },   // or { family: "linear", l2: 1e-3 }
  // per layer: { family: "mlp", widths: [32, 16, 8], activation: "tanh" }
  //        or: { family: "mlp", widths: [12, 6], activations: ["tanh", "relu"] }
  training: {
    source: "event_features",            // scores | event_features | hook_emits (+ tag, expand)
    runs: ["build/ml_demo/train_*"],     // repository-relative; globs allowed
    validationRuns: ["build/ml_demo/valid_*"],
    testRuns: ["build/ml_demo/test_*"],
    epochs: 300, lr: 0.01, seed: 1234, torchscript: false
  }
});
```

Validation is strict. Unknown keys, invalid names, a column that is both an input and an output, or
overlapping train/validation/test run lists all throw with the file line. Training settings map
one-to-one to `trech-train-surrogate` flags (`--hidden/--depth/--activation` for a uniform MLP,
`--widths 32,16,8 --activations tanh,tanh,relu` for a per-layer one). Hidden activations are
`silu` (default), `tanh`, `relu` and `sigmoid`: the ones the torch trainer exports and the C++
`GenericSurrogate` evaluates. A per-layer spelling of a uniform network normalizes to the uniform
form, so it keeps the same `structure_id` and `definition_hash`. Plain training carries the test runs as its holdout when declared. Without test
runs it uses the validation runs. Without either, it uses the trainer's random row split.
`holdout_source` records which one applied.

The result carries `structure_id`, `parameter_count`, the exported layer plan (`signature`) and a
`definition_hash`.

### Basis output head (linear in chosen inputs)

Some responses are linear in a few inputs, with coefficients that depend on the rest. For example,
a membrane vertex moves by its volume gradient times a pressure coefficient, plus its area
gradient times an area-strain coefficient. A plain MLP sees those gradients as ordinary
inputs, so a strongly folded vertex whose gradients lie outside the trained range is
extrapolated by the network and flagged out of domain. A **basis head** (added 2026-12-05)
makes the linearity structural:

```
y = c1(context) * term1 + c2(context) * term2 + ... (+ c0(context))
```

The dense network sees only the *network inputs* (the context) and emits one coefficient channel
per term, plus one for the optional bias. Each output is those coefficients times the raw term
values. The model is exactly linear in every term at any value, so the engine leaves terms out of
its out-of-domain, starved and joint coverage checks; only the network inputs are graded. That
linearity is a modelling claim the model's validation has to grade (the head does not make the
physics linear).

Train one with `trech-train-surrogate --basis-terms dvolume_drho,darea_drho,bend [--basis-bias]`
(dense MLP only, identity outputs). The checkpoint is `generic_surrogate_v2` with
`network.basis = {network_inputs, outputs: [{terms, bias}], channel_mean, channel_std}`. Its
last layer emits one standardized value per channel, and `channel_mean`/`channel_std` turn it into
a coefficient. `output_mean`/`output_std` stay 0/1. The fit runs in float64, since a coefficient's
rounding is multiplied by a raw term. The C++ `GenericSurrogate` (`parseBasis`, `predictBasis`),
the trainer's NumPy path and the validator's pure-Python path share one arithmetic contract
([`basis_head.py`](../../tools/torch/trech_torch/basis_head.py)); the loader refuses a term that is
also a network input, an input that is neither, a non-identity link and a non-trivial output
scaler. The JS workflow `structure` cannot declare a basis head yet. First user: the osmotic
membrane operator ([scenario record](../scenarios/testscenario_osmotic-todo.md#the-membrane-operator-2026-12-05)).

### Set networks (DeepSets / message passing)

```js
structure: { family: "deepsets", elements: 4, context: 1, mask: 2, pool: "sum",   // sum | mean | max
             phi: [32, 32], rho: [32], activation: "silu" }
structure: { family: "mpnn", elements: 4, context: 1, mask: 2, phi: [32], rho: [32],
             message: [], rounds: 2, relative: [0, 1], aggregate: "mean" }           // sum | mean
```

The named inputs keep their flat order: `elements` blocks of F = (inputs − context) / elements
per-element features (element-major), then `context` global inputs. `phi` encodes each element,
`pool` combines the present elements and `rho` maps `[pooled, context]` to the outputs (its last
layer is linear). An `mpnn` additionally runs `rounds` message-passing steps with weights shared
across rounds: each element aggregates `message([h_i, h_j, x_j[relative] − x_i[relative]])` over
the other present elements and updates `h_i = update([h_i, m_i])`. With `mask` = f, an element is
present iff its raw feature f is > 0.5, so one model serves sets of varying size. Input scalers
are shared by every element block, so permuting blocks never changes a prediction; the C++
loader refuses a v3 checkpoint whose slots differ in `input_mean` or `input_std` (since
2026-11-23), because such a model would not be permutation invariant. The invariance is proved in
Lean (`Trech.Methods.SetPool`, [formal laws](../engine/formal_laws.md)) and checked on the fixtures
under every element order; in doubles a sum pool may still differ in the last bits (4.4e-16 seen). Every hidden
layer uses `activation`; `message` lists hidden widths before the state width (the last `phi`
width). Checkpoints are `generic_surrogate_v3` (nested `network` with `kind`, `phi`, `rho` and
for MPNN `message`/`update`; `output_transforms` always present), evaluated by the C++
`GenericSurrogate`, the trainer's NumPy path, the validator's pure-Python path and the TorchScript
twin with one arithmetic contract ([`set_networks.py`](../../tools/torch/trech_torch/set_networks.py)).
Searches add these families with `space.set` (`{elements, context, pool, mask, relative,
aggregate}`) and `space.rounds`: `phi` takes the shape's widths, `rho` one layer of the base width.

**In a scenario.** A v3 model is an ordinary named-IO model, so any batched operator can evaluate
it: the scenario passes each element's set as `aux` arrays named `<slot><k>_<feature>`. First
user: `glass_from_sand` with `conduction_source: "set_network"` runs one DeepSets model per cell
material through `ctx.evolve` over the cell's six face neighbours (`nb<k>_present`,
`nb<k>_delta_temperature_k`, one-hot neighbour material; mask = `present`), distilled from the
scenario's pair conduction operator by
[`build_glass_conduction_set_models.py`](../../tools/torch/build_glass_conduction_set_models.py),
which records every run and command in
[`data/glass_furnace_conduction_set/build_record.json`](../../data/glass_furnace_conduction_set/build_record.json).
A per-element set model is not equal-and-opposite by construction; the scenario reports the net
heat it creates (validation case `glass_set_conduction_matches_pair`).

**A conservative set operator (2026-12-08).** When the quantity a set model predicts must be
conserved (heat, mass, charge), give the set operator a sum readout and move the pooling into
`ctx.interact`. A cell's rate is then the sum of one message per neighbour,
`rate_i = Σ_j m(x_i, x_j)`, and the message is antisymmetric by construction:
`m(a, b) = g(a, b) − g(b, a)`. `ctx.interact` applies each message to both members of the pair
with opposite signs, so the total is kept to rounding. The exported model is an ordinary MLP
(`generic_surrogate_v1`). Its first layer holds `g`'s weights twice, once on the inputs as given
and once with the members swapped; hidden layers are block diagonal; the last layer subtracts the
second copy. No engine change is needed, and the bias cancels, so the model is antisymmetric
whatever `g` learned. Both members share one input scaler, which makes swapping them in
standardised units the same as swapping them in raw units.
`glass_from_sand` with `conduction_source: "conservative_set"` is the first user. It runs one
message, `data/glass_furnace_conduction_set/conduction_pair_message.json`, with inputs
`a_/b_temperature_k` and the one-hot `a_/b_is_<material>`. The message is built by
[`build_glass_conservative_conduction.py`](../../tools/torch/build_glass_conservative_conduction.py)
from the same recorded runs as the per-cell set models. It never sees a per-pair target: it is
fitted through each cell's summed neighbour messages against the rate the pair operator applied.
On the held-out test runs:

| | per-cell DeepSets (`set_network`) | conservative message |
| --- | --- | --- |
| per-cell rate R² | 0.9997 / 0.9999 / 0.9998 | 0.99997 |
| per-pair R² against the teacher's pair map | not defined | 0.99999 |
| net heat ÷ heat moved, default run | 2.9 × 10⁻³ | 5.4 × 10⁻¹⁷ |
| mean temperature gap to the pair run | 0.98 K | 0.01 K |

Validation case `glass_conservative_set_conduction_matches_pair` checks this (18/18). The price is
the readout: a sum of pair messages cannot express a response that is not pairwise additive.
Here the teacher is pairwise additive, so nothing is lost. Like the per-cell set path, the message
still reads each cell's declared material.

#### Message passing between elements

*Landed 2026-12-26.* The teacher above is pairwise additive only for an instant. Over a *finite*
step it is not: while heat crosses a face, both cells also trade heat with their other neighbours,
and those with theirs. The furnace takes one explicit step, which assumes all rates stay as they
were at the start of the step. At 60 s and 1535 K that is wrong by 31 K rms per step.

An operator that is right for the whole step must see further than its pair. `ctx.interact` lets
it, by [passing messages](../engine/scenario_hooks.md#ctxinteract). `glass_from_sand` with
`conduction_source: "message_passing"` runs three small networks from
`data/glass_furnace_conduction_passes/`:

| Pass | Model | Reads | Writes |
| --- | --- | --- | --- |
| 1 | `send_1` | both cells' temperature, melt and glass fraction, and `dt` | a message to each cell |
| 2 | `send_2` | the same, plus what each cell received in pass 1 | a second message to each cell |
| 3 | `exchange` | the same, plus everything received | the heat rate across the face |

Every message is linear in the temperatures, so the operator scales as conduction must. The last
stage is antisymmetric, as in the conservative set operator, so the net heat stays at rounding
(8 × 10⁻¹⁸ of the heat moved). No stage reads a declared material.

[`build_glass_message_passing_conduction.py`](../../tools/torch/build_glass_message_passing_conduction.py)
trains it on furnace runs whose pair conduction is resolved in many small steps (`conduction_inner_steps`).
Whole runs are split: 13 to train, 3 to choose, 9 to set the error bar, 5 sealed for the test.

**A step must also survive being repeated.** A furnace is smooth, so its runs never show how the
operator treats a rough pattern, such as hot and cold cells alternating like a checkerboard. The
first version (2026-12-26) was trained on furnace runs only. It multiplied such a pattern by
1.9 at every 60 s step, and repeated steps [diverged](#inference-jobs-over-time-steps-and-sets-of-elements).
The version now committed also trains on two extra temperature patterns per lattice: a random one,
and the one on which the operator is most wrong at that moment. Each visit replaces the second by the
error it just made, so training keeps chasing the current worst case. Their targets come from the
pair law solved over the whole step.

The builder measures the *amplification* of a step: the factor by which repeating it multiplies its
fastest-growing pattern. Above 1, repeated steps diverge. A model that amplifies anything on the
validation lattices cannot be chosen, however small its one-step error. Of the rest, the fewest
sums within 10% of the best validation loss are taken:

| Sums | Validation loss | Largest amplification, 10–60 s | |
| --- | --- | --- | --- |
| 0 (pair only) | 0.0294 | 4.08 | refused |
| 1 | 0.00143 | 1.26 | refused |
| **2** | **0.00028** | 0.99 | chosen |
| 3 | 0.00052 | 0.99 | |

Rms error per step on the sealed runs, against the pair law resolved in small steps:

| Sealed run | one explicit step | 4 steps | 16 steps | pair only (0 sums) | first version | **2 sums** |
| --- | --- | --- | --- | --- | --- | --- |
| 1795 K, 15 s | 1.30 K | 0.26 K | 0.05 K | 0.68 K | 0.23 K | **0.21 K** |
| 1635 K, 20 s | 2.19 K | 0.41 K | 0.08 K | 1.06 K | 0.23 K | **0.19 K** |
| 1715 K, 30 s, 7 cells per side | 5.02 K | 0.84 K | 0.18 K | 2.53 K | 0.61 K | **0.43 K** |
| 1535 K, 60 s | 31.4 K | 3.2 K | 0.71 K | 9.4 K | 1.10 K | **0.99 K** |
| 1870 K, 60 s, 8 cells per side (size not trained on) | 49.0 K | 5.1 K | 1.1 K | 16.7 K | 4.4 K | **2.1 K** |

On these sealed lattices the largest amplification is 0.993. The carried 90% error bar covers 96.5%
of the 192,300 test faces. On random 60 K noise, rougher than any furnace, a 60 s step is off by
7.5 K rms (first version 24 K, one explicit step 119 K). Over whole furnace runs at two temperatures
outside every split, rms distance of all cell temperatures from the resolved run:

| Furnace | step | one explicit step | first version | **message passing** |
| --- | --- | --- | --- | --- |
| 1750 K (default) | 15 s | 9.4 K | 1.5 K | **1.3 K** |
| 1750 K | 60 s | 43.8 K | 3.8 K | **3.5 K** |
| 1605 K | 15 s | 27.6 K | 0.8 K | **1.0 K** |
| 1605 K | 60 s | 49.4 K | 1.6 K | **2.6 K** |

The 1605 K furnace got slightly worse, with one cell 73 K off for a moment at 60 s (32 K before).
About 0.7 K of the 1750 K, 15 s gap is the chemistry's random draws: two resolved runs with 48 and
64 small steps differ by that much. Validation case
`glass_message_passing_conduction_matches_resolved` checks the 1750 K rows.

**What it does not show.** This teacher is an illustrative linear pair law of two weights. For such
a law, small explicit steps are the better tool: 16 of them cost the same computer time as the
learned operator (3.0 s per furnace run each) and are more accurate. The operator is worth its cost
when the pair law itself is expensive, which no scenario has yet. It is therefore opt-in and labelled
`forced_for: "validation"`. Its stability is measured on 26 lattices of 5 to 8 cells per side at
10 to 60 s, not guaranteed by its construction. The largest error of a single cell on the sealed runs
is 20 K.

**Recursive group lifting.** A v3 model with a `group_lift` block is a level of a population
hierarchy: `ctx.lift` runs it on every group's members and makes each group an element of the next
level. `trech-train-hierarchy` ([`hierarchy.py`](../../tools/torch/trech_torch/hierarchy.py)) trains
all levels end to end on chained predictions. See [group lifting](group_hierarchy.md).

**Error bars.** `training.calibrationRuns` (disjoint from every other run list) set the carried
`prediction_interval` at `training.intervalCoverage` (default 0.9) plus the calibration RMSE. They
are never trained on or tested on, so the validator's error-bar check on the test runs is
independent. Rows from one run are correlated, so runs, not rows, are the exchangeable units: the
carried `half_width` is a **run-level (grouped) conformal** quantile
(`method: run_grouped_conformal_abs_residual`). Each calibration run scores q_r, the
conformal |residual| quantile of its own rows; the half-width is the ceil((R+1)c)-th smallest q_r
over the R runs. For a new run exchangeable with them, P(the interval covers at least the nominal
share of its rows) is at least the nominal level. That needs R ≥ c/(1−c) runs (9 at 0.9):
`run_level_guarantee` says whether it holds, and with fewer runs the half-width is the worst
run's q_r (conservative, no guarantee). `per_run_half_width`, `rows_per_run` and the row-pooled
`pooled_half_width` (the old, approximate quantile) are carried for comparison. All quantiles are
exact order statistics, not interpolated ones.

**Structure identity.** `structure_id` = `s` + the first 12 hex digits of FNV-1a-64. The hash
covers the canonical JSON of the exported layer plan (`[in, out, activation]` per dense layer), the
named inputs/outputs, and the output links. It is independent of key order and of training
hyperparameters (a linear `l2` changes the weights, not the structure). Two checkpoints can be
loaded into the same definition **iff** their IDs match.

## Structure searches

```js
TRECH_ML.defineSearch({
  name: "event_step_count_search",
  inputs: [...], outputs: [...], scale: "nano",
  training: { runs: [...], validationRuns: [...], testRuns: [...] },   // validationRuns required
  strategy: "grid",                    // grid | random (seeded) | custom | evolvo
  space: { families: ["linear", "mlp"], width: [8, 16, 32], depth: { min: 1, max: 3 }, l2: [1e-3],
           activations: ["silu", "tanh"],    // default ["silu"]
           shapes: ["uniform", "taper"],     // taper halves the width per layer (min 2); default uniform
           layouts: [[48, 24, 12]] },        // explicit per-layer widths, crossed with activations
  budget: { maxCandidates: 24, maxParameters: 200000, seconds: 0 },
  objective: "r2_min",                 // r2_min | r2_mean | rmse_mean | nrmse_mean | function(metrics, candidate)
  complexityPenalty: 0,                // added per parameter to the selection loss
  keepCandidates: 3,                   // candidate checkpoints kept after the search
  repeats: 1,                          // seeds per candidate (training.seed, +1, ...); max 32
  runFolds: 0,                         // >= 2: rotate WHOLE runs (runs + validationRuns) through K selection folds
  selectionRule: "min_loss",           // or "one_standard_error" (needs repeats >= 2 or runFolds >= 2)
  activate: false,                     // make the winner the model's active checkpoint
  acceptance: []                       // inference jobs it must pass first, as in defineModel
  // strategy "custom": generate(space, {random, grid, parameterCount}) returns structures
});
```

- Candidates are enumerated deterministically. Grid order is family → depth → width → shape →
  activation, then explicit layouts × activation; the default space reproduces the original
  family → depth → width order. `random` shuffles that grid with the search seed (mulberry32). A
  one-layer taper equals the uniform net and is skipped as a duplicate. Over-budget and duplicate structures are
  listed as skipped with a reason. Linear candidates that differ only in `l2` are distinct.
- Each candidate is trained on `runs` and scored on the **selection** runs (`validationRuns`). Each
  is registered with role `candidate` under its own `structure_id` directory.
- Ranking is by loss, then fewer parameters, then the structure key.
- **Selection noise.** With `repeats: N`, each candidate is trained under N seeds and its loss is
  the mean, with the sample standard deviation and standard error in the report (`losses`,
  `loss_std`, `loss_stderr`, `metrics_by_seed`). Only the first seed's checkpoint is registered,
  so a re-train of the winner can still be compared byte-for-byte. The report's `selection` block
  says whether the winner is distinguishable from the runner-up (mean gap larger than two
  combined standard errors) and lists the candidates tied with the best. With one seed this is
  `noise_measured: false` and `distinguishable_from_runner_up: null` — a single-seed ordering is
  never presented as settled. `selectionRule: "one_standard_error"` selects the fewest-parameter
  candidate whose mean loss lies within one standard error of the best mean (the classic
  parsimony rule); `min_loss` keeps rank 1. Seeds alone measure initialization noise only: the
  selection runs are fixed.
- **Whole-run folds.** With `runFolds: K`, `runs` + `validationRuns` are pooled and dealt into K
  folds by whole run (sorted, shuffled with the search seed, round-robin; `validationRuns` may then
  be omitted). Each candidate is trained on K−1 folds and scored on the held-out fold, under every
  seed. The candidate loss is the mean of the per-fold means and its standard error is taken
  across folds, so it includes run-to-run sampling noise (`fold_means`, `seed_std` for the
  within-fold seed spread). Because every candidate sees the same folds, the noise band to the
  runner-up is two standard errors of the **paired** per-fold differences (`paired_comparison`).
  Runs that **replay one configuration** (same provenance `config_hash`: the same events) are dealt
  as one unit, so a replay never sits on both sides of a fold; `run_fold_groups` reports the
  merged groups and whether any run lacked a hash (then a replay among them cannot be detected).
  The report lists the folds (`run_folds`) and the noise source. With `testRuns` the winner is
  refit on all fold runs and graded on the test runs (`retrain_identical: null`: the refit sees
  more data than any candidate); the validator then sees every refit run. Test and calibration
  runs never enter the folds.
- With `testRuns`, the winner is re-trained with the untouched test runs as its carried holdout and
  registered as `best` with `holdout_source: "test_runs"`. The report records whether the
  re-trained weights equal the selected candidate's (`retrain_identical`). Without test runs, the
  winner is registered as `best` with `holdout_source: "selection_runs"`. That accuracy is
  optimistic: it is the data used to rank.
- `evolvo` delegates to `trech_torch.evolve_structure`, the bounded Evolvo MLP search with
  disjoint training/selection/test runs. It needs `testRuns`, identity links and an MLP-only space.
  The general architecture search (`trech-evolve-arch`, Evolvo GFSL-NN: macros, attention,
  learned stopping and size steering) is a separate CLI and is not yet a `defineSearch` strategy
  ([evolved architectures](evolvo_architectures.md)). The engine command `trech arch job.json`
  runs it from C++ through a Python worker. The engine always trains a native classic reference
  family and keeps the evolved model only when its own re-score beats that reference.
- Custom objective/generator functions run inside the file's sandbox under a 2 s time limit.
- A JSON report goes to `<store>/searches/<name>/`. It holds every candidate's metrics and loss,
  the skipped structures, the ranking, the best checkpoint and the discarded candidates.

## Harvests: the engine runs a model learns from

A harvest file (`*.harvest.js`, since 2026-12-14) says which `trech run`s produce training
data: a scenario, a grid of its typed values (`TRECH_VALUE`, passed as `--param`), the seeds,
and where the runs go. Before, these runs were a shell loop that left no record of which loop
produced which directory. A harvest is the same kind of editable description as a model or a
search: `trech-ml harvest` runs it, resumes it, records its provenance and can be stopped.

```js
// ml/harvests/threshold_scan.harvest.js
const h = TRECH_ML.defineHarvest({
  name: "threshold_scan",
  scenario: "examples/lab/live_hook_tuning.js",       // repository-relative
  output: "build/harvest/threshold_scan",              // default: build/harvest/<name>
  params: { edep_threshold_mev: [0.05, 0.2], beam_energy_mev: 2 },
  seeds: [11, 12],                                     // default [1]
  events: 200                                          // optional --events
});
// h.dirs lists the run directories, so a definition in this file can train on them:
TRECH_ML.defineModel({ name: "deposit_probe", /* … */ training: { runs: h.dirs.slice(0, 3), testRuns: h.dirs.slice(3) } });
```

- **The grid.** A value that is an array is an axis; any other value is fixed. To pass an
  array as a single value, wrap it: `[[1, 2]]`. Runs are every combination of the axes, keys in
  sorted order with the last key varying fastest and seeds innermost. The example has
  2 × 2 = 4 runs, named `threshold_scan-000` to `-003`. At most 4096 runs per harvest.
- **Hashes.** Each run has a `run_hash` over its scenario path, values, seed, events and
  refinement; the harvest has a `harvest_hash`. Both are `fnv1a64` over canonical JSON, so key
  order does not change them.
- **Running.** `trech-ml harvest <file>` runs `trech run <scenario> --output <dir> --seed N
  --param k=<json>…` once per run, straight into its directory, so the run's own
  `trech_provenance.jsonl` names where it lives. Each directory gets a `harvest_run.json`
  marker (`trech_ml_harvest_run_v1`): `running` while `trech` works, then `complete` with the
  harvest, run hash, values, seed, the scenario file's SHA-256, the provenance `config_hash`, the
  run's `scenario_sources` (every JavaScript file it evaluated and every `TRECH_READ_JSON` file it
  read, each with its SHA-256, copied from its provenance), the full command and timestamps. `<output>/harvest_manifest.json` (`trech_ml_harvest_v1`) lists
  every run and the outcome. The binary is `--trech <path>` (or a JSON array such as
  `'["node","fake.cjs"]'`), else `$TRECH_BIN`, else the newer of `build/rel/trech` and
  `build/dev/trech`.
- **Resuming.** Running it again reuses each finished run whose marker has the same run hash,
  the same scenario bytes and, since 2026-12-16, the same bytes in every file the run included
  (`TRECH_INCLUDE`) or read (`TRECH_READ_JSON`): `0 run(s) ran, 4 reused`. Editing the harvest
  file reruns only what changed. Adding a value to an axis renumbers the grid; finished runs move
  to their new names rather than running again. A changed scenario file, or a changed file it
  includes or reads, reruns every run that used it, and says which file:
  `probe-000 {"edep_threshold_mev":0.3} seed 5 (rerun: observer_lib.js changed)`; the manifest
  entry carries `rerun_because`. Saving a file with the same bytes changes nothing. Each reused
  entry records how it was checked, `source_check: "sources"`; a run made by an engine older than
  2026-12-16 recorded no source list and is checked by the scenario bytes alone
  (`"scenario_bytes"`), so delete such runs after editing an included file.
- **Inputs outside the scenario (since 2026-12-21).** A run can depend on files its JavaScript
  never includes: the `trech` binary itself, the model checkpoints its config loads by path, and
  the PubChem cache records it reads. The harvest now checks those too. The manifest and each
  marker carry `engine`, the SHA-256 of every file in the `trech` command (the binary, or for
  `'["node","fake.cjs"]'` the interpreter and the script); a command found only on `PATH` is not
  checked. Each finished marker carries `inputs`, copied from the run's provenance: every loaded
  model (`model_artifacts`: its declared path, the SHA-256 of its file and of a TorchScript
  module's `.io.json` sidecar) and every PubChem record (`pubchem_inputs`: file name and
  SHA-256). On resume, a model is found as the engine finds it (the harvest root, which is
  `trech`'s working directory, then the scenario's directory) and a PubChem record in the
  engine's cache directories (`$TRECH_PUBCHEM_CACHE_DIR`, `<scenario>/../../data/pubchem`,
  `data/pubchem`). A changed or missing file reruns the run and names it:
  `rerun: model data/beaker_cascade/macro_beaker_behavior.json changed`,
  `rerun: PubChem record water.json changed`, `rerun: the trech engine (build/rel/trech)
  changed`. Reused entries record `inputs_checked` (`{engine: true, models: 2, pubchem: 2}`).
  A rebuilt engine reruns everything, which is right when the physics may have changed and
  costly when it has not: `--reuse-engine-change` keeps runs of an older engine and marks each
  `engine_changed: true` in the manifest. Markers written before this date carry neither field,
  so those runs are checked as before.
- **Several runs at once (since 2026-12-23).** `--jobs N` keeps up to N `trech` processes going at
  the same time, each in its own directory; the default is 1. The manifest still lists runs in grid
  order and records `jobs`. For example, eight runs of `config_stratify` took 2.7 s with
  `--jobs 4` against 8.4 s one at a time, with byte-identical event and score files; the
  provenance differed only in its output paths. If one run fails, no new one starts, and the runs
  already going finish and are kept. Stopping ends all of them and removes their directories.

  **Set `TRECH_COMPUTE_BUDGET` first when the scenario learns as it runs.** The engine's learners
  choose their size by timing the machine, so runs that share it can come out different from runs
  that had it alone. The command warns when it is not set. For example:

  ```bash
  TRECH_COMPUTE_BUDGET='{"gflops":300}' node tools/ml/bin/trech-ml.cjs harvest ml/harvests/event_step_count.harvest.js --jobs 4
  ```
- **The environment counts too (since 2026-12-23).** Three environment variables change what
  `trech` computes: `TRECH_COMPUTE_BUDGET`, `TRECH_FIELD_MODELS` (each model file by its SHA-256)
  and `TRECH_JS_ENGINE`. The manifest and each marker record the ones that are set, as
  `environment`. If one differs on resume, the run is run again:
  `rerun: the environment (TRECH_COMPUTE_BUDGET) changed`. Markers written before this date carry
  no `environment` and are reused as before.
- **Nothing finished is deleted.** A finished run that the edited grid no longer names stays
  where it is, or moves to `<output>/stale/<name>-<hash>` when its name is needed; the manifest
  lists such runs under `stale`. A directory that is not this harvest's (no marker, or another
  harvest's) is refused rather than overwritten. A run that `trech` failed is kept as
  `<dir>.failed` (marker `failed`) and stops the harvest.
- **Stopping.** Ctrl-C or SIGTERM stops every running `trech` (SIGTERM, then SIGKILL after 3 s),
  removes those unfinished runs, keeps the finished ones, marks the manifest `cancelled` and
  exits 130. The next `trech-ml harvest` carries on from there.
- `--dry-run` prints each run's command and runs nothing; `--harvest <name>` picks one harvest
  of a file that defines several.

A harvested run is an engine output (Geant4 where the scenario transports particles), not a
model prediction. Its marker records how it was made; it does not make the run independent
of another one with the same values. Keep training, selection and test splits on disjoint seeds,
as [`ml/harvests/event_step_count.harvest.js`](../../ml/harvests/event_step_count.harvest.js)
does with one harvest per split.

In Studio's **Models** dock, **New harvest…** writes a template under `ml/harvests/`, the
outline lists the grid run by run, **Dry run** shows the commands, **Harvest ▶** runs it and
**Stop** cancels it as above. Two controls appear for a harvest file (since 2026-12-23): **runs at
once** is `--jobs`, and **keep runs of a rebuilt engine** is `--reuse-engine-change`, which is off
by default, so a rebuilt engine runs everything again.

## Inference jobs: applying models to a table of inputs

An inference file (`*.inference.js`, since 2026-12-23) says which models to apply to which inputs.
`trech-ml infer` runs them in the engine and writes one report. Use it to sweep a model over a
range of conditions, or to grade it against measurements it has not seen, without writing a
scenario.

```js
// ml/inferences/sweep.inference.js
TRECH_ML.defineInference({
  name: "sweep",
  models: [
    { path: "data/a/nano.json", name: "nano_law", scale: "nano" },  // a model file
    { model: "droplet_law", version: 3 }                             // a stored model
  ],
  rows: [
    { id: "cold", inputs: { temperature_k: 280, radius_mm: 1 }, reference: { settle_s: 4.1 } },
    { id: "warm", inputs: { temperature_k: 320, radius_mm: 1 }, reference: { settle_s: 2.7 } }
  ],
  maxRmse: { settle_s: 0.2 }
});
```

```bash
node tools/ml/bin/trech-ml.cjs infer ml/inferences/observer_held_out.inference.js
```

- **Models.** The engine chains them with [`ctx.cascade`](../engine/scenario_hooks.md#ctxcascade):
  lowest scale first, each reading the outputs of the ones below. A stored model is named, or
  passed as a `defineModel` result; the active checkpoint is used, else the newest `final` or
  `best` one, unless `version` picks one. A model file is given by `path`, with a `name` and a
  `scale`. A stored model takes its scale from its checkpoint when the job gives none.
- **Inputs.** Give `rows`, or `inputs` as a grid: `inputs: {temperature_k: [280, 320], radius_mm: 1}`
  makes two rows. At most 20,000 rows. A job can also give
  [`trajectories` or `groups`](#inference-jobs-over-time-steps-and-sets-of-elements) instead.
- **References.** A row's `reference` values never reach the engine or the models. The report
  compares the predictions with them, and `maxRmse` turns that into pass or fail. A row that has a
  reference but no prediction fails the limit, so it cannot be met by leaving rows out.
- **Report.** `<output>/inference.json` (`trech_ml_inference_v1`; default output
  `build/inference/<name>`) lists each row with its predictions. `extrapolating` names the models
  used outside their training range on that row, and `not_run` the models whose inputs were
  missing. `grades` gives the error per output, also apart for rows inside and outside the training
  range. `models` names each file with its SHA-256 and, for a stored one, the checkpoint and how it
  was chosen.
- **Provenance and reuse.** Each run gets its own directory, `<output>/runs/<key>`. The key covers
  everything the predictions depend on: model bytes, row inputs, the `trech` binary, the driver
  scenario and the [environment variables](#harvests-the-engine-runs-a-model-learns-from) that
  change results. Running an unchanged job again reuses its run. If only a reference or a limit
  changed, the run is reused and graded again. Older runs stay until you delete them.
- **Checks.** The job stops if a stored file no longer has the bytes that were registered, or if the
  engine loaded other bytes than the ones resolved. A failed run is kept as `<key>.failed`. Ctrl-C
  removes the unfinished run and exits 130. In both cases the last report stays as it was.
- **Exit code.** 0 when finished, 1 when a limit was missed. `--dry-run` prints the resolved models
  and the command. `--inference <name>` picks one job of a file.

Predictions are learned estimates, not Geant4 results. For example, the committed job
[`observer_held_out.inference.js`](../../ml/inferences/observer_held_out.inference.js) applies the
particle observer to 32 Geant4 measurements it never saw. The errors are 0.0074 (uncollided photon
fraction) and 0.0068 (deposited energy fraction), and the job takes about a second.

To decide whether a new checkpoint should replace the active one, define the same rows twice, once
with `version` set to each, and compare the two reports. To make such a check a condition, see
[jobs a model must pass](#jobs-a-model-must-pass-before-it-becomes-active).

In Studio's **Models** dock, **New inference…** writes a template under `ml/inferences/`, the outline
lists the models and rows, and **Infer ▶** runs the job. A job that misses its limit is reported as
such, not as a crash.

### Inference jobs over time steps and sets of elements

A row asks a model one question. Many models are used differently: an operator predicts how a
state changes over one step, and the next step starts from that prediction. A small error per step
can then fade, add up or grow without bound, and a score taken on single steps shows none of this.
Since 2026-12-26 a job can give `trajectories` in place of rows. The engine steps the state, and the
report grades it over time.

```js
// Two cups of tea that cool towards the room and, being in contact, towards each other.
TRECH_ML.defineInference({
  name: "tea",
  models: [
    { path: "data/tea/contact.json", name: "contact", scale: "micro", on: "pairs" },
    { path: "data/tea/cooling.json", name: "cooling", scale: "meso" }
  ],
  fields: { temperature_k: { symmetry: "antisymmetric", min: 0 } },
  trajectories: [{
    state:  { temperature_k: [350, 330] },          // one number per element
    inputs: { cup_radius_mm: 40 },                   // held; one number means the same for all
    drives: { room_k: [295, 295, 290, 290] },        // one entry per step
    links:  [[0, 1]],                                // which elements touch
    dt: 30, steps: 4,
    reference: { temperature_k: [[2, [341, 329]], [4, [335, null]]] }   // [step, values]
  }],
  maxRmse: { temperature_k: 1 }
});
```

- **Stepping.** In every step the models with `on: "pairs"` act first, on the linked elements
  ([`ctx.interact`](../engine/scenario_hooks.md#ctxinteract)), then the others act on each element
  ([`ctx.evolve`](../engine/scenario_hooks.md#ctxevolve)). `fields` gives a field's bounds and, for
  pairs, its symmetry. The engine supplies `dt` to models that read it.
- **Rivals.** Where several models predict the same quantity, the engine sends each element to the
  one trained on its conditions. The job cannot choose.
- **What is recorded.** The state at every reference step, at every `record`-th step and at the end.
  A job may need at most 50 million model evaluations and 2 million recorded values.
- **Grades over time.** `by_time` gives the error at each reference time. `left_range` names each
  model used outside its training range, from which step and how far. `uncovered` counts elements
  that no model covers; the engine leaves those unchanged in that step. A value counts as in
  range only if neither had happened by then, because a state that went through a guess stays a guess.
- **Early ends.** `not_run` names the inputs a model lacks. `stopped` gives the step at which a value
  stopped being a finite number. References after that have no prediction and fail their limit.

`groups` lifts a set of elements to one answer with [`ctx.lift`](group_hierarchy.md): the models are
the levels, lowest first, and each group gives `features` per element, and `positions`, `weight`,
`context` or `members` where the levels need them. `reference` grades the outputs of the last level.

**What the committed jobs found (2026-12-26).** Both start from states the models were not trained on.

[`furnace_conduction_rollout.inference.js`](../../ml/inferences/furnace_conduction_rollout.inference.js)
conducts heat through two furnace loads for 20 minutes and compares with the exact solution. Rms
error over all cells, in K:

| Job | Step | after 1 min | 5 min | 10 min | 20 min | Within 5 K |
| --- | --- | --- | --- | --- | --- | --- |
| `message_passing_30s` | 30 s | 0.51 | 0.67 | 0.55 | 0.30 | yes |
| `message_passing_60s` | 60 s | 1.7 | 2.4 | 1.8 | 0.92 | yes |
| *its first version* | 60 s | 3.7 | 4.1 | 14 | 1,140 | **no** |
| `pair_laws_7s5` | 7.5 s | 0.86 | 0.66 | 0.77 | 0.68 | yes |
| `pair_laws_60s` | 60 s | 13 | 394 | 1,260 | 1,420 | **no** |

The third row is the reason for this kind of job. The first version of the
[message-passing step](#message-passing-between-elements) had been tested one step at a time and in
whole furnace runs, and looked sound at 60 s. Repeated on a load that only conducts, it amplified a
checkerboard of hot and cold cells, which nearly doubled in every step until it swamped the answer.
The range check did not warn about it, and on one of the loads it flagged nothing at all. The model
is [linear in the temperatures](#basis-output-head-linear-in-chosen-inputs), so the engine does not
hold them against the training range, and no check looks at the pattern across neighbouring cells.
Only the comparison over time showed the failure. The model was then
[retrained on its own worst patterns](#message-passing-between-elements) and now passes.

[`foam_reaction_rollout.inference.js`](../../ml/inferences/foam_reaction_rollout.inference.js) steps
the foam reaction operator 4,500 times. It stays stable: temperature is 0.9 K rms from its teacher
law, gel conversion 0.010. Rigidity is the weak field: 0.052 rms, and 0.29 in the worst parcel,
where one step gave 0.007. The reference is the authored law the operator learned from, not measured
foam. [`build_rollout_evidence.cjs`](../../tools/ml/evidence/build_rollout_evidence.cjs) rebuilds the
starting states and the foam reference in under ten seconds.

### Jobs a model must pass before it becomes active

A model definition or search can name jobs as a condition for activation:

```js
TRECH_ML.defineModel({
  name: "droplet_law",
  acceptance: ["ml/inferences/droplet.inference.js#slow_rise"],   // file, or file#job
  // inputs, outputs, structure, training as usual
});
```

- `trech-ml train --activate` and an activating search run these jobs on the new checkpoint and
  activate it only if it passes all of them. Otherwise the earlier checkpoint stays active. A missing
  or unsuitable job is reported before training starts. Training that reproduces the bytes of a
  stored checkpoint changes nothing about which one is active.
- `trech-ml accept <id|name>` runs them by hand, and exits 1 if the checkpoint does not pass. Files
  named after the id are run in their place, also for a model whose definition names none.
- `trech-ml activate` refuses a checkpoint that has not passed, that failed any job run on it, or
  whose job has changed since it passed. `--force` overrides this.
- A job must use the model by its registered name (`{ model: "droplet_law" }`) and must set `maxRmse`.
  The checkpoint under test stands in for that entry, whatever version the job names. Its report is
  `<output>/accept-<name>-v<version>.json`, so the job's own report stays as it was.

Acceptance is only as good as its references. If they come from the law that trained the model, a
pass shows that the model repeats that law. Studio's **Models** dock lists each checkpoint's jobs and
their outcome, and **Accept ▶** runs them.

## Validating a model

`trech-ml validate <id|name>` (or `--validate` on `train`/`search`) runs the independent validator
[`tools/torch/trech_torch/validate_model.py`](../../tools/torch/trech_torch/validate_model.py)
(`trech-validate-surrogate`) on a stored checkpoint. Test runs default to the definition's
`testRuns`, else its `validationRuns`; `--test-run DIR` overrides, `--min-r2 R` sets the accuracy
threshold (default 0: beat the test mean). The JSON report (`trech_ml_validation_v1`) goes to
`<store>/validations/<name>/`; the checkpoint records the verdict as `validation {status, passed,
failed, warned, skipped, report}`, which `trech-ml show` and Studio's Models dock display. A
failing verdict makes the command exit 1.

Each gate is `pass`, `warn`, `fail` or `skip` with its reason:

| Gate | Needs | Fails / warns when |
| --- | --- | --- |
| `structure` | — | the engine could not load it, or would mis-run it: broken layer chain, wrong scaler length, links on a v1 model, or an activation the C++ loader would silently treat as identity |
| `finite_on_domain` | — | an output is non-finite at the training mean, a feature's trained edge or a joint centre |
| `trust_profile` | — | warn: no measured hull / occupancy / joint reference / holdout R² / per-output RMSE (the engine falls back to heuristics) |
| `carried_accuracy` | — | warn: the model's own holdout R²min is below 0 |
| `portable_metadata` | — | a metadata string is an absolute path (`/…`, `~/…`, `C:\…`, `\\host`): it leaks the author's home directory and does not resolve on another host. `fail` in the committed audit; `warn` for an ad-hoc model trained on runs outside the working directory (the trainer records runs inside it repository-relative, such as `build/glass_train/train_1750`) |
| `torchscript_parity` | torch + `.pt` twin | float32 twin differs from the float64 JSON by more than 1e-4 (relative) |
| `evaluator_parity` | NumPy, test runs | an independent pure-Python forward pass disagrees with the trainer's NumPy path |
| `run_leakage` | training runs | a run is used for training and testing, or a test run replays a training configuration (same provenance `config_hash`, incl. seed) |
| `test_accuracy` | test runs | an output's test R² is below `--min-r2` |
| `holdout_reproduces` | carried holdout on the same runs | recomputed metrics differ from the carried ones |
| `beats_linear_baseline` | training runs, non-linear model | warn: a ridge map fitted on the same training runs has lower test MSE |
| `sigma_calibration` | carried RMSE | warn: test RMSE differs from the carried σ by more than ×1.5, or a prediction interval covers less than nominal − 0.1. σ is the calibration-run RMSE when the model carries one (`sigma_source`), else the holdout RMSE; `independent` is true only when the runs that set the error bar share no run with the test runs |
| `test_domain_coverage` | test runs | warn: under half the test rows are inside the trained hull (accuracy is then mostly extrapolation); reports in/out-of-domain accuracy |

A verdict never upgrades trust: a passing model is still a learned comparison model, and a
distilled one is still `measured:false`.

**Safe activation (2026-12-08).** The *active* checkpoint is the one a scenario's `modelEntry`
resolves by default, so activating a bad model changes later runs. With `--activate --validate`
on `train` (or `activate: true` and `--validate` on a search) the checkpoint is validated first
and becomes active only when the verdict is `pass` or `warn`. On `fail` the previously active
checkpoint stays active, and the job reports `activation {activated: false, reason}`. For
example, a retrain whose `test_accuracy` gate fails leaves the earlier version in use. Without
`--validate`, activation still happens and the reason says the checkpoint was not validated.
`trech-ml activate <id>` refuses a checkpoint whose latest validation failed; `--force`
activates it anyway. A definition can also name
[inference jobs the checkpoint must pass](#jobs-a-model-must-pass-before-it-becomes-active).

**Cancelling a job (2026-12-08).** Ctrl-C (SIGINT) or SIGTERM on `train`, `search` or
`validate` stops the Python trainer: SIGTERM first, SIGKILL after 3 s. The CLI removes the
job's staging files and, for a search, the candidate checkpoints it had registered. It
registers no best model, activates nothing, records no search report, prints a `cancelled`
event and exits with code 130. Checkpoints that earlier definitions of the same `train` command
had finished stay registered. Studio's **Stop** button sends the same SIGTERM and returns
immediately (since 2026-12-09; before, the window froze for up to 8 s): the button reads
"Stopping…" while the CLI cleans up, the log reports the cancellation when the process exits,
and a timer kills the process if it is still running 8 s after Stop. Closing Studio still waits
for the cleanup. Searches also emit `progress` events
(`done`, `total`) before each candidate.

**Committed-model audit.** `PYTHONPATH=tools/torch python3 -m trech_torch.validate_model --scan
data projects --audit-json docs/validation/ml_model_audit.json --audit-md docs/validation/ml_model_audit.md` runs the
static gates over every committed `generic_surrogate` model. [`ml_model_audit.md`](../validation/ml_model_audit.md)
is generated; CTest `trech_ml_model_audit` fails when it is stale or a committed model fails a
static gate. It needs no NumPy, so it runs in every CTest environment. It does not re-measure
accuracy; that needs each model's own independent test runs.

**Fresh-run re-checks.** Where a committed model's data producer is reproducible,
[`data/ml_recheck_recipes.json`](../../data/ml_recheck_recipes.json) records it (a Python producer
function, or an engine scenario run with `--seed`, base `params`, per-seed operating points
`seed_params` and an optional `env`), the seeds the model was trained/held out on (refused as
fresh seeds) and new seeds. Engine fresh runs must differ in conditions, not only in seed; an
engine recipe may regenerate its recorded training runs (`training.seeds`). `PYTHONPATH=tools/torch python3 -m
trech_torch.recheck_models --json docs/validation/ml_model_recheck.json --md docs/validation/ml_model_recheck.md`
produces fresh runs under `build/ml_recheck/`, regenerates the original holdout run (its metrics
must reproduce the carried ones, proving the producer has not drifted) and the training run, and
grades the committed model on the fresh runs with the validator. [`ml_model_recheck.md`](../validation/ml_model_recheck.md)
is generated; CTest `trech_ml_model_recheck` fails when a re-checked model or its recipe changed
since (no NumPy needed). `--only <path part>` re-checks just the matching models and, with
`--json`, keeps every other entry of the committed report (since 2026-11-26; before, it dropped
them), so changing one model needs only its own fresh runs.

## Checkpoint store

Default location: `$TRECH_MODEL_STORE`, else `build/model_store/` (git-ignored). The CLI (`--store`)
and Studio (settings `model_store`) accept another directory.

```
index.json                                  trech_model_registry_v1 (atomic rename per write)
index.lock                                  writer lock {pid, at}; stale after 120 s or a dead pid
checkpoints/<name>/<structure_id>/v<NNNN>/  model.json  [model.pt]  definition.json  [manifest.json]
searches/<name>/<stamp>-<hash>.json         search reports
staging/<pid>-<rand>/                       trainer scratch (removed on success; gc removes dead ones)
```

Each `models.<name>` has `active`, `next_version` (monotonic: versions are never reused, even after
deletion) and `checkpoints[]`. A checkpoint has:

- identity and type: `id` (`<name>@v<N>`), `version`, `role` (`final` | `best` | `candidate` |
  `intermediate`), `format`, `structure_id`, `structure`, `structure_label`, `model_kind`;
- IO and size: `inputs`, `outputs`, `links`, `scale`, `parameter_count`, and `files[]` of
  `{format: generic_surrogate|torchscript, path, sha256, size_bytes}` with their total
  `size_bytes`;
- usage: `created_at`, `last_used_at`, `use_count`, `pinned`, and `used_by_runs[]` of
  `{run, at}`: the run directories that loaded the checkpoint, newest last, at most 20 (since
  2026-12-03; `trech-ml touch --run <dir>` and the engine's usage journal add them, a touch by id
  adds none);
- provenance: `definition {file, hash, imported}`, `metrics`, `holdout_source`,
  `trained_from`, `search`, `note`;
- checks: `validation`, `acceptance_required[]` (the jobs its definition names) and `acceptance`,
  which maps each job run on it to its `status`, `at` and `jobs[]` with the report of each.

**Conflict rules.** Registration reads the structure from the JSON weights themselves; a name or a
trainer's claim is not trusted. A file whose structure differs from its definition is refused and
nothing is copied. The common cause is the trainer falling back to a linear model without torch.
A TorchScript file is accepted as the twin of a JSON surrogate. If present, its `.pt.io.json`
sidecar is copied beside the module and verified with the checkpoint. The store checks the
module hash, declared feature order, and optional JSON twin hash. Re-registering the same role
and identical file set, including the sidecar, returns the existing checkpoint. Run usage matches
the module and sidecar identities recorded in provenance.
A version directory is never overwritten.

**Resolution** (`TRECH_ML.resolve`, `trech-ml resolve`) takes an explicit `version`, else the
model's `active` checkpoint, else the newest `final`/`best`. With a definition (or `structure_id`),
an incompatible active checkpoint is skipped. A version that does not match is a **structure
conflict** error; it is never loaded silently.

**Usage** is counted from what the engine actually loaded. `trech-ml touch --run <dir>` matches the
run's provenance `model_artifacts[].sha256` against stored files and counts each run once. Studio
does this automatically after every successful run.

Runs launched elsewhere (a terminal, a script, CTest) are counted too, since 2026-12-04. After
every successful run the engine reads the run_end provenance record it just wrote. For each
loaded model it looks for the store that holds the file: the nearest parent directory whose
`index.json` is a `trech_model_registry_v1` index. The store named by `TRECH_MODEL_STORE` is
checked as well, which catches committed copies of stored checkpoints. The engine then appends
one line to that store's **usage journal**, `<store>/usage.jsonl`:

```json
{"schema":"trech_model_usage_v1","run":"/abs/run/dir","config_hash":"53f3…","provenance_bytes":61063,
 "at":"2026-12-04T03:00:21.349Z","nonce":"1b4c…","models":[{"name":"spectrum_atomic","sha256":"ad85…","path":"…"}]}
```

The engine never takes the store lock and never edits `index.json`. Every store write folds the
journal into the index: `trech-ml list` and `trech-ml usage` do it, and Studio's Models dock
does it whenever it refreshes. Each line counts once, because its nonce is remembered.

A later `touch --run` for the same run is recognised and not counted again. The store matches
the run on its directory, config hash and provenance size, and the CLI reports "already recorded
by the engine". The journal sits in the store, not in the run's output directory, so run outputs
stay byte-reproducible. Recording is best effort: a write error never fails a run. Set
`TRECH_MODEL_USAGE=0` (or `off`) to turn it off for a run.

For example, after `trech run examples/scenarios/spectrum_prediction/spectrum_prediction.js
--output out/s1` with `TRECH_MODEL_STORE=build/model_store`, run `trech-ml usage`. It prints
`engine journal: 1 run(s) recorded; used spectrum_atomic@v1`, and that checkpoint's
`used_by_runs` now names `out/s1`.

**Disk space.** `trech-ml prune` never deletes pinned or active checkpoints, nor the newest
`--keep-last` (default 3) `final`/`best` versions of each model. Optional filters are `--roles`
(e.g. `candidate,intermediate`) and `--unused-days D` (no use and no creation for D days). With
`--max-bytes 2G`, it deletes least-recently-used checkpoints only until the store fits. Without a
size target, it deletes every eligible checkpoint. `delete` refuses pinned/active checkpoints
without `--force`. Both print a dry-run plan and change nothing without `--yes`. `verify` re-hashes
every stored file. `gc` removes unowned directories and dead staging folders.

**Standing budget (since 2026-12-04).** A search registers a checkpoint per kept candidate, so a
store that runs many searches grows without anyone pruning it. `trech-ml budget` stores a disk
policy in the store's index. Every `trech-ml search`, `train` and `register` applies it after
registering its checkpoints, with the same protections as `prune`: pinned, active and the newest
`--keep-last` `final`/`best` versions are never deleted. The checkpoints the command itself just
registered are never deleted either, even with `--keep-last 0` or under a role filter. A budget
needs a size, an age or both:

```bash
node tools/ml/bin/trech-ml.cjs budget --max-bytes 500M --keep-last 2   # set (size)
node tools/ml/bin/trech-ml.cjs budget --unused-days 30 --roles candidate # set (age)
node tools/ml/bin/trech-ml.cjs budget                                   # show
node tools/ml/bin/trech-ml.cjs budget --clear                           # remove
```

The command's output ends with what the budget deleted and the store size after it (the JSON
`done` event of `search` and `train`, and the `register` record, carry it as `budget`). When the
kept checkpoints alone exceed the size, it says the store is still over budget rather than
deleting them. `--no-budget` skips it for one command. For example, with `budget --max-bytes 1
--keep-last 0`, registering a third candidate of a model deletes the two older ones and keeps
the new one. Studio's Models dock shows the budget on its store line.

## Using a stored checkpoint in a scenario

```js
TRECH_INCLUDE("../../../js/trech_ml.js");
TRECH_INCLUDE("../../../ml/definitions/event_step_count.model.js");
const cfg = {
  determinism: { mode: "predictive" },
  models: [TRECH_ML.modelEntry(EVENT_STEP_COUNT, {
    index: "../../../build/model_store/index.json",    // read with TRECH_READ_JSON, relative to this file
    fallbackPath: "data/my_committed_model.json"      // optional; used only if the index/checkpoint is absent
  })]
};
```

`modelEntry` returns `{name, path, scale, registry}`. The `path` is relative to the same base as the
index, so normal model-path resolution applies. `registry` names the checkpoint, its version and
structure, its SHA-256, how it was resolved, and whether the fallback was used. Pass
`withRegistry: false` to omit it. A structure conflict is never replaced by the fallback. The
engine accepts `registry` as an annotation (it is not serialized and does not change the config
hash), so the entry passes `--strict-config`. Studio's Models dock writes such an entry for the
selected checkpoint with **Insert in scenario**, pinning `version` and `structure_id`.

The checkpoint path enters the config, so a different resolved version changes the config hash.
Pin `version` for reproducible studies. Strict mode still disables all inference. Committed,
validated models stay in `data/`; the store is a working area, not a source of truth.

## CLI

```bash
node tools/ml/bin/trech-ml.cjs help
node tools/ml/bin/trech-ml.cjs inspect ml/searches/event_step_count.search.js
node tools/ml/bin/trech-ml.cjs train ml/definitions/event_step_count.model.js [--dry-run] [--activate [--validate]]
node tools/ml/bin/trech-ml.cjs search ml/searches/event_step_count.search.js [--validate] [--dry-run]
node tools/ml/bin/trech-ml.cjs validate event_step_count_search [--test-run DIR]... [--min-r2 0.5]
node tools/ml/bin/trech-ml.cjs harvest ml/harvests/event_step_count.harvest.js [--harvest NAME] [--jobs N] [--dry-run] [--trech BIN] [--reuse-engine-change]
node tools/ml/bin/trech-ml.cjs infer ml/inferences/observer_held_out.inference.js [--inference NAME] [--dry-run] [--trech BIN]
node tools/ml/bin/trech-ml.cjs accept event_step_count@v2 [FILE.inference.js[#JOB]]...     # the jobs it must pass
node tools/ml/bin/trech-ml.cjs register data/cascade_demo/meso_response.json --name cascade_meso   # import
node tools/ml/bin/trech-ml.cjs list --sort uses|recent|name|size
node tools/ml/bin/trech-ml.cjs prune --roles candidate --unused-days 30 [--yes]
node tools/ml/bin/trech-ml.cjs budget [--max-bytes 2G] [--unused-days D] [--roles r] [--keep-last N] | budget --clear
```

`--json` switches every command to JSON lines (events, then a result), which Studio consumes. The
Python interpreter comes from `--python`, `$TRECH_ML_PYTHON`, `$TRECH_PYTHON` or `python3`. It
needs `numpy`, and `torch` for MLPs. `tools/torch` is put on `PYTHONPATH`.

## Tests

- `node --test tools/ml/test/*.test.js` (CTest `trech_ml_models_js`): validation and canonical
  hashing, signatures read from weights, candidate enumeration/budgets, objectives/ranking, sandbox
  errors and time limits, store registration/conflicts/version monotonicity, resolution,
  provenance usage, prune/delete/verify/gc, and orchestration with a fake trainer. That includes
  the torch-missing linear-fallback conflict and an honest search. Also CLI dry-run safety, safe
  activation (a failed validation keeps the earlier active checkpoint; `activate` refuses it
  without `force`), and cancellation (an aborted search removes its candidates and stages; a
  SIGTERM to `trech-ml train` exits 130 with nothing registered). Harvests
  ([`harvest.test.js`](../../tools/ml/test/harvest.test.js), with the stand-in engine
  `fake_trech.cjs`): grid expansion, hashing and errors, training on `h.dirs`, resume, an edited
  grid that renumbers runs (moved, not rerun) or drops them (kept as stale), a changed scenario,
  refusing a foreign directory, a failed run kept as `.failed`, a run a crash left `running`,
  dry run, and SIGTERM (exit 130, the unfinished run removed, the next harvest resumes).
  Inference jobs ([`infer.test.js`](../../tools/ml/test/infer.test.js), same stand-in): malformed
  descriptions, chaining, grading in and out of range, reuse and re-grading, missing inputs, stored
  checkpoints (active, edited on disk), a model swapped while starting, failures and SIGTERM;
  malformed trajectories and groups; and acceptance (not run, passed, failed, a job edited since,
  `--force`, a job without a limit, another model's job, the command line).
- CTest `trech_ml_inference_engine` ([`infer_engine.cjs`](../../tools/ml/test/infer_engine.cjs)): the
  committed observer job on the real engine meets its Geant4 references, is reused, and reports a
  row far outside the training range and a row without an input. Trajectories of models with known
  weights match states worked out by hand to 1e-14 (held and driven inputs, pairs before elements,
  bounds, leaving the training range, a missing input). The furnace jobs meet the exact solution and
  keep their heat to 1e-12. Lifted groups match the NumPy fixture to 1e-9.
- CTest `trech_ml_registry_quickjs`: `trech inspect` of
  [`tests/fixtures/ml_registry/resolve_scenario.js`](../../tests/fixtures/ml_registry/resolve_scenario.js).
  The same library runs in QuickJS, resolves the active checkpoint via `TRECH_READ_JSON`, and
  refuses a structure conflict.
- `studio/tests/test_models.py`: registry/inspection parsing, live draft inspection with line
  numbers, pin/activate/prune/delete/usage through the real CLI, the validation verdict, Stop
  cancelling a running job cleanly without blocking, and the kill after the grace period.
  Harvest files: discovery, the template inspects to four runs, and Stop on a running harvest
  removes only the unfinished run.
- CTest `trech_ml_model_audit` ([`tests/test_ml_model_validation.py`](../../tests/test_ml_model_validation.py)):
  audit staleness, static gates on crafted models (unknown activation, broken chain, v1 links,
  exp overflow, negative carried R²). With NumPy: holdout reproduction, leakage by directory and
  by replayed configuration, the accuracy threshold and coverage. With torch: a per-layer
  tanh/relu MLP, its TorchScript twin parity and the linear baseline. Set networks: the committed
  v3 fixtures ([`tests/fixtures/ml_set_networks/`](../../tests/fixtures/ml_set_networks)) reproduce
  their reference outputs in pure Python and NumPy, and malformed layouts fail `structure`; with
  torch an MPNN trains and its TorchScript twin matches. Calibration-run error bars report an
  independent check; the run-level interval picks the exact conformal rank and reports whether
  its guarantee holds; fresh-run re-checks run end to end with a Python producer and a stand-in
  engine binary (per-seed operating points, env, regenerated training runs), and a drifted
  producer fails.
- `test_generic_surrogate` (CTest `trech_generic_surrogate`): the C++ v3 evaluator matches the
  NumPy reference outputs of both fixtures to 1e-9, is invariant to permuting element blocks,
  ignores absent elements, and rejects malformed layouts.
- CTest `trech_ml_model_recheck`: the fresh-run re-check report is current.
- CTest `trech_group_hierarchy` / `trech_group_hierarchy_py`: recursive group-lifting parity and
  blocking rules ([group lifting](group_hierarchy.md#tests)).

## Limits

- A harvest runs on this machine only (`--jobs` runs several at once); there is no remote
  execution yet. Resuming sees the files the run's JavaScript included or read, the
  `trech` command's files, the models it loaded, the PubChem records it read (since
  2026-12-21) and the environment variables above (since 2026-12-23), not the shared libraries the binary loads (Geant4) or the Geant4 data sets: after
  updating those, delete the runs or change the harvest. Inference jobs share the last limit.
- An inference job runs in one engine process on this machine and does not choose between rival
  models with its references. A trajectory has fixed links, steps of one length and no random draws
  (`ctx.react`), and its models are files or stored checkpoints, not laws learned during the run.

- Only `generic_surrogate_v1/v2/v3` JSON (+ TorchScript twin) checkpoints are stored. Stratifier,
  optics-ridge and other loader formats are not registered yet.
- Structures are dense MLPs (per-layer widths; silu/tanh/relu/sigmoid), linear models, and
  DeepSets/MPNN set networks with one hidden activation. No residual/normalization layers,
  attention, or graphs other than the complete graph over present elements; the spectrum
  project's catalogue remains separate.
- Whole-run folds need at least K distinct units (runs, or groups of runs replaying one
  configuration); runs without a provenance `config_hash` cannot be grouped.
- The run-based validator needs the model's training/test run directories. Committed models are
  re-checked on fresh runs only where a recipe records a producer: the three discrete operators,
  the three glass set-network conduction models, the five glass-furnace operators and the
  polyurethane reaction operator. The particle observer, spectrum models and illustrative maps are
  audited statically only. The glass-furnace and polyurethane originals cannot be regenerated
  (their harvest commands were not recorded and the glass scenario has since gone 3D), so their
  re-checks grade the committed models on fresh points of the CURRENT scenarios, with no holdout
  reproduction.
- The engine journals usage only for models it can tie to a store: a file inside one, or any file
  when `TRECH_MODEL_STORE` names the store. A committed copy run without that variable is not
  counted. A lab kernel's `BeamOn` batches each journal a line.
