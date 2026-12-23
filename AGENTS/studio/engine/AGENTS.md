# Engine bridge and output contracts — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [Configuration, CLI and provenance](../../engine/core/AGENTS.md) · [JavaScript host and live lab](../../engine/runtime/AGENTS.md) · [Recorded process and scalar views](../processes/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

**Model artifacts:** `studio/trech_studio/engine/outputs.RunResult.model_artifacts()` selects the recorded scenario
model registry snapshot from completed scores or provenance. Run summary displays loaded/missing
entries, SHA-256, byte sizes and declared role/kind/scale, including ordinary point/cascade models.
It never reopens model paths or infers physical validity from hashes. Old loaded-name-only runs
say identities were not recorded; unknown manifest schemas remain visible as unsupported.
The optional `loaders` list records separate optics/stratifier byte snapshots and distinguishes
failed loads from intentional strict/disabled states. Disabled loaders are not warnings.

#### `studio/trech_studio/engine/` — the only code that talks to the binary

##### [`studio/trech_studio/engine/locator.py`](../../../studio/trech_studio/engine/locator.py) · [`runner.py`](../../../studio/trech_studio/engine/runner.py)

`locator.py` (`EngineLocation`, `locate_engine`) honors explicit/`TRECH_BIN` choices, then tries
newest executable builds and PATH against a bounded Geant4-free inspection-protocol probe.
It checks typed overrides, bundle sources and Studio metadata; it does not establish source/version
or every scenario/backend compatibility. Each probe is synchronous with a three-second timeout.
Relative paths are normalized at `EngineLocation` construction before subprocess cwd changes.
Missing/nonexecutable explicit choices report their path without fallback.
`probe_js_engines` runs `trech engines` (3 s timeout) and returns a `JsEngines` report
(`available`, `default`, `identity`, `error`); an engine without the command yields an empty
list and the Precision and resources selector stays disabled. `parse_js_engines` reads the
report for both it and Studio's asynchronous `ui/js_engines.py` `JsEngineProbe` (2026-12-02: a
`QProcess` with a 3 s kill timer; `finished(JsEngines)`; a new `start` abandons the running
probe so the last request wins). The main window starts it at launch and on the selector's
**Refresh** (`AdaptiveControls.js_engines_refresh_requested`, `set_js_engines_probing`). Tests:
`test_engine_locator.py`, `test_adaptive.py`. A finished run's engine is read back from
provenance by `run_summary.recorded_js_engine` (Run summary row; scene-export header comment via
`writer.js_engine_header`, 2026-12-02); provenance names only the hook engine.
`runner.py` (`EngineRunner`, `RunResult`) runs `trech run` and returns the output dir.
`LabSession.start(..., extra_args)` / `LiveScenarioLab.start(..., extra_args)` append arguments as
given (the Engine trace panel's `--trace`). `trace_feed.py` (Qt-free) builds `--trace` arguments
and tails `trech_trace.jsonl` incrementally (partial last line kept, restart on truncation or a
replaced file).

##### [`studio/trech_studio/engine/outputs.py`](../../../studio/trech_studio/engine/outputs.py) · [`parameters.py`](../../../studio/trech_studio/engine/parameters.py) · [`lab.py`](../../../studio/trech_studio/engine/lab.py) · [`live_lab.py`](../../../studio/trech_studio/engine/live_lab.py)

`outputs.py` parses an output dir into typed objects (`Trajectory`, `HookEmit`, scores/provenance).
`RunResult.recorded_config()` parses the latest provenance `config_json` into a detached config
for transport-scene export; a malformed latest snapshot or missing snapshot at the latest
`run_start` never falls back to an older run. A later `run_end` without a snapshot is tolerated.
The authoring writer requires this full snapshot because viz geometry omits source/material facts.
`parameters.py` (`ScenarioInspection`, `ScenarioParameter`) asks `trech inspect` for real
`TRECH_VALUE` declarations and passes JSON-typed `--param` back on Run — **never** regex-parses
scenario source or computes physics. `lab.py` (`LabSession`) owns the real-time protocol
(`patch`/`simulate`/`snapshot`/`params`/`reload`/`quit`, snapshot JSON at `lab.targetHz`,
`round_plan` telemetry, `script_status` for `lab_script`, `patch_status` for `lab_patch`,
`restart_required` for `lab_restart_required`, `refused` for `lab error:` lines). It
strips the interactive `trech-lab> ` prompt first: the engine prints it before reading each
command, so it prefixes the first line of every reply. `quit()` waits for the process to end
(terminate, then kill), and the process signals carry their process, so output, errors or exit
of a session already replaced are ignored. `live_lab.py` (`LiveScenarioLab`, menu
**Run ▸ Start live lab**) runs `trech lab <scenario> --watch` with the Options values, sends
later Options changes as one debounced `params` with only the changed values, and runs a batch
after saving a file the active generation read; the engine's watch decides whether to reload.
`patch(subtree)` (Inspector edits) sends one `patch` and waits for its `lab_patch` status: a
batch on the same kernel, or, when `restart_required` (or a `lab_restart_required` notice for a
re-evaluation), a restart deferred to the event loop. The restart quits the session and starts
it again with the values last asked for and every patch so far, written to
`<output>/studio_lab_patches.json` and passed as `--patches`. Output from the replaced
session after the notice (its queued batch, its refusal) is dropped, and the emit offset skips
what it wrote (`trech_hook_emits.jsonl` is appended across sessions). `set_continuous(True)`
keeps one batch in flight, each started after the rest of its `1/target_hz` slot. Each batch
reports its round plan, the new `onRunEnd` emits (read by byte offset) and the scene manifest it
wrote; `status()`/`describe_status()` feed the status-bar label. The engine accepts or refuses
every change; Studio never evaluates the scenario.

### Output contracts Studio depends on (do not silently break)

Schemas live in [`docs/engine/output_schema.md`](../../../docs/engine/output_schema.md). Change a field there →
update the parser in `studio/trech_studio/engine/outputs.py` and the consuming scene/render adapters in the same change.

| File | Studio consumer | What Studio uses |
| --- | --- | --- |
| `trech_viz_scene.json` | `studio/trech_studio/scene/loader.py` → `studio/trech_studio/scene/appearance.py` | world/medium, volumes (shape/pose/tags), materials, `derived_optics` (mean n + absorption/scatter lengths + visible-band `samples[]`), beams |
| `trech_viz_trajectories.jsonl` | `studio/trech_studio/engine/outputs.py` → `studio/trech_studio/render/playback.py` | sampled polylines + per-step `time_ns`, `material`, `process`, `interaction` → timeline-scrubbed beam |
| `trech_hook_emits.jsonl` | `studio/trech_studio/ui/console`, `studio/trech_studio/render/playback.py` | `fluid_frame` (m) and `material_frame` (native units) become held frames. Radii/bonds/vectors retain emitted centres and units. `grid` draws continuous class boundaries and honors `replaces_points`; disjoint `material_groups` draw separate Gaussian liquid/gas bodies. Non-mm streams hide the mm scene. Processes/capture share held clock/HUD/legend text. Recorded `apparatus` (moving shapes and meshes with `vertex_rgba`) is parsed by `render/apparatus.py` since 2026-12-23. 3D labels and charts still need viewport support ([rendering roadmap](../rendering/ROADMAP.md)). |
| `trech_scores.jsonl` / `trech_provenance.jsonl` | `studio/trech_studio/ui/console`, run summary, `precision.py` | tallies, determinism/seed provenance, event/trajectory counts and caps |
