# Panels, run reports and resource controls — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Related owners: [Coverage, uncertainty and trust](../../engine/inference/trust/ROADMAP.md) · [Precision profiles and runtime budgets](../../engine/precision/ROADMAP.md).

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P2** · R6 · Compute-shader `fluid_frame` overlay so a shaken glass renders in the viewport, not only in offline MP4s. ([detail](#milestone-3--the-cascade-made-legible))
- **P2** · R6 · Bundle checks: read declarations from a run snapshot (with source/config-hash comparison), asynchronous inspection, jump to the emit/score row behind a check. ([detail](#bundle-declared-validation-in-run-summary-2026-11-09))
- **P2** · R6 · 3D Scene layer: highlight overlaps and re-parented/skipped volumes; an Outliner node for the medium box; keep marks across applied drafts. ([detail](#geometry-resolution-in-run-summary-2026-11-09))
- **P2** · R6 · Histograms as plotted charts (collapsible sections landed 2026-12-02; the filter matches row content across the tables since 2026-12-04). ([detail](#event-deposit-distribution-in-run-summary-2026-11-09))
- **P2** · R6 · Detected-domains view, by current scenario: show each routed `ctx.evolve`/`ctx.react` call's rival sets (members, elements covered/uncovered/overlapping, measured vs default domain) and its unnamed groups (id, path, size) over time, link a group's path to the model browser, and colour the viewport's elements by group id. Needs the engine to record routing summaries in run outputs ([inference queue](../../engine/inference/ROADMAP.md#priority-queue)). ([detail](#model-browser-2026-11-18))
- **P2** · R6 · Models dock: per-candidate search report (the model browser shows `trech arch` searches since 2026-12-02). ([detail](#models-dock-2026-11-10))
- **P3** · R6 · Code editor ignored-key residuals: the line is matched by key name, so a key built at run time (computed name, spread, `Object.assign`) is listed without a line, and two equally near same-named keys under one parent take the first; an engine-reported source position would make it exact. ([detail](#ignored-config-keys-in-the-code-editor-2026-12-02))
- **P3** · R4 · Free VRAM: WebGPU has no query, so the memory allowance stays RAM-based although Studio's own GPU use is measured (2026-12-19). A native query (Metal `recommendedMaxWorkingSetSize`, DXGI `QueryVideoMemoryInfo`, `VK_EXT_memory_budget`) needs a platform binding beside wgpu. ([detail](#adaptive-precision-and-resources))
- **P3** · R4 · Out-of-core playback follow-up. Move surface extraction for distant jumps off the UI thread and bound temporary storage and sorting for large trajectories. The 2026-12-20 playback changes use temporary mappings for trajectory vertices and times. The stable sort still needs a segment index in RAM and the renderer uploads the whole admitted beam. Measure external sorting and chunked GPU uploads, and handle low scratch space. Reduce the extra decoding time measured on small fluid and nuclear scrubs. Distant jumps still build on show (in-memory playbacks derive ahead and every derivation runs in worker processes since 2026-12-14: 4,000-point surfaces at 24 fps wait 20–30 ms instead of 216–234 ms); derivations in flight share a memory budget since 2026-12-16 (`TRECH_STUDIO_DERIVE_BUDGET_MB`, default 256 MB); a budget under two frames falls back to building on show, because `claim` cancels a derivation that has not started and the one admitted frame is always the one just submitted (waiting for it when a worker is idle would keep one frame of lookahead); the budget counts arrays only, not the pickled copies in the pool's call queue or the workers' own memory; the workers' gain is measured on one M1 Pro only; GPU upload and alpha-sort setup stay on the UI thread; convergence control beyond the event-deposit precision target (other tallies and model-error targets, which need engine error estimates for them). ([detail](#adaptive-precision-and-resources))
- **gated** · R6 · Native screenshots of the Models and Spectra docks (media gates). ([detail](#models-dock-2026-11-10))

<a name="run-summary-row-filter-2026-12-04"></a>

## Run summary filter by row content (2026-12-04)

- [x] `RunSummaryPanel` filter matches section titles and row text (label, value, note): a title
  match lists every row, a row match lists only matching rows (with their notes), other sections
  hide. `visible_rows(title)` reports what is listed. Test:
  `test_run_summary_filter_matches_row_content` in `studio/tests/test_ui_panels.py`.

<a name="run-summary-sections-and-bare-modules-2026-12-02"></a>

## Run summary sections and bare TorchScript modules (2026-12-02)

- [x] `ui/run_summary.RunSummaryPanel`: every section collapses through its title button; the
  filter box hides sections whose title lacks its text; more than six histogram sections start
  collapsed; collapse choices and the filter text survive loading another run. Test:
  `test_run_summary_sections_collapse_and_filter` in `studio/tests/test_ui_panels.py`.
- [x] Model browser lists bare TorchScript modules (a zip with compiled `code/`, no twin or
  sidecar) as positional-only, with a note on writing a sidecar; **Open in editor** is disabled
  for them. Test: `test_bare_torchscript_modules_are_listed_as_positional_only`.

<a name="ignored-config-keys-in-the-code-editor-2026-12-02"></a>

## Ignored config keys in the code editor (2026-12-02)

- [x] The engine's `config_unknown_keys` reach `CodeEditor.set_unknown_keys`; `find_config_key`
  locates each by name (comments and string values skipped, nearest preceding parent wins), the
  visible line is highlighted and a list under the editor links each key to its file and line.
  Tests: `studio/tests/test_code_completion.py`.

## Test isolation fixed (2026-11-26)

- [x] `pytest studio/tests/test_live_lab.py studio/tests/test_ui_panels.py` aborted in
  `test_viewport_avoids_native_widget_on_headless_qt`. Cause: `test_live_lab.py` created a bare
  `QCoreApplication`; Qt keeps one application per process, so `test_ui_panels.py`'s
  `QApplication.instance() or QApplication([])` returned that non-GUI app and the first `QWidget`
  aborted. Not a leaked process or timer. `studio/tests/conftest.py` now creates the
  `QApplication` before any test module imports, and `test_live_lab.py` asks for a
  `QApplication`. Both orders pass (32/32); the original order aborted before the fix, and the
  `test_live_lab.py` change alone also fixes it.

## Adaptive precision and resources

- [x] Precision and resources dock: continuous scenario refinement, predictive soft time limits,
  independent render detail/target FPS/memory allowance. Engine remains the only physics owner.
- [x] Interactive CPU frame-cost feedback with hysteresis, viewport/particle complexity bounds,
  dynamic sphere/tube tessellation and surface-grid spacing, and estimated GPU cache budgets.
- [x] Configurable track/segment loading budgets; fixed capture overrides (including all recorded
  samples), representation metadata, engine stop reasons and limited-stage ladder badges.
- [x] (2026-11-30) GPU pass timestamps: `render/gpu_timing.py` requests `timestamp-query` when
  the adapter offers it and times the main render pass on one frame in eight (resolved into a
  16-byte buffer and read after submission). `RenderBudget` schedules detail on
  `max(CPU, GPU)` and reports `gpu_frame_seconds_ewma` and its source; the dock shows the GPU
  pass time or why it is unmeasured. Measured on an Apple M1 Pro (Metal): 0.06 ms for an empty
  grid frame at 640 × 480 against 1.8–2 ms CPU. Tests: `test_adaptive.py` (GPU-bound frames lower
  detail, every-nth sampling and nanosecond conversion on a fake device, a real offscreen
  renderer's samples, the dock text). Studio pytest 407/407.
- [ ] Residual: available VRAM stays unmeasured (WebGPU has no query; `max-buffer-size` is a
  per-buffer limit, not free memory), so the memory allowance is still a RAM-based estimate. The
  GPU time covers the main pass only; a sampled frame stalls on readback (one in eight).
- [x] (2026-12-19) Studio's own GPU memory measured: `render/gpu_memory.py` sums wgpu-py's live
  buffer and texture byte counts (`wgpu.diagnostics.object_counts`, added at creation, removed at
  release; process-wide). `precision_info` reports `gpu_resource_bytes` (buffer and texture
  parts, counts), `gpu_cached_frame_entries` and `gpu_cache_evictions_measured`; the dock shows
  `GPU memory … MiB measured`. After each shown frame `SceneRenderer._trim_gpu_caches` drops the
  oldest cached frames' GPU objects while the measured total exceeds the memory allowance (an LRU
  bounded by measured bytes, behind the per-frame count estimate; each cache keeps its newest
  entry). `RenderBudget.to_dict` now names its `memory_allowance_source` instead of claiming
  GPU memory is unmeasured. Tests (`test_adaptive.py`): a 4 MiB buffer and a 256² RGBA texture
  are counted to the byte and uncounted on release; with 18 MiB of resident GPU ballast a 16 MiB
  allowance drops the cached frames (the test fails with the trim disabled) and keeps all six
  again once the ballast is released; the dock text.
- [ ] Residual (2026-12-19): free VRAM still has no WebGPU query. A native one (Metal
  `recommendedMaxWorkingSetSize`, DXGI `QueryVideoMemoryInfo`, `VK_EXT_memory_budget`) would need
  a platform binding beside wgpu. The measurement counts resource bytes, not driver overhead or
  alignment padding, and a cache entry still referenced elsewhere is not freed by dropping it.
- [x] (2026-11-28) Hook emits stream from disk: `EmitStore` indexes `trech_hook_emits.jsonl` and
  parses payloads on demand, for files of 64 MB or more. Measured on a 459 MB glass-furnace run
  (4,106 emits, 17 tags): open 0.59 s and 24 MB peak RSS against 4.08 s and 1.14 GB loaded
  whole; identical headers, payloads and run summary. Studio pytest 403/403 both with the default
  threshold and with streaming forced on every file.
- [x] (2026-11-30) Out-of-core particle playback: fluid and material-frame playbacks built from
  streamed emits hold one `FrameMeta` per frame and rebuild frames on demand behind an 8-frame
  cache (`FrameSequence`). On a synthetic 285 MB run (300 frames × 20,000 points) peak RSS fell
  from 2,749 MB to 90 MB and opening from 9.6 s to 7.0 s; a sequential scrub rebuilds each
  frame in about 21 ms. Frames equal the in-memory ones value for value
  (`test_streamed_playback.py`). Studio pytest 410/410, also with streaming forced on every file.
- [x] (2026-12-04) Streamed electronic probability playback scans `quantum_frame` emits
  without caching their payloads. Structures, density grids, signed amplitudes and sampled
  positions share the eight-frame cache. The test scrubs out of order, reloads evicted frames
  and clears the previous field at a missing observation. On an 89 MiB synthetic run of
  70 density and amplitude grids (40³ each), peak RSS fell from 457 MiB to 84 MiB over a full
  scrub. Both paths produced the same array hash. Studio pytest passed 443 checks with normal
  and forced streaming, and all six adapter-dependent checks passed on host Metal.
- [x] (2026-12-08) Background frame prefetch: `FrameSequence.prefetch` rebuilds the next two
  streamed frames in the scrub direction on one shared worker thread; the renderer asks for it
  after each frame fetch and cancels a replaced playback's queue. A request for a frame in
  flight waits for it rather than building it twice; a failed prefetch falls back to a
  synchronous build. On a 57 MB run (60 × 20,000 points) played at 24 fps, the median wait per
  frame fell from 25.4 ms to 0.1 ms (mean 28.8 → 0.9 ms; 59 of 60 frames served by prefetch).
  Tests: five new cases in `test_streamed_playback.py`.
- [x] (2026-12-10) Prefetched frames carry their renderer data: the CPU half of showing a frame
  (bond/guide segments, arrows, the fused Gaussian surface, density isosurfaces, orbital
  overlays, material boundaries) moved into `render/frame_derivation.py`, pure functions of the
  frame and a frozen `DerivationSettings`. The renderer passes `derive_frame` with the settings
  in force to `FrameSequence.prefetch`; the worker stores the results in
  `ParticleFrame.derived` before the frame is served, and the renderer takes each once or
  builds it with the same function. On 48 frames × 4,000 points with a fused surface (≈0.2 s to
  extract) on an M1 Pro, the UI-thread median per new frame fell from 236 ms to 26 ms at 4 fps
  (135 of 144 pieces prefetched), and from 216 ms to ≈110 ms at 24 fps, where one worker cannot
  keep up; 1,000-point surfaces (≈0.1 s each) at 24 fps went from 129 ms to 38 ms. Tests: `test_frame_derivation.py` (12 checks, including a real offscreen scrub whose
  image and precision info equal the in-memory playback's). Studio pytest 476/476, also with
  streaming forced on every file.
- [x] (2026-12-20) Playback tags select streaming below 64 MiB by default. Nuclear
  configurations share the eight-frame cache. Desktop and capture iterate trajectories
  once and pack time-sorted ribbons into temporary mappings. Tests cover track and segment
  limits, simultaneous times across chunks, prefetch-compatible random access, eviction,
  component filters, diagnostics and reverse GPU scrubbing. Studio pytest passed all 503
  tests on host Metal.
  Synthetic opens and full scrubs in fresh Studio Python processes on this Mac, comparing
  7e66361 with this change (peak RSS includes the interpreter, excludes the UI and GPU).
  The trajectory vertex/time, nuclear position/guide and fluid position hashes match.
  - 1,200 tracks × 200 segments, 28.75 MiB. 251.4 → 63.2 MiB, 1.85 → 1.71 s.
  - 5,000 deuterium configurations, 0.76 MiB. 84.8 → 40.8 MiB, 0.73 → 0.90 s.
  - 120 fluid frames × 6,000 points, 16.91 MiB. 159.0 → 32.5 MiB, 0.54 → 0.74 s.
- [ ] Residual: a distant jump still rebuilds the frame and its surfaces on
  the UI thread, as did in-memory playbacks and slow surfaces at 24 fps until 2026-12-14
  (record below); GPU upload and alpha-sort setup
  stay on the UI thread; surface neck construction can still require quadratic temporary
  memory. Prefetch shares the GIL with the UI thread, so it helps most when playback idles
  between ticks. Trajectory budget changes apply on reopening output or reselecting the default stream.
- [x] (2026-12-14) Derivation in worker processes; in-memory playbacks derive ahead. Threads
  cannot help (two to four derived 0.5–1.0× as fast as one: the work holds the GIL), so
  `render/derivation_pool.py` runs `derive_frame` in a `spawn` process pool
  (`TRECH_STUDIO_DERIVE_PROCESSES`, default half the CPUs, 1–4; 0 keeps the thread). Streamed
  frames load on the prefetch thread and derive in the processes, several at once; in-memory
  particle playbacks get `DeriveAhead` (claim before showing, schedule after). The default
  prefetch depth is processes + 1. Fixed on the way: `FrameSequence` eviction dropped prefetched
  frames nobody had asked for before already-shown ones, so a deeper window rebuilt every frame.
  M1 Pro, 4 processes, 48 × 4,000-point fused surfaces, UI-thread median per new frame: 24 fps
  in memory 216 → 30 ms, streamed 234 → 20 ms; 1,000 points at 24 fps 112 → 12 ms; 4 fps in memory
  216 → 15 ms. Images equal the on-thread build. Studio pytest 487/487, also with streaming
  forced and with processes off. Residual (queued): distant jumps; the workers' memory has no
  budget (in-flight frame copies and ≈15 MB meshes per 4,000-point surface; budget landed
  2026-12-16, below); measured on one machine.
- [x] (2026-12-16) A memory budget for derivations in flight. `DerivationBudget` in
  `render/derivation_pool.py` is shared by every playback (one pool, one memory). Each background
  derivation reserves its frame's input arrays plus the largest derived size of the last eight
  frames (`held_bytes`: NumPy arrays reachable from the entries, each counted once), and
  releases the share when its entries are merged, dropped, cancelled or failed. The first
  derivation in flight is always admitted, so a frame larger than the budget still derives.
  `DeriveAhead.schedule` stops its window at the first refused frame (`budget_stops`). The
  streamed `FrameSequence` prefetch still loads and caches a refused frame but leaves it
  underived (`derive_deferred`). `TRECH_STUDIO_DERIVE_BUDGET_MB` (default 256; 0 = no limit).
  Measured (M1 Pro, 4 processes, 48 in-memory 4,000-point fused surfaces of 5.6 MB each with
  inputs, 24 fps): no budget, peak 28.1 MB held, UI-thread median 0.1 ms; 256 MB, unchanged;
  24 MB, peak 22.5 MB, 0.2 ms, 37 refusals; 8 MB (under two frames), 5.8 MB, 128 ms (building on
  show, as without prefetch). Studio pytest 494/494, also with streaming forced; seven new tests
  in `test_frame_derivation.py` (array counting, the setting, admission and refusal, both
  playback paths with and without processes).
- [x] (2026-11-28) Automatic convergence control on the engine's own sampling error: the dock's
  **Statistical precision** control (percent, starting from the scenario's `run.precisionTarget`,
  disabled for multi-threaded scenarios) passes `--precision-target`, and the run summary's
  **Statistical precision target** section shows events completed / limit, stop reason, target,
  achieved relative standard error and the honesty note. The engine stops the run
  ([engine record](../../engine/precision/ROADMAP.md#statistical-precision-target-2026-11-28));
  Studio only submits the target and reads the result. `studio/tests/test_adaptive.py` covers the
  control's arguments and the summary.
- [ ] Residual: convergence control for other tallies and for model error (learned operators,
  cascades) needs engine error estimates for them. Studio never invents missing models or claims
  a render refinement improves simulation accuracy.

## Bundle-declared validation in Run summary (2026-11-09)

- [x] Run summary grades the loaded run against its bundle's declared output/family checks with
  the suite's shared evaluator (declarations through `trech inspect` with recorded `--param`s).
  Verification: `studio/tests/test_bundle_checks.py` (10, incl. a real-engine inspection of the
  photofraction bundle) and an offscreen window opening two recorded post-split runs (2/2 pass for
  `glass_from_sand`; 0/2 for an aerodynamics run that recorded no scores, matching
  `validate_scenario.py`). Pre-split runs whose recorded `examples/experiments/...` path no longer
  exists read "not graded".
- [ ] Residual: declarations are read from the current source, not a snapshot recorded with the
  run (no source/config-hash comparison yet); inspection runs synchronously on open (15 s cap);
  sweep gates are not graded from sibling runs inside Studio; no per-check jump to the emit/score
  row that supplied the value.

## Event deposit distribution in Run summary (2026-11-09)

- [x] Run summary shows the engine's event-deposit shape (mean ± engine stderr, stddev, min/max,
  zero-deposit fraction, skewness/excess kurtosis) as straight reads; an undefined shape is a warned
  row, and runs without the keys show no section (`test_run_summary_reads_event_deposit_shape_verbatim`).
- [x] Histogram (2026-11-11): the engine now bins the per-event deposit
  (`system_event_edep_histogram`); Run summary lists its bins verbatim in an "Event deposit
  histogram" section (`test_run_summary_lists_engine_event_histograms_verbatim`).
- [x] Per-volume histograms (2026-11-12): one "Per-volume deposit histogram · <name>" section per
  hit volume, and "Per-volume track length histogram · <name>" / "Per-volume secondaries
  histogram · <name>" sections per stepped volume (secondaries only where some were created), in
  the tables' order, read verbatim through the shared `_histogram_section`
  (`test_run_summary_lists_per_volume_histograms_verbatim`; a 200-event assembly run gives 25
  histogram sections over 19 scored volumes).
- [ ] Residual: histograms are text tables with bars, not plotted charts; many scored volumes give
  many sections (no collapse/filter); per-species per-volume histograms do not exist in the engine.

## Geometry resolution in Run summary (2026-11-09)

- [x] Run summary lists the engine's provenance `geometry_resolution` substitutions (material and
  parent fallbacks, volumes not built) as warned rows with a caveat; absent block → no section
  (`test_run_summary_lists_engine_geometry_substitutions`).
- [x] Outliner marks (2026-11-10): declared nodes the engine re-parented, skipped or gave a
  fallback material carry `⚠ engine substituted` and `engine:` tooltip lines from the provenance
  block (`test_outliner_marks_engine_geometry_substitutions`).
- [x] Overlaps (2026-11-10): Run summary shows the engine's `overlap` issues
  (`overlaps <sibling> by ≥ d mm` / `protrudes from <mother> by ≥ d mm`) and an "overlap count",
  plus a "Geometry overlap check" section (clean/overlap result, volumes, pairs, samples,
  tolerance) whenever provenance carries `geometry_overlap_check`; the Outliner marks both volumes
  of a sibling overlap and the protruding volume (`test_run_summary_shows_engine_overlap_check`,
  extended `test_outliner_marks_engine_geometry_substitutions`). Completion lists
  `geometry.overlapCheck`.
- [x] Refused runs (2026-11-12): a `geometry_refused` provenance record (engine
  `geometry.refuseOn`) yields a "Geometry refusal" section (refused kinds, refused issue count,
  "events run: 0") and a caveat, beside the existing resolution/overlap sections read from the same
  record (`test_run_summary_shows_engine_geometry_refusal`). Completion lists `geometry.refuseOn`.
- [x] Ignored config keys (2026-11-15): provenance `config_unknown_keys` yields a warned "Config
  keys the engine ignored" section and a caveat
  (`test_run_summary_lists_config_keys_the_engine_ignored`; Studio pytest 300/300). Residual:
  ~~the authoring/inspect views do not yet show the `config_unknown_keys` that `trech inspect`
  reports, so a misspelling is visible only after a run~~ (Scenario options warning, 2026-11-15
  below).
- [x] Pre-run unknown-key warning (2026-11-15): Scenario options shows inspect's
  `config_unknown_keys` above the controls and the console logs each; Run summary also lists
  `hook_patch_ignored_paths` as "onInit override: <path>" rows
  (`test_scenario_options_warn_about_config_keys_the_engine_ignores`, extended Run summary test;
  Studio pytest 301/301). Residual: the code editor does not mark the offending source line (the
  engine reports config paths, not JS locations); Studio runs never pass `--strict-config`.
- [ ] Residual: the 3D Scene layer still draws the declared geometry and does not highlight overlap
  regions (a re-parented volume at its
  declared position, a skipped volume as if built); the medium box has no Outliner node, so its
  material fallback appears only in Run summary; marks are lost when a draft is applied.

## Event multiplicity in Run summary (2026-11-10)

- [x] Run summary reads the engine's secondary-multiplicity and track-length shape verbatim
  (`test_run_summary_reads_event_multiplicity_verbatim`); older runs show no section.
- [x] Species split (2026-11-11): the section lists each secondary species the engine reports
  (optical photons separate).
- [x] Histogram (2026-11-11): "Secondary multiplicity histogram" lists the engine's
  `system_event_secondaries_histogram` bins verbatim. Per-species sections (2026-11-12) list each
  produced species' `system_event_secondaries_<species>_histogram` the same way.
- [x] Track-length histogram (2026-11-12): "Event track length histogram" lists the engine's
  `system_event_track_length_histogram` bins verbatim (`test_run_summary_lists_engine_event_histograms_verbatim`).

## Milestone 3 — the cascade, made legible

- [x] Cascade dependency warnings: the ladder reads effective starvation and inherited
  out-of-domain/starvation/off-band input names while retaining local coverage fields. The panel
  names the consumed facts behind each inherited warning; legacy/operator traces without lineage
  remain unreported. Builder/panel regressions cover inherited warnings, absent lineage, local
  joint-check wording and skipped missing-input evaluations; the full Studio suite passes with
  GPU-only checks skipped in the sandbox. Cross-call/operator
  lineage remains an [engine gap](../../engine/inference/trust/ROADMAP.md).
- [x] Scale ladder widget (**landed 2026-08-15**): a `Scale ladder` dock (tabbed with Console / Run
  summary / Emits) over a new pure `studio/trech_studio/cascade.py` builder. It reads every recorded
  inference pass out of `trech_hook_emits.jsonl` — a `ctx.cascade` **property** pass or a
  `ctx.evolve`/`ctx.react`/`ctx.interact` **operator** pass — and shows: the bands the run bridged
  (`bands_bridged`, the [inference workstream](../../engine/inference/ROADMAP.md#cascade-metrics-to-watch-regression-signals) headline cascade metric — a narrow point-predictor bridges
  one, `polyurethane_foam.js` bridges nano → meso → macro), which `seedKeys` came from the **Geant4
  base** (per-event tallies + `material.*` probes) rather than from the scenario, and per stage its
  band, what it predicted, and the engine's own trust flags rendered as badges: `EXTRAPOLATING`,
  `STARVED REGION`, `STARVED REGION (JOINT)` (in range on every axis yet far from any training
  point), `OFF TRAINED BAND`, `HEURISTIC DOMAIN` (an unmeasured hull) and `NO MEASURED
  ACCURACY`, alongside the stage's held-out R² and its **measured per-output error** (the engine's
  new `outputAccuracy`, whose `rmse` is a measured 1-σ residual). Honesty by construction: Studio
  sets no flag of its own — every badge names a boolean the engine decided — a counter a scenario
  renamed is reported as unrecorded rather than guessed, and a model with no metrics is described in
  words ("an illustrative map, not a trained-and-validated stage") instead of being shown with a
  flattering blank or a 0. The joint density check keeps **three** outcomes — covered, starved, and
  *not checked* — so a model carrying no joint reference can never read as one that passed. Detection keys on the **stage record's shape**, not the container name,
  because scenarios nest these traces under their own keys (`cascade`, `cascade_trace`,
  `chemistry_inference.stage_trace`). Verified against real runs: `glass_from_sand.js` (two
  illustrative maps, both badged) and `polyurethane_foam.js` (the same two maps plus its trained
  meso operator, badge-free, reporting `d_gel_dt` R²=0.99959 σ=8.25e-5). Tests:
  `studio/tests/test_cascade_ladder.py` (6 cases). *Remaining:* it is a read-only report — no click-through
  from a stage to the emit that produced it, no per-event scrub of how a stage's coverage changed
  over the run, and `trech_resim_queue.jsonl` (which events the coverage flag routed to resim) is
  still not read by Studio at all.
  **Engine signal (2026-07-24):** each `__cascade.trace[i]` carries a per-stage **trust
  profile** — training-domain coverage (`inDomain`, `domainMeasured`, `extrapolation`,
  `outOfDomainInputs`), in-hull starvation (`starvedInputs`), off-trained-band use (`scaleMismatch`,
  `trainedScale`), and held-out accuracy (`holdoutR2`/`holdoutSamples`, null for untrained maps) —
  plus run-level `stagesExtrapolating` + `stagesScaleMismatched` + `stagesStarved` and the run's
  `hook_predict_out_of_domain_count` / `stratify_low_confidence_count` in scores/provenance. The
  widget can badge an *extrapolating / starved / off-band / low-confidence* stage, show its held-out
  R², distinguish a trained-domain guarantee (`domainMeasured:true`) from a heuristic fallback, and
  even surface which events the coverage flag routed to resim (`trech_resim_queue.jsonl` with
  `source:"cascade_coverage"`) — the same honesty discipline as the determinism/gap-to-truth labels.
  Scenarios expose the trace via hook emits (e.g. `cascade_multiscale_demo.js`).
- [x] Inferred macro quantities beside their measured nano base, with gap-to-truth (2026-11-08).
  `glass_of_water_shaken.js` emits `observer_comparisons` + its `__cascade` report; the Scale
  ladder shows rest density 999.16 vs 998.2 kg/m³ (+0.096%), cohesion/viscosity as not graded
  (illustrative stages, no reference), the nano MD basis and the producing stage's badges.
  The recorded run shows `macro_fluid_params` as EXTRAPOLATING / HEURISTIC DOMAIN / NO MEASURED
  ACCURACY: the density agreement comes from an unvalidated macro map. Residual: only the glass
  scenario adopts the convention (MR `gap_to_truth`, beaker and lava endpoints do not yet), the
  values appear in the dock rather than as a viewport overlay, and the full-horizon media were not
  recaptured.
- [ ] Compute-shader particle/fluid overlay for `fluid_frame` emits (WGSL compute → instanced
  points/metaballs) so a shaken glass renders in the viewport, not only in the offline MP4.

<a name="model-browser-formats-and-actions-2026-12-02"></a>

## Model browser search reports (2026-12-03)

- [x] A `trech arch` outcome's Evolvo search report (`evolvo.search.report`, the `.search.json`
  the worker writes; a relative path resolves beside the outcome) is read by the scanner and
  summarised by the pure `search_summary`: evaluations, unique architectures, stop reason and one
  row per candidate (index, generation, origin, signature, parameters, loss, score, epochs, stop
  reason, cached). The row whose loss equals the outcome's `reported_selection_loss` is marked
  *selected*, the report's `best` *overall best*. The details show the table under each decision
  of that job; at most 200 rows, the rest counted. A named report that cannot be read is said so.
- Verification: `studio/tests/test_model_catalog.py` 16 tests (one new); full Studio pytest 432
  passed. On the committed live test outcome (`build/dev/tests/arch_generator/live`), the classic
  and evolved entries both show the seven candidates with the selected row marked.

## Model browser formats and actions (2026-12-02)

- [x] Files open in Studio's own viewer (2026-12-04). **Open in viewer** (was **Open in editor**,
  which handed the file to the system's default app) shows it in a read-only `FileViewer`:
  registered checkpoints are hash-checked by the store, so Studio never edits them. Single-line
  JSON weights are indented for reading, files over 8 MB show their head, a find box wraps, and
  **Open with system app** remains. Test: `test_browser_opens_files_in_studios_read_only_viewer`.

- [x] The browser now lists TorchScript modules known only by their `.pt.io.json` sidecar (IO
  names, bands and holdout from the sidecar; skipped when an evolved `.arch.json` twin describes
  the module), with the problem shown when the module is missing or the sidecar's
  `model_sha256` differs from its bytes (the engine refuses that pair). It lists the
  `ridge_optics_n_v1` and `logistic_stratifier_v1` loader formats too, with the IO names
  `GenericSurrogate` assigns (`H … density_gcm3 → refractive_index`, `feature_names →
  p_exceptional`), marked in the details as engine-assigned. **Reveal in folder** and **Open in
  editor** act on the selection; a binary module opens its twin or sidecar.
- Verification: `studio/tests/test_model_catalog.py` 14 tests (two new: formats and sidecar
  cases, the actions with injected openers); full Studio pytest 412 passed (the Studio venv in
  `build/studio-venv`). The committed repository scan now also lists
  `data/optics_surrogate_ridge.json`. Residuals queued above.

## Model browser (2026-11-18)

- [x] **Models → Browse all models (architectures and contexts)…** opens `ModelBrowser`
  (`ui/model_browser.py`). It lists every `generic_surrogate_v1/v2/v3` JSON and evolved
  TorchScript twin (`*.arch.json` beside a `.pt`) in `data/`, `examples/`, `projects/`, `ml/`, the
  `trech-ml` store, `build/arch` and user-added folders (kept in QSettings). The pure
  `model_catalog.py` summarizes the architecture (dense widths/activations, set-network blocks,
  or the evolved genome's lines) and the stored parameter count. It also shows IO, scale bands,
  measured or default domain and holdout ("no carried accuracy" when absent), plus generator
  provenance and each `trech_arch_outcome_v1` decision (chosen, classic reference, evolved not
  chosen). `engine/model_catalog.py` reads and SHA-256-hashes files. Models a loaded run used are
  matched by bytes to its `trech_model_artifacts_v1` manifest and show the registered role,
  element kind and required context.
- Grouping never invents a system name: origin, unnamed input context (models that read the same
  named inputs, the space domain routing works in), scale band or folder.
- Verification: `studio/tests/test_model_catalog.py` (11 tests); full Studio pytest 320
  passed. The repository scan finds 53 models (50 dense, 3 deepsets) in about 0.3 s.
- Residual (queued above): the per-scenario detected-domains view; sidecar-only `.pt`, ridge and
  stratifier formats; reveal/open actions.

## Models dock (2026-11-10)

- [x] Live JS definition/search editing (debounced draft inspection, line-numbered errors, search
  candidates, on-disk reload) and checkpoint management: sort by uses/recent/name/size,
  pin/activate, guarded delete, prune preview, verify, automatic usage after runs. Offscreen
  tests drive the real CLI.
- [ ] Per-candidate search report view (loss vs parameters plot, discarded candidates).
- [x] Diff of two checkpoints' carried metrics (2026-12-03): **Compare from here** sets a base;
  selecting another checkpoint appends `models.compare_checkpoints` to the details (per metric:
  base → other, delta, better/worse by the metric's known direction, one-sided when only one
  carries it; notes for different holdouts, a selection-run holdout and different IO). A deleted
  base is forgotten. Tests: `test_two_checkpoint_metric_diff`,
  `test_models_panel_compares_two_selected_checkpoints` in `studio/tests/test_models.py`.
- [x] Insert a `TRECH_ML.modelEntry(...)` snippet into the open scenario from a selected
  checkpoint (2026-11-16): **Insert in scenario** pins version + structure id, adds the
  `trech_ml.js` include when missing, and leaves the draft unsaved. Tests evaluate the snippet
  with the real `js/trech_ml.js` (pinned older version, resolved path, SHA-256), the editor
  insertion/undo, and the refusal of a checkpoint without a `generic_surrogate` file; a
  scratch scenario built from it passes `trech inspect --strict-config`. Studio pytest 304/304.
- [x] Show which loaded run used which checkpoint (2026-11-16): Run summary's "Model
  artifacts" rows name the stored checkpoint with the same recorded bytes (by SHA-256, never by
  path) or say "not a stored checkpoint", and show a TorchScript sidecar hash
  (`test_model_manifest_links_loaded_bytes_to_stored_checkpoints`). The summary is re-linked when the store changes (2026-12-04, below); runs per checkpoint landed
  2026-12-03.
- [x] The modelEntry snippet lands in a `models: [...]` array (2026-12-03):
  `CodeEditor.insert_model_entry` inserts at the cursor when it sits directly in one (not inside
  an entry), else at the end of the file's only such array, and refuses with a console message
  when there are none or several; commas are added as needed (`models.in_models_array`,
  `models_array_spans`, `array_entry_text`; strings and comments skipped). Tests:
  `test_models_array_detection_skips_strings_comments_and_entries`,
  `test_editor_places_model_entries_in_a_models_array`.
- [x] Run summary follows store changes (2026-12-04): `ModelsPanel.registry_changed` fires when
  `Registry.fingerprint()` (checkpoint ids, roles, structures, file hashes; not use counts)
  changes, including when another process rewrites `index.json`; `StudioWindow._refresh_model_artifacts`
  rebuilds only the loaded run's "Model artifacts" section (`RunSummary.replace_section`) and
  keeps the panel's filter and collapse state. Tests: `test_model_artifact_rows_follow_a_store_change`
  (`test_ui_panels.py`), `test_registry_changed_fires_only_when_checkpoints_change`.
- [x] The Models dock lists the runs that used a checkpoint (2026-12-03): `trech-ml touch --run`
  records `used_by_runs[]` (`{run, at}`, newest last, at most 20) per checkpoint; the details
  pane lists them newest first and counts older or by-id uses it cannot name. Tests: Node
  `ml.test.js` (bound, dedupe), `test_checkpoint_lists_the_runs_that_used_it`,
  `test_models_dock_shows_runs_recorded_from_provenance`.
- [ ] Native screenshot of the dock for the documentation gallery (media gates apply).

## Spectrum-prediction extension (2026-11-07)

- [x] Spectra dock activated by the scenario's `studio_mode` declaration: measured vs learned
  plot on emitted grids, engine trust badges, leaderboard/ablation, Node training job and
  `data_dir` hand-off. Offscreen tests cover parsing, badges, the panel and option switching.
- [x] Architectures tab shows the trainer's atomic split-noise checks (Repeated-CV and Group-CV
  RMSE columns, worst group, per-group tooltip) from the emitted `split_noise` block; values are
  parsed, never recomputed, molecular rows show "—", and a malformed group row rejects the
  report (2026-11-09). The two-run comparison landed 2026-12-04 (below).
- [x] Re-inspect target choices after **Use trained run** (2026-12-04). The button no longer
  reopens an already open scenario (which reset every option). It sets `data_dir`, re-inspects,
  and drops only the carried-over selections the new dataset rejects, through the generic
  `inspect_keeping_valid_overrides` (any scenario whose choices or ranges depend on another
  option benefits). The status says which selection was reset and to what. Before, a dataset
  without the selected molecule made inspection fail with "override must be one of the declared
  choices". Tests: real-engine `test_window_spectra_mode_declares_runs_and_loads_engine_output`
  (benzene removed, He kept, naphthalene default), unit test
  `test_reinspection_drops_only_the_overrides_the_new_declarations_reject`.
- [x] Compare two runs' leaderboards side by side (2026-12-04): **Compare with run…** on the
  Architectures tab, `spectra.compare_leaderboards` (pairs by task and architecture; per-task
  ranks; "better"/"worse" only beyond the larger CV std, else "within CV noise"; one-sided rows
  kept one-sided). Tests: `test_two_runs_leaderboards_compare_by_task_and_architecture`,
  `test_spectra_panel_shows_a_two_run_comparison` in `studio/tests/test_spectra.py`.
- [ ] Native screenshots of the Spectra dock for the documentation gallery (media gates apply).
