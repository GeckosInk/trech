"""A refractive index learned from atoms, with its own standard error.

The engine's extractor gets a material's index from Geant4's photon cross sections plus one bound
oscillator, whose energy is the same for every material. That one number is right for water and wrong
for most other things. This model learns the material-dependent part from measured indices.

What it learns is the *specific refraction* r = (n^2 - 1) / (n^2 + 2) / density (cm^3/g). Dividing the
density out leaves a property of the molecules, so one value serves a liquid at any density, and a gas.
r is a Gaussian process over the composition Geant4 reports, with three parts:

  common    every valence electron refracts alike (what the extractor assumes);
  element   each element's valence electrons refract differently;
  bonding   materials with similar proportions of atoms deviate alike. Composition alone cannot tell
            two isomers apart, but it does separate, say, benzene from hexane.

The strengths of the last two, the range of the third and the noise are those with the highest marginal
likelihood on the training materials. A Gaussian process also says how uncertain it is, and is uncertain
where it has seen nothing similar. `src/ml/RefractionModel.cpp` evaluates the same expressions from the
exported file, which holds the training materials themselves instead of weights.
"""

from __future__ import annotations

import itertools
from typing import Dict, List, NamedTuple, Optional, Sequence, Tuple

import numpy as np

MODEL = "atomic_refraction_v1"
WAVELENGTH_NM = 589.3
LARGEST_LORENTZ = 0.95      # (n^2-1)/(n^2+2) stays below 1; larger predictions are cut here

# Standard atomic weights (abridged, IUPAC) and the valence electrons outside the closed noble-gas shell.
ATOMS: Dict[str, Tuple[float, int]] = {
    "H": (1.008, 1), "Li": (6.94, 1), "B": (10.81, 3), "C": (12.011, 4), "N": (14.007, 5), "O": (15.999, 6),
    "F": (18.998, 7), "Na": (22.990, 1), "Mg": (24.305, 2), "Al": (26.982, 3), "Si": (28.085, 4),
    "P": (30.974, 5), "S": (32.06, 6), "Cl": (35.45, 7), "Ar": (39.948, 8), "K": (39.098, 1),
    "Ca": (40.078, 2), "I": (126.904, 17)}


class Kernel(NamedTuple):
    common: float
    element: float
    bonding: float
    bonding_length: float


# What the marginal likelihood chooses from. bonding = 0 is the model without its third part.
KERNELS = [Kernel(1.0, *rest) for rest in
           [(e, 0.0, 0.2) for e in (0.1, 0.2, 0.3, 0.6)]
           + list(itertools.product((0.1, 0.2, 0.3, 0.6), (0.03, 0.06, 0.1, 0.2), (0.1, 0.2, 0.3, 0.4, 0.6)))]
ATOMS_ONLY = [k for k in KERNELS if k.bonding == 0.0]
NOISES = (0.002, 0.004, 0.006, 0.008, 0.012, 0.016)


def specific_refraction(n, density):
    n = np.asarray(n, float)
    return (n * n - 1) / (n * n + 2) / density


def index_from(refraction, refraction_error, density):
    """(n, standard error of n) from a specific refraction and its error."""
    q = np.clip(np.asarray(refraction) * density, 0.0, LARGEST_LORENTZ)
    n = np.sqrt((1 + 2 * q) / (1 - q))
    return n, 1.5 / (n * (1 - q) ** 2) * density * np.asarray(refraction_error)


