# Panels, run reports and resource controls — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [Coverage, uncertainty and trust](../../engine/inference/trust/AGENTS.md) · [Precision profiles and runtime budgets](../../engine/precision/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

##### [`studio/trech_studio/cascade.py`](../../../studio/trech_studio/cascade.py)

Builds the **scale ladder** — the multi-scale inference cascade made legible — from a run's hook
emits. Pure (numpy-free, no Qt): it finds every stage trace in the emitted payloads, groups it into
`LadderPass` (a `ctx.cascade` property pass or a `ctx.evolve`/`ctx.react`/`ctx.interact` operator
pass) and reports, per stage, the band it ran at, what it predicted, and the engine's **trust
profile**: extrapolating past its trained domain, in a starved (unpopulated) region of it, applied
off its trained band, on a heuristic rather than measured hull, **jointly** starved (in range on
every axis yet far from any training point — the multivariate check the per-feature ones cannot
make), and its measured per-output held-out error (`outputAccuracy`, whose `rmse` is a measured 1-σ
residual).

- **Key symbols:** `build_scale_ladder`, `ScaleLadder` (`bands_bridged` — the headline "how many
  scales did one run bridge" metric), `LadderPass` (`bands`, `geant4_seed_keys` — which seed facts
  came from the Geant4 base rather than the scenario), `LadderStage` (`badges`, `accuracy_note`),
  `OutputAccuracy`.
- Cascade stages retain local checks separately from effective trust. `starved` badges inherited
  starvation even when local `starvedInputs` is empty; `dependency_notes()` names the engine's
  `upstreamOutOfDomainInputs`, `upstreamStarvedInputs` and `upstreamScaleMismatchedInputs` in the
  panel. Absent lineage on older runs/operators remains unreported; Studio never reconstructs it
  from matching values or names.
  Joint-density notes explicitly describe the local check; partial operator missing inputs are
  described as skipped evaluations, never synthetic zero facts.
- **Detection keys on the STAGE record, not the container name** (`_is_stage`): scenarios nest their
  reports under whatever key they like (`cascade`, `cascade_trace`, `chemistry_inference.stage_trace`)
  and rename the surrounding counters, so keying on a container would silently miss runs.
- **Common mistakes:** inventing a count the scenario did not emit (a renamed `inferenceCount` stays
  `None`, reported as unrecorded); showing an unmeasured accuracy as 0 — absent must read as absent;
  collapsing `joint_measured is None` (not checked) into "not starved".
- **Observer comparisons:** `ScaleLadder.comparisons` (`ObserverComparison`, `BasisValue`) reads
  a payload's top-level `observer_comparisons` list ([convention](../../../docs/engine/scenario_hooks.md)):
  inferred value, independent reference, unit, lower-scale basis and `stage_output`. The last emit
  wins per (tag, quantity). `relative_gap` is plain arithmetic on the two recorded numbers; a
  `null` or zero reference is reported as not graded/undefined, never as agreement. Stage trust
  comes from the linked stage's engine badges, not from the size of the gap. A run with
  comparisons but no stage trace is not empty.
- **Tests:** [`studio/tests/test_cascade_ladder.py`](../../../studio/tests/test_cascade_ladder.py).

##### [`studio/trech_studio/precision.py`](../../../studio/trech_studio/precision.py) · [`run_summary.py`](../../../studio/trech_studio/run_summary.py) · [`settings.py`](../../../studio/trech_studio/settings.py)

