#!/usr/bin/env python3
"""Engine field evolution never feeds back: the lamp's and the furnace's own output is the same
with their validation companion's `ctx.evolveField` on or off.

Each scenario runs on short settings with validation disabled, learning, exporting and
replaying the exported state frozen. Checks, per scenario:
- the `false` run writes no `field_evolution` emit; the `true` run writes one per frame or tick,
  each with `feeds_back: false`, and its final summary labels the grading
  `reference_kind: "teacher"` with `independent_anchor: false`;
- `record_field_arbitration` (on in the exporting run) adds one `arbitration_record` per frame or
  tick and changes nothing else in the field records;
- the final state travels through a JSON file without reservoir rows or changes on replay;
- with `export_field_rows` the state also carries the learners' rows, and a run that continues from it
  (`continue_field_state`) goes on learning: more learner calls, a changed state, no feedback;
- contradictory options (frozen and continued at once, rows without a state) stop the run;
- every other emit is byte-identical across all runs, in the same order (the normal path:
  the scenario's states, frames and summaries);
- the run's scores agree apart from the emit count, the per-callback emit guardrail (the
  companion reserves one emit) and the law checks the lattice methods record when they are built.

Usage: test_field_evolution_invariant.py <path to trech>
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCENARIOS = {
    "lava_lamp": ["--param", "duration_s=30", "--param", "simulation_ticks=10"],
    "glass_from_sand": ["--param", "simulation_ticks=20"],
}
# Score fields the companion's own emits and lattice builds change by design.
COMPANION_SCORE_FIELDS = {"hook_emit_count", "hooks_guardrail_max_emits_per_callback", "law_checks"}

# Learner capacity is timed on the host unless pinned, so only pinned runs repeat their field
# records exactly. The two runs whose records are compared use this budget.
BUDGET = dict(hardware_threads=4, torch_threads=1, memory_bytes=16 * 1024**3,
              gflops=300, memory_fraction=0.05, seconds_per_call=0.05)

# Option combinations that must stop the run, and what the run must say.
REFUSED = {"both": "Use either frozen_field_state or continue_field_state",
           "rows_only": "export_field_rows needs export_field_state=true"}

failures: list[str] = []


def check(ok: bool, message: str) -> None:
    if not ok:
        failures.append(message)
        print("FAIL:", message, file=sys.stderr)


def run(trech: str, name: str, mode: str, out: Path) -> Path:
    script = ROOT / "examples" / "scenarios" / name / f"{name}.js"
    target = out / f"{name}_{mode}"
    cmd = [trech, "run", str(script), "--strict-config", *SCENARIOS[name],
           "--param", f"engine_field_evolution={json.dumps(mode != 'off')}", "--output", str(target)]
    if mode in ("export", "frozen", "rows", "continued"):
        cmd.extend(["--param", "export_field_state=true"])
    if mode == "export":
        cmd.extend(["--param", "record_field_arbitration=true"])
    if mode in ("rows", "rows_only"):
        cmd.extend(["--param", "export_field_rows=true"])
    if mode in ("frozen", "both"):
        cmd.extend(["--param", f"frozen_field_state={json.dumps(str(out / (name + '.json')))}"])
    if mode in ("continued", "both"):
        cmd.extend(["--param", f"continue_field_state={json.dumps(str(out / (name + '.rows.json')))}"])
    env = dict(os.environ)
    if mode in ("on", "export"):
        env["TRECH_COMPUTE_BUDGET"] = json.dumps(BUDGET)
    result = subprocess.run(cmd, cwd=ROOT, env=env, capture_output=True, text=True)
    if mode in REFUSED:
        check(result.returncode != 0 and REFUSED[mode] in result.stderr + result.stdout,
              f"{name}: {mode} should stop the run with '{REFUSED[mode]}'")
        return target
    if result.returncode != 0:
        raise SystemExit(f"{name} (field evolution {mode}) failed:\n{result.stderr[-2000:]}")
    return target


def records(target: Path) -> tuple[list[str], list[dict]]:
    normal, fields = [], []
    with (target / "trech_hook_emits.jsonl").open() as stream:
        for line in stream:
            emit = json.loads(line)
            if emit.get("tag") == "field_evolution":
                fields.append(emit["payload"])
            else:
                normal.append(line)
    return normal, fields


def without_timing(value):
    """The record without wall-clock fields, the only ones two identical runs may differ in."""
    if isinstance(value, dict):
        return {k: without_timing(v) for k, v in value.items() if "seconds" not in k and "wall" not in k}
    if isinstance(value, list):
        return [without_timing(v) for v in value]
    return value


def transfer(trech: str, name: str, out: Path, normal: list[str], plain: list[dict]) -> None:
    count = len(plain)
    for mode in ("export", "frozen"):
        other, fields = records(run(trech, name, mode, out))
        check(other == normal, f"{name}: {mode} changed the scenario's own emits")
        check(len(fields) == count and all(r.get("feeds_back") is False for r in fields),
              f"{name}: {mode} lost field observations or their validation label")
        check(all("state" not in r for r in fields[:-1]), f"{name}: state emitted on an intermediate frame")
        state = fields[-1]["state"]
        summary = fields[-1]["summary"]
        if mode == "export":
            taken = [r.pop("arbitration_record", None) for r in fields]
            check(all(t and t["format"] == "trech_arbitration_record_v1" for t in taken),
                  f"{name}: record_field_arbitration did not record every call")
            fields[-1].pop("state")
            check(without_timing(fields) == without_timing(plain),
                  f"{name}: recording the arbitration changed the field records")
            check(state["format"] == "trech_field_evolution_v1", f"{name}: wrong field state format")
            learners = [state["method_states"]["learned_operator"]["learner"], *state["arbiter"]["learners"]]
            for learner in learners:
                for law in [learner["pooled"], *learner["leaves"]]:
                    check("rows" not in law and (not law["fitted"] or "gram_inverse" in law),
                          f"{name}: expected fit statistics without training rows")
            (out / (name + ".json")).write_text(json.dumps(state, allow_nan=False))
        else:
            check(summary.get("restored") == "frozen" and summary.get("frozen") is True,
                  f"{name}: replay did not use a frozen field state")
            check(state == json.loads((out / (name + ".json")).read_text()), f"{name}: frozen grading changed the exported state")


def learner_states(state: dict) -> dict[str, dict]:
    out = {"learned_operator": state["method_states"]["learned_operator"]["learner"]}
    out.update({f"error law {i}": v for i, v in enumerate(state["arbiter"]["learners"])})
    return out


def continued(trech: str, name: str, out: Path, normal: list[str]) -> None:
    states = {}
    for mode in ("rows", "continued"):
        other, fields = records(run(trech, name, mode, out))
        check(other == normal, f"{name}: {mode} changed the scenario's own emits")
        check(bool(fields) and all(r.get("feeds_back") is False for r in fields), f"{name}: {mode} lost its validation label")
        summary = fields[-1]["summary"]
        check(summary.get("restored") == ("continued" if mode == "continued" else None) and not summary.get("frozen"),
              f"{name}: {mode} has the wrong restore label ({summary.get('restored')}, frozen {summary.get('frozen')})")
        states[mode] = fields[-1]["state"]
        if mode == "rows":
            (out / (name + ".rows.json")).write_text(json.dumps(states[mode], allow_nan=False))
    before, after = learner_states(states["rows"]), learner_states(states["continued"])
    for key, learner in before.items():
        check(all("rows" in leaf for leaf in learner["leaves"]), f"{name}: {key} was exported without its rows")
        check(after[key]["calls"] > learner["calls"], f"{name}: {key} did not go on learning")
    for mode in REFUSED:
        run(trech, name, mode, out)


def scenario(trech: str, name: str, out: Path) -> None:
    on, off = run(trech, name, "on", out), run(trech, name, "off", out)
    normal, field = records(on)
    off_lines, off_fields = records(off)
    check(not off_fields,
          f"{name}: engine_field_evolution=false still emitted field_evolution")
    check(len(field) >= 2, f"{name}: the companion emitted {len(field)} field_evolution records")
    check(all(r.get("feeds_back") is False and "state" not in r for r in field),
          f"{name}: expected no feedback or exported state by default")
    summary = field[-1].get("summary", {}) if field else {}
    check(summary.get("reference_kind") == "teacher" and summary.get("independent_anchor") is False,
          f"{name}: the final summary does not label its teacher reference")
    check(normal == off_lines,
          f"{name}: the normal-path emits differ with engine field evolution on ({len(normal)} vs {len(off_lines)} lines)")
    check(all("arbitration_record" not in r for r in field), f"{name}: arbitration recorded without being asked")
    transfer(trech, name, out, normal, field)
    continued(trech, name, out, normal)
    score_on = json.loads((on / "trech_scores.jsonl").read_text().splitlines()[-1])
    score_off = json.loads((off / "trech_scores.jsonl").read_text().splitlines()[-1])
    differing = {k for k in set(score_on) | set(score_off) if score_on.get(k) != score_off.get(k)}
    check(differing <= COMPANION_SCORE_FIELDS,
          f"{name}: scores differ beyond the companion's own fields: {sorted(differing - COMPANION_SCORE_FIELDS)}")
    print(f"{name}: {len(normal)} normal-path emits identical, {len(field)} field_evolution emits, "
          f"score fields that differ: {sorted(differing)}")


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    trech = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="trech_field_invariant_") as tmp, ThreadPoolExecutor(len(SCENARIOS)) as pool:
        for done in [pool.submit(scenario, trech, name, Path(tmp)) for name in SCENARIOS]:  # independent: side by side
            done.result()
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
