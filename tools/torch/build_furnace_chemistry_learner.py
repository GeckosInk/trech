"""Build the glass furnace's frozen chemistry-odds learner and publish it into data/.

The furnace's ``learn_domains=learn`` mode trains a second online learner, ``furnace_chemistry``,
on the per-channel step odds its chemistry operator drew with (``ctx.react`` ``report_hazards``).
This runs one warm-started pass over the training furnace temperatures (each run starts from the
previous run's state, reservoir rows included), extracts the final state from the last run's
``domain_learning_chemistry`` emit, strips the rows and writes:

* ``--out`` (default ``data/glass_furnace_domain_learner/chemistry.json``), the frozen law that
  ``learn_domains=deploy`` with ``chemistry_learner_model`` loads, and
* ``<out stem>.build_record.json`` beside it: training points, runs, the state's SHA-256, domain
  and call counts.

``--physics-source reference`` trains on the hand-authored chemistry maps the deployed ``operator``
family was distilled from, instead of that family (2026-12-16). Deployed against the ``operator``
family, such a learner carries the distillation's fit error: a wrong teacher, not a scaled one,
for the validation suite's ``glass_chemistry_learner_deploy_wrong_teacher_1820k``. Its provenance
and build record name the teacher and mark it ``negative_control``.

Since 2026-12-21 the build record also carries ``own_error``: the learner's steady-state
prequential (predict-then-learn) RMSE per target in its final training run, read from that
run's ``glass_furnace_summary`` (``domain_learning.chemistry.steady.routed_rmse``). It is the
error the learner showed on its own training data once its domains had settled, and the
validation suite sets the deploy case's per-channel odds gates from it, so the gates come from
the learner rather than from the held-out runs they grade. ``--annotate <build_record>`` adds
it to an existing record without retraining, after checking that the record's final run still
has the SHA-256 the state's provenance names. ``--final-run DIR`` reads a repeat of that final
run instead (a later engine reports more): it is accepted only if the learner state it exports
is the committed state, field for field.

Since 2026-12-23 ``own_error`` also holds ``steady_signed_error``: the mean signed prequential
error per target over the same calls, with a standard error over 20 contiguous batches of calls
(``TRECH_DOMAIN_LEARNING.signedError``). The deploy case's signed-odds limits come from it.

``--reuse-runs`` adopts existing run directories ``<campaign>/train_<T>`` instead of running them
(they must have been produced with the same parameters). Held-out grading is the validation
suite's ``glass_chemistry_learner_deploy_held_out_1820k``, never part of training.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
from pathlib import Path

from trech_torch import domain_learner as dl

ROOT = Path(__file__).resolve().parents[2]
SCENARIO = "examples/scenarios/glass_from_sand/glass_from_sand.js"
LEARNER, TAG = "furnace_chemistry", "domain_learning_chemistry"
TRAIN = [1500, 1600, 1700, 1750, 1880]
BASE = {"learn_domains": "learn", "grouping": "declared"}


def run(binary: Path, out: Path, params: dict) -> None:
    command = [str(binary), "run", SCENARIO]
    for key, value in params.items():
        command += ["--param", f"{key}={json.dumps(value)}"]
    command += ["--output", str(out)]
    with open(str(out) + ".log", "w") as log:
        subprocess.run(command, cwd=ROOT, check=True, stdout=log, stderr=subprocess.STDOUT)


def own_error(run_dir: Path) -> dict:
    """The learner's steady prequential RMSE per target in one training run (``own_error``)."""
    summary = None
    with open(run_dir / "trech_hook_emits.jsonl") as emits:
        for line in emits:
            if '"glass_furnace_summary"' in line:
                summary = json.loads(line)
    if summary is None:
        raise SystemExit(f"{run_dir}: no glass_furnace_summary emit")
    payload = summary.get("payload", summary)
    steady = (((payload.get("domain_learning") or {}).get("chemistry") or {}).get("steady") or {})
    rmse = steady.get("routed_rmse")
    if not rmse:
        raise SystemExit(f"{run_dir}: no domain_learning.chemistry.steady.routed_rmse")
    signed = steady.get("signed_error")
    return {"steady_prequential_rmse": rmse, "steady_scored": steady.get("scored"),
            "steady_pooled_rmse": steady.get("pooled_rmse"),
            **({"steady_signed_error": signed} if signed else {}),
            "run": run_dir.name,
            "source": "glass_furnace_summary domain_learning.chemistry.steady (final training run)"}


