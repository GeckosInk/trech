# Configuration, CLI and provenance — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [Precision profiles and runtime budgets](../precision/AGENTS.md) · [JavaScript host and live lab](../runtime/AGENTS.md) · [Tests and validation ownership](../../tooling/validation/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

- **New config fields are conditionally serialized.** Emit a field only when non-default so config
  hashes stay byte-identical for scenarios that don't use it (`materialProbe`, `analytic.checks`,
  `models[].scale`/`operator_role`/`element_kind`/`required_context_keys`, `precision`, beam
  spread/polarization/spectrum, `run.threads`, `physics`, …). Enforced in
  [`src/core/Config.cpp`](../../../src/core/Config.cpp); round-trip in [`tests/test_config_roundtrip.cpp`](../../../tests/test_config_roundtrip.cpp).

### C++ engine — `trech_core` ([`src/core/`](../../../src/core), [`include/trech/core/`](../../../include/trech/core))

#### [`src/core/Config.cpp`](../../../src/core/Config.cpp) · [`Config.hpp`](../../../include/trech/core/Config.hpp)

Owns `TrechConfig` and all config JSON (de)serialization. Change here for the config surface,
new collections, and conditional serialization.

- **Key symbols:** `TrechConfig` (the whole config tree: `run`/`determinism`/`detector`/`beam(s)`/
  `optics`/`materials`/`geometry`/`hooks`/`models`/`materialProbe`/`analytic`/`nuclear`/`precision`/
  `stratify`/`viz`/`lab`/`system`/`multiscale`/`physics`); `PhysicsConfig` (`physics.list` names a
  Geant4 reference list — empty keeps QBBC; `radioactiveDecayThresholdYears` raises Geant4's 1-year
  very-long-decay cut; string shorthand = list); `configFromJsonString`; `configToJson`. Collections
  normalize single-or-array; `environment`/`medium` alias `detector` at parse time (canonical output
  stays `detector`). `ModelConfig` carries cascade `scale` plus contextual operator
  `operatorRole`/`elementKind`/`requiredContextKeys`. `PrecisionConfig`/`PrecisionAxisConfig` carry
  the run's precision rung and the scenario-mapped axes (`precision` shorthand: a bare string is the
  profile; an unknown name normalizes to `custom`; a `representation` role is forced display-only).
- **Typed field readers:** `fieldOr` / `fieldValue` read a present field of the wrong JSON type
  as a `FieldError` naming the field, and `located(where, ...)` prefixes each nesting level, so a
  parse error reads `optics.spectrum[1][1] must be a number` or
  `beams[0] ('p').spread.divergenceDeg must be a number`. Every config block is typed (2026-11-15);
  any JSON error a reader does not name itself still carries its block/entry location
  (`models[0] ('m'): [json.exception...]`). String lists
  (`appendStringListFromJson`) reject non-string entries. Numbers are never read from booleans.
  Every integer-typed field (`fieldOr`/`fieldValue` with an integral type, and `integerFieldOr`)
  goes through `integerFieldValue` (2026-11-16): `2.5`, `10.0` or `"3"` is `must be an integer`,
  a negative value into an unsigned field (`run.seed`) is `must be a non-negative integer`, and a
  value outside the C++ type is `is out of range`, where nlohmann used to truncate, wrap or
  overflow. JavaScript's `JSON.stringify` never writes `10.0`, so integral JS numbers parse.
