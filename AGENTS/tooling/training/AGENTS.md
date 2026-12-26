# Training tools, model data and feature schemas — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [Multi-scale inference](../../engine/inference/AGENTS.md) · [Coverage, uncertainty and trust](../../engine/inference/trust/AGENTS.md) · [Tests and validation ownership](../validation/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

- **Structures through torch:** `train_surrogate.py` trains uniform (`--hidden/--depth`) or
  per-layer (`--widths 32,16,8`) MLPs with silu/tanh/relu/sigmoid hidden activations
  (`--activation`/`--activations`), exactly the set `GenericSurrogate::parseActivation` evaluates;
  `_mlp_layers_json` reads each layer's activation from the torch module. Keep the three lists
  (trainer `ACTIVATIONS`, `js/trech_ml.js` `ACTIVATIONS`, C++ parser) in lock-step: the C++ loader
  maps an unknown name to identity silently, which the validator's `structure` gate fails.

- **Set networks (DeepSets/MPNN):** `--network deepsets|mpnn` exports `generic_surrogate_v3`.
  [`set_networks.py`](../../../tools/torch/trech_torch/set_networks.py) owns the arithmetic contract
  and its torch/NumPy/pure-Python twins; the C++ evaluator mirrors it (ascending element order,
  raw-mask presence, shared per-element scalers). Changing any of them means regenerating
  `tests/fixtures/ml_set_networks/` (`regenerate.py`, torch venv) and keeping the 1e-9 C++
  parity test green. `set_networks` imports NumPy lazily: the validator's static gates use its
  pure-Python parts under interpreters without NumPy.

- **Recursive group hierarchies:** [`hierarchy.py`](../../../tools/torch/trech_torch/hierarchy.py)
  (`trech-train-hierarchy`) trains the levels `ctx.lift` evaluates. It owns the plan
  (`trech_group_hierarchy_plan_v1`) and sample (`trech_group_samples_v1`) formats, replays the
  engine partition (`partition`/`build_structure`), and trains every level end to end in torch
  on the chain's own predictions. Each level reuses `set_networks.build_torch`. Supervised outputs
  and named latents (`<level>_h<i>`, exported as `group_lift.latent_outputs`) can mix; the top
  level must be supervised. Trust blocks are computed on the exported JSON through `lift_np`
  (engine blocking rules): domain on chained training inputs, `holdout.input_source:
  "chained_predictions"`, run-level interval from calibration samples. Changing the grouping
  order, synthesized features, or padding rule means changing `GroupHierarchy.cpp` and regenerating
  `tests/fixtures/ml_group_hierarchy/` (`regenerate.py`, torch venv). Contract:
  [`docs/inference/group_hierarchy.md`](../../../docs/inference/group_hierarchy.md).

- **Error bars on separate runs:** `--calibration-runs` / `training.calibrationRuns` set the
  carried `prediction_interval` (+ calibration RMSE, runs listed in the block). The trainer
  harvests each calibration run separately, so the half-width is a run-level (grouped) conformal
  quantile; `run_level_guarantee` is true only with ≥ c/(1−c) runs (9 at 0.9). Use
  `_conformal_quantile` (exact order statistic) for any new conformal score, never `np.quantile`.
  The validator's `sigma_calibration` uses that σ first and reports `independent` only when the
  error-bar runs share no run with the test runs. Search candidates are never calibrated; only
  the trained/refit model is.

- **Set networks in scenarios:** a v3 model is evaluated by the batched operators like any
  named-IO model; per-element sets travel as `aux` arrays. `glass_from_sand`
  (`conduction_source=set_network`) is the first user; its models come only from
  [`build_glass_conduction_set_models.py`](../../../tools/torch/build_glass_conduction_set_models.py),
  which records runs and commands in `data/glass_furnace_conduction_set/build_record.json`.
  Rebuild them (and the re-check report) when the harvest rows or neighbour features change.
  The conservative variant (`conduction_source=conservative_set`, 2026-12-08) is one antisymmetric
  pair message for `ctx.interact`, from
  [`build_glass_conservative_conduction.py`](../../../tools/torch/build_glass_conservative_conduction.py).
  It is fitted through per-cell sums of messages and exported as a doubled MLP that computes
  `g(a,b) − g(b,a)`, so it is exactly antisymmetric without engine support. Rebuild it alongside
  the set models; `glass_conservative_set_conduction_matches_pair` checks the run and the
  committed model's antisymmetry.
