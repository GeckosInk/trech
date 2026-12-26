#!/usr/bin/env python3
"""Measure the furnace operators' ``routing_domain`` on several lattice sizes, then check others.

With ``grouping=domain`` the engine gives each furnace cell, and each pair of neighbouring cells,
the operator whose measured training range covers it. Two of those ranges are over fractions of
the cell's content (melted, bound in glass). A cell holds a whole number of batches, so one lattice
size can only produce a few fractions: a 6-cell lattice reaches 0.80 and then 0.90 of the silica,
while a 4-cell one reaches 0.848 and 0.853. Ranges measured on one size (as they were until
2026-12-26) therefore leave the other sizes' cells between two operators.

This script runs the furnace on four sizes and eight temperatures, measures the ranges over all of
them with ``trech-measure-routing-domain``'s own code and writes them into the models. It then runs
sizes and temperatures it did not measure, with and without declared materials, and records how
often the engine's choice agrees and whether the product is the same.

    PYTHONPATH=tools/torch build/render-venv/bin/python tools/torch/build_glass_routing_domains.py

``--check-only`` skips the measurement and re-grades the committed models; ``--work`` moves the
runs (about 2 GB, removed at the end unless ``--keep-runs``).
"""
from __future__ import annotations

import argparse
import json
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from trech_torch.dataset import harvest_table
from trech_torch.routing_domain import measure, write_block

ROOT = Path(__file__).resolve().parents[2]
SCENARIO = "examples/scenarios/glass_from_sand/glass_from_sand.js"
RECORD = "data/glass_furnace_operators/routing_build_record.json"
MEASURE_SIZES = (4, 6, 7, 9)
MEASURE_TEMPERATURES_K = (1500, 1540, 1600, 1640, 1700, 1780, 1840, 1880)
HELD_OUT_SIZES = (5, 8, 10, 11, 12)
HELD_OUT_TEMPERATURES_K = (1560, 1650, 1750, 1820)
CELL_FEATURES = ["melt_fraction", "glass_silica_fraction"]
PAIR_FEATURES = ["lo_melt_fraction", "hi_melt_fraction", "lo_glass_silica_fraction", "hi_glass_silica_fraction"]
CELL_DIRS = ("data/glass_furnace_operators", "data/glass_furnace_operators_trained")

# harvest tag -> (features, model files)
POPULATIONS = {}
for kind in ("batch_solid", "melt", "glass"):
    POPULATIONS[f"thermal_sample_{kind}"] = (CELL_FEATURES, [f"{d}/thermal_{kind}.json" for d in CELL_DIRS])
    if kind != "glass":  # no reaction law was trained on formed glass
        POPULATIONS[f"chemistry_sample_{kind}"] = (CELL_FEATURES, [f"{d}/chemistry_{kind}.json" for d in CELL_DIRS])
for pair in ("batch_solid__batch_solid", "batch_solid__glass", "batch_solid__melt", "glass__glass", "glass__melt", "melt__melt"):
    POPULATIONS[f"pair_state_sample_{pair}"] = (PAIR_FEATURES, [f"data/glass_furnace_operators/conduction_{pair}.json"])


def furnace(binary: str, out: Path, **params) -> Path:
    command = [binary, "run", SCENARIO]
    for name, value in {"engine_field_evolution": False, **params}.items():
        command += ["--param", f"{name}={json.dumps(value)}"]
    shutil.rmtree(out, ignore_errors=True)
    done = subprocess.run(command + ["--output", str(out)], cwd=ROOT, capture_output=True, text=True)
    if done.returncode != 0:
        raise SystemExit(f"{out.name}: {done.stderr.strip().splitlines()[-1:]}")
    provenance = json.loads((out / "trech_provenance.jsonl").read_text().splitlines()[-1])
    if provenance.get("hook_emit_dropped_count"):
        raise SystemExit(f"{out.name}: the run dropped emitted rows")
    return out


def summary(run: Path) -> dict:
    with (run / "trech_hook_emits.jsonl").open() as lines:
        for line in lines:
            if '"glass_furnace_summary"' in line:
                record = json.loads(line)
                if record.get("tag") == "glass_furnace_summary":
                    return record["payload"]
    raise SystemExit(f"{run}: no furnace summary")


