#!/usr/bin/env python3
"""The committed message-passing conduction of glass_from_sand (data/glass_furnace_conduction_passes).

Checks what the construction promises, on the committed files themselves:
  * the last pass is equal and opposite, sends nothing between equal temperatures and is linear, so
    a chained step keeps the total heat and never sees an absolute temperature;
  * the operator looks past its own pair, and no further than its passes allow;
  * over a long step it is closer to the exact solution of the teacher's law than one explicit step
    of that law, on a lattice made here (no recorded run);
  * repeating a step amplifies no temperature pattern, on the two recorded furnace loads that no fit
    used and on the lattice made here (the first version of these files multiplied a checkerboard by
    1.9 at every 60 s step);
  * the engine runs the files as the builder's own arithmetic does: a short furnace run records the
    lattice before and after its conduction step, and both must agree to rounding.

    test_message_passing_conduction.py [trech binary]
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/torch"))
import build_glass_message_passing_conduction as build  # noqa: E402
from trech_torch import basis_head  # noqa: E402

BINARY = None
MODEL_DIR = ROOT / build.OUT_DIR
FACTS = {"batch_solid": (0.0, 0.0), "melt": (1.0, 0.0), "glass": (1.0, 0.9)}


def committed_stages() -> list:
    """The files in pass order, in the shape the builder's evaluator takes."""
    record = json.loads((MODEL_DIR / "build_record.json").read_text())
    names = [f"send_{k + 1}.json" for k in range(record["network"]["sums"])] + ["exchange.json"]
    stages = []
    for name in names:
        model = json.loads((MODEL_DIR / name).read_text())
        network_inputs = model["network"]["basis"]["network_inputs"]
        assert model["input_features"][:len(network_inputs)] == network_inputs
        n = len(network_inputs)
        stages.append({"network_inputs": network_inputs, "terms": model["input_features"][n:],
                       "outputs": model["output_features"], "network": model["network"],
                       "input_mean": np.asarray(model["input_mean"][:n]),
                       "input_std": np.asarray(model["input_std"][:n]), "model": model})
    return stages


