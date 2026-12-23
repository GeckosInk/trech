# Scenario and process editing — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P2** · R6 · All-scenario render parity (moving apparatus landed 2026-12-23): scalar colour bars, chart/text overlays, simultaneous streams and an all-family capture matrix. ([detail](#js-process-editing-and-comparison-scenarios-2026-10-30))
- **P2** · R6 · Transform gizmos (translate/rotate/scale) on the selected volume. ([detail](#milestone-2--real-time-scenario-editing))
- **P3** · R6 · Per-field diagnostics cover geometry substitutions and ignored keys only: a draft edit is not re-checked before it runs (a `trech inspect` pass on Apply could report unknown keys and materials live), and run-level records (hook failures, precision refusals) have no field to land on. ([detail](#milestone-2--real-time-scenario-editing))
- **P2** · R6 · Callback-bearing scene round-trip: reconstruct typed declarations (`TRECH_VALUE`), companions and callback source so a run that registered hooks can be exported; `scene_to_config` still refuses `hooks.registered`. ([detail](#milestone-2--real-time-scenario-editing))
- **P2** · R6 · Code editor: inline error markers, dynamic aliases/computed properties, template interpolation and complete config-schema completion (from Milestone 0). ([detail](../ROADMAP.md#milestone-0--the-basis-this-scaffold-landed-2026-07-11))
- **P3** · R6 · Dependency packaging refuses model files the recorded run never opened (strict mode or a disabled optics/stratifier loader records no SHA-256), so such transport runs cannot be exported with their declared model; files a model names internally are not followed. ([detail](#milestone-2--real-time-scenario-editing))
- **P3** · R6 · Custom material residuals (2026-11-26): Studio cannot check a `G4_*` component or world/volume material name offline (the engine drops an unknown component with a warning and reports `material_fallback` only after the exported scenario runs); ship Geant4's NIST material list with Studio or ask `trech inspect` to resolve names. A material cannot be renamed in the Inspector (references would need rewriting). ([detail](#milestone-2--real-time-scenario-editing))
- **P3** · R6 · JavaScript engine selector residuals: the engine is read back from provenance, which records only the hook engine, so a hook-free run that ran its scenario script on V8 shows no engine (the live lab names each generation's engine in its console lines since 2026-12-02 and in its status bar since 2026-12-05). ([detail](#js-process-editing-and-comparison-scenarios-2026-10-30), [recorded engine](#recorded-javascript-engine-2026-12-02))
- **P3** · R6 · Live lab editing residuals (2026-12-05): live Inspector edits have no undo, and a patch stays in force until the lab is stopped (no way to drop one); a patch masks a later Options value on the same config path (after an Inspector beam edit, **Beam energy** no longer changes the beam) without saying so; every batch reloads the whole output (scene, trajectories, emits, run summary), a cost never measured against `targetHz`, and live batches show no precision report. ([detail](#real-time-lab-loop-2026-12-05))
- **P3** · R6 · Live authoring extensions: asynchronous inspection, draft persistence, crash recovery, atomic multi-file saves, source-content provenance, widget layout, workflow jobs, validated model/kernel hot swap. ([detail](#js-process-editing-and-comparison-scenarios-2026-10-30))

<a name="real-time-lab-loop-2026-12-05"></a>

## Real-time lab loop (2026-12-05)

The Milestone 2 real-time loop: the live lab's batches draw in the viewport, and the Inspector
edits the running scene. Kernel-bound edits restart the lab process; in-process
reinitialization stays a [runtime P1](../../engine/runtime/ROADMAP.md#priority-queue).

- [x] Engine restart handshake: `lab_patch` (`changed`, `patches`, `restart_required`) after
  each `patch`, `lab_restart_required` (`trigger`, `changes`) before a kernel refusal of a
  re-evaluation, `--patches <file>` to start a lab with earlier patches, and `--viz*` capture in
  lab mode kept across re-evaluations ([CLI guide](../../../docs/engine/cli.md#restart-handshake-kernel-bound-edits---patches-and-per-batch-capture)).
- [x] `LiveScenarioLab`: `patch()` waits for the status and runs a batch or restarts; a restart
  relaunches with the values last asked for and every patch (`studio_lab_patches.json`), drops
  the replaced session's queued batch and refusal, and skips its emits.
  `set_continuous` paces one batch at a time to `1/target_hz`; `status()` / `describe_status()`.
  `LabSession.quit()` waits for the process, and signals of a replaced process are ignored.
- [x] Window: the lab captures `--viz-all` (trajectory cap from the render budget); each batch
  redraws the viewport through `open_output_dir(live=True)`, keeping the selection. Inspector
  edits of the live output become `live_config_patch` patches. The status bar shows
  `Live lab · gen 2 · QuickJS · 9.8/10 Hz · 20 events · 1 patch · 1 restart · continuous`, and
  **Run ▸ Live lab: run continuously** toggles the timed loop.
- Evidence: `studio/tests/test_live_lab.py` with the dev engine. The real-engine session ran
  six batches: a beam param (1.25 → 2 MeV) and a beam patch (3 MeV) each restarted it once, with
  no error. Scenes read 1.25, 1.25, 2, 2, 3, 3 MeV; deposits were equal within a kernel and
  differed across the beam change; a seed patch ran on the same kernel. In the window test, a
  live batch loaded, an Inspector energy edit to 3 MeV was sent as a patch, and the redrawn
  scene was the engine's 3 MeV one. CTest `trech_lab_patches` covers the engine side.
- Residuals queued above: no undo, patches masking Options values, per-batch reload cost and no
  live precision report.

<a name="recorded-javascript-engine-2026-12-02"></a>

## Recorded JavaScript engine (2026-12-02)

- [x] `run_summary.recorded_js_engine(result)` reads provenance `js_engine`, else `"quickjs"` when
  hooks ran, else `None`; the Run summary shows it as **Determinism & provenance ▸ JavaScript
  engine**.
- [x] Scene export (`scene_to_js`/`scene_to_bundle`, `js_engine=`) adds
  `writer.js_engine_header`: one comment naming a non-QuickJS engine and the `--js-engine` flag.
  The config is unchanged and QuickJS exports stay byte-identical; an engine string with
  characters other than a name and version tokens is refused. Test:
  `studio/tests/test_scene_writer.py`.
- [x] Live lab: `engine.live_lab.script_engine(status)` reads each `lab_script` status's
  `js_engine` (absent = QuickJS); the generation line ends `on <engine>` and each batch result
  carries `js_engine`, shown by `describe_batch`. Test: `studio/tests/test_live_lab.py`.

<a name="asynchronous-javascript-engine-probe-2026-12-02"></a>

## Asynchronous JavaScript engine probe (2026-12-02)

- [x] `ui/js_engines.py` `JsEngineProbe` runs `trech engines` through `QProcess` (3 s kill timer,
  last request wins) and fills the selector when it answers, so Studio no longer blocks at start;
  a **Refresh** button beside the selector asks again after a rebuild. `locator.parse_js_engines`
  is the one report reader. Tests: `studio/tests/test_engine_locator.py`, `test_adaptive.py`.

## JS process editing and comparison scenarios (2026-10-30)

- [x] Engine-inspected root/include source inventory; editor retains per-source drafts,
  rejects overwriting external changes and keeps Run tied to the root scenario. Save + apply UI
  re-inspects typed declarations, removes stale override names and reapplies `TRECH_STUDIO`
  titles, panel visibility and process descriptions without restarting Studio.
- [x] Processes displays configured model paths/scales and declared transport/training/inference
  roles. These are descriptions; actual execution/trust remains the engine's run/scale trace.
- [x] Generic material stream selector, explicit comparison step-clock units, and optional
  `show_geant4_scene:false` to hide unrelated transport probes without changing their physics.
  Precision/capture metadata reports scene visibility. NaCl and Euler-airflow comparison
  scenarios use existing frame/sphere/vector playback and normal output inspection.
- [ ] All-scenario render parity remains incomplete (moving apparatus landed 2026-12-23): legends/scalar colour bars, chart/text overlays and simultaneous streams need
  generic implementations plus an all-family engine/capture matrix. The stream selector
  chooses one recorded stream; it does not composite them or implement those missing families.
- [x] JS source draft guard: dirty markers cover visible and dormant root/include drafts;
  Save/Discard/Cancel protects scenario switches and window close, with Cancel as default.
  Cancel/failed Save preserves source text, playback and active jobs, including browser/Chemistry
  switch paths. Browser activation runs once per action. External changes are checked across all
  changed sources before writes; Save still affects the next run only.
- [ ] Live authoring extensions: asynchronous inspection, typed-option/Chemistry draft persistence,
  crash recovery and atomic multi-file disk saves, source-content provenance, arbitrary JS widget
  layout, workflow job execution with
  progress/cancellation and validated model/kernel hot swap. Current Save affects the next run;
  active Geant4/model workers are unchanged. Offline trainers remain outside the UI process.
- [x] V8 is an optional TRECH engine (2026-11-21, `--js-engine v8` / `TRECH_JS_ENGINE`), not
  part of Studio. No training or Geant4 logic moves into Studio's viewer/render layer.
  **Engine selector (2026-12-01):** `trech engines` reports the JavaScript engines a binary has
  (schema `trech_js_engines_v1`: `available`, `identity`, `default`, `default_error`). Studio
  probes it once at start (`engine.locator.probe_js_engines`) and fills **Precision and
  resources ▸ JavaScript engine**; a choice other than **Engine default** adds
  `--js-engine <name>` to runs and the live lab. The selector is disabled when the binary has
  one engine or predates the command. Verification: `studio/tests/test_engine_locator.py`
  (fake reports, an engine without the command, both real builds) and `test_adaptive.py`
  (selector arguments). Residuals are in the Priority queue.

Contracts: `docs/studio/studio_authoring.md`, `docs/scenarios/process_references.md`, `docs/engine/v8.md`.
Behavioural tests: `studio/tests/test_authoring.py` (real-engine reinspection plus Qt editor/stream checks).
Source-guard verification: full pytest 106 passed, one GPU-detail check skipped because the sandbox
exposes no Metal adapter. Tests preserve dormant/visible drafts and active jobs on Cancel/failed
Save, reject conflicting external edits before writes, preserve drafts after failed target opens,
and exercise Save/Discard plus browser/Chemistry/close paths. Dirty labels and the actual guard
dialog were visually checked; no reference media was regenerated.
Earlier comparison-foundation verification passed 99/99 with local Metal access, including the
five GPU playback cases.
Fresh NaCl/airflow run captures were rendered with Studio's wgpu path and visually inspected;
quantitative comparison physics remains unvalidated as recorded in the [reference workstream](../../scenarios/references/ROADMAP.md).

## Milestone 2 — real-time scenario editing

- [x] **Typed scenario Options (2026-07-15):** `TRECH_VALUE` declarations are evaluated by the
  engine through Geant4-free `trech inspect` (never regex-parsed by Studio), mapped to grouped
  number/integer/boolean/choice/text controls in the right sidebar, preserved across compatible
  source refreshes, and sent back as validated JSON `--param` values on batch Run. Refraction,
  H2O-fluid, and CNT-fluid examples exercise sizes/levels, temperatures, source and sampling.
- [x] **Transport Inspector drafts:** world size/material, primitive box/sphere/tube/cylinder
  dimensions, volume pose/material and single/named beam particle/energy update the SceneModel,
  Outliner and viewport after lossless-writer validation. Apply is atomic on invalid values;
  callback/model-bearing or mismatched runs stay read-only. Drafts hide recorded playback and
  precision, retain original provenance/results, and never modify open JS drafts or active jobs.
  Save/export, Discard and default-Cancel protect replacement/close; failed/cancelled export keeps
  the draft. Exported scenarios must be opened/run separately. Geometry overlap/material/particle
  validity remains the engine's responsibility. Focused Inspector/export/source-guard checks pass
  35 tests, including rejected scene-less loads preserving the previous scene/run pairing;
  reference media was not regenerated.
- [x] **Beam source Inspector controls:** direction/origin, disk spot radius, divergence cone
  half-angle and fractional energy sigma use the recorded source config plus optional scene-draft
  overrides. Apply validates finite/nonzero direction, nonnegative spreads and a 0–180° cone
  before updating the scene. No-op/default omissions, reverting fields, exact untouched energy,
  spectra/polarization and named source identity survive export; invalid edits remain atomic.
  Exported sources pass real-engine inspection. These are authored settings; the viewport does
  not preview a newly simulated beam until the exported scenario is run.
  Verification (2026-11-04): full Studio pytest 240 passed, five GPU checks skipped because
  the sandbox exposes no adapter; Debug CTest 36/36 pass. A fresh run was edited through the
  actual Inspector and exported with an exact expected config. Its 24 primary birth positions
  stay in the edited perpendicular disk, directions stay within the edited cone, and energies
  vary with the retained spectrum/spread. Two serial reruns match score/scene/trajectory bytes.
  Inspector layout was visually checked; reference media and the full physics report were not
  regenerated. These checks validate source authoring/replay, not physical accuracy.
- [x] **Primitive creation and deletion (2026-11-16):** add world-level box, sphere, tube
  or cylinder primitives from World. Remove leaf volumes in the volume Inspector. Invalid
  sizes, colliding names and orphaned children are rejected before committing the draft.
  Outliner selection and the viewport follow the edited draft. The original source and recorded
  config are retained. The exported JS round-trips through real `trech inspect --strict-config`.
  A serial Geant4 run of that export recorded the replacement box with its edited dimensions
  and position. Studio pytest passed 303 tests, with five GPU tests skipped for lack of an adapter.
- [x] **Scene draft undo/redo (2026-11-22):** **Edit ▸ Undo/Redo scene edit** walks a linear
  history of applied Inspector drafts (`scene/history.py`), restoring geometry, beam fields and
  the edited node's selection. Undo back to the recorded or last-exported scene clears the unsaved
  flag; loading another scene clears the history. Studio pytest covers the pure history and the
  window flow (`test_scene_history.py`, `test_scene_editing.py`), including real key events: a
  focused Inspector field keeps Ctrl+Z for its own text, and the scene undoes otherwise.
- [x] **Nested creation and reparenting (2026-11-23):** the Inspector's **parent** control
  (`scene_parent`) nests a new volume or reparents an existing one; it offers the default, the
  world, the medium box and every volume that is not the selected one or its descendant.
  `SceneModel.world_placements()` composes each volume with a parent declared earlier (an
  unknown, later or built-in parent places it in the world, as the engine does), and the renderer
  and camera bounds use it. Before this, Studio drew every volume at its local placement, which
  misplaced recorded nested volumes with an offset parent (none of the bundled nested scenarios
  offsets its parent). `test_scene_hierarchy.py` covers composition through a rotated parent,
  the engine fallbacks, nested creation with export and reparenting into a later volume.
  Studio pytest 358/358.
- [x] **Rotation sense matches Geant4 (2026-11-23):** Studio (`scene.model.euler_matrix`, the
  renderer's `_rotation_matrix`) and `tools/viz` now draw `(Rz·Ry·Rx)ᵀ`, the rotation
  `G4PVPlacement` gives a volume when handed the engine's frame rotation. Evidence: the Geant4
  probe `tests/fixtures/rotation_sense/rotation_sense_probe.js` (100 MeV protons, slab at
  `[25, −35, 40]`) deposits 112 MeV at the `Rᵀ` point and ~1e-21 MeV at the active, reversed-order
  and negated-angle points; a pad nested in a frame at `[0, 0, 30]` deposits 157 MeV on the `Rᵀ`
  side and 0.27 MeV on the other. Studio pytest 359/359 and `tools/viz` 20/20 (render venv) carry
  both anchors; the old `tools/viz` assertion (+Z to −Y for `[90, 0, 0]`) was the active sense and
  is now +Y. No bundled scenario rotates a shape that is not symmetric under the change, so no
  reference media changed.
- [x] **Custom material definitions (2026-11-26):** **Add custom material…** in World and an
  editable Inspector for authored materials (density, SMILES label, one-per-line components by
  element or material, fraction or atoms, optional isotope `A`), plus **Remove material from
  draft**. `scene/materials.py` applies the engine's `buildCustomMaterials` rules before Apply;
  the writer validates new and changed entries and refuses removing a material still in use.
  `RunAction` now emits `element`/`atoms`/`massNumber` per viz-scene component (older scenes lost
  them; the Inspector falls back to the recorded config). Evidence: a Geant4 run of an exported
  draft with `brine` (G4_WATER + Na + Cl) nested in `salted_heavy` (with the recorded deuterated
  `heavy_water`) built every material with no `geometry_resolution` record, while the same export
  with an undeclared volume material reported one `material_fallback` to G4_AIR; the run's viz
  scene loads back with components equal to the recorded config. Studio pytest 391/391,
  `tools/viz` 20/20, Release CTest 81/81.
- [x] **Per-field engine diagnostics (2026-11-28):** `run_summary.engine_field_diagnostics`
  maps each `geometry_resolution` issue to the Inspector field it concerns (material fallback →
  material, world/medium material, parent fallback → parent, skipped volume → shape, overlap →
  position, both siblings) and each `config_unknown_keys` path under `geometry.volumes[i]`,
  `beam`/`beams[i]` or `environment` to its volume (named from the recorded config), beam or the
  World. The Inspector adds an **Engine diagnostics · recorded run** section and sets the edit
  field's tooltip; loading another scene clears it. `geometry_resolution_marks` now shares the
  issue parser (same lines). Evidence: a real `trech run` of a volume with
  `material: "unobtanium"` and `colour` read back as material and key rows on that volume (and
  showed `positionMm` is not a key the engine reads). `test_inspector_diagnostics.py` 4 tests.
- [ ] Inspector extensions: crash
  recovery. Current
  Inspector drafts require a matching, exportable transport run; callback/model-bearing scenarios
  continue through the source editor and typed Options.
- [x] **Real-time lab loop** (delivered 2026-12-05, [record](#real-time-lab-loop-2026-12-05);
  the history below is kept): inspector edits become `{"action":"patch",…}` commands to a live
  `trech lab` session; `simulate` streams snapshots back into the viewport (the 60 Hz path).
  The engine-side adaptive round planner is landed: omitted counts learn seconds/round online and
  fit the next batch to `targetHz`; `studio/trech_studio/engine/lab.py` routes `lab_round_plan` telemetry separately.
  Compatible batches now reuse one initialized Geant4 kernel, with per-batch config provenance;
  event count, seed and planner changes are live. Since 2026-11-21 **Run ▸ Start live lab**
  re-tunes a scenario's hooks live (Options → `params`, saves → `--watch` reload) and logs each
  generation, refusal and batch emit. Remaining work is wiring inspector edits and
  live snapshots/precision into the viewport, plus a restart/reinitialize handshake for
  kernel-bound geometry/beam/physics/scoring edits (currently rejected explicitly).
- [ ] Transform gizmos (translate/rotate/scale) on the selected volume.
- [x] **Source dependencies and volume hierarchy (2026-11-22):** `scene_to_bundle` packages
  every `models[].path`, optics surrogate and stratifier file (and a TorchScript `.io.json`
  sidecar) into `<export>_deps/` only when its bytes match the run's `model_artifacts`
  SHA-256, and repoints the config; File ▸ Export writes the folder and never replaces a
  different existing file. The engine now reads optics/stratifier paths beside the scenario
  too (`trech::resolveArtifactPath`), so the bundle runs from any directory. Volumes export
  parents-first with a stable order; unknown parents, cycles and recorded configs that relied
  on the world fallback are refused. Verification: `test_scene_dependencies.py` (16 tests,
  including a real Geant4 run of `optics_surrogate_demo`, an edited export and its rerun from
  an unrelated working directory loading the same ridge SHA-256 under `--strict-config`) and
  CTest `trech_model_loader_snapshots`. Residuals are queued (callback round-trip, unopened
  dependencies, Inspector parent control).
- [ ] Complete `SceneModel → scenario .js` round-trip. **Transport foundation landed:**
  pure `scene_to_config` / `scene_to_js` plus `File → Export scene scenario…` export loaded
  transport runs using the full recorded config. Exact unchanged config and isolated geometry/
  energy edits are verified through real `trech inspect`; origin/spread, isotopes, unused
  materials, physics options and independent primary sources survive. Derived appearance is
  excluded. Export rejects missing/mismatched config, JS callbacks and external models instead
  of silently stripping them or breaking relative dependencies. The File action preserves the
  current source workspace and cannot overwrite its sources/drafts. Hierarchy ordering and
  dependency packaging landed 2026-11-22 (above). Remaining: typed declarations/companions/
  callback source reconstruction (queued P2) and Inspector hierarchy controls. Named beam source identity survives
  reorder/nonprimary deletion; primary replacement, renaming/adding identities and ambiguous
  unnamed-source edits still require the original scenario. Geometry overlap/material validation and
  physical results remain the engine's responsibility; inspection alone does not validate them.

Transport draft verification: full Studio pytest 226 passed, five GPU checks skipped because the
sandbox exposes no adapter. Completion/authoring focused checks also pass 42 cases after the final
keyboard polish. Inspector and completion popup captures were visually checked. A fresh serial
transport run was loaded, edited through Inspector, exported and inspected with an identical
expected config; its Geant4 rerun emits the edited volume dimensions/placement. Draft/source/job
isolation and cancellation are covered by focused tests. This verifies authoring, not physical
accuracy; reference media and the full manual physics report were not regenerated.
