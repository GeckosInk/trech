# trech-validation

Validation suite for TRECH. Runs a battery of physics consistency checks against the JSONL/JSON artefacts the engine emits, then writes a stable Markdown report to `docs/validation/validation_report.md` (plus a `docs/validation/validation_report.json` sidecar for tooling). The Markdown layout is deterministic so `git diff` between commits shows clean validation deltas.

## Install

Standard library only — no extra dependencies. You can run the package directly:

```bash
python -m trech_validation \
  --runs-dir build/dev \
  --report docs/validation/validation_report.md \
  --json docs/validation/validation_report.json
```

Optional `pip install -e tools/validation` exposes a `trech-validation` console script.

## Workflow

1. Run the scenarios listed in `trech_validation.cases.REQUIRED_RUNS` (e.g. `viz_refraction_demo.js`, `config_nitrogen_carbon_cycle.js`, plus a `determinism_replay` second copy). Each must be invoked with the expected output directory name under `--runs-dir`.
2. Invoke `python -m trech_validation`. The runner loads the relevant JSONL/JSON files, evaluates each case, and writes the report.
3. Commit the regenerated `docs/validation/validation_report.md` and `docs/validation/validation_report.json`. The committed history is the regression record.

The orchestrator script `scripts/run_validation_suite.sh` does steps 1 and 2 in one shot.
It also fetches PubChem records needed by reaction scenarios into a build-local
cache (`PUBCHEM_CACHE`, default `${RUNS_DIR}/pubchem_cache`) and sets
`TRECH_PUBCHEM_CACHE_DIR` for those runs.
Before any run, the suite gates on the engine's lattice methods and field arbitration: CTest
`trech_lattice_continuum`, `trech_field_evolution`, `trech_field_evolution_walls`,
`trech_field_evolution_cross_run` and `trech_field_evolution_invariant` must pass (about 50 s;
`SKIP_FIELD_GATE=1` skips the gate). The last of these runs the lava lamp and the glass furnace
with `--param engine_field_evolution=true` and `=false` and requires their own emits to be
byte-identical. It also checks that exporting and replaying a frozen field state leave those
emits unchanged and that grading preserves the entire saved state. See the [transfer test](../../docs/engine/field_evolution.md#grade-a-frozen-state-at-another-temperature).
Every scenario run passes `--strict-config`, so a config key the engine never reads, or an
`onInit` override path it did not apply, stops the suite and names the run (its stderr is kept in
`${RUNS_DIR}/validation_suite_last_run.stderr`). `STRICT_CONFIG=0` downgrades these to warnings.

Use an existing complete cache without refreshing it:

```bash
PUBCHEM_MODE=cache-only PUBCHEM_CACHE=build/rel/pubchem_cache \
  BUILD_PRESET=rel SKIP_BUILD=1 bash scripts/run_validation_suite.sh
```

`cache-only` validates every PubChem input needed by the selected scenario groups before
building or deleting run outputs. Missing or malformed records fail together with their paths;
the mode never falls back to another cache or fetches replacements. `SKIP_FLUID=1` or
`SKIP_SCENARIOS=1` avoids preflighting unused inputs. Default `PUBCHEM_MODE=refresh` retains
online fetching. Since 2026-12-02 a refresh run also writes `${RUNS_DIR}/pubchem_input_snapshot.json`,
just before grading: it pins the records the suite's runs recorded reading, as the cache holds
them after the last fetch (`pubchem_inputs --from-runs RUNS_DIR --write-snapshot …`). The report
then checks every run against it, so a run that read a record a later fetch replaced fails the
suite instead of being graded on inputs the report cannot name. If no run read PubChem, a
snapshot left from an earlier run is removed. `SKIP_BUILD=1` with an existing binary also avoids build-system dependency
fetches; cache-only controls PubChem access, not CMake networking. The checker can be run alone:

```bash
PYTHONPATH=tools/validation python3 -m trech_validation.pubchem_inputs \
  --cache-dir build/rel/pubchem_cache --all
```

Every cache-only suite run records what it read in `${RUNS_DIR}/pubchem_input_snapshot.json`
(SHA-256 per record plus a manifest digest). Keep that file and pass it back to pin a later run;
any changed, missing or unpinned selected record then fails (exit 3) before building or running:

```bash
PUBCHEM_MODE=cache-only PUBCHEM_CACHE=build/rel/pubchem_cache \
  PUBCHEM_SNAPSHOT=pins/pubchem_input_snapshot.json BUILD_PRESET=rel SKIP_BUILD=1 \
  bash scripts/run_validation_suite.sh
```

The checker accepts the same `--snapshot PATH` / `--write-snapshot PATH` options directly. A
snapshot proves byte identity with the pinned records; it does not authenticate them.

Each run also records the PubChem records it read in its own provenance (`pubchem_inputs`, same
schema and digest; see [the output schema](../../docs/engine/output_schema.md#pubchem-inputs)).
Check one or more run directories against a snapshot without touching the cache:

```bash
PYTHONPATH=tools/validation python3 -m trech_validation.pubchem_inputs \
  --snapshot pins/pubchem_input_snapshot.json --run build/runs/elephants_toothpaste
```

It exits 3 when a run read a record the snapshot does not pin, or one whose bytes differ.

Cases whose scenario companion declares `family_checks` take their verdict from those
declarations (see [`docs/scenarios/scenario_bundles.md`](../../docs/scenarios/scenario_bundles.md)); the runner reads
them through `RUNS_DIR/trech inspect` or `TRECH_BIN`. Aggregated list checks
(`list[*]`, `list[?key=value]` with `aggregate: count|min|max|max_abs|sum|mean|all|any`) let
a companion grade every analytic check or driver-recorded tissue row; `derive`
(`abs|difference|ratio|list_sum|list_length|chi2_sf`) computes per-element statistics such as
the Compton χ² p-value. Multi-run gates (`family_sweeps`: photofraction, pair-threshold and
photonuclear giant-dipole sweeps) check each run's recorded `--param` set against the declared
run, then grade per-run checks and cross-run `series_aggregate` reductions (monotonicity,
span ratios, `argmax`); `validate_scenario.py --sweep CASE --run ID=DIR` grades one directly. When `RUNS_DIR/pubchem_input_snapshot.json` exists, the report metadata
(Markdown and `pubchem_inputs` in JSON) records its verified digest and record count, or marks
an edited/unreadable snapshot `invalid`; without one it says no snapshot was recorded.
With a recorded snapshot, the report also checks every run directory under `RUNS_DIR` whose
`trech_provenance.jsonl` names the PubChem records it read (`pubchem_inputs`) against it, and
lists the result as `pubchem_runs`: how many runs read PubChem records and, for each run that
read a record the snapshot does not pin or read different bytes, the record and both SHA-256
prefixes. For example, `- pubchem_runs: MISMATCH in 1 of 9 run(s) …` followed by
`` `out_efflux`: 'benzene': the run read … `` means that run did not read the pinned inputs, so
its grades were not computed on the snapshot the report names. Since 2026-12-02 such a mismatch,
or an `invalid` snapshot, also fails the suite: `python -m trech_validation` still writes the
report, prints each problem as `validation: input integrity failure: …` on stderr and exits 1,
even when every case passed. A run set without a snapshot (network/refresh mode, older runs) is
not a failure; the report says no snapshot was recorded.

## Trace reference check

`python -m trech_validation.trace_ref <run_dir>...` checks that each `run_end` or `run_failed`
provenance `trace` reference matches the run's `trech_trace.jsonl` (recomputed `summary_hash`, `seq`,
`totals`, `verdict`). The suite case `trace_reference_matches_file` applies it to a traced run
and a two-batch lab session. See [the engine trace guide](../../docs/engine/engine_trace.md#batches-and-provenance).

## Scenario purity report

`python -m trech_validation.purity` writes `docs/validation/TRECH_current_scenarios_purity.md`, with one section
per `examples/scenarios/` bundle. Each section grades how much behaviour comes from engine inference
versus authored laws, fixed constants and closed-form functions. It shows static normal-path
evidence and model provenance, and lists the recorded results of this suite's cases for that
bundle. It reads committed files only, so the output is deterministic:

```bash
PYTHONPATH=tools/validation python3 -m trech_validation.purity            # regenerate
PYTHONPATH=tools/validation python3 -m trech_validation.purity --check    # exit 1 if stale
PYTHONPATH=tools/validation python3 -m trech_validation.purity --explain lava_lamp  # list counted sites
```

`scripts/run_validation_suite.sh` regenerates it after writing the default report. CTest
`trech_scenario_purity_report` fails while the committed file is stale.

An opt-in pre-commit hook regenerates and stages the report for you. Enable it once per clone:

```bash
git config core.hooksPath scripts/git-hooks
```

The hook (`python -m trech_validation.purity --pre-commit`) regenerates only in two cases: the
commit stages a path that can change the report (`examples/scenarios/`, `js/`, `data/`,
`projects/`, `tools/validation/`, `scripts/`, `docs/validation/validation_*.json`), or the benchmarks in
`docs/validation/validation_report.json` are older than `TRECH_PURITY_MAX_AGE_DAYS` (default 30). Stale
benchmarks also print a reminder to run `scripts/run_validation_suite.sh`, because regenerating the
report cannot refresh them. The hook never blocks a commit; skip it once with
`TRECH_PURITY_HOOK=0 git commit …`.

If you commit only part of your changes (`git add -p`, or a relevant file left unstaged or
untracked), the working tree is not what the commit contains. Since 2026-12-03 the hook then
exports the staged tree to a temporary folder (`git checkout-index`, about 1–2 s), generates the
report there and stages that report directly, leaving your working-tree copy as it is. For example,
staging an edit to `lava_lamp.js` while an edit to `glass_from_sand.js` stays unstaged commits a
report that counts the first and not the second. Earlier hooks generated from the working tree and
could commit a report describing changes the commit did not contain.

## Adding a case

Each case is a subclass of `trech_validation.cases.ValidationCase`. Override `evaluate(self, ctx)` and return a `CaseResult`. Register the case by appending to `ALL_CASES` in `cases.py`. Keep the case's `name` stable — the Markdown row order is alphabetical, so renaming a case is a diff-noisy operation.

Operator/reference migrations use the reusable `OperatorReferencePairSpec` and
`OperatorReferencePairCase` instead of a scenario-specific evaluator. Declare the two run aliases,
summary emit, pair payload key, observer fields, and trust thresholds once. Both runs emit the same
`trech_operator_reference_pair_v1` comparison key, teacher, tolerances, and observables; the
operator run additionally emits normalized selection/model/inference trust. The common evaluator
checks observer gaps, context equivalence, model fidelity and exact run-level inference accounting.

Experimental foam mechanics has a separate promotion suite, because it is not the default:

```bash
bash scripts/validate_foam_mechanics.sh
# Evaluate existing pairs without rerunning the simulations:
PYTHONPATH=tools/validation python -m trech_validation \
  --suite foam-mechanics-candidate --runs-dir build/rel/foam_mechanics_candidate \
  --report build/rel/foam_mechanics_candidate/promotion_report.md \
  --json build/rel/foam_mechanics_candidate/promotion_report.json
```

The driver needs an existing binary and PubChem cache (`TRECH_BIN`, `PUBCHEM_CACHE`); set a fresh
`RUNS_DIR` for each attempt. It holds chemistry, seed, precision and conditions fixed across
reference/operator runs at nominal gravity, zero gravity and 305 K. Height, lean, expansion,
fracture, detachment, ground fraction and settling gaps use unchanged promotion tolerances.
Failed gates produce a failing report and exit status; they must pass before changing the
scenario's default mechanics source. Missing candidate runs also prevent promotion. Candidate
reports default to `RUNS_DIR/promotion_report.{md,json}`, keeping the default report separate.
The ordinary suite continues to grade promoted defaults.