class RefractionModel:
    """Trained on `records` (name, fractions, density, handbook). `kernel` and `noise` are chosen by
    marginal likelihood among `kernels` unless given."""

    def __init__(self, records: Sequence[dict], kernels: Sequence[Kernel] = tuple(KERNELS),
                 kernel: Optional[Kernel] = None, noise: Optional[float] = None):
        self.records = list(records)
        # Every element with atomic data, trained on or not: one the training set lacks keeps its prior
        # uncertainty, so a material made of it gets a wide error instead of a confident wrong value.
        self.elements = list(ATOMS)
        unknown = {e for r in records for e in r["fractions"] if not self.knows(r)}
        if unknown:
            raise ValueError(f"no atomic data for some of {sorted(unknown)}")
        self.mass = np.array([ATOMS[e][0] for e in self.elements])
        self.valence = np.array([ATOMS[e][1] for e in self.elements], float)
        self.electrons, self.atoms = self._describe(records)
        self.target = np.array([specific_refraction(r["handbook"], r["density"]) for r in records])
        if kernel is None:
            _, kernel, noise = min(((self._solve(k, s)[0], k, s) for k in kernels for s in NOISES),
                                   key=lambda choice: choice[0])
        self.kernel, self.noise = kernel, noise
        _, self.factor, self.alpha = self._solve(kernel, noise)

    def _describe(self, records):
        """Per material: valence electrons per gram by element (in moles), and proportions of atoms."""
        fractions = np.array([[r["fractions"].get(e, 0.0) for e in self.elements] for r in records])
        moles = fractions / fractions.sum(axis=1, keepdims=True) / self.mass
        return moles * self.valence, moles / moles.sum(axis=1, keepdims=True)

    @staticmethod
    def covariance(a, b, k: Kernel):
        (ea, xa), (eb, xb) = a, b
        distance = ((xa[:, None] - xb[None]) ** 2).sum(axis=-1)
        shared = k.common ** 2 + k.bonding ** 2 * np.exp(-distance / (2 * k.bonding_length ** 2))
        return shared * np.outer(ea.sum(axis=1), eb.sum(axis=1)) + k.element ** 2 * ea @ eb.T

    def _solve(self, kernel, noise):
        own = (self.electrons, self.atoms)
        factor = np.linalg.cholesky(self.covariance(own, own, kernel) + noise ** 2 * np.eye(len(self.target)))
        alpha = np.linalg.solve(factor.T, np.linalg.solve(factor, self.target))
        return 0.5 * self.target @ alpha + np.log(np.diag(factor)).sum(), factor, alpha

    @staticmethod
    def knows(record) -> bool:
        """Whether every element has atomic data. Others have no place in the kernel."""
        return all(f <= 0 or e in ATOMS for e, f in record["fractions"].items())

    def refraction(self, records) -> Tuple[np.ndarray, np.ndarray]:
        """Specific refraction and its standard error, for materials the model `knows`."""
        other = self._describe(records)
        cross = self.covariance(other, (self.electrons, self.atoms), self.kernel)
        spread = np.linalg.solve(self.factor, cross.T)
        prior = np.array([self.covariance((e[None], x[None]), (e[None], x[None]), self.kernel)[0, 0]
                          for e, x in zip(*other)])
        variance = np.maximum(prior - (spread ** 2).sum(axis=0), 0.0) + self.noise ** 2
        return cross @ self.alpha, np.sqrt(variance)

    def predict(self, records) -> Tuple[np.ndarray, np.ndarray]:
        density = np.array([r["density"] for r in records])
        return index_from(*self.refraction(records), density)

    def export(self, error_scale: float, extractor_rms_error: float, evidence: dict) -> dict:
        return {
            "model": MODEL, "wavelength_nm": WAVELENGTH_NM,
            "elements": self.elements, "atomic_masses": self.mass.tolist(),
            "valence_electrons": self.valence.astype(int).tolist(),
            "kernel": self.kernel._asdict(), "noise": self.noise,
            "error_scale": round(float(error_scale), 4),
            "extractor_rms_error": round(float(extractor_rms_error), 4),
            "materials": [{"name": r["name"], "density_gcm3": r["density"], "refractive_index": r["handbook"],
                           "mass_fractions": [r["fractions"].get(e, 0.0) for e in self.elements]}
                          for r in self.records],
            "materials_trained": len(self.records), "evidence": evidence,
            "note": ("Specific refraction as a Gaussian process over Geant4's composition; trained on measured "
                     "indices at 589 nm. Used where its standard error (times error_scale) is below the "
                     "extractor's own rms error. Deploy via optics.derive.surrogateModelPath.")}


def left_out(records: Sequence[dict], groups: Sequence[Sequence[int]],
             kernels: Sequence[Kernel] = tuple(KERNELS)) -> dict:
    """Predict each group from a model that never saw it, hyperparameters included. Returns n, its raw
    standard error, and how many standard errors each prediction is off by."""
    n, error, off = (np.full(len(records), np.nan) for _ in range(3))
    for group in groups:
        group = list(group)
        model = RefractionModel([r for i, r in enumerate(records) if i not in group], kernels)
        held = [records[i] for i in group]
        r, s = model.refraction(held)
        density = np.array([h["density"] for h in held])
        n[group], error[group] = index_from(r, s, density)
        off[group] = (r - specific_refraction([h["handbook"] for h in held], density)) / s
    return {"n": n, "error": error, "off": off}


def rms(values) -> float:
    return float(np.sqrt(np.mean(np.square(values))))
