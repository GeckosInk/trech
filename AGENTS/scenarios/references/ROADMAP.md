# Independent process references — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Related owners: [Reusable solution and material processes](../processes/ROADMAP.md) · [Scenario and process editing](../../studio/authoring/ROADMAP.md) · [Builds, dependencies and optional backends](../../tooling/dependencies/ROADMAP.md).

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P2** · R1 · Deterministic host math residuals: cross-host golden runs (the embedded V8 backend installs `trech_dmath` natively and refuses `**`, 2026-11-21). (owned by the [engine/runtime queue](../../engine/runtime/ROADMAP.md#priority-queue))
- **P2** · R6 · JS workflow execution: editable training/harvest/inference jobs with provenance, progress/cancellation and safe model activation. Training, search and validation jobs (`trech-ml`, Studio's Models dock) gained cancellation that cleans up and validation-gated activation on 2026-12-08; open: harvest and inference jobs as editable descriptions with the same provenance, and cancellation of a running `trech` harvest from the job surface. Studio's Stop no longer blocks the UI thread (2026-12-09). Harvest jobs landed 2026-12-14 (`*.harvest.js`, resumable with per-run provenance, cancellable from the CLI and the Models dock); include-aware resume landed 2026-12-16 (`trech run` provenance records `scenario_sources`, and a run reruns when any included or read file changed); since 2026-12-21 resume also reruns a point whose `trech` command files, loaded model checkpoints (with TorchScript sidecars) or PubChem cache records changed, naming the input (`--reuse-engine-change` keeps runs of a rebuilt engine, marked `engine_changed`); since 2026-12-23 `--jobs N` runs several at once, resume also sees the environment variables that change results, and the Models dock exposes both the number of runs and the engine-change choice; inference jobs landed 2026-12-23 (`*.inference.js`, `trech-ml infer`, run by the engine, graded and reused by content); since 2026-12-26 a job can also step a state through time (`ctx.evolve`, `ctx.interact`) or lift sets of elements (`ctx.lift`), and a model definition can name jobs a checkpoint must pass before it becomes active; open: remote harvest and inference runs; and reuse that also sees the Geant4 shared libraries and data sets the binary loads. ([detail](#inference-jobs-over-time-and-acceptance-2026-12-26))
- **P2** · R6 · Studio render parity across every scenario and the authoring residuals. (owned by the [studio/authoring queue](../../studio/authoring/ROADMAP.md#priority-queue))
- **P3** · R6 · Trajectory jobs: steps of varying length, links that change on the way, random draws (`ctx.react`) and laws learned during the run; and `trech-ml train`'s own selection by rollout error instead of one-step loss. ([detail](#inference-jobs-over-time-and-acceptance-2026-12-26))
- **P3** · RX · Metals heat treatment as a separate family (composition, histories, microstructure, strength anchors). ([detail](#author-notes-foundations-phase-change-airflow-and-js-authoring-2026-10-30))
- **gated** · R5 · NaCl and aerodynamics quantitative validation need independent external anchors (concentration/evaporation data; shock/flow data) before any learned phase/continuum lift. ([detail](#author-notes-foundations-phase-change-airflow-and-js-authoring-2026-10-30))
- **P2** · R7 · V8 backend residuals (other platforms, the from-source monolith, the default-engine decision, per-dispatch cost, code cache). (owned by the [engine/runtime queue](../../engine/runtime/ROADMAP.md#priority-queue))

<a name="inference-jobs-over-time-and-acceptance-2026-12-26"></a>

## Inference jobs over time and sets, and acceptance (2026-12-26)

- [x] `trajectories`: a start state, held inputs, inputs per step, links, `dt`, `steps` and references
  at given steps. The driver applies pair models (`ctx.interact`), then element models (`ctx.evolve`),
  declared by role so the engine routes rivals by domain. The report grades the error by time and
  apart for values reached inside the training range, and names the first step each model left it,
  elements no model covers, a missing input and a non-finite stop. `groups`: `ctx.lift`, one model
  per level. Row jobs keep their hash and report.
- [x] Checks on the real engine (CTest `trech_ml_inference_engine`): states worked out by hand
  matched to 1e-14, furnace heat kept to 1e-12, the NumPy hierarchy fixture to 1e-9.
- [x] `ml/inferences/furnace_conduction_rollout.inference.js`: two loads at furnace temperatures in
  no split (1725 K, 6 cells per side; 1675 K, 7), materials held fixed, 20 minutes, against the exact
  solution. **Finding:** the message-passing step held 0.9 K rms at 30 s and diverged at 60 s: 3.7 K
  after one step, 14 K after ten, 1,140 K after twenty, as a checkerboard that grows 1.8–1.9 times
  per step. Stable at 10, 15, 20 and 30 s for 40 minutes (below 1 K). The one-step sealed test
  (1.1 K at 60 s) and the whole furnace runs (3.8 K) did not show it, and the range check cannot,
  because the model's linear terms are exempt. The one-face laws hold 0.7 K at 7.5 s and overshoot at 60 s.
  Retrained the same day on its worst patterns, the step passes both jobs (0.5 and 1.8 K rms;
  [record](../../tooling/training/ROADMAP.md#js-model-definitions-and-checkpoint-store-2026-11-10)).
- [x] `ml/inferences/foam_reaction_rollout.inference.js`: the foam reaction operator, 4,500 steps on
  nine isolated parcels at 290 and 303 K, against its teacher law. Stable: temperature 0.90 K rms,
  gel 0.010, blowing 0.014, trapped gas 0.22. Rigidity 0.052 rms and 0.29 in the worst parcel,
  against 0.007 in one step.
- [x] `acceptance` on `defineModel` and `defineSearch`; `trech-ml accept`; activation refused until
  every named job passed, after any failed one, and after a job changed. `train --activate` and
  activating searches run the jobs. Studio shows the outcome and has **Accept ▶**. Tests: two new
  cases in `infer.test.js`, one in `studio/tests/test_models.py`.
- [ ] Residual (queued above and in the [training](../../tooling/training/ROADMAP.md#priority-queue)
  and [trust](../../engine/inference/trust/ROADMAP.md#priority-queue) queues): remote runs; Geant4
  libraries and data sets; varying steps, links and random draws; a
  warning for diverging patterns. No committed model definition names an acceptance job yet.

<a name="inference-jobs-2026-12-23"></a>

## Inference jobs (2026-12-23)

- [x] `TRECH_ML.defineInference` in `*.inference.js`: models (stored or files) and rows, or a grid
  of inputs, with optional references and `maxRmse` limits. `trech-ml infer` runs every row through
  `ctx.cascade` in one `trech run`, then writes one report with predictions, out-of-range and
  not-run models per row, model identities and errors. The references never reach the engine.
- [x] A run directory is named after the model bytes, row inputs, engine, driver scenario and result
  environment, so an unchanged job is reused and an earlier result is never overwritten. The engine
  must report the model bytes that were resolved; a stored file edited in place is refused; cancel
  and failure leave the last report untouched.
- [x] The committed job `ml/inferences/observer_held_out.inference.js` applies the particle observer to
  32 held-out Geant4 rows: RMSE 0.0074 (uncollided) and 0.0068 (deposited), about 1 s. The rival study
  of the [engine/inference branch](../../engine/inference/ROADMAP.md#rival-choices-on-real-evidence-2026-12-23)
  gives 0.0072 over both outputs for the same model and rows by another route.
- [x] Studio: **New inference…**, an outline of models and rows, **Infer ▶**, and a missed limit
  reported as such. Tests: six cases in `tools/ml/test/infer.test.js`, CTest
  `trech_ml_inference_engine`, four in `studio/tests/test_models.py`.
- [ ] Residual (queued above): remote runs, Geant4 libraries and data sets. (Element sets, time steps
  and activation gated by a job landed 2026-12-26, record above.)

<a name="parallel-harvests-2026-12-23"></a>

## Parallel harvests (2026-12-23)

- [x] `trech-ml harvest --jobs N` (default 1). Runs are prepared one after another in grid order and
  only the `trech` processes overlap, each in its own directory, so reuse, parking and moving
  behave as before. A failure starts nothing new and keeps the runs already going; a cancel stops
  every child and removes its directory. Eight real `config_stratify` runs: 8.4 s with one job,
  2.7 s with four; event and score files byte-identical, provenance different only in its output
  paths.
- [x] The manifest and markers record `environment` (`TRECH_COMPUTE_BUDGET`, `TRECH_FIELD_MODELS`
  with file hashes, `TRECH_JS_ENGINE`), and a changed one reruns the point. Before, a run made
  under one compute budget was silently reused under another. Older markers are not checked for it.
- [x] More than one job without `TRECH_COMPUTE_BUDGET` warns: learners time the host, so runs that
  share it can differ ([lattice queue](../../engine/lattice/ROADMAP.md#priority-queue),
  deterministic learner capacity).
- [x] Studio's Models dock shows "runs at once" and "keep runs of a rebuilt engine" for harvest
  files. Tests: five new cases in `tools/ml/test/harvest.test.js` (a barrier proves the overlap),
  two in `studio/tests/test_models.py`.
- [ ] Residual (queued above): remote runs, Geant4 libraries and data sets. (Inference jobs landed
  the same day, record above.)

## Author-notes foundations: phase change, airflow and JS authoring (2026-10-30)

- [x] Independent NaCl dehydration lattice fixture: integer Na/Cl/solvent parcel accounting,
  connected growth, seeded attachment and no-dehydration/zero-attachment controls. Geant4
  probes constructed 1:1 NaCl and water separately. No calibrated solubility/kinetics or physical
  growth clock is claimed; the parcel lattice/trays are display choices.
- [x] Independent compressible ideal-gas Euler fixture: 2D conservative Rusanov/CFL stepping,
  fixed reflective obstacle, open boundary/wall exchange accounting, SI pressure/density/velocity/
  gas temperature and positive-state rejection. Uniform flow, integrated balance, replay and
  inlet-speed perturbation guards exercise implementation rather than experimental accuracy.
- [x] C++ inspected source inventory and optional `TRECH_STUDIO` data-only descriptions;
  Studio edits included modules, runs their root scenario, reapplies typed options/UI on Save,
  lists configured models/process roles and selects recorded material streams. UI metadata is
  outside physics config/hash. Both references snapshot physics assumptions in `hooks.inputs`.
- [x] Official V8 source submodule pinned at `06637ec79e4` (15.9.0 candidate). An opt-in
  standalone C++ compile/execute/code-cache probe is syntax-checked against those headers.
  Normal builds still use QuickJS; no V8 build/link/runtime/performance claim is made.
- [ ] NaCl quantitative reference: independent concentration/temperature/evaporation data,
  reversible dissolution, nucleation barriers, morphology and resolution/history convergence;
  then a particle-derived learned phase lift with separate held-out validation. The illustrative
  comparison must not be relabelled as a Geant4-trained teacher.
- [ ] Metals heat treatment is a separate family: alloy composition, time/temperature histories,
  phase fractions, grain/microstructure, residual stress and measured strength/tempering anchors.
  Salt crystallization does not validate these observables.
- [ ] Aero quantitative validation: independent shock/flow anchors and grid/time convergence at
  common physical horizons, uncertainty, held-out Mach/geometry/density conditions and learned
  particle-to-continuum lifting. Viscosity/turbulence, moving bodies, solid temperature/thermal
  coupling, deformation, fracture and reactive flow/explosion remain absent. Euler gas compression
  temperature is not viscous heating or a projectile/rocket structural prediction.
- [ ] Complete Studio parity across every scenario: moving apparatus, grids/classes, legends,
  chart/text overlays, simultaneous streams and all-family capture matrix (see [desktop milestones](../../studio/ROADMAP.md#studio-desktop-ui)).
- [ ] JS workflow execution: engine-neutral host boundary, editable training/harvest/inference
  job descriptions with provenance/validation, progress/cancellation and safe model activation.
  Current process rows describe execution and do not launch jobs or replace live workers.
  - [x] (2026-12-08) `trech-ml` training jobs: SIGINT/SIGTERM (and Studio's Stop) cancel a
    `train`, `search` or `validate`. The Python trainer is terminated, staging and the search's
    registered candidates are removed, nothing is activated or reported, and the CLI exits 130 with
    a `cancelled` event. Activation runs after validation and is skipped on a `fail` verdict (the
    earlier active checkpoint stays), `trech-ml activate` refuses a failed checkpoint without
    `--force`, and searches emit `progress` events. Fixed on the way: `train --activate --validate`
    and an `activate: true` search used to activate before validating. Tests: Node
    `trech_ml_models_js` (32 cases, three new) and Studio `test_models.py` (two new).
  - [x] (2026-12-09) Non-blocking Stop in Studio's Models dock: `ModelJob.stop` sends SIGTERM and
    returns; a single-shot timer kills the process after the 8 s grace period, the button reads
    "Stopping…" meanwhile, and only shutdown waits. Tests: `test_models.py` (Stop returns within
    0.5 s; a process that ignores SIGTERM is killed while the event loop keeps running).
  - [x] (2026-12-14) Harvest jobs: `TRECH_ML.defineHarvest` in `*.harvest.js` describes a
    scenario, a grid of its typed values and seeds; `trech-ml harvest` runs `trech run` per grid
    point behind a `harvest_run.json` provenance marker (run hash, scenario SHA-256, config hash,
    command), resumes by run hash (an edited grid moves finished runs instead of rerunning them
    and never deletes one), refuses foreign directories, and on SIGINT/SIGTERM or Studio's Stop
    removes only the unfinished run and exits 130. Studio's Models dock creates, inspects, dry-runs
    and runs harvests. Checked on the real engine: four `live_hook_tuning` runs, then 0 ran / 4
    reused; the demo's test split (`config_stratify`, two seeds). Tests: `harvest.test.js`
    (8 cases) and three Studio cases.
  - [x] (2026-12-16) Include-aware resume: `trech run` provenance records `scenario_sources`
    (entry, every evaluated source and `TRECH_READ_JSON` file with its SHA-256, `sources_sha256`)
    on `run_start`, `run_end` and `run_failed`; the harvest marker copies it, and resume reuses a
    run only while every listed file keeps its bytes, naming the changed file in `rerun_because`
    and the progress line. A marker without the list (an older engine) falls back to the scenario
    bytes (`source_check: "scenario_bytes"`). Checked on the real engine: a scenario including a
    helper, harvested twice (2 reused), then only the helper edited (2 rerun, "observer_lib.js
    changed"). Tests: CTest `trech_scenario_sources_provenance`, `harvest.test.js` (one new case).
  - [x] (2026-12-21) Resume sees inputs outside the scenario sources: the harvest manifest and
    every marker carry `engine` (SHA-256 of each `trech` command part that is a file), and a
    complete marker carries `inputs` from the run's provenance (loaded models from
    `model_artifacts`, with TorchScript `.io.json` sidecars; PubChem records from
    `pubchem_inputs`). A changed or missing one reruns the point and names it in
    `rerun_because` (`model <path>`, `model sidecar <path>.io.json`, `PubChem record <file>`,
    `the trech engine (<path>)`). Models resolve as the engine resolves them (root, then the
    scenario directory), PubChem records through its cache directories. `--reuse-engine-change`
    keeps runs of a rebuilt engine, marked `engine_changed`; reused entries record
    `inputs_checked`. Markers from before carry neither field and are checked as before. Checked
    on the real engine: `beaker_water_n_pentane` harvested (2 models, 2 PubChem records), reused
    with `{engine: true, models: 2, pubchem: 2}`, then one byte added to a copied `water.json`
    reran it ("PubChem record water.json changed"). Tests: `harvest.test.js` (one new case: model,
    sidecar, PubChem and engine changes, same bytes reused, a deleted model, the engine opt-out);
    `trech-ml` JS suite 42/42.
  - [ ] Residual (inference jobs, parallel harvests and the Models dock's engine choice landed
    2026-12-23, records above): resume does not see the Geant4 shared libraries or data sets the
    binary loads; the demo definitions still read the shell
    loop's directories rather than the harvest's `dirs`; and whether `--activate` without `--validate` (still allowed,
    unvalidated checkpoints activate as before) should require a passing verdict by default.
- [x] Same-input QuickJS vs installed Node/V8 differential (2026-11-16):
  `scripts/js_engine_differential.py` + probe fixture + CTest `trech_js_engine_differential`.
  **Finding:** the engines are not bit-identical: 15 of 20 Math builtins differ by 1 ulp on
  part of the grid, 2/32 Box-Muller gaussians differ, and 40 mW MD steps amplify this to 352 ulp
  in positions (CHILL+ phases and the integer RNG stream agree). Details in [`docs/engine/v8.md`](../../../docs/engine/v8.md).
  This uses Node's V8, not the pinned submodule, and covers top-level evaluation only.
- [x] Deterministic host math (2026-11-16): the QuickJS host now evaluates `Math.*` and `**`
  through one fdlibm-derived library compiled without contraction (`trech_dmath`); see the
  [runtime record](../../engine/runtime/ROADMAP.md#deterministic-host-math-2026-11-16). A V8
  backend reaches replay parity only by installing the same library as its Math.
- [x] V8 (2026-11-21): a full JavaScript backend built from the same host source, probe linked
  and run, host API/RNG/emit/exception/swap parity tested, whole-run outputs compared and timed
  ([runtime record](../../engine/runtime/ROADMAP.md#v8-javascript-backend-2026-11-21)). QuickJS
  stays the default until other platforms are validated. Persisted code caches still need
  source/build/flags identities and rejection handling before use (runtime queue).
- [x] Unsaved JS source protection: root and included drafts show dirty markers and receive
  Save/Discard/Cancel before scenario replacement or close. Cancel/failed Save preserves the
  workspace and running jobs; browser/Chemistry switch paths respect rejection. File conflicts
  preflight all changed sources before writing; browser activation no longer opens twice.
- [ ] Authoring residuals: asynchronous/nonblocking inspection, typed-option/Chemistry draft
  persistence, crash recovery and transactional multi-file saves, source-content provenance,
  generic JS widget composition and in-flight
  validated model/kernel replacement. Save applies the next-run workspace only.

Scope and commands: `docs/scenarios/process_references.md`, `docs/studio/studio_authoring.md`, `docs/engine/v8.md`.
Tests: `test_process_references.cpp`, `scripts/validate_process_references.py`,
`studio/tests/test_authoring.py`; comparison laws are registered in the JS-law audit ledger.
Verification: Release CTest 29/29; full Studio pytest 99/99 with local Metal access (including
the five GPU playback cases); seven fresh-output Geant4 runs with exact repeated score/emit/scene
bytes and zero dropped emits/inferences. Both new scenes were captured through Studio's native
wgpu path and visually inspected. V8 verification is syntax-only against pinned headers;
its monolith has not been built or linked.
