#!/usr/bin/env python3
"""Grade frozen field selection at held-out temperatures against each scenario's teacher.

Writes the two runs, the transferred state and comparison.json under a new directory.
A completed measurement can show a loss. Use --require-gain to gate on the overall
held-out comparison with every full-coverage method, including persistence.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
# Parameter, default, held-out temperature (K), graded intervals, cells per interval.
CASES = {
    "lava_lamp": ("heater_temperature_k", 333.15, 318, 120, 24),
    "glass_from_sand": ("furnace_temperature_k", 1750, 1820, 150, 216),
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


def grade(directory: Path, name: str, frozen: bool) -> tuple[dict, dict]:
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
    if frozen:
        saved = (directory.parent / "state.json").read_bytes()
        with (directory / "trech_provenance.jsonl").open() as stream:
            inputs = json.loads(next(stream))["scenario_sources"]["data"]
        digest = hashlib.sha256(saved).hexdigest()
        if not any(item["sha256"] == digest for item in inputs):
            raise ValueError("Frozen field file missing from run provenance")
        if field["state"] != json.loads(saved):
            raise ValueError("Frozen grading changed the transferred state")
    if (summary["reference_kind"] != "teacher" or summary["independent_anchor"] is not False
            or summary["graded_cells"] != intervals * cells or len(summary["phases"]) != 3
            or any(summary["compute_budget"][k] != v for k, v in BUDGET.items())
            or summary.get("restored") != ("frozen" if frozen else None)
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
    parser.add_argument("--require-gain", action="store_true")
    args = parser.parse_args()
    name = args.scenario
    param, default, held, _, _ = CASES[name]
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    state_path = out / "state.json"
    env = dict(os.environ, TRECH_COMPUTE_BUDGET=json.dumps(BUDGET))
    env.pop("TRECH_FIELD_MODELS", None)
    report = dict(scenario=name, reference_kind="teacher", independent_anchor=False,
                  compute_budget=BUDGET, parameter=param)
    for label, temperature in (("train", default), ("held_out", held)):
        target = out / label
        cmd = [str(args.trech.resolve()), "run", f"examples/scenarios/{name}/{name}.js",
               "--strict-config", "--param", f"{param}={temperature}",
               "--param", "export_field_state=true", "--output", str(target)]
        frozen = label == "held_out"
        if frozen:
            cmd.extend(["--param", f"frozen_field_state={json.dumps(str(state_path))}"])
        with (out / f"{label}.log").open("w") as log:
            subprocess.run(cmd, check=True, cwd=ROOT, env=env, stdout=log)
        state, result = grade(target, name, frozen)
        if not frozen:
            state_path.write_text(json.dumps(state, allow_nan=False))
        report[label] = dict(temperature_k=temperature, **result)
        for row in [result["overall"], *result["phases"]]:
            print(name, label, row["calls"], f'{row["arbitrated_rmse"]:.7g} K vs',
                  row["best_full_method"], f'{row["best_full_rmse"]:.7g} K', flush=True)
    (out / "comparison.json").write_text(json.dumps(report, indent=2, allow_nan=False) + "\n")
    return int(args.require_gain and not report["held_out"]["overall"]["beats_best_full"])


if __name__ == "__main__":
    raise SystemExit(main())
