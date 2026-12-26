#!/usr/bin/env python3
"""Train the refractive-index models and grade them on materials they never saw.

The MolecularOptics extractor derives the visible refractive index from Geant4
atomic cross sections plus an f-sum-rule valence oscillator (see
``docs/studio/viz_refraction.md``). Its one *global* oscillator energy is right for
water and silica and too weak for nearly everything else: n-pentane comes out at
1.218 instead of 1.358. This script learns the material-specific part from
measured indices, and is the gate a model must pass before the engine may use it.

It reads the curated panel run
(``examples/scenarios/optics_training_panel/optics_training_panel.js``) and compares

  * the extractor;
  * a linear ``ridge`` on mass fractions and density (the first model, still used by
    two demos);
  * ``atoms``: a specific refraction per element (``refraction_model.py``);
  * ``atoms + bonding``: the same with a correction shared by similar compositions,
    which is the one exported for the engine.

Three tests, from easy to hard: each material left out in turn, each chemical family left
out whole, and four liquids that no model here is ever trained on (``sealed`` in the
anchors file). The engine uses a learned index only where its standard error is
below the extractor's measured error, so the script also grades that choice.

Measured indices live only in ``data/optics_handbook_anchors.json``. Run:

    python3 scripts/validate_optics_surrogate.py --run build/dev/out_optics_panel

Outputs docs/validation/validation_optics_surrogate.md + a diff-friendly benchmark txt.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import numpy as np

from refraction_model import ATOMS_ONLY, WAVELENGTH_NM, RefractionModel, left_out, rms

# Handbook visible-band (~589 nm) refractive indices for the panel materials.
# Loaded from the shared anchors file (single source of truth, also used by the
# trainer). These are training and validation targets; transport never reads them.
_ANCHORS_PATH = Path(__file__).resolve().parent.parent / "data" / "optics_handbook_anchors.json"



def portable_path(path) -> str:
    """A report path that leaks no home directory: relative to the working directory when it
    lies inside it, ``~/…`` under the home directory, absolute otherwise."""
    resolved = Path(path).expanduser().resolve()
    for base, prefix in ((Path.cwd().resolve(), ""), (Path.home().resolve(), "~/")):
        try:
            return prefix + resolved.relative_to(base).as_posix()
        except ValueError:
            continue
    return resolved.as_posix()

def _load_anchors() -> dict:
    try:
        return json.loads(_ANCHORS_PATH.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        print(f"error: cannot load anchors {_ANCHORS_PATH}: {exc}", file=sys.stderr)
        return {}


ANCHORS = _load_anchors()
HANDBOOK_N: Dict[str, float] = {k.lower(): float(v)
                                for k, v in (ANCHORS.get("refractive_index_589nm") or {}).items()}
FAMILY: Dict[str, str] = {name: family for family, names in (ANCHORS.get("families") or {}).items()
                          for name in names}
SEALED = frozenset(ANCHORS.get("sealed") or [])
ORGANIC = ("alkane", "aromatic", "chlorinated", "oxygenated")

# Element feature order (matches OpticsSurrogate::kCompositionElements minus the
# trailing "other"; unknown elements fold into "other").
ELEMENTS = ["H", "C", "N", "O", "F", "Na", "Mg", "Al", "Si", "P", "S", "Cl", "I"]


def index_at_sodium_d(derived: dict) -> float:
    """The extractor's n at 589.3 nm, interpolated between the samples it reports."""
    samples = sorted(derived.get("samples") or [], key=lambda sample: sample["energy_ev"])
    if not samples:
        return float(derived.get("mean_refractive_index") or 1.0)
    return float(np.interp(1239.841984 / WAVELENGTH_NM, [q["energy_ev"] for q in samples],
                           [q["refractive_index"] for q in samples]))


