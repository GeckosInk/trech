#!/usr/bin/env python3
"""Grade frozen field selection at held-out temperatures against each scenario's teacher.

Writes the training runs, one frozen run per held-out temperature, the transferred state and
comparison.json under a new directory. By default one run at the scenario's own temperature learns.
--train-at learns at several temperatures in turn: each run continues from the state, training rows
included, that the one before it saved. The held-out runs are independent and run side by side
(--jobs). A completed measurement can show a loss. Use --require-gain to gate on every held-out
run's overall comparison with every full-coverage method, including persistence, and
--require-windows to also fail if any of its three windows is worse than the best of them (a tie,
where one method is chosen everywhere, passes).
Every run records what its arbiter saw; --law-checker (the test_formal_laws binary) replays each
frozen run's records against the arbiter's proved laws and fails if one does not hold.
"""
from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
# Parameter, default, held-out temperatures (K), graded intervals, cells per interval.
CASES = {
    "lava_lamp": ("heater_temperature_k", 333.15, (318, 325, 343, 350), 120, 24),
    "glass_from_sand": ("furnace_temperature_k", 1750, (1820, 1600, 1680, 1715, 1785, 1850, 1880), 150, 216),
}
BUDGET = dict(hardware_threads=8, torch_threads=6, memory_bytes=16 * 1024**3,
              gflops=300, memory_fraction=0.05, seconds_per_call=0.05)


def comparison(record: dict) -> dict:
    """Compare like populations. best_single_method uses the intersection of cells."""
    selected = record["arbitrated_rmse"]
    methods = record["methods"]
    if not math.isfinite(selected) or methods["persistence"]["coverage"] != 1:
        raise ValueError("Missing complete field or persistence comparison")
    full = {}
    own = {}
    for name, method in methods.items():
        coverage = method.get("coverage", 0)
        if not coverage:
            continue
        error, on_same_cells = method["rmse"], method["arbitrated_rmse_own"]
        if not (0 < coverage <= 1 and math.isfinite(error) and math.isfinite(on_same_cells)):
            raise ValueError(f"Invalid grade for {name}")
        if coverage == 1:
            if not math.isclose(on_same_cells, selected, abs_tol=1e-12):
                raise ValueError(f"Full coverage disagrees with all-cell error for {name}")
            full[name] = error
        own[name] = dict(coverage=coverage, rmse=error, arbitrated_rmse_own=on_same_cells)
    best = min(full, key=full.get)
    return dict(calls=record["calls"], arbitrated_rmse=selected, best_full_method=best,
                best_full_rmse=full[best], beats_best_full=selected < full[best], methods=own)


