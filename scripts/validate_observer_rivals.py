#!/usr/bin/env python3
"""Let the engine choose between two trained photon observers, on independent Geant4 evidence.

`particle_observer_cascade` has one meso observer model. Its archived first campaign is a rival:
the same band, the same two outputs, fewer training runs. This script grades both on stored Geant4
Monte Carlo tallies of conditions neither was trained on:

  1. a learning run gives the engine's `ctx.cascade` arbiter the `evidence` rows, one per call;
  2. a second run deploys what it learned, frozen, on the `held_out` rows: other compositions,
     photon energies and path lengths.

Both runs record what the arbiter saw, and --law-checker (test_formal_laws) replays the records
against the arbiter's proved laws. Exit status is nonzero when a run or a law fails; --require-no-loss
also fails if the frozen choice is worse than any fixed choice (either model alone and their mean) on
the held-out rows. Choosing the best one everywhere is a tie and passes.

--harvest runs Geant4 afresh (104 runs, about a minute with --jobs 6) and writes a new evidence table
to OUT/evidence.json instead of using the committed one.
"""
from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import math
import os
from pathlib import Path
import random
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SCENARIO = ROOT / "examples/scenarios/particle_observer_cascade/particle_observer_cascade.js"
EVIDENCE = ROOT / "data/particle_observer/rival_evidence.json"
OUTPUTS = ("uncollided_fraction", "deposited_energy_fraction")
MODELS = ("particle_observer", "particle_observer_first")
# Neither campaign used these compositions, energies or half lengths.
CAMPAIGN = {
    "evidence": (("propanol_proxy", "formamide_proxy", "propylene_glycol_proxy"),
                 (10.6, 13.7, 16.2, 18.6, 24.3, 27.6), (0.45, 1.1, 2.1, 5.2)),
    "held_out": (("alanine_proxy", "heptane_proxy"), (11.4, 14.6, 20.2, 25.5), (0.6, 1.9, 3.5, 6.6)),
}


def records(path: Path) -> list[dict]:
    return [json.loads(line) for line in path.read_text().splitlines() if line.strip()]


def run(binary: Path, out: Path, params: dict, seed: int | None = None) -> None:
    command = [str(binary), "run", str(SCENARIO), "--output", str(out)]
    if seed is not None:
        command += ["--seed", str(seed)]
    for key, value in params.items():
        command += ["--param", f"{key}={json.dumps(value)}"]
    out.mkdir(parents=True, exist_ok=True)
    # The engine appends to its record files, so a repeated run into OUT must start without them.
    for old in out.glob("trech_*.jsonl"):
        old.unlink()
    with (out / "run.log").open("w") as log:
        subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=900)


def harvest(binary: Path, out: Path, events: int, jobs: int) -> dict:
    cases = [dict(split=split, material=m, energy_kev=e, half_length_mm=length)
             for split, (materials, energies, lengths) in CAMPAIGN.items()
             for m in materials for e in energies for length in lengths]

    def one(item):
        index, case = item
        name = f"{case['split']}_{case['material']}_{case['energy_kev']:g}kev_{case['half_length_mm']:g}mm"
        directory, seed = out / "geant4" / name, 20261223 + index
        run(binary, directory, {"material": case["material"], "energy_kev": case["energy_kev"],
                                "half_length_mm": case["half_length_mm"], "events": events}, seed)
        score = records(directory / "trech_scores.jsonl")[-1]
        provenance = records(directory / "trech_provenance.jsonl")[-1]
        said = next(e["payload"] for e in records(directory / "trech_hook_emits.jsonl") if e["tag"] == "observer_prediction")
        assert score["primaries_emitted"] == events
        sigma, energy_mev = said["molecular_sigma_barn"], case["energy_kev"] / 1000
        uncollided = score["primaries_uncollided_fraction"]
        return dict(case, id=name, seed=seed, events=events,
                    inputs=dict(molecule_phot_barn=sigma["phot"], molecule_compt_barn=sigma["compt"],
                                molecule_Rayl_barn=sigma["Rayl"], photon_energy_kev=case["energy_kev"],
                                molecule_areal_density_barn_inv=said["molecule_areal_density_barn_inv"]),
                    labels=dict(uncollided_fraction=uncollided,
                                deposited_energy_fraction=score["system_event_edep_mean_mev"] / energy_mev),
                    standard_error=dict(uncollided_fraction=math.sqrt(uncollided * (1 - uncollided) / events),
                                        deposited_energy_fraction=score["system_event_edep_stderr_mev"] / energy_mev),
                    config_hash=provenance["config_hash"], geant4_version=provenance["geant4_version"])

    with ThreadPoolExecutor(jobs) as pool:
        rows = list(pool.map(one, enumerate(cases)))
    # The arbiter sees one row per call: a fixed shuffle keeps its call order from being a sweep.
    random.Random(20261223).shuffle(rows)
    return dict(schema="trech_observer_rival_evidence_v1",
                label_source="Geant4 Monte Carlo tallies (QBBC_LIV) of runs neither observer was trained on; no analytic labels",
                inputs_source="the scenario's own Geant4-trained atomic and molecular response and live number density",
                rows=rows)