- **Message-passing pair operators** (2026-12-26):
  [`build_glass_message_passing_conduction.py`](../../../tools/torch/build_glass_message_passing_conduction.py)
  trains the stages of a multi-pass `ctx.interact` operator end to end on whole lattices and exports
  each stage as a basis-head `generic_surrogate_v2` (`send_1`, `send_2`, `exchange`, `build_record.json`
  in `data/glass_furnace_conduction_passes/`). It runs the engine itself (13/3/9/5 whole-run splits),
  fits 0–3 sums in parallel processes and takes the fewest within 10% of the best validation loss,
  among those that amplify no pattern on the validation lattices at 10–60 s (`amplification_by_step`,
  the step matrix's largest eigenvalue without the uniform mode). Each training lattice also carries a
  random field and the operator's current worst field (power iteration on its error), with targets from
  the pair law over the whole step (`exact_change`, `worst_pattern_weight`): fitted to smooth furnace
  fields alone, the step multiplied a checkerboard by 1.9 at every 60 s. Do the same for any learned
  linear step that will be repeated. About 13 minutes on a laptop. Teacher runs use `grouping="declared"`, so that no routing error
  can enter the teacher. If the chosen depth changes, update `CONDUCTION_PASS_MODELS` in the
  scenario. CTest `trech_message_passing_conduction` checks the committed files and engine/Python
  parity; the sealed test runs must not be used to tune anything (four earlier ones were, and were
  moved into training).

- **Fresh-run re-checks:** [`recheck_models.py`](../../../tools/torch/trech_torch/recheck_models.py)
  + [`data/ml_recheck_recipes.json`](../../../data/ml_recheck_recipes.json) re-grade committed
  models on newly produced runs (Python producer or `trech run --seed`), refusing seeds the model
  saw and regenerating the original holdout to detect producer drift. Engine recipes give each
  run its operating point (`seed_params`), may carry `env` (e.g. `TRECH_PUBCHEM_CACHE_DIR`) and
  may regenerate recorded training runs (`training.seeds`). Regenerate
  [`docs/validation/ml_model_recheck.md`](../../../docs/validation/ml_model_recheck.md) (+ `.json`) whenever a recipe or a
  re-checked model changes; CTest `trech_ml_model_recheck` guards staleness without NumPy.
  `--only` with `--json` merges the re-checked models into the committed report.

- **Occupancy bins are numpy's.** `train_surrogate.input_domain` counts with
  `numpy.histogram`; the engine (`GenericSurrogate::occupancyBin`), the C++ trainer and
  `validate_model.occupancy_bins` all apply numpy's edge correction, checked against
  `numpy.histogram` by `trech_occupancy_bins_numpy`. Never index bins with the scaled value alone:
  it lands one bin off within about one ulp of an edge.
- **Independent validation:** [`validate_model.py`](../../../tools/torch/trech_torch/validate_model.py)
  (`trech-validate-surrogate`, `trech-ml validate`) grades a model with named pass/warn/fail/skip
  gates ([contract](../../../docs/inference/ml_models.md#validating-a-model)). Static gates are pure Python;
  run-based gates (leakage by directory and by replayed provenance configuration, test accuracy,
  holdout reproduction, ridge baseline, σ calibration, domain coverage) need NumPy and the model's
  training/test runs; TorchScript parity needs torch. `--scan` writes the committed audit
  [`docs/validation/ml_model_audit.md`](../../../docs/validation/ml_model_audit.md) (+ `.json`), guarded by CTest
  `trech_ml_model_audit`: regenerate it whenever a committed model under `data/`/`projects/`
  changes. A verdict never upgrades a trust label. The `portable_metadata` gate fails a committed
  model whose metadata holds an absolute path (warn for ad-hoc validation); report writers
  (`trech_validation.report`, `scripts/validate_{glass_of_water,optics_surrogate}.py`) record run
  directories through `portable_path` (repository-relative, else `~/…`).

- **Evolvo is optional offline tooling:** pinned submodule `thirds/evolvo`; adapter/trainer
  `tools/torch/trech_torch/evolve_structure.py` evolves bounded MLP definitions, selects on
  validation runs and reports accuracy on separate test runs. Never import it into C++/Studio or
  present genetic candidates as Geant4 truth. Ordinary surrogate training accepts `--depth N`.
  `tools/torch/trech_torch/evolve_architecture.py` (`trech-evolve-arch`) searches whole
  architectures in Evolvo's GFSL-NN language (`thirds/evolvo/src/evolvo/nnarch`). The search
  learns slot/mutation weights per discovered context group, size pressure from a loss/size
  frontier, and per-candidate epoch stopping. Dense chains export as native
  `generic_surrogate_v1`; other architectures export as TorchScript + sidecar plus a
  non-loadable `trech_evolved_arch_v1` record. The general language/search lives in Evolvo; the
  adapter only harvests, scales, exports and records provenance
  ([contract](../../../docs/inference/evolvo_architectures.md)). Pull Evolvo before using it (Evolvo workflow).
  `compare_search.py` (`trech-compare-search`) grades search strategies on one rows table:
  strategies only propose genomes; one `TorchTask` trains them all with the same budget of
  distinct candidates (its `Recorder` raises `BudgetExhausted`, an `Exception` that is not a
  `RuntimeError`, because both searches swallow `RuntimeError` as a failed candidate).
  `tools/torch/trech_torch/arch_worker.py` is the engine's worker (`trech arch`): request/result
  `trech_arch_request_v1`/`_result_v1` and classic seed genomes. The worker always searches the
  whole language, because LibTorch is required. It refuses the removed `engine_native_only`. The
  engine (`ArchitectureGenerator`) owns the decision: accept, keep the reference on a loss, and
  fail on anything else, with no fallback ([engine inference handbook](../../engine/inference/AGENTS.md)).

- **Domain specialists:** `trech-train-domain-specialists` reads disjoint fit,
  selection and test runs, measures projected splits in training coordinates and requires
  independently recurring support. Candidates must improve on the selected parent and the affine
  baseline on each of at least two selection runs. The fused TorchScript artifact applies frozen
  membership planes and per-domain support before dispatch. The final report keeps both routed
  and pooled errors per domain and run. See the
  [study and handoff recipe](../../../docs/inference/multiscale_domain_study.md).

- **Online domain learner companion:** [`domain_learner.py`](../../../tools/torch/trech_torch/domain_learner.py)
  (`trech-domain-learner`) never re-decides a domain. `budget` reads `trech budget`; `extract` copies
  a run's final `ctx.learnDomains` state into a `trech_domain_learner_v1` artifact with provenance
  (rows only with `--keep-rows`); `replay` is the NumPy twin of frozen routing and prediction
  (bounded extrapolation, target-range clamps, residual networks, predictor choice, the
  joint-support remoteness rule, the residual-network bound; a `ridge+trend`
  choice replays as ridge because a restored learner has no trend history, exactly like the engine);
  `specialize` trains per-domain residual MLPs in PyTorch on the reservoir rows with the engine's
  input transform and keeps one only where a temporal holdout beats the domain's ridge law by 10%
  and the ridge law is not already exact (residual above 1e-6 of the target variance).
  Keep the twin, `DomainLearner::predictionBasis`/`lawPredict` and the residual-network layout
  (`tanh`, `tanh`, linear; six tensors) in lock-step; CTest `trech_domain_learner_numpy` guards it.
  [`study_domain_learning.py`](../../../tools/torch/study_domain_learning.py) runs the campaign
  (train chain with reservoir warm starts → freeze → specialists → held-out evaluate/deploy and
  observer comparison) for `furnace`, `lamp` and `efflux`. All three run the deploy pass and
  compare it with the scenario's own law through per-scenario observers: furnace products and
  temperatures, the lamp's frame observers (`tools/validation/trech_validation/lamp_observers.py`),
  efflux clearance against its operator tolerances. NumPy parity is reported with its row count.
  `--no-specialists --reuse-models` regrades a campaign without PyTorch.

- **Capacity from the computational context:** `trech budget [--features n --targets m]` prints the
  host `ComputeBudget` (threads, memory, measured LibTorch matmul GFLOP/s) and the derived learner
  and specialist capacity. `trech-train-domain-specialists --width auto --epochs auto` (and
  `study_atomic_domains.py`) size specialists from it and record the budget in the manifest.
  `TRECH_COMPUTE_BUDGET` pins it for reproducible sizing on another host.

- **Routing domains:** `tools/torch/trech_torch/routing_domain.py`
  (`trech-measure-routing-domain`) measures a model's `routing_domain` (min/max/std of named
  per-element facts the law does not read) from harvested rows. It writes the block into the
  model with its row count and repository-relative source runs, refuses features that are
  already inputs and never touches the weights. The engine uses it only for domain routing
  ([engine inference handbook](../../engine/inference/AGENTS.md)). Test: `trech_routing_domain`.
  [`build_glass_routing_domains.py`](../../../tools/torch/build_glass_routing_domains.py) does this for
  the furnace's 16 operator files on four lattice sizes and eight temperatures, then grades the
  engine's routing on sizes and temperatures it did not measure (`--check-only` only grades; about
  4 minutes with `--jobs 6`). Rerun it when the furnace's cell contents or operators change, then
  refresh the model audit and re-check reports, because the model files change.

- **Bounded fraction targets:** `trech-train-surrogate --logit-outputs ...` fits finite targets
  strictly inside (0,1), exporting v2 `sigmoid` inverse links after destandardisation. It does
  not silently clip endpoints or add pseudocounts; any MC smoothing is a dataset-builder decision
  recorded alongside unchanged raw labels. Training/holdout metrics are decoded fraction errors.
  Identity/exp/sigmoid may coexist; unlinked models retain v1. C++ and NumPy/Python TorchScript
  tests cover saturation, encoded overflow rejection, mixed links and invalid declarations.

- **Actual MC observer builder:** [`build_particle_observer_models.py`](../../../tools/torch/build_particle_observer_models.py)
  harvests strict serial photon counts/energy moments, consumes the existing lower learned
  response, selects weights on explicit development cases and freezes them before final cases.
  `data/particle_observer/` retains raw labels/hashes, metrics and the failed first attempt.
  [`particle_observer_cache.py`](../../../tools/torch/particle_observer_cache.py) binds future
  cache reuse to script, engine, lower-model and feature-source bytes, verifying them after
  harvesting before publication. Legacy caches miss; no historical identities are invented.
  Rebuilding is explicit offline scientific work, never a normal dependency/build step.

- **Feature/composition schemas stay in lock-step** across C++, the Python trainers, and
  [`tools/torch/trech_torch/dataset.py`](../../../tools/torch/trech_torch/dataset.py): event features
  `FeaturePipeline::kSchemaId` (`trech_event_features_v1`) and optics `kCompositionElements`
  (14 slots incl. `I` + density). `OpticsSurrogate::encodeComposition` renormalises all 14 slots.

- **[`tools/torch/trech_torch/`](../../../tools/torch)** — the harvest→train→plan pipeline.
  [`dataset.py`](../../../tools/torch/trech_torch/dataset.py) schema-locked harvesting + dimension-scale
  bands (keep in lock-step with the C++ schemas); `train_optics_surrogate.py` /
  `train_event_stratifier.py` / `train_surrogate.py` (console scripts `trech-train-*`; `.json`
  paths + planner are numpy-only, `.pt` needs the `[torch]` extra);
  [`distill_discrete_scenario_operators.py`](../../../tools/torch/distill_discrete_scenario_operators.py)
  owns the validation-only H2O/efflux/osmotic teachers and regenerates their portable
  models/manifests (`--only` retrains a subset). Two rules from the osmotic models: a learned
  velocity response under velocity memory γ amplifies a constant bias by 1/(1−γ), so train the
  velocity *change* on mirrored (−v, −noise) pairs and check the stationary drift, not only R²;
  a certain `ctx.react` outcome is a target past the [0,1] bound (±0.25) so the clamp makes it
  exact, and its quality is the clamped verdict's exactness, which R² understates;
  `plan_experiments.py` (active-learning coverage → `geant4_experiment_plan.json`; `--models`
  reads a trained model's exported domain and names the **operating points to simulate next**
  in raw input units — per-feature empty bins and the joint gaps between the regions training
  actually covered).

### JS model definitions and checkpoint store — [`tools/ml/`](../../../tools/ml) · [`js/trech_ml.js`](../../../js/trech_ml.js) · [`ml/`](../../../ml)

Store budget (2026-12-04): `index.json` may carry `budget`; `ModelStore.applyBudget({protect})`
prunes with it, never deleting the `protect` ids, and `trech-ml search`, `train` and `register`
call it after registering with their new checkpoint ids (unless `--no-budget`). Per checkpoint the
index also keeps `used_by_runs[]` (≤ 20, newest last) since 2026-12-03.
Engine usage journal (2026-12-04): after each successful run `src/core/ModelUsage.cpp`
(called from `GeantRunner`) appends a `trech_model_usage_v1` line to `<store>/usage.jsonl` of
every store holding a loaded model (parent `index.json` walk, plus `TRECH_MODEL_STORE`;
`TRECH_MODEL_USAGE=0` turns it off). `ModelStore.mutate` claims the journal by rename, folds it
(nonce keys in `touched_runs`, `engine_runs[]` for matching), and deletes it after the index is
written. `touchRun` passes `engineMatch {run (realpath), config_hash, provenance_bytes}` so a
Studio touch of a journalled run is not counted twice. CLI `trech-ml usage`; `list` folds first.
Studio's `ModelsPanel.ingest_engine_usage` runs on every registry refresh when lines are pending.

Contract: [`docs/inference/ml_models.md`](../../../docs/inference/ml_models.md). `js/trech_ml.js` is host-neutral
(QuickJS + Node). It provides `defineModel`/`defineSearch` validation, `structure_id` (FNV-1a-64
over the exported layer plan + IO + links), deterministic candidates, objectives/ranking,
`checkpointSignature`, read-only `resolve`/`modelEntry`, the repeated-seed `lossStats` /
`select` (min-loss or one-standard-error rule, tie band = two combined standard errors, or two
standard errors of the paired per-fold differences when candidates carry `fold_means`), and the
whole-run `runFolds` / `foldStats` (`runFolds` deals runs sharing a group key as one unit;
the orchestrator passes each run's provenance `config_hash`, so replays never straddle a fold). Set-network structures (`deepsets`/`mpnn`) are canonical with
every key present; their plan is the v3 `network` block reduced to `[in, out, activation]` lists.
Structures are canonical: a uniform per-layer spelling normalizes to `{width, depth,
activation}` so identities predating per-layer plans are unchanged. `tools/ml/lib/` is Node-only.
`load.js` evaluates definition files in a `vm` sandbox with a time limit. The sandbox has
`TRECH_TRACE`, `TRECH_LOG` and `console` from [`js/trech_trace.js`](../../../js/trech_trace.js)
(the Python trainers have the same API in [`trech_torch/trace.py`](../../../tools/torch/trech_torch/trace.py):
env-configured, `host: "python"` records, `array`/`linear_fit` for numpy, `training(...)` context
with `epoch(i, loss)`, `exported`, `announce` runtime, `role`, tallies and a `python summary` at
exit; `evolve_architecture.TracedEvaluator` wraps Evolvo's `TorchTask` only while tracing and
forwards attribute reads/writes; gate `tests/test_python_trace.py`, CTest `trech_python_trace`;
the Node loader sandbox uses
`createTrace` (level from `$TRECH_TRACE`, default info; warn/error always kept); the result's
`logs` keeps one text line per record (the pre-trace format for plain `console.log`) and `records`
the `trech_trace_v1` objects. `store.js` is the
**only writer** of `trech_model_registry_v1`, with a lock and atomic index; `recordValidation`
keeps validator reports under `validations/` and the verdict on the checkpoint. `orchestrate.js`
spawns `trech_torch.train_surrogate` / `evolve_structure` / `validate_model` and registers their
outputs; with `repeats` it trains extra seeds into staging only (seed 0 is the registered one);
with `runFolds` it trains every candidate per fold × seed (fold 0 / seed 0 registered), refits the
winner on all fold runs and validates it against those runs. `store.js` counts parameters with
`planParameterCount` (dense lists and v3 plans).
`bin/trech-ml.cjs` is the CLI (`--json` for Studio).
Jobs are cancellable and activation is validation-gated (2026-12-08): `Orchestrator` takes an
`AbortSignal`; `runProcess` sends the trainer SIGTERM then SIGKILL after `KILL_GRACE_MS` (3 s);
a cancel (or a signal aborted by the time the child exits, since a terminal Ctrl-C reaches the
child's process group) throws `JobCancelled`, removes staging and, in a search, every checkpoint
it registered (candidates and an unfinished best), records no report and activates nothing. The
CLI aborts on SIGINT/SIGTERM for `train`/`search`/`validate`/`harvest`/`infer`/`accept` and exits 130 with a `cancelled`
event. `_activate` runs after validation and skips a `fail` verdict (`activation {activated,
reason}` on the record and report); `store.activate` refuses a failed-validation checkpoint
without `force` (`trech-ml activate --force`). Searches emit `progress {done, total}`. Studio's
`ModelJob.stop` returns at once (2026-12-09): it sends SIGTERM, emits `stopping` (the dock shows
"Stopping…" and disables the button), and a single-shot `QTimer` kills the process if it is still
running after `STOP_GRACE_MS` (8 s); `finished` reports exit 130 as cancelled. A repeated Stop
sends nothing new. `stop(wait=True)` blocks instead and is used only by `ModelsPanel.shutdown`.
Tests: three Node cases in `tools/ml/test/ml.test.js` (the fake trainer's `FAKE_SLEEP_MS`,
`FAKE_SLEEP_AFTER` and `FAKE_COUNTER_FILE` make a job to cancel) and
`studio/tests/test_models.py::test_stopping_a_model_job_cancels_it_cleanly` (Stop returns within
0.5 s) and `::test_stop_kills_a_job_that_ignores_sigterm_after_the_grace_period`.
Harvests (2026-12-14): `TRECH_ML.defineHarvest` (`trech_ml_harvest_definition_v1`) expands a
scenario × `params` grid × seeds into runs with `run_hash`/`harvest_hash` (fnv1a64 of canonical
JSON) and `dirs`; `Orchestrator.harvest` runs `trech run` per run straight into its directory
behind a `harvest_run.json` marker (`running` → `complete` with scenario SHA-256 and provenance
`config_hash`, plus `scenario_sources` copied from the run's provenance since 2026-12-16),
resumes by run hash while the scenario and every recorded source/data file keep their bytes
(`changedSource`; a marker without `scenario_sources`, from an older engine, falls back to the
scenario bytes and is reported `source_check: "scenario_bytes"`; a rerun names the changed file in
`rerun_because`). Since 2026-12-21 a run is also reusable only while the `trech` command's files
(`engineIdentity`: SHA-256 of each command part that is a file, cached by size and mtime; in the
manifest and every marker as `engine`) and the run's other inputs (`provenanceInputs`: loaded
models from `model_artifacts` with their `.io.json` sidecars, PubChem records from
`pubchem_inputs`; in the complete marker as `inputs`) keep their bytes (`changedInput`; models
resolve from the root, then the scenario directory, PubChem through the engine's cache
directories). `Orchestrator` option `reuseAcrossEngine` (CLI `--reuse-engine-change`) skips the
engine check and marks reused runs `engine_changed`; reused entries carry `inputs_checked`.
Since 2026-12-23 `jobs` (CLI `--jobs`, Studio's "runs at once") keeps up to N `trech` children
alive: everything before a child starts stays synchronous and in grid order, `execute` never
rejects, a failure sets `failure` and starts nothing new, and `finish` waits for the running ones
before it writes the manifest. Keep new per-run preparation synchronous, or two runs can race for
one parked directory. `engineEnvironment` records the variables that change results
(`RESULT_ENVIRONMENT`); add any new such variable of the engine there. The harvest also
relocates finished runs of an edited grid via `.relocate/`
(dropped ones stay or move to `stale/`, never deleted), refuses foreign directories, keeps a
failed run as `.failed`, and on cancel removes only the unfinished runs; the manifest is
`<output>/harvest_manifest.json` (`trech_ml_harvest_v1`). The binary comes from `--trech`,
`$TRECH_BIN`, else the newer of `build/{rel,dev}/trech` (`trechCommand`). Studio runs
`*.harvest.js` as `ModelJob("harvest")` (`job_command`). Tests: `tools/ml/test/harvest.test.js`
(stand-in engine `fake_trech.cjs`) and the harvest cases of `studio/tests/test_models.py`.
Inference jobs (2026-12-23): `TRECH_ML.defineInference` (`trech_ml_inference_definition_v1`) lists
models (a registry name/definition with optional `version`, or `{path, name, scale}`) and rows (or
an `inputs` grid, through the `gridAxes`/`gridPoints` helpers it shares with harvests).
`Orchestrator.inferencePlan` resolves the models to files with SHA-256 and names the run directory
`<output>/runs/<key>` after everything the predictions depend on; `Orchestrator.infer` runs
[`tools/ml/engine/inference_job.js`](../../../tools/ml/engine/inference_job.js) once (`ctx.cascade`
per row in `onRunStart`), checks that provenance names the same model bytes, touches registry usage
and writes `<output>/inference.json` (`trech_ml_inference_v1`). References must never enter
`job.json`: they are graded in Node. A new input of the engine's result must enter the key, or a
stale run is reused. The CLI is `infer` (exit 1 on a missed `maxRmse`); Studio runs `*.inference.js`
as `ModelJob("infer")` and reports a missed limit apart from a failure. Tests: `infer.test.js`
(stand-in engine), CTest `trech_ml_inference_engine` (real engine, the committed jobs) and
`studio/tests/test_models.py`.
Jobs over time and sets (2026-12-26): a job has one `kind`: `rows`, `trajectories` (a state stepped
by `ctx.interact` for models `on: "pairs"`, then `ctx.evolve`) or `groups` (`ctx.lift`, one model per
level). The normalised entries always sit in `rows`; a plain row job keeps its earlier hash. The
driver declares the step models by `operator_role`, so the engine routes rivals by domain; do not
let a job pick among them. `inferenceSamples` turns every kind into (key, reference, predicted,
outside, time) for one `gradeInference`. A trajectory point counts as in range only if no model had
left its range and no element was uncovered up to that step. The range check skips the linear terms
of a basis head, so an unstable operator can diverge without a flag (the first message-passing
conduction did): grade operators over many steps, not one. Starting states and references of the two committed rollouts come from
[`tools/ml/evidence/build_rollout_evidence.cjs`](../../../tools/ml/evidence/build_rollout_evidence.cjs)
(8 s); `foam_parcel_teacher.js` includes the foam scenario and calls its own reference law.
Acceptance (2026-12-26): `acceptance` on `defineModel`/`defineSearch` lists `file.inference.js[#job]`.
It enters `definition_hash` only when given, never `structure_id`. The store keeps
`acceptance_required` and `acceptance {ref: {status, jobs, at}}` per checkpoint;
`ModelStore.acceptanceProblems` is the one rule for refusing. `Orchestrator.accept` binds the
checkpoint under test to the job's model entry of that name (`candidate`) and writes a separate
report. `Orchestrator.activate` also refuses a pass whose job's `inference_hash` changed since; go
through it rather than `store.activate`. `_activate` (train, search) runs the jobs itself.

- **Pitfalls:** structure is read from the checkpoint's weights, so a torch-less trainer's
  linear fallback is a *conflict*, never a silently mismatched checkpoint. Versions are
  monotonic and never reused. Search candidates rank on selection runs only; the deployed `best`
  carries test-run accuracy, or is labelled `selection_runs` (optimistic). Studio and scenarios
  never write the store. The store (`build/model_store/`) is a working area; committed validated
  models stay in `data/`.
- **Tests:** `node --test tools/ml/test/*.test.js` (CTest `trech_ml_models_js`, fake trainer
  `tools/ml/test/fake_python.cjs` incl. seed noise and a fake validator), CTest
  `trech_ml_registry_quickjs` (QuickJS resolution fixture under `tests/fixtures/ml_registry/`),
  CTest `trech_ml_model_audit` (`tests/test_ml_model_validation.py`, under the required
  `TRECH_ML_PYTHON`; a missing NumPy or torch fails it), Studio
  `studio/tests/test_models.py`.

### Committed models & data — [`data/`](../../../data)

Source-of-truth learned models and fixtures (NOT generated build output): the bounded quantum-reference
models/rows and pinned PubChem comparison fixtures under [`data/molecular_series/`](../../../data/molecular_series)
(see `docs/scenarios/molecular_series.md`), the Geant4-trained shared atom/molecular particle-response
models and pinned labels under [`data/particle_molecule/`](../../../data/particle_molecule)
(see `docs/inference/particle_molecule.md`), and cascade stage models
([`data/cascade_demo/`](../../../data/cascade_demo), [`data/glass_cascade/`](../../../data/glass_cascade),
[`data/beaker_cascade/`](../../../data/beaker_cascade), [`data/lava_lamp_cascade/`](../../../data/lava_lamp_cascade),
[`data/briggs_rauscher_cascade/`](../../../data/briggs_rauscher_cascade),
[`data/polyurethane_cascade/`](../../../data/polyurethane_cascade),
[`data/elephants_toothpaste_cascade/`](../../../data/elephants_toothpaste_cascade)),
[`data/discrete_operators/`](../../../data/discrete_operators) (promoted H2O-cycle and efflux
transport/crossing distilled models + independent-holdout manifests),
[`data/glass_furnace_cascade/`](../../../data/glass_furnace_cascade) +
[`data/glass_furnace_operators/`](../../../data/glass_furnace_operators) (the illustrative teacher family
for `glass_from_sand.js`: property stages, per-material thermal/chemistry operators and the six
per-pair-material conduction maps) +
[`data/glass_furnace_operators_trained/`](../../../data/glass_furnace_operators_trained) (the five
**distilled** per-material operators + manifests — measured meso hull, occupancy, band and
independent held-out metrics; the promoted `physics_source=operator` default),
[`data/glass_material/`](../../../data/glass_material) +
[`data/sealed_water/`](../../../data/sealed_water) (2026-12-23: seven glass-property and water-film models for
`trech_glass.js`, whose inputs are Geant4's element number densities, and two sealed-water models for
`glass_vessel_burst`; all distilled by `distill_glass_operators.py` from published formulas, `measured:false`),
[`data/optics_surrogate_ridge.json`](../../../data/optics_surrogate_ridge.json),
[`data/optics_refraction.json`](../../../data/optics_refraction.json) (index model with a stated error, 2026-12-26;
both retrain with `scripts/validate_optics_surrogate.py --export … --export-refraction …`),
[`data/optics_handbook_anchors.json`](../../../data/optics_handbook_anchors.json) (logged deltas only —
never feeds the extractor), and the read-only legacy `data/pubchem/` fallback.