def annotate(record_path: Path, final_run: Path | None = None) -> int:
    record = json.loads(record_path.read_text())
    state = json.loads((ROOT / record["state"]).read_text())
    if final_run is None:
        final = ROOT / record["runs"][-1]
        expected = state["provenance"]["final_run_emits_sha256"]
        if not (final / "trech_hook_emits.jsonl").exists() or dl.sha256(final / "trech_hook_emits.jsonl") != expected:
            raise SystemExit(f"{final}: missing, or not the run the state was built from (SHA-256 differs)")
        record["own_error"] = own_error(final)
    else:
        repeated = dl.strip_rows(dl.final_state(final_run, LEARNER, TAG))
        committed = {k: v for k, v in state.items() if k != "provenance"}
        if json.loads(json.dumps(repeated)) != committed:
            raise SystemExit(f"{final_run}: does not export the committed learner state")
        before = (record.get("own_error") or {}).get("steady_prequential_rmse")
        record["own_error"] = own_error(final_run)
        if before and before != record["own_error"]["steady_prequential_rmse"]:
            raise SystemExit(f"{final_run}: same state but another prequential RMSE than the record's")
        record["own_error"]["repeated_final_run"] = "exports the committed learner state, field for field"
    record_path.write_text(json.dumps(record, indent=2) + "\n")
    print(json.dumps({"record": str(record_path), "own_error": record["own_error"]["steady_prequential_rmse"]}))
    return 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", type=Path, default=ROOT / "build/dev/trech")
    parser.add_argument("--campaign", type=Path, default=None, help="directory for the training runs (required to build)")
    parser.add_argument("--out", type=Path, default=None,
                        help="default data/glass_furnace_domain_learner/chemistry.json, or "
                             "chemistry_wrong_teacher.json with --physics-source reference")
    parser.add_argument("--train", type=float, nargs="+", default=TRAIN)
    parser.add_argument("--reuse-runs", action="store_true")
    parser.add_argument("--annotate", type=Path, default=None,
                        help="add own_error to this existing build record from its final run, then stop")
    parser.add_argument("--final-run", type=Path, default=None,
                        help="with --annotate: a repeat of the final training run (same state required)")
    parser.add_argument("--physics-source", choices=("operator", "reference"), default="operator",
                        help="the chemistry family the learner is taught by (reference: a wrong-teacher control)")
    args = parser.parse_args(argv)
    if args.annotate is not None:
        return annotate(args.annotate.resolve(), args.final_run and args.final_run.resolve())
    if args.final_run is not None:
        parser.error("--final-run needs --annotate")
    if args.campaign is None:
        parser.error("--campaign is required to build")
    base = dict(BASE) if args.physics_source == "operator" else dict(BASE, physics_source=args.physics_source)
    wrong_teacher = args.physics_source != "operator"
    if args.out is None:  # a control never overwrites the committed learner by default
        args.out = ROOT / "data/glass_furnace_domain_learner" / (
            "chemistry_wrong_teacher.json" if wrong_teacher else "chemistry.json")
    campaign = args.campaign.resolve()
    campaign.mkdir(parents=True, exist_ok=True)
    runs, state_path = [], None
    for temperature in args.train:
        run_dir = campaign / f"train_{int(temperature)}"
        params = dict(base, furnace_temperature_k=temperature)
        if state_path is not None:
            params["chemistry_learner_model"] = str(state_path)
        if not args.reuse_runs:
            run(args.binary, run_dir, params)
        runs.append(run_dir)
        state_path = campaign / f"state_{int(temperature)}.json"
        if not args.reuse_runs or not state_path.exists():
            dl.extract(runs, LEARNER, state_path, keep_rows=True, tag=TAG)
        print(f"trained {temperature:g} K", flush=True)

    state = dl.strip_rows(dl.final_state(runs[-1], LEARNER, TAG))
    root = str(ROOT) + "/"
    state["provenance"] = {"tool": "tools/torch/build_furnace_chemistry_learner.py", "learner": LEARNER,
                           "emit_tag": TAG, "runs": [str(r).replace(root, "") for r in runs],
                           "final_run_emits_sha256": dl.sha256(runs[-1] / "trech_hook_emits.jsonl"),
                           "rows_kept": False}
    if wrong_teacher:
        state["provenance"].update({"negative_control": True, "teacher": args.physics_source,
                                    "deployed_against": "operator"})
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(state, separators=(",", ":")) + "\n")
    record = {
        "schema": "trech_domain_learner_build_v1",
        "state": str(args.out.resolve()).replace(root, ""),
        "state_sha256": hashlib.sha256(args.out.read_bytes()).hexdigest(),
        "scenario": "furnace",
        "learner": LEARNER,
        "targets": state["targets"],
        "features": state["features"],
        "operating_point": "furnace_temperature_k",
        "train": args.train,
        "test": [1820],
        "passes": 1,
        "params": base,
        "domains": len(state["leaves"]),
        "calls": state["calls"],
        "lineage_entries": len(state["lineage"]),
        "own_error": own_error(runs[-1]),
        "runs": [str(r).replace(root, "") for r in runs],
        "command": "PYTHONPATH=tools/torch build/render-venv/bin/python tools/torch/build_furnace_chemistry_learner.py "
                   "--campaign <dir> --train " + " ".join(f"{t:g}" for t in args.train)
                   + ("" if not wrong_teacher else f" --physics-source {args.physics_source}"),
        "note": ("Learned online by ctx.learnDomains from the furnace chemistry operator's own step odds "
                 "(ctx.react report_hazards); measured:false. The teacher is a trained operator family "
                 "distilled from an illustrative map. Held-out grading: the validation suite's "
                 "glass_chemistry_learner_deploy_held_out_1820k."),
    }
    if wrong_teacher:
        record["negative_control"] = True
        record["note"] = ("Negative control: learned online by ctx.learnDomains from the hand-authored "
                          f"({args.physics_source}) chemistry maps, while the deployed furnace runs the trained "
                          "operator family distilled from them; its error is that distillation's fit error. "
                          "measured:false. Graded by glass_chemistry_learner_deploy_wrong_teacher_1820k.")
    record_path = args.out.with_name(args.out.stem + ".build_record.json")
    record_path.write_text(json.dumps(record, indent=2) + "\n")
    print(json.dumps({"state": record["state"], "record": str(record_path).replace(root, ""),
                      "domains": record["domains"], "sha256": record["state_sha256"]}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