def grade(directory: Path, rows: list[dict]) -> dict:
    emits = [e["payload"] for e in records(directory / "trech_hook_emits.jsonl") if e["tag"] == "observer_rivals"]
    if [e["id"] for e in emits] != [r["id"] for r in rows]:
        raise ValueError(f"{directory}: the run did not grade every row")
    squares: dict[str, list[float]] = {}
    chosen: dict[str, int] = {}
    for emit, row in zip(emits, rows):
        record = emit["arbitration"]["arbitration_record"]
        names, count = record["options"]["methods"], len(OUTPUTS)
        fields = emit["arbitration"]["fields"]
        reference = [row["labels"][f] for f in fields]
        for m, name in enumerate(names):
            values = record["predictions"][m * count:(m + 1) * count]
            squares.setdefault(name, []).append(sum((v - r) ** 2 for v, r in zip(values, reference)) / count)
        squares.setdefault("arbitrated", []).append(
            sum((emit["chosen"][f] - r) ** 2 for f, r in zip(fields, reference)) / count)
        name = names[record["selection"][0]]
        chosen[name] = chosen.get(name, 0) + 1
    rmse = {name: math.sqrt(sum(v) / len(v)) for name, v in squares.items()}
    single = {name: value for name, value in rmse.items() if name != "arbitrated"}
    best = min(single, key=single.get)
    oracle = [min(squares[name][i] for name in single) for i in range(len(rows))]
    # The tallies' own statistical error: the RMSE a perfect prediction would score.
    noise = math.sqrt(sum(r["standard_error"][f] ** 2 for r in rows for f in OUTPUTS) / (len(OUTPUTS) * len(rows)))
    return dict(rows=len(rows), rmse=rmse, best_single=best, loses_to_best_single=rmse["arbitrated"] > single[best] * (1 + 1e-12),
                oracle_rmse=math.sqrt(sum(oracle) / len(oracle)), tally_standard_error=noise, selected=chosen)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", type=Path, default=ROOT / "build/rel/trech")
    parser.add_argument("--law-checker", type=Path, help="the test_formal_laws binary")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, default=EVIDENCE)
    parser.add_argument("--harvest", action="store_true", help="run Geant4 afresh into OUT/evidence.json")
    parser.add_argument("--events", type=int, default=60000, help="photons per harvested run")
    parser.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    parser.add_argument("--require-no-loss", action="store_true")
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    path = args.evidence.resolve()
    if args.harvest:
        path = out / "evidence.json"
        table = harvest(args.binary.resolve(), out, args.events, args.jobs)
        rows = table.pop("rows")
        path.write_text(json.dumps(table)[:-1] + ', "rows": [\n' + ",\n".join("  " + json.dumps(r) for r in rows) + "\n]}\n")
    table = json.loads(path.read_text())
    report = dict(format="trech_observer_rivals_v1", evidence_sha256=hashlib.sha256(path.read_bytes()).hexdigest())
    passed = True
    for split, state in (("evidence", None), ("held_out", out / "state.json")):
        rows = [r for r in table["rows"] if r["split"] == split]
        subset = out / f"rows_{split}.json"
        subset.write_text(json.dumps(dict(table, rows=rows)))
        params = {"rival_rows": str(subset), "events": 1}
        if state:
            params["rival_state"] = str(state)
        directory = out / split
        run(args.binary.resolve(), directory, params)
        if not state:
            learned = next(e["payload"] for e in records(directory / "trech_hook_emits.jsonl") if e["tag"] == "observer_rival_state")
            (out / "state.json").write_text(json.dumps(learned))
        result = grade(directory, rows)
        if args.law_checker:
            check = subprocess.run([str(args.law_checker.resolve()), "--recorded-rivals",
                                    str(directory / "trech_hook_emits.jsonl"), str(state or "-"), str(directory / "laws.json")],
                                   capture_output=True, text=True)
            print(check.stdout.splitlines()[0] if check.stdout else check.stderr)
            result["laws_hold"] = check.returncode == 0
            passed = passed and result["laws_hold"]
        report[split] = result
        print(f"{split}: " + ", ".join(f"{k} {v:.5f}" for k, v in result["rmse"].items())
              + f"; best single {result['best_single']}; oracle {result['oracle_rmse']:.5f}; "
              f"tally noise {result['tally_standard_error']:.5f}; chosen {result['selected']}")
    report["passed"] = passed
    (out / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    if args.require_no_loss and report["held_out"]["loses_to_best_single"]:
        print("the frozen choice is worse than the best fixed choice on the held-out rows")
        return 1
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