def measure_domains(binary: str, work: Path, jobs: int) -> list:
    points = [(n, t) for n in MEASURE_SIZES for t in MEASURE_TEMPERATURES_K]
    with ThreadPoolExecutor(jobs) as pool:
        runs = list(pool.map(lambda p: str(furnace(
            binary, work / f"measure_{p[0]}_{p[1]}", grouping="declared", physics_source="reference",
            emit_training_rows=True, cells_per_side=p[0], furnace_temperature_k=p[1])), points))
    source = {"measured_by": "tools/torch/build_glass_routing_domains.py", "cells_per_side": list(MEASURE_SIZES),
              "furnace_temperature_k": list(MEASURE_TEMPERATURES_K), "source": "hook_emits", "expand": "samples"}
    measured = []
    for tag, (features, models) in POPULATIONS.items():
        rows, _ = harvest_table(runs, source="hook_emits", tag=tag, expand="samples")
        block = measure(rows, features)
        block["source"] = {**source, "tag": tag}
        for model in models:
            write_block(ROOT / model, block)
        measured.append({"tag": tag, "n_rows": block["n_rows"], "models": models,
                         "ranges": {f: [block["min"][i], block["max"][i]] for i, f in enumerate(features)}})
        print(tag, block["n_rows"], measured[-1]["ranges"], flush=True)
    return measured


def grade(binary: str, work: Path, jobs: int, points: list) -> list:
    def one(point):
        n, t, grouping = point
        run = furnace(binary, work / f"check_{n}_{t}_{grouping}", grouping=grouping, cells_per_side=n, furnace_temperature_k=t)
        return summary(run)
    todo = [(n, t, g) for n, t in points for g in ("declared", "domain")]
    with ThreadPoolExecutor(jobs) as pool:
        result = dict(zip(todo, pool.map(one, todo)))
    rows = []
    for n, t in points:
        declared, routed = result[(n, t, "declared")], result[(n, t, "domain")]
        cells, pairs = routed["domain_routing"], routed["domain_routing"]["pair_routing"]
        rows.append({
            "cells_per_side": n, "furnace_temperature_k": t, "cell_agreement": cells["agreement"],
            "pair_agreement": pairs["agreement"], "cells_in_gap": cells["nearest_in_gap"], "pairs_in_gap": pairs["nearest_in_gap"],
            "disagreements": {**cells["disagreements"], **pairs["disagreements"]},
            "glass_units": routed["product"]["glass_units"], "glass_units_declared": declared["product"]["glass_units"],
            "same_product": routed["product"] == declared["product"], "same_thermal": routed["thermal"] == declared["thermal"],
        })
        r = rows[-1]
        print(f"{n:3d} {t} K cells {r['cell_agreement']:.4f} pairs {r['pair_agreement']:.4f} glass {r['glass_units']} vs "
              f"{r['glass_units_declared']} {'same' if r['same_product'] else 'DIFFERENT'} {r['disagreements'] or ''}", flush=True)
    return rows


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--binary", default="build/rel/trech")
    parser.add_argument("--work", default="build/glass_routing_sizes")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--check-only", action="store_true")
    parser.add_argument("--keep-runs", action="store_true")
    args = parser.parse_args()
    binary, work = str((ROOT / args.binary).resolve()), (ROOT / args.work).resolve()
    record_path = ROOT / RECORD
    record = json.loads(record_path.read_text()) if args.check_only else {
        "schema": "trech_glass_routing_domains_v1", "tool": "tools/torch/build_glass_routing_domains.py",
        "measured": measure_domains(binary, work, args.jobs)}
    held_out = [(n, t) for t in HELD_OUT_TEMPERATURES_K for n in HELD_OUT_SIZES]
    measured_sizes = [(n, t) for t in HELD_OUT_TEMPERATURES_K for n in MEASURE_SIZES]
    record["held_out_sizes"] = grade(binary, work, args.jobs, held_out)
    record["measured_sizes_new_temperatures"] = grade(binary, work, args.jobs, measured_sizes)
    if not args.check_only:
        record_path.write_text(json.dumps(record, indent=1) + "\n", encoding="utf-8")
        print(f"wrote {RECORD}")
    if not args.keep_runs and work.is_dir():
        for run in work.iterdir():
            if run.name.startswith(("measure_", "check_")):
                shutil.rmtree(run)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