def load_panel(run_dir: Path) -> List[dict]:
    """Return one record per panel material with derived n, composition, density."""
    scene = json.loads((run_dir / "trech_viz_scene.json").read_text())
    out: List[dict] = []
    seen = set()
    for d in scene.get("derived_optics") or []:
        key = (d.get("config_material_key") or "").lower()
        if key not in HANDBOOK_N or key in seen:
            continue
        if not d.get("available", True):
            continue
        seen.add(key)
        out.append({
            "name": key,
            "n_extractor": index_at_sodium_d(d),
            "density": float(d.get("density_gcm3") or 0.0),
            "fractions": d.get("element_mass_fractions") or {},
            "handbook": HANDBOOK_N[key],
        })
    return out


def feature_vector(rec: dict) -> np.ndarray:
    vec = np.zeros(len(ELEMENTS) + 2, dtype=float)  # elements + "other" + density
    for sym, frac in rec["fractions"].items():
        if sym in ELEMENTS:
            vec[ELEMENTS.index(sym)] += float(frac)
        else:
            vec[len(ELEMENTS)] += float(frac)
    vec[-1] = rec["density"]
    return vec


def ridge_fit(x: np.ndarray, y: np.ndarray, lam: float) -> Tuple[np.ndarray, float, np.ndarray, np.ndarray]:
    """Standardised ridge regression. Returns (weights, bias, mean, std)."""
    mean = x.mean(axis=0)
    std = x.std(axis=0)
    std[std < 1e-9] = 1.0
    xs = (x - mean) / std
    n_feat = xs.shape[1]
    a = xs.T @ xs + lam * np.eye(n_feat)
    b = xs.T @ (y - y.mean())
    w = np.linalg.solve(a, b)
    return w, float(y.mean()), mean, std


def ridge_predict(rec_x: np.ndarray, w: np.ndarray, bias: float,
                  mean: np.ndarray, std: np.ndarray) -> float:
    xs = (rec_x - mean) / std
    return float(xs @ w + bias)


def leave_out_ridge(records: List[dict], groups: List[List[int]], lam: float) -> np.ndarray:
    """Each group's n from a ridge trained on every other material."""
    feats = np.array([feature_vector(r) for r in records])
    targets = np.array([r["handbook"] for r in records])
    out = np.full(len(records), np.nan)
    for group in groups:
        train = [j for j in range(len(records)) if j not in group]
        fitted = ridge_fit(feats[train], targets[train], lam)
        out[group] = [ridge_predict(feats[i], *fitted) for i in group]
    return out


def export_ridge(records: List[dict], lam: float, out_path: Path) -> dict:
    """Fit the ridge on every material that is not sealed and write deployable coefficients.

    The C++ OpticsSurrogate ridge backend (no LibTorch) loads this JSON via
    optics.derive.surrogateModelPath and evaluates
    n = bias + sum_i w_i * (x_i - mean_i)/std_i with the same standardisation.
    The element order must match OpticsSurrogate::kCompositionElements; the 15th
    feature (density) is implicit after the 14 named element slots.
    """
    feats = np.array([feature_vector(r) for r in records])
    targets = np.array([r["handbook"] for r in records])
    w, bias, mean, std = ridge_fit(feats, targets, lam)
    model = {
        "model": "ridge_optics_n_v1",
        "elements": ELEMENTS + ["other"],  # 14 names; density is the implicit 15th feature
        "feature_count": int(len(w)),
        "weights": [float(x) for x in w],
        "mean": [float(x) for x in mean],
        "std": [float(x) for x in std],
        "bias": float(bias),
        "ridge_lambda": float(lam),
        "materials_trained": int(len(records)),
        "note": ("composition (+density) -> handbook n@589nm, standardised ridge, "
                 "trained on the optics panel without its sealed liquids. Leave-one-out "
                 "validated for generalisation; memorises in-panel materials. "
                 "Deploy via optics.derive.surrogateModelPath (opt-in)."),
    }
    out_path = Path(out_path).expanduser()
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(model, indent=2) + "\n", encoding="utf-8")
    return model