def lattice(side: int, dt: float, seed: int) -> dict:
    """A cooling charge made here: glass low, melt above it, raw batch on top, rough temperatures."""
    rng = np.random.default_rng(seed)
    index = np.arange(side ** 3)
    layer = index // (side * side)  # any axis serves: conduction does not know which way is up
    kind = np.where(layer < side // 3, "glass", np.where(layer < 2 * side // 3, "melt", "batch_solid"))
    before = 1700.0 - 1300.0 * layer / (side - 1) + rng.normal(0.0, 60.0, side ** 3)
    return {"dt": dt, "pairs": build.face_pairs(side), "before": before, "after": before.copy(),
            "facts": np.asarray([FACTS[k] for k in kind]), "kind": list(kind)}


class CommittedModels(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stages = committed_stages()
        cls.summaries = json.loads((MODEL_DIR / "build_record.json").read_text())["network"]["summaries"]

    def rates(self, step):
        return build.run_exported(self.stages, [step], self.summaries)

    def test_files_are_loadable_basis_models(self):
        for stage in self.stages:
            self.assertEqual(basis_head.structure_problems(stage["model"]), [])
            self.assertNotIn("is_melt", " ".join(stage["model"]["input_features"]))  # no material label
        self.assertEqual(self.stages[-1]["outputs"], ["d_temperature_k_dt"])

    def test_exchange_is_equal_and_opposite(self):
        step = lattice(6, 30.0, 1)
        swapped = {**step, "pairs": step["pairs"][:, ::-1]}
        forward, back = self.rates(step), self.rates(swapped)
        scale = np.abs(forward["face"]).max()
        self.assertGreater(scale, 0.1)
        self.assertLess(np.abs(forward["face"] + back["face"]).max(), 1e-12 * scale * len(forward["face"]))
        self.assertLess(abs(forward["cell"].sum()), 1e-12 * np.abs(forward["cell"]).sum())

    def test_equal_temperatures_exchange_nothing(self):
        step = lattice(5, 60.0, 2)
        step["before"] = np.full(125, 1234.5)
        self.assertEqual(np.abs(self.rates(step)["face"]).max(), 0.0)

    def test_linear_in_temperature_and_blind_to_its_zero(self):
        step = lattice(5, 20.0, 3)
        plain = self.rates(step)["cell"]
        moved = self.rates({**step, "before": 3.0 * step["before"] + 500.0})["cell"]
        self.assertLess(np.abs(moved - 3.0 * plain).max(), 1e-9 * np.abs(plain).max())

    def test_reach_ends_with_the_passes(self):
        # Along one line of the lattice: cell 0 sees its pair partner plus one cell per sum.
        side, reach = 7, len(self.stages)
        step = lattice(side, 60.0, 4)
        plain = self.rates(step)["cell"][0]
        change = []
        for distance in range(1, side):
            before = step["before"].copy()
            before[distance] += 100.0
            change.append(abs(self.rates({**step, "before": before})["cell"][0] - plain))
        self.assertTrue(all(c > 1e-4 for c in change[:reach]), change)
        self.assertEqual(change[reach:], [0.0] * (side - 1 - reach))

    def test_closer_to_the_exact_step_than_one_explicit_step(self):
        # Independent 60 K noise on every cell is rougher than any furnace state the fit saw, so
        # these margins are smaller than on recorded runs (28x at 60 s, build_record.json).
        for dt, factor in ((15.0, 1.5), (30.0, 4.0), (60.0, 4.0)):
            step = lattice(6, dt, 5)
            exact = build.exact_face_rates([step])
            a, b = step["pairs"].T
            change = np.zeros(216)
            np.add.at(change, a, exact * dt)
            np.add.at(change, b, -exact * dt)
            step["after"] = step["before"] + change
            learned = build.rms(self.rates(step)["cell"] * dt - change)
            explicit = build.rms(build.explicit_errors([step], 1))
            self.assertLess(factor * learned, explicit, f"dt={dt}: learned {learned:.2f} K, explicit {explicit:.2f} K")

    def test_repeated_steps_amplify_nothing(self):
        loads = json.loads((MODEL_DIR / "rollout_state.json").read_text())["lattices"]
        steps = [{"pairs": build.face_pairs(load["cells_per_side"]), "before": np.asarray(load["temperature_k"]),
                  "facts": np.stack([load["melt_fraction"], load["glass_silica_fraction"]], 1)} for load in loads]
        for step in steps + [lattice(6, 60.0, 6)]:
            for dt in (10.0, 30.0, 60.0):
                matrix = build.exported_step_matrix(self.stages, {**step, "dt": dt}, self.summaries)
                self.assertLessEqual(build.amplification(matrix), 1.0, f"{len(step['before'])} cells, dt={dt}")
                # The measure itself, against plain repetition from a rough start.
                field = np.random.default_rng(7).normal(size=len(matrix))
                field -= field.mean()
                size = np.linalg.norm(field)
                for _ in range(200):
                    field = matrix @ field
                self.assertLess(np.linalg.norm(field), 0.5 * size)

    def test_engine_runs_the_same_arithmetic(self):
        if BINARY is None:
            self.skipTest("no trech binary given")
        with tempfile.TemporaryDirectory() as tmp:
            params = {"conduction_source": "message_passing", "emit_training_rows": True, "cells_per_side": 4,
                      "simulation_ticks": 40, "sub_steps_per_tick": 4, "hold_seconds": 2400.0,
                      "engine_field_evolution": False}
            cmd = [BINARY, "run", build.SCENARIO, "--output", tmp]
            for name, value in params.items():
                cmd += ["--param", f"{name}={json.dumps(value)}"]
            done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stderr[-2000:])
            steps = build.load_steps(Path(tmp))
            emits = (Path(tmp) / "trech_hook_emits.jsonl").read_text().splitlines()
            summary = next(json.loads(line)["payload"] for line in emits if '"glass_furnace_summary"' in line)
        self.assertEqual(len(steps), 14)
        self.assertEqual({s["dt"] for s in steps}, {15.0})
        rate = build.run_exported(self.stages, steps, self.summaries)["cell"]
        engine = np.concatenate([s["after"] - s["before"] for s in steps])
        self.assertGreater(build.rms(engine), 1.0)
        self.assertLess(np.abs(rate * 15.0 - engine).max(), 1e-8)
        conduction = summary["conduction"]
        self.assertEqual((conduction["source"], conduction["passes"]), ("message_passing", len(self.stages)))
        self.assertEqual(conduction["cells_missing_messages"], 0)
        self.assertLess(conduction["net_to_moved_ratio"], 1e-12)


if __name__ == "__main__":
    if len(sys.argv) > 1 and Path(sys.argv[1]).exists():
        BINARY = str(Path(sys.argv.pop(1)).resolve())
    os.chdir(ROOT)  # the builder names data files from the repository root
    unittest.main()
