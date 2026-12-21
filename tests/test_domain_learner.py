#!/usr/bin/env python3
"""NumPy twin of the engine's frozen domain learner (trech_torch.domain_learner).

The C++ test exports a learned state (quadratic laws, residual networks, pooled law) and the
engine's predictions for rows inside and beyond the learned envelopes. The NumPy replay must
route every row to the same domain and reproduce every prediction to rounding.

Usage (CTest): test_domain_learner.py <path to test_domain_learner executable>
"""
from __future__ import annotations

import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "torch"))

from trech_torch.domain_learner import Learner, scale_outputs, strip_rows  # noqa: E402


def committed_chemistry_learners() -> list:
    """The furnace's committed chemistry learner and its wrong-teacher control (2026-12-16): each
    state matches its build record's SHA-256; only the control is marked a negative control, taught
    by the reference maps; both learn the same targets from the same features, and the NumPy twin
    routes and predicts with the control."""
    failures = []
    folder = REPO / "data" / "glass_furnace_domain_learner"
    states = {}
    for name in ("chemistry", "chemistry_wrong_teacher"):
        path = folder / f"{name}.json"
        record = json.loads((folder / f"{name}.build_record.json").read_text())
        if hashlib.sha256(path.read_bytes()).hexdigest() != record.get("state_sha256"):
            failures.append(f"{name}.json does not match its build record's state_sha256")
        states[name] = json.loads(path.read_text())
    committed, control = states["chemistry"], states["chemistry_wrong_teacher"]
    # own_error (2026-12-21): the committed learner's steady prequential RMSE per target, from which
    # the deploy case sets its odds gates; positive, one per target, below the pooled law's.
    own = json.loads((folder / "chemistry.build_record.json").read_text()).get("own_error") or {}
    rmse, pooled = own.get("steady_prequential_rmse") or {}, own.get("steady_pooled_rmse") or {}
    if sorted(rmse) != sorted(committed.get("targets") or []):
        failures.append(f"the committed build record's own_error does not cover its targets: {sorted(rmse)}")
    elif not all(0 < rmse[t] < pooled.get(t, 0) for t in rmse):
        failures.append(f"own_error is not positive and below the pooled law's: {rmse} vs {pooled}")
    if (committed.get("provenance") or {}).get("negative_control"):
        failures.append("the committed chemistry learner is marked a negative control")
    provenance = control.get("provenance") or {}
    if not (provenance.get("negative_control") and provenance.get("teacher") == "reference"
            and provenance.get("deployed_against") == "operator"):
        failures.append(f"the wrong-teacher learner's provenance does not name its teacher: {provenance}")
    for key in ("features", "targets"):
        if committed.get(key) != control.get(key):
            failures.append(f"the wrong-teacher learner's {key} differ from the committed learner's")
    twin = Learner(strip_rows(control))
    rng = np.random.default_rng(20261216)
    probe = np.asarray([leaf["x_mean"] for leaf in control["leaves"] if leaf.get("x_mean") is not None],
                       dtype=np.float64)
    if not probe.size:
        failures.append("the wrong-teacher learner's domains carry no x_mean")
    else:
        probe = probe + 1e-6 * rng.standard_normal(probe.shape)
        predicted, _, _ = twin.predict(probe)
        if not np.isfinite(predicted).all(axis=1).any():
            failures.append("the wrong-teacher learner predicts nothing at its own domains' mean contexts")
    return failures


def main() -> int:
    binary = Path(sys.argv[1])
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "parity.json"
        subprocess.run([str(binary), "--export", str(path)], check=True, capture_output=True)
        data = json.loads(path.read_text())
    state = data["state"]
    learner = Learner(strip_rows(state))
    d = len(state["features"])
    x = np.asarray(data["features"], dtype=np.float64).reshape(-1, d)
    predicted, domains, outside = learner.predict(x)
    engine = np.asarray([np.nan if v is None else v for v in data["predictions"]], dtype=np.float64)
    engine = engine.reshape(predicted.shape)
    failures = []
    if not np.array_equal(domains, np.asarray(data["domains"])):
        failures.append("domain routing differs")
    if not np.array_equal(np.isfinite(predicted), np.isfinite(engine)):
        failures.append("prediction availability differs")
    finite = np.isfinite(engine)
    diff = np.abs(predicted - engine)[finite] / np.maximum(1.0, np.abs(engine[finite]))
    if diff.size and diff.max() > 1e-9:
        failures.append(f"max relative prediction difference {diff.max():.3g}")
    networks = sum("residual_network" in leaf for leaf in state["leaves"])
    if not networks:
        failures.append("the exported state carries no residual network")
    if not outside.any():
        failures.append("no extrapolated row exercised the bounded paths")
    # Negative control: a scaled copy routes, flags and clamps exactly like the original, and
    # predicts factor times every (or every chosen) target.
    for factor, targets in ((1.1, None), (0.8, [state["targets"][0]])):
        scaled = Learner(scale_outputs(strip_rows(state), factor, targets))
        p2, d2, o2 = scaled.predict(x)
        if not (np.array_equal(d2, domains) and np.array_equal(o2, outside)):
            failures.append(f"scale {factor}: routing or extrapolation flags changed")
        chosen = [k for k, name in enumerate(state["targets"]) if targets is None or name in targets]
        expected = predicted.copy()
        expected[:, chosen] *= factor
        ok = np.isfinite(expected)
        if not np.array_equal(ok, np.isfinite(p2)) or \
                np.max(np.abs(p2[ok] - expected[ok]) / np.maximum(1.0, np.abs(expected[ok]))) > 1e-12:
            failures.append(f"scale {factor}: predictions are not exactly {factor} x the original")
    for bad in ((0.0, None), (float("nan"), None), (1.1, ["no_such_target"])):
        try:
            scale_outputs(state, *bad)
            failures.append(f"scale_outputs accepted {bad}")
        except ValueError:
            pass
    failures += committed_chemistry_learners()
    print(f"rows={len(x)} domains={len(learner.leaves)} networks={networks} extrapolated={int(outside.sum())} "
          f"max_rel={diff.max() if diff.size else 0:.3g}")
    for failure in failures:
        print("FAIL:", failure)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