def grade(records: List[dict], lam: float) -> Tuple[dict, RefractionModel]:
    """All three tests, and the model trained on every material that is not sealed."""
    train = [r for r in records if r["name"] not in SEALED]
    sealed = [r for r in records if r["name"] in SEALED]
    truth = np.array([r["handbook"] for r in train])
    extractor = np.array([r["n_extractor"] for r in train])
    organic = np.array([FAMILY[r["name"]] in ORGANIC for r in train])
    extractor_rms = rms(extractor - truth)
    families = sorted({FAMILY[r["name"]] for r in train})
    tests = {"one_out": [[i] for i in range(len(train))],
             "family_out": [[i for i, r in enumerate(train) if FAMILY[r["name"]] == f] for f in families]}
    summary = {"materials": len(train), "extractor_rms_error": extractor_rms, "tests": {}}
    rows = {r["name"]: {"name": r["name"], "family": FAMILY[r["name"]], "handbook": r["handbook"],
                        "extractor": r["n_extractor"]} for r in records}
    learned = {test: left_out(train, groups) for test, groups in tests.items()}
    # The stated errors are widened by how far off they were on families the model had not seen. Only
    # the errors change, never a prediction.
    scale = max(1.0, rms(learned["family_out"]["off"]))
    for test, groups in tests.items():
        ridge = leave_out_ridge(train, groups, lam)
        atoms = left_out(train, groups, ATOMS_ONLY)["n"]
        n, error = learned[test]["n"], learned[test]["error"] * scale
        used = error < extractor_rms
        chosen = np.where(used, n, extractor)
        candidates = {"extractor": extractor, "ridge": ridge, "atoms": atoms, "atoms_bonding": n,
                      "engine_choice": chosen}
        summary["tests"][test] = {
            "mean_abs_error": {k: float(np.abs(v - truth).mean()) for k, v in candidates.items()},
            "mean_abs_error_organic": {k: float(np.abs(v - truth)[organic].mean()) for k, v in candidates.items()},
            "learned_used": int(used.sum()), "refused": [train[i]["name"] for i in np.flatnonzero(~used)],
            "within_one_error": float((np.abs(n - truth)[used] <= error[used]).mean()),
            "within_two_errors": float((np.abs(n - truth)[used] <= 2 * error[used]).mean()),
            "rms_errors_off": rms(learned[test]["off"])}
        for i, r in enumerate(train):
            rows[r["name"]][test] = {"ridge": float(ridge[i]), "learned": float(n[i]),
                                     "standard_error": float(error[i]), "used": bool(used[i])}
    model = RefractionModel(train)
    summary["error_scale"] = scale
    summary["kernel"], summary["noise"] = dict(model.kernel._asdict()), model.noise
    if sealed:
        n, error = model.predict(sealed)
        fitted = ridge_fit(np.array([feature_vector(r) for r in train]), truth, lam)
        for r, value, e in zip(sealed, n, error * scale):
            rows[r["name"]]["sealed"] = {"ridge": ridge_predict(feature_vector(r), *fitted), "learned": float(value),
                                         "standard_error": float(e),
                                         "used": bool(e < extractor_rms)}
        off = {k: float(np.mean([abs(f(rows[r["name"]]) - r["handbook"]) for r in sealed]))
               for k, f in (("extractor", lambda row: row["extractor"]), ("ridge", lambda row: row["sealed"]["ridge"]),
                            ("atoms_bonding", lambda row: row["sealed"]["learned"]))}
        summary["tests"]["sealed"] = {"mean_abs_error": off, "liquids": [r["name"] for r in sealed]}
    summary["rows"] = list(rows.values())
    return summary, model