def grade(directory: Path, name: str, restored: str | None, state_path: Path | None) -> tuple[dict, dict]:
    _, _, _, intervals, cells = CASES[name]
    scores = json.loads((directory / "trech_scores.jsonl").read_text().splitlines()[-1])
    if scores["hook_emit_dropped_count"]:
        raise ValueError("Dropped hook emits")
    count = 0
    with (directory / "trech_hook_emits.jsonl").open() as stream:
        for line in stream:
            emit = json.loads(line)
            if emit.get("tag") != "field_evolution":
                continue
            field = emit["payload"]
            count += 1
            if (field["scenario"] != name or field["call"] != count or field["feeds_back"] is not False
                    or ("state" in field) != (count == intervals + 1)):
                raise ValueError(f"Unexpected validation record at call {count}")
    if count != intervals + 1:
        raise ValueError(f"Expected {intervals + 1} records, got {count}")
    summary = field["summary"]
    frozen = restored == "frozen"
    if state_path:
        saved = state_path.read_bytes()
        with (directory / "trech_provenance.jsonl").open() as stream:
            inputs = json.loads(next(stream))["scenario_sources"]["data"]
        digest = hashlib.sha256(saved).hexdigest()
        if not any(item["sha256"] == digest for item in inputs):
            raise ValueError("Restored field file missing from run provenance")
        if frozen and field["state"] != json.loads(saved):
            raise ValueError("Frozen grading changed the transferred state")
    if (summary["reference_kind"] != "teacher" or summary["independent_anchor"] is not False
            or summary["graded_cells"] != intervals * cells or len(summary["phases"]) != 3
            or any(summary["compute_budget"][k] != v for k, v in BUDGET.items())
            or summary.get("restored") != restored
            or summary.get("frozen", False) is not frozen):
        raise ValueError("Unexpected grading population, evidence source, compute budget or restore mode")
    phases = [comparison(phase) for phase in summary["phases"]]
    if [row["calls"] for row in phases] != [[i + 1, i + intervals // 3] for i in range(0, intervals, intervals // 3)]:
        raise ValueError("Grading windows do not partition the expected intervals")
    return field["state"], dict(overall=comparison(summary), phases=phases)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trech", type=Path)
    parser.add_argument("scenario", choices=CASES)
    parser.add_argument("output", type=Path)
    parser.add_argument("--held-out", type=float, nargs="+", metavar="K",
                        help="held-out temperatures (default: the scenario's list in CASES)")
    parser.add_argument("--train-at", type=float, nargs="+", metavar="K",
                        help="learn at these temperatures in turn (default: the scenario's own)")
    parser.add_argument("--jobs", type=int, default=3, help="held-out runs side by side (default 3)")
    parser.add_argument("--law-checker", type=Path, help="test_formal_laws binary: replay the arbiter's laws")
    parser.add_argument("--require-gain", action="store_true")
    parser.add_argument("--require-windows", action="store_true")
    args = parser.parse_args()
    name = args.scenario
    param, default, held, _, _ = CASES[name]
    train_at = args.train_at or [default]
    held = args.held_out or [t for t in held if t not in train_at]
    if set(train_at) & set(held) or len(set(held)) != len(held):
        parser.error("held-out temperatures must be distinct and exclude the training temperatures")
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    state_path = out / "state.json"
    env = dict(os.environ, TRECH_COMPUTE_BUDGET=json.dumps(BUDGET))
    env.pop("TRECH_FIELD_MODELS", None)
    report = dict(scenario=name, reference_kind="teacher", independent_anchor=False,
                  compute_budget=BUDGET, parameter=param)

    def run(label: str, temperature: float, source: Path | None, frozen: bool, rows: bool = False) -> tuple[dict, dict]:
        target = out / label
        cmd = [str(args.trech.resolve()), "run", f"examples/scenarios/{name}/{name}.js",
               "--strict-config", "--param", f"{param}={temperature:g}",
               "--param", "export_field_state=true", "--param", "record_field_arbitration=true",
               "--output", str(target)]
        if source:
            cmd.extend(["--param", f"{'frozen' if frozen else 'continue'}_field_state={json.dumps(str(source))}"])
        if rows:
            cmd.extend(["--param", "export_field_rows=true"])
        with (out / f"{label}.log").open("w") as log:
            subprocess.run(cmd, check=True, cwd=ROOT, env=env, stdout=log)
        state, result = grade(target, name, ("frozen" if frozen else "continued") if source else None, source)
        if frozen and args.law_checker:
            laws = out / f"{label}.laws.json"
            check = subprocess.run([str(args.law_checker.resolve()), "--recorded-arbitration",
                                    str(target / "trech_hook_emits.jsonl"), str(state_path), str(laws)],
                                   cwd=ROOT, capture_output=True, text=True)
            if check.returncode:
                raise ValueError(f"{label}: a proved arbiter law does not hold on this run:\n{check.stdout[-2000:]}")
            result["laws"] = json.loads(laws.read_text())
        return dict(temperature_k=temperature, **result), state

    def show(label: str, row: dict) -> None:
        for window in [row["overall"], *row["phases"]]:
            print(name, label, window["calls"], f'{window["arbitrated_rmse"]:.7g} K vs',
                  window["best_full_method"], f'{window["best_full_rmse"]:.7g} K', flush=True)

    # Only a run that another one continues saves its training rows; the deployed state has none.
    report["train"], source = [], None
    for i, temperature in enumerate(train_at):
        more = i + 1 < len(train_at)
        label = f"train_{temperature:g}k" if len(train_at) > 1 else "train"
        row, state = run(label, temperature, source, False, rows=more)
        source = out / f"learned_{i + 1}.json" if more else state_path
        source.write_text(json.dumps(state, allow_nan=False))
        report["train"].append(row)
        show(label, row)
    labels = [f"held_out_{temperature:g}k" for temperature in held]
    with ThreadPoolExecutor(max(1, args.jobs)) as pool:
        report["held_out"] = dict(zip(labels, pool.map(lambda pair: run(*pair, state_path, True)[0], zip(labels, held))))
    for label in labels:
        show(label, report["held_out"][label])
    (out / "comparison.json").write_text(json.dumps(report, indent=2, allow_nan=False) + "\n")
    held_out = report["held_out"].values()
    if (args.require_gain or args.require_windows) and not all(r["overall"]["beats_best_full"] for r in held_out):
        return 1
    worse = [w for r in held_out for w in r["phases"]
             if w["arbitrated_rmse"] > w["best_full_rmse"] * (1 + 1e-12)]
    return int(args.require_windows and bool(worse))


if __name__ == "__main__":
    raise SystemExit(main())