`precision.py` builds the multidimensional simulation-precision report (events, trajectory
counts/caps, medium/process coverage, Monte-Carlo proportion standard errors, representation
settings) shown in the UI and embedded in every capture sidecar. Radius-bearing frames report
emitted-radius spheres, native length units, declared bond counts and whether the Geant4 mm scene
is visible. When the run declares one, it also
carries the engine's **precision profile** (`precision_profile` + the scenario-mapped
`precision_axes`, each with its role and representation-only flag) — Studio reports the rung and
the axes the scenario actually moved, never a Studio-invented quality score. `run_summary.py` builds the
**honest run header** the Run-summary panel renders — determinism/seed/physics list (flagging that
a `predictive` run's inferred results are not strict Geant4 tallies), Geant4's primary tallies with
a labelled binomial sampling error, the analytic cross-check **gaps**, the learned-inference
counters (`hook_predict_count` + how many ran out of trained domain) and the hook sideband. Both
are pure (no Qt) and unit-tested headless. `settings.py` holds app settings.

#### `studio/trech_studio/ui/` — PySide6 panels (glue only; no physics, no direct engine IO)

##### [`studio/trech_studio/ui/main_window.py`](../../../studio/trech_studio/ui/main_window.py) + panels

[`outliner.py`](../../../studio/trech_studio/ui/outliner.py), [`inspector.py`](../../../studio/trech_studio/ui/inspector.py),
[`code_editor.py`](../../../studio/trech_studio/ui/code_editor.py) (JS editor + Run), [`console.py`](../../../studio/trech_studio/ui/console.py)
(log stream only), [`trace_log.py`](../../../studio/trech_studio/ui/trace_log.py) (**Engine trace** bottom tab,
2026-11-22: its Level/Categories become `--trace`/`--trace-file` for the next run and live lab via
`command_args`; `begin`/`poll`/`finish` tail `<output>/trech_trace.jsonl` through the Qt-free
[`engine/trace_feed.py`](../../../studio/trech_studio/engine/trace_feed.py) `TraceTail`; display-only
`TraceFilter` (level, categories, search; summary and warn/error always shown); `summary_kind`
tells a `batch attribution summary` from the run summary, each verdict goes to the banner
(`Batch N attribution: …`, then `Run attribution (N batches): …`); the right-hand **Attribution**
tab (`scope` combo: Run, Batch 1…N; `hooks` table from `hook_attribution`, sorted by
`emits_without_inference`, with the backed share) breaks a summary down per hook, and a `roles`
table from `role_attribution` (2026-12-01; hidden when the summary has no `roles`) lists the
validation/reference/teacher/forced work off the decision path with its busiest calls and laws;
a record with `hook` (`emit_link`; no `event` links to event -1, the run-level emits, 2026-12-02)
enables **Show its emits** / double-click, whose `emit_requested(hook, event)` signal reaches
`EmitInspector.select_emit` (clears the tag/text filters, selects the first matching emit, raises
the Emits dock, then moves the timeline to `selected_timeline_time()` when it plays that tag, or
logs that none exists); Level/Categories persist in `QSettings("TRECH","Studio")` under
`trace/*`; an opened output dir loads its trace; tests `studio/tests/test_trace_log.py` incl. a real
engine run), [`run_summary.py`](../../../studio/trech_studio/ui/run_summary.py) (sectioned run header from
`studio/trech_studio/run_summary.py`; since 2026-12-02 each section is collapsible through its
title button and `filter_edit` hides sections by title; more than `COLLAPSE_HISTOGRAMS_ABOVE` (6)
histogram sections start collapsed, and user choices persist by title for the session; test
`test_run_summary_sections_collapse_and_filter`), [`emits.py`](../../../studio/trech_studio/ui/emits.py) (tag-filtered hook-emit browser;
payload arrays are truncated for **display** with a note, and "Show on timeline" maps the n-th emit
of the played tag to the n-th emitted frame's own time — the timeline stays the only clock),
[`scenario_options.py`](../../../studio/trech_studio/ui/scenario_options.py) (typed controls from `trech inspect`),
[`scenarios.py`](../../../studio/trech_studio/ui/scenarios.py) (filesystem tree rooted at `examples/`; a filter box ANDs
whitespace tokens over file name, folder path under the root and the file's leading comment block —
`scenario_description()` streams lines to the first code line, bounded at 1 MiB/4000 lines — hides
folders with no match, shows "k of N", survives Refresh, and Enter opens the scenario only when
exactly one matches; family and validation-status selectors plus `family:`/`validation:`/`grade:`/
`physics:` tokens come from `load_purity_index()` over the committed
`docs/validation/TRECH_current_scenarios_purity.json`, keyed by entry path and labelled with the report's
recorded git sha; without an index the selectors are disabled),
[`cascade.py`](../../../studio/trech_studio/ui/cascade.py) (the **Scale ladder** dock: every recorded inference pass,
its bands, its Geant4-derived seed facts and each stage's engine-set trust badges + measured
per-output error; `stage_summaries` is the flat form tests assert on),
[`timeline.py`](../../../studio/trech_studio/ui/timeline.py) (the one scalar cursor; follows an emitted accelerated
`playback_time_s` only when `physical_time_s` is retained, showing both clocks), and
[`theme.py`](../../../studio/trech_studio/ui/theme.py).

- **Tests:** [`studio/tests/test_ui_panels.py`](../../../studio/tests/test_ui_panels.py) (browser, typed options,
  timeline scrub/`set_cursor` rejection, run-summary sections/labels, emit filtering + frame jump),
  [`studio/tests/test_cascade_ladder.py`](../../../studio/tests/test_cascade_ladder.py) (ladder bands, Geant4-vs-scenario
  seed split, badges, absent-accuracy wording, operator report under a scenario-chosen key).

- **Spectra dock (spectrum-prediction extension) — Experimental (2026-11-07).** Pure
  `studio/trech_studio/spectra.py` builds the workspace from `spectrum_prediction` /
  `spectrum_summary` / `spectrum_model_report` / `spectrum_geant4_context` emits. It rejects
  wrong-length or non-finite vectors, keeps null predictions null and shows only engine-set badges
  (an unchecked joint test reads JOINT NOT CHECKED). `ui/spectra.py` holds the plot, leaderboard and
  training tabs; the leaderboard adds the emitted atomic `split_noise` (Repeated-CV / Group-CV RMSE,
  worst group, per-group tooltip) without recomputing it. Ablation rows are grouped by the
  trainer's `kind` (`ablation_text`; rows without one read as cascade rows), and the details pane
  lists each record's emitted `geant4_atomic_inputs` (`geant4_input_lines`). `engine/spectra.py` launches the Node pipeline (`TRECH_NODE` or PATH) via QProcess.
  The dock is visible when `is_spectrum_mode` sees the declared schema/extension, or when a loaded
  run carries spectrum emits. `ScenarioOptions.set_value` flips `studio_mode` / `data_dir`.
  Since 2026-12-04 `spectra.compare_leaderboards(base, other)` pairs two runs' rows by (task,
  architecture) and `SpectraPanel.compare_with(result)` (the **Compare with run…** button) shows
  ranks, CV RMSEs, delta and a verdict ("within CV noise" when |Δ| ≤ the larger CV std).
  **Use trained run** (2026-12-04) no longer reopens an already open spectrum scenario (that
  reset every option); it sets `data_dir` and re-inspects with `pinned=("data_dir",)`.
  `_refresh_scenario_parameters` goes through `engine.parameters.inspect_keeping_valid_overrides`,
  which drops each carried-over `--param` the engine rejects (`TRECH_VALUE '<id>' override …`)
  and retries; `StudioWindow.dropped_overrides` lists them for the status line and console.
  Tests: `studio/tests/test_spectra.py`,
  `test_reinspection_drops_only_the_overrides_the_new_declarations_reject`. Contract: [spectrum branch](../../scenarios/spectra/AGENTS.md).
- **Model browser — Experimental (2026-11-18).** Models → *Browse all models (architectures
  and contexts)…* opens the non-modal `ui/model_browser.py` dialog. `engine/model_catalog.py`
  scans `data/`, `examples/`, `projects/`, `ml/`, the store, `build/arch` and added folders
  (QSettings `model_browser/extra_folders`). It byte-searches for the schema before parsing,
  because writers may sort keys, then SHA-256-hashes each model file. Pure `model_catalog.py`
  builds entries, groups and the escaped details HTML, including a model's measured
  `routing_domain` ranges. Parameter counts are stored weights, or the
  generator's recorded count for TorchScript. A missing domain or holdout is stated in words.
  `StudioWindow._sync_model_browser` passes the loaded run's `model_artifacts` so used models are
  matched by SHA-256 and show their registered role, kind and required context. A `trech arch`
  decision also shows its Evolvo search table (2026-12-03): the scanner reads the outcome's
  `evolvo.search.report` and pure `search_summary` lists each candidate, marking the worker's
  selected row and the search's overall best. Groups are origin,
  unnamed input context, scale band or folder; Studio names no system. Since 2026-12-02 it also
  lists `.pt` modules described only by a `trech_torchscript_io_v1` sidecar (skipped when an
  `.arch.json` twin exists; a missing module or a sidecar `model_sha256` that differs from the
  module's bytes is shown as the entry's problem), and `ridge_optics_n_v1` /
  `logistic_stratifier_v1` files with the IO names `GenericSurrogate` assigns
  (`names_from = "engine loader"`). `ModelEntry.descriptor`/`readable_path` name the text file
  behind a binary module; **Reveal in folder** (`open -R`, `explorer /select,`, else the parent
  folder) and **Open in viewer** are injectable for tests. Since 2026-12-04 the default opener
  is `ui/file_viewer.py` `FileViewer` (one per browser, `ModelBrowser.viewer`): read-only,
  single-line JSON indented by `readable_text` (bytes unchanged), first `MAX_BYTES` (8 MB) of a
  larger file, a wrapping find box, and **Open with system app** (`QDesktopServices`). Bare `.pt`
  modules (no twin, no sidecar) whose zip member list holds compiled `code/` are listed with
  `names_from = "positional"` and `POSITIONAL_NOTE`; `ModelEntry.has_text` disables **Open in
  viewer** for them; weights-only checkpoints and non-zip files are not listed (2026-12-02).
  Tests: `studio/tests/test_model_catalog.py`.
- **Models dock — Experimental (2026-11-10).** Pure `studio/trech_studio/models.py` parses
  `trech_model_registry_v1` / `trech_ml_inspection_v1`. Absent accuracy reads "no carried
  accuracy", absent use reads "never", and holdout sources are spelled out, with selection runs
  marked optimistic. `engine/models.py` reads the index, runs quick CLI commands synchronously
  and runs `ModelJob` (train/search) and `DraftInspector` (live `inspect --stdin`, newest draft
  wins) on QProcess. `ui/models.py` holds the editor, outline, checkpoint tree, actions,
  `PruneDialog` (preview-before-delete) and a `QFileSystemWatcher` on `ml/` and the store
  index. `confirm` is injectable. `StudioWindow._on_run_finished` calls `record_run_usage`.
  **Compare from here** (2026-12-03): `compare_checkpoints(base, other)` flattens per-output
  metrics to `output.metric`, keeps one-sided metrics one-sided, judges direction by name (R²/
  accuracy up, RMSE/MAE/loss down, otherwise "direction unknown") and notes holdout or IO
  mismatches; `ModelsPanel.compare_base` holds the base id and drops it when the base is deleted.
  `registry_changed` (2026-12-04) carries a new Registry whenever its `fingerprint()` changes;
  the main window re-links the loaded run's Model artifacts rows from it.
  Since 2026-12-03 the details also list `Checkpoint.used_by_runs` (from the store's
  `used_by_runs[]`), and **Insert in scenario** goes through `CodeEditor.insert_model_entry`,
  which places the entry in a `models: [...]` array or refuses with a reason.
  **Insert in scenario** (2026-11-16): `model_entry_snippet` builds a
  `TRECH_ML.modelEntry("name", {index, version, structure_id[, scale]})` that pins the selected
  checkpoint (refused when it has no `generic_surrogate` file), with the index path relative to
  the visible source file (absolute when they share only the root) and a comment that it is a
  learned comparison model needing predictive mode. `insert_snippet_requested` carries it and,
  when the file has no `trech_ml.js`, an `ml_include_line`; `CodeEditor.insert_snippet` inserts
  both as one undoable, unsaved edit (include after the last top-of-file `TRECH_INCLUDE`).
  **Run ↔ checkpoint** (2026-11-16): `build_run_summary(result, registry)` (the window passes
  the dock's registry) appends to each loaded "Model artifacts" row the stored checkpoint whose
  file SHA-256 equals the run's recorded `sha256` (`Registry.checkpoint_for_sha256`), or "not a
  stored checkpoint"; without a readable registry nothing is claimed. Rows also show a
  TorchScript `io_sidecar_sha256`.
  **Acceptance** (2026-12-26): the details show `Checkpoint.acceptance_summary()` and **Accept ▶**
  runs `ModelJob("accept", <checkpoint id>)`; the CLI, not the dock, decides whether to activate.
  Every store change goes through the CLI ([contract](../../../docs/inference/ml_models.md)).
  Tests: `studio/tests/test_models.py`.
- **Scale ladder — Shipped (2026-08-15).** The `Scale ladder` dock (tabbed with Console/Run
  summary/Emits) reads every `ctx.cascade` / `ctx.evolve` / `ctx.react` / `ctx.interact` trace out of
  `trech_hook_emits.jsonl` and shows the run's ladder: bands bridged (nano → meso → macro), which
  seed facts came from the **Geant4 base** rather than the scenario, and per stage the engine's own
  trust flags as badges (`EXTRAPOLATING`, `STARVED REGION`, `OFF TRAINED BAND`, `HEURISTIC DOMAIN`,
  `NO MEASURED ACCURACY`, `STARVED REGION (JOINT)`) plus the measured per-output held-out error.
  Studio sets no flag of its own and invents no count: a counter a scenario renamed is reported as
  unrecorded, an unmeasured accuracy is stated in words rather than rendered as 0, and the joint
  density check has **three** outcomes — covered, starved, and *not checked* (the model carries no
  joint reference), because showing an unchecked stage as clean would be the silent guess the trust
  profile exists to prevent.
- **Statistical precision target — Shipped (2026-11-28).** `AdaptiveControls.target` (percent)
  adds `--precision-target <fraction>` to the run command; `set_config` seeds it from
  `run.precisionTarget.relativeStderr` and disables it when `run.threads > 1`.
  `build_precision_report` copies `precision_target`; `build_run_summary` adds a
  **Statistical precision target** section. The engine owns the stop
  ([precision handbook](../../engine/precision/AGENTS.md)).
- **Precision profile surfaced — Shipped (2026-08-15).** A run that declares `config.precision`
  shows its rung (`preview`/`balanced`/`high`/`convergence`/`custom`) and every mapped axis in the
  Run-summary panel, the preview status line and each capture sidecar. A `custom` rung says which
  control overrode the profile; a `representation` axis is labelled REPRESENTATION ONLY so a
  display grid can never read as improved physics.

- **Run summary + emit inspector — Shipped (2026-08-15).** A dedicated Run-summary panel replaces
  the old Console "Run" tab: grouped provenance/tallies/analytic gaps/inference counters, each row
  carrying its honesty label (predictive mode flagged; the only Studio-computed numbers are a
  labelled binomial standard error and percentages). The Emits panel filters
  `trech_hook_emits.jsonl` by tag, pretty-prints payloads with disclosed display truncation, and
  jumps a played frame tag onto the timeline cursor.
- **Out-of-core emits (2026-11-28).** `engine/outputs.py` `EmitStore` (a read-only sequence of
  `StreamedHookEmit`, same attributes as `HookEmit`) indexes `trech_hook_emits.jsonl` by byte
  offset and header, reading the engine's sorted-key line layout from both ends (any other
  layout falls back to a full parse of that line) and parsing payloads on demand behind a
  256-entry LRU and a lock. Playback tags bypass that cache even in panel scans.
  `load_run_result` streams files with any playback tag or at least 64 MiB. An explicit
  `TRECH_STUDIO_STREAM_EMITS_BYTES` selects by size alone and `stream_emits=` takes precedence.
  `RunResult.emits_streamed` and the summary's `emits_streamed` report it.
  Every consumer only reads, so none changed; the whole Studio suite passes with streaming
  forced on every file. Tests: `studio/tests/test_emit_store.py`.
- **Out-of-core particle playback (2026-11-30).** With streamed emits,
  `render/playback.py` `_collect_frames` makes one pass that builds each frame, keeps a
  `FrameMeta` (time, physical time, time scale, point count, vectors flag, tag) and drops the
  arrays; `Playback.frames` is then a `FrameSequence` that rebuilds frame *i* from its emit with
  the same builder (the stream and unit fixed by the first accepted frame are frozen, so it
  accepts exactly the same frames) behind an 8-frame cache. Payloads are read with
  `StreamedHookEmit.read_payload(cache=False)`, bypassing the store's 256-payload cache.
  Consumers that scanned every frame (`particle_bounds`, the renderer's point-count detail
  bound and sprite radius, capture's physical-clock pairs) read `frame_metas()` instead.
  In-memory emits still give a plain list. Frames are read-only: a change to one is lost on
  eviction. Measured: 285 MB, 300 × 20,000 points: peak RSS 2,749 → 90 MB, open 9.6 → 7.0 s,
  21 ms per rebuilt frame. Electron density, signed amplitudes, probability samples and
  structure views use the same frame cache for streamed `quantum_frame` emits (2026-12-04).
  Availability scanning and frame rebuilds bypass the emit payload cache. Tests:
  `studio/tests/test_streamed_playback.py`.
- **Nuclear and trajectory playback (2026-12-20).** A streamed nuclear emit contains a
  whole ensemble. Index its configurations once per selected view in an anonymous temporary
  file. `FrameSequence` reads individual byte ranges with no shared seek, retaining the
  emitted statistics, units and sample index. For trajectories, desktop and capture pass
  `RunResult.iter_trajectories` into `build_playback`. Keep the selected track count even
  beyond the segment cap for optical strength. Process 8,192 segments at a time into
  file-backed arrays sorted stably by float64 time. The GPU still receives one contiguous
  ribbon buffer. [Measurements and limits](ROADMAP.md#adaptive-precision-and-resources).
- **Background frame prefetch (2026-12-08).** `FrameSequence.prefetch(i, step)` schedules the
  next `prefetch_ahead` frames (default `PREFETCH_FRAMES` = 2, raised to processes + 1 since
  2026-12-14, env `TRECH_STUDIO_PREFETCH_FRAMES`, clamped to `cache_size - 1` so the shown frame is never
  evicted) on one module-wide single-worker `ThreadPoolExecutor` (`EmitStore` reads are
  thread-safe). The cache, LRU order and pending futures sit behind one lock; a request for a
  frame in flight waits for that build (`prefetch_waits`) instead of building it twice, and a
  failed or cancelled prefetch falls back to a synchronous build that reports the error.
  Indexing never prefetches by itself, so `loads` stays exact for direct access; counters
  `prefetched` and `prefetch_hits` report background builds and the requests they served.
  `SceneRenderer._set_particle_frame` asks for a prefetch right after fetching the frame, in the
  scrub direction, and `set_playback` cancels the replaced playback's queued prefetches.
  Measured (60 × 20,000 points, 57 MB, 24 fps timer loop): median wait per frame 25.4 → 0.1 ms,
  mean 28.8 → 0.9 ms, 59/60 frames served by prefetch. The worker shares the GIL, so a busy UI
  thread gains less than the idle-between-ticks case measured.
- **Prefetched frames carry their renderer data (2026-12-10).** The CPU half of showing a
  particle frame lives in [`render/frame_derivation.py`](../../../studio/trech_studio/render/frame_derivation.py):
  bond + guide line vertices, vector arrows, the Gaussian fused surface (merge scale and the
  memory-bounded grid spacing applied by `render_surface`), surface/contour/phase density
  isosurfaces, orbital overlays and material-grid/group boundaries. Every function takes the
  frame and a frozen `DerivationSettings` (detail, memory MiB, merge scale, density display),
  never GPU or live renderer state. `_set_particle_frame` captures those settings after the
  frame's own display applies and passes `derive=lambda f: derive_frame(f, settings)` to
  `FrameSequence.prefetch`; the worker runs it after building the frame and before storing it,
  so a request waits rather than deriving twice, and a raising derivation is counted
  (`derive_failures`) while the frame is still served. Results sit in
  `ParticleFrame.derived` (not compared, not repr'd), keyed by everything they depend on
  (`("bonds",)`, `surface_key(surface)`, `density_key(display, threshold)`, …); the renderer
  pops each with `take_derived` (so a cached frame holds no copy of uploaded data) and builds
  with the same function on a miss, so on-thread and worker results are identical. Counters:
  `SceneRenderer._derived_stats` (`prefetched`/`built`). GPU volume/slice/level density modes
  extract nothing on the CPU. Tests: `studio/tests/test_frame_derivation.py` (equality with a
  synchronous build, settings keys, failure path, and a real offscreen scrub whose image equals
  the in-memory playback's).
- **Derivation in worker processes, in-memory derive-ahead (2026-12-14).** Derivation holds the
  GIL (two to four threads derived 0.5–1.0× as fast as one), so
  [`render/derivation_pool.py`](../../../studio/trech_studio/render/derivation_pool.py) runs it in a
  shared `spawn` `ProcessPoolExecutor`: `TRECH_STUDIO_DERIVE_PROCESSES` (default half the CPUs,
  1–4; `0` keeps the prefetch thread). `Deriver(settings)` is what the renderer passes as
  `derive`: called, it derives in-thread; `submit(frame)` pickles a shallow copy with an empty
  `derived` and returns a future of the entries (`None` without a pool; a broken pool is
  replaced on the next request). Streamed: `FrameSequence` keeps a manual chain `Future` per
  pending frame; the loader thread loads, submits, and moves on, and the done-callback merges the
  entries and stores the frame, so several frames derive at once and a request still waits for
  the whole chain. In memory: `SceneRenderer.set_playback` makes a `DeriveAhead` for a list of
  particle frames; `_set_particle_frame` calls `claim(idx)` before using the frame (cancel if
  not started, else wait and merge; clear the previously shown frame's leftovers) and
  `schedule(idx, step, deriver)` after (cancel queued work outside the window).
  `prefetch_frames_default()` is now `max(PREFETCH_FRAMES, processes + 1)` unless
  `TRECH_STUDIO_PREFETCH_FRAMES` is set. `FrameSequence._store` evicts requested frames before
  unclaimed prefetched ones: plain LRU dropped a prefetched frame stored before the frames shown
  since, which rebuilt every frame once the window neared the cache size. `render/__init__.py`
  exports lazily, so a worker imports neither wgpu nor Qt. Measured (M1 Pro, 4 processes,
  48 × 4,000-point fused surfaces, UI-thread median per frame): 24 fps in memory 216 → 30 ms,
  streamed 234 → 20 ms (one thread: ≈200 ms); 1,000 points at 24 fps 112 → 12 ms; 4 fps in
  memory 216 → 15 ms. Tests: `test_frame_derivation.py` (worker path with the in-process
  derivation disabled, worker failure, processes off, depth default, `DeriveAhead` in both
  modes, a renderer scrub of an in-memory playback whose image equals the eager one) and the
  eviction regression in `test_streamed_playback.py`.
- **Derivation memory budget (2026-12-16).** `derivation_budget()` returns the one
  `DerivationBudget` every `Deriver` uses (`Deriver(settings, budget=...)` for tests).
  `reserve(frame)` admits when nothing is in flight or when `in_flight_bytes` plus the estimate
  (`frame_input_bytes(frame)` + `derived_estimate()`, the max of the last 8 settled
  `held_bytes`) fits `limit_bytes` (`TRECH_STUDIO_DERIVE_BUDGET_MB`, read per reservation;
  default 256, 0 = unlimited); it returns a `Reservation` whose `settle(entries)` learns the size
  and `release()` frees it, both idempotent. `DeriveAhead` keeps `_reserved[j]` beside
  `_pending[j]`: released when dropped from the window, on `cancel`, on a cancelled or failed
  claim, and settled on a merged one; `schedule` breaks at the first refusal (`budget_stops`).
  `FrameSequence._background_load` reads `derive.budget` (duck-typed: `playback.py` cannot
  import the pool module), reserves before deriving remotely or locally, settles in
  `_finish_remote` or after the local derive, and on refusal stores the frame underived
  (`derive_deferred`). Counters: `admitted`, `refused`, `peak_bytes`, `in_flight`.
- **Event deposit distribution in Run summary (2026-11-09).** When a run's scores carry
  `system_event_edep_zero_fraction`, [`run_summary.py`](../../../studio/trech_studio/run_summary.py) adds a
  section that reads mean ± engine stderr, stddev, min/max, zero-deposit fraction and (only when
  `system_event_edep_shape_defined`) skewness/excess kurtosis verbatim; an undefined shape is a
  warned "not defined" row. Older runs show no section.
- **Geometry resolution in Run summary (2026-11-09).** When provenance carries a
  `geometry_resolution` block, [`run_summary.py`](../../../studio/trech_studio/run_summary.py) adds a
  warned section: non-zero substitution counts, then one row per engine-recorded issue
  (`requested → resolved`, reason as the note) plus a caveat that results describe what Geant4 built.
  Runs whose geometry resolved as declared show no section. The deposit section now reads
  `system_event_edep_shape_defined` from scores or `run_end` provenance.
- **Event multiplicity in Run summary and Outliner geometry marks (2026-11-10).** When scores
  carry `system_event_secondaries_zero_fraction`, [`run_summary.py`](../../../studio/trech_studio/run_summary.py)
  adds an "Event multiplicity" section (mean ± engine stderr, stddev, min/max secondaries,
  zero-secondary fraction, dispersion index only when non-null, skewness/kurtosis only when
  defined, mean/min/max track length) read verbatim; older runs show no section. Since
  2026-11-11 it also lists one row per secondary species the engine reports with a non-zero
  mean (`system_event_secondaries_<species>_*`, mean ± stderr, max and share of events); absent
  species are omitted, never shown as zero. Since 2026-11-14 "Event deposit distribution" and
  "Event multiplicity" add a "deposit / track length by stepping particle" row from
  `system_event_edep_species` / `system_event_track_length_species` (non-zero classes, verbatim).
  When scores carry `system_event_edep_histogram` / `system_event_secondaries_histogram`
  (2026-11-11), "Event deposit histogram" and "Secondary multiplicity histogram" sections list one
  row per populated engine bin (engine edges as the label, count, a text bar scaled to the fullest
  bin and the count's share of events), plus the zero slot and any non-zero under/overflow slot as
  warned rows; a histogram whose edges do not match its counts is one warned "malformed" row.
  Since 2026-11-12 an "Event track length histogram" section lists
  `system_event_track_length_histogram` the same way (mm edges; its zero slot reads "events whose
  tracks took no step length"). Per-volume engine histograms follow their tables: one "Per-volume
  deposit histogram · <name>" per hit volume, then "Per-volume track length histogram · <name>" and
  (when secondaries were created there) "Per-volume secondaries histogram · <name>" per stepped
  volume (`test_run_summary_lists_per_volume_histograms_verbatim`). Since 2026-11-12 one "Secondary multiplicity histogram · <species>
  secondaries" section follows the total for every species whose engine histogram has a
  non-zero bin above 0 (or overflow); species never produced get no section.
  Studio never bins or reconstructs a distribution itself
  (`test_run_summary_lists_engine_event_histograms_verbatim`).
  When scores (or `run_end` provenance) carry `volume_event_edep`, a "Per-volume event deposit"
  section lists one row per scored volume with deposit (largest mean first: mean ± engine stderr,
  max, share of events depositing, skewness when defined); unhit volumes are counted in the note,
  not listed as zero rows. Since 2026-11-12, with `volume_event_track_length`, a "Per-volume track
  length and secondaries" section lists each volume something stepped in (largest mean first:
  mean ± stderr mm/event, max, share of events, and the `volume_event_secondaries` mean/max created
  there, followed by the engine species split of produced species, e.g. "gamma 0.0175, electron
  0.655"); volumes nothing stepped in are counted in the note. Since 2026-11-14 both rows append
  the engine's stepping-particle split verbatim when present ("by stepping particle (MeV):
  gamma 6.884e-06, electron 0.2846" / "(mm): gamma 82.75, electron 1.121"; zero classes omitted).
  `geometry_resolution_marks(result)` turns the provenance `geometry_resolution` issues into
  `(kind, name)` → lines (`("volume", name)`, `("world", "")`, `("medium", "")`), and
  `MainWindow.open_output_dir` hands them to `Outliner.set_resolution_marks`, which appends
  `⚠ engine substituted` (warn colour, `engine:` tooltip lines) to matching declared nodes. The
  tree still shows the declared scene; the next `set_scene` (including an applied draft) clears
  the marks, and a skipped volume absent from the declared tree, or the medium box, is reported
  only in Run summary. Tests: `test_run_summary_reads_event_multiplicity_verbatim`,
  `test_outliner_marks_engine_geometry_substitutions`.
- **Geometry overlaps in Run summary and Outliner (2026-11-10).** Engine `overlap` issues appear in
  the Geometry resolution section as `overlaps <sibling> by ≥ d mm` / `protrudes from <mother> by
  ≥ d mm` (reason as the note), and a separate "Geometry overlap check" section reads
  `geometry_overlap_check` verbatim (result, volumes/pairs checked, samples per volume, tolerance;
  a clean result is not warned). `geometry_resolution_marks` marks both volumes of a sibling
  overlap and only the protruding volume of a protrusion. Test:
  `test_run_summary_shows_engine_overlap_check`.
- **Geometry refusal in Run summary (2026-11-12).** A run stopped by `geometry.refuseOn` has only a
  `geometry_refused` provenance record (which `run_start_provenance()` falls back to); Run summary
  adds a warned "Geometry refusal" section (refused kinds, refused issue count) and a caveat that
  there are no transport results. Test: `test_run_summary_shows_engine_geometry_refusal`.
- **Ignored config keys in Run summary (2026-11-15).** Provenance `config_unknown_keys` (keys the
  engine's parser never read) yields a warned "Config keys the engine ignored" section, one row per
  key, plus "onInit override: <path>" rows for provenance `hook_patch_ignored_paths`, and a caveat
  to check them for misspellings; absent fields → no section. Test:
  `test_run_summary_lists_config_keys_the_engine_ignored`. Before a run, `inspection_from_json`
  reads inspect's `config_unknown_keys` into `ScenarioInspection.unknown_keys`; Scenario options
  shows them in a warning above the controls and the console logs one line per key
  (`test_scenario_options_warn_about_config_keys_the_engine_ignores`).
- **Bundle validation checks in Run summary (2026-11-09).** [`bundle_checks.py`](../../../studio/trech_studio/bundle_checks.py)
  finds the scenario named by the run's provenance `cli_args` (absolute, or relative to the repo or
  an output-folder ancestor), reads its `authoring.validation` through `trech inspect` with the
  recorded `--param` values (`ScenarioInspection.validation`) and grades the recorded outputs with
  the validation suite's own `declarative.py` (installed `trech_validation`, else the checkout copy
  loaded by file path) — no second copy of the rules. Output and family checks show pass/FAIL with
  field/aggregate/actual/op/expected; `family_sweeps` are listed as not graded for one run. Missing
  engine, provenance, scenario file, companion or evaluator reads "not graded" with the reason.
  Declarations come from the current source on disk and may postdate the run.
  Tests: [`studio/tests/test_bundle_checks.py`](../../../studio/tests/test_bundle_checks.py).