- **Block and entry types (2026-11-17):** object-only blocks and collection entries go through
  `objectAt(j, where, expected)`: JSON `null` still means "unset" (defaults kept, entry skipped),
  any other non-object is a `FieldError` such as `run must be an object (got number)`,
  `physics must be a string or an object (got number)`, `materials[1] must be an object` or
  `geometry.volumes must be an array or an object` (`rejectCollection`). Before, a scalar in an
  object position silently ran with that block's defaults, also through a lab `patch`. An inner
  message starting with a space joins `located()` without a dot. Permissive `trech inspect`
  reports the located message as `config_error` (Studio's options panel shows it); strict
  inspect still exits 1. All 60 parseable example scenarios inspect without `config_error`.
- **Unknown keys (2026-11-15):** a thread-local key-read ledger records every key the parser asks
  an object about (`has`, which replaced `json::contains` in the parse section, and the field
  readers); afterwards `collectUnknownKeys` lists each key of a queried object that was never
  asked about as a dotted path (`geometry.volumes[1].colour`, sorted per object) in
  `TrechConfig::unknownKeys`. Objects the parser never queries (free-form `hooks.inputs`) are not
  judged, and hook-toggle booleans count as read. The list is never serialized (hashes
  unchanged); `trech run`/`lab` print one `TRECH config: ignoring unknown key` line per key,
  `trech inspect` adds `config_unknown_keys`, and provenance records it. When adding a parser key,
  read it through `has`/`fieldOr`, or it will be reported as unknown (the round-trip test fails if
  any serialized key is unread). `--strict-config` (all commands) turns them into an error
  (`requireNoUnknownConfigKeys`) before any output is written; it also refuses an `onInit`
  override whose leaves were not applied (`HookDispatchReport::ignoredPatchPaths`, recorded in
  provenance as `hook_patch_ignored_paths` and warned on stderr without the flag).
  `models[i].registry`, the checkpoint annotation `TRECH_ML.modelEntry()` adds, is an accepted
  key (it must be an object; not serialized, not acted on), so a strict config can load a
  registered checkpoint.
  Fully located range errors (`run.timeBudgetSeconds must be ...`) pass through unchanged. Use
  `fieldOr` for new fields.
- **Tests:** [`tests/test_config_roundtrip.cpp`](../../../tests/test_config_roundtrip.cpp) (byte-stable hashes; named parse errors).
- **Common mistakes:** unconditionally serializing a new field breaks every scenario's config hash;
  gate it on non-default and extend the round-trip test.

`StratifyConfig.resimOnStarvation` and `resimOnScaleMismatch` are independent false-default,
conditionally serialized inference resim policies. `resimOnLowConfidence` retains its hull-only
meaning; the [trust contract](../inference/trust/AGENTS.md) owns evidence/routing semantics.

#### [`src/core/RunOptions.cpp`](../../../src/core/RunOptions.cpp) · [`RunOptions.hpp`](../../../include/trech/core/RunOptions.hpp)

CLI parsing and run-time option carrier. Owns the command dispatch surface.

- **Key symbols:** `enum class CliCommand { Run, Inspect, Lab }`; `RunOptions` (carries
  `command`, paths, seed/events overrides, `scriptParameterOverrides`, hook counters, the
  post-`Initialize` carriers `analyticChecks`/`derivedOptics`/`materialProbes`, `hookRuntime`,
  and the observation-only 3D capture `captureViz`/`captureVizNonOptical`/
  `captureVizMaxTrajectories` from `--viz`/`--viz-all`/`--viz-max-trajectories`);
  `parseRunOptions`; `runUsage`; `applyRunOverrides` (applies the capture to `cfg.viz`).
- **Common mistakes:** a `--viz` capture changes the captured run's serialized config/hash (it is
  a different, honestly-recorded run); never make it the default.
- **Tests:** [`tests/test_cli_parse.cpp`](../../../tests/test_cli_parse.cpp).

#### [`src/core/LabSession.cpp`](../../../src/core/LabSession.cpp) · [`LabSession.hpp`](../../../include/trech/core/LabSession.hpp)

Owns the real-time `trech lab` protocol (no Geant4 dependency; the runner calls it).

- **Key symbols:** `LabSession::applyCommandJson` (parses `patch`/`simulate`/`snapshot`/`help`/
  `quit`), `observeSimulation` (feeds the wall-seconds/round EWMA), `roundTelemetryJson`
  (`lab_round_plan`), `config`. Omitted `simulate.events` → EWMA picks a count fitting
  `lab.targetHz`, bounded by `min/maxRoundsPerTick`.
- Lab patches parse a detached JSON merge result through the ordinary typed config reader and
  honor `--strict-config`. Permissive commands return ignored config paths for CLI warnings.
  Invalid patches and invalid explicit `simulate` overrides leave configuration and planner
  telemetry intact.