def run(args: argparse.Namespace) -> int:
    run_dir = Path(args.run).expanduser().resolve()
    records = load_panel(run_dir)
    train = [r for r in records if r["name"] not in SEALED]
    if len(train) < 4:
        print(f"error: only {len(train)} panel materials found in {run_dir}", file=sys.stderr)
        return 2
    missing = sorted(set(HANDBOOK_N) - {r["name"] for r in records})
    if missing:
        print(f"error: {run_dir} has no {', '.join(missing)}: rerun optics_training_panel.js", file=sys.stderr)
        return 2

    if args.export:
        model = export_ridge(train, args.ridge_lambda, Path(args.export))
        print(f"==> Exported ridge model ({model['materials_trained']} materials, "
              f"{model['feature_count']} features) to {args.export}")
        if args.no_write and not args.export_refraction:
            return 0

    summary, model = grade(records, args.ridge_lambda)
    # Flat copies of the headline errors, which the scenario purity report quotes.
    headline = {f"mae_{method}_{test}": round(result["mean_abs_error"][key], 4)
                for test, result in summary["tests"].items()
                for method, key in (("extractor", "extractor"), ("learned", "atoms_bonding"))}
    summary = {"run_dir": portable_path(run_dir), "ridge_lambda": args.ridge_lambda, **headline, **summary}
    if args.export_refraction:
        evidence = {test: {"learned": round(result["mean_abs_error"]["atoms_bonding"], 4),
                           "extractor": round(result["mean_abs_error"]["extractor"], 4)}
                    for test, result in summary["tests"].items()}
        out = Path(args.export_refraction).expanduser()
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(model.export(summary["error_scale"], summary["extractor_rms_error"],
                                               {"mean_abs_error": evidence, "sealed": sorted(SEALED)}),
                                  indent=1) + "\n", encoding="utf-8")
        print(f"==> Exported refraction model ({len(model.records)} materials) to {out}")

    md = render_markdown(summary)
    if args.no_write:
        print(md)
    else:
        for path, text in ((args.report, md), (args.json, json.dumps(summary, indent=2)),
                           (args.txt, render_text(summary))):
            target = Path(path).expanduser()
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(text, encoding="utf-8")
            print(f"==> Wrote {target}")
        for test, result in summary["tests"].items():
            print(f"{test:10s} " + "  ".join(f"{k}={v:.4f}" for k, v in result["mean_abs_error"].items()))
    return 0


METHODS = [("extractor", "extractor"), ("ridge", "ridge"), ("atoms", "atoms"),
           ("atoms_bonding", "atoms + bonding"), ("engine_choice", "engine's choice")]
TESTS = [("one_out", "each material left out"), ("family_out", "each family left out whole"),
         ("sealed", "sealed liquids")]


