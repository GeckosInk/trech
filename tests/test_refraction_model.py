#!/usr/bin/env python3
"""The refractive-index model the engine loads is the one its trainer would produce, was never shown the
sealed liquids, and predicts them better than the engine's own derivation does."""

import json
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from refraction_model import (ATOMS, Kernel, RefractionModel, index_from, left_out, rms,  # noqa: E402
                              specific_refraction)

FILE = json.loads((ROOT / "data" / "optics_refraction.json").read_text(encoding="utf-8"))
ANCHORS = json.loads((ROOT / "data" / "optics_handbook_anchors.json").read_text(encoding="utf-8"))
INDEX = ANCHORS["refractive_index_589nm"]
# Formula, density in Geant4's material table, and the index the engine derives without the model.
SEALED = {"pentane": ({"C": 5, "H": 12}, 0.6262, 1.2173), "aniline": ({"C": 6, "H": 7, "N": 1}, 1.0235, 1.2988),
          "carbon_tetrachloride": ({"C": 1, "Cl": 4}, 1.594, 1.2563), "acetone": ({"C": 3, "H": 6, "O": 1}, 0.7899, 1.2516)}


def record(name, formula, density, handbook=None):
    mass = {e: count * ATOMS[e][0] for e, count in formula.items()}
    return {"name": name, "density": density, "handbook": handbook,
            "fractions": {e: m / sum(mass.values()) for e, m in mass.items()}}


TRAINED = [{"name": m["name"], "density": m["density_gcm3"], "handbook": m["refractive_index"],
            "fractions": dict(zip(FILE["elements"], m["mass_fractions"]))} for m in FILE["materials"]]


class CommittedModel(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.model = RefractionModel(TRAINED)

    def test_training_set(self):
        self.assertEqual(set(ANCHORS["sealed"]), set(SEALED))
        self.assertEqual({r["name"] for r in TRAINED}, set(INDEX) - set(SEALED))
        self.assertEqual({r["name"]: r["handbook"] for r in TRAINED}, {k: INDEX[k] for k in INDEX if k not in SEALED})
        self.assertEqual(sorted(sum(ANCHORS["families"].values(), [])), sorted(INDEX))
        self.assertEqual(set(ANCHORS["sources"]), set(INDEX))

    def test_hyperparameters_are_the_most_likely_ones(self):
        self.assertEqual(self.model.kernel, Kernel(**FILE["kernel"]))
        self.assertEqual(self.model.noise, FILE["noise"])

    def test_error_scale_comes_from_left_out_families(self):
        groups = [[i for i, r in enumerate(TRAINED) if r["name"] in names] for names in ANCHORS["families"].values()]
        self.assertAlmostEqual(rms(left_out(TRAINED, groups)["off"]), FILE["error_scale"], places=3)

    def test_sealed_liquids(self):
        held = [record(name, formula, density, INDEX[name]) for name, (formula, density, _) in SEALED.items()]
        n, error = self.model.predict(held)
        for r, value, e in zip(held, n, error * FILE["error_scale"]):
            extractor = SEALED[r["name"]][2]
            with self.subTest(r["name"]):
                self.assertLess(abs(value - r["handbook"]), 2 * e)
                self.assertLess(abs(value - r["handbook"]), abs(extractor - r["handbook"]) / 4)
                self.assertLess(e, FILE["extractor_rms_error"])


class Model(unittest.TestCase):
    def test_index_and_specific_refraction_are_inverse(self):
        n, slope = index_from(specific_refraction(1.45, 0.9), 1e-6, 0.9)
        self.assertAlmostEqual(float(n), 1.45, places=12)
        above, _ = index_from(specific_refraction(1.45, 0.9) + 1e-6, 0.0, 0.9)
        self.assertAlmostEqual(float(slope), float(above - n), places=10)

    def test_recovers_additive_atoms(self):
        """Materials whose atoms refract independently are predicted exactly, up to the noise."""
        per_gram = {"C": 0.20, "H": 1.1, "O": 0.10}
        def make(name, formula, density):
            r = record(name, formula, density)
            q = density * sum(per_gram[e] * f for e, f in r["fractions"].items())
            r["handbook"] = float(np.sqrt((1 + 2 * q) / (1 - q)))
            return r
        rows = [make(str(i), f, d) for i, (f, d) in enumerate(
            [({"C": 5, "H": 12}, 0.63), ({"C": 6, "H": 6}, 0.88), ({"H": 2, "O": 1}, 1.0), ({"C": 2, "H": 6, "O": 1}, 0.79),
             ({"C": 3, "H": 8, "O": 3}, 1.26), ({"C": 8, "H": 18}, 0.70)])]
        test = make("test", {"C": 4, "H": 10, "O": 1}, 0.81)
        n, _ = RefractionModel(rows, kernel=Kernel(1.0, 0.6, 0.0, 0.2), noise=1e-3).predict([test])
        self.assertAlmostEqual(float(n[0]), test["handbook"], delta=0.003)

    def test_a_new_element_widens_the_error(self):
        organics = [r for r in TRAINED if set(e for e, f in r["fractions"].items() if f) <= {"C", "H", "O"}]
        model = RefractionModel(organics, kernel=Kernel(**FILE["kernel"]), noise=FILE["noise"])
        _, (known, new) = model.predict([record("pentane", {"C": 5, "H": 12}, 1.0), record("CCl4", {"C": 1, "Cl": 4}, 1.0)])
        self.assertGreater(new, 4 * known)
        self.assertFalse(model.knows({"fractions": {"Fe": 1.0}}))


class NeuralTrainer(unittest.TestCase):
    def test_sealed_liquids_are_dropped_not_unanchored(self):
        """The TorchScript trainer reads the same panel; without this it would learn the sealed
        liquids' extractor index as if it were right."""
        sys.path.insert(0, str(ROOT / "tools" / "torch"))
        from trech_torch.dataset import harvest_optics_samples, load_anchors, load_sealed
        anchors = ROOT / "data" / "optics_handbook_anchors.json"
        entry = {"available": True, "density_gcm3": 0.7, "mean_refractive_index": 1.22,
                 "element_mass_fractions": {"C": 0.84, "H": 0.16}}
        with tempfile.TemporaryDirectory() as folder:
            scene = Path(folder) / "scene.json"
            scene.write_text(json.dumps({"derived_optics": [
                {**entry, "material_name": name, "config_material_key": name} for name in ("pentane", "octane")]}))
            samples = harvest_optics_samples([scene], anchors=load_anchors(anchors), sealed=load_sealed(anchors))
        self.assertEqual([(s.material_name, s.targets[0]) for s in samples], [("octane", INDEX["octane"])])


if __name__ == "__main__":
    unittest.main()