- **Scenario-backed sessions** (`LabSession(cfg, strict, /*scriptBacked=*/true)`, 2026-11-21):
  `reload` and `params` (`{"values":{name:json}}`) only return `requestScriptReload` plus the
  changes; the CLI evaluates the script through `LabScriptHost` (see the
  [runtime handbook](../runtime/AGENTS.md#live-lab-script-host--srcjslabscripthostcpp)).
  Every accepted patch is kept in order, and `rebasedConfig` replays them on a re-evaluated
  scenario config, keeps the session's `run.nEvents`/`run.seed` and re-enables `lab`;
  `adoptConfig` commits it. `labKernelSignature` (config minus run count/seed and `lab`) lives
  here so the Geant4 runner and the CLI share it; `GeantLabRunner::accepts` compares it before a
  swap. Without a scenario, `reload`/`params` fail with a message naming `trech lab <experiment.js>`.
- **Tests:** [`tests/test_lab_session.cpp`](../../../tests/test_lab_session.cpp).

#### [`src/core/Provenance.cpp`](../../../src/core/Provenance.cpp) · [`Provenance.hpp`](../../../include/trech/core/Provenance.hpp)

Writes `trech_provenance.jsonl` (config JSON/hash, seed, Geant4/runtime metadata, determinism
mode, stratify model hash, hook/patch/emit/predict counters incl. `hook_predict_out_of_domain_count` (and `hook_non_finite_step_count`, written only when non-zero),
event moment summaries and optional registry/separate-loader snapshots). `src/core/Sha256.cpp`
hashes exact loaded model bytes; config/file legacy hashes remain FNV-1a-64.
Strict multi-worker `run_start` and `run_end` records include `score_reduction` with the
reduction algorithm identity. It is output metadata and does not enter the config hash.

- **Tests:** [`tests/test_provenance_writer.cpp`](../../../tests/test_provenance_writer.cpp).

#### [`src/core/Trace.cpp`](../../../src/core/Trace.cpp) · [`Trace.hpp`](../../../include/trech/core/Trace.hpp)

The observation-only engine trace (2026-11-22): a process-wide, mutex-guarded verbose log
(`trech_trace.jsonl`, schema `trech_trace_v1`) plus run attribution counters. User guide:
[`docs/engine/engine_trace.md`](../../../docs/engine/engine_trace.md).

- **Key symbols:** `trace::Level` (`Off`/`Summary`/`Info`/`Debug`/`Trace`), `trace::Options`
  (level, category filter, path, stderr copy, per-category cap 20000, digest bound 2 KB),
  `parseSpec("<level>[:<cat>,...]")`, `optionsFromEnvironment` (`TRECH_TRACE`,
  `TRECH_TRACE_FILE`, `TRECH_TRACE_STDERR`), `configure`, `active`/`at`/`enabled` (one relaxed
  atomic load when off), `Scope` (thread-local hook/event/step stamp), `record`, the counters
  `countCall`/`countHook`/`countAuthored`/`countModel`, `digest`, `summary` (with a
  plain-language `verdict`) and `finish` (summary record + stderr table; idempotent).
  `record(..., severity)` stamps `warn`/`error` and sends such a record to stderr when its level
  or category is not recorded; `countScript` (summary `counters`); `spanBegin`/`spanEnd` (debug
  record with `duration_ms`). The file is flushed per record for live readers (Studio).
  `configureTraceFromOptions` in [`RunOptions.cpp`](../../../src/core/RunOptions.cpp) resolves CLI
  over environment and defaults the file to `<output>/trech_trace.jsonl`; `main` configures it for
  `run`/`lab` only and a scope guard calls `finish` however the command ends.
- **Contract:** never part of `TrechConfig`, the config JSON or the hash; never
  changes a ctx result, RNG stream or emit. Provenance carries only a conditional `run_end`
  `trace` reference (`trech_trace_ref_v1` from `batchSummary(runId)`, called by
  `TrechRunAction::EndOfRunAction` on the master): level, categories, path, batch index, seq,
  summary hash, totals, verdict. Absent when off, so untraced records keep their bytes. Tallies
  are kept twice (session and since-last-batch); `summary()` is the session.
- **Authored-law ledger:** every residual authored law reports itself at runtime
  (`TRECH_TRACE.authored("<scenario>.<function>")` or a solver library's `<library>.<step>`), and
  `tools/validation/js_law_audit.json` lists the names per scenario in `authored_laws`.
  `tools/validation/trech_validation/authored_ledger.py` checks a traced run's summary against it
  (CTest `trech_authored_ledger`). Add the report and the ledger name in the same change as any new
  or moved residual law; retire both when the law becomes an engine operator. A law that acts late
  takes `ledger_events`, and `ledger_params` to make it act sooner: keep each entry within about
  15 s in Release, because Debug is ten times slower and the test has 600 s (the vessel's 360 default
  events took 439 s there until 2026-12-23).
- **Failure provenance:** `trech run` (`apps/trech-cli/main.cpp`, `RunFailureContext`) tracks the
  stage (`evaluate`, `config`, `on_init`, `prepare`, `geant4`). When the command throws and
  `provenanceRecordsWritten()` (a process counter in `Provenance.cpp`) is still 0, it appends one
  reduced `run_failed` record: `failure` (`trech_run_failure_v1`: stage, error, entry-script
  FNV-1a/SHA-256), the config once evaluated (canonical once parsed), the linked Geant4 version
  (`geant4LibraryVersion()`), and seed/mode/hook fields only once the config parsed. When traced
  it calls `batchSummary(-1)` and stores the reference as `trace`. `run_start`/`run_end` and
  `geometry_refused` runs never get one. `trech lab` (`runLabSession`) writes the same record
  (2026-12-01) when setup or its first batch fails before any record: `LabScriptHost::prepare`
  keeps a `LabScriptAttempt` (stage, config, failed generation's source identity) when it throws,
  and the record adds `failure.command: "lab"` and `lab_script` (`failureRecord` serializes it), or
  `failure.config_file` for a `--config` lab. Later batch failures add none. A `trech run`
  record adds `scenario_sources`, the sources read before the failure (2026-12-16).
- **Tallies and children:** `tally(section, key, n)` (session and batch; summary `tallies`; the
  verdict adds a Geant4 sentence when `geant4.events` exists and a Torch one for
  `torch.forwards_by_model`/`torch.train_steps_by_learner`; stderr prints the top six per
  section). `childEnvironment(path)` gives a child process the same level and categories in
  its own file; `importRecords(path, origin)` copies its records (new `seq`, `data.origin`,
  this trace's filter and caps) and folds a child `summary`'s tallies and counters, recording it
  as `<origin> worker summary`. Used by `ArchitectureGenerator::runPythonModule`; `trech arch`
  accepts `--trace`.
- **Roles:** `setRole`/`role`/`isRole` keep a thread-local purpose role (`validation`,
  `reference`, `teacher`, `forced`; `configure` clears it). Records written under a role carry
  `role`; `countCall`/`countAuthored` tally into `Tallies::roles` instead of the scenario's
  `calls`/`authored`, and the summary adds `roles`, `totals.role_calls` and
  `totals.role_authored_reports` (only when a role ran) and a verdict sentence. When off, `dispatchHook` installs the plain ctx
  functions (no wrapper). `test_engine_trace` asserts byte-identical config and emits traced vs
  untraced.
- **Instrumented sites:** the JS host (attribution wrapper on each inference entry point, hook
  records, model load/miss, `ctx.log`/`ctx.authored`/`TRECH_LOG`; see the
  [runtime handbook](../runtime/AGENTS.md)), `MethodArbiter::step` (debug step, info leader
  change; `stepUntraced` holds the arbitration) and the CLI run start/error.
- **Common mistakes:** gating an instrumented site on `enabled()` but building its JSON payload
  before the check (cost when off); adding a trace knob to the config (hash churn, and the trace
  must stay out of the decision path).
- **Tests:** [`tests/test_engine_trace.cpp`](../../../tests/test_engine_trace.cpp).

#### [`src/core/TriangleMesh.cpp`](../../../src/core/TriangleMesh.cpp) · [`TriangleMesh.hpp`](../../../include/trech/core/TriangleMesh.hpp)

Closed triangle-mesh geometry (2026-12-01): enclosed volume (divergence theorem), surface area
and their vertex gradients, in Cartesian (3 n coordinates) or radial (one radius per vertex along
fixed unit directions) form. The constructor refuses a mesh unless each directed edge has exactly
one reverse (closed, manifold, consistently oriented) and every vertex is used. Physics-agnostic
numerical machinery, bound to JS as `TRECH_MESH_CREATE` / `TRECH_MESH_GEOMETRY` in
[`JsRuntime.cpp`](../../../src/js/JsRuntime.cpp) (meshes live in `JsRuntimeState::meshes`; the id is
the index). The source is compiled with `-ffp-contract=off` and takes face norms from
`trech_dmath_hypot(trech_dmath_hypot(x, y), z)`, QuickJS's `Math.hypot` order. A JS face loop moved
onto it therefore keeps its bits; `trech_core` links `trech_dmath` for this. Tests:
[`tests/test_triangle_mesh.cpp`](../../../tests/test_triangle_mesh.cpp). First user: the osmotic
membrane ([hook docs](../../../docs/engine/scenario_hooks.md#closed-triangle-mesh-geometry)).

### Entry point & build

#### [`apps/trech-cli/main.cpp`](../../../apps/trech-cli/main.cpp)

The `trech` executable. `main` parses options, then dispatches: `Lab` → `runLabSession` (JSONL
loop, `GeantLabRunner`; with a scenario, a `LabScriptHost` whose stable runtime is the
`hookRuntime` of every batch); `Inspect` → prints `{config, parameters}` JSON; `Run` → eval JS,
`onInit` hook, `applyRunOverrides`, `runGeant4`. Geant4-free builds parse config and exit OK.

- **Config-hash churn.** Symptom: unrelated scenarios' config hashes change after adding a field.
  Cause: unconditional serialization. Fix: serialize only when non-default + extend
  `test_config_roundtrip.cpp`.

## Interface ownership map

- **CLI:** `trech run <exp.js> [--macro --ui --output/-o --seed --events --param --viz
  --viz-all --viz-max-trajectories --strict-config]`,
  `trech inspect <exp.js> [--param n=<json> --strict-config]`, `trech lab [<exp.js> --param n=<json> | --config]
  [--commands --output --seed --events --strict-config]`; `run`/`lab` also take the observation-only
  `--trace <level>[:<cats>] --trace-file <path> --trace-stderr` → [`apps/trech-cli/main.cpp`](../../../apps/trech-cli/main.cpp) + `parseRunOptions`/`runUsage`
  in [`src/core/RunOptions.cpp`](../../../src/core/RunOptions.cpp).
- **Hook `ctx` surface:** `config`/`runtime`/`event`/`step`/`state`/`rng`/`emit`/`predict`/
  `cascade`/`evolve`/`materials`/`optics`/`log`/`authored` (trace reports; `TRECH_LOG` global) → [`src/js/JsRuntime.cpp`](../../../src/js/JsRuntime.cpp).
  Authoring globals `TRECH_CONFIG`/`TRECH_HOOKS`/
  `TRECH_VALUE`/`TRECH_PARAMETER`/`TRECH_PARAMETERS`/`TRECH_FLOW`/`TRECH_INCLUDE`
  (`TRECH_FLOW` validation presets `run`/`beam`/`materials`/`geometry`/`models`/`hooks`/
  `determinism`/`environment` are read-only: `check`/`validate`/`TRECH_FLOW.check`/`definePreset`; built-ins
  cannot be redefined. `geometry` mirrors DetectorConstruction's nested `shape`/`placement` reads;
  `hooks` flags names RunAction never dispatches, non-integer guardrails and registrations without
  a `TRECH_HOOKS` function; `determinism` flags modes the engine would coerce to strict; `environment` flags a key set to
  different values in more than one of the `environment`→`medium`→`detector` aliases, which
  `configFromJsonString` merges in that order);
  bundle companion registries `TRECH_VIEWS`/`TRECH_CHECKS`/`TRECH_VALIDATIONS`.
- **Config collections** (single-or-array, plural names): `beams`/`materials`/`geometry.volumes`/
  `hooks.registered`/`models`/`optics.spectrum`/`analytic.checks`/`nuclear.cycles` →
  [`src/core/Config.cpp`](../../../src/core/Config.cpp).
- **Lab protocol:** `patch`/`simulate`/`snapshot`/`help`/`quit`, plus `reload`/`params` in a
  scenario-backed session → [`src/core/LabSession.cpp`](../../../src/core/LabSession.cpp); script
  evaluation → [`src/js/LabScriptHost.cpp`](../../../src/js/LabScriptHost.cpp).
- **Output files** (schemas in [`docs/engine/output_schema.md`](../../../docs/engine/output_schema.md)):
  `trech_scores.jsonl`/`trech_provenance.jsonl` (core writers), `trech_event_scores.jsonl`
  (stratifier), `trech_hook_emits.jsonl` (hook emits), `trech_viz_scene.json` +
  `trech_viz_trajectories.jsonl` (`VizRecorder`, gated on `viz.enable`), `trech_trace.jsonl`
  (`trace`, only with `--trace`/`TRECH_TRACE`).
