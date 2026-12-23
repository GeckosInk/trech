#!/usr/bin/env python3
"""Every residual authored law in the migration ledger is reported at runtime, and nothing else is.

`tools/validation/js_law_audit.json` lists, per scenario with a residual, the laws its run reports
through `ctx.authored` / `TRECH_TRACE.authored` (`authored_laws`). This test runs each of those
scenarios for 3 events (or its entry's `ledger_events`, when a law acts later, with the scenario
values in `ledger_params`, when those make it act sooner) with `--trace summary` and checks the run
summary's `authored` map with
`trech_validation.authored_ledger`: every listed law ran at least once (`missing` empty) and the
scenario's own path reported no law the ledger does not list (`unlisted` empty).

A scenario that needs the PubChem cache (`beaker_water_n_pentane`, `elephants_toothpaste`,
`polyurethane_foam`) is skipped, not failed, when `TRECH_PUBCHEM_CACHE_DIR` is unset or misses
it. Offline cases check that the checker reports a missing law, an unlisted law, an untraced run
and a scenario with no ledger entry.

Usage: test_authored_ledger.py <path to trech>
"""
from __future__ import annotations

import concurrent.futures
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "validation"))
from trech_validation.authored_ledger import check_run, load_ledger  # noqa: E402


def run_scenario(trech: str, work: Path, scenario: str, entry: dict):
    out = work / Path(scenario).stem
    events = entry.get("ledger_events", 3)
    params = [arg for name, value in entry.get("ledger_params", {}).items()
              for arg in ("--param", f"{name}={json.dumps(value)}")]
    proc = subprocess.run([trech, "run", scenario, "--events", str(events), "--trace", "summary", "--output", str(out),
                           *params],
                          cwd=ROOT, capture_output=True, text=True, timeout=600)
    if proc.returncode != 0 and "PubChem cache miss" in proc.stderr:
        return scenario, "skip", "PubChem cache missing"
    if proc.returncode != 0:
        return scenario, "fail", f"exit {proc.returncode}: {proc.stderr[-300:]}"
    report = check_run(out, scenario=scenario)
    if report["state"] != "ok":
        return scenario, "fail", f"{report['state']} missing={report['missing']} unlisted={report['unlisted']}"
    return scenario, "pass", ", ".join(f"{law}×{report['reported'][law]}" for law in report["expected"]) or "no in-run law"


def offline(work: Path) -> list[str]:
    ledger = {"s.js": {"authored_laws": ["a.law", "b.law"]}, "plain.js": {"residual": ""}}
    problems = []

    def fake(name: str, authored: dict | None) -> Path:
        run = work / name
        run.mkdir()
        if authored is not None:
            (run / "trech_trace.jsonl").write_text(json.dumps(
                {"msg": "run attribution summary", "data": {"authored": authored}}) + "\n")
        return run

    cases = [("ok", {"a.law": 3, "b.law": 1}, "s.js", "ok", [], []),
             ("missing", {"a.law": 3}, "s.js", "mismatch", ["b.law"], []),
             ("unlisted", {"a.law": 1, "b.law": 1, "c.law": 2}, "s.js", "mismatch", [], ["c.law"]),
             ("untraced", None, "s.js", "untraced", [], []),
             ("no_entry", {}, "plain.js", "no_ledger_entry", [], [])]
    for name, authored, scenario, state, missing, unlisted in cases:
        report = check_run(fake(name, authored), ledger, scenario=scenario)
        if (report["state"], report["missing"], report["unlisted"]) != (state, missing, unlisted):
            problems.append(f"offline {name}: {report}")
    return problems


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    trech = str(Path(sys.argv[1]).resolve())
    ledger = load_ledger()
    scenarios = sorted(k for k, v in ledger.items() if "authored_laws" in v)
    failed = 0
    with tempfile.TemporaryDirectory(prefix="trech_authored_ledger_") as tmp:
        work = Path(tmp)
        for problem in offline(work):
            print("FAIL " + problem)
            failed += 1
        with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
            results = list(pool.map(lambda s: run_scenario(trech, work, s, ledger[s]), scenarios))
    skipped = 0
    for scenario, state, detail in results:
        print(f"{state.upper():<5} {scenario}: {detail}")
        failed += state == "fail"
        skipped += state == "skip"
    print(f"{len(results) - failed - skipped}/{len(results)} ledgered scenarios report exactly their authored laws"
          f" ({skipped} skipped)")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
