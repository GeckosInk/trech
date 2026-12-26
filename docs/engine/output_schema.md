# Output Schema

[Documentation home](../README.md) · [Engine index](README.md) · [Read your first run](../first_run.md) · [Runtime data flow](../architecture/runtime.md)

TRECH writes JSONL (one JSON object per line). The current schema is small and stable,
so this file documents the exact fields emitted by the runtime.

The independent `trech-atomic` / `tools/atomic/run.cjs` research tool emits a separate JSON
report with schema `trech.atomic_research.v1`, `provenance`, and `results`. Its field/uncertainty
contract is in [atomic stability research](../research/atomic_stability.md#report-and-uncertainty-contract).
It does not write or change the simulation JSONL records documented below.

## trech lab stdout

`trech lab` accepts one command object per input line. `simulate` without `events` selects a
round count from the current session's measured seconds/round EWMA; `simulate.events` is a
one-command override and positive `lab.roundsPerTick` is the persistent config override.
Patch commands validate the merged config before applying it. In strict mode, unknown paths
reject the patch. In permissive mode, the CLI reports ignored paths on stderr.
After each completed batch the CLI writes a machine-readable object:

- `phase`: `"lab_round_plan"`.
- `adaptive`: whether the completed batch count was selected by the planner.
- `target_hz`, `target_seconds`: configured real-time target.
- `planned_rounds`: actual Geant4 event/round count used for the batch.
- `observations`: timing observations incorporated so far.
- `last_wall_seconds`, `seconds_per_round_ewma`, `achieved_hz`: measured throughput.

`snapshot` returns canonical config JSON with the same object nested at `lab.roundPlanner`.
These values report scheduling/precision; they do not change or claim learned physics.
The first observation includes full Geant4 initialization. Compatible later batches reuse the
initialized kernel, so the EWMA adapts toward steady-state cost. Event count, seed and planner
settings may change between batches; kernel-bound changes are rejected with a restart-required
error. `achieved_hz` remains the authoritative measured rate.

A scenario-backed session (`trech lab experiment.js`) also prints one object after the first
load and after every accepted `reload`, `params` or `--watch` re-evaluation; `snapshot` nests the same
object at `lab.script`:

- `phase`: `"lab_script"`.
- `generation`, `trigger`, `entry`, `sources_sha256`, `sources`, `data`, `parameter_overrides`: the
  [script identity](#lab-script-identity) recorded with every later batch.
- `parameters`: the resolved `TRECH_VALUE` declarations, in the same form as
  `trech inspect`'s `parameters`.
- `hooks_registered`: the registered hook names (fixed for the life of the kernel).
- `on_init`: what that load's `onInit` did (`dispatched`, `patch_count`, `ignored_patch_paths`,
  `emit_count`, `emit_dropped_count`, `predict_count`, `predict_out_of_domain_count`).

A refused re-evaluation prints `lab error: re-evaluation refused: <reason>` on stderr and no
`lab_script` object. A refused `--watch` re-evaluation prints
`lab error: watched edit refused, the previous script stays active: <reason>`, once per
on-disk state, and the batch still runs.

The [restart handshake](cli.md#restart-handshake-kernel-bound-edits---patches-and-per-batch-capture)
adds two objects:

- `{"phase":"lab_patch", "changed", "patches", "restart_required"}` after every `patch`
  command: whether the config changed, how many patches the session holds (those from
  `--patches` included), and whether the initialized kernel cannot run the patched config
  (always `false` before the first batch builds one). Patches applied from `--patches` print
  only `Applied N patch(es) from <file>.`
- `{"phase":"lab_restart_required", "trigger", "changes"}` before a re-evaluation refusal
  caused by kernel-bound state: `trigger` as in `lab_script`, `changes` the `params` values of
  that command (`{}` for `reload` and `--watch`).

### Lab script identity

`lab_script` (object) appears on `run_start` and `run_end` provenance records and in
`trech_scores.jsonl` only for batches of a scenario-backed lab, and on a lab's `run_failed`
record (the generation that failed, which may lack `trigger`). Other runs omit the key, so their
records are unchanged. It names the JavaScript that drove the batch, because hook code is not
part of `config_json`: two batches can share a `config_hash` and still run different hooks.

- `generation` (number): 1 for the first load, plus one for each accepted re-evaluation.
- `trigger` (string): what made this generation: `start` (session start), `params`, `reload`,
  or `watch` (a `--watch` edit picked up before a batch).
- `entry` (string): the scenario path as given on the command line.
- `sources` (array): every evaluated JavaScript file in load order, as `{path, sha256}`; `path`
  is relative to the entry file's directory. Each `sha256` is of the bytes the evaluation
  actually read, so an edit saved after the scenario was read is not credited to it.
- `data` (array, only when the scenario read any): the `TRECH_READ_JSON` files in read order,
  as `{path, sha256}`, recorded the same way.
- `sources_sha256` (string): SHA-256 over the `(path, sha256)` pairs of `sources`, then of
  `data`, so equal values mean the same code and data on any machine.
- `parameter_overrides` (object): the `TRECH_VALUE` overrides in effect, from `--param` and
  `params` commands. Values not listed use their declared default.
- `js_engine` (string, only when the lab runs on an engine other than QuickJS, e.g.
  `trech lab … --js-engine v8`): the engine and version that evaluated this generation, such as
  `"v8 15.9.128.11"`.

Example: `{"entry":"examples/lab/live_hook_tuning.js","generation":2,"trigger":"params","parameter_overrides":{"edep_threshold_mev":0.1},"sources":[{"path":"live_hook_tuning.js","sha256":"…"}],"sources_sha256":"…"}`.

### Scenario sources of a run

`scenario_sources` (object, 2026-12-16) appears on the `run_start`, `run_end` and `run_failed`
records of a `trech run` of a JavaScript scenario. It is the same identity as `lab_script`
without the lab fields: `entry`, `sources`, `data` (only when the scenario read any) and
`sources_sha256`. A lab records `lab_script` instead and omits this key. Why it matters: hook code
is not part of `config_json`, so a `config_hash` alone cannot tell two runs of different hook
code apart; `sources_sha256` can. `run_start` lists what the evaluation and `onInit` read;
`run_end` adds files a hook read later, and `run_failed` lists what was read before the failure.
`trech-ml harvest` reuses a finished run only while every listed file keeps its bytes
([harvests](../inference/ml_models.md#harvests-the-engine-runs-a-model-learns-from)).

Example: a scenario that includes `lib/helper.js` and reads `table.json` records
`{"entry":"/work/main.js","sources":[{"path":"main.js","sha256":"…"},{"path":"lib/helper.js","sha256":"…"}],"data":[{"path":"table.json","sha256":"…"}],"sources_sha256":"…"}`.
Editing only `lib/helper.js` changes its `sha256` and `sources_sha256`, not `config_hash`.

## trech_provenance.jsonl

Each run emits at least two records (`run_start`, `run_end`); a run that is refused or fails
before Geant4 runs writes one (`geometry_refused` or `run_failed`). Fields:

- `phase` (string): `"run_start"` or `"run_end"`, or `"geometry_refused"` for a run that
  `geometry.refuseOn` stopped after Geant4 construction (the only record of that run: `n_events`
  is 0, `requested_events` holds the requested count, run tallies and per-run/per-event hook
  counters are zero, `hooks_enabled` / `hook_unknown_registered_count` / the guardrails follow the
  same recognised-hook test as `run_start`, the `onInit` tallies (`hook_on_init_count`,
  `hook_patch_count`, `hook_emit_count`, ...) are real because `onInit` runs before construction
  (a config-only `trech lab` session runs no JavaScript, so its records count no `onInit`
  call; a scenario-backed session counts each load's `onInit` in the first batch after it),
  and `stratify_model_hash`, `precision_*`, `nuclear_*` and `time_budget_seconds` match `run_start`; it
  carries `geometry_resolution`, `geometry_overlap_check` when the check ran, and
  `geometry_refusal`; no scores file is written), or `"run_failed"` for a `trech run` that stopped
  before it wrote any other record (see [`run_failed` records](#run_failed-records)).
- `config_json` (string): full config JSON string from the JS experiment.
- `config_hash` (string): 64-bit FNV-1a hash of `config_json` in hex.
- `geant4_version` (string): version string from the active Geant4 build.
- `physics_list` (string): physics list name (e.g., `"QBBC"`, `"QBBC+Optical"`, or `"QBBC+DNA"`); a scenario may select another Geant4 reference list through the conditionally serialized config block `physics: {list, radioactiveDecayThresholdYears}` (e.g. `"QGSP_BIC_HP"` for thermal-neutron reactions).
- `rng_engine` (string): CLHEP RNG engine name.
- `cli_args` (array[string]): argv snapshot used to start the run.
- `macro_path` (string): macro file path if provided, otherwise empty.
- `output_dir` (string): output directory path.
- `n_events` (number): event count used for the run.
- `seed` (number): RNG seed used for the run.
- `determinism_mode` (string): normalized determinism mode (`"strict"` or `"predictive"`).
- `predictive_mode` (boolean): whether predictive mode was active for the run.
- `stratify_enabled` (boolean): whether stratification was enabled.
- `stratify_model_path` (string): configured model path (`stratify.modelPath`) if present.
- `stratify_model_hash` (string): bare 64-bit FNV-1a hash of the loaded stratifier snapshot,
  otherwise empty (including strict/disabled/failed loads). Older runs hashed the current path.
- `stratify_model_hash_available` (boolean): whether model hash capture succeeded.
- `precision_profile` (string, optional): the precision profile the scenario resolved for this run (`preview`/`balanced`/`high`/`convergence`, or `custom` when an explicit control overrode the profile). Written only when the scenario declares a profile, so runs without one keep their historical record shape.
- `precision_axis_count` (number, optional): how many precision axes the scenario mapped onto that profile (the axes themselves travel in `config_json` and in `trech_scores.jsonl`).
- `stratify_total_count` (number): total stratified events (run-end record).
- `stratify_predictable_count` (number): predictable events (run-end record).
- `stratify_exceptional_count` (number): exceptional events (run-end record).
- `stratify_low_confidence_count` (number): events qualifying for at least one enabled inference resim policy in `onEventEnd` (`stratify.resimOnLowConfidence`, `resimOnStarvation`, `resimOnScaleMismatch`), counted once per event even if queue writing is disabled. Distinct from the feature-based `stratify_exceptional_count`.
- `stratify_unclassified_count` (number): unclassified events (run-end record).
- `stratify_source_thresholds_count` (number): threshold-classified events (run-end record).
- `stratify_source_model_count` (number): model-classified events (run-end record).
- `stratify_source_unknown_count` (number): unknown-source events (run-end record).
- `score_reduction` (string, strict multi-worker run start/end only): `"exact_binary64_sum_v1"`.
  Additive score accumulables merge the exact sum of binary64 contributions and round to
  nearest with ties to even at readout. Identical contributions produce identical sums
  regardless of worker assignment. Serial, single-worker and predictive runs use ordinary
  floating-point addition.
- `hooks_enabled` (boolean): whether any recognized hook callback was registered.
- `hooks_math` (string, present only when `hooks_enabled`): identity of the deterministic host
  math that hook-layer `Math.*`, `**` and `ctx.rng.normal` evaluate with (currently
  `"trech-dmath-fdlibm-5.3/1"`). Hook numerics replay byte for byte only between runs with the
  same value; it changes whenever any function result changes.
- `js_engine` (string, present only when `hooks_enabled` and the hooks ran on an engine other
  than QuickJS): the JavaScript engine and its version, for example `"v8 15.9.128.11"`. QuickJS
  runs omit the key, so their records keep their historical shape. Hook results are
  engine-independent ([V8 guide](v8.md)); the field says which engine produced them.
- `hooks_registered` (array[string]): registered hook names captured from config/runtime.
- `hooks_guardrail_max_step_callbacks` (number): configured `hooks.maxStepCallbacks` guardrail.
- `hooks_guardrail_max_emits_per_callback` (number): configured `hooks.maxEmitsPerCallback` guardrail.
- `hooks_guardrail_max_emit_payload_bytes` (number): configured `hooks.maxEmitPayloadBytes` guardrail.
- `hook_on_init_count` (number): run-level count for `onInit` dispatch points (0 in a config-only
  `trech lab` session, which runs no JavaScript even when the config registers `onInit`). A
  scenario-backed lab runs `onInit` once per (re)load and reports it, with its patch, emit and
  predict tallies, only in the first batch after that load; later batches report 0.
- `hook_on_run_start_count` (number): run-level count for `onRunStart` dispatch points.
- `hook_on_event_start_count` (number): run-level count for `onEventStart` dispatch points.
- `hook_on_step_count` (number): guardrail-clamped count for `onStep` dispatch points.
- `hook_on_step_raw_count` (number): raw `onStep` dispatch count before guardrail clamp.
- `hook_on_step_dropped_count` (number): dropped `onStep` count (`raw - clamped`).
- `hook_on_event_end_count` (number): run-level count for `onEventEnd` dispatch points.
- `hook_on_run_end_count` (number): run-level count for `onRunEnd` dispatch points.
- `hooks_guardrail_max_track_callbacks`, `hook_on_track_start_count`,
  `hook_on_track_start_raw_count`, `hook_on_track_start_dropped_count`, `hook_on_track_end_count`,
  `hook_on_track_end_raw_count`, `hook_on_track_end_dropped_count` (numbers, since 2026-11-14):
  present only when `onTrackStart` or `onTrackEnd` is registered; same clamped/raw/dropped
  meaning as the `onStep` counters, against `hooks.maxTrackCallbacks`.
- `hook_unknown_registered_count` (number): number of unrecognized hook names in registration.
- `hook_patch_count` (number): number of hook override patches applied during the run (`onInit` + runtime dispatch accounting).
- `hook_patch_ignored_paths` (array[string], provenance only, only when non-empty): leaf paths of
  the `onInit` `override` that the engine could not apply, for example `run.nEvent` for an
  unknown key or `beam.direction.y` for a mistyped component. A malformed vector array is
  reported at the vector path. A literal key containing a dot uses brackets, for example
  `beam["originMm.x"]`. `trech run` warns about each path. `--strict-config` refuses the run.
- `hook_emit_count` (number): total number of `ctx.emit(...)` records emitted during the run (`onInit` + runtime dispatch accounting).
- `hook_emit_dropped_count` (number): total number of dropped `ctx.emit(...)` records due to guardrails or payload validation.
- `hook_predict_count` (number): total learned inferences run (`ctx.predict` calls + each
  `ctx.cascade` stage that ran + **N×K** for a `ctx.evolve` or `ctx.react` operator over N
  elements and K stages + **P×K** for a `ctx.interact` pair operator over P pairs and K stages);
  always 0 in strict mode. Batching never hides per-element inference.
- `hook_predict_out_of_domain_count` (number): subset of `hook_predict_count` flagged
  **out-of-domain** — the auditable low-confidence / extrapolation tally (a
  cascade contributes stages locally outside their hull or consuming a transitively out-of-domain
  prediction, a `ctx.predict` contributes 1, and
  `ctx.evolve`/`ctx.react` contribute each out-of-domain element-stage, `ctx.interact` each
  out-of-domain pair-stage).
- `hook_non_finite_step_count` (number, **present only when non-zero**): the run's total of
  `ctx.evolve` and `ctx.interact` field, element and link steps whose increment was not finite
  or whose result was NaN (the sum of every call's `nonFiniteSteps`, across `onInit` and all
  worker threads). These steps are outside the bounded-step law and are counted, not rejected
  or repaired. Omitting the key at zero keeps the provenance of unaffected runs byte-identical;
  read a missing key as 0. Example: a NaN element in one `ctx.evolve` call over a bounded field
  records `"hook_non_finite_step_count": 1`. The same key appears in the run's scores.
- `nuclear_enabled` (boolean): whether nuclear cycle analysis was enabled.
- `nuclear_cycle_count` (number): number of configured/analyzed nuclear cycles.
- `nuclear_consistent_cycle_count` (number): number of nuclear cycles that passed all consistency checks.
- `system_event_count` (number): number of event summaries aggregated at run end.
- `system_event_edep_mean_mev` (number): mean event energy deposit (MeV).
- `system_event_edep_variance_mev2` (number): variance of event energy deposit (MeV^2).
- `system_event_edep_stddev_mev` (number): standard deviation of event energy deposit (MeV).
- `system_event_edep_stderr_mev`, `system_event_edep_min_mev`, `system_event_edep_max_mev`,
  `system_event_edep_zero_fraction`, `system_event_edep_shape_defined`,
  `system_event_edep_skewness`, `system_event_edep_excess_kurtosis` (`run_end` only): copies of the
  matching `trech_scores.jsonl` shape fields (skewness/kurtosis are `null` when the shape is not
  defined). `run_start` records keep their historical shape.
- `system_event_secondaries_*` (including `_dispersion_index` and the
  `system_event_secondaries_<species>_*` split), `system_event_track_length_*`,
  `system_event_edep_species`, `system_event_track_length_species`,
  `volume_event_edep`, `volume_event_track_length`, `volume_event_secondaries` (each with its
  per-volume `histogram`) and the `system_event_*_histogram`
  objects (`run_end` only): verbatim copies of the matching `trech_scores.jsonl`
  fields (same keys, values and `null`s), so a run's per-event shape survives without its scores
  file. `run_start` records keep their historical shape.
- `geometry_resolution` (object, optional, both phases): written only when DetectorConstruction
  built something other than the declared geometry. Fields: `schema`
  (`trech_geometry_resolution_v1`), `material_fallback_count`, `parent_fallback_count`,
  `volume_skipped_count` and `issues[]` of `{kind, role, volume, requested, resolved, reason}`.
  `kind` is `material_fallback` (an unknown material name; `resolved` is the medium actually used),
  `parent_fallback` (an unknown, not-yet-built or missing `medium` parent; the volume was placed in
  the world), `volume_skipped` (`invalid_shape` or `duplicate_name`; `requested` is the shape type and `resolved` is empty) or
  `overlap` (found by the overlap check below: `reason` `overlaps_sibling` with `requested` the
  sibling, or `protrudes_parent` with `requested` the mother; `resolved` is empty and `depth_mm` is
  the deepest sampled penetration, a lower bound). `overlap_count` counts the overlaps. Each
  issue is also printed as a `TRECH geometry:` line on stderr.
- `geometry_overlap_check` (object, optional, both phases): written whenever the post-construction
  overlap check ran (`geometry.overlapCheck`, on by default). Fields: `schema`
  (`trech_geometry_overlap_check_v1`), `method` (`geant4_solid_surface_sampling`),
  `samples_per_volume`, `tolerance_mm`, `volumes_checked`, `pairs_checked` (same-mother pairs),
  `overlap_count` and `clean`. Surface points come from a private RNG, so the check never shifts the
  run's random stream; `clean` is a sampling bound, not a proof.
- `config_unknown_keys` (array[string], only when non-empty): dotted paths of config keys the
  engine's parser never read (`beam.positionMm`, `geometry.volumes[1].colour`), sorted within each
  object. They had no effect on the run; `trech run` also prints them as `TRECH config: ignoring
  unknown key` lines and `trech inspect` reports them as `config_unknown_keys`. With
  `--strict-config` the engine refuses such a config before writing any output. A config that does
  not parse at all (a wrong-typed field, or a scalar where a block or collection entry must be an
  object: `run must be an object (got number)`) is never run; permissive `trech inspect` reports the
  located message as `config_error` instead of `config_unknown_keys`.
- `geometry_refusal` (object, `geometry_refused` phase only): `schema`
  (`trech_geometry_refusal_v1`), `refuse_on` (the canonical `geometry.refuseOn` kinds) and
  `refused_count` (issues in `geometry_resolution.issues` whose kind is refused). The engine exits
  non-zero with a `TRECH error: geometry.refuseOn: refusing to run …` message listing them.
- `models_loaded` (array[string]): names of successfully loaded scenario-registry models, sorted.
- `model_artifacts` (object, optional): the model loader snapshots described below.
  Present on both provenance phases when a registry or separate loader is configured.
- `lab_script` (object, optional): the [hook script identity](#lab-script-identity) of a
  scenario-backed `trech lab` batch, or of the failed generation on a lab `run_failed` record;
  absent otherwise.
- `pubchem_inputs` (object, optional): the [PubChem cache records](#pubchem-inputs) the script
  read through `TRECH_PUBCHEM`; absent when it read none. On `run_start`, `run_end`,
  `run_failed` and `geometry_refused` records.
- `trace` (object, optional, `run_end` and `run_failed` only): written only when the [engine trace](engine_trace.md)
  is on. It is a reference to the batch's trace summary, so a provenance record says whether and
  how the run was traced: `schema` (`trech_trace_ref_v1`), `level`, `categories`, `path` (the
  trace file, empty when none), `batch` (1 for the first Geant4 run, then one per `trech lab`
  batch), `seq` (records written so far), `summary_hash` (FNV-1a 64 of the batch summary JSON),
  `totals` and `verdict` (the batch summary's). It never enters `config_json` or `config_hash`,
  and untraced records have no `trace` key.
- `formal` (object, optional, `run_end` only): written only when the run performed at least one
  law check (the same checks as the scores' `law_checks`), so other runs keep their record shape.
  Schema `trech_formal_provenance_v1`: `manifest` (`path` `formal/laws.json` and its `sha256`,
  embedded when the binary was built), `sources_sha256` (one SHA-256 over the manifest and every
  Lean module, also embedded at build time), `declarations` (the distinct Lean declarations the
  checks cite, sorted), `checks` and `failed_checks` (counts), `lean_status` and, when an audit
  report was given (`--formal-audit` or `TRECH_FORMAL_AUDIT`), `audit`: `path`, `passed`,
  `lean_version`, `toolchain`, `mathlib_revision`, `manifest_sha256`, `sources_sha256`,
  `matches_manifest` (both hashes equal this build's), `modules` and `declarations_not_proved`.
  `lean_status` is `not_checked_by_this_run` (no report), `audit_unreadable`, `audit_mismatch`
  (the report was made from other law sources), `audit_incomplete` (a cited declaration is
  missing from the report or uses a non-standard axiom) or `audited`. `audited` means the cited
  Lean theorems were proved from the sources this binary embeds. Proofs about mathematical
  reals have separate floating-point conformance checks. The `formal` object is outside
  `config_json` and `config_hash`.

Example:

```json
{"phase":"run_start","config_json":"{\"run\":{\"nEvents\":100}}","config_hash":"f74a5db5b0f602a7","geant4_version":"geant4-11-1","physics_list":"QBBC","rng_engine":"HepJamesRandom","cli_args":["trech","run","exp.js"],"macro_path":"","output_dir":".","n_events":100,"seed":424242,"determinism_mode":"strict","predictive_mode":false,"stratify_enabled":false,"stratify_model_path":"","stratify_model_hash":"","stratify_model_hash_available":false,"stratify_total_count":0,"stratify_predictable_count":0,"stratify_exceptional_count":0,"stratify_unclassified_count":0,"stratify_source_thresholds_count":0,"stratify_source_model_count":0,"stratify_source_unknown_count":0,"hooks_enabled":false,"hooks_registered":[],"hooks_guardrail_max_step_callbacks":100000,"hooks_guardrail_max_emits_per_callback":0,"hooks_guardrail_max_emit_payload_bytes":0,"hook_on_init_count":0,"hook_on_run_start_count":0,"hook_on_event_start_count":0,"hook_on_step_count":0,"hook_on_step_raw_count":0,"hook_on_step_dropped_count":0,"hook_on_event_end_count":0,"hook_on_run_end_count":0,"hook_unknown_registered_count":0,"hook_patch_count":0,"hook_emit_count":0,"hook_emit_dropped_count":0}
```

### `run_failed` records

A `trech run` that stops before Geant4 writes any provenance record appends one `run_failed`
record and exits 1. Before 2026-11-27 such a run left no provenance at all. Runs that already wrote a
record (`run_start`/`run_end`, including a hook that throws during the run, or
`geometry_refused`) never add one.

A `trech run` record carries `scenario_sources` (2026-12-16): the files its evaluation read before
it stopped ([scenario sources](#scenario-sources-of-a-run)).

`trech lab` writes it too (2026-12-01), when a session stops before any batch wrote a record:
its scenario failed to evaluate, its config did not parse, `onInit` threw, or Geant4 refused the
first batch. The lab record adds `failure.command` (`"lab"`) and `lab_script`, the identity of the
generation that failed: `entry`, `sources_sha256`, `sources` (the SHA-256 of each file its
evaluation read before it stopped), `generation` and `parameter_overrides`. A lab started from
`--config <file>` has no script, so `failure.config_file` identifies that file instead of
`failure.script`. Once a batch has written records, a later failed batch adds no `run_failed`:
those records already identify the session, and the error is printed as `lab error: ...`. A
refused `reload`, `params` or watched edit changes nothing (the previous script stays active) and
writes nothing.

The record holds only what was known when the run stopped, so it never carries zero counters
that would read as a run that dispatched nothing:

- `failure` (object): `schema` (`trech_run_failure_v1`), `stage`, `error` (the message printed
  after `TRECH error: `), `script` (the entry script: `path`, `readable`, and when readable its
  `fnv1a64`, `sha256` and `size_bytes`; imported modules are not hashed), `config_evaluated` and
  `config_parsed`. Stages, in order: `evaluate` (the scenario script threw or set no config),
  `config` (the evaluated config did not parse, or `--strict-config` refused unknown keys),
  `on_init` (the `onInit` hook threw), `prepare` (run overrides after `onInit`, for example
  `--strict-config` refusing an unapplied `onInit` patch) and `geant4` (Geant4 refused the setup
  before its first batch, for example an unknown `beam.particle`). Lab records also carry
  `command` and, for a `--config` lab, `config_file` in place of `script` (see above).
- `config_json` / `config_hash`: the canonical config once it parsed (with any `onInit`
  patches applied), the evaluated JSON when it did not, and `""` for both when evaluation failed.
- `geant4_version` (the linked library, in the `run_start` format), `cli_args`, `macro_path`,
  `output_dir`, and `n_events` (always 0).
- Only once the config parsed: `requested_events`, `seed`, `determinism_mode`,
  `predictive_mode`, `hooks_registered`, `hook_on_init_count` (1 when `onInit` completed),
  `models_loaded`, `model_artifacts` and `config_unknown_keys` (when non-empty).
- `pubchem_inputs` whenever the script had read a PubChem record before failing.
- `trace` when the engine trace is on: the reference to the batch summary the failure closed.

Example: `trech run broken.js --output out` on a script whose first line throws prints
`TRECH error: Error: boom ...` and writes
`{"phase":"run_failed","failure":{"stage":"evaluate","config_evaluated":false,...},"config_json":"",...}`
to `out/trech_provenance.jsonl`. `tests/test_run_failure_provenance.py` (CTest
`trech_run_failure_provenance`) checks every stage for `trech run` and `trech lab`, the cases that
must not write one, and an output directory that already holds an earlier run's records (the
failure is appended after them).

### PubChem inputs

`TRECH_PUBCHEM(name)` returns a compound record from the local PubChem cache
(`TRECH_PUBCHEM_CACHE_DIR`, then `data/pubchem`). Since 2026-12-01 every provenance record of a
script that read one names exactly which bytes it used:

```json
"pubchem_inputs": {
  "schema": "trech_pubchem_input_snapshot_v1",
  "records": {"water": {"file": "water.json", "bytes": 689, "sha256": "ddb97e96..."}},
  "snapshot_sha256": "..."
}
```

`records` is keyed by the name passed to `TRECH_PUBCHEM` (first read wins), and
`snapshot_sha256` is the SHA-256 of `records` written as compact JSON with sorted keys. That is
the shape and digest of the validation suite's `pubchem_input_snapshot.json`, so a run's digest
equals the suite snapshot's digest for the same records. Each record lists what the script had
read by then: `run_start` holds the reads made while the config was evaluated, `run_end` adds
the reads made in hooks, and `run_failed` holds the reads made before the failure. Check a run
against a pinned snapshot with
`python -m trech_validation.pubchem_inputs --snapshot pins.json --run <output dir>`. That command
exits 3 if the run read a record the snapshot does not pin, or one whose bytes differ. The
validation report runs the same check on every run directory of a suite with a recorded
snapshot and lists the result under `pubchem_runs`.
`tests/test_pubchem_provenance.py` (CTest `trech_pubchem_provenance`) covers each case. As
with the suite snapshot, the hashes prove which bytes were read, not that PubChem published them.

### Scenario model artifact manifest

`model_artifacts` has `schema: "trech_model_artifacts_v1"` and `models: [...]`, sorted by
registry name. It snapshots **all** scenario-declared registry models, including ordinary
point/cascade models, operators, and failed loads. GeantRunner captures the registry before
constructing run actions; the same snapshot enters `run_start`, `run_end` and run-end scores.
An optional `loaders` array also records the separate optics/stratifier loaders. Neither registry
nor configured separate loaders means no field. Config JSON and its FNV-1a-64 hash are unchanged.

Each `models` entry carries the same fields as `ctx.operatorCatalog()`:

- `name`, authored `path`, `scale`, `operator_role`, `element_kind`, `required_context_keys`.
- `loaded` (boolean), `load_note` (loader diagnostic), `model_id` (loader format ID, empty on failure).
- `content_id`: `fnv1a64:<16 lowercase hex digits>`, or null on failed load.
- `sha256`: SHA-256 as 64 lowercase hex digits, or null on failed load.
- `size_bytes`: exact artifact byte count, or null on failed load.
- Named `inputs`/`outputs` (empty on failure), `feature_units` (complete maps or null),
  `domain_measured`, `trained_scale_bands`, `holdout` (`{r2_min,samples}` or null),
  `output_accuracy` (available per-output `r2`/`mae`/`rmse` and, when the model carries a
  `prediction_interval`, `interval_half_width`/`interval_coverage`, plus
  `interval_normalized{scale, offset, quantile}` when it carries a normalized interval; unknown
  metrics absent).
- `io_sidecar_sha256`: present only for a TorchScript `.pt` loaded with its named-IO sidecar
  (`<model>.pt.io.json`, schema `trech_torchscript_io_v1`); SHA-256 of the sidecar bytes. The
  module's own bytes stay in `sha256`. The sidecar may also carry `input_mean`, `input_std`
  and `input_domain` for coverage and starvation diagnostics, plus optional `routing_domain`.
  The module owns its numerical preprocessing.

Both identities hash the **same byte snapshot consumed by the loader**, including whitespace,
once on successful load. Reading metadata never reopens paths, performs inference or draws RNG.
Replacing/deleting a file cannot relabel already-loaded weights; an explicit reload observes the
new bytes. Failed reloads clear identities and size. Entries describe availability, not whether
inference ran, compatible runtime inputs, authenticity or physical validation. Carried metrics
remain model declarations. Older output can lack the manifest and
must not receive reconstructed identities from current files. Optional Torch snapshot loading is
exercised by `test_torch_backends` with real synthetic modules, including replacement and failed
reloads. Raw TorchScript registry modules still have no named IO/unit metadata; this does not
establish transferable physical validity or named hook/operator compatibility.

`loaders`, when present, is sorted by `loader` and has entries independent of registry model
names. Each entry records `loader` (`"optics"` or `"stratifier"`), configured `path`, `loaded`,
`load_note`, `content_id`, `sha256`, `size_bytes`, and `status`:

- `loaded`: successfully loaded from the identified snapshot.
- `failed`: an attempted load failed; the diagnostic is retained.
- `disabled_strict`: strict mode prevented opening/inference, even if the file exists.
- `disabled`: the associated optics derivation or stratification is disabled; no file is opened.

`path` is always the path as declared, so the config hash does not depend on where a run
started. **Where the file is read from** (all three dependency kinds): a relative path is
read from the working directory, and when no file exists there, from the experiment's own
directory. Registry `models[].path` always followed that rule; since 2026-11-22 the optics
and stratifier loaders follow it too (`trech::resolveArtifactPath`). Before that, they read
only from the working directory, so `optics.derive.surrogateModelPath:
"draft_deps/ridge.json"` failed unless `trech run` started beside the scenario. Studio's
scene export relies on the rule to ship model copies in a `<name>_deps/` folder beside the
exported scenario.

Only `loaded` entries have non-null identities/size. Absence of `loaders` in older manifests
means separate-loader identities were not recorded. The same completed manifest enters both
provenance phases and scores. Optics loads once before action setup and uses that instance for
post-initialization material derivation; strict mode retains the independent extractor without a
surrogate override. Stratifier workers instantiate isolated classifiers from the same immutable
captured bytes, including after source replacement/deletion. A failed snapshot never retries a
restored path. Persistent lab batches retain the initialized kernel's snapshots. The legacy
`stratify_model_hash` now uses this loaded snapshot rather than reopening a path at run boundaries.
Separate loaders are not process/operator-catalog entries and cannot be pinned by process bindings.

## trech_scores.jsonl

Each run emits a single `run_end` record with run-level scoring summaries.

- `phase` (string): `"run_end"`.
- `total_edep_mev` (number): total energy deposit (MeV).
- `volume_edep_mev` (object): per-volume energy deposit map keyed by volume name (MeV, only present when at least one volume has `scoreEdep` enabled).
- `optics_enabled` (boolean): whether optical physics was enabled.
- `optical_photon_tracks` (number): number of optical photon tracks created.
- `optical_photon_steps` (number): number of optical photon steps recorded.
- `optical_photon_track_length_mm` (number): total optical photon track length (mm).
- `n_events` (number): event count used for the run.
- `seed` (number): RNG seed used for the run.
- `physics_list` (string): physics list name used for the run (e.g., `"QBBC+DNA+Chem"`).
- `determinism_mode` (string): normalized determinism mode (`"strict"` or `"predictive"`).
- `predictive_mode` (boolean): whether predictive mode was active for the run.
- `hooks_enabled` (boolean): whether any recognized hook callback was registered.
- `hooks_registered` (array[string]): registered hook names captured from config/runtime.
- `hooks_guardrail_max_step_callbacks` (number): configured `hooks.maxStepCallbacks` guardrail.
- `hooks_guardrail_max_emits_per_callback` (number): configured `hooks.maxEmitsPerCallback` guardrail.
- `hooks_guardrail_max_emit_payload_bytes` (number): configured `hooks.maxEmitPayloadBytes` guardrail.
- `hook_on_init_count` (number): run-level count for `onInit` dispatch points.
- `hook_on_run_start_count` (number): run-level count for `onRunStart` dispatch points.
- `hook_on_event_start_count` (number): run-level count for `onEventStart` dispatch points.
- `hook_on_step_count` (number): guardrail-clamped count for `onStep` dispatch points.
- `hook_on_step_raw_count` (number): raw `onStep` dispatch count before guardrail clamp.
- `hook_on_step_dropped_count` (number): dropped `onStep` count (`raw - clamped`).
- `hook_on_event_end_count` (number): run-level count for `onEventEnd` dispatch points.
- `hook_on_run_end_count` (number): run-level count for `onRunEnd` dispatch points.
- `hooks_guardrail_max_track_callbacks`, `hook_on_track_start_count`,
  `hook_on_track_start_raw_count`, `hook_on_track_start_dropped_count`, `hook_on_track_end_count`,
  `hook_on_track_end_raw_count`, `hook_on_track_end_dropped_count` (numbers, since 2026-11-14):
  present only when `onTrackStart` or `onTrackEnd` is registered; same clamped/raw/dropped
  meaning as the `onStep` counters, against `hooks.maxTrackCallbacks`.
- `hook_unknown_registered_count` (number): number of unrecognized hook names in registration.
- `hook_patch_count` (number): number of hook override patches applied during the run (`onInit` + runtime dispatch accounting).
- `hook_emit_count` (number): total number of `ctx.emit(...)` records emitted during the run (`onInit` + runtime dispatch accounting).
- `hook_emit_dropped_count` (number): total number of dropped `ctx.emit(...)` records due to guardrails or payload validation.
- `hook_predict_count` (number): total learned inferences run (`ctx.predict` calls + each
  `ctx.cascade` stage that ran + **N×K** for a `ctx.evolve` or `ctx.react` operator over N
  elements and K stages + **P×K** for a `ctx.interact` pair operator over P pairs and K stages);
  always 0 in strict mode. Batching never hides per-element inference.
- `hook_predict_out_of_domain_count` (number): subset of `hook_predict_count` flagged
  **out-of-domain** — the auditable low-confidence / extrapolation tally (a
  cascade contributes stages locally outside their hull or consuming a transitively out-of-domain
  prediction, a `ctx.predict` contributes 1, and
  `ctx.evolve`/`ctx.react` contribute each out-of-domain element-stage, `ctx.interact` each
  out-of-domain pair-stage).
- `hook_non_finite_step_count` (number, **present only when non-zero**): the run's total of
  `ctx.evolve` and `ctx.interact` field, element and link steps whose increment was not finite
  or whose result was NaN (the sum of every call's `nonFiniteSteps`, across `onInit` and all
  worker threads). These steps are outside the bounded-step law and are counted, not rejected
  or repaired. Omitting the key at zero keeps the provenance of unaffected runs byte-identical;
  read a missing key as 0. Example: a NaN element in one `ctx.evolve` call over a bounded field
  records `"hook_non_finite_step_count": 1`. The same key appears in the run's scores.
- `nuclear_enabled` (boolean): whether nuclear cycle analysis was enabled.
- `nuclear_cycle_count` (number): number of configured/analyzed nuclear cycles.
- `nuclear_consistent_cycle_count` (number): number of nuclear cycles that passed all consistency checks.
- `nuclear_cycles` (array[object]): per-cycle details including source/target isotope hints, macro phase/density deltas, forward/backward reaction Q-values, and charge/baryon conservation checks.
- `models_loaded` (array[string]): successfully loaded scenario-registry model names, sorted.
- `model_artifacts` (object, optional): the same [model loader snapshots](#scenario-model-artifact-manifest)
  recorded in provenance; omitted when neither registry nor separate loader is configured.
- `lab_script` (object, optional): the [hook script identity](#lab-script-identity) of a
  scenario-backed `trech lab` batch; absent otherwise.
- `pubchem_inputs` (object, optional): the [PubChem cache records](#pubchem-inputs) read so far;
  absent when none.
- `step_energy_balance` (object, `run_end` only, optional): written only when
  `analytic.stepEnergyBalance` is true (the [every-step balance](formal_laws.md)). `schema`
  (`trech_step_energy_balance_v1`), `tolerance` (the strict relative tolerance, `1e-12`),
  `samples`, `violations` and `unaccounted` (steps not graded) over the run, and `by_process`:
  per defining process `class` (`strict` or `hadronic`, graded at Geant4's model levels),
  `samples`, `violations`, `max_relative_residual`, `max_abs_residual_mev`,
  `max_abs_rest_mass_released_mev` (largest `|Q|`), `stopped_in_medium` (steps graded with the
  stopped particle counted at rest, when any) and `unaccounted` (reason → steps:
  `removed_with_kinetic_energy`, `lepton_number`, `baryon_or_charge`,
  `unknown_target_nucleus`, `unknown_residual_nucleus`, `not_finite`).
- `law_checks` (array[object], `run_end` only, optional): the [law checks](formal_laws.md#law-checks-in-run-outputs)
  performed since the previous run end, absent when there were none. They come from the engine
  (`origin: "engine"`, e.g. each built lattice's hypothesis checks, `energy.step_balance_all` and
  `energy.step_balance_hadronic` in a run with `analytic.stepEnergyBalance` (see
  `step_energy_balance` below and [every-step balance](formal_laws.md)), or `energy.step_balance` and
  `compton.momentum_balance` in a run with a `compton_energy_transfer` analytic check, whose
  `max_abs_error` and `tolerance` are relative to the step's largest energy or momentum term;
  the momentum `tolerance` is the largest per-scatter rounding bound used, or
  `attenuation.memoryless` in a run with a `beer_lambert` analytic check) and from validation
  companions (`origin: "validation"`, through `TRECH_FORMAL_LAWS.record`). An agreement check's
  `tolerance` is its absolute bound; `relative_tolerance` (number, optional) is its relative bound,
  written only when nonzero. Checks with the same
  `origin`, `law` and `lean_declaration` are merged into one record: `count` (how many were
  merged), `samples` and `violations` (summed), `max_abs_error` and `tolerance` (largest),
  `passed` (all passed), `detail` (the alphabetically first detail of a failing check, else of a
  passing one), plus `kind` and `lean_status` (`not_checked_by_this_check`). Records are sorted
  by origin, law and declaration, so the array does not depend on thread order. Checks run during
  configuration and `onInit` are reported by the first run end. A `trech lab` session reports each
  check in the batch whose run performed it (a lattice built once appears only in that batch).
- `system_enabled` (boolean): whether system-level aggregation is enabled.
- `system_mode` (string): system aggregation mode label (config).
- `system_frame` (string): system frame label (config, point-agnostic by default).
- `system_ensemble` (string): free-form system/ensemble label (config).
- `system_volume_mm3` (number): reference volume used for system densities (mm^3).
- `system_volume_source` (string): `"config"`, `"medium_box"`, `"world"`, `"disabled"`, or `"unknown"`.
- `system_edep_mev_per_mm3` (number): total energy deposit density (MeV/mm^3).
- `system_optical_track_length_mm_per_mm3` (number): optical photon track length density (mm/mm^3).
- `system_optical_tracks_per_mm3` (number): optical photon track density (tracks/mm^3).
- `system_optical_steps_per_mm3` (number): optical photon step density (steps/mm^3).
- `system_event_count` (number): number of events included in run-level moment summaries.
- `system_event_edep_mean_mev` (number): mean event energy deposit (MeV).
- `system_event_edep_variance_mev2` (number): variance of event energy deposit (MeV^2).
- `system_event_edep_stddev_mev` (number): standard deviation of event energy deposit (MeV).
- `system_event_edep_stderr_mev` (number): standard error of the mean event deposit,
  `sqrt(variance / (n - 1))` (0 for fewer than two events).
- `system_event_edep_min_mev` / `system_event_edep_max_mev` (number): smallest / largest single-event
  deposit (MeV); both 0 when no event was summarised. Merged across workers with Geant4's
  minimum/maximum accumulable modes.
- `system_event_edep_zero_fraction` (number): fraction of events that deposited exactly zero energy
  (for a photon beam this includes every uncollided primary).
- `system_event_edep_shape_defined` (boolean): whether skewness/kurtosis below are meaningful. False
  for fewer than three events, a constant deposit, or variance below `1e-10 · mean²` (where
  central moments recovered from raw power sums are dominated by rounding).
- `system_event_edep_skewness` / `system_event_edep_excess_kurtosis` (number or null): population
  skewness `μ3/μ2^1.5` and excess kurtosis `μ4/μ2² − 3` of the event deposit; `null` when the shape
  is not defined. Descriptive statistics of the sampled Geant4 events, never a physics law.
- `system_event_secondaries_{mean,stddev,stderr,min,max,zero_fraction,shape_defined,skewness,excess_kurtosis}`
  (number/boolean/null): the same shape summary for the per-event **secondary multiplicity** — every
  track that took a step in the event minus the event's primaries (optical photons included when
  optics is enabled). `min`/`max` are `null` when no event was summarised; skewness/kurtosis are
  `null` when the shape is not defined.
- `system_event_secondaries_dispersion_index` (number or null): `variance / mean` of the secondary
  multiplicity (1 for a Poisson count, > 1 clustered, < 1 more regular); `null` when the mean is 0.
- `system_event_secondaries_<species>_{mean,stddev,stderr,max,zero_fraction,dispersion_index}`
  (number/null), `<species>` ∈ `gamma`, `electron`, `positron`, `optical_photon`, `neutron`,
  `proton`, `alpha`, `ion`, `other`: the same events' secondaries split by Geant4 particle
  (optical photons by particle name, the rest by PDG code; `ion` is every other nucleus,
  PDG ≥ 10⁹: deuteron, triton, ³He and heavier residues; mesons, muons, neutrinos, antinuclei and
  geantinos fall in `other`). `proton`, `alpha` and `ion` exist since 2026-11-14; before, they
  were part of `other`. Each secondary — a track with a non-zero
  parent ID at its first step, counted whether or not optics is enabled — lands in exactly one
  class, so the species means sum to `system_event_secondaries_mean` whenever every primary steps.
  `max` is `null` when no event was summarised; `dispersion_index` is `null` at zero mean. Since
  2026-12-03 each species also has `_min`, `_shape_defined`, `_skewness` and `_excess_kurtosis`,
  with the same meaning as the total's (skewness/kurtosis `null` when the shape is undefined, e.g.
  a class never produced). In the 100 keV Beer–Lambert run, `electron` has min 0, skewness 1.50
  and excess kurtosis 3.26; `gamma` has `shape_defined: false`. Also copied into `run_end`
  provenance; reporting bins of what Geant4 produced, never a physics model.
- `system_event_edep_species`, `system_event_track_length_species` (objects, since 2026-11-14):
  the whole event's deposit and summed step length split by the class of the particle taking each
  step (primaries included; same nine classes), each class
  `{mean_mev|mean_mm, stddev_…, stderr_…, min_…, max_…, zero_fraction, shape_defined, skewness,
  excess_kurtosis}` (the last four since 2026-12-03). The class means sum to
  `system_event_edep_mean_mev` / `system_event_track_length_mean_mm`. A class that is not the
  primaries' steps in exactly the events that created one of it, so its step-length zero fraction
  equals `system_event_secondaries_<species>_zero_fraction`. Also copied into `run_end` provenance.
- `system_event_track_length_{mean,stddev,stderr,min,max}_mm`, `system_event_track_length_zero_fraction`,
  `system_event_track_length_{shape_defined,skewness,excess_kurtosis}`: the shape summary of the
  per-event summed step length of all tracks (mm). Like the deposit shape these are descriptive
  statistics of the sampled events (also copied into `run_end` provenance).
- `volume_event_edep` (object, only present when at least one volume has `scoreEdep` enabled):
  per-volume event-deposit shape keyed by volume name, each
  `{mean_mev, stddev_mev, stderr_mev, min_mev, max_mev, zero_fraction, shape_defined, skewness,
  excess_kurtosis}` over the same events as `system_event_count`. A step's deposit counts in the
  volume whose touchable holds the pre-step point (the deepest placed volume), so a daughter's
  deposit is not in its parent's entry and `mean_mev · system_event_count` equals that volume's
  `volume_edep_mev` up to rounding. `min_mev`/`max_mev` are `null` when no event was summarised;
  skewness/kurtosis are `null` when the shape is not defined (a never-hit volume has
  `zero_fraction` 1 and `shape_defined:false`). Descriptive statistics of the sampled events.
  Each entry also carries `histogram`: that volume's per-event deposit on the fixed log10 grid,
  same object as `system_event_edep_histogram` (`low_mev`, `edges_mev`, …; a never-hit volume has
  `zero_count = system_event_count` and empty `edges_mev`/`counts`). Worker-count independent.
  Since 2026-11-14 each entry also carries `species`: the same per-event deposit split by the
  class of the particle taking the step (primaries included; the nine classes of
  `SecondarySpecies.hpp` above), each `{mean_mev, stddev_mev, stderr_mev, min_mev, max_mev,
  zero_fraction, shape_defined, skewness, excess_kurtosis}` (min and shape since 2026-12-03); the class
  means sum to `mean_mev`. A reporting split of what Geant4 deposited, not a physics model.
- `volume_event_track_length` (object, same presence and keys as `volume_event_edep`): per event,
  the summed length of the Geant4 steps whose pre-step point lies in that volume (deepest placed
  volume, as for the deposit), `{mean_mm, stddev_mm, stderr_mm, min_mm, max_mm, zero_fraction,
  shape_defined, skewness, excess_kurtosis, histogram}`; `histogram` is on the shared log10 grid in
  mm (same object as `system_event_track_length_histogram`). The disjoint volumes' means sum to at
  most `system_event_track_length_mean_mm`. Worker-count independent histograms. Since
  2026-11-14 `species` splits the step length by the stepping particle's class like the deposit
  (`{mean_mm, stddev_mm, stderr_mm, min_mm, max_mm, zero_fraction, shape_defined, skewness,
  excess_kurtosis}` per class, min and shape since 2026-12-03, means summing to
  `mean_mm`); a class depositing in an event also stepped there in it.
- `volume_event_secondaries` (object, same presence and keys): per event, the secondary tracks
  (parent ID ≠ 0) whose first step starts in that volume, i.e. created there,
  `{mean, stddev, stderr, min, max, zero_fraction, shape_defined, skewness, excess_kurtosis,
  dispersion_index, histogram, species}`; `histogram` uses the integer-then-log2 multiplicity layout of
  `system_event_secondaries_histogram`; `species` splits the same count by class (the nine
  `system_event_secondaries_<species>` classes, each `{mean, stddev, stderr, min, max,
  zero_fraction, shape_defined, skewness, excess_kurtosis, dispersion_index}`, min and shape since
  2026-12-03; the species means sum to `mean`, and each species summed over
  volumes stays within `system_event_secondaries_<species>_mean`). Secondaries born in unscored volumes are in no entry, so
  the means sum to at most `system_event_secondaries_mean`. Both blocks since 2026-11-12.
- `system_event_edep_histogram` (object): the same events' deposit counted into fixed log10 bins
  (`include/trech/sim/EventHistogram.hpp`): `{scheme:"log10", bins_per_decade:10, low_mev:1e-6,
  high_mev:1e6, zero_count, underflow_count, overflow_count, edges_mev, counts}`. `zero_count`
  holds events that deposited exactly 0, `underflow_count` deposits in `(0, low_mev)`,
  `overflow_count` deposits `≥ high_mev` (or non-finite). `counts[i]` covers
  `[edges_mev[i], edges_mev[i+1])`, edges lie on the fixed grid `10^(-6 + k/10)` MeV, and only the
  populated span is written (first and last listed bins are non-zero; empty bins inside it are
  listed; both arrays are empty when no event deposited in range). The four tallies sum to
  `system_event_count`. Integer counts merge by addition, so the histogram is identical for any
  worker count for the same sampled events. Descriptive tally of those events.
- `system_event_secondaries_histogram` (object): the same events' secondary multiplicity counted
  into fixed bins `{scheme:"integer_then_log2", exact_below:16, overflow_at:2147483648,
  overflow_count, edges, counts}`: exact counts 0..15, then octaves `[2^k, 2^(k+1))`; `counts[i]`
  covers the integers `edges[i] .. edges[i+1] − 1`. Populated span only, as above; `counts` plus
  `overflow_count` sum to `system_event_count`. Worker-count independent.
- `system_event_track_length_histogram` (object): the same events' summed track length (every
  stepped track, mm) on the same log10 grid as the deposit histogram, in mm:
  `{scheme:"log10", bins_per_decade:10, low_mm:1e-6, high_mm:1e6, zero_count, underflow_count,
  overflow_count, edges_mm, counts}` (1 nm–1 km; populated span only; tallies sum to
  `system_event_count`; worker-count independent).
- `system_event_secondaries_<species>_histogram` (object, one per species class `gamma`,
  `electron`, `positron`, `optical_photon`, `neutron`, `proton`, `alpha`, `ion`, `other`): the same events' per-species
  secondary count on the multiplicity layout above (same keys; `counts` plus `overflow_count` sum to
  `system_event_count`; a species never produced is the single bin `edges:[0,1]`). Per-bin counts
  are not additive across species (each event lands once in every species histogram). Copied into
  `run_end` provenance; worker-count independent.
- `multiscale_enabled` (boolean): whether multi-scale stubs were enabled.
- `multiscale_method` (string): multi-scale method label (config).
- `multiscale_mode` (string): multi-scale mode label (config).
- `chemistry_enabled` (boolean): whether chemistry config was enabled.
- `chemistry_model` (string): chemistry model label (config).
- `chemistry_solver` (string): chemistry solver label (config).
- `dna_physics_enabled` (boolean): whether DNA physics replacement was activated.
- `dna_physics_option` (number): DNA physics option number (0 for default).
- `dna_chemistry_enabled` (boolean): whether DNA chemistry stage was activated.
- `dna_chemistry_option` (number): DNA chemistry option number (0 for default).
- `stratify_enabled` (boolean): whether stratification was enabled.
- `stratify_total_count` (number): number of events evaluated for stratification.
- `stratify_predictable_count` (number): events labeled as predictable.
- `stratify_exceptional_count` (number): events labeled as exceptional.
- `stratify_low_confidence_count` (number): events qualifying for an enabled `onEventEnd` inference resim policy, counted once across hull/starvation/band causes, even if queue writing is disabled. Distinct from the feature-based exceptional count.
- `stratify_unclassified_count` (number): events labeled as unclassified.
- `stratify_source_thresholds_count` (number): events classified by thresholds.
- `stratify_source_model_count` (number): events classified by ML model.
- `stratify_source_unknown_count` (number): events with unknown stratifier source.
- `stratify_model_path` (string): configured stratify model path.
- `stratify_model_hash` (string): bare 64-bit FNV-1a loaded-snapshot hash, otherwise empty;
  the same semantics as provenance above.
- `stratify_model_hash_available` (boolean): whether model hash capture succeeded.

Example:

```json
{"phase":"run_end","total_edep_mev":12.34,"volume_edep_mev":{"cnt_stub":0.56},"optics_enabled":true,"optical_photon_tracks":42,"optical_photon_steps":512,"optical_photon_track_length_mm":987.6,"n_events":100,"seed":424242,"physics_list":"QBBC+Optical","determinism_mode":"predictive","predictive_mode":true,"hooks_enabled":true,"hooks_registered":["onStep"],"hooks_guardrail_max_step_callbacks":2000,"hooks_guardrail_max_emits_per_callback":4,"hooks_guardrail_max_emit_payload_bytes":512,"hook_on_init_count":1,"hook_on_run_start_count":1,"hook_on_event_start_count":100,"hook_on_step_count":2000,"hook_on_step_raw_count":2500,"hook_on_step_dropped_count":500,"hook_on_event_end_count":100,"hook_on_run_end_count":1,"hook_unknown_registered_count":0,"hook_patch_count":1,"hook_emit_count":2403,"hook_emit_dropped_count":12,"system_enabled":true,"system_mode":"steady_state","system_frame":"point_agnostic","system_ensemble":"h2o_bulk","system_volume_mm3":1000000.0,"system_volume_source":"medium_box","system_edep_mev_per_mm3":0.00001234,"system_optical_track_length_mm_per_mm3":0.0009876,"system_optical_tracks_per_mm3":0.000042,"system_optical_steps_per_mm3":0.000512,"multiscale_enabled":false,"multiscale_method":"stub","multiscale_mode":"auto","chemistry_enabled":false,"chemistry_model":"dna_water","chemistry_solver":"stub","dna_physics_enabled":false,"dna_physics_option":0,"dna_chemistry_enabled":false,"dna_chemistry_option":0,"stratify_enabled":true,"stratify_total_count":100,"stratify_predictable_count":96,"stratify_exceptional_count":3,"stratify_unclassified_count":1,"stratify_source_thresholds_count":70,"stratify_source_model_count":30,"stratify_source_unknown_count":0,"stratify_model_path":"models/stratify.pt","stratify_model_hash":"9f0a4ac8a57c0f31","stratify_model_hash_available":true}
```

## Material probes and optional particle-interaction samples

`materialProbe.enable` reports referenced materials under scores `material_probes[]` and hooks
`ctx.materials[name]`: `available`, density/electron density, mean excitation energy, radiation
length, total/per-element number densities and `elements[]` (symbol, Z, atomic mass, mass fraction).
Composition probes describe the constructed Geant4 material, not atomistic molecular bonding.

Optional config `materialProbe.interactions` declares `particle`, `processes[]` and positive
finite `energiesMeV[]`. All three are required when that object is present. It is serialized
only when requested, preserving existing config bytes/hashes. After initialization each material
optionally carries `interactions[]`: `{particle,energy_mev,available,source,cross_sections_per_mm}`.
The numeric object is keyed by declared process names. Unavailable particles/processes or failed
queries carry `available:false` plus `note` and **omit** numeric results. Genuine zero cross sections
remain valid. These are `G4EmCalculator` particle-response data, **not Monte Carlo tallies**.
No interaction samples are added to historical composition-only outputs.

Optional `materialProbe.includeIsotopes:true` adds `elements[].isotopes[]` records:
`{z,a,neutrons,abundance,atomic_mass_amu,atoms_per_cm3}` from constructed Geant4 isotope
tables. With these records, `elements[].natural_isotopic_composition` distinguishes natural
composition from explicitly selected isotopes, including mixtures of the same element.
`a` is the nucleon count and `neutrons=a-z`; abundance is an atom fraction within
that element component. `numberDensityPerCm3.<symbol>` sums **all** isotope components
with that symbol. Isotope records are absent without the option. Presence in a Geant4 mass
table does not establish nuclear stability or a supported isotope-dependent process.
The generic inference seed exposes recorded isotope fields at
`material.<name>.isotope.Z<z>.A<a>.{neutrons,atomic_mass_amu,number_density_per_cm3}`;
same-nuclide number densities are summed. Missing fields/nuclides remain absent.

Optional `materialProbe.nuclearSamples:{configurations,seed}` conditionally serializes a
1–32 configuration request and enables isotope inventories. Explicit-isotope element entries
carry `nuclear_samples:{z,a,available,length_unit:"fm",time_kind:"ensemble_index",seed,source,
configurations:[{protons:[[x,y,z],...],neutrons:[[x,y,z],...]}]}`. `source` names Geant4's
`G4Fancy3DNucleus` and its initial-state scope. Unsupported requests (including A=1 or A>250)
carry `available:false`/`note` and omit configurations. No natural isotope is silently selected.
An isolated CLHEP engine preserves transport RNG state. Samples are initial configurations,
not nuclear wavefunctions or physical-time trajectories. No field is emitted without opt-in.

Material component config accepts positive integer `atoms` instead of mass `fraction`;
all components in a stoichiometric material must use `element` + `atoms`. Optional positive
integer `massNumber` selects a pure isotope with Geant4's mass, in either element mode.
`atoms`/`fraction` are mutually exclusive. Unsupported stoichiometric elements/isotopes
fail closed. New fields are conditionally serialized; legacy mass-fraction config stays stable.

Optional generic config `hooks.inputs` is an object snapshot of authored scenario state,
included in canonical config JSON/hash/provenance. It is absent by default and does not
apply physics or expose new hook operations. Chemistry mode records its canonical explicit
structure and reaction plan here, so position/connectivity edits are reproducible even at
unchanged transport composition.

### Chemistry workspace sideband

`chemistry_mode.js` emits `chemistry_state` with schema `trech_chemistry_state_v1`:
`structure:{atoms:[{element,position:[x,y,z],massNumber?}],bonds:[[a,b,order?]],charge}`,
live `atoms` facts (Z, requested A, neutron count or null for natural mixtures, atomic
mass/isotope inventory), electron bookkeeping, mode, capability availability/reasons,
`geant4_material`, nullable `particle_response` and optional canonical `reaction_plan`.
Positions are Å and bonds/orders/charge are authored, not predicted. An omitted order stays
unknown (the existing scaffold fixtures record connectivity only). The material is a
homogeneous transport proxy; this graph does not replace Geant4 transport geometry.
`expected_particle_model_sha256` identifies the pinned expected models when inference runs.
Natural-neutral CHNO can use existing photon models; unsupported isotope/ion/non-CHNO and
strict-mode results remain null. General stability/polarization remain unavailable.

Its `material_frame` uses the existing native-unit contract (`length_unit:"angstrom"`,
`up_axis:"y"`, zero physical/playback time, emitted display radii/colors and declared bond
pairs). No product motion or stability is inferred from that frame.

Optional `chemistry_reaction_step` carries zero-based `step`, one-element-array species
`inventory`, nullable `ctx.react` `result` (including selection/stage/conservation/RNG
trace), `status` (`strict_disabled`, `model_unavailable`, `supplied_model`, `blocked`),
`physical_time_s:null` and a scope label. Species structures derive element/isotope/net-charge
conservation; missing models/inputs and strict mode cannot mutate/draw. Supplied-model
execution is not a scientific-validation claim. There is no calibrated physical reaction
clock or atomistic path. Studio shows these payloads in Chemistry/Emits and feeds the held
structure frame to the existing renderer. See [`chemistry_mode.md`](../studio/chemistry_mode.md).

The workbench additionally accepts `trech_chemistry_scene_v1` JSON scenes through `scene_json`
or `scene_file`/`TRECH_READ_JSON`. Canonical `hooks.inputs.scene` contains placed/rotated named
molecules, explicit links, a time kind and optional geometry-bound density frames. Named owners
and `(molecule,local atom index)` endpoints preserve multiple distinct molecular descriptions;
the homogeneous Geant4 transport proxy remains separate. See the full
[`scene/field contract`](../studio/chemistry_probability.md).

`quantum_frame` schema `trech_quantum_frame_v1` carries `time_kind` (`snapshot`, `physical`,
`parameter_scan`), explicit `cursor`, nullable `physical_time_s`, placed `structure` (including
parallel `molecule_ids`), `fields[]`, `omitted_fields[]` and `scope`. Each field has `id`,
`particle`, shared `owner_ids`, explicit spatial/density units, declared `source`, `grid`
(`shape`, `origin`, isotropic `spacing`, C-order x/y/z `values`), display `isovalue`, optional
supplied point `samples` and `sampling_note`. Source declarations are externally supplied;
they are not authenticated by parsing. Electron fields require explicit `geometry` binding
to the placed owner atoms/isotopes/net charge; editing geometry rejects stale fields. Repeated
field IDs cannot change particle or units. Strict mode omits imported `inferred` fields and
discloses each omission; independent comparisons remain labelled and carry no inference count.
Missing fields clear the previous density at that cursor instead of silently carrying it forward.

`quantum_frame.particle_inventory` reports integer `protons`, `electrons` (live Geant4 Z minus
net charge), and `neutrons` (null when any isotope is unresolved). Optional `electronic_structure`
contains geometry binding, source, electron_count, total_energy_hartree, optional dipole_debye
and complete `orbitals:[{index,energy_hartree,occupation,field_id?}]`. Occupations in [0,2] sum
to electron_count. A referenced field must agree in index/energy/occupation/source and joint
geometry. Each orbital field has `orbital` metadata and `density_unit:probability/angstrom^3`:
its grid is |ψ|², not occupation-weighted total number density. The engine compares the supplied
electron count with live Geant4 facts. Strict suppresses inferred electronic structures as well
as inferred fields. Independent quantum references remain comparisons, with zero inference count.

`chemistry_state.scene` now carries initial entities/links and empty frames; full grid sequences
remain in hashed `provenance.config_json.hooks.inputs.scene`, named by `scene_restore_source`.
This avoids exceeding one capped emit by repeating the full sequence; Studio restores via
provenance. Old run summaries with inline full scenes remain readable.

Scalar fields optionally add `quantity` (`number_density`, `orbital_probability`,
`density_difference`). Negative grid values are accepted only for `density_difference`, which
requires `comparison.definition`. Optional real-orbital `amplitude:{unit:"angstrom^-3/2",values}`
must have the same finite point count/grid geometry and requires orbital metadata. Signed
amplitude is distinct from the cell-average probability grid; global sign is not charge.

The engine recomputes `statistics` from grid values via generic C++ `TRECH_FIELD_STATS`:
`integral`, `absolute_integral`, `positive_integral`, `negative_integral`, `minimum`, `maximum`
and 99 `mass_levels:[{fraction,threshold,enclosed_fraction,voxel_count}]`. Levels rank absolute
values, include all threshold ties, and use spacing³ cell quadrature. Zero fields have no levels.
Imported statistics are not trusted. These diagnostics are not inference and do not normalize
values. Source claims and comparison definitions remain externally supplied metadata.
Chemistry explicitly caps each emit at 8 MiB to carry phase/difference records.

Optional total-electron fields carry `energy_components:[{energy_hartree,occupation,
orbital_indices,values,...}]`. Values are occupation-weighted nonnegative electron densities on
the same grid and must sum to its values (relative tolerance 1e-4). Components must exactly
cover the complete occupied spectrum without duplicate members; energies agree within 1e-8 Eh,
occupations sum, source kind and joint geometry agree. They require `electrons/angstrom^3` and
an electronic spectrum; inspection rejects components when that spectrum is absent or null.
Degenerate-state grouping is a solver result, not a principal-shell label.

Optional `electronic_structure.radial_profiles` contains up to eight geometry-bound nucleus
centres (`atom_index`, `owner_id`, `element`, `centre_angstrom`), strictly increasing finite
`radii_angstrom` (starting at zero) and `diameter_angstrom`, plus complete occupied `levels`.
Each level has spectrum-matching `orbital_indices`, `energy_hartree`, `occupation`, nonnegative
`density_average_per_angstrom3`, `radial_probability_per_angstrom` arrays on the radial axis,
and three `diameter_density_per_angstrom3` arrays on the diameter axis. TRECH recomputes
`total_radial_probability_per_angstrom` and `total_diameter_density_per_angstrom3` from levels.
The reference generator records spherical-average density and its 4πr² radial measure;
profiles are joint-system contributions about a nucleus, not atom-owned electron populations.
Imported profile source/method/quadrature/finite-integral metadata are supplied claims, not
independently verified accuracy. Profile axes cap at 2049 points, groups at 32. Strict-mode
suppression follows the containing electronic structure's source.

`chemistry_nuclear_ensemble` carries `{ensembles:[{element,data:<nuclear_samples>}],scope}`.
Each available `data` additionally carries `inventory:{protons,neutrons,nucleons,nuclei_per_configuration:1}`.
Each configuration's `statistics` has `centre_fm` and per-species `count`, nullable
`rms_radius_fm` (null for absent species), `max_radius_fm`. `radial_distribution` reports
`bin_width_fm:0.5`, 16 integer proton_counts/neutron_counts bins across all configurations,
`last_bin_overflow:true`, configuration count and sampled max radius. Radii are distances from
each configuration's nucleon centroid; these are finite counts, not shell occupation or volume
normalized density. Position arrays are unchanged by diagnostics.
Studio offers separate fm views of both/proton/neutron initial states per nuclide. Ensemble
indices and parameter values are explicitly nonphysical clocks; physical density frames retain
their supplied seconds. Neither particle-sample index nor density isosurface implies a persistent
electron trajectory, a hard molecular boundary, or a predicted atomistic reaction.

## trech_hook_emits.jsonl

When hooks call `ctx.emit(tag, payload)`, records are appended at run end.

- `phase` (string): `"hook_emit"`.
- `hook` (string): callback name (`onInit`, `onRunStart`, `onEventStart`, `onStep`, `onEventEnd`, `onRunEnd`).
- `event_id` (number): event id when emitted from event/step callbacks, otherwise `-1`.
- `step_index` (number): step index when emitted from `onStep`, otherwise `-1`.
- `tag` (string): user-provided emit tag.
- `payload` (object/string/array/number/boolean/null): parsed JSON payload when possible; raw string fallback if payload was not valid JSON.

The reusable solution recipe emits `process_recipe_state`: detached inventory/thermal `state`,
stage/call/elapsed clock, completion/status and the active process report. Shared operator bindings
report `{ran,accepted,contract_id,error,engine}`; `engine` holds the original operator selection,
trace and inference/RNG accounting. A rejected proposal may have `ran:true,accepted:false`:
state/clock were not committed, but inference/draws remain counted. Missing operators/inputs
block without synthetic motion. `hooks.inputs.recipe.operator_contracts` records data-only
`trech_process_operator_v1` unit/role/kind/topology/provenance declarations in the config/hash.
See [process contracts and error codes](../scenarios/solution_processes.md#shared-operator-contracts).
Spatial `interact` contracts additionally record `spatial` axis names, coordinate unit, cutoff
and optional pair budget, plus field symmetry. Their reports retain neighbour counts/truncation;
a truncated proposal has `ran:true,accepted:false` and retains inference accounting without a
state/clock commit. A raw `ctx.interact` report adds `blockedReason: "no_pairs"` only for a
well-formed call with no pair to evaluate. When a stage sends messages, the report also carries
`passes` (times the pairs were visited), `messageSums` (`[{name, senders, elementsIncomplete}]`: the
per-element sums, who sent them, and how many elements lacked a complete one) and, per `trace` entry,
`pass` and `messageOutputs`. Calls without messages omit all four. A spatial contract declaring
`spatial.empty_neighbourhood: "complete"` turns exactly that verdict into a `no_op` report
(`ran:false,accepted:true`) whose recipe step commits unchanged state and advances the clock.
Likewise `ctx.evolve`/`ctx.react` called with `report_empty_population: true` over zero elements
return `{ran:false, blockedReason:"no_elements", elementCount:0, inferenceCount:0, drawCount:0,
selection}` (without the flag they still return `null`), and a scalar-kind contract declaring
`empty_population: "complete"` records `no_op: "empty_population"` for that verdict.
These declarations do not certify spatial transport physics.

**Recorded interfaces:** the optional NaCl `interface_file` is parsed as JSON and inspected by
C++ `TRECH_INTERFACE_SEQUENCE`. `trech_interface_sequence_v1` requires independent-measurement
source citation/method/license, um calibration and spatial/time uncertainties, a documented
validation basis with numeric metrics, and bounded strictly increasing physical `time_s` frames
of finite vertices and indexed nondegenerate triangles. The detached recording enters
`hooks.inputs.interface_sequence`; inspection adds `format_validated:true` and
`physical_accuracy_verified:false`. It does not infer geometry or certify the supplied metrics.
See [limits and interpretation](../scenarios/process_references.md#nacl-retire-inventory-geometry-consume-measured-interfaces).
Each held `material_frame` declares `length_unit:"um"`, exact vertices under `positions`, and
`interface_mesh:{vertices,triangles,source,calibration,validation,inspection}`. Studio computes
face normals for lighting, draws those triangles and never interpolates growth. Without supplied
data the inventory fixture emits `microscope_interface_status:{available:false,reason,...}` and
inventory diagnostics, with no `material_frame`; media drivers skip the missing-data animation.

**Regular scalar grids:** a `material_frame` may include `scalar_field` with schema
`trech_scalar_grid_v1`, `shape:[nx,ny,nz]`, `order:"x_fastest"`, finite `origin:[x,y,z]`, positive
isotropic `spacing` (same native length unit as the frame), flat finite `values`, matching boolean
`active_mask`, explicit `unit` and `source`. Index is `x+nx*(y+ny*z)`. Excluded voxels store zero
as a masked placeholder, not a measured zero. Dimensions are at least two and total cells are
bounded to one million. Display declarations contain `mode` (`volume`/`slice`/`surface`), finite
linear `low < high`, `opacity` in [0,1], positive surface `isovalue`, `axis` (`x`/`y`/`z`) and
section `fraction` in [0,1]. Current Studio grids support y/z up axes. Optional
`render_camera:{yaw_deg,pitch_deg,projection?}` sets initial orbit orientation after fitting recorded bounds;
pitch is bounded to ±89 degrees. `projection` is `perspective` (default for old records) or
`orthographic`; parallel projection matches perspective scale at the orbit target and dolly
changes its display extent. Capture metadata records `authored_camera_projection` and the
effective `camera_projection`. These are rendering declarations, not a physical solver.
Slices, masked surfaces, float16 gradient textures and alpha preserve the recorded CPU values.
The 3D Euler comparison reports SI x/y/z cell positions, density, x/y/z velocities, pressure and
temperature, with five-component volume integrals/boundary exchange/residuals; it remains an
independent ideal-gas reference without a Geant4-trained aerodynamic lift.
Its `cfl` control bounds the timestep; positive `duration_s` advances each output interval to an
exact shared physical horizon, while zero retains the authored CFL-step count per frame.
The test-only `euler3d_accuracy` report (`trech_euler3d_verification_v1`) records exact periodic
entropy/shear conservative-cell error norms and observed grid/time orders. Temporal norms compare
the same grid to a smaller-CFL numerical solution. It explicitly reports
`physical_accuracy_verified:false` and `particle_training_data:false`.

The glass-furnace scenario (`glass_from_sand.js`) emits `glass_furnace_scenario` (Geant4 material
probes, cascade-inferred onsets, declared channels/conserved elements), a `material_frame` per tick
whose per-cell colour encodes that cell's CURRENT material class (a labelled representation
choice), and `glass_furnace_summary` (created-product inventory, per-material and per-pair-material
selection, accepted channel counts, coldest reaction temperatures vs the inferred onsets, exact
per-element atom balance, the operator/cascade inference split, and the shared
`trech_operator_reference_pair_v1` block that grades its distilled trained operators against the
illustrative family they came from). With `emit_training_rows` it also emits the deterministic
harvest sidebands `thermal_sample_<kind>` / `chemistry_sample_<kind>`, each carrying the teacher
name and an expandable `samples[]` of that teacher's exact inputs/outputs for the states the run
visited. With non-uniform discrete allocation, `glass_furnace_scenario.charge_per_cell`
carries the mean per-cell inventory and `charge_total` carries the observed sum. Every cell
receives entire stoichiometric batches. Training rows capture inputs at the corresponding
operator's call boundary.

The molecular comparison series emits `molecular_prediction` per held-out scan angle
(`molecule`, `group`, `angle_deg`, live-probe-derived `inputs`, `charges_e`,
`relative_energy_kcal_mol`, independently calculated `reference_*`, engine `coverage` /
`accuracy`, `geant4_edep_mev`, `expected_model_sha256` and explicit `physics_scope`). In strict mode
predicted charges/energy and coverage/accuracy are null. `molecular_summary` carries the
mode/sample count and pinned quantum/PubChem comparisons. Its `material_frame` uses Å
coordinates, `physical_time_s:0`, a separate playback clock and `clock_text` identifying an
imposed torsion parameter scan. Bubble radius/colour are partial-charge representations,
not electronic density; Geant4 transport deposits do not determine the QM-trained response.
See [`molecular_series.md`](../scenarios/molecular_series.md) for the complete scope.

The second molecular group also emits `particle_response` within `molecular_prediction`:
query `energy_ev`, per-atom response arrays, atomic inference count/trace, pooled learned
embeddings, molecular `sigma_barn` (ordered phot/compt/Rayl), molecular cascade trace and
explicit Geant4-trained label source/scope. Strict mode leaves it null. Independent held-out
Geant4 comparison values travel separately as `particle_reference_sigma_barn`; fixture hashes
are labelled `expected_particle_model_sha256`. The new group has 48 frames in separate
`torsion` and `particle_response` streams (24 each). A photon-energy inference sweep holds
scaffold/quantum charges fixed; its queried energy differs from the run's fixed 3 keV beam.
Purple halo volume encodes learned atomic photoelectric response with a fixed display scale.
It is not electronic density or a predicted orbital dimension. Full training/MC scope:
[`particle_molecule.md`](../inference/particle_molecule.md).

Scenario-specific tags are intentionally sideband data, not core schema fields.
Current validation/viz tags include `md_snapshot`, `osmotic_particles`,
`efflux_snapshot`, `efflux_summary`, `electrolysis_snapshot`,
`h2o_cycle_summary`, and the Briggs–Rauscher oscillator's `br_frame` (payload:
`time_s`/`physical_time_s`, `tau`, `phase`, `beaker_rgb`/`color_rgba`, amber/blue
`intensities`, emergent `concentrations` [I₂/I⁻/HIO₂/Mn(III)/reservoir], `cycle_index`)
and `briggs_rauscher_summary`.

The independent initial references add `crystallization_reference` (comparison step, conserved
Na/Cl/solvent parcel inventory, occupied lattice sites, separately labelled Geant4 material/event
facts) and `aerodynamics_reference` (SI time, CFL step count, declared cell columns and numeric
rows, conserved integrals per unit span, integrated boundary/wall exchange and balance residual).
Euler conservation vectors are ordered mass, x momentum, y momentum, total energy; they describe
the gas domain, including external wall momentum exchange. Both records declare their comparison
scope and `learned_prediction_available:false`; neither is a strict Geant4 higher-scale tally.
See [process reference scope](../scenarios/process_references.md).

Observer-scale particle scenarios use `material_frame` (payload:
physical `time_s`/`physical_time_s`, observer `playback_time_s`, explicit `time_scale`,
`minute`, ordered `phase`, `positions_mm[]`, matching `colors_rgba[]`, material
`counts`, `clock`, `motion_scope`, and the explicit `representation_override`). Stateful material
solvers may additionally emit stable ordered `particle_ids[]` and a `physics_state` snapshot;
consumers must preserve that ordering rather than treating every frame as newly generated points. Positions are
currently emitted z-up; Studio and classic `trech-viz` perform the same axis relabel to their
y-up view. Optional `up_axis` overrides that convention. `stream` identifies independent timelines;
Studio's Processes selector chooses one stream for held-frame replay. Nonphysical comparison
clocks may use numeric `time` plus `time_unit:"step"`, omitting physical seconds. Studio preserves
that clock unit; classic captures use the supplied `clock_text`. Optional
`show_geant4_scene:false` hides unrelated Geant4 probe geometry in Studio/classic captures and is
reported as a representation choice, without altering transport. Default visibility is unchanged.
Optional `clock_text`, `hud_lines[]` and `legend:[{label,color_rgba}]` supply textual inspection
and display annotations. Studio retains bounded strings from each held frame (six HUD rows,
twelve legend entries); Processes and optional capture footers show the same recorded text.
Captions do not infer a physical clock or convert comparison inventories into Geant4 tallies.
Frames are held, never interpolated. The beaker additionally emits
`rendered_layer_order` + `beaker_summary`; the lava-lamp default emits 121 frames spanning 0–600
physical seconds from the same persistent parcel state, while typed duration/tick overrides change
only the integration horizon and output cadence. It also emits
`lava_lamp_scenario`/`lava_lamp_summary`, including conditions, inferred coefficients, solver
metrics, stable parcel identity, and a `precision` split across spatial parcel discretisation,
maximum physics step, output tick cadence, and representation-only surface grid. Lava frames also
carry an optional `render_surface` contract (`mode=metaball`, Gaussian `sigma_mm`, `iso_level`,
`grid_spacing_mm`, clip cylinder, optical surface values, `positions_unmodified=true`). Viewers may
reconstruct a fused surface from it, but must not move/interpolate centres or feed the field back
into simulation. The optional `fluid_necking` sub-object declares `mode=pair_gaussian`, minimum
and maximum pair distances, samples per pair, weight, and
`preserves_component_topology=true`. Eligible in-gap splats must fade to zero at the maximum
distance and may be generated only between centres already connected by the declared observer
interface radius; consumers must not use them to join components. Frames without this optional
contract retain their normal point/sprite rendering. Lava frames additionally report
`counts.parcel_surface_components` (the retained fine interface) and
`counts.rendered_surface_components` (the observer fluid interface), plus `topology_events` with
`merges_since_prior_frame`/`splits_since_prior_frame`. These are computed by matching component
membership across stable `particle_ids`, using the analytically derived connection radius of the
declared Gaussian isosurface. `parcel_surface_merges_since_prior_frame` and
`parcel_surface_splits_since_prior_frame` preserve the prior fine-interface lineage independently.
The summary aggregates both component ranges, merge/split totals, and frames containing merged
bodies; renderers must not synthesize or rewrite either lineage.
`physics_state` also exposes `wax_centroid_xy_mm` and
`mean_horizontal_speed_mm_per_s`. The lava summary aggregates
`centroid_x_range_mm`/`centroid_y_range_mm`, `centroid_xy_path_mm`,
`centroid_azimuth_bins_occupied`, maximum mean horizontal speed, the initial microstate-selected
convection axis, and handedness. These values make volumetric motion falsifiable independently of
camera orbit; a renderer must not add x/y movement to satisfy them.
Validation cases should treat these
payloads as scenario contracts and keep them documented near each scenario.
Inference stage traces report missing dependencies through `missingInputs`. A cascade stage
missing a required input publishes no outputs. Batched stages skip only affected elements/pairs;
`ran` means at least one actual evaluation and `elementsMatched`/`pairsMatched` count evaluations.
Blocked evaluations add no `hook_predict_count`, OOD count, state mutation or discrete RNG draw.
A supplied numeric zero remains a valid input. Point prediction returns `null` when inputs are absent.
Cascade traces distinguish numeric `localInDomain` from effective `inDomain`, which also requires
no consumed out-of-domain ancestry. `upstreamOutOfDomainInputs` lists those consumed keys in sorted
order. Local coverage distances and `outOfDomainInputs` retain their model-local meaning; the
cascade's `stagesExtrapolating` and hook OOD tally include inherited failures. Lineage is scoped to
one cascade call and follows the current producer of each key, including successful overwrites.
Cascade `starved` and `scaleMismatch` likewise include consumed ancestry. Their local values are
`localStarved` (per-feature or joint starvation) and `localScaleMismatch`; sorted
`upstreamStarvedInputs` / `upstreamScaleMismatchedInputs` name the inherited inputs. Local density
fields and `trainedScale` retain their model-local meaning. `stagesStarved` and
`stagesScaleMismatched` count local or inherited evidence, independently of hull-domain/OOD counts.
Batched operator traces retain their local trust contract.

**3D observer contract extensions (optional, all consumers must ignore what they do not draw).**
Every hook-layer README scenario uses them so its classic 3D replay is its own solver state:

- `length_unit` (string, default `"mm"`): unit of the positions. A non-mm frame (`"angstrom"`,
  `"nm"`, `"sim_unit"`) is scale-independent of the Geant4 mm scene, which is then not drawn
  around it. Such frames may name the array `positions` instead of `positions_mm`.
- `up_axis` (`"z"` default, relabelled z-up → y-up as before; `"y"`: already in the viewer's y-up
  frame, used verbatim — e.g. molecules, or cells emitted in a y-up Geant4 geometry frame).
- `radii` (array[number], one per point): true-size spheres (atoms, parcels) in `length_unit`.
- `bonds` (array[[i, j]]): point-index pairs drawn as bonds; out-of-range pairs are dropped.
- `vectors` (array[[x,y,z]], one per point): arrows anchored at the point (magnetization, drift).
- `apparatus` (array[object]): scenario-owned, possibly MOVING geometry in the frame's units and
  axis convention: `{shape: "box"|"cylinder"|"sphere"|"segment"|"mesh", center, size, radius,
  height, axis, from/to (segment), vertices/faces (mesh), color_rgba, style ("wire"|"open"|
  surface), label}` — a shaken glass, a piston, a periodic cell, a deforming triangulated membrane.
- `legend` (array[{label, color_rgba}]), `hud_lines` (array[string], ≤ 6): scenario-emitted
  observables printed by the viewer (emergent values, never typed targets).
- `clock_text` (string): the solver's own clock label when its time is not SI seconds (ticks, a
  gate-voltage sweep, a truth-table row); the viewer shows it instead of a formatted time.
- `stream` (string): an independent timeline inside one run (e.g. `cnt_transfer_sweep` and
  `cnt_cmos_gates`); viewers replay one stream at a time (default: the first emitted).
- `render_surface.clip_cylinder.center_mm` (optional): the radial clip centre (z-up frame) for a
  container that moves.
- `view_bounds` (`{min: [x,y,z], max: [x,y,z]}`, optional, frame units and axes): the region the camera
  should fit. Without it viewers fit everything recorded, so far-flying debris shrinks the subject.
  Display only: nothing outside it is dropped. Authored through `observer.frame`'s `viewBounds`.
- `show_geant4_scene` (boolean, default true): `false` hides the Geant4 volumes and tracks when the
  frame draws the object itself. `render_camera` (below) sets the first orbit; `observer.frame` writes
  both from `showGeant4Scene` and `camera: {yawDeg, pitchDeg}`.
- `apparatus[].vertex_rgba` (mesh only, array[[r,g,b,a]] one per vertex): a surface coloured by the
  scenario's own per-vertex quantity (Pascal's sensor-wall displacement).
- `samples` (object `{name: number}`): scalar observables of this frame. The side chart panel plots
  them against `physical_time_s` (`x: "time"`) or against another sample key.
- `charts` (array[object], usually on the first frame only; the latest declaration wins): side-panel
  declarations `{id, title, x ("time"|sample key), x_scale?, x_label, y_label, log_x?, log_y?,
  x_range?, y_range?, cursor?, categories?, note?, series: [{key, label, color, dashed?, style?}],
  reference: [{label, color, x[], y[], style?, dashed?}], vlines: [{x, label, color}]}`.
  `reference` lines are comparison data (a measured table, a formula value) and are labelled as
  such; they never widen a time-series chart's x range.
- `curves` (array[{chart, label, color, x[], y[], style?}]): per-frame curve snapshots for a chart
  (an accumulating g(r), each block's MSD, the received MRI signal); the panel draws the latest
  snapshot at or before the playback time.
- `labels` (array[{position, text, color_rgba}], ≤ 48): 3D text anchored in the frame's units.
- `material_groups` (array): disjoint recorded parcel groups, each `{label, phase:
  "solid"|"liquid"|"gas"|"grains", point_indices: [integer], color_rgba: [r,g,b,a], render_surface}`.
  Indices address this frame's unchanged positions; each index may occur in at most one group.
  Empty groups are allowed. Each group declares its own Gaussian `render_surface` hint with
  `positions_unmodified:true`. Both viewers reconstruct each group separately and replace its
  point glyphs; unassigned points retain ordinary glyph rendering. Group RGBA supplies the display
  palette/opacity; per-point alpha is not a physical density weight. Never combine groups by color
  or proximity, infer phase, or fill missing spatial data from inventory counts. Do not combine
  this contract with a whole-frame `grid` or `render_surface`. Current Gaussian parameters are
  in mm, so parcel groups currently require `length_unit:"mm"` (the default).
- `grid` (object): a solver cell grid drawn as a continuum — `{origin, spacing (number or [3]),
  shape [nx, ny, nz], values (class id per cell, x fastest), classes: [{id, label, color_rgba,
  style: "solid"|"liquid"|"gas"|"grains"}], replaces_points?}`. Origin is the first cell centre;
  spacing is finite/positive, class IDs are declared integers, RGBA is finite in [0,1]. One
  continuous boundary per class in Studio (classic retains grain clouds for `grains`); display
  sampling only shapes the boundary between cell centres. Outside is empty, so a full grid has
  a closed surface at half a spacing beyond its outer centres. `replaces_points: true` tells both
  viewers to suppress the per-cell point glyphs. Studio supports y/z/x up remapping for these grids.

Bulk observer materials must declare a supplied mesh, `grid`, `render_surface` or `material_groups`; microscopic
particle diagnostics retain glyphs. Translucency for inspecting sand/opaque charges is explicitly
a display choice, never measured transmission. Studio sorts combined class/group triangles by
view depth with translucent depth writes disabled; separate scene objects sort by object depth
(intersections still need order-independent transparency). Display refinement never advances or
refines physical state. Gas Gaussian contours do not imply a measured concentration field.
An explicit viewer merge-radius override scales Gaussian width for display only and disables
authored neck splats. Original emitted topology counts still describe the authored interface;
they must not be rewritten to match an overridden display. Capture metadata records requested
radius, effective group sigma and whether the authored merge parameters were preserved.

Studio consumes `radii` as depth-tested, instanced sphere meshes and `bonds` as lines between the
same held centres (line width/shading are rendering choices). Invalid radii fall back to the normal
sprite representation; invalid bond rows are dropped without inventing indices. A non-mm stream
retains its native coordinates and excludes the Geant4 mm scene from rendering and camera bounds.
Studio also draws `vectors` as arrows from the same held centres, with unchanged magnitude and
the same axis remapping as positions. Zero vectors draw nothing; malformed/non-finite arrays
are ignored. Camera bounds include every vector frame. Capture metadata records the length unit,
sphere/sprite representation, bond/vector counts and arrowhead/tint display choices. Since
2026-12-23 Studio also draws `apparatus`, including moving meshes, `vertex_rgba` and the `wire` and
`open` styles, in the held frame's own coordinates. `labels` and `charts` remain classic-viewer-only.

The `glass_tumbler_flame` scenario ends with a `glass_tumbler_summary` hook emit: `glass`, `cooling`,
`shape` (declared sizes and mesh volume), `material` (batch, melt, composition, inferred properties,
the viscosity model the engine picked), `forming` (the cooling it went through), `residual` (stress
that cooling left, MPa), `heating` (time, heat balance, water), `broke`, and after a break `failure`,
`fracture`, `pieces` and `largest_piece` as [`ctx.evolveSolid`](scenario_hooks.md#ctxevolvesolid)
reports them, plus `operators` (inference counts) and the companion's `validation` block
([guide](../scenarios/glass_tumbler_flame.md)).

The `glass_vessel_burst` scenario ends with a `glass_vessel_summary` hook emit. It shares `glass`,
`cooling`, `shape`, `material`, `forming`, `residual`, `failure`, `fracture`, `pieces`, `largest_piece`
and `operators` with the tumbler's. Its own fields are `burst` (true or false), `at_burst` (`time_s`,
`pressure_mpa` absolute, `gauge_mpa` above the air outside, `water_temperature_k`, `headspace_cm3`; null when
it held), `contents` (water mass, fill, last temperature and pressure), `heating` (heat balance and a
`trace` row per step) and `gas_pressure_left_mpa`. `fracture` carries `pressure_work_j` and
`swept_cm3`. The `validation` block holds the closed-form burst pressure and the steam-table comparison
([guide](../scenarios/glass_vessel_burst.md)).

Scenario emitters: `h2o_molecule_stability` / `h2o_cluster_fluid` / `h2o_bulk_water` /
`h2o_diffusion_temperature` (Å atoms + bonds; contacts, restraint sphere, periodic cell, 480 fs O
displacement trails, live g(r)/D HUD), `h2o_bulk_freeze_boil` (Å mW molecules coloured by the CHILL+ phase detected
per molecule, ice-network bonds, fixed ice floor, periodic cell, per-stage time-dilated playback clock + physical clock), `glass_of_water_shaken` (mm PBF particles + the glass at its
shaken position + Gaussian surface), `testscenario_osmotic` (3D particles + the membrane `mesh` +
pore spheres), `testscenario_efflux` (3D molecules + membrane sphere), `testscenario_pascal` (3D
baths + pistons + sensor-wall patch meshes, vessels laid out along x), `testscenario_h2o_electrolysis_combustion`
(packet molecules + electrode rods + spark; kinematics labelled representation), `briggs_rauscher_oscillator`
(the beaker's well-mixed liquid body in the emergent colour), `cnt_band_structure` (26 tubes rolled
from (n,m)), `cnt_logic_gates` (two streams), `testscenario_magnetic_resonance` (Bloch M vector +
B0 + measured spectrum/FID traces), `testscenario_magnetic_resonance_imaging` (per-voxel rotating-frame
M, summed signal, reconstructed line), and `glass_from_sand` (y-up 6³ cells with radii).

Planar solvers were lifted to 3D in the same change, so several sideband payloads gained a `z`:
`osmotic_particles.particles[].z`, `osmotic_particles.membrane` (now one radius per icosphere
vertex, 642 at the default), `osmotic_snapshot.membrane_volume_fraction`/`membrane_area_fraction`,
`final_summary.membrane.{vertices, volume_shrink_fraction, area_drift_fraction, clamp_hits}` and
`final_summary.shrinking_pressure_bias`; `efflux_snapshot.particles[].z` (the efflux transport
operator now carries `z`/`rvz`/`noise_z` → `set_rvz`/`d_z_dt`, comparison key
`efflux_v2_sphere:…`); `electrolysis_snapshot.sample_*_packets[].z` and `reaction_zone.z`;
`pascal_snapshot.wall_profile` is the mid-z column of the patch grid.

Viewer captures may select a documented physical-time excerpt by mapping the paired emitted
physical/playback clocks; selection must retain held frames and must not rewrite payload times.
An excerpt does **not** create temporal resolution. If documentation needs more dynamic states,
rerun a typed scenario with the required physical horizon and simulation-tick count. The lava-lamp
README run demonstrates this: at the default 333.15 K heater condition, 100 Geant4 ticks produce
101 unique frames over the complete 600 s horizon, then each ten-second GIF consumes 100 post-tick
states directly without optical flow or interpolation.
An independent 60 s horizon must match the first 60 s of a longer run at the same internal step; a
low-heater control must change
the emitted thermodynamic state without changing parcel IDs.
The reactive-foam scenarios reuse the same `material_frame` contract: `polyurethane_foam.js`
(tags `polyurethane_foam_scenario`/`polyurethane_foam_summary`) and `elephants_toothpaste.js`
(tags `elephants_toothpaste_scenario`/`elephants_toothpaste_summary`) emit persistent-parcel
frames whose per-frame `render_surface.sigma_mm` tracks the emergent parcel spacing
(`positions_unmodified` stays true). `polyurethane_foam.js` is integrated by the shared
bonded-parcel foam solver
([`js/trech_foam_solver.js`](../../js/trech_foam_solver.js)) —
the toothpaste port is deferred (see `ROADMAP.md`) — so its frames additionally report the
**network and gravity state**: `counts` carries
`bonds_intact`/`bonds_broken`, `connected_components`, `detached_parcels` and
`parcels_on_ground`/`parcels_on_tray` (a detached parcel counts as fallen only once it is down on
the table AND outside the vessel footprint), while `physics_state` carries the emergent reaction
state (conversions or remaining peroxide, core/skin temperature, trapped/escaped gas, rigidity or
drainage), the body's own `foam_top_mm`/`lather_max_radius_mm` (excluding debris, with
`debris_top_mm` beside it), the `lean_deg`/`lean_offset_mm` least-squares tilt of the body axis,
and the per-frame motion distribution (`body_median_/body_p95_displacement_since_prior_emit_mm`),
whose collapse relative to its own peak is how "it cured rigid" is measured. Both summaries carry
the declared recipe, the precision axes, the Geant4 probe facts, the inferred coefficients, PubChem
structure identity (CID/SMILES/formula only), the emergent milestones and the run-end validation
flags; the polyurethane summary adds `conditions.gravity_scale` and the gravity consequences, and
its `gravity_scale=0` control run is compared against by the validation case, so
lean/cracking/falling are shown to be caused by gravity rather than scripted.
It also carries:

- `chemistry_inference`: `source` (`reference` or `operator`), whether the rate law was authored,
  operator model/teacher/`measured:false`, declared state fields, honest parcel-step inference and
  out-of-domain counts/fraction, and the final aggregated operator stage trace.
- `operator_vs_reference`: the stable `trech_operator_reference_pair_v1` comparison key,
  distilled-teacher honesty fields, promotion tolerances, comparable observer observables and a
  normalized trust record. Current consumers are polyurethane chemistry, the discrete H2O cycle,
  and efflux transport/crossing. Their generic pair cases compare reference/operator runs and
  enforce gaps, contextual selection, scale/domain/holdout trust, missing/starved/OOD state and
  exact run-level inference accounting.
- `mechanics_inference` and `mechanics_operator_vs_reference`: the experimental local
  creep/drag/strength candidate's source, `measured:false`, promotion status, teacher, stage trace
  and exact inference counts; the pair uses the same schema with chemistry/gravity/temperature/
  precision held fixed and seven mechanical observer gaps. `mechanics_source=reference` remains
  the default because full-run candidate gaps fail. The explicit `foam-mechanics-candidate`
  validation suite grades these pairs without changing the promoted-default suite.
- `operator_sample` (opt-in training sideband): scalar shared coefficients plus `dt` and an
  expanded `samples[]` list. Each sample carries all eight pre-step state inputs, `reactivity` /
  `exposure`, six observed rates, and the post-step `set_rigidity` /
  `set_inverse_relative_viscosity` assignments. Regular striding bounds the payload; actual
  reactivity/exposure boundary parcels extend the measured hull to the live population.

Hook `ctx.event` payloads are available for event callbacks. On `onEventEnd`,
the object includes Geant4 event metrics that scenarios can use for
simulation-driven inference: `edepMeV`, `totalTrackLengthMm`, `totalStepCount`,
`totalTrackCount`, `opticalPhotonSteps`, `opticalPhotonTracks`, and
`opticalPhotonTrackLengthMm`.

`TRECH_PUBCHEM(name)` is a JS runtime helper, not an output record. It reads a
PubChem JSON cache from `TRECH_PUBCHEM_CACHE_DIR` first, then the legacy
`data/pubchem` cache, so validation can fetch PubChem records into build-local
directories without committing them.

Example:

```json
{"phase":"hook_emit","hook":"onStep","event_id":7,"step_index":3,"tag":"step","payload":{"edep":0.25,"len":1.5}}
```

#Cascade summaries from Briggs–Rauscher, polyurethane, elephant's toothpaste, the lava lamp and
the water/n-pentane beaker include `cascade.outputUncertainty` and
`cascade.measuredUncertaintyFraction`. Each map entry holds the final producing model's RMSE,
marginal interval fields, or `null` when unavailable. The beaker also exposes the evaporated
fraction's entry directly as `evaporation.fraction_uncertainty`. See the
[cascade hook contract](scenario_hooks.md) for details.

## Statistical domain discovery emits

With `--param detect_domains=true`, the glass furnace and lava lamp each emit a
`domain_discovery` record per output frame. Its `payload.frame` starts at 1 for the furnace and
0 for the lamp. `payload.report.groups[]` holds `{parent, path, elements}` and
`payload.report.elementGroups[]` holds an index into those groups for each input row (or `null` for
a non-finite row). The furnace records `payload.features` from immediately before the frame's
last thermal update and, when thermal routing ran, `payload.parents` aligned to those features.
The lava-lamp record uses the co-emitted `material_frame.positions_mm` in parcel order and
records `method` and `shared_distance_scale`. Its `lineage[]` aligns with the report's groups.
Each entry carries a persistent `id` and sorted `predecessors[]` with prior IDs and overlap
`elements`. An ID continues when the overlap is a strict majority of both groups and both
belong to the same parent. Density residuals carry a null ID. Lineage refers to the fixed parcel
population of one run. See the [hook contract](scenario_hooks.md#ctxdetectdomains).

## Response-domain learning emits

With `--param learn_domains=...` the glass furnace, the lava lamp and the efflux test scenario
(operator physics), each with `learn`, `evaluate` and `deploy`, emit `domain_learning` records.
Efflux `deploy` (frozen learner drives the transport) emits one with `samples` every 500 ticks;
its `efflux_summary.domain_learning.shadow` holds `calls`, `element_steps`, `applied`,
`untouched`, `extrapolated`, `rmse` and `max_abs` (`position`, `velocity`: learner minus the
shadow operator per component and particle-step) and `rmse_by_third`, and
`efflux_summary.inference.transport_driver` is `"learned_domains"`. The furnace emits one per tick (last thermal sub-step); in `learn` it also emits
`domain_learning_chemistry` per tick (learner `furnace_chemistry`, targets `p_<channel>`, the
chemistry operator's step odds from `ctx.react` `report_hazards`), and its
`glass_furnace_summary.domain_learning.chemistry` holds the same totals as `.online`. In `deploy`
with a `chemistry_learner_model` (2026-12-10) the frozen chemistry learner drives the draws, and
`domain_learning.drives` names each law's driver (`thermal`, `chemistry`: `"learned_domains"`,
`"learned_domains (trust-gated)"` or `"declared_operator"`); `domain_learning.chemistry_shadow`
holds `calls`, `claimed_cell_steps`, `driven_cell_steps`, `withheld_cell_steps`,
`driven_fraction`, `clamped`, `renormalized`, per-channel `rmse`, `mean_signed` and `max_abs`
(drawn odds minus the operator's odds of the same call), `rmse_by_third`,
`mean_signed_by_third`, `expected_firings` (`learned`, `operator_expected`: each law's odds
summed) and `signed_error`. A `signed_error` object (since 2026-12-23) is the mean signed error of a
whole run with its uncertainty: `mean` and `standard_error` per target, `calls`, `rows` and
`batches`. The standard error comes from the spread of 20 contiguous batches of calls, because
successive calls repeat almost the same cells and their errors are not independent; it is null
with fewer than two graded batches. `domain_learning.shadow` (thermal) is `null` unless a thermal law is deployed. Every
furnace summary also carries `trajectory` {`glass_units`, `released_co2`,
`mean_temperature_k`}: one value per output tick, for paired-run comparison. The lamp one
per frame and efflux every 50 ticks. Each payload holds `learner`, `call`, `time`, `frozen`,
`features`, `targets`, `scored`, `extrapolated`, `seconds`, `metrics` (`routed_rmse`,
`pooled_rmse`, `interval_coverage`, the share of graded rows within ±1.96 `predictionStd`, and
since 2026-12-23 `routed_mean_error`, the mean of prediction minus outcome, per target for this call), `events[]`, learner-level `tendencies`, `capacity`,
`budget` and `domains[]`. Each domain carries `{id, predecessors, born, depth, elements,
buffer_rows, effective_rows, model, feature_min, feature_max, value_at_mean, sensitivity
(targets × features, raw units), error_rmse, residual_std, extinction_eta, tendencies}`.
Per-call domain tendencies keep `elements`, `error` and significant trends; the final record
keeps all of them. `agreement` compares the learned domains with a scenario label applied
afterwards (furnace material class, lamp molten/solid, efflux cleared/permeant/retained):
`contingency`, `purity`, `inverse_purity` and adjusted Rand index `ari`. `samples` holds the
first rows' features, predictions and domains for NumPy parity replay
(`trech_torch.domain_learner replay`). The final call of a learning run adds `state`
(`trech_domain_learner_v1`) with reservoir rows; these runs raise `maxEmitPayloadBytes` to 256 MiB.

The scenario summary (`glass_furnace_summary`, `lava_lamp_summary`, `efflux_summary`) gains
`domain_learning`: `mode`, `learner_state`, `online` (calls, rows graded, run-level
`routed_rmse`/`pooled_rmse`/`gain`, `steady` (the same after the first tenth of calls, plus
`signed_error`, see below),
`interval_coverage_1_96`, event
counts, learner seconds, run-level `agreement`). The furnace `deploy` mode adds `shadow`: per
element-step RMSE and maximum absolute difference of temperature and melt fraction between the
learned update and the operator applied to a copy, untouched and extrapolated counts, and the
mean signed temperature error (learned minus operator) by cell material
(`mean_signed_error_by_kind`, also melt fraction), by third of the run
(`mean_signed_temperature_error_by_third`) and by the learner domain that predicted the cell
(`mean_signed_temperature_error_by_domain`, with element-steps and the materials it held). The
learned update drives a field only on cells whose operator rates that field (the glass operator
rates temperature only).

The lava lamp's `deploy` mode emits a `domain_learning` record with `samples` every tenth frame and
on the last one. `lava_lamp_summary.domain_learning.shadow` holds `calls`, `element_steps`,
`applied`, `untouched`, `extrapolated`, `interval_s`, `rmse` and `max_abs` (`temperature_k`,
`z_mm`: learned minus the authored step laws from the same state, per parcel and output frame),
`rate_rmse` (the same divided by the interval: `heating_k_per_s`, `mean_vz_mm_s`), `mean_signed`,
`rmse_by_third` (with `element_steps`, `handed_back` and signed means; the RMSE covers the
parcel-frames the learner drove) and `unbalanced_carrier_heat_k` (the carrier-equivalent heat the
learned temperatures added beyond the authored exchange, summed over the run). `trust_gate` is
`"withhold_extrapolated"` (default) or `"none"`. `handed_back` counts the parcel-frames whose
predictions the engine withheld, which kept the authored response, and `learned_share` is
`applied / element_steps`. `lava_lamp_summary.parcel_response_driver` is `"learned_domains"`; both fields are
absent in the other modes.

## Engine field-evolution emits

Validation companions that declare a field to [`ctx.evolveField`](scenario_hooks.md#engine-field-evolution)
emit one `field_evolution` record per call (scenarios themselves never declare fields):

- `lava_lamp.validation.js` declares the lamp's carrier column, once per output frame from frame 0;
- `glass_from_sand.validation.js` declares the furnace's charge temperature, once per tick from
  tick 0.

Each scenario has an `engine_field_evolution` parameter (default `true`); `false` emits none. The
normal-path emits are byte-identical either way, which CTest `trech_field_evolution_invariant`
checks on short runs of both scenarios. The payload is the engine result (`time_s`,
`call`, `graded`, `reference_kind` (null on an ungraded call), `field`, `selection`, `methods`, `arbitrated_rmse`, `oracle_rmse`,
`arbitration`, `self_consistency` when the convective lattice runs) plus the scenario's labels:

- `scenario`, `frame` (lamp) or `tick` (furnace), and `feeds_back: false`;
- `reference_role`: what the reference is (both are validation teachers);
- `property_sources`.

With `export_field_state=true`, only the final record includes `payload.state`. This
`trech_field_evolution_v1` object omits training rows. Its arbiter error learners and learned
operator include `gram_inverse` on fitted leaves and pooled laws. This flat row-major matrix
is the inverse of the regularised weighted Gram matrix over the active basis (affine or full).
A legacy state without it uses average uncertainty and skips leverage abstention until refit.
Use the [frozen replay recipe](field_evolution.md#grade-a-frozen-state-at-another-temperature)
to grade this state at a second temperature.

With `record_field_arbitration=true` (since 2026-12-23), every record includes
`arbitration_record` (`trech_arbitration_record_v1`), what the engine's `MethodArbiter` saw and
chose on that call:

- `options`, `time`, `count` (cells), `ranks` (false on a call with no elapsed interval);
- `features`, `predictions` (one per cell and method), `reference` (or null), `scale`,
  `last_error` (each method's error at each cell over the last graded interval, or null) and
  `mean_error` (the decayed geometric mean of its graded errors there, or null), as flat
  row-major arrays where `null` means none and `"inf"`/`"-inf"` are infinities;
- the result: `selection` (-1 for none), `policy`, `leader`, and per cell the flags `learned`,
  `unseen`, `by_last_error` (decided by the methods' own errors), `by_near_law` and `by_trusted`
  (an unseen cell decided by a method that beat the median while learning. Records of 2026-12-24
  call it `by_leader`, when only the leader could; older ones lack it, which reads as 0);
- `error_reading`: `"last"` or `"mean"`, which of the two own errors the call decided by. A record
  from before the second reading has neither `mean_error` nor `error_reading` and is read as `last`.

The final record adds `summary`:

- `calls`, `graded_cells`, `common_elements`, `registered_methods` and `context_features`;
- `reference_kind` (`teacher` for both companions; also `analytic`, `measured`, `geant4` or
  `unlabelled`), `independent_anchor` (true only for `analytic`, `measured` and `geant4`) and, for
  a teacher, `grading_note`. Every `rmse` in the summary is against that reference, so a
  teacher-graded figure measures how well a method reproduces the scenario's own output, not
  physical accuracy (since 2026-12-03);
- per method: `rmse` on the cells it predicted, `rmse_common` on the cells every method
  predicted, `coverage`, `selected_share`, family and method numerics. An excluded method has
  `available: false` and `reason`;
- `best_single_method` (on common cells), `arbitrated_rmse`, `arbitrated_rmse_learned` and
  `oracle_rmse`;
- `learned_selection_share` and `learned_policy_share`; where used, `unseen_context_share`,
  `last_error_selection_share` (cells decided by the methods' own errors there),
  `near_law_selection_share` (by the lowest predicted error among laws that are not remote) and
  `unseen_trusted_selection_share` (unseen cells decided by a method that beat the median while
  learning; `unseen_leader_selection_share` until 2026-12-25);
- `own_error_reading`: which [reading of the methods' own errors](field_evolution.md#two-readings-of-a-methods-own-errors)
  is `in_use` (`last` or `mean`), its decayed log-ratio `score` (positive: the mean has done better),
  `scored_calls` and `mean_calls` (calls the mean decided);
- `final_domains`: each method's error domains;
- `phases`: three consecutive windows with the same per-method figures;
- per method, in the summary and in each phase (since 2026-12-05): `arbitrated_rmse_own`, the
  arbitrated error on the cells that method predicted. Compare it with the method's `rmse` to see
  whether the arbitration beats a partial-coverage method on that method's own cells;
- a call over no elapsed interval (a field's first declaration) is graded and trains the error
  laws, but it does not rank the methods and is left out of the run totals and `phases` (since
  2026-12-05). The arbiter state's `options.evidence_calls` (default 2) is how many graded calls
  must separate the methods before evidence replaces the median prior; `distinguishing_calls`
  counts them. A state saved before 2026-12-05 restores with `evidence_calls: 1`;
- for `learned_operator`: `abstained_share` (cell predictions withheld, for any reason) and,
  since 2026-12-08, `leverage_abstained_share`, the part withheld only because the cell's
  leverage under its law's fit exceeded 1. Each step record's `methods.learned_operator` carries
  both for that call;
- for the convective lattice, the `twin` lattice and the `self_consistency_series`;
- for `neighbour_set_operator` (since 2026-12-04): `fitted`, `rows`, `weights` (one per
  `features` entry; null for a term the law does not use), `fit_rmse` (field units),
  `law_share`, `abstained_share`, `bounded_share` (predictions held inside the field's range),
  `wall_members`, `walls_not_represented` (declared faces it cannot attach to a cell, such as a
  cylinder's `side`) and `inferred_transport`: `diffusivity_at_offset_m2_s`, its slope and
  curvature per field unit about `field_offset`, `exchange_weight` and the
  `declared_diffusivity_m2_s` for comparison. Each step record's `methods.neighbour_set_operator`
  carries `law_share`, `abstained_share`, `bounded_share`, `rows` and `fit_rmse`;
- for `lattice_shallow_water` (since 2026-12-05, free-surface heights only): `lattice` with
  `cell_mm`, `shape` (nodes in x and y), `wet_nodes`, `uncovered_nodes` (nodes no declared cell
  covers), `dt_max_s`, `tau`, `tau_floor`, `tau_floor_applied`, `lattice_viscosity_m2_s`,
  `declared_viscosity_m2_s`, `gravity_m_s2`, `horizontal_acceleration_m_s2`,
  `wave_celerity_m_s`, `wave_courant`, `side_walls` (`free_slip` for a box,
  `no_slip_staircase` for a cylinder), `bed` and `longitudinal_viscosity_factor`; plus `steps`,
  `cell_steps`, `time_step_rescales` and `max_froude`. Each step record's entry carries
  `steps`, `dt_s`, `max_froude`, `rms_speed_m_s` and `volume_change` (relative to the start;
  nudges to the reference change it). Its arbitration descriptors are `froude` and
  `surface_slope`. The summary adds `quantity` when the field is not a scalar;
- for an offline field surrogate `surrogate:<stem>` (since 2026-12-05): `family: "surrogate"`,
  `model_path`, `model_id`, `sha256`, `network`, `inputs`, `target`, `domain_measured`,
  `abstained_share` (cells outside its training domain), `learns: false`, `holdout` when the
  checkpoint carries one, and `frozen` after a frozen warm start. Each step record's entry
  carries `abstained_share`;
- `field_surrogates` (only when `TRECH_FIELD_MODELS` is set): `variable`, `source` (the path
  list), `registered` (`name`, `path`, `sha256`) and `skipped` (`path`, `reason`).

A call made with `options.record_transitions` also carries `field_span` and `transitions` (rows of
the context drives, `interval_s`, `cell` and `d_field_span`; see
[scenario hooks](scenario_hooks.md#engine-field-evolution)). Neither companion asks for them today.

## Spectrum prediction emits

`spectrum_prediction.js` emits one `spectrum_prediction` per target. Fields: `kind`
(`atom`/`molecule`), `id`, `label` and `split` (`test` held out, `train` training member,
`unused`). `grid` carries `unit`, `start`, `stop`, `bins`, `centers` and `kind`. Alongside it:
`measured` (the dataset's declared representation of the NIST/PubChem measurement), `predicted`
(null when `inference` is `disabled_strict`/`unavailable`), `model`, `model_inputs` and `metrics`
(`rmse`, `cosine`, measured/predicted peak and `peak_error_nm`, computed in JS from the two
vectors). `stages[]` holds each `ctx.cascade` trace's model/scale/ran/inDomain/extrapolation/
outOfDomainInputs/starvedInputs/jointStarved/jointMeasured/holdoutR2/holdoutSamples, with
`element` for atomic stages. Molecules add `cid`, `formula`, `smiles`, `family`, `solvent`,
`solvent_class`, `measured_bands`, `atomic_pool` and `sources` (UV statement, reference, URL).
Atoms add `z`, `lines` and the PubChem/NIST source refs. When the atomic model takes Geant4
inputs, `geant4_atomic_inputs` reports what the atomic rung read from the run's live
`G4_<symbol>` probe: for an atom one object (`source`, `mean_excitation_energy_ev`,
`photoabs_barn` per `energies_ev`, `max_rel_diff_vs_training_catalog`), for a molecule one per
pooled element. Every record also has `display` hints (view companion) and `honesty`
(`geant4_trained:false`, `measured_labels:true`, `particle_derived_inputs`).
`spectrum_summary` pools metrics per exported model with split counts. Studio mode adds
`spectrum_model_report` (ranking, per-architecture CV/family-CV/test metrics, ablation, protocol).
Single targets add `spectrum_geant4_context` (material-probe density, electron density and mean
excitation energy for the same composition at a declared density; context, not a model input).
See [`spectrum_prediction.md`](../research/spectrum_prediction.md).

## trech_trace.jsonl

Written only when the [engine trace](engine_trace.md) is on (`--trace` or `TRECH_TRACE`), at
`<output>/trech_trace.jsonl` unless `--trace-file` names another path. It records observations
only and does not enter the config hash. Each `run_end` provenance record of a traced run
points at it through [`trace`](#trech_provenancejsonl). Each line is one record:

| Field | Type | Meaning |
| --- | --- | --- |
| `schema` | string | `trech_trace_v1`. |
| `seq` | integer | Order of writing within the file. With several Geant4 workers, the order across workers is not deterministic. |
| `level` | string | `info`, `debug`, `trace` or `summary`. |
| `cat` | string | Category: `trace`, `run`, `model`, `hook`, `scenario`, `authored`, `arbiter`, `formal`, an inference entry point (`predict`, `cascade`, `evolve`, `react`, `interact`, `lift`, `detectDomains`, `learnDomains`, `evolveField`), `geant4`, `geant4_track`, `geant4_step`, `torch`, `numpy`, `arch`, `python` or `summary`. |
| `host` | string | `python` on records written by `trech_torch.trace`; absent on engine records. |
| `msg` | string | A short description, the hook name, or the law name for `authored`. |
| `severity` | string | `warn` or `error` for script warnings (`TRECH_TRACE.warn/error`, `console.warn/error`); absent otherwise. |
| `hook`, `event`, `step` | string, integer, integer | The hook invocation that wrote the record (omitted outside a hook, or when not applicable). |
| `role` | string | `validation`, `reference`, `teacher` or `forced` when the record was written by code running under that [role](engine_trace.md#validation-and-reference-code-roles); absent on the scenario's own path. |
| `data` | object | The record's payload, described below. |

Payloads:

- `run` (`run start` / `lab start`): `determinism`, `inference_enabled`, `events`, `seed`,
  `hooks_registered`, `models_declared[{name,path,scale}]`, `models_loaded`,
  `unknown_config_keys`. An `error` record carries `what`.
- `model`: `{name, path, scale, loaded}`; `msg` is `model loaded` or `model missing: …`.
- `hook` (debug): `engine_calls`, `engine_backed_calls`, `authored_reports`, `emits`,
  `emits_dropped`, `emit_tags{tag:count}`, `predict_count`, `out_of_domain`,
  `emits_backed_by_engine`.
- inference categories (trace): `outcome` (see the
  [attribution outcomes](engine_trace.md#attribution-outcomes)), `mode`, `name` (model name for
  `ctx.predict`), `args` and `result` digests. A digest keeps scalars, shortens strings to 160
  characters and arrays to 8 items, and stops at depth 3 and about 2 KB.
- `arbiter`: per step (debug) `call`, `methods`, `policy`, `leader`, `elements`,
  `selected{method:count}`, `selected_from_learned_errors`, `unpredicted`, `graded`, `frozen`,
  and when graded `arbitrated_rmse`, `oracle_rmse`, `method_rmse`. A leader change (info) has
  `from`, `to`, `policy`, `methods`.
- `formal` (info, once per built lattice): message `lattice law hypotheses checked`, or
  `lattice law hypothesis failed` with `severity: "warn"` (printed on stderr even when the trace is
  off); `cells`, `flow` and `scalar` (velocity-set names, `""` when absent) and `checks`, one
  `LawCheck` record each (`law`, `lean_declaration`, `lean_status`, `kind`, `samples`,
  `violations`, `max_abs_error`, `tolerance`, `passed`, `detail`). A lattice with moving walls or
  Dirichlet links passes its streaming check with a `detail` saying it is not conservative by design.
- `scenario`: the `data` passed to `ctx.log` / `TRECH_LOG`; `authored`: the `detail`.
- `geant4`, `geant4_track`, `geant4_step`, `torch` and the Python categories: see the
  [engine trace guide](engine_trace.md#geant4-what-was-simulated-and-how) for each record. Records
  copied from a Python worker carry `data.origin: "python"`.
- `script`, `console` and channel categories (`TRECH_TRACE.channel(name)`): the `data` passed.
  A span record has `{span, duration_ms, data?}`.
- `summary`, `batch attribution summary` (one per Geant4 run, written at its end): the same
  sections as the run summary, counted since the previous batch summary (the first batch also
  covers configuration and `onInit`), plus `batch` (1, 2, …) and `run_id`. `models` stays
  session-wide; `suppressed_records` appears only in the run summary.
- `summary`, `run attribution summary` (always the last line): `batches` (when any batch ended) and `totals{calls, engine_backed, emits,
  emits_without_inference, authored_reports, <outcome>...}`, `calls{<call>:{<outcome>:n,
  total}}`, `hooks{<hook>:{invocations, invocations_with_engine, engine_calls,
  engine_backed_calls, emits, emits_without_inference}}`, `authored{<law>:n}`,
  `models{<name>:"loaded"|"missing"}`, `models_missing` when any, `suppressed_records` when a
  category reached its cap, `counters{<channel>.<name>:n}` when a script counted,
  `roles{<role>:{calls{<call>:{<outcome>:n}}, authored{<law>:n}, totals{calls, engine_backed,
  authored_reports}}}` plus `totals.role_calls` and `totals.role_authored_reports` when code ran
  under a role (those are not in the other counts), `tallies{<section>:{<key>:n}}` (Geant4:
  `geant4.events`, `geant4.steps_by_process`, `geant4.edep_mev_by_process`,
  `geant4.tracks_by_particle`, `geant4.tracks_by_creator`, `geant4.steps_by_volume`; Torch:
  `torch.forwards_by_model`, `torch.forward_failures_by_model`, `torch.train_steps_by_learner`,
  `torch.train_bursts_by_learner`, and from Python workers also `torch.exports_by_format`,
  `torch.candidates_by_stop_reason`, `numpy.fits_by_kind`, `numpy.arrays_by_name`), and a
  plain-language `verdict`.

## trech_event_scores.jsonl

When event stratification is enabled (`stratify.enable: true`), each event emits
an `event_end` record with per-event scoring summaries. In strict runs with multiple Geant4
workers, event scores, event features and resimulation candidates are appended in ascending
event ID within each run or lab batch.

- `phase` (string): `"event_end"`.
- `event_id` (number): Geant4 event ID.
- `total_edep_mev` (number): total energy deposit (MeV) for the event.
- `optical_photon_tracks` (number): number of optical photon tracks created.
- `optical_photon_steps` (number): number of optical photon steps recorded.
- `optical_photon_track_length_mm` (number): total optical photon track length (mm).
- `total_track_length_mm` (number): total track length across all tracks (mm).
- `total_step_count` (number): total step count across all tracks.
- `total_track_count` (number): total track count.
- `optics_enabled` (boolean): whether optical physics was enabled.
- `stratification` (object):
  - `enabled` (boolean): whether stratification was enabled.
  - `label` (string): `"predictable"`, `"exceptional"`, or `"unclassified"` (defaults; configurable via `stratify.label*`).
  - `reason` (string): short reason tag when exceptional, or empty.
  - `source` (string): `"thresholds"`, `"model"`, or `"disabled"`.
  - `exceptional` (boolean): whether the event is classified as exceptional.
  - `low_confidence_inference` (boolean): whether an enabled inference resim policy triggered in this event's `onEventEnd` hook.
  - `inference_out_of_domain_count` (number): out-of-domain predictions this event's `onEventEnd` hook made.
  - `inference_starved_count` (number, conditional): evaluations with per-feature or joint starvation (union, once per evaluation).
  - `inference_scale_mismatch_count` (number, conditional): evaluations at an off-trained scale band.
  - `inference_resim_reasons` (array of strings, conditional): every enabled triggering inference reason, ordered hull/starvation/band; empty when no inference policy triggered.

The last three fields appear only when `stratify.resimOnStarvation` or
`stratify.resimOnScaleMismatch` is enabled, preserving legacy event bytes otherwise. Counts
include all five inference APIs, inherited cascade evidence, and local batched-operator checks.
They are independent and may overlap; neither starvation nor band mismatch increments hull OOD.
Strict inference contributes zero. Other callbacks are outside this policy's scope.

Example:

```json
{"phase":"event_end","event_id":0,"total_edep_mev":0.12,"total_track_length_mm":14.2,"total_step_count":120,"total_track_count":8,"optical_photon_tracks":3,"optical_photon_steps":42,"optical_photon_track_length_mm":5.6,"optics_enabled":true,"stratification":{"enabled":true,"label":"predictable","reason":"","source":"thresholds","exceptional":false,"low_confidence_inference":false,"inference_out_of_domain_count":0}}
```

## trech_event_features.jsonl

When `stratify.dumpFeatures` is enabled, each event emits an `event_features`
record with the raw feature set and labels useful for offline training.

- `phase` (string): `"event_features"`.
- `event_id` (number): Geant4 event ID.
- `features` (object): feature values keyed by name.
- `label` (string): stratification label.
- `exceptional` (boolean): whether the event is exceptional.
- `source` (string): stratifier source (`thresholds`, `model`, `disabled`).

Example:

```json
{"phase":"event_features","event_id":0,"features":{"total_edep_mev":0.12,"total_track_length_mm":14.2,"total_step_count":120,"total_track_count":8,"optical_photon_steps":42,"optical_photon_tracks":3,"optical_photon_track_length_mm":5.6},"label":"predictable","exceptional":false,"source":"thresholds"}
```

TorchScript feature schema: `FeaturePipeline::kSchemaId` is `trech_event_features_v1`, and the ordered vector matches `FeaturePipeline::FeatureNames()`:
`total_edep_mev`, `total_track_length_mm`, `total_step_count`, `total_track_count`, `optical_photon_steps`, `optical_photon_tracks`, `optical_photon_track_length_mm`.

### Run-level fields added with the viz / optics-derive / engine extensions

- `primaries_emitted` (number): primary-particle count emitted across the run (sum across events of vertex × particle count).
- `primaries_transmitted` (number): primaries that exited the world via `fWorldBoundary`.
- `primaries_absorbed` (number): primaries killed inside the world (any other StopAndKill status).
- `primaries_uncollided` (number): primaries that exited the world having undergone **no discrete interaction** (only pure transport steps) — the uncollided beam. This is the Monte-Carlo counterpart of the Beer-Lambert `exp(-mu*x)` analytic prediction.
- `primaries_transmitted_fraction` (number): `primaries_transmitted / primaries_emitted` (0 when no primaries).
- `primaries_uncollided_fraction` (number): `primaries_uncollided / primaries_emitted` (0 when no primaries).
- `primary_track_length_total_mm` / `primary_mean_track_length_mm` (number): summed and per-primary mean path length of primary (`parentID == 0`) tracks — the Monte-Carlo counterpart of the `csda_range` analytic check (meaningful when primaries stop inside the geometry).
- `primaries_first_interaction` (number): primaries that had at least one discrete (non-transport) interaction. `primaries_photoelectric_first` / `primaries_photoelectric_first_fraction`: those whose first discrete interaction was photoelectric, and their share — the counterpart of the `photo_fraction` check. The sub-process is read through `G4GammaGeneralProcess` by EM subtype.
- `primaries_compton_first` (number): primaries whose first discrete interaction was a Compton scatter. `primaries_compton_first_mean_transfer_fraction`, `primaries_compton_first_transfer_fraction_stderr`, `primaries_compton_first_max_transfer_fraction`: mean, standard error and maximum of the energy fraction `(E - E')/E` handed to the electron, from the primary photon's pre/post-step kinetic energy (0 when no Compton first interactions) — the counterpart of the `compton_energy_transfer` check. Always emitted, like the other primary tallies.
- `primaries_compton_first_mean_cos_theta` / `primaries_compton_first_cos_theta_stderr` (number): mean and standard error of the scattered photon's `cos θ` for first-Compton primaries, from the pre/post momentum **direction** (independent of the energy reading). `primaries_compton_first_max_kinematic_residual` (number): the largest `|E'/E − 1/(1+ε(1−cos θ))|` over those scatters — the free-electron energy-angle closure (≈1e-16 for `G4KleinNishinaCompton`; a Doppler-broadened bound-electron model would make it non-zero). All 0 when no Compton first interactions; always emitted.
- `primaries_pair_first` (number) / `primaries_pair_first_fraction` (number): primaries whose first discrete interaction was a gamma conversion (`fGammaConversion`, read through `G4GammaGeneralProcess`), and their share of `primaries_first_interaction` — the counterpart of the `pair_fraction` check. Always emitted (0 below the 1.022 MeV threshold).
- `primaries_photonuclear_first` (number) / `primaries_photonuclear_first_fraction` (number): primaries whose first interaction was photonuclear absorption (`fHadronInelastic`, the gamma inelastic process selected inside `G4GammaGeneralProcess`), and their share of `primaries_first_interaction` — the counterpart of the `photonuclear_fraction` check. Always emitted (0 below the material's photonuclear thresholds).
- `photonuclear_final_state` (object, optional) / `photoneutrons_per_primary` (number, optional): present only when a primary photon's first photonuclear absorption was analysed. For each such absorption the stepping action infers the target `(A, Z)` from baryon-number/charge conservation of the products, takes its ground-state mass from `G4NucleiProperties`, and records: `absorptions`, `target_unmatched` (inferred target not an isotope of the step material), product counts `neutrons`/`protons`/`alphas`/`gammas`/`others` and the per-absorption `neutrons_per_absorption`/`protons_per_absorption`/`alphas_per_absorption`, `neutron_multiplicity_histogram` (absorptions with 0, 1, 2, ≥3 neutrons), `neutron_max_kinetic_mev`, the four-momentum closure `energy_closure_mean` / `energy_closure_abs_max` (`(E + M − ΣE_out − edep)/E`) and `momentum_closure_max` (`|p_γ − Σp|/E`), and the two-body edge test `edge_tested` / `edge_excess_max` (max over baryonic ejectiles of `(T − T_max(γ + A → x + R_ground))/E`, a closed channel counting `T/E`; null when nothing was tested). `photoneutrons_per_primary` divides `neutrons` by the emitted primaries.
- `analytic_checks` (array, optional): present when `analytic.enable` with checks configured. Each entry pairs a **classical-formula prediction** (computed from Geant4's own particle-level data) with this run's **Monte-Carlo statistical** tally. Fields: `type`, `label`, `available`, `formula`, `note`, `particle`, `material`, `energy_mev`, `path_length_mm`, `measured_field`, `classical_predicted` (the closed-form expected value), `geant4_measured` (the run's measured value for `measured_field`), `delta`, `relative_error`, `tolerance_rel`, `within_tolerance`. For `type == "beer_lambert"` it also carries the attenuation breakdown `mu_total_per_mm`, `mu_photoelectric_per_mm`, `mu_compton_per_mm`, `mu_rayleigh_per_mm`, `mu_pair_per_mm`, `mu_photonuclear_per_mm`, `mean_free_path_mm`. For gamma probes every photon `mu_total_per_mm` includes `mu_photonuclear_per_mm`, the registered gamma inelastic cross section from `G4HadronicProcessStore` (exactly 0 below the photonuclear thresholds, so low-energy totals are unchanged). `csda_range` adds `csda_range_mm`, `stopping_power_mev_per_mm` and primary emitted/absorbed/transmitted counts; `photo_fraction` adds the `mu_*_per_mm` breakdown plus `primaries_first_interaction` and `primaries_photoelectric_first`. `compton_energy_transfer` (free-electron Klein-Nishina `<T>/E = sigma_tr/sigma`, eps = E/m_e c² from CLHEP) adds `mu_total_per_mm`, `mu_compton_per_mm`, `klein_nishina_mean_transfer_fraction`, `compton_edge_fraction` (`2eps/(1+2eps)`), `primaries_first_interaction`, `primaries_compton_first`, `measured_stderr`, `z_score` (`delta / measured_stderr`) and `measured_max_transfer_fraction`, plus the binned spectrum shape: `transfer_histogram_bins` (20), `klein_nishina_bin_probabilities` (array, KN probability of `u = T/T_max` per equal-width bin), `measured_transfer_histogram` (array of first-Compton counts per bin), `transfer_histogram_entries`, `transfer_histogram_chi2` (Pearson χ², adjacent bins pooled until the expected count is ≥ 5; a trailing remainder below 5 merges into the previous cell) and `transfer_histogram_dof` (pooled bins − 1). The angular distribution adds `klein_nishina_mean_cos_theta`, `measured_mean_cos_theta`, `measured_cos_theta_stderr`, `cos_theta_z_score`, `measured_max_kinematic_residual`, `energy_balance_samples` (first Compton scatters whose energy balance was read) and `measured_max_energy_balance_residual` (largest `|E − E′ − ΣT_secondary − deposit|` over the step's largest energy term, from Geant4's own step record; see [formal laws](formal_laws.md#the-first-law-pairs)), `momentum_balance_samples` (scatters whose products are all tracks) and `measured_max_momentum_balance_residual` (largest per-component `|p − p′ − Σp_secondary|` over the largest momentum magnitude), `cos_theta_histogram_bins` (20 equal-width bins over `cos θ ∈ [−1, 1]`, bin 0 = back-scatter), `klein_nishina_cos_theta_bin_probabilities`, `measured_cos_theta_histogram`, `cos_theta_histogram_entries`, `cos_theta_histogram_chi2` and `cos_theta_histogram_dof` (same pooling). `pair_fraction` (`sigma_conv / sigma_total`) adds the `mu_*_per_mm` breakdown, `pair_threshold_mev` (`2 m_e c²` from CLHEP), `below_pair_threshold`, `primaries_first_interaction`, `primaries_pair_first`, `primaries_photonuclear_first`, `binomial_sigma` (`sqrt(p(1-p)/n_first)` under the prediction) and `z_score`. `photonuclear_fraction` (`sigma_pn / sigma_total`, measured field `primaries_photonuclear_first_fraction`) adds the same `mu_*_per_mm` breakdown, `primaries_first_interaction`, `primaries_pair_first`, `primaries_photonuclear_first`, `binomial_sigma` and `z_score`, plus final-state references from Geant4's nuclear mass table (`G4NucleiProperties`): `photoneutron_threshold_mev` (lowest `(γ,n)` threshold over the material's isotopes), `below_photoneutron_threshold`, `neutron_edge_mev` (largest two-body neutron edge at the probe energy) and `photoneutron_channels` (array of `{target, abundance, threshold_mev, open, neutron_edge_mev}` per isotope), and — when at least one first photonuclear absorption was analysed — `final_state` (same object as the top-level `photonuclear_final_state`). For any check whose `classical_predicted` is exactly zero (pair production below threshold, or no photonuclear cross section), `within_tolerance` requires `geant4_measured` to be exactly zero, since a relative error is undefined.
- `analytic_checks_within_tolerance` (boolean, optional): true when every available analytic check is within its relative tolerance.
- `precision_profile` (string, optional) / `precision_note` (string, optional) / `precision_axes` (array[object], optional): the run's **precision profile** and the concrete axes it moved. Present only when the scenario declares a profile (`config.precision`). TRECH deliberately publishes no single "quality" number — a Geant4 event, an MD step, a PBF particle, a chemistry tick and a replay frame are different knobs — so each axis carries `name`, physics-agnostic `role` (`spatial`/`temporal`/`output`/`statistical`/`representation`), the scenario `control` it drives, `unit`, resolved `value`, the `baseline_value` at the `balanced` rung, `representation_only` (display-only: it changes no simulated state) and `overridden` (an explicit control value beat the profile, which is why the profile then reports `custom`). The profile *ladder* lives in scenario JS (`helpers.precision`), because only the scenario knows what refining its own axis means; the engine owns the vocabulary and the reporting.
- `event_feature_stats` (object): per-event-feature running moments produced by `OnlineEventStats`. Each key matches a `FeaturePipeline::FeatureNames()` entry; each value carries `{count, mean, variance, stddev, min, max}`.
- `viz_enabled`, `viz_trajectories`, `viz_segments`, `viz_dropped`, `viz_capped`: viz recorder bookkeeping (only present when `viz.enable`). `viz_segments` counts recorded polyline points. `viz_dropped` counts submitted points belonging to tracks excluded by the trajectory cap. `viz_capped` counts retained tracks truncated by the point cap.

## trech_viz_scene.json

Emitted at run-start when `viz.enable: true` — or when a run is captured with the observation-only
CLI override `trech run … --viz` (recorder on, scenario's own `includeNonOptical`) / `--viz-all`
(also non-optical particles) / `--viz-max-trajectories N`. A capture never alters transport, but
the captured run's `config_json` (and hash) honestly records `viz` as enabled. Single JSON document (not JSONL). Lets a viewer reconstruct geometry, beams, and per-material derived optics without needing to read the engine config.

Top-level fields:

- `schema` (string): `"trech_viz_scene_v1"`.
- `seed` (number), `n_events` (number), `determinism_mode` (string): run metadata.
- `world` (object): `{size_mm, material, temperature_k, pressure_atm}`.
- `medium` (object, optional): `{size_mm, material}` when `detector.mediumBoxMm > 0`.
- `volumes` (array[object]): each entry includes `name`, `material`, `parent`, `position_mm`, `rotation_deg`, `shape{type, size_mm, outer_radius_mm, inner_radius_mm, length_mm}`, `tags`, `score_edep`. The `tags` list is the visualization channel: `viz_emitter` / `viz_forced_white` make a volume render with a forced look in `tools/viz/`; everything else takes its color and opacity from `derived_optics`.
- `materials` (array[object]): config-level composition `{name, smiles?, density_gcm3, components[]}`. Each component carries `material` and `fraction` (empty and `0` for an element component), plus `element`, `atoms` and `massNumber` when the config declares them (since 2026-11-26; older scenes omit them, so a viewer that needs the exact composition reads the recorded `config_json`).
- `derived_optics` (array[object], present when `optics.derive.enable`): per-material derived optical constants. Each entry:
  - `material_name` (string), `config_material_key` (string), `density_gcm3` (number), `mean_molar_mass_g_per_mol` (number), `number_density_per_cm3` (number).
  - `mean_refractive_index`, `mean_absorption_length_mm`, `mean_scatter_length_mm` (numbers): scalar reporting fields across the visible band.
  - `display_rgb` (array[3]): relative visible-transmission RGB hint for the viewer, normalized
    against the same spectral integrator under flat transmission so a clear flat spectrum is
    neutral `[1,1,1]`; absolute brightness is not a material colour.
  - `available` (boolean), `note` (string): provenance/diagnostic.
  - `samples` (array[object], when `optics.derive.writeSpectrum`): visible-band spectrum, each entry `{energy_ev, wavelength_nm, refractive_index, extinction_k, absorption_length_mm, scatter_length_mm, mu_abs_per_mm, mu_scat_per_mm}`.
  - `learned_index` (object, when `optics.derive.surrogateModelPath` names a refraction model and the run is predictive): `{used, wavelength_nm, extractor_refractive_index, reason, refractive_index?, standard_error?}`. `used: true` means `samples` and `mean_refractive_index` were scaled to the learned index at `wavelength_nm`; `false` means they are the extractor's, and `reason` says why. `refractive_index` and `standard_error` are the model's own values, absent when it could not evaluate the material. Hooks see the same object on `ctx.optics`.
  - `reference_deltas` (array[object], when validation refs are supplied; since 2026-12-26 computed after any learned index is applied): each entry compares the derived value at the closest sample energy to the reference (`refractive_index_delta` = derived − reference). The reference values are logged only — never used in transport.
- `beams` (array[object]): `{name?, particle, energy_mev, energy_ev, direction[3], active}`.
- `viz` (object): the sampling parameters used (`max_trajectories`, `sample_every_nth`, `max_segments_per_trajectory`, `include_non_optical`, `trajectories_path`).

## trech_viz_trajectories.jsonl

One JSON object per sampled trajectory; written at run end when `viz.enable: true` (or a `--viz`
capture). Sampling uses a seeded stride on `event_id * prime + track_id`. In strict runs with
multiple Geant4 workers, trajectories are written in ascending `(event_id, track_id)` order.
When the trajectory cap binds, these runs retain the first sampled identities in that order.
Serial, single-worker and predictive runs retain sampled tracks in arrival order.

- `phase` (string): `"trajectory"`.
- `event_id` (number): Geant4 event id.
- `track_id` (number): Geant4 track id within the event.
- `particle` (string): Geant4 particle name (e.g., `"opticalphoton"`).
- `capped` (boolean): true when `maxSegmentsPerTrajectory` truncated the polyline.
- `points` (array[object]): each entry `{x_mm, y_mm, z_mm, dx, dy, dz, energy_ev, time_ns, step_length_mm, volume?, material?, process?, interaction?}` — one record per recorded vertex. `volume` / `material` describe the medium of the **outgoing** segment from that point (the birth point uses its source medium). `process` is the Geant4 process that ended the incoming segment; `interaction` is the compact engine class: `emission` at birth, then `transport`, `boundary`, `world_boundary`, `scatter` (Rayleigh/Compton), or generic `interaction`. A viewer must not classify a geometric boundary bend as scattering. Optical photons additionally carry `boundary` on geometry-boundary points: the `G4OpBoundaryProcess` outcome (`refraction`, `reflection`, `total_internal_reflection`, `absorption`, `detection`), so a viewer can tell a reflected ray from a refracted one. The birth point's `energy_ev` is the emission (pre-step) kinetic energy, so the first step's energy loss is visible.

## Studio capture provenance sidecar

`trech_studio.capture` writes `<capture>.json` beside PNG/MP4/GIF artifacts. Its `precision`
object separates:

- `simulation`: MC event count, recorded trajectory/segment counts and caps/drops,
  medium/process label coverage/counts, binomial standard errors, and configured sampling limits;
- `representation`: playback source and exact hold/prefix policy, ribbon/sprite display choices,
  native mean segment length, frame/particle counts, output/internal raster sizes and supersampling.

The sidecar is the rendering-precision contract. Coordinates/times/RGBA are engine outputs;
ribbon width/alpha, sprite radius, air styling and raster choices are labelled representation.

## trech_resim_queue.jsonl

When `stratify.dumpResimQueue` is enabled, exceptional events are queued for
re-simulation. With `stratify.resimOnLowConfidence`, events whose `onEventEnd` inference ran
outside its model's trained domain are queued too (even when the feature-based stratifier labels
them predictable). Independent `stratify.resimOnStarvation` and
`stratify.resimOnScaleMismatch` opt into sparse-training and wrong-scale evidence respectively.
All require `stratify.enable` and inspect `onEventEnd` only. Queueing a candidate does not rerun it.

- `phase` (string): `"resim_candidate"`.
- `event_id` (number): Geant4 event ID.
- `label` (string): stratification label.
- `reason` (string): the stratifier's reason when feature-exceptional; otherwise the first enabled triggering inference cause in order `"inference_out_of_domain"`, `"inference_starved"`, `"inference_scale_mismatch"`.
- `source` (string): `"thresholds"`/`"model"`/`"disabled"` for a feature-exceptional event, or `"cascade_coverage"` when queued only by the coverage flag.
- `low_confidence_inference` (boolean): whether any enabled inference policy contributed to queuing this event.
- `inference_out_of_domain_count` (number): out-of-domain predictions this event's `onEventEnd` hook made.
- `inference_starved_count`, `inference_scale_mismatch_count`, `inference_resim_reasons`: same conditional fields and meanings as event `stratification` above. The reasons list retains all enabled inference causes even when a feature-exceptional reason takes precedence. An event is queued once.

Example (queued by the coverage flag, not the feature stratifier):

```json
{"phase":"resim_candidate","event_id":7,"label":"predictable","reason":"inference_out_of_domain","source":"cascade_coverage","low_confidence_inference":true,"inference_out_of_domain_count":2}
```

## Particle observer scenario emit

`particle_observer_cascade` emits one `observer_prediction` in `onRunStart`, before current-run
Monte Carlo events. Its payload schema is `trech_particle_observer_prediction_v1`:

- `material`, `mode`, `energy_kev`, `half_length_mm`, `full_length_mm`, `counts`, `atom_count`:
  declared composition-proxy and source/geometry context.
- `proxy_density_g_per_cm3`, `molecule_number_density_per_cm3`,
  `molecule_areal_density_barn_inv`: live Geant4 density/count facts and unit-converted exposure.
- `prediction_available`, `predicted.{uncollided_fraction,deposited_energy_fraction}`:
  bounded inferred fractions; both null in strict mode. These are predictions, not current-run tallies.
- `molecular_sigma_barn`, `atomic_trace`, `cascade_trace`: lower learned response and full
  trust evidence, including sparse-training warnings; null when inference is disabled.
- `atomic_inference_count`, `cascade_inference_count`, `inference_count`,
  `expected_inference_count`: atom count plus two property stages in predictive mode, zero in strict.
- `heldout_residual_rmse`, `uncertainty_scope`: engine-carried global held-out residuals,
  null when disabled/unmeasured, never calibrated conditional uncertainty.
- `prediction_phase`, `fidelity`, `geant4_trained`, `measured`, `mc_sampled`, `label_source`,
  `units`, `scope`: provenance and explicit experimental limits. Predictions have `mc_sampled:false`,
  despite the observer model's actual Monte Carlo training labels.

The accompanying `material_frame` is a labelled static inference diagram with display coordinates,
not physical paths/time. Actual transport comparison uses ordinary run-end primary and event-energy
tallies. [Full observer contract and acceptance scope](../inference/particle_observer.md).

## Optional adaptive work metadata

`run.timeBudgetSeconds` is a conditionally serialized positive predictive batch-run budget.
Absent/zero preserves historical config bytes. Timed runs record serial `run.threads: 1`. In
provenance, `requested_events` and `time_budget_seconds` occur on both phases; `run_start.n_events`
is requested and `run_end.n_events` is completed. Run-end provenance and scores additionally carry
`simulation_wall_seconds` and `stop_reason` (`time_budget` / `event_limit`); scores also carry the
requested count and budget. The visualization scene's `n_events` is updated to completed events.
Config JSON/hash retains the requested workload. The time bound is soft and excludes Geant4
initialization/model loading; full events/hooks and output work can exceed it.

`run.precisionTarget` (`{relativeStderr, minEvents, volume?, tally?}`) is conditionally serialized too
(`tally` only for `volume_hit_fraction`, `primaries_transmitted_fraction` or `primaries_uncollided_fraction`). With a
target, scores add `precision_target` (schema `trech_precision_target_v1`: `tally`
`event_edep_mev`, `volume_event_edep_mev` or `volume_hit_fraction` plus `volume` for a scored-volume target, or
`primaries_transmitted_fraction` / `primaries_uncollided_fraction`, `relative_stderr`, `min_events`, `reached`, `events`, `mean_mev`
(`mean`, a fraction, for a fraction tally),
`achieved_relative_stderr`, null before two events or with a zero mean), `requested_events` and
`stop_reason` (`precision_target`, `time_budget` or `event_limit`; `precision_target` only when the
target ended the run before its event limit). `run_start` provenance adds `requested_events` and
`precision_target` (`relative_stderr`, `min_events`, and `tally` for a tally other than the total deposit, plus `volume` for a volume target); `run_end` adds `stop_reason` and the outcome
fields (`reached`, `events`, `achieved_relative_stderr`). See
[adaptive precision](adaptive_precision.md#statistical-precision-target).

With third-argument options, `ctx.cascade` metadata adds `stagesLimited` (unexecuted limited
stages), `targetsReached` and `stopReason` (`complete`, `stage_budget`, `targets_reached`,
`targets_unavailable`). Each limited trace entry has `ran:false` and `skipReason` equal to
`stage_budget` or `targets_reached`, with no predicted outputs. Missing inputs retain the existing
blocking contract. No-options calls retain their metadata shape. Studio reports limit badges
without treating missing/limited stages as predictions.

Continuous refinement is recorded through the existing resolved precision axes/profile/note,
without additional unconditional config fields. Studio adaptive preview settings are representation
metadata only, including actual/requested detail, sphere sectors, GPU cache frame limit, CPU frame
cost and target FPS, estimated working allowance and explicit GPU-timing-unmeasured label. Fixed
capture sidecars record track/segment limits and optional detail overrides; a zero limit means all
recorded samples. See [adaptive precision](adaptive_precision.md) for the control contract.

## trech arch outputs

`trech arch <job.json> --output <dir>` writes architecture-generation files, not run outputs. It
runs no simulation and writes no provenance JSONL. Contract: [evolved architectures](../inference/evolvo_architectures.md#in-the-engine-trech-arch).

- `<name>.classic.json`: `generic_surrogate_v1`. `trained_from.generator` is `"classic_native"`
  and also records `structure`, `genome`, `parameter_count`, `selection_loss`, `epochs`,
  `best_epoch`, `stop_reason`, `seed`, the table sources and `math` (the dmath id). It carries
  `input_domain` (no `joint` block) and a test `holdout` when a test table exists.
- `<name>_evolvo.json` (dense chain) or `<name>_evolvo.pt` + `.pt.io.json` + `.arch.json`, plus
  `<name>_evolvo.search.json`. These come from the worker and are present only when it ran.
- `<name>.worker_request.json` (`trech_arch_request_v1`), `<name>.worker_result.json`
  (`trech_arch_result_v1`, `request_sha256` = SHA-256 of the request bytes) and
  `<name>.worker.log`.
- `<name>.outcome.json` (`trech_arch_outcome_v1`):
  - `classic`: `candidates[{structure, params, selection_loss, score, epochs, best_epoch,
    stop_reason, genome}]`, plus `reference`, `model`, `selection_loss` (engine re-score),
    `params` and `score`;
  - `evolvo`: `attempted`, `status` (`accepted`, `rejected`, `not_started`, `timeout`,
    `no_result`, `mismatched_result`, `unavailable`, `error`, `no_model` or `unloadable`),
    `error`, `python`, `module`, `request_sha256`, `exit_code`, `seconds`.
    When a model came back it also has `model`, `engine_native` (a JSON twin exists), `genome`,
    `describe`, `reported_selection_loss`, `selection_loss`, `scored_by` (always `engine`),
    `report_agrees`, `score`, `holdout_engine`, `overall_best` and `search`;
  - `decision`: `{ok, generator: "evolvo"|"classic"|"none", model, reason}`. `ok` is false,
    `generator` `"none"` and `model` empty for every Evolvo status except `accepted` and
    `rejected`; `trech arch` then exits 1. There is no classic fallback;
  - the job summary: `name`, `inputs`, `outputs`, `generator_requested`, `seed`, `size_cost`,
    `rows`, `job`.