def render_markdown(s: dict) -> str:
    L = ["# Refractive index models — tests on materials not trained on", "",
         f"- Panel run: `{s['run_dir']}`",
         f"- Trained on {s['materials']} materials; the sealed liquids are never trained on.", "",
         "Each number is the mean of |n − measured n| at 589 nm, over materials the model did not see. The",
         "extractor is the engine's derivation from Geant4 data, the same in every row. The engine's choice",
         "uses *atoms + bonding* where its standard error is below the extractor's rms error "
         f"({s['extractor_rms_error']:.3f}), and the extractor elsewhere.", "",
         "| Test | " + " | ".join(label for _, label in METHODS) + " |", "|---|" + "---:|" * len(METHODS)]
    for key, label in TESTS:
        if key not in s["tests"]:
            continue
        for part, suffix in (("mean_abs_error", ""), ("mean_abs_error_organic", ", organic only")):
            errors = s["tests"][key].get(part)
            if errors:
                L.append(f"| {label}{suffix} | "
                         + " | ".join(f"{errors[m]:.4f}" if m in errors else "–" for m, _ in METHODS) + " |")
    L += ["", "## Are its error bars right?", "",
          f"On left-out families the raw errors were too small, so every stated error is widened {s['error_scale']:.2f} times.",
          "The scale was set on those same families, so the family row shows the fit, not a test.", "",
          "| Test | learned index used | within one error | within two | refused |", "|---|---:|---:|---:|---|"]
    for key, label in TESTS[:2]:
        t = s["tests"][key]
        L.append(f"| {label} | {t['learned_used']} of {s['materials']} | {t['within_one_error']:.0%} | "
                 f"{t['within_two_errors']:.0%} | {', '.join(t['refused']) or 'none'} |")
    L += ["", "## Sealed liquids", "", "| Liquid | measured | extractor | ridge | atoms + bonding | off by |",
          "|---|---:|---:|---:|---:|---:|"]
    for r in s["rows"]:
        if "sealed" in r:
            v = r["sealed"]
            L.append(f"| {r['name']} | {r['handbook']:.4f} | {r['extractor']:.4f} | {v['ridge']:.4f} | "
                     f"{v['learned']:.4f} ± {v['standard_error']:.4f} | {v['learned'] - r['handbook']:+.4f} |")
    L += ["", "## Every training material, predicted without it", "",
          "| Material | family | measured | extractor | without this material | without its family |",
          "|---|---|---:|---:|---:|---:|"]
    for r in s["rows"]:
        if "one_out" in r:
            cells = [f"{r[t]['learned']:.3f} ± {r[t]['standard_error']:.3f}" + ("" if r[t]["used"] else " (refused)")
                     for t in ("one_out", "family_out")]
            L.append(f"| {r['name']} | {r['family']} | {r['handbook']:.4f} | {r['extractor']:.4f} | "
                     + " | ".join(cells) + " |")
    return "\n".join(L) + "\n"


def render_text(s: dict) -> str:
    L = ["TRECH benchmark reference: refractive index models on materials not trained on",
         "=" * 78, "", f"Trained on {s['materials']} materials. Mean |n - measured| at 589 nm.", "",
         f"  {'test':<28}" + "".join(f"{label:>17}" for _, label in METHODS)]
    for key, label in TESTS:
        if key in s["tests"]:
            errors = s["tests"][key]["mean_abs_error"]
            L.append(f"  {label:<28}" + "".join(f"{errors[m]:>17.4f}" if m in errors else f"{'-':>17}"
                                               for m, _ in METHODS))
    L += ["", f"  {'material':<22}{'measured':>10}{'extractor':>11}{'learned':>10}{'error':>9}   test"]
    for r in s["rows"]:
        test = "sealed" if "sealed" in r else "one_out"
        L.append(f"  {r['name']:<22}{r['handbook']:>10.4f}{r['extractor']:>11.4f}{r[test]['learned']:>10.4f}"
                 f"{r[test]['standard_error']:>9.4f}   {test.replace('_', ' ')}{'' if r[test]['used'] else ', refused'}")
    L += ["", "Regenerate:",
          "  ./build/dev/trech run examples/scenarios/optics_training_panel/optics_training_panel.js \\",
          "      --events 1 --output build/dev/out_optics_panel",
          "  python3 scripts/validate_optics_surrogate.py --run build/dev/out_optics_panel", ""]
    return "\n".join(L)


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--run", default="build/dev/out_optics_panel",
                    help="panel output dir (trech_viz_scene.json with derived_optics)")
    ap.add_argument("--ridge-lambda", type=float, default=1.0,
                    help="ridge regularisation strength (small panel -> keep firm)")
    ap.add_argument("--report", default="docs/validation/validation_optics_surrogate.md")
    ap.add_argument("--json", default="docs/validation/validation_optics_surrogate.json")
    ap.add_argument("--txt", default="docs/validation/benchmarks/validation_optics_surrogate.txt")
    ap.add_argument("--no-write", action="store_true")
    ap.add_argument("--export", default=None,
                    help="write the ridge coefficients here (data/optics_surrogate_ridge.json)")
    ap.add_argument("--export-refraction", default=None,
                    help="write the atoms + bonding model here (data/optics_refraction.json)")
    return run(ap.parse_args(argv))


if __name__ == "__main__":
    sys.exit(main())
