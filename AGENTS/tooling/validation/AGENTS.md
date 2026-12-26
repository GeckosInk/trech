# Tests and validation ownership — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

## Choose a subcategory

| Scope | Context | Work remaining |
| --- | --- | --- |
| Recorded validation snapshots | [AGENTS.md](history/AGENTS.md) | [ROADMAP.md](history/ROADMAP.md) |

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

### Frozen field validation

[`scripts/validate_field_transfer.py`](../../../scripts/validate_field_transfer.py) runs a
default-temperature fit and frozen replays at several held-out temperatures (side by side,
`--jobs`; `--held-out` picks others) in a fresh output directory with a fixed
compute budget and no external field candidates. Use `--require-gain` to enforce the
overall comparison of every held-out run, and `--law-checker build/rel/tests/test_formal_laws` to replay
each run's recorded arbiter calls against the laws proved in Lean. `--train-at K K …` learns at several
temperatures in turn, each run continuing from the last one's state and rows; `comparison.json` then
lists one entry per learning run under `train`. The [guide](../../../docs/engine/field_evolution.md#grade-a-frozen-state-at-another-temperature)
explains coverage, the phase results and why this remains teacher evidence.

### Statistical domain validation

The [multi-scale domain study](../../../docs/inference/multiscale_domain_study.md) includes the named
TorchScript atomic replay, density/lineage results and the independently sampled recursive
observer recipe. The suite's furnace regressions include the 1820 K routing pair,
routing on two lattice sizes its ranges were not measured on (5 and 10 cells per side, since
2026-12-26) and the high-precision inventory check. For an isolated suite run, set `RIDGE_MODEL` and
`REPORT_OPTICS_MD` / `REPORT_OPTICS_JSON` / `REPORT_OPTICS_TXT` alongside the main report
paths. The optics demo consumes the exported ridge from that run.

Run the glass furnace twice (domain grouping is its default since 2026-11-20) and the lava lamp twice, adding
`--param detect_domains=true` to one of each pair. Use distinct output directories. Then run:

```bash
build/render-venv/bin/python scripts/validate_domain_discovery.py \\
  --glass path/to/glass_live path/to/glass_baseline \\
  --lava path/to/lava_live path/to/lava_baseline
```

The validator replays domain membership with NumPy, compares ordinary hook emits byte for byte,
checks all frame indices and the initial droplet assignments, and reports the independent
distance-based topology count agreement.

For the separate [specialist comparison](../../../scripts/validate_domain_specialists.py),
run the furnace with `--param emit_training_rows=true` and `furnace_temperature_k` set to 1500,
1600, 1700, 1750 and 1880 in the fit set and 1560 and 1820 in the holdout set. Pass those run
directories to:

```bash
PYTHONPATH=tools/torch build/render-venv/bin/python scripts/validate_domain_specialists.py \\
  --fit build/glass_routing/train_*[0-9] --holdout build/domain_discovery_validation/train_holdout_*
```

Training uses PyTorch and the existing TRECH MLP trainer. Reported RMSE is against the scenario's
reference teacher, with a matched pooled MLP and least-squares baseline.
[Results](../../engine/inference/ROADMAP.md#live-statistical-domain-subdivision)

**Online learned domains (`ctx.learnDomains`).** The suite runs the furnace twice more:
`out_glass_from_sand_learn_domains` (`learn_domains="learn"`, cold start) and
`out_glass_from_sand_hot_learned_deploy` (1820 K, `learn_domains="deploy"` with the committed
[`data/glass_furnace_domain_learner/thermal.json`](../../../data/glass_furnace_domain_learner/thermal.json)).
They feed two cases in `cases.py`:

- `glass_domain_learning_unlabelled`: every furnace observer must equal the declared run, because
  the learner only observes. The learned domains must agree with the material classes they never
  read (ARI ≥ 0.5, purity ≥ 0.9). In steady state, the prequential error must beat the pooled law
  by ≥ 50 % for melt and ≥ 25 % for heating.
- `glass_domain_learner_deploy_held_out_1820k`: the frozen learner drives the thermal update. It
  drives a field only on cells whose operator rates that field, so it adds no melt rate to glass.
  The products must stay within the declared tolerances. The shadow temperature RMSE must be
  ≤ 1.5 K, every element-step must be predicted, and the scenario's own checks must pass. The
  mean and maximum temperature gaps are reported but not gated. It passes 10/10 with the two-pass
  learner (2026-11-20; mean +2.3 K, minimum fusion +1.86 K).
- `glass_chemistry_learner_deploy_held_out_1820k` (2026-12-10): the frozen chemistry-odds learner
  ([`chemistry.json`](../../../data/glass_furnace_domain_learner/chemistry.json), built by
  `tools/torch/build_furnace_chemistry_learner.py`) drives the `ctx.react` draws of
  `out_glass_from_sand_hot_chemistry_deploy` through `odds`, trust-gated; thermal and conduction
  stay declared. Paired with `out_glass_from_sand_hot` (same seed): every operator tolerance, the
  glass units and released CO2 within 1 % of the declared finals at every one of the 150 ticks
  (5 % until 2026-12-14, when the negative controls showed it admitted a 25 % rate error)
  (a compounding drift fails), ≥ 90 % of claimed cell-steps driven, and per-channel odds RMSE
  against the same call's operator odds at most the committed learner's own error: its steady
  prequential RMSE in its final training run, read from `chemistry.build_record.json` `own_error`
  (`learner_odds_gates`, since 2026-12-21: soda 0.00119, lime 0.00090, fusion 0.00016; empty, so
  failing, if the record no longer matches the committed state). Until 2026-12-21 the gates were
  half the pooled law's RMSE (soda 0.009, lime 0.007, fusion 0.0018, kept as
  `POOLED_HALF_ODDS_RMSE`). Since 2026-12-23 two gates per channel on the mean signed odds error
  (`grade_signed`): within the learner's own training mean ± 3 standard errors
  (`own_error.steady_signed_error`), and within 3 of its own standard errors of zero unless it is
  worth under one expected reaction. 24/24 since then (17/17 on 2026-12-21; driven 99.8 %, per-tick
  glass gap ≤ 0.31 %, end state identical). The trained chemistry operators are clamped affine
  maps that ridge domains reproduce exactly, so this checks the deploy pathway, not learner skill.
- `glass_chemistry_learner_deploy_negative_control_1820k` (2026-12-14): the suite writes ×0.9 and
  ×1.1 copies of that learner (`trech_torch.domain_learner scale`: every law predicts f × its
  odds, with the same domains, support and trust) into `out_glass_from_sand_hot_chemistry_control_x0.9`
  and `_x1.1`, and deploys each at 1820 K. It passes when each copy is recorded as a scaled control,
  is driven on the committed learner's cell-steps (within 0.1 %), and is rejected by both an odds-RMSE
  gate and the per-tick glass band of the held-out case (since 2026-12-23 also by both signed-odds
  gates), while the committed learner passes every gate. 13/13 on 2026-12-23, 9/9 on 2026-12-14: each control fails 5 gates (glass per-tick gap 4.3 % and 2.5 %). The
  end-state observables alone do not reject a rate error (the charge reacts completely at 1820 K).
- `glass_chemistry_learner_deploy_wrong_teacher_1820k` (2026-12-16): deploys the committed
  `data/glass_furnace_domain_learner/chemistry_wrong_teacher.json` (built like the committed
  learner but with `physics_source=reference`, so taught by the maps the deployed operator family
  was distilled from) into `out_glass_from_sand_hot_chemistry_wrong_teacher`. Passes when the state
  names `teacher: "reference"`, it is driven on the committed learner's cell-steps (within 0.1 %),
  its shadow odds RMSE is at least 2× the committed learner's in some channel, and the per-tick
  glass band rejects it, with the committed learner passing. 5/5 on 2026-12-16: RMSE ratios
  0.52 / 0.52 / 3.4 (soda, lime, fusion), glass per-tick gap 2.2 %. The odds-RMSE gates pass it
  (reported in `measured.odds_gates_rejecting`, not gated). With the learner-derived gates
  (2026-12-21) they still do: its fusion RMSE 6.1e-5 is below the committed learner's own training
  error 1.6e-4, so no gate set from that error can see this fit error. Since 2026-12-23 the
  `not_systematic` signed gate must reject it too (6/6): soda and lime sit 6.5 standard errors from
  zero. At 1725 and 1790 K (not suite runs) the same learner passes both signed gates, because its
  error changes sign with temperature
  ([study](../../../docs/inference/multiscale_domain_study.md#signed-odds-gates-finding-a-systematic-error)).
- `efflux_domain_learner_deploy_closed_loop`: the frozen efflux learner drives the particle
  transport (`out_efflux_learned_deploy`), paired with `out_efflux`. Every particle-step must be
  predicted, the shadow RMSE must beat the pooled law's held-out RMSE and must not grow from the
  first to the last third, the clearance observables must meet the operator tolerances and the
  scenario checks must pass. Passes 11/11 at the default seed (2026-11-22).
- `lava_lamp_domain_learner_deploy_closed_loop`: the frozen lamp learner
  (`data/lava_lamp_domain_learner/parcels.json`) drives each parcel's temperature, height and
  vertical velocity at a held-out 340 K heater (`out_lava_lamp_learned_deploy_340`), paired with
  the authored `out_lava_lamp_heater_340`. The engine's trust gate is on: rows the learner flags as
  extrapolating are handed back to the authored law. Every parcel-frame must be driven or handed
  back and the learner must drive at least half; the shadow gap over learned rows as an interval
  rate must beat the pooled law's held-out RMSE from the build record and must not grow by third;
  six frame observers (`lamp_observers.py`, tolerances fixed 2026-11-28 before the first run) and
  nine thermal/vertical scenario checks must hold. It **fails 19/23** (2026-11-28; ungated it ran
  away to 407 K, 11/21); queued in the [inference roadmap](../../engine/inference/ROADMAP.md#priority-queue).

The full campaign (training, freezing, specialists, held-out evaluate/deploy, NumPy parity) is
`tools/torch/study_domain_learning.py --scenario furnace|lamp|efflux`. A published learner carries
its own `*.build_record.json` written by `tools/torch/publish_domain_learner.py`.
[Results](../../../docs/inference/multiscale_domain_study.md)

- **[`tools/validation/trech_validation/`](../../../tools/validation)** — the regression suite
  (`python -m trech_validation`): [`cases.py`](../../../tools/validation/trech_validation/cases.py) (per-scenario
  assertions incl. hook-emit reads), [`runner.py`](../../../tools/validation/trech_validation/runner.py),
  [`report.py`](../../../tools/validation/trech_validation/report.py) → [`docs/validation/validation_report.md`](../../../docs/validation/validation_report.md).

- **Strict configs in the suite (2026-11-16):** `scripts/run_validation_suite.sh` runs every
  scenario through `trech_run`, which passes `--strict-config` (`STRICT_CONFIG=1`, the default;
  `0` downgrades to warnings), so a config key the engine never reads or an unapplied `onInit`
  override path stops the suite. The experiment path must directly follow `run`. Each run's
  stderr goes to `${RUNS_DIR}/validation_suite_last_run.stderr`, and a failing run prints its
  path, exit status and last stderr lines on the suite's own stderr before `set -e` stops it.
  The deliberately refused `geometry_refusal_guard` run keeps the raw binary (same flag) so its
  expected exit 1 is recorded, not reported. The MR tissue/brain drivers start `trech`
  themselves; they pass `--strict-config` by default (2026-11-17) and the suite hands them
  `--strict-config`/`--no-strict-config` from `STRICT_CONFIG`.
- **Cascade uncertainty reporting:** the beaker, oscillator, foam and lava-lamp cases copy
  the cascade's `measuredUncertaintyFraction`. The beaker, oscillator and foam cases verify
  disclosure of unavailable metrics alongside their existing observable gates.
- **Offline input preflight:** `scripts/run_validation_suite.sh` defaults to
  `PUBCHEM_MODE=refresh`; `cache-only` uses
  [`pubchem_inputs.py`](../../../tools/validation/trech_validation/pubchem_inputs.py) to check all
  required selected-cache records before builds or output deletion, never fetching or using the
  legacy fallback. Invalid/missing paths fail together. Skipped scenario groups do not require
  unused records. Use an existing binary with `SKIP_BUILD=1` for an offline invocation that also
  avoids CMake dependency fetching. `tests/test_validation_offline.py` covers local read-only
  checks, corrupt/incomplete caches, fail-before-mutation, selection and default online behavior.
  Cache-only preflight records `trech_pubchem_input_snapshot_v1` SHA-256 hashes of every record it
  read in `${RUNS_DIR}/pubchem_input_snapshot.json`; `PUBCHEM_SNAPSHOT=<manifest>` (cache-only
  only) fails with exit 3 before builds when any selected record's bytes differ, is unpinned, or
  the manifest's own digest does not match. Pinning proves byte identity, not PubChem provenance.
  Refresh-mode suites (2026-12-02) pin after their runs instead: `--from-runs RUNS_DIR`
  (`runs_read_names`) selects the records the runs' provenance names, checks and writes them to
  the same file just before grading, and removes a stale file when no run read PubChem.
  `report.py` copies the self-verified snapshot digest/record count into the report metadata
  (`pubchem_inputs`: `recorded`/`invalid`/`absent`) via `pubchem_inputs.snapshot_summary`.
  Each run's own provenance also carries `pubchem_inputs` (2026-12-01; the engine hashes what
  `TRECH_PUBCHEM` returned, same schema and digest); `pubchem_inputs.run_errors` /
  `--snapshot PATH --run DIR` check it against a pinned snapshot. CTest `trech_pubchem_provenance`.
  The report checks every run in `RUNS_DIR` automatically (2026-12-01): with a recorded snapshot,
  `pubchem_inputs.runs_summary` compares each subdirectory whose provenance has `pubchem_inputs`
  and the report lists the result as `pubchem_runs` (`consistent`/`mismatch`/`no_snapshot`, the
  checked run names and each mismatching run's errors, in Markdown and JSON). Since 2026-12-02
  `write_report` returns `report.integrity_failures` (an `invalid` snapshot or any mismatching run;
  an absent snapshot is not one) and `__main__` exits 1 on any, after writing the report. Tested in
  `tests/test_validation_offline.py`.
- **Bundle-declared family gates:** [`declarative.py`](../../../tools/validation/trech_validation/declarative.py)
  evaluates `family_checks` from scenario validation companions; `_declared_family_verdict` in
  `cases.py` takes the verdict from them and adds a `verdict: N/N family_checks …` note. A missing
  `trech` binary raises a case error, never a pass. `[*]`/`[?key=value]` projections must be
  reduced by an `aggregate`; every aggregate except `count` fails on an empty projection, a
  missing element field or a wrong type. `derive` (`abs`, `difference`, `ratio`, `list_sum`,
  `list_length`, `chi2_sf`; nestable) computes per-element statistics; `chi2_sf` is the one
  implementation `cases.py` also uses. Eighteen families are exported, including the
  Beer-Lambert/CSDA/photofraction/Compton/pair-fraction analytic checks and the driver-recorded
  MR tissue/brain gates. **Multi-run sweeps:** `family_sweeps` (`evaluate_sweep`) declare
  ordered `runs` (`id` + exact `params`, checked against each run's recorded `--param` set) and
  checks scoped by `run`, `each_run` (all or a subset) or `series_aggregate`
  (`strictly_increasing|strictly_decreasing|first_over_last|last_over_first|argmax|argmin` plus
  the ordinary aggregates) across runs; `binomial_z` joins the `derive` set.
  `_declared_sweep_verdict` maps run ids to suite run names; an unmapped or missing run fails.
  The photofraction energy sweep, pair threshold/energy sweep and photonuclear giant-dipole gates
  are exported (21 bundle-graded cases). `scripts/validate_scenario.py --sweep CASE --run ID=DIR`
  grades one sweep outside the suite; Studio's run summary reuses this evaluator (single-run
  checks only). Tests: [`tests/test_scenario_contracts.py`](../../../tests/test_scenario_contracts.py).
- **Authored-law runtime ledger:** [`authored_ledger.py`](../../../tools/validation/trech_validation/authored_ledger.py)
  (`PYTHONPATH=tools/validation python3 -m trech_validation.authored_ledger <run_dir>…`) compares a
  traced run's summary `authored` map with the scenario's `authored_laws` in
  [`js_law_audit.json`](../../../tools/validation/js_law_audit.json) (`ok`, `mismatch` with
  `missing`/`unlisted`, `untraced`, `no_ledger_entry`, `unknown_scenario`). Test:
  [`tests/test_authored_ledger.py`](../../../tests/test_authored_ledger.py) (CTest `trech_authored_ledger`).
- **Scenario purity report:** [`purity.py`](../../../tools/validation/trech_validation/purity.py)
  (`PYTHONPATH=tools/validation python3 -m trech_validation.purity [--check|--explain NAME]`)
  writes [`docs/validation/TRECH_current_scenarios_purity.md`](../../../docs/validation/TRECH_current_scenarios_purity.md)
  and, from the same build, the JSON index
  [`docs/validation/TRECH_current_scenarios_purity.json`](../../../docs/validation/TRECH_current_scenarios_purity.json)
  (`trech_scenario_purity_index_v1`: per bundle `entry`, `grade`, `physics_status`, `families` =
  categories of the attributed suite cases, `validation` = `pass`/`fail`/`info`/`unvalidated`
  summary, `cases`, plus the report's `validation_git_sha`). Studio's scenario gallery filters on
  it; `--check`, the CTest and the pre-commit hook cover both files.
  It has one section per bundle with a purity grade (A Geant4-learned … E authored forward law;
  M/G/V/R for demo, transport-only, analytic and independent-reference roles). Inputs are
  committed only: the [JS-law ledger](../../../tools/validation/js_law_audit.json) is
  authoritative, with the companion `physics_status` as fallback. Static normal-path evidence
  comes from a comment/string/regex-masking JS lexer over the entry point and its non-utility
  includes; comparison/reference/teacher functions, `"reference"` branches and `*_reference.js`
  modules are excluded. Model provenance comes from model metadata, and performance from
  `docs/validation/validation_report.json` cases mapped through suite run names plus other
  `docs/validation/validation_*.json` reports. Output is deterministic. CTest
  `trech_scenario_purity_report` ([`test_scenario_purity_report.py`](../../../tests/test_scenario_purity_report.py))
  fails while the file is stale, checks lexer bracket balance on every analysed file, and pins
  zone exclusion with a fixture. `run_validation_suite.sh` regenerates the report after writing
  the default validation report. The opt-in hook [`scripts/git-hooks/pre-commit`](../../../scripts/git-hooks/pre-commit)
  (`git config core.hooksPath scripts/git-hooks`) runs `--pre-commit`, which regenerates and stages
  the report only when a staged path matches `is_relevant` or when the validation report is older
  than `TRECH_PURITY_MAX_AGE_DAYS` (default 30). Old benchmarks also print a refresh reminder.
  When a relevant path differs between the working tree and the index (a partly staged commit),
  it generates from an export of the index and stages that report as a blob (2026-12-03).
  The hook never blocks a commit, and `TRECH_PURITY_HOOK=0` skips it. The static counts are a heuristic and flag disagreements; they
  never override the ledger.
- **Learned-model validation** is owned by [training tools](../training/AGENTS.md): the committed
  [`docs/validation/ml_model_audit.md`](../../../docs/validation/ml_model_audit.md) is regenerated by
  `trech_torch.validate_model --scan` and guarded by CTest `trech_ml_model_audit`, the same
  staleness pattern as the purity report. It audits model files statically; it is not a
  physics validation and does not refresh `docs/validation/validation_report.*`.

## Test ownership map

- **Filesystem fixtures:** [`tests/TemporaryDirectory.hpp`](../../../tests/TemporaryDirectory.hpp)
  atomically reserves a unique directory and removes its contents on scope exit. C++ tests write
  generated scripts, models and provenance beneath that directory, including relative-path model
  bundles. Do not use fixed names in the working directory or shared temporary root, or rely on a
  timestamp without atomically reserving it. `test_provenance_writer.cpp` checks same-name file
  isolation and recursive cleanup; keep fixture lifetimes longer than all readers/writers.
- **Config/CLI/lab/provenance** (`trech_core`): [`test_config_roundtrip.cpp`](../../../tests/test_config_roundtrip.cpp)
  (byte-stable hashes — the conditional-serialization guard), [`test_cli_parse.cpp`](../../../tests/test_cli_parse.cpp),
  [`test_lab_session.cpp`](../../../tests/test_lab_session.cpp), [`test_provenance_writer.cpp`](../../../tests/test_provenance_writer.cpp).
- **Adaptive precision/work:** [`tests/test_adaptive_precision.cpp`](../../../tests/test_adaptive_precision.cpp)
  (budget feedback, config/strict guards, continuous JS refinement and bounded cascade counts);
  [`tests/test_evolvo_structure.py`](../../../tests/test_evolvo_structure.py) (optional NumPy/Evolvo search,
  seeded bounds/time/RNG isolation; run with the tooling Python environment).
- **JS runtime & hook boundary:** [`test_js_runtime.cpp`](../../../tests/test_js_runtime.cpp) (`ctx.predict`,
  two-stage `ctx.cascade`, ambient seed, `TRECH_INCLUDE`/`TRECH_FLOW`).
  [`test_scenario_helpers.cpp`](../../../tests/test_scenario_helpers.cpp) covers standalone/shared import
  order, seeded sampling/draw counts, numeric helpers, clocks and missing/immutable source facts.
- **ML:** [`test_scale_cascade.cpp`](../../../tests/test_scale_cascade.cpp), [`test_state_evolution.cpp`](../../../tests/test_state_evolution.cpp), [`test_generic_surrogate.cpp`](../../../tests/test_generic_surrogate.cpp),
  [`test_optics_surrogate.cpp`](../../../tests/test_optics_surrogate.cpp), [`test_stratifier.cpp`](../../../tests/test_stratifier.cpp).
  Torch-enabled builds also register [`test_torch_backends.cpp`](../../../tests/test_torch_backends.cpp),
  which creates real synthetic modules without Python Torch and checks loaders/lifecycle,
  positional finite-output publication, snapshot identities and strict classifier gating.
- **Chem/nuclear:** [`test_dna_chemistry_bridge.cpp`](../../../tests/test_dna_chemistry_bridge.cpp),
  [`test_nuclear_cycle_analyzer.cpp`](../../../tests/test_nuclear_cycle_analyzer.cpp) (Geant4-gated).
- **Scenario physics regression:** the Python suite in [`tools/validation/`](../../../tools/validation)
  (per-family guards named in the scenario table), report committed to
  [`docs/validation/validation_report.md`](../../../docs/validation/validation_report.md). **Known gap:** no in-CI end-to-end
  Geant4 run — the physics suite is run manually and its report committed.
- **Event-deposit shape gate:** `system_event_edep_shape_consistent` (category `engine`, run
  `out_analytic_beer_lambert`) checks min ≤ mean ≤ max, stderr against variance, the kurtosis
  admissibility bound and that zero-deposit events cover every uncollided primary.
- **Event-multiplicity gate:** `system_event_multiplicity_consistent` (category `engine`, same run)
  checks count-valued secondaries (integer total and extremes), the dispersion index against the
  reported moments, kurtosis admissibility, zero-secondary events covering uncollided primaries,
  events with secondaries covering photoelectric-first primaries, a positive track length in
  every event, and the per-species split (species means sum to the total, count-valued species,
  electron events covering photoelectric-first primaries, no positrons below the pair threshold).
  Since 2026-11-14 it also grades the stepping-class split (`_event_class_split_checks`:
  `class_split_present`, `edep_class_*` / `track_length_class_*` sum to the event mean,
  non-negative, within the event max and zero fraction, `edep_class_need_steps`,
  `track_length_class_covers_created`, `primary_class_steps_every_event` for the gamma beam and
  `other_classes_step_iff_created`, the latter within half an event). [`tests/test_system_observable_cases.py`](../../../tests/test_system_observable_cases.py)
  feeds it synthetic scores (pass, skip, missing fields, one failure per corrupted invariant).
- **Event-histogram gate:** `system_event_histogram_consistent` (category `engine`, run
  `out_analytic_beer_lambert`) checks the deposit, track-length (since 2026-11-12) and
  multiplicity histograms (the two log10 ones through the shared `_log_histogram_checks`): fixed scheme, non-negative counts
  summing to `system_event_count`, edges on the fixed grid (log10 deposit grid; unit then doubling
  multiplicity steps), a trimmed populated span, zero slot / zero-secondary bin equal to the
  matching zero fraction × events, max (and min when no zero/underflow events) inside the end bins,
  the run mean × events between the lower- and upper-edge sums, and, when a `run_end` provenance
  record exists, a verbatim copy there. Since 2026-11-12 every
  `system_event_secondaries_<species>_histogram` gets the multiplicity checks (shared
  `_multiplicity_histogram_checks`, prefixed `species_<species>_`, max but no min since species
  summaries carry none) plus `species_zero_bins_cover_total_zero` (an event with no secondaries
  has none of any species). Synthetic pass/skip/missing/per-invariant failure tests
  are in `tests/test_system_observable_cases.py` (CTest `trech_system_observable_cases` since
  2026-12-03; it was run by hand before).
- **Photonuclear class cover (2026-11-14):** `analytic_photonuclear_final_state` also requires,
  per graded energy, that the run's `neutron` / `proton` / `alpha` secondary classes cover the
  first-absorption ejectile counts of `photonuclear_final_state` (a subset of all secondaries),
  and reports the `ion` class beside the final state's other products. Offline tests:
  `tests/test_photonuclear_final_state_case.py`.
- **Track-hook gate (2026-11-14):** `hooks_track_ledger_consistent` (category `engine`, run
  `out_hooks_track_ledger` from `hooks_track_ledger.js`) takes its verdict from the bundle's 11
  declared `family_checks` on the `track_ledger` emit and the `hook_on_track_*` score counters
  (every track starts and ends once, matches the engine's track count, one primary per event,
  per-track step count/length equal to `onStep`, no energy gain, nothing dropped). Verdict tests:
  `tests/test_scenario_contracts.py`.
- **Geometry refusal gate (2026-11-14):** `geometry_refusal_guard_refuses_defects` (category
  `engine`, runs `out_geometry_refusal_clean` / `out_geometry_refusal_injected`, both from
  `geometry_refusal_guard.js`) checks the armed-but-clean run (run_start/run_end, `refuseOn` all
  four kinds in the recorded config, overlap check clean, no issues or refusal block, every event
  scored) and the `inject_defects=true` run (one `geometry_refused` record with 0 events and the
  param in `cli_args`, `trech_geometry_refusal_v1` with the canonical kinds, `refused_count` equal
  to the listed refusable issues, the shield's `material_fallback` and the target/probe
  `overlaps_sibling`, no scores, exit status 1). `scripts/run_validation_suite.sh` tolerates that
  run's non-zero exit and records it in `suite_exit_status.txt`, which the case requires. Offline
  tests: `tests/test_geometry_refusal_case.py`.
- **Per-volume event-deposit gate:** `system_volume_event_edep_consistent` (category `engine`, run
  `out_geometry_procedural_assembly`, added to `scripts/run_validation_suite.sh`) checks, per
  `scoreEdep` volume, `mean_mev · events = volume_edep_mev`, min ≤ mean ≤ max, non-negative
  deposits, max ≤ the whole-event maximum, an unhit volume being all-zero, skewness/kurtosis present
  exactly when defined and kurtosis admissibility, plus (since 2026-11-12) the shared log10
  histogram checks on each volume's `histogram` (prefixed `histogram_`, reported as
  `<volume>:<check>`); globally, the same volume set in both blocks and
  the disjoint scored volumes summing to no more than `total_edep_mev`. Since 2026-11-12 it also
  grades `volume_event_track_length` and `volume_event_secondaries` per volume (presence,
  non-negative length, maxima within the event maxima, integer secondaries, the shared histogram
  checks prefixed `track_length_histogram_` / `secondaries_histogram_`, `secondaries_need_steps`,
  and the `species` split: present, summing to the total, integer-valued, within the volume)
  and globally their mean sums against `system_event_track_length_mean_mm` /
  `system_event_secondaries_mean` (and per species against `system_event_secondaries_<species>_mean`).
  Since 2026-11-14 it also grades the stepping-particle `species` splits of each volume's deposit
  and step length (`edep_species_*` / `track_length_species_*`: present, summing to the volume
  mean, non-negative, per-class max and zero fraction within the volume's) and
  `edep_species_need_steps` (a class's deposit zero fraction ≥ its step-length zero fraction);
  `measured.scored_deposit_mev_per_event_by_class` reports the scored deposit per class. Synthetic tests live in the
  same `tests/test_system_observable_cases.py`.
- **Flow-preset authoring audit:** [`scripts/audit_flow_presets.py`](../../../scripts/audit_flow_presets.py)
  wraps each scenario in a temporary entry, runs `trech inspect` and reports `TRECH_FLOW.check`
  issues (`--all`, `--presets`, `--json`). The `keys` check (part of `all`) also reports the
  engine's `config_unknown_keys` from the inspect output; [`tests/test_flow_preset_audit.py`](../../../tests/test_flow_preset_audit.py)
  covers a clean scenario, seeded defects, unknown keys and the PubChem cache. PubChem-backed
  scenarios read their compounds from `--pubchem-cache`, else `TRECH_PUBCHEM_CACHE_DIR`, else the
  first existing build-local cache the validation suite fills (`build/dev`, `build/rel`, then
  `build/pubchem_cache`); the report names the cache, and a cache miss is "not audited". With a
  cache, `--all` audits all 71 scenarios (2026-12-05).
- **Inference resim policy gate:** [`scripts/validate_inference_resim.py`](../../../scripts/validate_inference_resim.py)
  runs isolated synthetic point/cascade fixtures through serial Geant4, checking policies, exact
  cause accounting, strict/disabled behavior, event/callback isolation and byte replay. Optional
  `--baseline-binary` compares legacy scores/events/emits/queue and config hashes. Artifacts live
  in a unique `build/inference_resim_checks/validation_*` directory. `--backend both` (the
  default) runs each case on JSON networks and on TorchScript modules loaded by LibTorch, whose
  `.pt.io.json` sidecars carry the same domain/band metadata, and requires identical scores
  (`model_artifacts` masked), event scores, emits and queue; `--backend json|torchscript` runs one,
  `--cases` a subset. CTest `trech_inference_resim_backends` runs seven cases on both backends
  through `TRECH_ML_PYTHON`. This is a diagnostics gate, not physical model validation or an
  automatic resimulation executor.
- **Strict worker transport gate:** [`scripts/validate_strict_worker_transport.py`](../../../scripts/validate_strict_worker_transport.py)
  requires exact event/trajectory identities and scientific artifact bytes, including run scores,
  across real Tasking/MT workers. It checks provenance replay for the same invocation and verifies
  resimulation candidates and capped trajectory selection/counters. Use `--fixture scored-gamma
  --events 100` for Compton and scored-volume reductions. Optional baseline checks cover true
  Serial and Tasking with one worker.
- **Particle observer gate:** [`tests/test_particle_observer.py`](../../../tests/test_particle_observer.py)
  checks committed raw labels, hashes/freeze evidence, all fit/development/final split boundaries,
  unchanged error gates, baseline improvement, failed-attempt archive and future cache identities.
  [`scripts/validate_particle_observer.py`](../../../scripts/validate_particle_observer.py) checks
  real C++ inference/replay/strict behavior, engine-carried RMSE and independent MC fractions,
  preserving sparse-coverage warnings. Failed scientific gates return failure separately from
  software checks. No experimental measurement accuracy follows from this Geant4 reference.
  [`scripts/validate_observer_rivals.py`](../../../scripts/validate_observer_rivals.py) (CTest
  `trech_observer_rivals`) grades how the engine chooses between the two trained observers on stored
  Geant4 rows and checks the recorded choices with `test_formal_laws`. It fails on a broken run or
  law, and under `--require-no-loss` (which CTest passes) when the frozen choice is worse on the
  held-out rows than any fixed choice. A tie passes: always taking the best model is right there.
