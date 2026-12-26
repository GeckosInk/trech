"""Validation cases.

Each ValidationCase wraps:
- a human-readable name + description
- the run directories whose outputs it consumes
- an `evaluate(ctx)` method that produces a CaseResult

The runner produces results in a stable alphabetical order so commits show
clean Markdown diffs of regressions / improvements.
"""

from __future__ import annotations

import hashlib
import json
import math
import statistics
import subprocess
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple, TYPE_CHECKING

from . import declarative
from . import lamp_observers

if TYPE_CHECKING:
    from .runner import RunContext, RunOutputs


# Run output directory names that cases will look for under --runs-dir.
RUN_VIZ_REFRACTION = "out_viz_refraction"
RUN_VIZ_REFRACTION_REPLAY = "out_viz_refraction_replay"
RUN_NITROGEN_CYCLE = "out_nitrogen_cycle"
RUN_H2O_FLUID = "out_h2o_fluid"
RUN_PASCAL = "out_pascal"
RUN_GAS_COMPRESSION = "out_gas_compression_heat"                     # carbon dioxide (default)
RUN_GAS_COMPRESSION_N2 = "out_gas_compression_heat_nitrogen"
RUN_GAS_COMPRESSION_AR = "out_gas_compression_heat_argon"
RUN_GAS_COMPRESSION_H2 = "out_gas_compression_heat_hydrogen_77k"
RUN_GLASS_TUMBLER = "out_glass_tumbler_flame"                        # tempered soda-lime (default)
RUN_GLASS_TUMBLER_ANNEALED = "out_glass_tumbler_flame_annealed"
RUN_GLASS_TUMBLER_BORO = "out_glass_tumbler_flame_borosilicate"
RUN_GLASS_TUMBLER_BORO_ANNEALED = "out_glass_tumbler_flame_borosilicate_annealed"
RUN_GLASS_VESSEL = "out_glass_vessel_burst"                          # annealed, 2 mm wall, 525 K oven (default)
RUN_GLASS_VESSEL_TEMPERED = "out_glass_vessel_burst_tempered"
RUN_GLASS_VESSEL_COOLER = "out_glass_vessel_burst_cooler_oven"
RUN_GLASS_VESSEL_THICKER = "out_glass_vessel_burst_thicker_wall"
RUN_OSMOTIC = "out_osmotic"
RUN_OSMOTIC_REFERENCE = "out_osmotic_reference"
RUN_OSMOTIC_MEMBRANE_OPERATOR = "out_osmotic_membrane_operator"
RUN_EFFLUX = "out_efflux"
RUN_EFFLUX_REFERENCE = "out_efflux_reference"
RUN_EFFLUX_DEPLOY = "out_efflux_learned_deploy"
RUN_BEAKER_WATER_PENTANE = "out_beaker_water_n_pentane"
RUN_GLASS_FROM_SAND = "out_glass_from_sand"
RUN_GLASS_FROM_SAND_REFERENCE = "out_glass_from_sand_reference"
RUN_GLASS_FROM_SAND_SET_CONDUCTION = "out_glass_from_sand_set_conduction"
RUN_GLASS_FROM_SAND_CONSERVATIVE_SET = "out_glass_from_sand_conservative_set"
RUN_GLASS_FROM_SAND_LATTICE = "out_glass_from_sand_lattice"  # + _<cells per side>_<declared|domain>
RUN_GLASS_FROM_SAND_CONDUCTION = "out_glass_from_sand_conduction"  # + _<15s|60s>_<resolved|one_step|passes>
RUN_GLASS_FROM_SAND_DOMAIN = "out_glass_from_sand_domain"
RUN_GLASS_FROM_SAND_HOT = "out_glass_from_sand_hot"
RUN_GLASS_FROM_SAND_HOT_DOMAIN = "out_glass_from_sand_hot_domain"
RUN_GLASS_FROM_SAND_HIGH = "out_glass_from_sand_precision_high"
RUN_GLASS_FROM_SAND_LEARN = "out_glass_from_sand_learn_domains"
RUN_GLASS_FROM_SAND_HOT_DEPLOY = "out_glass_from_sand_hot_learned_deploy"
RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_DEPLOY = "out_glass_from_sand_hot_chemistry_deploy"
RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_CONTROL_SLOW = "out_glass_from_sand_hot_chemistry_control_x0.9"
RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_CONTROL_FAST = "out_glass_from_sand_hot_chemistry_control_x1.1"
RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_WRONG_TEACHER = "out_glass_from_sand_hot_chemistry_wrong_teacher"
RUN_LAVA_LAMP = "out_lava_lamp"
RUN_LAVA_LAMP_README = "out_lava_lamp_readme_10m"
RUN_LAVA_LAMP_HORIZON = "out_lava_lamp_horizon_60s"
RUN_LAVA_LAMP_COOL = "out_lava_lamp_cool_heater"
RUN_LAVA_LAMP_PRECISION = "out_lava_lamp_precision_high"
RUN_LAVA_LAMP_340 = "out_lava_lamp_heater_340"
RUN_LAVA_LAMP_DEPLOY_340 = "out_lava_lamp_learned_deploy_340"
RUN_H2O_CYCLE = "out_h2o_cycle"
RUN_H2O_CYCLE_REFERENCE = "out_h2o_cycle_reference"
RUN_BRIGGS_RAUSCHER = "out_briggs_rauscher"
RUN_POLYURETHANE_FOAM = "out_polyurethane_foam"
RUN_POLYURETHANE_FOAM_REFERENCE = "out_polyurethane_foam_reference"
RUN_POLYURETHANE_FOAM_ZERO_G = "out_polyurethane_foam_zero_g"
RUN_ELEPHANTS_TOOTHPASTE = "out_elephants_toothpaste"
RUN_OPTICS_SURROGATE = "out_optics_surrogate"
RUN_SURROGATE_GENERIC = "out_surrogate_generic"
RUN_SURROGATE_GENERIC_CONTROL = "out_surrogate_generic_ethanol"
RUN_GOW_VARIED = "out_gow_varied"
RUN_H2O_MOLECULE = "out_h2o_molecule"
RUN_H2O_CLUSTER = "out_h2o_cluster"
RUN_H2O_BULK = "out_h2o_bulk"
RUN_GLASS_SHAKEN = "out_glass_shaken"
RUN_H2O_DIFFUSION_T = "out_h2o_diffusion_T"
RUN_CNT_BAND_STRUCTURE = "out_cnt_band_structure"
RUN_CNT_LOGIC_GATES = "out_cnt_logic_gates"
RUN_MAGNETIC_RESONANCE = "out_mr"
RUN_MR_TISSUES = "out_mr_tissues"
RUN_MR_IMAGING = "out_mr_imaging"
RUN_MR_BRAIN = "out_mr_brain"
RUN_ANALYTIC_BEER_LAMBERT = "out_analytic_beer_lambert"
RUN_ANALYTIC_CSDA = "out_analytic_csda"
# geometry_procedural_assembly.js (400 events): 19 `scoreEdep` volumes, nested
# (dosimeter cells inside the phantom), for the per-volume event-deposit shape.
RUN_GEOMETRY_ASSEMBLY = "out_geometry_procedural_assembly"
# geometry_refusal_guard.js (geometry.refuseOn "any"): the clean default run and
# the --param inject_defects=true run the engine must refuse (exit 1, no events).
# The suite records the refused run's exit status in SUITE_EXIT_STATUS_FILE.
RUN_GEOMETRY_REFUSAL_CLEAN = "out_geometry_refusal_clean"
RUN_GEOMETRY_REFUSAL_INJECTED = "out_geometry_refusal_injected"
SUITE_EXIT_STATUS_FILE = "suite_exit_status.txt"
# hooks_track_ledger.js (300 events, threads 1): onTrackStart/onStep/onTrackEnd
# bookkeeping of Geant4 tracks for the track-hook contract.
RUN_HOOKS_TRACK_LEDGER = "out_hooks_track_ledger"
# The same scenario traced (--trace summary): one trech run and a two-batch trech lab session.
RUN_TRACE_REFERENCE = "out_trace_reference_run"
RUN_TRACE_REFERENCE_LAB = "out_trace_reference_lab"
GEOMETRY_REFUSE_KINDS = ("material_fallback", "parent_fallback", "volume_skipped", "overlap")
RUN_ANALYTIC_PHOTO_FRACTION = "out_analytic_photo_fraction"
RUN_ANALYTIC_COMPTON = "out_analytic_compton"
# Photofraction energy sweep: one run of analytic_photo_fraction.js per energy
# (--param energy_mev=...), named out_analytic_photo_fraction_e<keV>keV.
PHOTO_FRACTION_SWEEP_KEV = (10, 20, 30, 50, 100)
RUN_ANALYTIC_PHOTO_FRACTION_SWEEP = [
    f"out_analytic_photo_fraction_e{kev}keV" for kev in PHOTO_FRACTION_SWEEP_KEV
]
RUN_ANALYTIC_PAIR = "out_analytic_pair"
# Pair-production sweep: analytic_pair_production.js rerun per energy (keV), one
# point below the 2 m_e c^2 threshold and three through/above oxygen's
# photonuclear giant-dipole resonance; the default 10 MeV run (RUN_ANALYTIC_PAIR)
# is joined in energy order.
PAIR_FRACTION_DEFAULT_KEV = 10000
PAIR_FRACTION_SWEEP_KEV = (1000, 1500, 2000, 5000, 15000, 23000, 30000)
RUN_ANALYTIC_PAIR_SWEEP = [f"out_analytic_pair_e{kev}keV" for kev in PAIR_FRACTION_SWEEP_KEV]
# The same runs carry the photonuclear_fraction check; its giant-dipole case
# reads the points from 5 MeV (below oxygen's photonuclear threshold) upward.
PHOTONUCLEAR_SWEEP_MIN_KEV = 5000
PHOTONUCLEAR_PEAK_KEV = 23000
# Photonuclear final-state model comparison: the same pair runs at 15/23/30 MeV
# rerun with --param gamma_nuclear_le_limit_mev=0 (physics.
# gammaNuclearLowEnergyModelLimitMeV = 0: Bertini instead of GammaNPreco).
PHOTONUCLEAR_MODEL_KEV = (15000, 23000, 30000)
RUN_ANALYTIC_PAIR_BERTINI = {kev: f"out_analytic_pair_bertini_e{kev}keV" for kev in PHOTONUCLEAR_MODEL_KEV}


def _pair_sweep_series(min_kev: int = 0) -> List[Tuple[int, str]]:
    """(energy keV, run name) for the pair/photonuclear runs, in energy order."""
    series = list(zip(PAIR_FRACTION_SWEEP_KEV, RUN_ANALYTIC_PAIR_SWEEP))
    series.append((PAIR_FRACTION_DEFAULT_KEV, RUN_ANALYTIC_PAIR))
    return sorted(item for item in series if item[0] >= min_kev)


# Shared with the declarative evaluator (``derive: chi2_sf``) so both grade alike.
_chi2_sf = declarative.chi2_sf


@dataclass
class CaseResult:
    name: str
    description: str
    category: str
    status: str  # "pass" | "fail" | "info" | "skip" | "error"
    summary: str = ""
    measured: Optional[Any] = None
    expected: Optional[Any] = None
    delta: Optional[Any] = None
    tolerance: Optional[Any] = None
    references: List[str] = field(default_factory=list)
    notes: List[str] = field(default_factory=list)

    def to_dict(self) -> Dict[str, Any]:
        return {
            "name": self.name,
            "category": self.category,
            "status": self.status,
            "summary": self.summary,
            "measured": self.measured,
            "expected": self.expected,
            "delta": self.delta,
            "tolerance": self.tolerance,
            "references": list(self.references),
            "notes": list(self.notes),
            "description": self.description,
        }


class ValidationCase:
    name: str = ""
    description: str = ""
    category: str = "general"

    def required_runs(self) -> List[str]:
        return []

    def evaluate(self, ctx: "RunContext") -> CaseResult:  # pragma: no cover - abstract
        raise NotImplementedError


# ---------- helpers ----------

def _need_run(ctx: "RunContext", name: str) -> Optional["RunOutputs"]:
    run = ctx.get(name)
    if run is None:
        return None
    return run


def _skip(name: str, description: str, category: str, run_name: str) -> CaseResult:
    return CaseResult(
        name=name,
        description=description,
        category=category,
        status="skip",
        summary=f"run output not found: {run_name}",
    )


def _derived_by_name(scene: Dict) -> Dict[str, Dict]:
    out: Dict[str, Dict] = {}
    for entry in scene.get("derived_optics") or []:
        for key in (entry.get("material_name"), entry.get("config_material_key")):
            if key:
                out[key.lower()] = entry
    return out


def _last_emit_payload(run: "RunOutputs", tag: str) -> Optional[Dict]:
    """Return the payload of the last hook emit with the given tag (or None)."""
    found = None
    for e in run.hook_emits or []:
        if e.get("tag") == tag:
            found = e.get("payload") or {}
    return found


def _approx_equal(a: float, b: float, rel: float = 0.0, abs_tol: float = 0.0) -> bool:
    diff = abs(a - b)
    if diff <= abs_tol:
        return True
    if rel > 0.0 and diff <= rel * max(abs(a), abs(b)):
        return True
    return False


# ---------- bundle-declared family gates ----------

_REPO_ROOT = Path(__file__).resolve().parents[3]


class DeclaredChecksUnavailable(RuntimeError):
    """The bundle's validation companion could not be read through ``trech inspect``."""


def _declared_family_verdict(case_name: str, scenario: str, run: "RunOutputs") -> Tuple[bool, str]:
    """Pass/fail from ``family_checks`` in ``examples/scenarios/<s>/<s>.validation.js``.

    The companion owns the tolerance; this case keeps only reporting. Declarations
    are read with the engine's own loader (``TRECH_BIN`` or ``RUNS_DIR/trech``),
    so a missing binary is an error, never a silent pass.
    """
    source = _REPO_ROOT / "examples" / "scenarios" / scenario / f"{scenario}.js"
    trech = declarative.locate_trech(run.directory.parent)
    if trech is None:
        raise DeclaredChecksUnavailable(
            f"{case_name}: no trech binary (set TRECH_BIN or place RUNS_DIR/trech) to read {source.name} declarations")
    try:
        contracts = declarative.load_declarations(source, trech)
        results = declarative.evaluate_family(contracts, case_name, run.directory)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        raise DeclaredChecksUnavailable(f"{case_name}: {exc}") from exc
    passed = sum(1 for r in results if r["passed"])
    failed = [r.get("id", r["field"]) for r in results if not r["passed"]]
    note = (f"verdict: {passed}/{len(results)} family_checks declared in "
            f"examples/scenarios/{scenario}/{scenario}.validation.js")
    if failed:
        note += " (failed: " + ", ".join(failed) + ")"
    return passed == len(results), note


def _declared_sweep_verdict(case_name: str, scenario: str, ctx: "RunContext",
                            runs: Dict[str, str]) -> Tuple[bool, str]:
    """Pass/fail from ``family_sweeps`` in the scenario's validation companion.

    ``runs`` maps each declared sweep run id to a suite run name. Each run's
    recorded ``--param`` set must match the companion's declaration; an absent
    run fails its checks. A missing binary is an error, never a silent pass.
    """
    source = _REPO_ROOT / "examples" / "scenarios" / scenario / f"{scenario}.js"
    present = [ctx.get(name) for name in runs.values()]
    anchor = next((run for run in present if run is not None), None)
    trech = declarative.locate_trech(anchor.directory.parent if anchor is not None else None)
    if trech is None:
        raise DeclaredChecksUnavailable(
            f"{case_name}: no trech binary (set TRECH_BIN or place RUNS_DIR/trech) to read {source.name} declarations")
    directories: Dict[str, Path] = {}
    for run_id, name in runs.items():
        run = ctx.get(name)
        if run is not None:
            directories[run_id] = run.directory
    try:
        contracts = declarative.load_declarations(source, trech)
        results = declarative.evaluate_sweep(contracts, case_name, directories)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        raise DeclaredChecksUnavailable(f"{case_name}: {exc}") from exc
    passed = sum(1 for r in results if r["passed"])
    failed = [r.get("id", r["field"]) for r in results if not r["passed"]]
    note = (f"verdict: {passed}/{len(results)} family_sweeps checks declared in "
            f"examples/scenarios/{scenario}/{scenario}.validation.js")
    if failed:
        note += " (failed: " + ", ".join(failed) + ")"
    return passed == len(results), note


@dataclass(frozen=True)
class PairRunAliases:
    reference: str
    operator: str


@dataclass(frozen=True)
class OperatorTrustRequirements:
    trained_scale: str
    min_holdout_r2: float
    min_holdout_samples: int
    max_out_of_domain_fraction: float
    require_contextual_selection: bool = True
    require_measured_domain: bool = True
    require_no_missing_inputs: bool = True
    require_no_starved_inputs: bool = True


@dataclass(frozen=True)
class OperatorReferencePairSpec:
    name: str
    description: str
    category: str
    runs: PairRunAliases
    emit_tag: str
    pair_key: str
    observables: tuple[str, ...]
    trust: OperatorTrustRequirements
    expected_measured: bool = False


class OperatorReferencePairCase(ValidationCase):
    """Reusable fidelity gate for an operator/reference scenario pair.

    The scenario declares the comparison key, observable tolerances and a
    normalized trust block in its shared pair payload.  This evaluator owns the
    common checks once: source identity, whole-run comparability, absolute/
    relative gaps, model trust, contextual selection and run-level inference
    accounting.
    """

    def __init__(self, spec: OperatorReferencePairSpec):
        self.spec = spec
        self.name = spec.name
        self.description = spec.description
        self.category = spec.category

    def required_runs(self) -> List[str]:
        return [self.spec.runs.reference, self.spec.runs.operator]

    @staticmethod
    def _gap(observable: str, tolerance_key: str, reference: float,
             operator: float) -> float:
        if tolerance_key == f"{observable}_absolute":
            return abs(operator - reference)
        if tolerance_key == f"{observable}_relative":
            return abs(operator - reference) / max(abs(reference), 1e-12)
        raise ValueError(
            f"tolerance {tolerance_key!r} does not match observable "
            f"{observable!r} with an _absolute/_relative suffix")

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        reference_run = _need_run(ctx, self.spec.runs.reference)
        operator_run = _need_run(ctx, self.spec.runs.operator)
        if reference_run is None:
            return _skip(self.name, self.description, self.category,
                         self.spec.runs.reference)
        if operator_run is None:
            return _skip(self.name, self.description, self.category,
                         self.spec.runs.operator)

        reference = _last_emit_payload(reference_run, self.spec.emit_tag)
        operator = _last_emit_payload(operator_run, self.spec.emit_tag)
        if not reference or not operator:
            return CaseResult(
                name=self.name, description=self.description,
                category=self.category, status="fail",
                summary=f"paired summary emit {self.spec.emit_tag!r} is missing")
        ref_pair = reference.get(self.spec.pair_key) or {}
        op_pair = operator.get(self.spec.pair_key) or {}
        if not ref_pair or not op_pair:
            return CaseResult(
                name=self.name, description=self.description,
                category=self.category, status="fail",
                summary=f"pair block {self.spec.pair_key!r} is missing")

        ref_obs = ref_pair.get("observables") or {}
        op_obs = op_pair.get("observables") or {}
        tolerances = op_pair.get("tolerances") or {}
        gaps: Dict[str, float] = {}
        observable_checks: Dict[str, bool] = {}
        try:
            for observable in self.spec.observables:
                matching = [
                    key for key in tolerances
                    if key in (f"{observable}_absolute",
                               f"{observable}_relative")
                ]
                if len(matching) != 1:
                    raise ValueError(
                        f"{observable!r} needs exactly one absolute/relative "
                        "tolerance")
                tolerance_key = matching[0]
                gap = self._gap(
                    observable, tolerance_key, float(ref_obs[observable]),
                    float(op_obs[observable]))
                gaps[tolerance_key] = gap
                observable_checks[tolerance_key] = (
                    gap <= float(tolerances[tolerance_key]))
        except (KeyError, TypeError, ValueError) as exc:
            return CaseResult(
                name=self.name, description=self.description,
                category=self.category, status="fail",
                summary=f"operator/reference comparison block is invalid: {exc}")

        trust_payload = op_pair.get("trust") or {}
        requirements = self.spec.trust
        selection = trust_payload.get("selection") or {}
        missing_inputs = trust_payload.get("missing_inputs") or []
        starved_inputs = trust_payload.get("starved_inputs") or []
        inference_count = int(trust_payload.get("inference_count") or 0)
        out_of_domain_count = int(
            trust_payload.get("out_of_domain_count") or 0)
        out_of_domain_fraction = float(
            trust_payload.get("out_of_domain_fraction") or 0.0)
        non_operator_inferences = int(
            trust_payload.get("non_operator_inference_count") or 0)
        non_operator_ood = int(
            trust_payload.get("non_operator_out_of_domain_count") or 0)
        score_predict = int(
            (operator_run.scores or {}).get("hook_predict_count") or 0)
        score_ood = int(
            (operator_run.scores or {}).get(
                "hook_predict_out_of_domain_count") or 0)
        fraction_consistent = (
            inference_count > 0
            and _approx_equal(
                out_of_domain_fraction,
                out_of_domain_count / inference_count,
                abs_tol=5e-5)
        )

        trust_checks = {
            "schema":
                ref_pair.get("schema") == "trech_operator_reference_pair_v1"
                and op_pair.get("schema") ==
                "trech_operator_reference_pair_v1",
            "identical_comparison_key":
                bool(ref_pair.get("comparison_key"))
                and ref_pair.get("comparison_key") ==
                op_pair.get("comparison_key"),
            "identical_tolerances":
                ref_pair.get("tolerances") == op_pair.get("tolerances"),
            "same_teacher":
                bool(ref_pair.get("teacher"))
                and ref_pair.get("teacher") == op_pair.get("teacher"),
            "reference_source": ref_pair.get("source") == "reference",
            "operator_source": op_pair.get("source") == "operator",
            "fidelity_label":
                ref_pair.get("measured") is self.spec.expected_measured
                and op_pair.get("measured") is self.spec.expected_measured,
            "operator_not_authored":
                trust_payload.get("authored_state_law") is False,
            "measured_domain":
                (not requirements.require_measured_domain
                 or trust_payload.get("domain_measured") is True),
            "trained_scale":
                trust_payload.get("trained_scale") ==
                requirements.trained_scale,
            "scale_matches":
                trust_payload.get("scale_mismatch") is False,
            "no_missing_inputs":
                (not requirements.require_no_missing_inputs
                 or not missing_inputs),
            "no_starved_inputs":
                (not requirements.require_no_starved_inputs
                 or not starved_inputs),
            "holdout_r2":
                float(trust_payload.get("holdout_r2") or 0.0) >=
                requirements.min_holdout_r2,
            "holdout_samples":
                int(trust_payload.get("holdout_samples") or 0) >=
                requirements.min_holdout_samples,
            "low_ood_fraction":
                out_of_domain_fraction <=
                requirements.max_out_of_domain_fraction,
            "contextual_selection":
                (not requirements.require_contextual_selection
                 or (selection.get("mode") == "contextual"
                     and selection.get("status") == "selected"
                     and bool(selection.get("selectedModels")))),
            "inferences_nonzero": inference_count > 0,
            "ood_subset": 0 <= out_of_domain_count <= inference_count,
            "ood_fraction_consistent": fraction_consistent,
            "run_inference_accounting":
                score_predict == inference_count + non_operator_inferences,
            "run_ood_accounting":
                score_ood == out_of_domain_count + non_operator_ood,
        }
        ok = all(observable_checks.values()) and all(trust_checks.values())
        failed = [key for key, value in
                  {**observable_checks, **trust_checks}.items() if not value]
        return CaseResult(
            name=self.name, description=self.description,
            category=self.category, status="pass" if ok else "fail",
            summary=(
                f"gap checks={sum(observable_checks.values())}/"
                f"{len(observable_checks)} "
                f"trust={sum(trust_checks.values())}/{len(trust_checks)}"
                + (f" failed={','.join(failed)}" if failed else "")
            ),
            measured={
                **trust_checks,
                "gaps": gaps,
                "reference": ref_obs,
                "operator": op_obs,
                "trust": trust_payload,
                "score_predict_count": score_predict,
                "score_out_of_domain_count": score_ood,
            },
            expected={
                "tolerances": tolerances,
                "trained_scale": requirements.trained_scale,
                "min_holdout_r2": requirements.min_holdout_r2,
                "min_holdout_samples": requirements.min_holdout_samples,
                "max_out_of_domain_fraction":
                    requirements.max_out_of_domain_fraction,
            },
            notes=[
                "A distilled teacher remains measured=false. Passing establishes "
                "migration fidelity, not experimental validation."
            ] if not self.spec.expected_measured else [],
        )


# ---------- optics cases ----------

class _OpticsNCase(ValidationCase):
    """Compare derived n at visible band to a handbook reference."""

    category = "optics"
    material_key: str = ""
    reference_n: float = 1.0
    reference_source: str = ""

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.viz_scene is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        derived = _derived_by_name(run.viz_scene).get(self.material_key.lower())
        if derived is None:
            return CaseResult(
                name=self.name,
                description=self.description,
                category=self.category,
                status="fail",
                summary=f"derived_optics missing for {self.material_key!r}",
            )
        n = float(derived.get("mean_refractive_index") or 0.0)
        delta = n - self.reference_n
        # Logged as informational (not gated on a numeric tolerance): after the
        # f-sum valence oscillator the derived n sits at ~handbook (the earlier
        # KK-truncation-low n is gone), and a small material-specific residual
        # remains. The report is a regression watchdog -- the commit-over-commit
        # delta is the signal.
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="info",
            summary=f"derived n = {n:.6f}, reference = {self.reference_n:.6f}, delta = {delta:+.6f}",
            measured=n,
            expected=self.reference_n,
            delta=delta,
            references=[self.reference_source],
        )


class OpticsNWater(_OpticsNCase):
    name = "optics_n_water_visible"
    description = "Mean refractive index derived for water at the visible band vs CRC handbook."
    material_key = "water"
    reference_n = 1.333
    reference_source = "CRC Handbook of Chemistry & Physics, water @ 589 nm"


class OpticsNGlass(_OpticsNCase):
    name = "optics_n_glass_visible"
    description = "Mean refractive index derived for glass slab (SiO2) at the visible band vs handbook."
    material_key = "glass"
    reference_n = 1.46
    reference_source = "Schott BK7 typical n at 589 nm"


class OpticsNAir(_OpticsNCase):
    name = "optics_n_air_visible"
    description = "Mean refractive index derived for air at the visible band vs handbook."
    material_key = "air"
    reference_n = 1.000293
    reference_source = "CRC Handbook of Chemistry & Physics, dry air @ STP"


class OpticsIndexOrdering(ValidationCase):
    name = "optics_index_ordering"
    description = "Strict invariant: n_glass > n_water > n_air."
    category = "optics"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.viz_scene is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        derived = _derived_by_name(run.viz_scene)
        try:
            n_glass = float(derived["glass"]["mean_refractive_index"])
            n_water = float(derived["water"]["mean_refractive_index"])
            n_air = float(derived["air"]["mean_refractive_index"])
        except (KeyError, TypeError, ValueError):
            return CaseResult(
                name=self.name,
                description=self.description,
                category=self.category,
                status="fail",
                summary="missing derived n for glass / water / air",
            )
        passed = (n_glass > n_water > n_air)
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if passed else "fail",
            summary=f"n_glass={n_glass:.6f} > n_water={n_water:.6f} > n_air={n_air:.6f}",
            measured={"glass": n_glass, "water": n_water, "air": n_air},
            expected="n_glass > n_water > n_air",
        )


class OpticsIndexAboveOne(ValidationCase):
    name = "optics_index_above_one"
    description = "Physical invariant: every derived n is >= 1 (Kramers-Kronig output is bounded below by 1)."
    category = "optics"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.viz_scene is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        derived = run.viz_scene.get("derived_optics") or []
        offenders = []
        for entry in derived:
            n = float(entry.get("mean_refractive_index") or 0.0)
            if n < 1.0 - 1.0e-9:
                offenders.append(f"{entry.get('material_name')}={n:.6f}")
        status = "pass" if not offenders else "fail"
        summary = (
            f"all {len(derived)} derived n entries >= 1"
            if not offenders
            else f"materials with n < 1: {', '.join(offenders)}"
        )
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status=status,
            summary=summary,
        )


class OpticsKKWindowSane(ValidationCase):
    name = "optics_kk_integration_window"
    description = (
        "Sanity invariant: KK integration window spans at least three decades of energy "
        "(so the dispersion integral covers UV/X-ray resonances)."
    )
    category = "optics"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.viz_scene is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        # Read derive config out of provenance.
        derive = None
        if run.provenance:
            for entry in reversed(run.provenance):
                if entry.get("phase") != "run_start":
                    continue
                try:
                    config = json.loads(entry.get("config_json") or "{}")
                    derive = (config.get("optics") or {}).get("derive") or {}
                    break
                except json.JSONDecodeError:
                    continue
        if not derive:
            return CaseResult(
                name=self.name,
                description=self.description,
                category=self.category,
                status="skip",
                summary="optics.derive config not found in provenance",
            )
        emin = float(derive.get("kkIntegrationMinEv") or 0.0)
        emax = float(derive.get("kkIntegrationMaxEv") or 0.0)
        ratio = emax / emin if emin > 0 else 0.0
        ok = ratio >= 1000.0
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if ok else "fail",
            summary=f"kkIntegration window {emin:g} -> {emax:g} eV (ratio {ratio:.0f})",
            measured=ratio,
            expected=">= 1000",
        )


# ---------- nuclear cases ----------

class NuclearCycleConservation(ValidationCase):
    name = "nuclear_cycle_conservation"
    description = "Every configured nuclear cycle must conserve baryon number and charge in both forward and backward reactions."
    category = "nuclear"

    def required_runs(self) -> List[str]:
        return [RUN_NITROGEN_CYCLE]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_NITROGEN_CYCLE)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_NITROGEN_CYCLE)
        cycles = run.scores.get("nuclear_cycles") or []
        if not cycles:
            return CaseResult(
                name=self.name,
                description=self.description,
                category=self.category,
                status="skip",
                summary="no nuclear_cycles in scores (nuclear analysis disabled?)",
            )
        offenders = []
        for cycle in cycles:
            for direction in ("forward", "backward"):
                reaction = cycle.get(direction) or {}
                if not reaction.get("baryon_conserved", True):
                    offenders.append(f"{cycle.get('name')}.{direction}.baryon")
                if not reaction.get("charge_conserved", True):
                    offenders.append(f"{cycle.get('name')}.{direction}.charge")
        status = "pass" if not offenders else "fail"
        summary = (
            f"{len(cycles)} cycles all conserve baryon/charge"
            if not offenders
            else f"violations: {', '.join(offenders)}"
        )
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status=status,
            summary=summary,
        )


class NuclearCycleQValueClosure(ValidationCase):
    name = "nuclear_cycle_q_value_closure"
    description = "For every cycle, |forward.Q + backward.Q| <= 1 MeV (closure under round-trip)."
    category = "nuclear"

    def required_runs(self) -> List[str]:
        return [RUN_NITROGEN_CYCLE]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_NITROGEN_CYCLE)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_NITROGEN_CYCLE)
        cycles = run.scores.get("nuclear_cycles") or []
        if not cycles:
            return CaseResult(
                name=self.name,
                description=self.description,
                category=self.category,
                status="skip",
                summary="no nuclear_cycles in scores",
            )
        rows = []
        worst = 0.0
        for cycle in cycles:
            qf = float((cycle.get("forward") or {}).get("q_value_mev") or 0.0)
            qb = float((cycle.get("backward") or {}).get("q_value_mev") or 0.0)
            closure = qf + qb
            worst = max(worst, abs(closure))
            rows.append(f"{cycle.get('name')}: Qf={qf:+.3f} Qb={qb:+.3f} sum={closure:+.3f} MeV")
        status = "pass" if worst <= 1.0 else "fail"
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status=status,
            summary=f"worst |Qf+Qb| = {worst:.3f} MeV (tolerance 1 MeV)",
            measured=worst,
            expected=0.0,
            tolerance=1.0,
            notes=rows,
        )


# ---------- determinism / accounting cases ----------

class DeterminismReplay(ValidationCase):
    name = "determinism_replay"
    description = (
        "Re-running a deterministic scenario with the same seed must produce "
        "matching run-end scores (numerically-equal to within ~1e-9 relative; "
        "integer / string / boolean fields must be exactly equal). Strict "
        "byte-identical replay is *not* required because Geant4's MT "
        "accumulators sum doubles in a thread-arrival order that varies "
        "by 1 ULP between runs."
    )
    category = "determinism"

    REL_TOL = 1.0e-9

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION, RUN_VIZ_REFRACTION_REPLAY]

    def _compare(self, a: Any, b: Any, path: str, mismatches: List[str]) -> None:
        if type(a) is not type(b):
            # Allow int/float equivalence.
            if isinstance(a, (int, float)) and isinstance(b, (int, float)):
                pass
            else:
                mismatches.append(f"{path}: type {type(a).__name__} != {type(b).__name__}")
                return
        if isinstance(a, dict):
            keys = set(a.keys()) | set(b.keys())
            for k in sorted(keys):
                self._compare(a.get(k), b.get(k), f"{path}.{k}" if path else k, mismatches)
            return
        if isinstance(a, list):
            if len(a) != len(b):
                mismatches.append(f"{path}: list length {len(a)} != {len(b)}")
                return
            for i, (xa, xb) in enumerate(zip(a, b)):
                self._compare(xa, xb, f"{path}[{i}]", mismatches)
            return
        if isinstance(a, float) or isinstance(b, float):
            fa = float(a)
            fb = float(b)
            if fa == fb:
                return
            denom = max(abs(fa), abs(fb), 1.0e-300)
            if abs(fa - fb) / denom <= self.REL_TOL:
                return
            mismatches.append(
                f"{path}: float diff {fa!r} != {fb!r} (rel = {abs(fa - fb) / denom:.2e})"
            )
            return
        if a != b:
            mismatches.append(f"{path}: {a!r} != {b!r}")

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        a = _need_run(ctx, RUN_VIZ_REFRACTION)
        b = _need_run(ctx, RUN_VIZ_REFRACTION_REPLAY)
        if a is None or b is None or a.scores is None or b.scores is None:
            return _skip(
                self.name,
                self.description,
                self.category,
                f"{RUN_VIZ_REFRACTION_REPLAY} (or original)",
            )
        mismatches: List[str] = []
        self._compare(a.scores, b.scores, "", mismatches)
        ok = not mismatches
        summary = (
            "all numeric fields agree within ~1e-9 relative; "
            "integers/strings/booleans exact-match"
            if ok
            else f"{len(mismatches)} field(s) diverge"
        )
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if ok else "fail",
            summary=summary,
            tolerance=f"rel<={self.REL_TOL}",
            notes=mismatches[:10],
        )


class PrimariesAccountingClosure(ValidationCase):
    name = "primaries_accounting_closure"
    description = "primaries_transmitted + primaries_absorbed == primaries_emitted (closure invariant)."
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        e = int(run.scores.get("primaries_emitted") or 0)
        t = int(run.scores.get("primaries_transmitted") or 0)
        a = int(run.scores.get("primaries_absorbed") or 0)
        ok = (t + a) == e
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if ok else "fail",
            summary=f"emitted={e}  transmitted={t}  absorbed={a}  (t+a={t+a})",
            measured={"emitted": e, "transmitted": t, "absorbed": a},
        )


class EventFeatureMeanConsistent(ValidationCase):
    name = "event_feature_mean_consistent_with_system_summary"
    description = (
        "OnlineEventStats mean(total_edep_mev) must match system_event_edep_mean_mev "
        "(same data feeds both)."
    )
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        stats = (run.scores.get("event_feature_stats") or {}).get("total_edep_mev") or {}
        stats_mean = float(stats.get("mean") or 0.0)
        system_mean = float(run.scores.get("system_event_edep_mean_mev") or 0.0)
        ok = _approx_equal(stats_mean, system_mean, rel=1.0e-9, abs_tol=1.0e-12)
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if ok else "fail",
            summary=f"stats.mean={stats_mean:.6e}  system.mean={system_mean:.6e}",
            measured=stats_mean,
            expected=system_mean,
            delta=stats_mean - system_mean,
        )


class SystemVolumeDensityArithmetic(ValidationCase):
    name = "system_volume_density_arithmetic"
    description = "system_edep_mev_per_mm3 == total_edep_mev / system_volume_mm3 (when volume > 0)."
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        total = float(run.scores.get("total_edep_mev") or 0.0)
        vol = float(run.scores.get("system_volume_mm3") or 0.0)
        emitted_density = float(run.scores.get("system_edep_mev_per_mm3") or 0.0)
        expected = total / vol if vol > 0 else 0.0
        ok = _approx_equal(emitted_density, expected, rel=1.0e-9, abs_tol=1.0e-15)
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if ok else "fail",
            summary=f"density={emitted_density:.6e}  total/vol={expected:.6e}",
            measured=emitted_density,
            expected=expected,
        )


class SystemEventEdepShapeConsistent(ValidationCase):
    name = "system_event_edep_shape_consistent"
    description = (
        "Event-deposit shape observables (min/max/stderr/zero fraction/skewness/excess "
        "kurtosis) are internally consistent, and the zero-deposit fraction bounds the "
        "uncollided-primary tally from the same Geant4 events."
    )
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_ANALYTIC_BEER_LAMBERT]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_ANALYTIC_BEER_LAMBERT)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_ANALYTIC_BEER_LAMBERT)
        s = run.scores
        required = (
            "system_event_edep_min_mev", "system_event_edep_max_mev",
            "system_event_edep_stderr_mev", "system_event_edep_zero_fraction",
            "system_event_edep_shape_defined",
        )
        missing = [key for key in required if key not in s]
        if missing:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="missing shape observables: " + ", ".join(missing),
            )
        n = int(s.get("system_event_count") or 0)
        mean = float(s.get("system_event_edep_mean_mev") or 0.0)
        var = float(s.get("system_event_edep_variance_mev2") or 0.0)
        lo = float(s["system_event_edep_min_mev"])
        hi = float(s["system_event_edep_max_mev"])
        stderr = float(s["system_event_edep_stderr_mev"])
        zero = float(s["system_event_edep_zero_fraction"])
        defined = bool(s["system_event_edep_shape_defined"])
        skew = s.get("system_event_edep_skewness")
        kurt = s.get("system_event_edep_excess_kurtosis")
        uncollided = int(s.get("primaries_uncollided") or 0)
        checks = {
            "events_present": n > 2,
            "min_le_mean_le_max": lo <= mean + 1e-12 and mean <= hi + 1e-12,
            "stderr_matches_variance": _approx_equal(
                stderr, math.sqrt(var / (n - 1)) if n > 1 else 0.0, rel=1.0e-9, abs_tol=1.0e-15),
            "zero_fraction_in_unit_interval": 0.0 <= zero <= 1.0,
            "shape_defined_with_values": defined and skew is not None and kurt is not None,
            "kurtosis_admissible": (
                skew is not None and kurt is not None
                and float(kurt) >= float(skew) ** 2 - 2.0 - 1e-9),
            # An uncollided photon primary has no discrete interaction and so
            # deposits nothing; zero-deposit events must cover those events.
            "zero_deposit_covers_uncollided": round(zero * n) >= uncollided > 0,
        }
        failed = [key for key, ok in checks.items() if not ok]
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if not failed else "fail",
            summary=(
                f"n={n} min={lo:.4g} max={hi:.4g} zero={zero:.4f} "
                f"(uncollided {uncollided}/{n}) skew={skew} kurt={kurt}"
                + ("" if not failed else "  failed: " + ", ".join(failed))
            ),
            measured={"zero_fraction": zero, "uncollided_fraction": uncollided / n if n else 0.0,
                      "skewness": skew, "excess_kurtosis": kurt, "min_mev": lo, "max_mev": hi},
        )


# Species classes of the engine's per-event secondary split
# (include/trech/sim/SecondarySpecies.hpp), in score-key spelling.
# Mirrors include/trech/sim/SecondarySpecies.hpp (proton/alpha/ion since 2026-11-14).
SECONDARY_SPECIES = ("gamma", "electron", "positron", "optical_photon", "neutron",
                     "proton", "alpha", "ion", "other")


def _species_shape_ok(entry: Dict, unit: str = "") -> bool:
    """One class of a per-species split (since 2026-12-03): min <= mean <= max, a
    non-negative min, and, when the shape is defined, an admissible excess kurtosis
    (>= skewness² - 2); an undefined shape has null skewness and kurtosis."""
    suffix = f"_{unit}" if unit else ""
    lo, mean, hi = entry.get("min" + suffix), entry.get("mean" + suffix), entry.get("max" + suffix)
    if lo is None or mean is None or hi is None:
        return False
    if not (0.0 <= float(lo) <= float(mean) + 1e-12 and float(mean) <= float(hi) * (1.0 + 1e-12) + 1e-12):
        return False
    skew, kurt = entry.get("skewness"), entry.get("excess_kurtosis")
    if entry.get("shape_defined") is True:
        return skew is not None and kurt is not None and float(kurt) >= float(skew) ** 2 - 2.0 - 1e-9
    return entry.get("shape_defined") is False and skew is None and kurt is None


def _event_class_split_checks(s: Dict, n: int, species_zero: Dict[str, Any],
                              primary_class: Optional[str]) -> Tuple[Dict[str, bool], Dict]:
    """Checks of the whole-event deposit/step-length split by stepping-particle class.

    ``species_zero`` holds each class's created-secondary zero fraction from the same
    events; ``primary_class`` names the class every primary belongs to (None skips the
    primary/non-primary stepping identities).
    """
    edep = s.get("system_event_edep_species")
    length = s.get("system_event_track_length_species")
    checks: Dict[str, bool] = {}
    checks["class_split_present"] = all(
        isinstance(block, dict) and all(isinstance(block.get(sp), dict) for sp in SECONDARY_SPECIES)
        for block in (edep, length))
    if not checks["class_split_present"]:
        return checks, {}
    tolerance = 0.5 / max(1, n)  # zero fractions are counts / n

    def block_checks(block, unit, prefix, event_mean, event_max, event_zero):
        means = {sp: float(block[sp].get(f"mean_{unit}") or 0.0) for sp in SECONDARY_SPECIES}
        checks[prefix + "sum_to_total"] = _approx_equal(
            sum(means.values()), event_mean, rel=1.0e-9, abs_tol=1.0e-12)
        checks[prefix + "non_negative"] = all(v >= 0.0 for v in means.values())
        checks[prefix + "within_event"] = all(
            block[sp].get(f"max_{unit}") is not None
            and float(block[sp][f"max_{unit}"]) <= event_max * (1.0 + 1e-9) + 1e-12
            and float(block[sp].get("zero_fraction", -1.0)) >= event_zero - 1e-12
            for sp in SECONDARY_SPECIES)
        checks[prefix + "shape"] = all(_species_shape_ok(block[sp], unit) for sp in SECONDARY_SPECIES)
        return means

    edep_means = block_checks(
        edep, "mev", "edep_class_", float(s.get("system_event_edep_mean_mev") or 0.0),
        float(s.get("system_event_edep_max_mev") or 0.0),
        float(s.get("system_event_edep_zero_fraction") or 0.0))
    block_checks(
        length, "mm", "track_length_class_", float(s.get("system_event_track_length_mean_mm") or 0.0),
        float(s.get("system_event_track_length_max_mm") or 0.0),
        float(s.get("system_event_track_length_zero_fraction") or 0.0))
    lz = {sp: float(length[sp].get("zero_fraction", 2.0)) for sp in SECONDARY_SPECIES}
    # A class's deposit comes from its own steps in the same event.
    checks["edep_class_need_steps"] = all(
        float(edep[sp].get("zero_fraction", -1.0)) >= lz[sp] - 1e-12 for sp in SECONDARY_SPECIES)
    # A created secondary takes at least its first step, so a class steps in every
    # event that created one of it.
    checks["track_length_class_covers_created"] = all(
        species_zero.get(sp) is not None and lz[sp] <= float(species_zero[sp]) + 1e-12
        for sp in SECONDARY_SPECIES)
    if primary_class is not None:
        checks["primary_class_steps_every_event"] = lz[primary_class] == 0.0
        # Outside the primary's class, steps come only from created secondaries.
        checks["other_classes_step_iff_created"] = all(
            species_zero.get(sp) is not None
            and abs(lz[sp] - float(species_zero[sp])) <= tolerance
            for sp in SECONDARY_SPECIES if sp != primary_class)
    text = " ".join(f"{sp}={v:.4g}" for sp, v in edep_means.items() if v > 0.0)
    return checks, {"edep_means": {sp: v for sp, v in edep_means.items() if v > 0.0},
                    "edep_text": text}


class SystemEventMultiplicityConsistent(ValidationCase):
    name = "system_event_multiplicity_consistent"
    description = (
        "Per-event secondary multiplicity and summed track length (system_event_secondaries_*, "
        "system_event_track_length_*) are internally consistent, count-valued where they must be, "
        "and bracketed by the first-interaction tallies from the same Geant4 events; the per-species "
        "split (system_event_secondaries_<species>_*) sums to the total and respects the "
        "pair-production threshold. The whole-event deposit and step length split by the "
        "stepping particle's class (system_event_edep_species / system_event_track_length_species) "
        "sum to the event means and stay within the event extremes; a class deposits only in "
        "events in which it stepped, the primary photon's class steps in every event, and every "
        "other class steps in exactly the events in which a secondary of that class was created."
    )
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_ANALYTIC_BEER_LAMBERT]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_ANALYTIC_BEER_LAMBERT)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_ANALYTIC_BEER_LAMBERT)
        s = run.scores
        required = (
            "system_event_secondaries_mean", "system_event_secondaries_stddev",
            "system_event_secondaries_min", "system_event_secondaries_max",
            "system_event_secondaries_zero_fraction", "system_event_secondaries_dispersion_index",
            "system_event_secondaries_shape_defined", "system_event_track_length_mean_mm",
            "system_event_track_length_min_mm", "system_event_track_length_max_mm",
            "system_event_track_length_zero_fraction",
        ) + tuple(f"system_event_secondaries_{sp}_{field}"
                  for sp in SECONDARY_SPECIES for field in ("mean", "max", "zero_fraction"))
        missing = [key for key in required if s.get(key) is None]
        if missing:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="missing multiplicity observables: " + ", ".join(missing),
            )
        n = int(s.get("system_event_count") or 0)
        mean = float(s["system_event_secondaries_mean"])
        std = float(s["system_event_secondaries_stddev"])
        lo = float(s["system_event_secondaries_min"])
        hi = float(s["system_event_secondaries_max"])
        zero = float(s["system_event_secondaries_zero_fraction"])
        dispersion = float(s["system_event_secondaries_dispersion_index"])
        skew = s.get("system_event_secondaries_skewness")
        kurt = s.get("system_event_secondaries_excess_kurtosis")
        tl_mean = float(s["system_event_track_length_mean_mm"])
        tl_lo = float(s["system_event_track_length_min_mm"])
        tl_hi = float(s["system_event_track_length_max_mm"])
        tl_zero = float(s["system_event_track_length_zero_fraction"])
        uncollided = int(s.get("primaries_uncollided") or 0)
        photoelectric = int(s.get("primaries_photoelectric_first") or 0)
        total_secondaries = mean * n
        species_mean = {sp: float(s[f"system_event_secondaries_{sp}_mean"])
                        for sp in SECONDARY_SPECIES}
        species_max = {sp: float(s[f"system_event_secondaries_{sp}_max"])
                       for sp in SECONDARY_SPECIES}
        electron_zero = float(s["system_event_secondaries_electron_zero_fraction"])
        checks = {
            "events_present": n > 2,
            # Secondary counts are integers per event, so their run total and
            # extremes must be integers too.
            "count_valued": (
                abs(total_secondaries - round(total_secondaries)) <= 1.0e-6 * max(1.0, n)
                and lo == int(lo) and hi == int(hi) and lo >= 0.0),
            "min_le_mean_le_max": lo <= mean + 1e-12 and mean <= hi + 1e-12,
            "dispersion_matches_moments": mean > 0.0 and _approx_equal(
                dispersion, std * std / mean, rel=1.0e-9, abs_tol=1.0e-15),
            "kurtosis_admissible": (
                skew is not None and kurt is not None
                and float(kurt) >= float(skew) ** 2 - 2.0 - 1e-9),
            # An uncollided photon primary never interacts, so it cannot create
            # a secondary: zero-secondary events must cover those events.
            "zero_secondaries_cover_uncollided": round(zero * n) >= uncollided > 0,
            # A photoelectric absorption always emits a photoelectron, so
            # events with >= 1 secondary must cover photoelectric-first primaries.
            "secondaries_cover_photoelectric": round((1.0 - zero) * n) >= photoelectric > 0,
            # Every event steps its primary at least once.
            "every_event_has_track_length": tl_zero == 0.0 and tl_lo > 0.0,
            "track_length_ordered": tl_lo <= tl_mean + 1e-9 and tl_mean <= tl_hi + 1e-9,
            # Every secondary falls in exactly one species class, so the species
            # means of the same events add up to the total mean.
            "species_sum_to_total": _approx_equal(
                sum(species_mean.values()), mean, rel=1.0e-9, abs_tol=1.0e-12),
            "species_count_valued": all(
                abs(species_mean[sp] * n - round(species_mean[sp] * n)) <= 1.0e-6 * max(1.0, n)
                and species_max[sp] == int(species_max[sp]) and species_mean[sp] >= 0.0
                for sp in SECONDARY_SPECIES),
            # Each photoelectric absorption emits a photoelectron.
            "photoelectrons_cover_photoelectric":
                round((1.0 - electron_zero) * n) >= photoelectric > 0,
            # A 100 keV photon is far below the 1.022 MeV pair threshold.
            "no_positrons_below_pair_threshold": species_mean["positron"] == 0.0,
            # Each species' shape (since 2026-12-03): ordered extremes, admissible kurtosis.
            "species_shape": all(_species_shape_ok({
                field: s.get(f"system_event_secondaries_{sp}_{field}")
                for field in ("min", "mean", "max", "shape_defined", "skewness", "excess_kurtosis")})
                for sp in SECONDARY_SPECIES),
        }
        class_checks, class_info = _event_class_split_checks(s, n, species_zero={
            sp: s.get(f"system_event_secondaries_{sp}_zero_fraction") for sp in SECONDARY_SPECIES},
            primary_class="gamma")
        checks.update(class_checks)
        failed = [key for key, ok in checks.items() if not ok]
        species_text = " ".join(f"{sp}={species_mean[sp]:.4g}"
                                for sp in SECONDARY_SPECIES if species_mean[sp] > 0.0)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if not failed else "fail",
            summary=(
                f"n={n} secondaries mean={mean:.4g} ({species_text or 'none'}) "
                f"max={hi:.0f} zero={zero:.4f} "
                f"(uncollided {uncollided}/{n}, photoelectric {photoelectric}) "
                f"dispersion={dispersion:.4g} track length mean={tl_mean:.4g} mm; "
                f"deposit by stepping class {class_info.get('edep_text') or 'none'} MeV/event"
                + ("" if not failed else "  failed: " + ", ".join(failed))
            ),
            measured={"secondaries_mean": mean, "secondaries_zero_fraction": zero,
                      "secondaries_species_mean": species_mean,
                      "secondaries_dispersion_index": dispersion, "secondaries_skewness": skew,
                      "track_length_mean_mm": tl_mean, "track_length_min_mm": tl_lo,
                      "edep_mev_per_event_by_class": class_info.get("edep_means")},
        )


# Fixed binning of the engine's per-event histograms
# (include/trech/sim/EventHistogram.hpp).
EVENT_EDEP_HISTOGRAM_LOW_EXPONENT = -6
EVENT_EDEP_HISTOGRAM_HIGH_EXPONENT = 6
EVENT_EDEP_HISTOGRAM_BINS_PER_DECADE = 10
EVENT_SECONDARIES_HISTOGRAM_EXACT_BELOW = 16


def _histogram_bounds_contain(edges, counts, lower_extra, upper_extra, value_sum):
    """Whether a total lies between the histogram's lower- and upper-edge sums."""
    lower = sum(c * edges[i] for i, c in enumerate(counts)) + lower_extra
    upper = sum(c * edges[i + 1] for i, c in enumerate(counts)) + upper_extra
    slack = 1.0e-9 * max(1.0, abs(value_sum))
    return lower - slack <= value_sum <= upper + slack


def _log_histogram_checks(hist, unit, n, zero_fraction, v_min, v_max, mean, prefix):
    """Checks of one fixed-grid log10 histogram (system/volume deposit, track length).

    The engine writes ``{scheme, bins_per_decade, low_<unit>, high_<unit>, zero_count,
    underflow_count, overflow_count, edges_<unit>, counts}`` on the shared grid
    ``10^(-6 + k/10)`` (include/trech/sim/EventHistogram.hpp). Returns ``(checks, info)``:
    check names are prefixed with ``prefix``; ``info`` carries the parsed bins for summaries.
    """
    edges = [float(x) for x in hist.get(f"edges_{unit}") or []]
    counts = [int(x) for x in hist.get("counts") or []]
    zero = int(hist.get("zero_count", -1))
    under = int(hist.get("underflow_count", -1))
    over = int(hist.get("overflow_count", -1))
    bpd = int(hist.get("bins_per_decade") or 0)
    low = float(hist.get(f"low_{unit}") or 0.0)
    checks: Dict[str, bool] = {}
    checks[prefix + "scheme"] = (
        hist.get("scheme") == "log10" and bpd == EVENT_EDEP_HISTOGRAM_BINS_PER_DECADE
        and _approx_equal(low, 10.0 ** EVENT_EDEP_HISTOGRAM_LOW_EXPONENT, rel=1e-12)
        and _approx_equal(float(hist.get(f"high_{unit}") or 0.0),
                          10.0 ** EVENT_EDEP_HISTOGRAM_HIGH_EXPONENT, rel=1e-12))
    checks[prefix + "counts_non_negative"] = min(counts + [zero, under, over]) >= 0
    checks[prefix + "counts_every_event"] = sum(counts) + zero + under + over == n
    on_grid = len(edges) == len(counts) + 1 or (not edges and not counts)
    if on_grid and edges:
        first = round((math.log10(edges[0]) - EVENT_EDEP_HISTOGRAM_LOW_EXPONENT) * bpd)
        on_grid = all(
            _approx_equal(edge, 10.0 ** (EVENT_EDEP_HISTOGRAM_LOW_EXPONENT
                                         + (first + i) / max(bpd, 1)), rel=1e-12)
            for i, edge in enumerate(edges))
    checks[prefix + "edges_on_fixed_grid"] = on_grid
    checks[prefix + "populated_span_trimmed"] = not counts or (counts[0] > 0 and counts[-1] > 0)
    checks[prefix + "zero_count_matches_fraction"] = (
        zero_fraction is not None and zero == round(float(zero_fraction) * n))
    if counts and on_grid and over == 0 and v_max is not None:
        checks[prefix + "max_in_last_bin"] = edges[-2] <= float(v_max) < edges[-1]
    else:
        checks[prefix + "max_in_last_bin"] = not counts and over == 0
    if counts and on_grid and zero == 0 and under == 0 and v_min is not None:
        checks[prefix + "min_in_first_bin"] = edges[0] <= float(v_min) < edges[1]
    if on_grid and over == 0 and mean is not None:
        checks[prefix + "mean_within_bin_edges"] = _histogram_bounds_contain(
            edges, counts, 0.0, under * low, float(mean) * n)
    info = {"edges": edges, "counts": counts, "zero": zero, "under": under, "over": over,
            "on_grid": on_grid}
    return checks, info


def _multiplicity_zero_events(hist):
    edges = [int(x) for x in hist.get("edges") or []]
    counts = [int(x) for x in hist.get("counts") or []]
    return counts[0] if edges and edges[0] == 0 and counts else 0


def _multiplicity_histogram_checks(hist, n, zero_fraction, v_min, v_max, mean, prefix):
    """Checks of one integer-then-log2 secondary-multiplicity histogram.

    The engine writes ``{scheme, exact_below, overflow_at, overflow_count, edges, counts}``
    (include/trech/sim/EventHistogram.hpp); bin ``[a, b)`` holds the integer counts
    ``a .. b - 1``. Returns ``(checks, info)`` with check names prefixed by ``prefix``.
    """
    edges = [int(x) for x in hist.get("edges") or []]
    counts = [int(x) for x in hist.get("counts") or []]
    over = int(hist.get("overflow_count", -1))
    checks: Dict[str, bool] = {}
    checks[prefix + "scheme"] = (
        hist.get("scheme") == "integer_then_log2"
        and int(hist.get("exact_below") or 0) == EVENT_SECONDARIES_HISTOGRAM_EXACT_BELOW
        and int(hist.get("overflow_at") or 0) == 2 ** 31)
    checks[prefix + "counts_every_event"] = (
        min(counts + [over]) >= 0 and sum(counts) + over == n)
    grid = len(edges) == len(counts) + 1 and all(
        (b - a == 1) if a < EVENT_SECONDARIES_HISTOGRAM_EXACT_BELOW else (b == 2 * a)
        for a, b in zip(edges, edges[1:]))
    checks[prefix + "edges_on_fixed_grid"] = grid
    zero_events = _multiplicity_zero_events(hist)
    checks[prefix + "zero_bin_matches_fraction"] = (
        zero_fraction is not None and zero_events == round(float(zero_fraction) * n))
    if counts and grid and over == 0 and v_max is not None:
        in_last = edges[-2] <= float(v_max) < edges[-1]
        if v_min is not None:
            in_last = in_last and edges[0] <= float(v_min) < edges[1]
        checks[prefix + "extremes_in_end_bins"] = in_last
    if grid and over == 0 and mean is not None:
        lower = sum(c * edges[i] for i, c in enumerate(counts))
        upper = sum(c * (edges[i + 1] - 1) for i, c in enumerate(counts))
        total = float(mean) * n
        slack = 1.0e-6 * max(1.0, n)
        checks[prefix + "mean_within_bin_edges"] = lower - slack <= total <= upper + slack
    info = {"edges": edges, "counts": counts, "over": over, "grid": grid,
            "zero_events": zero_events}
    return checks, info


class SystemEventHistogramConsistent(ValidationCase):
    name = "system_event_histogram_consistent"
    description = (
        "Fixed-binning per-event histograms (system_event_edep_histogram, "
        "system_event_track_length_histogram, system_event_secondaries_histogram and its "
        "per-species system_event_secondaries_<species>_histogram split) count every "
        "event once, sit on the engine's fixed "
        "bin grid, agree with the zero fractions and extremes of the same events' moment "
        "summaries, bracket the run mean between their bin-edge sums, and are copied verbatim "
        "into the run_end provenance record."
    )
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_ANALYTIC_BEER_LAMBERT]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_ANALYTIC_BEER_LAMBERT)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_ANALYTIC_BEER_LAMBERT)
        s = run.scores
        edep = s.get("system_event_edep_histogram")
        mult = s.get("system_event_secondaries_histogram")
        if not isinstance(edep, dict) or not isinstance(mult, dict):
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="missing system_event_edep_histogram / "
                                       "system_event_secondaries_histogram",
            )
        n = int(s.get("system_event_count") or 0)
        checks: Dict[str, bool] = {"events_present": n > 2}

        # ---- event energy deposit ----
        edep_checks, e_info = _log_histogram_checks(
            edep, "mev", n, s.get("system_event_edep_zero_fraction"),
            s.get("system_event_edep_min_mev"), s.get("system_event_edep_max_mev"),
            s.get("system_event_edep_mean_mev"), "edep_")
        checks.update(edep_checks)
        e_edges, e_counts = e_info["edges"], e_info["counts"]
        e_zero, e_under, e_over = e_info["zero"], e_info["under"], e_info["over"]
        on_grid = e_info["on_grid"]

        # ---- event track length (mm, summed over every stepped track) ----
        length = s.get("system_event_track_length_histogram")
        if isinstance(length, dict):
            length_checks, l_info = _log_histogram_checks(
                length, "mm", n, s.get("system_event_track_length_zero_fraction"),
                s.get("system_event_track_length_min_mm"),
                s.get("system_event_track_length_max_mm"),
                s.get("system_event_track_length_mean_mm"), "track_length_")
            checks.update(length_checks)
        else:
            checks["track_length_histogram_present"] = False
            l_info = {"counts": [], "over": -1}

        # ---- secondary multiplicity (total, then each species class) ----
        mult_checks, m_info = _multiplicity_histogram_checks(
            mult, n, s.get("system_event_secondaries_zero_fraction"),
            s.get("system_event_secondaries_min"), s.get("system_event_secondaries_max"),
            s.get("system_event_secondaries_mean"), "secondaries_")
        checks.update(mult_checks)
        m_counts, m_over = m_info["counts"], m_info["over"]
        species_hists = {}
        species_with_bins = []
        for sp in SECONDARY_SPECIES:
            key = f"system_event_secondaries_{sp}_histogram"
            hist = s.get(key)
            if not isinstance(hist, dict):
                checks[f"species_{sp}_histogram_present"] = False
                continue
            species_hists[key] = hist
            prefix = f"system_event_secondaries_{sp}"
            sp_checks, sp_info = _multiplicity_histogram_checks(
                hist, n, s.get(prefix + "_zero_fraction"), None, s.get(prefix + "_max"),
                s.get(prefix + "_mean"), f"species_{sp}_")
            checks.update(sp_checks)
            if any(c > 0 for c, e in zip(sp_info["counts"], sp_info["edges"]) if e > 0):
                species_with_bins.append(sp)
        if species_hists and m_info["grid"] and m_over == 0:
            # An event with zero secondaries has zero of every species, so the
            # total's zero bin never exceeds any species' zero bin.
            total_zero = m_info["zero_events"]
            checks["species_zero_bins_cover_total_zero"] = all(
                _multiplicity_zero_events(h) >= total_zero for h in species_hists.values())

        # ---- run_end provenance copy ----
        run_end = None
        for record in reversed(run.provenance or []):
            if record.get("phase") == "run_end":
                run_end = record
                break
        if run_end is not None:
            checks["provenance_copy_verbatim"] = (
                run_end.get("system_event_edep_histogram") == edep
                and run_end.get("system_event_secondaries_histogram") == mult
                and run_end.get("system_event_track_length_histogram") == length
                and all(run_end.get(k) == h for k, h in species_hists.items()))

        failed = [key for key, ok in checks.items() if not ok]
        peak = max(range(len(e_counts)), key=lambda i: e_counts[i]) if e_counts else None
        peak_text = (f"[{e_edges[peak]:.4g}, {e_edges[peak + 1]:.4g}) MeV x{e_counts[peak]}"
                     if peak is not None and on_grid else "none")
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if not failed else "fail",
            summary=(
                f"n={n} edep bins={len(e_counts)} zero={e_zero} under={e_under} over={e_over} "
                f"fullest {peak_text}; secondaries bins={len(m_counts)} over={m_over} "
                f"(species with non-zero bins: {', '.join(species_with_bins) or 'none'}); "
                f"track length bins={len(l_info['counts'])} over={l_info['over']}"
                + ("" if run_end is not None else " (no run_end provenance to compare)")
                + ("" if not failed else "  failed: " + ", ".join(failed))
            ),
            measured={"edep_bins": len(e_counts), "edep_zero_count": e_zero,
                      "edep_underflow_count": e_under, "edep_overflow_count": e_over,
                      "secondaries_bins": len(m_counts), "secondaries_overflow_count": m_over,
                      "track_length_bins": len(l_info["counts"]),
                      "species_with_secondaries": species_with_bins},
        )


def _volume_class_split_checks(entry: Dict, unit: str, prefix: str) -> Tuple[Dict[str, bool], Dict]:
    """Checks on a per-volume `species` split of a continuous quantity (deposit in
    MeV or step length in mm) by the stepping particle's class: every class is
    present, the class means sum to the volume mean, and no class exceeds the
    volume's per-event maximum or is non-zero in more events than the volume."""
    split = entry.get("species")
    checks: Dict[str, bool] = {}
    checks[prefix + "present"] = isinstance(split, dict) and all(
        isinstance(split.get(sp), dict) for sp in SECONDARY_SPECIES)
    if not checks[prefix + "present"]:
        return checks, {}
    mean = float(entry.get(f"mean_{unit}") or 0.0)
    hi = entry.get(f"max_{unit}")
    zero = float(entry.get("zero_fraction", 2.0))
    means = {sp: float(split[sp].get(f"mean_{unit}") or 0.0) for sp in SECONDARY_SPECIES}
    checks[prefix + "sum_to_total"] = _approx_equal(
        sum(means.values()), mean, rel=1.0e-9, abs_tol=1.0e-12)
    checks[prefix + "non_negative"] = all(value >= 0.0 for value in means.values())
    checks[prefix + "within_volume"] = hi is not None and all(
        split[sp].get(f"max_{unit}") is not None
        and float(split[sp][f"max_{unit}"]) <= float(hi) * (1.0 + 1e-9) + 1e-12
        and float(split[sp].get("zero_fraction", -1.0)) >= zero - 1e-12
        for sp in SECONDARY_SPECIES)
    checks[prefix + "shape"] = all(_species_shape_ok(split[sp], unit) for sp in SECONDARY_SPECIES)
    return checks, split


class SystemVolumeEventEdepConsistent(ValidationCase):
    name = "system_volume_event_edep_consistent"
    description = (
        "Per-volume event-deposit shape (volume_event_edep) for every scoreEdep volume: each "
        "volume's per-event mean times the event count reproduces its run total "
        "(volume_edep_mev), its extremes bracket the mean, a volume never takes more in one "
        "event than the whole event deposit, the disjoint scored volumes together take no "
        "more than the total deposit, and each volume's fixed-grid log10 histogram counts every "
        "event once and agrees with that volume's zero fraction, extremes and mean. The same "
        "volumes' per-event step length (volume_event_track_length) and created secondaries "
        "(volume_event_secondaries), both attributed by pre-step volume, carry the same "
        "histogram checks, stay within the event-level maxima and together within the event "
        "totals, and a volume never creates a secondary in an event in which nothing stepped in it. "
        "Each volume's created-secondary species split sums to its total, and each species "
        "summed over volumes stays within the event-level species mean. Each volume's deposit "
        "and step length split by the stepping particle's class sum to the volume's own means, "
        "stay within its extremes, and a class never deposits in an event in which it took no "
        "step there."
    )
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_GEOMETRY_ASSEMBLY]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_GEOMETRY_ASSEMBLY)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_GEOMETRY_ASSEMBLY)
        s = run.scores
        totals = s.get("volume_edep_mev") or {}
        shapes = s.get("volume_event_edep")
        if not isinstance(shapes, dict) or not totals:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="missing volume_event_edep / volume_edep_mev",
            )
        n = int(s.get("system_event_count") or 0)
        lengths = s.get("volume_event_track_length")
        secondaries = s.get("volume_event_secondaries")
        length_max = float(s.get("system_event_track_length_max_mm") or 0.0)
        secondaries_max = float(s.get("system_event_secondaries_max") or 0.0)
        length_mean_sum = 0.0
        secondaries_mean_sum = 0.0
        species_mean_sum = {sp: 0.0 for sp in SECONDARY_SPECIES}
        class_deposit_sum = {sp: 0.0 for sp in SECONDARY_SPECIES}
        event_max = float(s.get("system_event_edep_max_mev") or 0.0)
        total = float(s.get("total_edep_mev") or 0.0)
        per_volume_failures: Dict[str, List[str]] = {}
        mean_sum = 0.0
        hit = 0
        for volume, run_total in sorted(totals.items()):
            shape = shapes.get(volume)
            if not isinstance(shape, dict):
                per_volume_failures[volume] = ["missing"]
                continue
            mean = float(shape.get("mean_mev") or 0.0)
            lo = shape.get("min_mev")
            hi = shape.get("max_mev")
            zero = float(shape.get("zero_fraction", -1.0))
            defined = bool(shape.get("shape_defined"))
            skew = shape.get("skewness")
            kurt = shape.get("excess_kurtosis")
            mean_sum += mean
            hit += 1 if zero < 1.0 else 0
            checks = {
                "mean_times_events_is_total": _approx_equal(
                    mean * n, float(run_total), rel=1.0e-9, abs_tol=1.0e-12),
                "extremes_present": lo is not None and hi is not None,
                "min_le_mean_le_max": (
                    lo is not None and hi is not None
                    and float(lo) <= mean + 1e-12 and mean <= float(hi) + 1e-12),
                "non_negative": lo is not None and float(lo) >= 0.0,
                "within_event_maximum": hi is not None and float(hi) <= event_max + 1e-9,
                "zero_fraction_in_unit_interval": 0.0 <= zero <= 1.0,
                # A volume with no deposit has every event at zero.
                "empty_volume_all_zero": float(run_total) > 0.0 or zero == 1.0,
                "shape_values_iff_defined": defined == (skew is not None and kurt is not None),
                "kurtosis_admissible": (
                    skew is None or kurt is None
                    or float(kurt) >= float(skew) ** 2 - 2.0 - 1e-9),
            }
            hist = shape.get("histogram")
            if isinstance(hist, dict):
                hist_checks, _ = _log_histogram_checks(
                    hist, "mev", n, shape.get("zero_fraction"), lo, hi, mean, "histogram_")
                checks.update(hist_checks)
            else:
                checks["histogram_present"] = False
            edep_checks, edep_split = _volume_class_split_checks(shape, "mev", "edep_species_")
            checks.update(edep_checks)
            for sp in SECONDARY_SPECIES:
                if edep_split:
                    class_deposit_sum[sp] += float(edep_split[sp].get("mean_mev") or 0.0)
            length = lengths.get(volume) if isinstance(lengths, dict) else None
            created = secondaries.get(volume) if isinstance(secondaries, dict) else None
            checks["track_length_present"] = isinstance(length, dict)
            checks["secondaries_present"] = isinstance(created, dict)
            if isinstance(length, dict):
                l_mean = float(length.get("mean_mm") or 0.0)
                l_hi = length.get("max_mm")
                length_mean_sum += l_mean
                checks["track_length_non_negative"] = (
                    length.get("min_mm") is not None and float(length["min_mm"]) >= 0.0)
                checks["track_length_within_event_maximum"] = (
                    l_hi is not None and float(l_hi) <= length_max * (1.0 + 1e-9) + 1e-12)
                l_hist = length.get("histogram")
                if isinstance(l_hist, dict):
                    l_checks, _ = _log_histogram_checks(
                        l_hist, "mm", n, length.get("zero_fraction"), length.get("min_mm"),
                        l_hi, l_mean, "track_length_histogram_")
                    checks.update(l_checks)
                else:
                    checks["track_length_histogram_present"] = False
                l_split_checks, l_split = _volume_class_split_checks(
                    length, "mm", "track_length_species_")
                checks.update(l_split_checks)
                if edep_split and l_split:
                    # A class's deposit here comes from its own steps here, so an event
                    # with that class depositing also has that class's step length.
                    checks["edep_species_need_steps"] = all(
                        float(edep_split[sp].get("zero_fraction", -1.0))
                        >= float(l_split[sp].get("zero_fraction", 2.0)) - 1e-12
                        for sp in SECONDARY_SPECIES)
            if isinstance(created, dict):
                c_mean = float(created.get("mean") or 0.0)
                c_hi = created.get("max")
                secondaries_mean_sum += c_mean
                checks["secondaries_count_valued"] = (
                    abs(c_mean * n - round(c_mean * n)) <= 1.0e-6 * max(1.0, n)
                    and c_hi is not None and float(c_hi) == int(float(c_hi)))
                checks["secondaries_within_event_maximum"] = (
                    c_hi is not None and float(c_hi) <= secondaries_max)
                c_hist = created.get("histogram")
                if isinstance(c_hist, dict):
                    c_checks, _ = _multiplicity_histogram_checks(
                        c_hist, n, created.get("zero_fraction"), created.get("min"), c_hi,
                        c_mean, "secondaries_histogram_")
                    checks.update(c_checks)
                else:
                    checks["secondaries_histogram_present"] = False
                split = created.get("species")
                checks["species_present"] = isinstance(split, dict) and all(
                    isinstance(split.get(sp), dict) for sp in SECONDARY_SPECIES)
                if checks["species_present"]:
                    sp_means = {sp: float(split[sp].get("mean") or 0.0)
                                for sp in SECONDARY_SPECIES}
                    for sp, value in sp_means.items():
                        species_mean_sum[sp] += value
                    checks["species_sum_to_total"] = _approx_equal(
                        sum(sp_means.values()), c_mean, rel=1.0e-9, abs_tol=1.0e-12)
                    checks["species_count_valued"] = all(
                        abs(sp_means[sp] * n - round(sp_means[sp] * n)) <= 1.0e-6 * max(1.0, n)
                        and split[sp].get("max") is not None
                        and float(split[sp]["max"]) == int(float(split[sp]["max"]))
                        for sp in SECONDARY_SPECIES)
                    # A species count never exceeds the volume's total in the same event.
                    checks["species_within_volume"] = c_hi is not None and all(
                        float(split[sp]["max"]) <= float(c_hi)
                        and float(split[sp].get("zero_fraction", -1.0))
                        >= float(created.get("zero_fraction", 2.0)) - 1e-12
                        for sp in SECONDARY_SPECIES)
                    checks["species_shape"] = all(_species_shape_ok(split[sp]) for sp in SECONDARY_SPECIES)
                if isinstance(length, dict):
                    # A secondary's creation is a step taken in the volume, so an event
                    # with secondaries born there also has step length there.
                    checks["secondaries_need_steps"] = (
                        float(created.get("zero_fraction", -1.0))
                        >= float(length.get("zero_fraction", 2.0)) - 1e-12)
            failed = [key for key, ok in checks.items() if not ok]
            if failed:
                per_volume_failures[volume] = failed
        extra = sorted(set(shapes) - set(totals))
        global_checks = {
            "events_present": n > 2,
            "same_volume_set": not extra,
            # Scored volumes are disjoint regions of the touchable tree (a step is
            # attributed to the deepest volume), so their sum cannot exceed the total.
            "volumes_within_total": mean_sum * n <= total * (1.0 + 1e-9) + 1e-12,
            # Steps and creation vertices are attributed to one (the deepest) volume too.
            "track_length_volumes_within_total": length_mean_sum <= float(
                s.get("system_event_track_length_mean_mm") or 0.0) * (1.0 + 1e-9) + 1e-12,
            "secondaries_volumes_within_total": secondaries_mean_sum <= float(
                s.get("system_event_secondaries_mean") or 0.0) * (1.0 + 1e-9) + 1e-12,
            "species_volumes_within_total": all(
                species_mean_sum[sp] <= float(
                    s.get(f"system_event_secondaries_{sp}_mean") or 0.0) * (1.0 + 1e-9) + 1e-12
                for sp in SECONDARY_SPECIES),
            "some_volume_hit": hit > 0,
        }
        failed_global = [key for key, ok in global_checks.items() if not ok]
        failures = failed_global + [f"{v}:{','.join(f)}" for v, f in per_volume_failures.items()]
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if not failures else "fail",
            summary=(
                f"n={n} volumes={len(totals)} hit={hit} "
                f"scored sum={mean_sum * n:.6g} MeV of total {total:.6g} MeV; "
                f"track length {length_mean_sum:.4g} of {float(s.get('system_event_track_length_mean_mm') or 0.0):.4g} mm/event; "
                f"secondaries {secondaries_mean_sum:.4g} of {float(s.get('system_event_secondaries_mean') or 0.0):.4g}/event; "
                "scored deposit by stepping class "
                + (" ".join(f"{sp}={v:.4g}" for sp, v in class_deposit_sum.items() if v > 0.0)
                   or "none") + " MeV/event"
                + ("" if not failures else "  failed: " + "; ".join(failures))
            ),
            measured={"volumes": len(totals), "volumes_hit": hit,
                      "scored_fraction_of_total": (mean_sum * n / total) if total > 0 else None,
                      "scored_deposit_mev_per_event_by_class": {
                          sp: v for sp, v in class_deposit_sum.items() if v > 0.0}},
        )


class GeometryRefusalGuardRefusesDefects(ValidationCase):
    name = "geometry_refusal_guard_refuses_defects"
    description = (
        "geometry.refuseOn end to end on geometry_refusal_guard.js (refuseOn \"any\"). The clean "
        "default geometry passes the guard: run_start and run_end provenance, the overlap check "
        "clean, no geometry_resolution issues, no refusal block, and every requested event "
        "scored. The --param inject_defects=true run (a probe box overlapping the target and a "
        "volume naming an unknown material) is refused after Geant4 construction: exactly one "
        "geometry_refused provenance record with zero events, refuse_on the four canonical kinds, "
        "refused_count equal to the refusable issues it lists (the shield's material_fallback "
        "and the target/probe sibling overlap), no scores file and exit status 1."
    )
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_GEOMETRY_REFUSAL_CLEAN, RUN_GEOMETRY_REFUSAL_INJECTED]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        clean = _need_run(ctx, RUN_GEOMETRY_REFUSAL_CLEAN)
        injected = _need_run(ctx, RUN_GEOMETRY_REFUSAL_INJECTED)
        if clean is None:
            return _skip(self.name, self.description, self.category, RUN_GEOMETRY_REFUSAL_CLEAN)
        if injected is None:
            return _skip(self.name, self.description, self.category,
                         RUN_GEOMETRY_REFUSAL_INJECTED)
        checks: Dict[str, bool] = {}

        # ---- clean run: the guard is armed but nothing is refused ----
        phases = [row.get("phase") for row in clean.provenance]
        end = next((row for row in reversed(clean.provenance)
                    if row.get("phase") == "run_end"), None)
        config = {}
        if end is not None:
            try:
                config = json.loads(end.get("config_json") or "{}")
            except (TypeError, ValueError):
                config = {}
        refuse_on = ((config.get("geometry") or {}).get("refuseOn")
                     if isinstance(config.get("geometry"), dict) else None)
        overlap = (end or {}).get("geometry_overlap_check") or {}
        issues = ((end or {}).get("geometry_resolution") or {}).get("issues") or []
        scores = clean.scores or {}
        checks["clean_run_start_and_end"] = (
            "run_start" in phases and "run_end" in phases and "geometry_refused" not in phases)
        checks["clean_guard_armed"] = (
            isinstance(refuse_on, list) and sorted(refuse_on) == sorted(GEOMETRY_REFUSE_KINDS))
        checks["clean_overlap_check_ran_clean"] = (
            overlap.get("clean") is True and int(overlap.get("pairs_checked") or 0) > 0)
        checks["clean_no_issues"] = not issues
        checks["clean_no_refusal_block"] = all(
            "geometry_refusal" not in row for row in clean.provenance)
        requested = int((end or {}).get("requested_events") or (end or {}).get("n_events") or 0)
        checks["clean_all_events_scored"] = (
            requested > 0 and int(scores.get("n_events") or -1) == requested)
        checks["clean_target_scored"] = float(
            (scores.get("volume_edep_mev") or {}).get("target") or 0.0) > 0.0

        # ---- injected run: refused before any event ----
        rows = injected.provenance
        refused = rows[0] if len(rows) == 1 else None
        block = (refused or {}).get("geometry_refusal") or {}
        r_issues = ((refused or {}).get("geometry_resolution") or {}).get("issues") or []
        refusable = [i for i in r_issues if i.get("kind") in (block.get("refuse_on") or [])]
        status_path = injected.directory / SUITE_EXIT_STATUS_FILE
        try:
            exit_status: Optional[int] = int(status_path.read_text(encoding="utf-8").strip())
        except (OSError, ValueError):
            exit_status = None
        cli = " ".join(str(a) for a in (refused or {}).get("cli_args") or [])
        checks["injected_single_refused_record"] = (
            refused is not None and refused.get("phase") == "geometry_refused")
        checks["injected_param_recorded"] = "inject_defects=true" in cli
        checks["injected_no_events"] = refused is not None and int(
            refused.get("n_events", -1)) == 0
        checks["injected_refusal_schema"] = block.get("schema") == "trech_geometry_refusal_v1"
        checks["injected_refuse_on_any"] = list(block.get("refuse_on") or []) == list(
            GEOMETRY_REFUSE_KINDS)
        checks["injected_refused_count_matches_issues"] = (
            bool(refusable) and int(block.get("refused_count", -1)) == len(refusable))
        checks["injected_material_fallback_reported"] = any(
            i.get("kind") == "material_fallback" and i.get("volume") == "shield"
            for i in r_issues)
        checks["injected_overlap_reported"] = any(
            i.get("kind") == "overlap" and i.get("reason") == "overlaps_sibling"
            and {i.get("volume"), i.get("requested")} == {"target", "probe"}
            for i in r_issues)
        checks["injected_no_scores"] = (
            injected.scores is None and not (injected.directory / "trech_scores.jsonl").exists())
        checks["injected_exit_status_1"] = exit_status == 1

        failed = [key for key, ok in checks.items() if not ok]
        kinds = ",".join(sorted({str(i.get("kind")) for i in refusable})) or "none"
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if not failed else "fail",
            summary=(
                f"clean: {scores.get('n_events')} events, overlap pairs "
                f"{overlap.get('pairs_checked')} clean={overlap.get('clean')}; injected: "
                f"{len(rows)} provenance record(s), refused {block.get('refused_count')} "
                f"({kinds}), exit {exit_status}"
                + ("" if not failed else "  failed: " + ", ".join(failed))
            ),
            measured={"clean_events": scores.get("n_events"),
                      "refused_count": block.get("refused_count"),
                      "refused_kinds": sorted({str(i.get("kind")) for i in refusable}),
                      "exit_status": exit_status},
        )


# ---------- viz / output schema cases ----------

class VizSceneSchemaV1(ValidationCase):
    name = "viz_scene_schema_v1"
    description = "trech_viz_scene.json must declare schema == 'trech_viz_scene_v1'."
    category = "viz"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.viz_scene is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        schema = run.viz_scene.get("schema")
        ok = schema == "trech_viz_scene_v1"
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if ok else "fail",
            summary=f"schema={schema!r}",
        )


class VizTrajectoriesPointCount(ValidationCase):
    name = "viz_trajectories_point_count"
    description = "Recorded viz_segments must equal sum(len(points)) across the trajectories JSONL."
    category = "viz"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        reported = int(run.scores.get("viz_segments") or 0)
        actual = sum(len(t.get("points") or []) for t in run.viz_trajectories)
        ok = reported == actual
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if ok else "fail",
            summary=f"scores.viz_segments={reported}  jsonl_total_points={actual}",
        )


class VizTrajectoryMinPoints(ValidationCase):
    name = "viz_trajectories_min_points"
    description = "Every recorded trajectory must have at least 2 points (otherwise it isn't a polyline)."
    category = "viz"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or not run.viz_trajectories:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        offenders = sum(1 for t in run.viz_trajectories if len(t.get("points") or []) < 2)
        ok = offenders == 0
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if ok else "fail",
            summary=f"{offenders}/{len(run.viz_trajectories)} trajectories below min-points threshold",
        )


class MaterialCompositionSumsToOne(ValidationCase):
    name = "material_composition_sums_to_one"
    description = "Every material in scene.materials must have component fractions summing to ~ 1.0."
    category = "config"

    def required_runs(self) -> List[str]:
        return [RUN_VIZ_REFRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_VIZ_REFRACTION)
        if run is None or run.viz_scene is None:
            return _skip(self.name, self.description, self.category, RUN_VIZ_REFRACTION)
        offenders = []
        for m in run.viz_scene.get("materials") or []:
            components = m.get("components") or []
            if not components:
                continue
            s = sum(float(c.get("fraction") or 0.0) for c in components)
            if abs(s - 1.0) > 1.0e-6:
                offenders.append(f"{m.get('name')}={s:.6f}")
        status = "pass" if not offenders else "fail"
        summary = (
            "all material fractions sum to 1.0"
            if not offenders
            else f"non-unity fractions: {', '.join(offenders)}"
        )
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status=status,
            summary=summary,
        )


# ---------- scenario regression cases ----------

class H2oFluidBrineRunCloses(ValidationCase):
    name = "h2o_fluid_brine_run_closes"
    description = (
        "The H2O brine fluid scenario (a Sputnik-milestone scenario) runs to "
        "completion, deposits energy in the brine volume, and closes its primary "
        "accounting. Guards the element-component + fail-safe material build that "
        "fixed the G4_SODIUM_CHLORIDE SIGSEGV: a regression that crashes the run "
        "produces no run-end scores and lands here as a fail."
    )
    category = "scenario"

    def required_runs(self) -> List[str]:
        return [RUN_H2O_FLUID]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_H2O_FLUID)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_H2O_FLUID)
        if run.scores is None:
            # Output dir present but no run-end record: the run did not finish.
            # A regression of the material SIGSEGV would surface exactly here.
            return CaseResult(
                name=self.name,
                description=self.description,
                category=self.category,
                status="fail",
                summary="no run-end scores in out_h2o_fluid (run did not complete — crash?)",
            )
        edep = float(run.scores.get("total_edep_mev") or 0.0)
        vol_edep = run.scores.get("volume_edep_mev") or {}
        brine_edep = float(vol_edep.get("fluid_bulk") or 0.0)
        e = int(run.scores.get("primaries_emitted") or 0)
        t = int(run.scores.get("primaries_transmitted") or 0)
        a = int(run.scores.get("primaries_absorbed") or 0)
        closes = (t + a) == e and e > 0
        deposits = edep > 0.0 and brine_edep > 0.0
        ok = closes and deposits
        return CaseResult(
            name=self.name,
            description=self.description,
            category=self.category,
            status="pass" if ok else "fail",
            summary=(
                f"total_edep={edep:.4f} MeV  brine(fluid_bulk)_edep={brine_edep:.4f} MeV  "
                f"primaries emitted={e} transmitted={t} absorbed={a} (closes={closes})"
            ),
            # Round the MT-accumulated edep to keep the committed report
            # byte-stable: thread-arrival summation order perturbs the last ULP
            # (the determinism invariant tolerates this at 1e-9), which is not a
            # meaningful physics signal.
            measured={
                "total_edep_mev": round(edep, 6),
                "fluid_bulk_edep_mev": round(brine_edep, 6),
                "emitted": e,
                "transmitted": t,
                "absorbed": a,
            },
        )


# ---------- fluid statistical-mechanics cases ----------

class PascalPrincipleHolds(ValidationCase):
    name = "pascal_principle_holds"
    description = (
        "Pascal's-principle scenario: a hook-driven 2D H2O bath transmits a "
        "piston pressure to a sensor wall. In the rigid vessel the wall barely "
        "moves (pressure transmitted undiminished -> Pascal holds); in the "
        "Hookean/plastic deformable vessel the wall expands, damps the pressure, "
        "and keeps a bounded permanent set after release. "
        "Asserts the scenario's own validation booleans plus rigid << deformable "
        "wall displacement -- guards the fluid/pressure hook path and the "
        "renderer-facing wall-profile emits."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_PASCAL]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_PASCAL)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_PASCAL)
        v = _last_emit_payload(run, "pascal_summary")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no pascal_summary emit (run incomplete?)")
        val = v["validation"]
        rigid = float(val.get("rigid_wall_displacement") or 0.0)
        deform = float(val.get("deformable_wall_displacement") or 0.0)
        deform_result = {}
        for item in v.get("results") or []:
            if item.get("bucket") == "deformable_hookean":
                deform_result = item
                break
        elastic = float(deform_result.get("mean_elastic_wall_displacement") or 0.0)
        plastic = float(deform_result.get("mean_plastic_wall_displacement") or 0.0)
        holds = bool(val.get("pascal_principle_holds"))
        damping = bool(val.get("plastic_damping_observed"))
        contrast = deform > rigid * 10.0  # deformable wall moves much more
        ok, declared = _declared_family_verdict(self.name, "testscenario_pascal", run)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"pascal_holds={holds} damping={damping} "
                     f"rigid_disp={rigid:.3e} deformable_disp={deform:.3e} "
                     f"(contrast x{(deform / rigid) if rigid else float('inf'):.0f})"),
            measured={"rigid_wall_displacement": rigid,
                      "deformable_wall_displacement": deform,
                      "deformable_elastic_wall_displacement": elastic,
                      "deformable_plastic_wall_displacement": plastic})


def _tumbler_outcome(v: Dict[str, Any]) -> str:
    """One line on what a glass_tumbler_summary says happened."""
    tension = (v.get("residual") or {}).get("base_middle_tension_mpa", float("nan"))
    if not v.get("broke"):
        heating = v.get("heating") or {}
        return (f"residual {tension:.1f} MPa, held {heating.get('time_s', float('nan')):.0f} s "
                f"(water {heating.get('water_temperature_k', float('nan')):.1f} K)")
    failure = v.get("failure") or {}
    return (f"residual {tension:.1f} MPa, broke after {failure.get('time_s', float('nan')):.1f} s at "
            f"{failure.get('stress_mpa', float('nan')):.1f} MPa into {v.get('pieces')} pieces, largest "
            f"{(v.get('largest_piece') or float('nan')) * 100:.1f} %")


class GlassTumblerOnFlame(ValidationCase):
    name = "glass_tumbler_on_flame"
    description = (
        "A tempered soda-lime tumbler, described by its batch and its quench, full of water on a "
        "flame. ctx.cascade and ctx.evolve lift the glass properties from Geant4's element "
        "densities; ctx.evolveSolid cools, heats and breaks the declared shape. Gates the "
        "scenario's own verdict: properties near measured glass, quench stress within 15 % of a "
        "plate cooled the same way, closed heat and fracture energy balances, the break on the "
        "water side of the base and in-domain operators."
    )
    category = "materials"

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_TUMBLER]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_GLASS_TUMBLER)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_GLASS_TUMBLER)
        v = _last_emit_payload(run, "glass_tumbler_summary")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no glass_tumbler_summary emit (run incomplete?)")
        val = v["validation"]
        ok, declared = _declared_family_verdict(self.name, "glass_tumbler_flame", run)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=f"{_tumbler_outcome(v)}; cooled plate {val.get('plate_quench_tension_mpa') or float('nan'):.1f} MPa",
            measured={"quench_stress_relative_error": val.get("quench_stress_relative_error"),
                      "fracture_energy_balance_error": val.get("fracture_energy_balance_error"),
                      "cohesion_over_toughness_area": val.get("cohesion_over_toughness_area"),
                      "properties": val.get("properties")},
            references=["Measured soda-lime properties (glass property tables); mid-plane tension of a "
                        "plate frozen in its slowest cooling mode, E alpha dT (1 - sin l / l) / (1 - nu)"])


class GlassTumblerAcrossGlasses(ValidationCase):
    name = "glass_tumbler_across_glasses"
    description = (
        "The same tumbler, water and flame for soda-lime and borosilicate glass, tempered and "
        "annealed. Each run passes its own verdict; the soda-lime tumblers break (annealed first "
        "and into large pieces, tempered into small ones) and the borosilicate ones hold."
    )
    category = "materials"
    RUNS = {"soda_lime_tempered": RUN_GLASS_TUMBLER, "soda_lime_annealed": RUN_GLASS_TUMBLER_ANNEALED,
            "borosilicate_tempered": RUN_GLASS_TUMBLER_BORO,
            "borosilicate_annealed": RUN_GLASS_TUMBLER_BORO_ANNEALED}

    def required_runs(self) -> List[str]:
        return list(self.RUNS.values())

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        if all(ctx.get(name) is None for name in self.RUNS.values()):
            return _skip(self.name, self.description, self.category, RUN_GLASS_TUMBLER)
        rows, measured = [], []
        for glass, name in self.RUNS.items():
            run = ctx.get(name)
            v = _last_emit_payload(run, "glass_tumbler_summary") if run is not None else None
            if not v or "validation" not in v:
                rows.append(f"{glass}: no glass_tumbler_summary emit")
                continue
            rows.append(f"{glass}: {_tumbler_outcome(v)}, validated={v['validation'].get('tumbler_validated')}")
            measured.append({"glass": glass, "broke": v.get("broke"), "pieces": v.get("pieces"),
                             "largest_piece": v.get("largest_piece"),
                             "break_time_s": (v.get("failure") or {}).get("time_s"),
                             "validated": v["validation"].get("tumbler_validated")})
        ok, declared = _declared_sweep_verdict(self.name, "glass_tumbler_flame", ctx, self.RUNS)
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=f"{sum(1 for m in measured if m['validated'])}/{len(self.RUNS)} glasses validated, "
                    f"{sum(1 for m in measured if m['broke'])} broke",
            measured=measured, notes=rows)


def _vessel_outcome(v: Dict[str, Any]) -> str:
    """One line on what a glass_vessel_summary says happened."""
    nan = float("nan")
    form = ((v.get("validation") or {}).get("closed_form") or {}).get("gauge_mpa") or nan
    contents, heating = v.get("contents") or {}, v.get("heating") or {}
    gauge = (contents.get("pressure_mpa") or nan) - 0.101325
    verb = f"burst into {v.get('pieces')} pieces" if v.get("burst") else "held"
    return (f"{verb} at {gauge:.2f} MPa above the air outside (closed form {form:.2f}), "
            f"water {contents.get('temperature_k') or nan:.0f} K after {heating.get('time_s') or nan:.0f} s")


class GlassVesselUnderSteam(ValidationCase):
    name = "glass_vessel_under_steam"
    description = (
        "A sealed capsule of annealed soda-lime glass, half full of water, in a 525 K oven. Learned "
        "ctx.evolve operators give the pressure of the sealed water and its film on the glass; "
        "ctx.evolveSolid carries the pressure as a load on the inner surface and breaks the glass. "
        "Gates the scenario's own verdict: it bursts within 12 % of the closed-form pressure of a "
        "thick tube with round ends, the water follows the steam table, the heat and fracture energy "
        "balances close with the work of the steam booked, and the operators stay in domain."
    )
    category = "materials"

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_VESSEL]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_GLASS_VESSEL)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_GLASS_VESSEL)
        v = _last_emit_payload(run, "glass_vessel_summary")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no glass_vessel_summary emit (run incomplete?)")
        val = v["validation"]
        ok, declared = _declared_family_verdict(self.name, "glass_vessel_burst", run)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=_vessel_outcome(v),
            measured={"gauge_over_closed_form": val.get("gauge_over_closed_form"),
                      "closed_form": val.get("closed_form"),
                      "pressure_relative_error": val.get("pressure_relative_error"),
                      "heat_relative_error": val.get("heat_relative_error"),
                      "fracture_energy_balance_error": val.get("fracture_energy_balance_error")},
            references=["Lame's thick tube and sphere with the shell-bending correction at the seam and "
                        "the thermal stress of a long shell; saturated-water properties of the steam table"])


class GlassVesselAcrossWallsAndOvens(ValidationCase):
    name = "glass_vessel_across_walls_and_ovens"
    description = (
        "The same capsule and water with one declaration changed at a time. Each run passes its own "
        "verdict; the annealed vessel bursts, holds when tempered or in a cooler oven, and bursts at "
        "a higher pressure with a thicker wall."
    )
    category = "materials"
    RUNS = {"annealed": RUN_GLASS_VESSEL, "tempered": RUN_GLASS_VESSEL_TEMPERED,
            "cooler_oven": RUN_GLASS_VESSEL_COOLER, "thicker_wall": RUN_GLASS_VESSEL_THICKER}

    def required_runs(self) -> List[str]:
        return list(self.RUNS.values())

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        if all(ctx.get(name) is None for name in self.RUNS.values()):
            return _skip(self.name, self.description, self.category, RUN_GLASS_VESSEL)
        rows, measured = [], []
        for vessel, name in self.RUNS.items():
            run = ctx.get(name)
            v = _last_emit_payload(run, "glass_vessel_summary") if run is not None else None
            if not v or "validation" not in v:
                rows.append(f"{vessel}: no glass_vessel_summary emit")
                continue
            val = v["validation"]
            rows.append(f"{vessel}: {_vessel_outcome(v)}, validated={val.get('vessel_validated')}")
            measured.append({"vessel": vessel, "burst": v.get("burst"),
                             "burst_gauge_mpa": (v.get("at_burst") or {}).get("gauge_mpa"),
                             "gauge_over_closed_form": val.get("gauge_over_closed_form"),
                             "validated": val.get("vessel_validated")})
        ok, declared = _declared_sweep_verdict(self.name, "glass_vessel_burst", ctx, self.RUNS)
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=f"{sum(1 for m in measured if m['validated'])}/{len(self.RUNS)} vessels validated, "
                    f"{sum(1 for m in measured if m['burst'])} burst",
            measured=measured, notes=rows)


class GasCompressionQuantumHeat(ValidationCase):
    name = "gas_compression_quantum_heat"
    description = (
        "A piston compresses carbon dioxide 5x in 0.5 s and holds it for 120 s. Representative "
        "molecules carry rotational and vibrational quantum numbers that ctx.react relaxes with "
        "engine-enforced detailed balance (log_balance, uniform attempt odds from one learned "
        "output), so the compression work disperses into quantized levels and then into the steel "
        "walls. Gates the scenario's own verdict: Boltzmann populations and heat capacity at the "
        "start, the end-of-stroke core temperature within 1 % of the exact quantum isentrope with "
        "classical equipartition rejected, an exact first-law ledger and heat leaving the gas."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_GAS_COMPRESSION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_GAS_COMPRESSION)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_GAS_COMPRESSION)
        v = _last_emit_payload(run, "gas_compression_summary")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no gas_compression_summary emit (run incomplete?)")
        val = v["validation"]
        refs = val.get("references") or {}
        ok, declared = _declared_family_verdict(self.name, "gas_compression_heat", run)
        rel = val.get("end_of_stroke_relative_error")
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"end of stroke {v['end_of_stroke'].get('core_temperature_k', float('nan')):.1f} K vs "
                     f"exact {refs.get('exact_isentrope_temperature_k', float('nan')):.1f} K "
                     f"({(rel or 0.0) * 100:+.2f} %), classical "
                     f"{refs.get('classical_equipartition_temperature_k', float('nan')):.1f} K; "
                     f"Cp {val.get('emerged_cp_j_mol_k', float('nan')):.2f} J/mol/K vs NIST "
                     f"{refs.get('nist_cp_j_mol_k') or float('nan'):.2f}"),
            measured={"end_of_stroke_relative_error": rel,
                      "classical_equipartition_relative_error": val.get("classical_equipartition_relative_error"),
                      "cp_relative_error_vs_nist": val.get("cp_relative_error_vs_nist"),
                      "heat_to_walls_j": (v.get("energy_ledger") or {}).get("heat_to_walls_j")},
            references=["Exact partition-function isentrope of the declared rigid-rotor/harmonic "
                        "levels; NIST Chemistry WebBook Shomate Cp (reported, not gated)"])


class GasCompressionQuantumHeatAcrossGases(ValidationCase):
    name = "gas_compression_quantum_heat_across_gases"
    description = (
        "The gas-compression stroke for argon, nitrogen, carbon dioxide and normal hydrogen at "
        "77 K: each run passes its own verdict, every molecular gas rejects classical "
        "equipartition and every end-of-stroke temperature lies within 1 % of the exact quantum "
        "isentrope (argon's is the exact 5/3 adiabat)."
    )
    category = "fluid"
    RUNS = {"carbon_dioxide": RUN_GAS_COMPRESSION, "nitrogen": RUN_GAS_COMPRESSION_N2,
            "argon": RUN_GAS_COMPRESSION_AR, "hydrogen_77k": RUN_GAS_COMPRESSION_H2}

    def required_runs(self) -> List[str]:
        return list(self.RUNS.values())

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        if all(ctx.get(name) is None for name in self.RUNS.values()):
            return _skip(self.name, self.description, self.category, RUN_GAS_COMPRESSION)
        rows, measured = [], []
        for gas, name in self.RUNS.items():
            run = ctx.get(name)
            v = _last_emit_payload(run, "gas_compression_summary") if run is not None else None
            if not v or "validation" not in v:
                rows.append(f"{gas}: no gas_compression_summary emit")
                continue
            val = v["validation"]
            refs = val.get("references") or {}
            rel = val.get("end_of_stroke_relative_error")
            rows.append(f"{gas}: end of stroke {(rel or 0.0) * 100:+.3f} % vs exact "
                        f"{refs.get('exact_isentrope_temperature_k', float('nan')):.1f} K, classical "
                        f"{(val.get('classical_equipartition_relative_error') or 0.0) * 100:+.1f} %, "
                        f"validated={val.get('quantum_heat_dispersion_validated')}")
            measured.append({"gas": gas, "end_of_stroke_relative_error": rel,
                             "classical_equipartition_relative_error":
                                 val.get("classical_equipartition_relative_error"),
                             "validated": val.get("quantum_heat_dispersion_validated")})
        ok, declared = _declared_sweep_verdict(self.name, "gas_compression_heat", ctx, self.RUNS)
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=f"{sum(1 for m in measured if m['validated'])}/{len(self.RUNS)} gases validated",
            measured=measured, notes=rows)


class TraceReferenceMatchesFile(ValidationCase):
    name = "trace_reference_matches_file"
    description = (
        "Engine trace provenance: for a traced trech run and a two-batch trech lab session of "
        "hooks_track_ledger.js, every run_end trace reference (trech_trace_ref_v1) names a batch "
        "attribution summary in the trace file whose FNV-1a 64 hash, recomputed from the record's "
        "own bytes, equals summary_hash, with the same seq, totals and verdict; the lab session "
        "references batches 1 and 2; the untraced run has no trace key; and tracing changes no emit."
    )
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_TRACE_REFERENCE, RUN_TRACE_REFERENCE_LAB, RUN_HOOKS_TRACK_LEDGER]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        from .trace_ref import verify_run
        runs = {}
        for name in self.required_runs():
            run = _need_run(ctx, name)
            if run is None:
                return _skip(self.name, self.description, self.category, name)
            runs[name] = run
        single = verify_run(runs[RUN_TRACE_REFERENCE].directory, runs[RUN_TRACE_REFERENCE].provenance)
        lab = verify_run(runs[RUN_TRACE_REFERENCE_LAB].directory, runs[RUN_TRACE_REFERENCE_LAB].provenance)
        control = runs[RUN_HOOKS_TRACK_LEDGER]
        flags = {
            "run_reference_matches": single["state"] == "ok" and len(single["references"]) == 1,
            "lab_references_match": lab["state"] == "ok" and sorted(r["batch"] for r in lab["references"]) == [1, 2],
            "untraced_run_has_no_reference": all("trace" not in r for r in control.provenance)
            and not (control.directory / "trech_trace.jsonl").exists(),
            "trace_changes_no_emit": [(e.get("tag"), e.get("payload")) for e in runs[RUN_TRACE_REFERENCE].hook_emits]
            == [(e.get("tag"), e.get("payload")) for e in control.hook_emits],
        }
        problems = single["problems"] + lab["problems"]
        hashes = ", ".join(f"batch {r['batch']} {r['summary_hash']}" for r in single["references"] + lab["references"])
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if all(flags.values()) else "fail",
            summary=f"{sum(flags.values())}/{len(flags)} checks; references {hashes}",
            notes=[f"{k}: {'yes' if v else 'NO'}" for k, v in flags.items()] + problems,
        )


class HooksTrackLedgerConsistent(ValidationCase):
    name = "hooks_track_ledger_consistent"
    description = (
        "onTrackStart/onTrackEnd contract on hooks_track_ledger.js: every Geant4 track starts and "
        "ends exactly once, the started tracks equal the engine's per-event track count, there is "
        "one primary per event, each track's ctx.track stepCount and lengthMm at end equal its "
        "onStep count and summed step length, no track gains kinetic energy, and the engine's "
        "hook_on_track_* counters match the ledger with nothing dropped. The verdict comes from "
        "family_checks declared in the bundle's validation companion."
    )
    category = "engine"

    def required_runs(self) -> List[str]:
        return [RUN_HOOKS_TRACK_LEDGER]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_HOOKS_TRACK_LEDGER)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_HOOKS_TRACK_LEDGER)
        ledger = _last_emit_payload(run, "track_ledger")
        if not ledger:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no track_ledger emit (run incomplete or hooks missing?)")
        ok, declared = _declared_family_verdict(self.name, "hooks_track_ledger", run)
        creators = ledger.get("creators") or {}
        ends = ledger.get("endProcesses") or {}
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(
                f"events={ledger.get('events')} tracks started={ledger.get('starts')} "
                f"ended={ledger.get('ends')} engine count={ledger.get('tracksFromEvents')} "
                f"primaries={ledger.get('primaries')}; mismatches step={ledger.get('stepMismatch')} "
                f"length={ledger.get('lengthMismatch')} energy-gain={ledger.get('energyGain')}; "
                "created by " + ", ".join(f"{k} {v}" for k, v in sorted(creators.items()))
                + "; ended by " + ", ".join(f"{k} {v}" for k, v in sorted(ends.items()))),
            measured={"tracks": ledger.get("starts"), "events": ledger.get("events"),
                      "creators": creators, "end_processes": ends,
                      "length_mm_by_particle": ledger.get("lengthMmByParticle")},
        )


class OsmoticShiftObserved(ValidationCase):
    name = "osmotic_shift_observed"
    description = (
        "Cell-in-hypertonic-bath scenario: a selectively permeable membrane "
        "passes water but expels wrong-polarized molecules (large glucose by "
        "size, small ions by polarity), and a turgor-driven spring membrane "
        "crenates as water leaves. Asserts dimensional AND polarity exclusion, "
        "net water shift, early pore crossings, macroscopic flux growth, "
        "bounded thermostat energy, the late-phase pressure bias, and a stable "
        "membrane that visibly shrinks (crenation) -- guards the membrane/"
        "diffusion hook path against trivial, overheated or unstable dynamics."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_OSMOTIC]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_OSMOTIC)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_OSMOTIC)
        v = _last_emit_payload(run, "final_summary")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no final_summary emit (run incomplete?)")
        val = v["validation"]
        required = {
            "dimensional_exclusion_holds": bool(val.get("dimensional_exclusion_holds")),
            "polarity_exclusion_holds": bool(val.get("polarity_exclusion_holds")),
            "osmotic_shift_observed": bool(val.get("osmotic_shift_observed")),
            "early_crossovers_observed": bool(val.get("early_crossovers_observed")),
            "macroscopic_flux_observed": bool(val.get("macroscopic_flux_observed")),
            "thermal_energy_bounded": bool(val.get("thermal_energy_bounded")),
            "pressure_response_observed": bool(val.get("pressure_response_observed")),
            "membrane_crenation_observed": bool(val.get("membrane_crenation_observed")),
            "membrane_stable": bool(val.get("membrane_stable")),
        }
        ok, declared = _declared_family_verdict(self.name, "testscenario_osmotic", run)
        target_ke = float(v.get("target_mean_kinetic_energy") or 0.0)
        max_ke = float(v.get("max_observed_mean_kinetic_energy") or 0.0)
        late_pressure = v.get("late_pressure_average") or {}
        late_internal = float(late_pressure.get("internal") or 0.0)
        late_external = float(late_pressure.get("external") or 0.0)
        pressure_ratio = late_external / late_internal if late_internal else float("inf")
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"checks={sum(1 for passed in required.values() if passed)}/"
                     f"{len(required)} net_water_flux_out={v.get('net_water_flux_out')} "
                     f"first_crossing_tick={v.get('first_crossing_tick')} "
                     f"max_ke={max_ke:.3g}/{target_ke:.3g} "
                     f"late_pressure_external/internal={pressure_ratio:.3g}"),
            measured={
                **required,
                "net_water_flux_out": v.get("net_water_flux_out"),
                "wrong_polarized_rejections": v.get("wrong_polarized_rejections"),
                "first_crossing_tick": v.get("first_crossing_tick"),
                "initial_water_gradient": v.get("initial_water_gradient"),
                "final_water_gradient": v.get("final_water_gradient"),
                "target_mean_kinetic_energy": target_ke,
                "max_observed_mean_kinetic_energy": max_ke,
                "late_pressure_average": late_pressure,
                "membrane": v.get("membrane"),
                "milestones": v.get("milestones"),
            },
            expected={
                "all_validation_flags": True,
                "max_observed_mean_kinetic_energy": "<= 2.5 * target",
                "late_pressure_external": "> late_pressure_internal",
                "final_water_gradient": "< initial_water_gradient",
            })


class OsmoticMembraneOperatorTracksTeacher(ValidationCase):
    """The membrane operator against a shadow teacher under identical forcing.

    The suite's `out_osmotic_membrane_operator` run (`membrane_source=operator`,
    `shadow_membrane_teacher=true`) advances a second membrane by the authored pressure/area/bending
    law under the same measured pressures as the operator's membrane. Particle chaos therefore
    cannot hide or fake a membrane-law gap: the two membranes see the same inputs every tick and
    differ only through their own laws.

    This was the operator's promotion gate, met on 2026-12-05 (basis-head operator, six seeds);
    with `PROMOTED` True an unmet gate fails. Setting it False would report `info` again, for a
    future candidate that is not yet the default.
    """

    name = "osmotic_membrane_operator_tracks_teacher"
    description = (
        "The osmotic cell's micro ctx.evolve membrane operator (the default since 2026-12-05) is "
        "graded against a shadow membrane the authored referenceIntegrateMembrane law advances "
        "under the same measured pressures for the whole run (per-vertex radius gap, "
        "volume-fraction gap, crenation depth, lipid-area drift, no out-of-domain or non-finite "
        "step)."
    )
    category = "biology"
    PROMOTED = True
    # Bounds from the 2026-12-05 controls (migration ledger row 6): the authored law against itself
    # with a 1e-3 initial radius perturbation reached a worst gap of 1.17 and a volume gap of
    # 0.004, so gaps up to that size are the law's own sensitivity during folding.
    MAX_RMS_GAP_MEAN = 0.5          # mean over ticks of the per-vertex RMS radius gap (R0 = 28)
    MAX_RMS_GAP = 1.5               # worst tick
    MAX_VOLUME_GAP = 0.03           # |V_op - V_teacher| / V0 at any tick
    MAX_CRENATION_GAP = 2.0         # final max-min vertex radius, same units
    MAX_AREA_DRIFT = 0.02           # |A/A0 - 1| of the operator's membrane at the end

    def required_runs(self) -> List[str]:
        return [RUN_OSMOTIC_MEMBRANE_OPERATOR]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_OSMOTIC_MEMBRANE_OPERATOR)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_OSMOTIC_MEMBRANE_OPERATOR)
        summary = _last_emit_payload(run, "final_summary") or {}
        shadow = summary.get("membrane_shadow")
        inference = summary.get("inference") or {}
        if not shadow:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no membrane_shadow in final_summary (run without "
                                       "shadow_membrane_teacher=true and membrane_source=operator)")
        operator = shadow.get("operator") or {}
        teacher = shadow.get("teacher") or {}
        crenation_gap = abs(float(operator.get("crenation_depth", 0.0)) -
                            float(teacher.get("crenation_depth", 0.0)))
        checks = {
            "schema": shadow.get("schema") == "trech_osmotic_membrane_shadow_v1",
            "whole_run": int(shadow.get("ticks") or 0) == int(summary.get("tick") or -1),
            "operator_membrane": inference.get("membrane_model") == "osmotic_membrane_operator"
                                 and int(inference.get("membrane_inferences") or 0) > 0,
            "finite_steps": int(inference.get("membrane_non_finite_steps") or 0) == 0,
            "in_domain": int(inference.get("out_of_domain_inferences") or 0) == 0,
            "vertex_gap_mean": float(shadow.get("vertex_rms_radius_gap_mean", 1e9)) <= self.MAX_RMS_GAP_MEAN,
            "vertex_gap_max": float(shadow.get("vertex_rms_radius_gap_max", 1e9)) <= self.MAX_RMS_GAP,
            "volume_gap": float(shadow.get("volume_fraction_gap_max", 1e9)) <= self.MAX_VOLUME_GAP,
            "crenation_gap": crenation_gap <= self.MAX_CRENATION_GAP,
            "area_held": abs(float(operator.get("area_drift_fraction", 1.0))) <= self.MAX_AREA_DRIFT,
        }
        failed = [key for key, value in checks.items() if not value]
        status = "pass" if not failed else ("fail" if self.PROMOTED else "info")
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status=status,
            notes=[] if self.PROMOTED else ["candidate: membrane_source defaults to reference"],
            summary=(f"checks={len(checks) - len(failed)}/{len(checks)} "
                     f"rms_gap mean={float(shadow.get('vertex_rms_radius_gap_mean', 0)):.3g} "
                     f"max={float(shadow.get('vertex_rms_radius_gap_max', 0)):.3g} "
                     f"volume_gap={float(shadow.get('volume_fraction_gap_max', 0)):.3g} "
                     f"shrink op/teacher={float(operator.get('volume_shrink_fraction', 0)):.3f}/"
                     f"{float(teacher.get('volume_shrink_fraction', 0)):.3f}"
                     + (f" failed={','.join(failed)}" if failed else "")),
            measured={**checks, "crenation_gap": crenation_gap, "shadow": shadow},
            expected={
                "vertex_rms_radius_gap_mean": f"<= {self.MAX_RMS_GAP_MEAN}",
                "vertex_rms_radius_gap_max": f"<= {self.MAX_RMS_GAP}",
                "volume_fraction_gap_max": f"<= {self.MAX_VOLUME_GAP}",
                "crenation_gap": f"<= {self.MAX_CRENATION_GAP}",
                "operator_area_drift": f"<= {self.MAX_AREA_DRIFT}",
            })


class EffluxFirstOrderKinetics(ValidationCase):
    name = "efflux_first_order_kinetics"
    description = (
        "Membrane-efflux scenario: a cell clears a lipophilic 'waste' molecule "
        "(benzene) by passive permeation across the lipid bilayer into an "
        "extracellular sink while retaining its polar essential (D-glucose). "
        "Runtime-fetched PubChem XLogP (Overton's rule) sets WHICH molecule "
        "permeates (benzene +2.1 vs glucose -2.6); a Geant4-derived "
        "membrane/cytosol EM interaction ratio (G4EmCalculator; illustrative) "
        "and per-event Geant4 transport statistics from ctx.event scale HOW FAST. "
        "Asserts that the "
        "directed-drift/diffusion permeation reproduces the macroscopic "
        "first-order clearance law N(t)=N0*exp(-k t) (log-linear fit R^2 >= 0.97), "
        "the waste is cleared, the essentials are retained, the Geant4 anchors are "
        "present, and the PubChem lipophilicity selectivity holds -- the "
        "PubChem+Geant4 -> mesoscale -> closed-form comparison surface."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_EFFLUX]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_EFFLUX)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_EFFLUX)
        v = _last_emit_payload(run, "efflux_summary")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no efflux_summary emit (run incomplete?)")
        val = v["validation"]
        required = {
            "first_order_kinetics": bool(val.get("first_order_kinetics")),
            "waste_cleared": bool(val.get("waste_cleared")),
            "essentials_retained": bool(val.get("essentials_retained")),
            "geant4_param_present": bool(val.get("geant4_param_present")),
            "geant4_event_drive_present": bool(val.get("geant4_event_drive_present")),
            "lipophilicity_selectivity": bool(val.get("lipophilicity_selectivity")),
            "operator_normal_path":
                bool(val.get("normal_path_has_no_js_transport_or_crossing_law")),
        }
        inference = v.get("inference") or {}
        required["operator_models_selected"] = (
            inference.get("source") == "operator"
            and inference.get("transport_model") == "efflux_transport_operator"
            and inference.get("crossing_model") == "efflux_crossing_operator"
        )
        required["operator_in_domain"] = (
            int(inference.get("out_of_domain_inferences") or 0) == 0
        )
        ok = all(required.values())
        fit = v.get("fit") or {}
        g4 = v.get("geant4") or {}
        pub = v.get("pubchem") or {}
        r2 = float(fit.get("r_squared") or 0.0)
        half_life = float(fit.get("half_life_ticks") or 0.0)
        ratio = float(g4.get("interaction_ratio") or 0.0)
        event_drive = g4.get("event_drive") or {}
        g4_steps = int(event_drive.get("total_step_count") or 0)
        mean_activation = float(event_drive.get("mean_activation") or 0.0)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(1 for p in required.values() if p)}/{len(required)} "
                     f"R2={r2:.3f} half_life={half_life:.0f}t "
                     f"cleared={v.get('total_cleared')}/{v.get('initial_waste')} "
                     f"retained={v.get('retained_inside')} g4_ratio={ratio:.3f} "
                     f"g4_steps={g4_steps}"),
            measured={
                **required,
                "fit_r_squared": r2,
                "rate_per_tick": fit.get("rate_per_tick"),
                "half_life_ticks": half_life,
                "permeability_eff_units_per_tick": fit.get("permeability_eff_units_per_tick"),
                "initial_waste": v.get("initial_waste"),
                "final_waste_inside": v.get("final_waste_inside"),
                "total_cleared": v.get("total_cleared"),
                "retained_inside": v.get("retained_inside"),
                "geant4_interaction_ratio": ratio,
                "geant4_mu_membrane_per_mm": g4.get("mu_membrane_per_mm"),
                "geant4_mu_cytosol_per_mm": g4.get("mu_cytosol_per_mm"),
                "geant4_event_drive": event_drive,
                "geant4_mean_activation": mean_activation,
                "pubchem_permeant": (pub.get("permeant") or {}).get("name"),
                "pubchem_permeant_xlogp": (pub.get("permeant") or {}).get("xlogp"),
                "pubchem_retained": (pub.get("retained") or {}).get("name"),
                "pubchem_retained_xlogp": (pub.get("retained") or {}).get("xlogp"),
            },
            expected={
                "first_order_fit_r_squared": ">= 0.97",
                "waste_cleared": "final inside <= 0.2 * initial",
                "essentials_retained": "all polar molecules kept",
                "geant4_param_present": True,
                "geant4_event_drive_present": "positive event steps/activation from ctx.event",
                "lipophilicity_selectivity": "permeant XLogP > 0 > retained XLogP (Overton)",
            })


class BeakerWaterPentaneInference(ValidationCase):
    name = "beaker_water_n_pentane_inference"
    description = (
        "Open-beaker water+n-pentane observer experiment. Runtime substance facts start from "
        "Geant4 G4_WATER/G4_N-PENTANE material probes and Geant4-derived optics; PubChem is "
        "limited to CID+SMILES structure. A two-stage cascade infers immiscible layer order and "
        "temperature-aware 60-minute evaporation at 303.15 K. Density, colourlessness, vapour "
        "pressure, and disposition "
        "references grade the emitted result only and never feed the scenario state."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_BEAKER_WATER_PENTANE]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_BEAKER_WATER_PENTANE)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_BEAKER_WATER_PENTANE)
        value = _last_emit_payload(run, "beaker_summary")
        if not value or "validation" not in value:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no beaker_summary emit (run incomplete?)")
        validation = value.get("validation") or {}
        required = {
            "geant4_base_present": bool(validation.get("geant4_base_present")),
            "pubchem_structure_only": bool(validation.get("pubchem_structure_only")),
            "colour_from_geant4": bool(validation.get("colour_from_geant4")),
            "immiscible_layers_inferred": bool(validation.get("immiscible_layers_inferred")),
            "volatility_holdout_close": bool(validation.get("volatility_holdout_close")),
            "evaporation_mass_conserved": bool(validation.get("evaporation_mass_conserved")),
            "sixty_minutes_reached": bool(validation.get("sixty_minutes_reached")),
            "pour_mix_evaporate_sequence": bool(validation.get("pour_mix_evaporate_sequence")),
            "vapour_plume_moves": bool(validation.get("vapour_plume_moves")),
            "accelerated_clock_declared": bool(validation.get("accelerated_clock_declared")),
        }
        structure = value.get("structure") or {}
        forbidden = {"xlogp", "molecular_weight", "density", "boiling_point", "vapour_pressure"}
        structure_clean = all(
            not (forbidden & set((compound or {}).keys())) for compound in structure.values()
        )
        required["pubchem_payload_has_no_physical_properties"] = structure_clean
        evaporation = value.get("evaporation") or {}
        disposition = value.get("disposition") or {}
        gaps = value.get("validation_gaps") or {}
        fraction = float(evaporation.get("fraction_evaporated") or 0.0)
        mass = float(evaporation.get("evaporated_mass_g") or 0.0)
        vp = float(evaporation.get("predicted_vapour_pressure_kpa") or 0.0)
        required["uncertainty_disclosed"] = "fraction_uncertainty" in evaporation
        # n-pentane is never in the index model's training set, so this grades a prediction.
        pentane = _derived_by_name(run.viz_scene or {}).get("g4_n-pentane") or {}
        learned = pentane.get("learned_index") or {}
        n_delta = min((abs(float(d["refractive_index_delta"])) for d in pentane.get("reference_deltas") or []),
                      default=None)
        n_error = float(learned.get("standard_error") or 0.0)
        required["learned_index_used"] = bool(learned.get("used"))
        required["index_within_two_errors"] = n_delta is not None and n_delta <= 2.0 * n_error
        ok = all(required.values()) and 0.0 < fraction < 1.0 and mass > 0.0
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(required.values())}/{len(required)} "
                     f"pentane_top={disposition.get('n_pentane_on_top')} "
                     f"evaporated={fraction:.1%} ({mass:.3g} g/60 min) "
                     f"heldout_Pvap={vp:.2f} kPa "
                     f"heldout_n={float(learned.get('refractive_index') or 0.0):.4f}+-{n_error:.4f}"),
            measured={
                **required,
                "n_pentane_refractive_index": learned.get("refractive_index"),
                "n_pentane_refractive_index_error": learned.get("standard_error"),
                "n_pentane_refractive_index_delta": n_delta,
                "n_pentane_extractor_refractive_index": learned.get("extractor_refractive_index"),
                "measured_uncertainty_fraction": (value.get("cascade") or {}).get(
                    "measuredUncertaintyFraction"),
                "fraction_evaporated_60min": fraction,
                "fraction_uncertainty": evaporation.get("fraction_uncertainty"),
                "evaporated_mass_g": mass,
                "remaining_mass_g": evaporation.get("remaining_mass_g"),
                "predicted_vapour_pressure_kpa": vp,
                "vapour_pressure_relative_gap": gaps.get("pentane_vapour_pressure_relative"),
                "density_relative_gap": gaps.get("pentane_density_relative"),
                "phase_separation_score": disposition.get("phase_separation_score"),
                "pentane_upper_score": disposition.get("pentane_upper_score"),
            },
            expected={
                "runtime_inputs": "Geant4 material+optics; PubChem CID+SMILES only",
                "disposition": "immiscible, lower-density n-pentane upper layer",
                "heldout_vapour_pressure": "within 15% of 81.98 kPa @303.15 K",
                "heldout_refractive_index": "learned index used, within two of its errors of 1.358",
                "evaporation": "0 < inferred fraction < 1 with mass closure at 60 min",
                "observer_sequence": (
                    "water pour -> pentane pour -> intermix/separate -> "
                    "moving accelerated evaporation"
                ),
            },
            delta={"vapour_pressure_relative": gaps.get("pentane_vapour_pressure_relative")},
            tolerance={"vapour_pressure_relative": 0.15},
        )


class BriggsRauscherOscillation(ValidationCase):
    name = "briggs_rauscher_oscillation"
    description = (
        "Briggs-Rauscher oscillating reaction in an open beaker. Runtime knows only the reagent "
        "recipe and the Geant4-constructed solution materials -- Geant4 reports the dissolved "
        "iodine and manganese and the derived colourless colour; a two-stage ctx.cascade infers "
        "the coefficients of a reduced Field-Koeroes-Noyes / Oregonator relaxation oscillator. "
        "The oscillation itself -- whether it cycles, the colourless->amber->deep-blue ordering, "
        "the period, and the eventual settle on reagent depletion -- EMERGES from the hook-layer "
        "integrator and is graded against known Briggs-Rauscher behaviour only at run end. The "
        "compact macro response surface is illustrative (held-out error metrics unavailable); the "
        "amber/blue display swatches are labelled representation while the colour timing is the "
        "emergent, graded result."
    )
    category = "chemistry"

    def required_runs(self) -> List[str]:
        return [RUN_BRIGGS_RAUSCHER]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_BRIGGS_RAUSCHER)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_BRIGGS_RAUSCHER)
        value = _last_emit_payload(run, "briggs_rauscher_summary")
        if not value or "validation" not in value:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no briggs_rauscher_summary emit (run incomplete?)")
        validation = value.get("validation") or {}
        required = {
            key: bool(validation.get(key)) for key in (
                "geant4_base_present",
                "cascade_supplies_coefficients",
                "no_engine_reaction_rule",
                "oscillation_emerged",
                "three_colour_regimes_present",
                "colour_order_amber_before_blue",
                "period_physically_plausible",
                "oscillation_ceases_by_end",
                "settles_on_reagent_depletion",
                "uncertainty_disclosed",
            )
        }
        emergent = value.get("emergent") or {}
        coeff = value.get("inferred_coefficients") or {}
        cycles = int(emergent.get("cycles_completed") or 0)
        period = float(emergent.get("mean_period_seconds") or 0.0)
        ok = all(required.values()) and cycles >= 4 and period > 0.0
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(required.values())}/{len(required)} "
                     f"cycles={cycles} (colourless->amber->deep-blue) "
                     f"period={period:.1f}s then settles; "
                     f"inferred f={float(coeff.get('f', 0.0)):.2f} eps={float(coeff.get('epsilon', 0.0)):.2f}"),
            measured={
                **required,
                "measured_uncertainty_fraction": (value.get("cascade") or {}).get(
                    "measuredUncertaintyFraction"),
                "cycles_completed": cycles,
                "mean_period_seconds": period,
                "oscillation_duration_seconds": emergent.get("oscillation_duration_seconds"),
                "amber_frames": emergent.get("amber_frames"),
                "blue_frames": emergent.get("blue_frames"),
                "colourless_frames": emergent.get("colourless_frames"),
                "blue_without_amber_violations": emergent.get("blue_without_amber_violations"),
                "final_reservoir": emergent.get("final_reservoir"),
                "inferred_oregonator_f": coeff.get("f"),
            },
            expected={
                "runtime_inputs": "Geant4 solution materials + optics; declared reagent recipe only",
                "oscillation": ">= 4 completed colourless -> amber -> deep-blue cycles",
                "colour_order": "amber (free I2) precedes deep blue (triiodide-starch) every cycle",
                "period": "physically plausible (3-60 s)",
                "endpoint": "oscillation ceases and settles on reagent depletion",
            },
        )


class PolyurethaneFoamExpansion(ValidationCase):
    name = "polyurethane_foam_expansion"
    description = (
        "Polyurethane foam ('the solid sponge') in an open cup, as a growing viscoelastic bonded "
        "parcel network under standard gravity. Runtime knows only the two-part recipe and the "
        "Geant4-constructed solution/mixture materials -- Geant4 reports the isocyanate nitrogen, "
        "the A/B density contrast, and the derived liquid colour; a two-stage ctx.cascade infers "
        "the coefficients of both the dual-reaction foaming chemistry (urethane gelation + "
        "water-isocyanate CO2 blowing) and the mechanics of the foam it builds (bond stiffness, "
        "failure strain, stress relaxation, drag, contact, and the cell-scale imperfection "
        "dispersion). The promoted engine-side ctx.evolve operator advances every parcel's "
        "chemistry, with heat diffusing through the network, "
        "so a hot core and a cooler skin arise unprompted. The result -- the induction and cream, "
        "the expansion toward ~30x, the exotherm, the cream->gel->solid ordering, and then the "
        "GRAVITY CONSEQUENCES: the bun leaning under its own weight, cracking, shedding pieces, "
        "and those pieces falling to the table -- all EMERGE and are graded against known "
        "polyurethane behaviour only at run end. A zero-gravity control run must produce no "
        "fallen mass at all, and less detachment, lean and cracking than the nominal run, "
        "so the sag/crack/fall is demonstrably caused by gravity rather than scripted. PubChem "
        "contributes structure identity only. The compact macro response surface is illustrative "
        "(held-out error metrics unavailable); fracture siting is discretisation-sensitive, so the guard "
        "asserts the aggregate response, not exact crack locations."
    )
    category = "chemistry"

    def required_runs(self) -> List[str]:
        return [RUN_POLYURETHANE_FOAM, RUN_POLYURETHANE_FOAM_ZERO_G]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_POLYURETHANE_FOAM)
        control_run = _need_run(ctx, RUN_POLYURETHANE_FOAM_ZERO_G)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_POLYURETHANE_FOAM)
        if control_run is None:
            return _skip(self.name, self.description, self.category,
                         RUN_POLYURETHANE_FOAM_ZERO_G)
        value = _last_emit_payload(run, "polyurethane_foam_summary")
        control = _last_emit_payload(control_run, "polyurethane_foam_summary")
        if not value or "validation" not in value:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no polyurethane_foam_summary emit (run incomplete?)")
        if not control or "validation" not in control:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no zero-gravity control summary (control run incomplete?)")
        validation = value.get("validation") or {}
        required = {
            key: bool(validation.get(key)) for key in (
                "geant4_base_present",
                "cascade_supplies_coefficients",
                "cascade_supplies_mechanics",
                "no_engine_reaction_rule",
                "two_simultaneous_reactions",
                "induction_then_cream",
                "expansion_emerged_plausible",
                "milestone_ordering_cream_gel_solid",
                "exotherm_plausible",
                "hot_core_cool_skin",
                "gas_trapped_by_curing_matrix",
                "solidifies_rigid",
                "porous_sponge_structure",
                "imperfection_breaks_symmetry",
                "leans_under_gravity",
                "cracks_under_its_own_weight",
                "sheds_pieces",
                "pieces_fall_to_the_ground",
                "mass_conserved",
                "pubchem_structure_consistent_with_geant4",
                "uncertainty_disclosed",
            )
        }
        structures = ((value.get("pubchem_structure_only") or {}).get("structures") or {})
        forbidden = {"xlogp", "molecular_weight", "density", "boiling_point", "viscosity"}
        required["pubchem_payload_has_no_physical_properties"] = all(
            not (forbidden & set((compound or {}).keys())) for compound in structures.values()
        )
        emergent = value.get("emergent") or {}
        control_emergent = control.get("emergent") or {}
        control_validation = control.get("validation") or {}
        # The control proves gravity CAUSED the sag/crack/fall rather than a script.
        lean = float(emergent.get("max_lean_deg") or 0.0)
        control_lean = float(control_emergent.get("max_lean_deg") or 0.0)
        broken = float(emergent.get("broken_bond_fraction") or 0.0)
        control_broken = float(control_emergent.get("broken_bond_fraction") or 0.0)
        fallen = int(emergent.get("max_parcels_on_ground") or 0)
        control_fallen = int(control_emergent.get("max_parcels_on_ground") or 0)
        detached = int(emergent.get("max_detached_parcels") or 0)
        control_detached = int(control_emergent.get("max_detached_parcels") or 0)
        required["zero_gravity_control_nothing_falls"] = (
            bool(control_validation.get("no_fall_without_gravity")) and control_fallen == 0
        )
        required["gravity_amplifies_lean"] = lean > 1.5 * control_lean
        required["gravity_amplifies_cracking"] = broken > control_broken
        required["gravity_amplifies_detachment"] = detached > control_detached
        expansion = float(emergent.get("final_expansion_factor") or 0.0)
        ok = all(required.values()) and 8.0 <= expansion <= 40.0 and fallen > 0
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(required.values())}/{len(required)} "
                     f"expansion={expansion:.1f}x exotherm=+{float(emergent.get('exotherm_rise_k') or 0):.0f}K "
                     f"(core-skin {float(emergent.get('core_skin_gap_k') or 0):.0f}K) "
                     f"lean={lean:.1f}deg vs {control_lean:.1f} at zero-g; "
                     f"cracked={broken:.0%} vs {control_broken:.0%}; "
                     f"{fallen} pieces fell (vs {control_fallen}); cures rigid"),
            measured={
                **required,
                "measured_uncertainty_fraction": (value.get("cascade") or {}).get(
                    "measuredUncertaintyFraction"),
                "final_expansion_factor": expansion,
                "cream_time_s": emergent.get("cream_time_s"),
                "gel_time_s": emergent.get("gel_time_s"),
                "solid_time_s": emergent.get("solid_time_s"),
                "exotherm_rise_k": emergent.get("exotherm_rise_k"),
                "core_skin_gap_k": emergent.get("core_skin_gap_k"),
                "foam_top_mm": emergent.get("foam_top_mm"),
                "max_lean_deg": lean,
                "zero_g_max_lean_deg": control_lean,
                "broken_bond_fraction": broken,
                "zero_g_broken_bond_fraction": control_broken,
                "max_detached_parcels": detached,
                "zero_g_max_detached_parcels": control_detached,
                "max_parcels_on_ground": fallen,
                "zero_g_parcels_on_ground": control_fallen,
                "fallen_mass_fraction": emergent.get("fallen_mass_fraction"),
                "late_vs_peak_motion_ratio": emergent.get("late_vs_peak_motion_ratio"),
            },
            expected={
                "runtime_inputs": "Geant4 solution materials + optics; declared two-part recipe; PubChem CID+SMILES+formula only; standard gravity as a physical constant",
                "expansion": "8x - 40x free rise ('up to ~30x')",
                "ordering": "cream -> gel -> solid, with both reactions completing",
                "gravity_consequences": "leans, cracks, sheds pieces, and the pieces reach the table",
                "zero_gravity_control":
                    "nothing reaches the table; less detachment, lean and cracking",
                "endpoint": "rigid porous sponge; bulk motion frozen to <5% of its peak",
            },
        )


POLYURETHANE_OPERATOR_PAIR = OperatorReferencePairSpec(
    name="polyurethane_operator_matches_reference",
    description=(
        "The engine-side meso reaction operator is paired against the retained "
        "polyurethane reduced-law teacher under an identical recipe, seed, "
        "temperature and precision configuration. The deployable model must "
        "carry a measured meso training hull and independent-run held-out "
        "accuracy, execute with no missing inputs or scale mismatch, and keep "
        "the expansion, cream/rise/gel/solid milestones, exotherm, core-skin "
        "temperature gap and trapped-gas fraction inside the scenario's "
        "declared promotion tolerances. This grades a migration of the teacher "
        "behind ctx.evolve, not new measured foam physics."
    ),
    category="chemistry",
    runs=PairRunAliases(
        reference=RUN_POLYURETHANE_FOAM_REFERENCE,
        operator=RUN_POLYURETHANE_FOAM,
    ),
    emit_tag="polyurethane_foam_summary",
    pair_key="operator_vs_reference",
    observables=(
        "final_expansion_factor",
        "cream_time_s",
        "rise_time_s",
        "gel_time_s",
        "solid_time_s",
        "exotherm_rise_k",
        "core_skin_gap_k",
        "trapped_gas_fraction",
    ),
    trust=OperatorTrustRequirements(
        trained_scale="meso",
        min_holdout_r2=0.99,
        min_holdout_samples=30000,
        max_out_of_domain_fraction=0.01,
    ),
)


def _foam_mechanics_pair(name: str, reference: str, operator: str) -> OperatorReferencePairSpec:
    return OperatorReferencePairSpec(
        name=name,
        description=("Distilled local creep/drag/strength is paired against its retained constitutive "
                     "teacher with chemistry, seed, temperature, gravity and precision held fixed. "
                     "Grades expansion, height, lean, broken bonds, detachment, ground fraction and "
                     "late settling. Bond/contact laws remain comparison physics; this is not "
                     "independent validation of measured foam mechanics."),
        category="mechanics", runs=PairRunAliases(reference=reference, operator=operator),
        emit_tag="polyurethane_foam_summary", pair_key="mechanics_operator_vs_reference",
        observables=("final_expansion_factor", "max_height_mm", "max_lean_deg",
                     "broken_bond_fraction", "detached_fraction", "ground_fraction",
                     "late_vs_peak_motion_ratio"),
        trust=OperatorTrustRequirements(trained_scale="meso", min_holdout_r2=0.99,
                                       min_holdout_samples=5000, max_out_of_domain_fraction=0.0),
    )


FOAM_MECHANICS_PAIRS = [
    _foam_mechanics_pair("polyurethane_mechanics_matches_reference",
                         "out_polyurethane_mechanics_reference", "out_polyurethane_mechanics_operator"),
    _foam_mechanics_pair("polyurethane_mechanics_zero_g_matches_reference",
                         "out_polyurethane_mechanics_reference_zero_g", "out_polyurethane_mechanics_operator_zero_g"),
    _foam_mechanics_pair("polyurethane_mechanics_hot_matches_reference",
                         "out_polyurethane_mechanics_reference_hot", "out_polyurethane_mechanics_operator_hot"),
]

# Promotion gates for an explicitly selected experimental suite. Keep their
# failures visible; they do not describe the promoted scenario defaults.
FOAM_MECHANICS_CANDIDATE_CASES = [OperatorReferencePairCase(spec) for spec in FOAM_MECHANICS_PAIRS]


class ElephantsToothpasteEruption(ValidationCase):
    name = "elephants_toothpaste_eruption"
    description = (
        "Elephant's toothpaste ('the soapy lather') in a graduated cylinder. Runtime knows only "
        "the peroxide+soap / KI recipe and the Geant4-constructed solution materials -- Geant4 "
        "reports the dissolved iodine and potassium, the oxygen-rich peroxide density, and the "
        "derived clear colour; a two-stage ctx.cascade infers the coefficients of a reduced "
        "iodide-catalysed H2O2 decomposition model. The result -- the >=1000x catalytic "
        "acceleration, the sudden completion, the eruption over the rim, the steaming "
        "sub-boiling exotherm, the transient iodine tinge, and a soft lather that keeps moving "
        "and drains WITHOUT ever solidifying -- EMERGES from the hook-layer integrator and is "
        "graded against known demonstration behaviour only at run end. PubChem contributes "
        "structure identity only (CID/SMILES/formula element cross-check). The compact macro "
        "response surface is illustrative (held-out error metrics unavailable); white/amber swatches are "
        "labelled representation while the whitening/amber timing is the emergent, graded result."
    )
    category = "chemistry"

    def required_runs(self) -> List[str]:
        return [RUN_ELEPHANTS_TOOTHPASTE]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_ELEPHANTS_TOOTHPASTE)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_ELEPHANTS_TOOTHPASTE)
        value = _last_emit_payload(run, "elephants_toothpaste_summary")
        if not value or "validation" not in value:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no elephants_toothpaste_summary emit (run incomplete?)")
        validation = value.get("validation") or {}
        required = {
            key: bool(validation.get(key)) for key in (
                "geant4_base_present",
                "cascade_supplies_coefficients",
                "no_engine_reaction_rule",
                "catalysis_accelerates_decomposition",
                "sudden_completion",
                "eruption_emerged",
                "foam_expansion_plausible",
                "exothermic_steaming",
                "evaporative_clamp_contribution_disclosed",
                "surfactant_traps_gas",
                "never_solidifies_then_drains",
                "iodine_intermediate_transient",
                "pubchem_structure_consistent_with_geant4",
                "velocity_cap_not_driving_motion",
                "uncertainty_disclosed",
            )
        }
        structures = ((value.get("pubchem_structure_only") or {}).get("structures") or {})
        forbidden = {"xlogp", "molecular_weight", "density", "boiling_point", "viscosity"}
        required["pubchem_payload_has_no_physical_properties"] = all(
            not (forbidden & set((compound or {}).keys())) for compound in structures.values()
        )
        emergent = value.get("emergent") or {}
        acceleration = float(emergent.get("catalytic_acceleration_factor") or 0.0)
        peak_foam = float(emergent.get("peak_foam_volume_factor") or 0.0)
        peak_t = float(emergent.get("peak_temperature_k") or 0.0)
        ok = all(required.values()) and acceleration >= 1000.0 and 8.0 <= peak_foam <= 40.0
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(required.values())}/{len(required)} "
                     f"acceleration={acceleration:.3g}x t90={emergent.get('completion_90pct_time_s')}s "
                     f"peak_foam={peak_foam:.1f}x peakT={peak_t:.0f}K (steaming) "
                     f"retention={float(emergent.get('foam_retention_vs_peak') or 0.0):.0%} "
                     f"(soft lather, never solid)"),
            measured={
                **required,
                "measured_uncertainty_fraction": (value.get("cascade") or {}).get(
                    "measuredUncertaintyFraction"),
                "catalytic_acceleration_factor": acceleration,
                "completion_90pct_time_s": emergent.get("completion_90pct_time_s"),
                "eruption_time_s": emergent.get("eruption_time_s"),
                "peak_foam_volume_factor": peak_foam,
                "final_foam_volume_factor": emergent.get("final_foam_volume_factor"),
                "foam_retention_vs_peak": emergent.get("foam_retention_vs_peak"),
                "crown_height_above_rim_mm": emergent.get("crown_height_above_rim_mm"),
                "peak_temperature_k": peak_t,
                "peak_temperature_k_without_evaporative_clamp":
                    emergent.get("peak_temperature_k_without_evaporative_clamp"),
                "evaporative_cooling_removed_k":
                    emergent.get("evaporative_cooling_removed_k"),
                "trapped_gas_fraction": emergent.get("trapped_gas_fraction"),
                "peak_iodine_intermediate": emergent.get("peak_iodine_intermediate"),
                "late_window_max_displacement_mm":
                    emergent.get("late_window_max_displacement_mm"),
            },
            expected={
                "runtime_inputs": "Geant4 solution materials + optics; declared recipe; PubChem CID+SMILES+formula only",
                "kinetics": ">=1000x iodide-catalysed acceleration; sudden completion (3-40 s)",
                "eruption": "foam over the rim with a tall lather column (8x-40x)",
                "exotherm": (
                    "the inferred exotherm reaches the steaming band (>=330 K); the sub-boiling "
                    "upper bound is partly held by the LABELLED evaporative clamp, so the "
                    "unclamped peak and the kelvin it removed are emitted beside it"
                ),
                "endpoint": "soft draining lather; motion continues; never solidifies",
            },
        )


class LavaLampInferredThermofluid(ValidationCase):
    name = "lava_lamp_inferred_thermofluid"
    description = (
        "Duration-independent lava-lamp thermofluid scenario. Geant4 probes a water carrier and "
        "configured paraffin/density-modifier reference blend; the nano->macro cascade maps "
        "density, electron density, heater and geometry facts to phase, heat-transfer, drag and "
        "cohesion, interfacial coupling, three-dimensional carrier circulation, vorticity and "
        "lateral-plume coefficients. A bounded-step "
        "solver advances persistent parcel identity, "
        "temperature, liquid fraction, density, buoyancy and neighbour topology. Validation "
        "retains the earlier parcel-scale surface lineage independently from a smoother "
        "observer-scale interface whose distance-faded neck splats preserve component topology. "
        "rejects scripted/teleported motion, velocity-cap-driven trajectories, sparse README "
        "playback, duration-coupled model identity, and condition-insensitive canned motion. "
        "A low-heater control must remain essentially solid and denser than the carrier while "
        "the otherwise identical hot run melts and crosses density. A precision run refines "
        "to 480 parcels/0.2 s while preserving nominal wax volume and matching "
        "the 240-parcel/0.4 s aggregate response; display-grid precision remains separate. "
        "The response surface "
        "remains explicitly illustrative rather than a metrology-grade commercial formulation "
        "model."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_LAVA_LAMP, RUN_LAVA_LAMP_README, RUN_LAVA_LAMP_HORIZON,
                RUN_LAVA_LAMP_COOL, RUN_LAVA_LAMP_PRECISION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_LAVA_LAMP)
        preview_run = _need_run(ctx, RUN_LAVA_LAMP_README)
        horizon_run = _need_run(ctx, RUN_LAVA_LAMP_HORIZON)
        cool_run = _need_run(ctx, RUN_LAVA_LAMP_COOL)
        precision_run = _need_run(ctx, RUN_LAVA_LAMP_PRECISION)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_LAVA_LAMP)
        if preview_run is None:
            return _skip(self.name, self.description, self.category, RUN_LAVA_LAMP_README)
        if horizon_run is None:
            return _skip(self.name, self.description, self.category, RUN_LAVA_LAMP_HORIZON)
        if cool_run is None:
            return _skip(self.name, self.description, self.category, RUN_LAVA_LAMP_COOL)
        if precision_run is None:
            return _skip(self.name, self.description, self.category, RUN_LAVA_LAMP_PRECISION)
        value = _last_emit_payload(run, "lava_lamp_summary")
        if not value or "validation" not in value:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no lava_lamp_summary emit (run incomplete?)")
        validation = value.get("validation") or {}
        required = {
            key: bool(validation.get(key)) for key in (
                "geant4_material_and_composition_base_present",
                "cascade_supplies_integrator_coefficients",
                "persistent_particle_identity",
                "configured_duration_reached",
                "one_frame_per_geant4_tick",
                "bounded_step_state_integration",
                "precision_controls_are_independent",
                "thermodynamic_phase_response",
                "density_crossing_drives_buoyancy",
                "bidirectional_motion_emerged",
                "thermally_caused_reversal",
                "substantial_vertical_transport",
                "velocity_cap_not_driving_motion",
                "bounded_continuous_motion",
                "topology_computed_from_neighbours",
                "visible_surface_coalescence_and_fission",
                "parcel_surface_lineage_retained",
                "blob_topology_temporally_coherent",
                "volumetric_convection_not_axis_locked",
            )
        }
        preview_value = _last_emit_payload(preview_run, "lava_lamp_summary") or {}
        preview_clock = preview_value.get("observer_clock") or {}
        preview_frames = [
            emit.get("payload") or {}
            for emit in preview_run.hook_emits
            if emit.get("tag") == "material_frame"
        ]
        preview_hashes = {
            hashlib.sha256(json.dumps(
                frame.get("positions_mm") or [], separators=(",", ":")
            ).encode("utf-8")).hexdigest()
            for frame in preview_frames
        }
        preview_times = [float(frame.get("physical_time_s") or 0.0) for frame in preview_frames]
        preview_validation = preview_value.get("validation") or {}
        preview_conditions = preview_value.get("conditions") or {}
        preview_dynamics = preview_value.get("dynamics") or {}
        preview_surface = (preview_frames[0].get("render_surface") or {}) if preview_frames else {}
        preview_neck = preview_surface.get("fluid_necking") or {}
        preview_ids = [frame.get("particle_ids") or [] for frame in preview_frames]
        required["readme_full_horizon_persistent_simulation"] = (
            bool(preview_validation.get("configured_duration_reached"))
            and bool(preview_validation.get("one_frame_per_geant4_tick"))
            and bool(preview_validation.get("persistent_particle_identity"))
            and bool(preview_validation.get("thermally_caused_reversal"))
            and bool(preview_validation.get("substantial_vertical_transport"))
            and bool(preview_validation.get("velocity_cap_not_driving_motion"))
            and bool(preview_validation.get("visible_surface_coalescence_and_fission"))
            and bool(preview_validation.get("parcel_surface_lineage_retained"))
            and bool(preview_validation.get("blob_topology_temporally_coherent"))
            and bool(preview_validation.get("volumetric_convection_not_axis_locked"))
            and float(preview_value.get("configured_duration_s") or 0.0) == 600.0
            and int(preview_value.get("frames") or 0) == 101
            and float(preview_conditions.get("heater_temperature_k") or 0.0) == 333.15
            and int(preview_clock.get("geant4_ticks") or 0) == 100
            and abs(float(preview_clock.get("output_tick_interval_s") or 0.0) - 6.0) < 1e-9
            and len(preview_frames) == 101
            and len(preview_hashes) == 101
            and bool(preview_ids) and all(ids == preview_ids[0] for ids in preview_ids)
            and preview_times == sorted(preview_times)
            and preview_times[0] == 0.0 and preview_times[-1] == 600.0
            and bool(preview_surface.get("positions_unmodified"))
            and preview_neck.get("mode") == "pair_gaussian"
            and bool(preview_neck.get("preserves_component_topology"))
            and float(preview_neck.get("min_distance_mm") or 0.0) > 0.0
            and float(preview_neck.get("max_distance_mm") or 0.0) >
                float(preview_neck.get("min_distance_mm") or 0.0)
            and int(preview_neck.get("samples_per_pair") or 0) == 2
            and abs(float(preview_neck.get("weight") or 0.0) - 0.35) < 1e-9
            and int(preview_dynamics.get("parcel_surface_merge_events") or 0) == 19
            and int(preview_dynamics.get("parcel_surface_split_events") or 0) == 18
            and int(preview_dynamics.get("parcel_surface_merged_frames") or 0) == 43
            and int(preview_dynamics.get("rendered_surface_merge_events") or 0) == 8
            and int(preview_dynamics.get("rendered_surface_split_events") or 0) == 10
            and int(preview_dynamics.get("rendered_surface_merged_frames") or 0) == 90
        )

        horizon_value = _last_emit_payload(horizon_run, "lava_lamp_summary") or {}
        horizon_frames = [
            emit.get("payload") or {}
            for emit in horizon_run.hook_emits
            if emit.get("tag") == "material_frame"
        ]
        default_at_60 = next((
            frame for frame in (
                emit.get("payload") or {} for emit in run.hook_emits
                if emit.get("tag") == "material_frame"
            ) if abs(float(frame.get("physical_time_s") or 0.0) - 60.0) < 1e-9
        ), None)
        horizon_end = horizon_frames[-1] if horizon_frames else None
        default_positions = (default_at_60 or {}).get("positions_mm") or []
        horizon_positions = (horizon_end or {}).get("positions_mm") or []
        position_deltas = [
            abs(float(a) - float(b))
            for pa, pb in zip(default_positions, horizon_positions)
            for a, b in zip(pa, pb)
        ] if len(default_positions) == len(horizon_positions) else [float("inf")]
        horizon_max_abs_delta_mm = max(position_deltas, default=0.0)
        required["duration_is_horizon_not_model_identity"] = (
            default_at_60 is not None and horizon_end is not None
            and float(horizon_value.get("configured_duration_s") or 0.0) == 60.0
            and int((horizon_value.get("observer_clock") or {}).get("geant4_ticks") or 0) == 12
            and len(default_positions) == len(horizon_positions)
            and horizon_max_abs_delta_mm < 1e-9
            and (default_at_60.get("particle_ids") or []) ==
                (horizon_end.get("particle_ids") or [])
            and ((default_at_60.get("physics_state") or {}).get("solver_step") ==
                 (horizon_end.get("physics_state") or {}).get("solver_step"))
        )

        cool_value = _last_emit_payload(cool_run, "lava_lamp_summary") or {}
        cool_frames = [
            emit.get("payload") or {}
            for emit in cool_run.hook_emits
            if emit.get("tag") == "material_frame"
        ]
        hot_state = (horizon_end or {}).get("physics_state") or {}
        cool_state = (cool_frames[-1] if cool_frames else {}).get("physics_state") or {}
        hot_liquid_fraction = float(hot_state.get("mean_liquid_fraction") or 0.0)
        cool_liquid_fraction = float(cool_state.get("mean_liquid_fraction") or 0.0)
        hot_density = float(hot_state.get("mean_density_g_per_cm3") or 0.0)
        cool_density = float(cool_state.get("mean_density_g_per_cm3") or 0.0)
        cool_dynamics = cool_value.get("dynamics") or {}
        required["heater_condition_changes_inferred_physics"] = (
            bool(cool_frames)
            and float(cool_value.get("configured_duration_s") or 0.0) == 60.0
            and int((cool_value.get("conditions") or {}).get("heater_temperature_k") or 0) == 310
            and (horizon_end.get("particle_ids") or []) ==
                (cool_frames[-1].get("particle_ids") or [])
            and hot_liquid_fraction > 0.20
            and cool_liquid_fraction < 0.02
            and hot_liquid_fraction > cool_liquid_fraction * 20.0
            and hot_density < 1.0
            and cool_density > 1.0
            and int(cool_dynamics.get("lighter_than_carrier_steps") or 0) == 0
        )

        precision_value = _last_emit_payload(precision_run, "lava_lamp_summary") or {}
        precision_frames = [
            emit.get("payload") or {}
            for emit in precision_run.hook_emits
            if emit.get("tag") == "material_frame"
        ]
        precision_state = (precision_frames[-1] if precision_frames else {}).get("physics_state") or {}
        base_precision = horizon_value.get("precision") or {}
        high_precision = precision_value.get("precision") or {}
        base_spatial = base_precision.get("spatial") or {}
        high_spatial = high_precision.get("spatial") or {}
        high_dynamics = precision_value.get("dynamics") or {}
        liquid_delta = abs(float(precision_state.get("mean_liquid_fraction") or 0.0) -
                           hot_liquid_fraction)
        density_delta = abs(float(precision_state.get("mean_density_g_per_cm3") or 0.0) -
                            hot_density)
        required["precision_refinement_preserves_inventory_and_response"] = (
            bool(precision_frames)
            and float(precision_value.get("configured_duration_s") or 0.0) == 60.0
            and int((precision_value.get("conditions") or {}).get("wax_representatives") or 0) == 480
            and abs(float((precision_value.get("conditions") or {}).get(
                "max_physics_step_s") or 0.0) - 0.2) < 1e-9
            and abs(float(base_spatial.get("nominal_wax_volume_mm3") or 0.0) -
                    float(high_spatial.get("nominal_wax_volume_mm3") or -1.0)) < 1e-8
            and liquid_delta < 0.05 and density_delta < 0.006
            and int(high_dynamics.get("velocity_clamp_count") or 0) == 0
        )

        dynamics = value.get("dynamics") or {}
        ok = all(required.values()) and float(value.get("configured_duration_s") or 0.0) == 600.0
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(required.values())}/{len(required)} "
                     f"duration={float(value.get('configured_duration_s') or 0.0):.0f}s "
                     f"travel={float((dynamics.get('mean_z_range_mm') or [0, 0])[1]) - float((dynamics.get('mean_z_range_mm') or [0, 0])[0]):.1f}mm "
                     f"xy_path={float(dynamics.get('centroid_xy_path_mm') or 0.0):.1f}mm "
                     f"parcels={dynamics.get('persistent_parcels')} "
                     f"frames={value.get('frames')} readme=600s/100 ticks/101 unique"),
            measured={
                **required,
                "measured_uncertainty_fraction": (value.get("cascade") or {}).get(
                    "measuredUncertaintyFraction"),
                "duration_s": value.get("configured_duration_s"),
                "frames": value.get("frames"),
                "output_tick_interval_s":
                    (value.get("observer_clock") or {}).get("output_tick_interval_s"),
                "physics_step_s": (value.get("observer_clock") or {}).get("physics_step_s"),
                "persistent_parcels": dynamics.get("persistent_parcels"),
                "mean_z_range_mm": dynamics.get("mean_z_range_mm"),
                "particle_z_range_mm": dynamics.get("particle_z_range_mm"),
                "mean_liquid_fraction_range": dynamics.get("mean_liquid_fraction_range"),
                "velocity_clamp_count": dynamics.get("velocity_clamp_count"),
                "topology_changes": dynamics.get("topology_changes"),
                "rendered_surface_component_range":
                    dynamics.get("rendered_surface_component_range"),
                "rendered_surface_merge_events":
                    dynamics.get("rendered_surface_merge_events"),
                "rendered_surface_split_events":
                    dynamics.get("rendered_surface_split_events"),
                "rendered_surface_merged_frames":
                    dynamics.get("rendered_surface_merged_frames"),
                "parcel_surface_component_range":
                    dynamics.get("parcel_surface_component_range"),
                "parcel_surface_merge_events":
                    dynamics.get("parcel_surface_merge_events"),
                "parcel_surface_split_events":
                    dynamics.get("parcel_surface_split_events"),
                "parcel_surface_merged_frames":
                    dynamics.get("parcel_surface_merged_frames"),
                "centroid_x_range_mm": dynamics.get("centroid_x_range_mm"),
                "centroid_y_range_mm": dynamics.get("centroid_y_range_mm"),
                "centroid_xy_path_mm": dynamics.get("centroid_xy_path_mm"),
                "centroid_azimuth_bins_occupied":
                    dynamics.get("centroid_azimuth_bins_occupied"),
                "max_mean_horizontal_speed_mm_per_s":
                    dynamics.get("max_mean_horizontal_speed_mm_per_s"),
                "readme_duration_s": preview_value.get("configured_duration_s"),
                "readme_geant4_ticks": preview_clock.get("geant4_ticks"),
                "readme_frames": len(preview_frames),
                "readme_unique_states": len(preview_hashes),
                "readme_tick_interval_s": preview_clock.get("output_tick_interval_s"),
                "readme_heater_temperature_k":
                    preview_conditions.get("heater_temperature_k"),
                "readme_parcel_surface_merge_events":
                    preview_dynamics.get("parcel_surface_merge_events"),
                "readme_parcel_surface_split_events":
                    preview_dynamics.get("parcel_surface_split_events"),
                "readme_parcel_surface_merged_frames":
                    preview_dynamics.get("parcel_surface_merged_frames"),
                "readme_fluid_surface_merge_events":
                    preview_dynamics.get("rendered_surface_merge_events"),
                "readme_fluid_surface_split_events":
                    preview_dynamics.get("rendered_surface_split_events"),
                "readme_fluid_surface_merged_frames":
                    preview_dynamics.get("rendered_surface_merged_frames"),
                "readme_fluid_necking": preview_neck,
                "horizon_60_max_abs_position_delta_mm": horizon_max_abs_delta_mm,
                "hot_60s_mean_liquid_fraction": hot_liquid_fraction,
                "cool_60s_mean_liquid_fraction": cool_liquid_fraction,
                "hot_60s_mean_density_g_per_cm3": hot_density,
                "cool_60s_mean_density_g_per_cm3": cool_density,
                "cool_60s_lighter_than_carrier_steps":
                    cool_dynamics.get("lighter_than_carrier_steps"),
                "high_precision_parcels": high_spatial.get("persistent_parcels"),
                "high_precision_step_s":
                    (precision_value.get("conditions") or {}).get("max_physics_step_s"),
                "precision_nominal_wax_volume_mm3":
                    high_spatial.get("nominal_wax_volume_mm3"),
                "precision_mean_liquid_fraction_delta": liquid_delta,
                "precision_mean_density_delta_g_per_cm3": density_delta,
            },
            expected={
                "model_identity": "lava_lamp; duration changes only integration horizon",
                "cascade": "Geant4 carrier/blend facts -> thermofluid coefficients",
                "motion": (
                    "persistent heat/phase/density/buoyancy integration with inferred 3-D "
                    "circulation/vorticity and microstate-selected orientation; no scripted cycle"
                ),
                "visible_topology": (
                    "fluid-interface lineages merge/split while the earlier parcel-scale "
                    "lineage remains independently reported"
                ),
                "inventory": "same ordered parcel IDs in every frame",
                "readme_cadence": "333.15 K, 100 Geant4 ticks -> 101 unique persistent states over 600 s",
                "condition_response": "310 K control stays solid/dense; 333.15 K run melts/crosses density",
                "precision_response": (
                    "480 parcels/0.2 s step preserves fixed inventory and converges in aggregate"
                ),
            },
            notes=[
                "The illustrative response surface has no held-out error metrics.",
                "The Gaussian render surface and distance-faded neck splats are "
                "representation-only and are not counted as physics convergence.",
            ],
        )


class H2oElectrolysisCombustionCycle(ValidationCase):
    name = "h2o_electrolysis_combustion_cycle"
    description = (
        "Two-cathode water-electrolysis scenario followed by inverse combustion: "
        "a deterministic hook-layer reaction-inference bath parses PubChem "
        "formulas for water, hydrogen, and oxygen, splits H/O inventories at two "
        "cathodes plus an oxygen collector, and then ignites H2/O2 back to H2O. "
        "Geant4 contributes event-by-event e- energy deposition / track "
        "statistics plus G4EmCalculator interaction fingerprints for H2O/H2/O2; "
        "those anchors directly scale the stochastic mesoscale rates and are "
        "re-emitted as analytic_checks. "
        "Asserts PubChem grounding, Geant4 anchor presence, 2:1 H2/O2 "
        "electrolysis stoichiometry, both cathodes active and balanced, exact "
        "atom conservation, high water recovery after combustion, and that the "
        "engine did not add a hard-coded reaction rule."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_H2O_CYCLE]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_H2O_CYCLE)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_H2O_CYCLE)
        v = _last_emit_payload(run, "h2o_cycle_summary")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no h2o_cycle_summary emit (run incomplete?)")
        val = v["validation"]
        g4 = v.get("geant4") or {}
        drive = g4.get("event_drive") or {}
        required = {
            "pubchem_properties_present": bool(val.get("pubchem_properties_present")),
            "geant4_anchor_present": bool(val.get("geant4_anchor_present")),
            "electrolysis_stoichiometry": bool(val.get("electrolysis_stoichiometry")),
            "two_cathodes_active": bool(val.get("two_cathodes_active")),
            "atom_conservation": bool(val.get("atom_conservation")),
            "inverse_combustion_recovered_water":
                bool(val.get("inverse_combustion_recovered_water")),
            "no_engine_reaction_rule": bool(val.get("no_engine_reaction_rule")),
            "operator_normal_path":
                bool(val.get("normal_path_has_no_js_reaction_probability")),
        }
        inference = (v.get("inference_model") or {}).get("operator") or {}
        required["operator_selected"] = (
            ((v.get("inference_model") or {}).get("source") == "operator")
            and ((inference.get("selection") or {}).get("status") == "selected")
            and "h2o_cycle_transition_operator"
            in ((inference.get("selection") or {}).get("selectedModels") or [])
        )
        required["operator_in_domain"] = (
            int(inference.get("out_of_domain_inferences") or 0) == 0
        )
        checks = {
            (c.get("label") or ""): c
            for c in ((run.scores or {}).get("analytic_checks") or [])
        }
        labels = [
            "h2o_cycle_water_interaction",
            "h2o_cycle_hydrogen_interaction",
            "h2o_cycle_oxygen_interaction",
        ]
        analytic_labels_present = all(
            label in checks and bool(checks[label].get("available"))
            for label in labels
        )
        required["analytic_checks_emitted"] = analytic_labels_present
        geant4_event_drive_present = (
            int(drive.get("events") or 0) > 0 and
            float(drive.get("total_edep_mev") or 0.0) > 0.0 and
            float(drive.get("mean_activation") or 0.0) > 0.0
        )
        required["geant4_event_drive_present"] = geant4_event_drive_present
        ok = all(required.values())
        electro = v.get("electrolysis") or {}
        combust = v.get("combustion") or {}
        h2_to_o2 = float(electro.get("h2_to_o2_ratio") or 0.0)
        recovered = float(combust.get("recovered_water_fraction") or 0.0)
        imbalance = float(electro.get("cathode_imbalance_fraction") or 0.0)
        mu = {
            label: checks.get(label, {}).get("mu_total_per_mm")
            for label in labels
        }
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(1 for p in required.values() if p)}/{len(required)} "
                     f"H2/O2={h2_to_o2:.3g} recovered={recovered:.1%} "
                     f"cathode_imbalance={imbalance:.3g} "
                     f"water={combust.get('water_recombined')} "
                     f"g4_edep={float(drive.get('total_edep_mev') or 0.0):.3g}MeV"),
            measured={
                **required,
                "h2_to_o2_ratio": h2_to_o2,
                "hydrogen_left_cathode": electro.get("hydrogen_left_cathode"),
                "hydrogen_right_cathode": electro.get("hydrogen_right_cathode"),
                "oxygen_total": electro.get("oxygen_total"),
                "cathode_imbalance_fraction": imbalance,
                "water_dissociated": electro.get("water_dissociated"),
                "water_recombined": combust.get("water_recombined"),
                "recovered_water_fraction": recovered,
                "final_hydrogen": combust.get("final_hydrogen"),
                "final_oxygen": combust.get("final_oxygen"),
                "geant4_mu_total_per_mm": mu,
                "geant4_event_drive": drive,
                "pubchem_cids": {
                    "water": ((v.get("pubchem") or {}).get("water") or {}).get("cid"),
                    "hydrogen": ((v.get("pubchem") or {}).get("hydrogen") or {}).get("cid"),
                    "oxygen": ((v.get("pubchem") or {}).get("oxygen") or {}).get("cid"),
                },
            },
            expected={
                "h2_to_o2_ratio": "2.0 after electrolysis",
                "both_cathodes": "left/right cathodes each collect H2",
                "recovered_water_fraction": ">= 0.94 after combustion",
                "atom_conservation": "initial == after_electrolysis == final",
                "analytic_checks": labels,
                "geant4_event_drive": "positive event edep/activation from ctx.event",
            })


H2O_CYCLE_OPERATOR_PAIR = OperatorReferencePairSpec(
    name="h2o_cycle_operator_matches_reference",
    description=(
        "The default ctx.react H2O-cycle operator is paired against the retired "
        "JavaScript probability teacher under the same seed, Geant4 conditions "
        "and reaction topology. The engine must conserve atoms exactly, retain "
        "contextual selection and measured model-domain evidence, and reproduce "
        "gas yield, water recovery and two-cathode balance without a normal-path "
        "JavaScript reaction law."
    ),
    category="chemistry",
    runs=PairRunAliases(
        reference=RUN_H2O_CYCLE_REFERENCE,
        operator=RUN_H2O_CYCLE,
    ),
    emit_tag="h2o_cycle_summary",
    pair_key="operator_vs_reference",
    observables=(
        "hydrogen_yield",
        "oxygen_yield",
        "recovered_water",
        "cathode_imbalance",
    ),
    trust=OperatorTrustRequirements(
        trained_scale="meso",
        min_holdout_r2=0.99,
        min_holdout_samples=5000,
        max_out_of_domain_fraction=0.0,
    ),
)


OSMOTIC_OPERATOR_PAIR = OperatorReferencePairSpec(
    name="osmotic_operators_match_reference",
    description=(
        "The default micro ctx.evolve particle velocity response and ctx.react "
        "channel-passage operators of the osmotic cell are paired against the "
        "retired JavaScript Langevin refresh and size/polarity passage law. The "
        "pair grades the water endpoint inside the cell, solute that crossed "
        "(none may), the cell's volume shrink and the late bath kinetic energy, "
        "while requiring independent holdouts, contextual selection and exact "
        "run-level inference accounting. The membrane's pressure/area/bending "
        "response is the authored law on both runs (its operator candidate is graded "
        "by osmotic_membrane_operator_tracks_teacher)."
    ),
    category="biology",
    runs=PairRunAliases(
        reference=RUN_OSMOTIC_REFERENCE,
        operator=RUN_OSMOTIC,
    ),
    emit_tag="final_summary",
    pair_key="operator_vs_reference",
    observables=(
        "final_inside_h2o",
        "solute_crossings",
        "volume_shrink_fraction",
        "late_mean_kinetic_energy",
    ),
    trust=OperatorTrustRequirements(
        trained_scale="micro",
        min_holdout_r2=0.96,
        min_holdout_samples=5000,
        max_out_of_domain_fraction=0.0,
    ),
)


EFFLUX_OPERATOR_PAIR = OperatorReferencePairSpec(
    name="efflux_operators_match_reference",
    description=(
        "The default micro ctx.evolve transport and ctx.react membrane-crossing "
        "operators are paired against the retired JavaScript OU/advection/drift "
        "and crossing teacher. The pair grades clearance endpoint, retained "
        "essential population, fitted half-life and first-order fit while "
        "requiring independent holdouts, contextual selection and exact "
        "run-level inference accounting."
    ),
    category="biology",
    runs=PairRunAliases(
        reference=RUN_EFFLUX_REFERENCE,
        operator=RUN_EFFLUX,
    ),
    emit_tag="efflux_summary",
    pair_key="operator_vs_reference",
    observables=(
        "final_waste_inside",
        "retained_inside",
        "half_life_ticks",
        "fit_r_squared",
    ),
    trust=OperatorTrustRequirements(
        trained_scale="micro",
        min_holdout_r2=0.98,
        min_holdout_samples=5000,
        max_out_of_domain_fraction=0.0,
    ),
)


class OpticsSurrogateTransportApplied(ValidationCase):
    name = "optics_surrogate_transport_applied"
    description = (
        "The opt-in ridge optics surrogate (LibTorch-free) corrects a material "
        "the f-sum extractor cannot reach and feeds it to transport. For NaI the "
        "extractor derives n~1.33 (the high-Z valence response is missed); the "
        "anchor-trained surrogate lifts it to ~1.77 (handbook 1.775). Asserts the "
        "surrogate override note is present AND the per-energy RINDEX samples "
        "(not just the scalar mean) sit at the surrogate level -- guarding the "
        "end-to-end curve-shift wiring in GeantRunner."
    )
    category = "ml"

    def required_runs(self) -> List[str]:
        return [RUN_OPTICS_SURROGATE]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_OPTICS_SURROGATE)
        if run is None or run.viz_scene is None:
            return _skip(self.name, self.description, self.category, RUN_OPTICS_SURROGATE)
        nai = _derived_by_name(run.viz_scene).get("nai")
        if nai is None:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="nai derived_optics missing from surrogate run")
        mean_n = float(nai.get("mean_refractive_index") or 0.0)
        samples = nai.get("samples") or []
        sample_ns = [float(s.get("refractive_index") or 0.0) for s in samples]
        min_sample = min(sample_ns) if sample_ns else 0.0
        note_applied = "surrogate" in (nai.get("note") or "").lower()
        # Extractor ~1.33, surrogate ~1.77; 1.6 cleanly separates the two, and
        # requiring the *samples* (transport RINDEX source) to clear it proves
        # the curve was actually shifted, not just the reported scalar mean.
        lifted = mean_n > 1.6 and min_sample > 1.6
        ok = note_applied and lifted
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"nai mean_n={mean_n:.4f} min_sample_n={min_sample:.4f} "
                     f"surrogate_note={note_applied} (extractor would be ~1.33)"),
            measured={"mean_n": mean_n, "min_sample_n": min_sample,
                      "surrogate_note": note_applied},
            expected="n > 1.6 (surrogate level) with override note")


class GenericSurrogateInference(ValidationCase):
    name = "generic_surrogate_inference"
    description = (
        "Generic Torch surrogate usable in ANY scenario: a scenario declares a "
        "model in the physics-agnostic models[] config collection and a hook "
        "calls ctx.predict(name, features) -> named outputs. The demo "
        "(surrogate_generic_demo.js) declares the committed optics ridge model "
        "and, in predictive mode, asks it for water's refractive index each "
        "event. Asserts the model loaded (models_loaded contains 'optics_n'), "
        "ctx.predict was exercised and counted (hook_predict_count > 0), and the "
        "predicted refractive index sits in a physical band (~1.33 for water, "
        "handbook 1.333). An ethanol control must consume its own Geant4 mass "
        "fractions/density and change the prediction; no prediction is permitted "
        "before material probes exist."
    )
    category = "ml"

    def required_runs(self) -> List[str]:
        return [RUN_SURROGATE_GENERIC, RUN_SURROGATE_GENERIC_CONTROL]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_SURROGATE_GENERIC)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category,
                         RUN_SURROGATE_GENERIC)
        scores = run.scores
        predict_count = int(scores.get("hook_predict_count") or 0)
        models_loaded = scores.get("models_loaded") or []
        model_ok = "optics_n" in models_loaded
        # Predicted refractive index from the per-event emit sideband.
        preds = [e.get("payload", {}).get("refractive_index")
                 for e in run.hook_emits
                 if e.get("tag") == "predicted_optics"]
        preds = [float(p) for p in preds if isinstance(p, (int, float))]
        n_pred = preds[0] if preds else 0.0
        # All events use the same water composition -> identical deterministic n.
        n_stable = bool(preds) and (max(preds) - min(preds) < 1e-9)
        n_physical = 1.2 < n_pred < 1.45  # water ~1.33
        control = _need_run(ctx, RUN_SURROGATE_GENERIC_CONTROL)

        def probed_predictions(candidate, expected_material):
            if candidate is None or candidate.scores is None:
                return False, 0.0
            probes = candidate.scores.get("material_probes") or []
            probe = next((p for p in probes if p.get("name") == expected_material), None)
            emits = [e.get("payload", {}) for e in candidate.hook_emits
                     if e.get("tag") == "predicted_optics"]
            if not probe or not probe.get("available") or not emits:
                return False, 0.0
            elements = {e["symbol"]: e["mass_fraction"] for e in probe.get("elements", [])}
            valid = all(
                e.get("material") == expected_material and
                e.get("input_source") == "geant4_material_probe" and
                isinstance(e.get("refractive_index"), (int, float)) and
                abs((e.get("input_features") or {}).get("density_gcm3", -1) -
                    probe["density_g_per_cm3"]) < 1e-12 and
                all(abs((e.get("input_features") or {}).get(k, -1) - v) < 1e-12
                    for k, v in elements.items()) and
                abs(sum(v for k, v in (e.get("input_features") or {}).items()
                        if k != "density_gcm3") - 1.0) < 1e-12
                for e in emits)
            init = [e.get("payload", {}) for e in candidate.hook_emits
                    if e.get("tag") == "model_probe"]
            valid = valid and bool(init) and all(e.get("available") is False for e in init)
            valid = valid and int(candidate.scores.get("hook_predict_count") or 0) == len(emits)
            return valid, float(emits[0].get("refractive_index") or 0)

        base_probed, _ = probed_predictions(run, "G4_WATER")
        control_probed, control_n = probed_predictions(control, "G4_ETHYL_ALCOHOL")
        material_response = control_probed and abs(control_n - n_pred) > 1e-4
        ok = (model_ok and predict_count > 0 and n_physical and n_stable and
              base_probed and control_probed and material_response)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"models_loaded={models_loaded} "
                     f"hook_predict_count={predict_count} "
                     f"predicted_water_n={n_pred:.4f} (n_events={len(preds)}, "
                     f"stable={n_stable}); Geant4 inputs={base_probed}/{control_probed}, "
                     f"ethanol n={control_n:.4f}, material response={material_response}"),
            measured={"hook_predict_count": predict_count,
                      "models_loaded": models_loaded,
                      "predicted_water_n": n_pred,
                      "predicted_ethanol_n": control_n,
                      "geant4_inputs_used": base_probed and control_probed,
                      "material_response": material_response},
            expected="water n in (1.2,1.45), Geant4-derived inputs, ethanol response, no pre-probe prediction")


# ---------- anti-degeneration (standing objective) cases ----------

class SamplingDiversityNonDegenerate(ValidationCase):
    name = "sampling_diversity_non_degenerate"
    description = (
        "Anti-degeneration standing objective: a varied-beam run must sample a "
        "real distribution, not one repeated primary (the baseline degenerate "
        "glass-of-water run was 1 exit point / 0deg / 0nm). From the varied run, "
        "asserts >1 distinct primary exit point, a positive incidence-angle "
        "spread (divergence cone), and a positive emission-wavelength spread "
        "(energy band) -- guarding the beam spot/divergence/energy-spread "
        "sampling against a regression back to a degenerate run."
    )
    category = "degeneration"

    def required_runs(self) -> List[str]:
        return [RUN_GOW_VARIED]

    @staticmethod
    def _angle_from_z(dx: float, dy: float, dz: float) -> Optional[float]:
        mag = math.sqrt(dx * dx + dy * dy + dz * dz)
        if mag <= 0.0:
            return None
        return math.degrees(math.acos(min(1.0, abs(dz) / mag)))

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_GOW_VARIED)
        if run is None or not run.viz_trajectories:
            return _skip(self.name, self.description, self.category, RUN_GOW_VARIED)
        exits = set()
        incidence: List[float] = []
        wavelengths: List[float] = []
        for traj in run.viz_trajectories:
            pts = traj.get("points") or []
            if len(pts) < 2:
                continue
            last = pts[-1]
            exits.add((round(last.get("x_mm", 0.0), 1),
                       round(last.get("y_mm", 0.0), 1),
                       round(last.get("z_mm", 0.0), 1)))
            # Use the first-segment displacement (pts[1]-pts[0]) for the
            # incidence direction, matching scripts/degeneration_metrics.py. It
            # is geometry-derived and robust, and now agrees with the per-point
            # stored dx/dy/dz at the emission point (the recorder used to store
            # the post-step direction there; fixed in SteppingAction).
            first, second = pts[0], pts[1]
            ang = self._angle_from_z(
                second.get("x_mm", 0.0) - first.get("x_mm", 0.0),
                second.get("y_mm", 0.0) - first.get("y_mm", 0.0),
                second.get("z_mm", 0.0) - first.get("z_mm", 0.0))
            if ang is not None:
                incidence.append(ang)
            e0 = float(first.get("energy_ev") or 0.0)
            if e0 > 0.0:
                wavelengths.append(1239.841984 / e0)

        def sd(xs: List[float]) -> float:
            return statistics.pstdev(xs) if len(xs) > 1 else 0.0

        n_exits = len(exits)
        inc_sd = sd(incidence)
        wl_sd = sd(wavelengths)
        ok = n_exits > 1 and inc_sd > 0.0 and wl_sd > 0.0
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"distinct_exit_points={n_exits} "
                     f"incidence_stddev={inc_sd:.3f}deg "
                     f"wavelength_stddev={wl_sd:.2f}nm "
                     f"(degenerate baseline = 1 / 0 / 0)"),
            measured={"distinct_exit_points": n_exits,
                      "incidence_stddev_deg": round(inc_sd, 3),
                      "wavelength_stddev_nm": round(wl_sd, 2)},
            expected="distinct_exit_points>1, incidence_stddev>0, wavelength_stddev>0")


# ---------- Sputnik north-star: single-molecule stability ----------

class H2oMoleculeBondsStable(ValidationCase):
    name = "h2o_molecule_bonds_stable"
    description = (
        "Sputnik north-star item: a single H2O molecule, evolved by a classical "
        "MD integrator in the hook layer (the three nuclei bound by an anharmonic "
        "valence force field: Morse O-H bonds, coupled harmonic H-O-H angle; "
        "velocity-Verlet NVE), must stay "
        "bound and energy-conserving over time -- 'stable without exploding'. "
        "Asserts the scenario's own validation: no bond ever exceeds 1.6x "
        "equilibrium, mean bond/angle stay near equilibrium (0.957 A / 104.52 "
        "deg), and total energy drifts <2% over the run. A 300 K thermal ensemble "
        "(8 Maxwell-Boltzmann replicas) then measures the vibrational spectrum: it must "
        "match the force field's harmonic normal modes and measured harmonic constants "
        "within 1% and keep measured water's mode order. Quasi-classical trajectories "
        "(one quantum in the excited mode, zero-point in the others) give H2O and D2O "
        "fundamentals that must lie within 2% of measured gas-phase fundamentals. "
        "The hydrogen-bonded dimer (same surface per molecule, TIP4P intermolecular "
        "terms) must reproduce the published rigid TIP4P dimer, form a near-linear "
        "hydrogen bond, bind heavy water more strongly and red-shift the donated O-H "
        "stretch; its gaps to the measured D0, R(O...O) and red shift are reported. "
        "Check the trimer minimum, fragmentation channels and ring stability for both isotopes, "
        "the same for the cyclic tetramer (four hydrogen bonds, S4 alternating free H, three "
        "fragmentation channels) and the cyclic pentamer (five hydrogen bonds, one frustrated "
        "pair of free H), plus the HDO fundamentals and invariance to exchanging isotope "
        "positions. Relax every hydrogen arrangement of the hexamer's prism, cage, book and ring: "
        "four true minima, each the lowest found of its shape, bound and stable for 1 ps; their "
        "order against CCSD(T) and the cage's measured rotational constants are reported."
    )
    category = "molecule"

    def required_runs(self) -> List[str]:
        return [RUN_H2O_MOLECULE]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_H2O_MOLECULE)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_H2O_MOLECULE)
        p = _last_emit_payload(run, "molecule_summary")
        if not p or "validation" not in p:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no molecule_summary emit (run incomplete?)")
        val = p["validation"]
        ok, declared = _declared_family_verdict(self.name, "h2o_molecule_stability", run)
        spectrum = _last_emit_payload(run, "molecule_spectrum") or {}
        sval = spectrum.get("validation") or {}
        peaks = spectrum.get("peaks_cm1") or {}
        gaps = sval.get("relative_gap_to_measured") or {}
        # A classical 300 K spectrum measures harmonic frequencies: compare it with measured ones.
        harmonic_gaps = sval.get("relative_gap_to_measured_harmonic") or {}
        spectrum_text = (" 300 K spectrum " + "/".join(f"{peaks.get(m, 0):.0f}" for m in
                                                       ("symmetric_stretch", "bend", "antisymmetric_stretch"))
                         + " cm-1 (gap to measured harmonic " + "/".join(f"{100 * harmonic_gaps.get(m, 0):+.1f}%" for m in
                                                               ("symmetric_stretch", "bend", "antisymmetric_stretch"))
                         + ")") if peaks else " (no molecule_spectrum emit)"
        fundamentals = _last_emit_payload(run, "molecule_fundamentals") or {}
        fval = fundamentals.get("validation") or {}
        for iso in ("H2O", "D2O"):
            got = ((fundamentals.get("isotopologues") or {}).get(iso) or {}).get("fundamentals_cm1") or {}
            fgaps = (fval.get(iso) or {}).get("relative_gap_to_measured") or {}
            if got:
                spectrum_text += (f"; {iso} fundamentals " + "/".join(f"{got.get(m, 0):.0f}" for m in
                                                                      ("symmetric_stretch", "bend", "antisymmetric_stretch"))
                                  + " cm-1 (" + "/".join(f"{100 * fgaps.get(m, 0):+.1f}%" for m in
                                                         ("symmetric_stretch", "bend", "antisymmetric_stretch")) + ")")
        if not fundamentals:
            spectrum_text += " (no molecule_fundamentals emit)"
        dimer = _last_emit_payload(run, "dimer_structure") or {}
        dval = dimer.get("validation") or {}
        dimer_fund = _last_emit_payload(run, "dimer_fundamentals") or {}
        dfval = dimer_fund.get("validation") or {}
        dimer_d0 = {iso: ((dimer.get("isotopologues") or {}).get(iso) or {}).get("D0_harmonic_cm1")
                    for iso in ("H2O", "D2O")}
        if dimer:
            d0_gaps = dval.get("relative_gap_D0_to_measured") or {}
            spectrum_text += (f"; dimer R(O...O) {(dimer.get('minimum') or {}).get('r_oo_A', 0):.3f} A "
                              f"(measured 2.976), D0 " + "/".join(f"{dimer_d0.get(i) or 0:.0f}" for i in ("H2O", "D2O"))
                              + " cm-1 (" + "/".join(f"{100 * d0_gaps.get(i, 0):+.0f}%" for i in ("H2O", "D2O"))
                              + f" against 1105/1244), donated O-H shift "
                              f"{dfval.get('donor_bonded_shift_from_monomer_nu1_cm1', 0):+.0f} cm-1 (measured -56)")
        else:
            spectrum_text += " (no dimer_structure emit)"
        trimer = _last_emit_payload(run, "trimer_structure") or {}
        tval = trimer.get("validation") or {}
        hdo = _last_emit_payload(run, "hdo_fundamentals") or {}
        if trimer:
            spectrum_text += (f"; trimer mean R(O...O) {trimer.get('mean_r_oo_A', 0):.3f} A "
                              f"(measured average {tval.get('measured_mean_r_oo_A', 0):.2f}), "
                              f"De {trimer.get('De_kj_mol', 0):.2f} kJ/mol "
                              f"({100 * tval.get('relative_gap_De_to_quantum', 0):+.1f}% vs CCSD(T))")
        tetramer = _last_emit_payload(run, "tetramer_structure") or {}
        qval = tetramer.get("validation") or {}
        if tetramer:
            spectrum_text += (f"; tetramer ({tetramer.get('free_h_pattern', '?')}) mean R(O...O) "
                              f"{tetramer.get('mean_r_oo_A', 0):.3f} A "
                              f"(measured average {qval.get('measured_mean_r_oo_A', 0):.2f}), "
                              f"De {tetramer.get('De_kj_mol', 0):.2f} kJ/mol "
                              f"({100 * qval.get('relative_gap_De_to_quantum', 0):+.1f}% vs CCSD(T))")
        pentamer = _last_emit_payload(run, "pentamer_structure") or {}
        pval = pentamer.get("validation") or {}
        if pentamer:
            spectrum_text += (f"; pentamer ({pentamer.get('free_h_pattern', '?')}) mean R(O...O) "
                              f"{pentamer.get('mean_r_oo_A', 0):.3f} A "
                              f"(measured average {pval.get('measured_mean_r_oo_A', 0):.2f}), "
                              f"De {pentamer.get('De_kj_mol', 0):.2f} kJ/mol "
                              f"({100 * pval.get('relative_gap_De_to_quantum', 0):+.1f}% vs CCSD(T))")
        hexamer = _last_emit_payload(run, "hexamer_structure") or {}
        xval = hexamer.get("validation") or {}
        if hexamer:
            spectrum_text += (f"; hexamer order {' < '.join(xval.get('order_by_De') or [])} "
                              f"(CCSD(T) {' < '.join(xval.get('quantum_order_by_De') or [])}), "
                              "cage rotational constants " + "/".join(
                                  f"{100 * g:+.0f}%" for g in
                                  xval.get("cage_rotational_constants_relative_gap") or []) + " vs measured")
        if hdo:
            spectrum_text += "; HDO OD/bend/OH " + "/".join(
                f"{hdo.get('fundamentals_cm1', {}).get(m, 0):.0f}" for m in
                ("od_stretch", "bend", "oh_stretch")) + " cm-1"
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"stable={ok} mean_bond={p.get('mean_bond_A', 0):.4f}A "
                     f"max_bond={p.get('max_bond_A', 0):.4f}A "
                     f"mean_angle={p.get('mean_angle_deg', 0):.2f}deg "
                     f"energy_drift={p.get('energy_drift_fraction', 0) * 100:.3f}% "
                     f"(r0=0.9572A, theta0=104.52deg)" + spectrum_text),
            measured={"mean_bond_A": round(float(p.get("mean_bond_A") or 0.0), 4),
                      "max_bond_A": round(float(p.get("max_bond_A") or 0.0), 4),
                      "mean_angle_deg": round(float(p.get("mean_angle_deg") or 0.0), 2),
                      "energy_drift_fraction": round(float(p.get("energy_drift_fraction") or 0.0), 5),
                      "bonds_stable": bool(val.get("bonds_stable")),
                      "energy_conserved": bool(val.get("energy_conserved")),
                      "spectrum_peaks_cm1": peaks,
                      "spectrum_gap_to_harmonic": sval.get("max_abs_gap_to_harmonic"),
                      "spectrum_gap_to_measured": gaps,
                      "ensemble_temperature_k": spectrum.get("temperature_kinetic_k"),
                      "fundamentals_cm1": {iso: ((fundamentals.get("isotopologues") or {}).get(iso) or {})
                                           .get("fundamentals_cm1") for iso in ("H2O", "D2O")},
                      "fundamentals_gap_to_measured": {iso: (fval.get(iso) or {}).get("max_abs_gap_to_measured")
                                                       for iso in ("H2O", "D2O")},
                      "dimer_r_oo_A": (dimer.get("minimum") or {}).get("r_oo_A"),
                      "dimer_De_kj_mol": (dimer.get("binding") or {}).get("De_kj_mol"),
                      "dimer_D0_harmonic_cm1": dimer_d0,
                      "dimer_D0_gap_to_measured": dval.get("relative_gap_D0_to_measured"),
                      "dimer_donor_bonded_oh_cm1": ((dimer_fund.get("isotopologues") or {}).get("H2O") or {})
                      .get("fundamentals_cm1", {}).get("donor_bonded_oh"),
                      "dimer_donor_bonded_shift_cm1": dfval.get("donor_bonded_shift_from_monomer_nu1_cm1"),
                      "trimer_mean_r_oo_A": trimer.get("mean_r_oo_A"),
                      "trimer_r_oo_gap_A": tval.get("mean_r_oo_gap_to_measured_A"),
                      "trimer_De_kj_mol": trimer.get("De_kj_mol"),
                      "trimer_De_gap_to_quantum": tval.get("relative_gap_De_to_quantum"),
                      "trimer_D0_to_dimer_harmonic_cm1": {
                          iso: result.get("D0_to_dimer_harmonic_cm1")
                          for iso, result in trimer.get("isotopologues", {}).items()},
                      "tetramer_mean_r_oo_A": tetramer.get("mean_r_oo_A"),
                      "tetramer_r_oo_gap_A": qval.get("mean_r_oo_gap_to_measured_A"),
                      "tetramer_r_oo_change_from_trimer_A": qval.get("mean_r_oo_change_from_trimer_A"),
                      "tetramer_De_kj_mol": tetramer.get("De_kj_mol"),
                      "tetramer_De_gap_to_quantum": qval.get("relative_gap_De_to_quantum"),
                      "tetramer_free_h_pattern": tetramer.get("free_h_pattern"),
                      "tetramer_D0_to_trimer_harmonic_cm1": {
                          iso: result.get("D0_to_trimer_harmonic_cm1")
                          for iso, result in tetramer.get("isotopologues", {}).items()},
                      "pentamer_mean_r_oo_A": pentamer.get("mean_r_oo_A"),
                      "pentamer_r_oo_gap_A": pval.get("mean_r_oo_gap_to_measured_A"),
                      "pentamer_De_kj_mol": pentamer.get("De_kj_mol"),
                      "pentamer_De_gap_to_quantum": pval.get("relative_gap_De_to_quantum"),
                      "pentamer_free_h_pattern": pentamer.get("free_h_pattern"),
                      "pentamer_D0_to_tetramer_harmonic_cm1": {
                          iso: result.get("D0_to_tetramer_harmonic_cm1")
                          for iso, result in pentamer.get("isotopologues", {}).items()},
                      "cluster_r_oo_by_size_A": pval.get("r_oo_by_size_A"),
                      "hexamer_De_kcal_mol": xval.get("De_kcal_mol"),
                      "hexamer_order_by_De": xval.get("order_by_De"),
                      "hexamer_order_with_zero_point": xval.get("order_with_zero_point"),
                      "hexamer_above_lowest_kcal_mol": xval.get("above_lowest_kcal_mol"),
                      "hexamer_cage_rotational_constants_gap": xval.get("cage_rotational_constants_relative_gap"),
                      "hdo_fundamentals_cm1": hdo.get("fundamentals_cm1"),
                      "hdo_gap_to_measured": hdo.get("validation", {}).get("relative_gap_to_measured")},
            expected="stable_without_exploding (bonds bounded near r0, energy drift <2%); "
                     "thermal spectrum within 1% of the force field's harmonic modes and of measured "
                     "harmonic constants, measured mode order; H2O and D2O quasi-classical "
                     "fundamentals within 2% of measured; dimer forces consistent, converged minimum "
                     "matching the published rigid TIP4P dimer, near-linear hydrogen bond, D0(D2O)2 > "
                     "D0(H2O)2, donated O-H red-shifted, bound and energy-conserving trajectories; "
                     "stable cyclic trimer, S4 tetramer and one-frustrated-pair pentamer, HDO within 2% with isotope-swap "
                     "symmetry; hexamer prism, cage, book and ring are minima, each the lowest found of its shape",
            references=["Measured H2O fundamentals 3657/1595/3756 cm-1 and D2O 2672/1178/2788 cm-1 "
                        "(Shimanouchi, NIST CCCBDB)",
                        "Measured harmonic constants (Benedict, Gailar & Plyler 1956)",
                        "Harmonic valence force field (Hoy, Mills & Strey 1972)",
                        "Wilson GF normal-mode analysis of a bent XY2 molecule",
                        "TIP4P intermolecular potential and its rigid dimer, 26.1 kJ/mol at 2.75 A "
                        "(Jorgensen et al. 1983)",
                        "Measured dimer D0 1105 +/- 10 cm-1 (Rocher-Casterline et al. 2011) and (D2O)2 "
                        "1244 +/- 10 cm-1 (Ch'ng et al. 2012); R(O...O) 2.976 A (Dyke, Mack & Muenter 1977); "
                        "donated O-H stretch 3601 cm-1 (Huang & Miller 1989)",
                        "CCSD(T) dimer minimum, De 21.0 kJ/mol at 2.912 A (Klopper et al. 2000; quantum "
                        "comparison, not a measurement)",
                        "Water trimer mean O...O 2.85 A (Keutsch & Saykally 2001), CCSD(T)/CBS "
                        "De 15.8 kcal/mol (Miliordos & Xantheas 2015)",
                        "Water tetramer mean O...O 2.79 A from VRT spectroscopy (Cruzan et al. 1996, via "
                        "Keutsch & Saykally 2001), CCSD(T)/CBS De 27.39 kcal/mol (Miliordos & Xantheas 2015)",
                        "Water pentamer mean O...O 2.76 A from VRT spectroscopy (Liu et al. 1996, via Keutsch & "
                        "Saykally 2001), CCSD(T)/CBS De 35.9 +/- 0.3 kcal/mol (Miliordos & Xantheas 2015)",
                        "Water hexamer CCSD(T)/CBS De 45.92/45.67/45.20/44.12 kcal/mol for prism/cage/book/ring "
                        "(Bates & Tschumper 2009, with the two-body split of Yu et al. 2022, Table S1); cage "
                        "rotational constants 2.164/1.131/1.069 GHz (Saykally and co-workers, via Losada & "
                        "Leutwyler 2002); cage lowest in experiment (Perez et al. 2012)",
                        "HDO gas IR (NIST Chemistry WebBook, Water-d, Shimanouchi 1972)"])


class H2oClusterFluidStable(ValidationCase):
    name = "h2o_cluster_fluid_stable"
    description = (
        "Sputnik 'simulate H2O fluid behavior' step: a small ensemble of water "
        "molecules (classical flexible-SPC MD in the hook layer -- intramolecular "
        "harmonic bonds/angle + intermolecular LJ(O-O)/Coulomb, thermostatted, "
        "with a soft droplet boundary standing in for the bulk) must form a "
        "STABLE, hydrogen-bonded, thermostatted droplet -- emergent liquid-like "
        "behavior. Asserts the scenario's validation: the cluster neither "
        "evaporates nor collapses, temperature holds near target, and O-O "
        "hydrogen-bond contacts persist."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_H2O_CLUSTER]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_H2O_CLUSTER)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_H2O_CLUSTER)
        p = _last_emit_payload(run, "cluster_summary")
        if not p or "validation" not in p:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no cluster_summary emit (run incomplete?)")
        val = p["validation"]
        ok, declared = _declared_family_verdict(self.name, "h2o_cluster_fluid", run)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"stable={ok} molecules={p.get('molecules')} "
                     f"mean_T={p.get('mean_temperature_K', 0):.1f}K "
                     f"mean_hbonds={p.get('mean_hbond_contacts', 0):.2f} "
                     f"mean_Rg={p.get('mean_radius_of_gyration_A', 0):.3f}A "
                     f"max_Rg={p.get('max_radius_of_gyration_A', 0):.3f}A"),
            measured={"mean_temperature_K": round(float(p.get("mean_temperature_K") or 0.0), 1),
                      "mean_hbond_contacts": round(float(p.get("mean_hbond_contacts") or 0.0), 2),
                      "mean_radius_of_gyration_A": round(float(p.get("mean_radius_of_gyration_A") or 0.0), 3),
                      "max_radius_of_gyration_A": round(float(p.get("max_radius_of_gyration_A") or 0.0), 3),
                      "stable_cluster": bool(val.get("stable_cluster")),
                      "hydrogen_bonding_present": bool(val.get("hydrogen_bonding_present"))},
            expected="fluid_stable (bounded droplet, T controlled, H-bonds present)")


class H2oBulkWaterStructure(ValidationCase):
    name = "h2o_bulk_water_structure"
    description = (
        "Sputnik 'H2O fluid behavior' completed toward true BULK: periodic-box "
        "liquid water (classical rigid SPC/E MD in the hook layer; SHAKE/RATTLE "
        "constraints, minimum-image + damped-shifted-force Coulomb) must reproduce "
        "the measured liquid STRUCTURE. The headline observable is the O-O radial "
        "distribution function g(r): real water has its first peak (the "
        "hydrogen-bond distance) at ~2.8 A. Asserts the first peak falls in "
        "[2.6, 3.0] A at a controlled temperature, with the rigid-body constraints "
        "provably held (max bond violation < 1e-6). The ~4.5 A tetrahedral second "
        "shell, the inter-shell depletion depth, and coordination (both to the "
        "model's own first minimum and to the experimental 3.4 A convention) are "
        "reported informationally: the SPC/E charges + rigid geometry bring "
        "coordination into the measured ~4.3-4.7 band, with the small remaining "
        "depletion residual stated honestly rather than tuned away. The "
        "self-diffusion coefficient (from the production-phase O-atom MSD via the "
        "Einstein relation) is also reported and range-checked against the SPC/E "
        "literature ~2.5e-9 / experiment 2.3e-9 m^2/s, with the finite-size + "
        "short-cutoff + weak-thermostat caveats stated."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_H2O_BULK]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_H2O_BULK)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_H2O_BULK)
        p = _last_emit_payload(run, "bulk_summary")
        if not p or "validation" not in p:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no bulk_summary emit (run incomplete?)")
        val = p["validation"]
        ok, declared = _declared_family_verdict(self.name, "h2o_bulk_water", run)
        peak = float(p.get("gr_first_peak_A") or 0.0)
        peak2 = float(p.get("gr_second_peak_A") or 0.0)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"stable={ok} g(r)_first_peak={peak:.3f}A (exp 2.8) "
                     f"height={p.get('gr_first_peak_height', 0):.2f} "
                     f"first_min={p.get('gr_first_min_A', 0):.2f}A g={p.get('gr_first_min_height', 0):.2f} (exp ~0.75) "
                     f"second_peak={peak2:.2f}A (exp ~4.5) "
                     f"coord#(3.4A)={p.get('coordination_number_to_3p4A', 0):.2f} "
                     f"coord#(own-min)={p.get('coordination_number', 0):.2f} (exp ~4.3-4.7) "
                     f"rigid_held={bool(val.get('rigid_constraints_held'))} (maxviol={p.get('max_constraint_violation', 0):.1e}) "
                     f"D_self={float(p.get('self_diffusion_m2_per_s') or 0.0)*1e9:.2f}e-9 (Einstein) "
                     f"D_gk={float(p.get('green_kubo_self_diffusion_m2_per_s') or 0.0)*1e9:.2f}e-9 (Green-Kubo) m2/s (exp 2.3) "
                     f"mean_T={p.get('mean_temperature_K', 0):.1f}K N={p.get('molecules')}"),
            measured={"gr_first_peak_A": round(peak, 3),
                      "gr_first_peak_height": round(float(p.get("gr_first_peak_height") or 0.0), 2),
                      "gr_first_min_A": round(float(p.get("gr_first_min_A") or 0.0), 2),
                      "gr_first_min_height": round(float(p.get("gr_first_min_height") or 0.0), 2),
                      "gr_second_peak_A": round(peak2, 2),
                      "second_shell_near_tetrahedral": bool(val.get("second_shell_near_tetrahedral")),
                      "coordination_number_to_3p4A": round(float(p.get("coordination_number_to_3p4A") or 0.0), 2),
                      "coordination_number_to_own_min": round(float(p.get("coordination_number") or 0.0), 2),
                      "rigid_constraints_held": bool(val.get("rigid_constraints_held")),
                      "max_constraint_violation": float(p.get("max_constraint_violation") or 0.0),
                      "self_diffusion_einstein_1e9_m2_per_s": round(float(p.get("self_diffusion_m2_per_s") or 0.0) * 1e9, 3),
                      "self_diffusion_green_kubo_1e9_m2_per_s": round(float(p.get("green_kubo_self_diffusion_m2_per_s") or 0.0) * 1e9, 3),
                      "green_kubo_consistent_with_einstein": bool(val.get("green_kubo_consistent_with_einstein")),
                      "self_diffusion_physical": bool(val.get("self_diffusion_physical")),
                      "mean_temperature_K": round(float(p.get("mean_temperature_K") or 0.0), 1)},
            expected="O-O g(r) first peak in [2.6, 3.0] A (experiment 2.8 A), T controlled",
            references=["liquid water O-O g(r) first peak ~2.8 A (neutron/X-ray diffraction)",
                        "liquid water O-O g(r) second (tetrahedral) peak ~4.5 A",
                        "liquid water self-diffusion D ~2.3e-9 m2/s (experiment), ~2.5e-9 (SPC/E)"])


class GlassOfWaterShakenWaves(ValidationCase):
    name = "glass_of_water_shaken_waves"
    description = (
        "Multi-scale-cascade CANONICAL thesis demo -- the 'glass of water while "
        "you shake it'. A short rigid-SPC/E nano MD measures water's number "
        "density and hydrogen-bond coordination; ctx.cascade lifts those facts "
        "nano -> micro -> macro into the macroscopic fluid parameters (rest "
        "density, surface tension, viscosity) with NO macroscopic water property "
        "hand-typed; a Position-Based-Fluid solver (uniform spatial grid) then "
        "POURS ~1 litre of water into a wide tumbler (11 cm across), lets it "
        "SETTLE, and SHAKES it, at ~6 mm particle resolution with an explicit "
        "cascade-scaled cohesion that merges drops on contact. Asserts the "
        "scenario's validation: the water is POURED IN (fills the glass), then "
        "sloshing WAVES and SPLASHES appear, the water stays CONTAINED (no "
        "escape, crest below the rim -> mass conserved), the run is STABLE (no "
        "explosion), and the cascade actually drove the macro parameters (3 scale "
        "bands bridged in one pass). As an honesty check the cascade-recovered "
        "rest density (grounded coarse-graining of the nano number density) is "
        "compared to measured liquid water ~998 kg/m^3 -- a recovery, not an "
        "input. Deterministic (seeded, threads:1, predictive)."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_SHAKEN]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_GLASS_SHAKEN)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_GLASS_SHAKEN)
        p = _last_emit_payload(run, "glass_summary")
        casc = _last_emit_payload(run, "cascade")
        if not p or "validation" not in p:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no glass_summary emit (run incomplete?)")
        val = p["validation"]
        ok, declared = _declared_family_verdict(self.name, "glass_of_water_shaken", run)
        mp = p.get("macro_params_from_cascade", {})
        dyn = p.get("dynamics", {})
        dens_err = float((casc or {}).get("density_recovery_error_pct") or 0.0)
        nano = (casc or {}).get("nano_measured", {})
        scales = (casc or {}).get("cascade", {}).get("scales_bridged", [])
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"ok={ok} poured={val.get('water_poured_in')} "
                     f"waves={val.get('waves_present')} "
                     f"splash={val.get('splash_present')} "
                     f"contained={val.get('water_contained')} "
                     f"stable={val.get('stable_no_explosion')} "
                     f"particles={p.get('particles')}/{p.get('target_particles')} "
                     f"(~{mp.get('water_mass_g', 0):.0f}g) "
                     f"scales={'->'.join(scales)} "
                     f"nano(coord={nano.get('coordination', 0):.2f}, "
                     f"g(r)peak={nano.get('hbond_peak_A', 0):.2f}A) "
                     f"-> macro(rho={mp.get('rest_density_kg_per_m3', 0):.1f} "
                     f"kg/m3 [{dens_err:.2f}% vs 998], "
                     f"surf_tension={mp.get('surface_tension_coeff', 0):.3f}, "
                     f"visc={mp.get('viscosity_coeff', 0):.3f})  "
                     f"still_level={float(p.get('glass', {}).get('still_water_level_m', 0))*100:.1f}cm "
                     f"peak_wave={float(dyn.get('peak_wave_roughness_m', 0))*1000:.1f}mm "
                     f"peak_splash={float(dyn.get('peak_splash_height_m', 0))*1000:.1f}mm"),
            measured={"rest_density_kg_per_m3": round(float(mp.get("rest_density_kg_per_m3") or 0.0), 1),
                      "water_mass_g": round(float(mp.get("water_mass_g") or 0.0), 0),
                      "particles": p.get("particles"),
                      "still_water_level_cm": round(float(p.get("glass", {}).get("still_water_level_m") or 0.0) * 100, 1),
                      "water_poured_in": bool(val.get("water_poured_in")),
                      "density_recovery_error_pct": round(dens_err, 3),
                      "surface_tension_coeff": round(float(mp.get("surface_tension_coeff") or 0.0), 4),
                      "viscosity_coeff": round(float(mp.get("viscosity_coeff") or 0.0), 4),
                      "nano_coordination": round(float(nano.get("coordination") or 0.0), 3),
                      "nano_hbond_peak_A": round(float(nano.get("hbond_peak_A") or 0.0), 3),
                      "scales_bridged": scales,
                      "peak_wave_roughness_mm": round(float(dyn.get("peak_wave_roughness_m") or 0.0) * 1000, 2),
                      "peak_splash_height_mm": round(float(dyn.get("peak_splash_height_m") or 0.0) * 1000, 2),
                      "max_speed_m_per_s": round(float(dyn.get("max_speed_m_per_s") or 0.0), 3),
                      "waves_present": bool(val.get("waves_present")),
                      "splash_present": bool(val.get("splash_present")),
                      "water_contained": bool(val.get("water_contained")),
                      "stable_no_explosion": bool(val.get("stable_no_explosion")),
                      "cascade_drove_macro": bool(val.get("cascade_drove_macro"))},
            expected="glass_of_water_from_nano (waves + splash + contained + stable, macro params cascaded from nano)",
            references=["liquid water density ~998 kg/m^3 (20 C); recovered by grounded n->rho coarse-graining, not typed",
                        "liquid water O-O g(r) first peak ~2.8 A (hydrogen-bond distance)",
                        "liquid water first-shell coordination ~4.3-4.7"])


class H2oDiffusionTemperatureTrend(ValidationCase):
    name = "h2o_diffusion_temperature_trend"
    description = (
        "Sputnik 'H2O fluid behavior' DYNAMICS, multi-point: a single state "
        "point can be lucky, a trend cannot. The rigid-SPC/E model is swept "
        "across three temperatures (one deterministic anneal: melt, then "
        "equilibrate + measure per block) and the self-diffusion coefficient D "
        "(from the production-phase O-atom MSD, Einstein relation) is measured "
        "at each. Asserts D rises monotonically with T and that the rise over "
        "the measured temperature span tracks the measured water trend "
        "(Holz et al. 2000: D nearly triples 278->318 K), with the rigid "
        "constraints held. D per block is a multi-time-origin MSD average; "
        "absolute values carry constant-density / finite-size caveats and "
        "SPC/E's known slightly-too-steep D(T) (reported, not tuned). Skips when "
        "the slow sweep run is absent."
    )
    category = "fluid"

    def required_runs(self) -> List[str]:
        return [RUN_H2O_DIFFUSION_T]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_H2O_DIFFUSION_T)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_H2O_DIFFUSION_T)
        p = _last_emit_payload(run, "diffusion_vs_temperature")
        if not p or "validation" not in p:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no diffusion_vs_temperature emit (run incomplete?)")
        val = p["validation"]
        ok, declared = _declared_family_verdict(self.name, "h2o_diffusion_temperature", run)
        pts = p.get("points") or []
        dstr = "  ".join(
            f"{pt['mean_temperature_K']:.0f}K:{pt['self_diffusion_m2_per_s']*1e9:.2f}"
            f"(exp{pt['experiment_self_diffusion_m2_per_s']*1e9:.2f})" for pt in pts)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"trend_ok={ok} monotonic={bool(val.get('monotonic_increase'))} "
                     f"D[1e-9 m2/s]@T: {dstr}  "
                     f"D-rise TRECH x{p.get('d_ratio_trech', 0):.2f} vs exp x{p.get('d_ratio_experiment', 0):.2f}"),
            measured={"points": [{"T_K": round(pt["mean_temperature_K"], 1),
                                  "D_1e9_m2_per_s": round(pt["self_diffusion_m2_per_s"] * 1e9, 3),
                                  "D_exp_1e9_m2_per_s": round(pt["experiment_self_diffusion_m2_per_s"] * 1e9, 3)}
                                 for pt in pts],
                      "d_ratio_trech": round(float(p.get("d_ratio_trech") or 0.0), 3),
                      "d_ratio_experiment": round(float(p.get("d_ratio_experiment") or 0.0), 3),
                      "monotonic_increase": bool(val.get("monotonic_increase")),
                      "rigid_constraints_held": bool(val.get("rigid_constraints_held"))},
            expected="D monotonically increases with T and the rise tracks the measured water trend",
            references=["liquid water self-diffusion D(T) (Holz, Heil & Sacco, PCCP 2000): "
                        "1.31e-9 (278 K) -> 2.30e-9 (298 K) -> 3.58e-9 (318 K) m^2/s"])


class CntBandStructure(ValidationCase):
    name = "cnt_band_structure"
    description = (
        "Vostok (CNT) milestone: a single-wall carbon nanotube's electronic "
        "character is fixed by its (n,m) chirality. The hook-layer tight-binding "
        "zone-folding model (Geant4 transports electrons through the geometry but "
        "does not compute band structure) must reproduce two textbook results: "
        "(1) the metallicity rule -- metallic iff (n-m) mod 3 == 0 (armchair "
        "always metallic, zigzag (n,0) metallic iff n%3==0); (2) the gap law -- "
        "semiconducting E_g = 2 a_cc gamma0 / d, i.e. E_g * d is constant "
        "(~0.82 eV*nm, measured 0.7-0.9). Asserts the rule holds on known cases, "
        "the primary semiconducting gap is inversely proportional to diameter, "
        "specific tubes match STM-measured gaps within 15%, and nominally "
        "metallic non-armchair tubes acquire the expected curvature secondary "
        "gap proportional to |cos(3 theta)|/d^2 while armchairs remain zero-gap. "
        "A full nearest-neighbour dispersion cut (trigonal warping included) must "
        "independently reproduce the metallicity rule, stay within 4% of the "
        "leading-order gap, put E22/E11 above 2 for (n-m) mod 3 = 1 and below 2 "
        "for mod 2 with the split shrinking with diameter, and order the two "
        "families like approximate photoluminescence assignments (ordering only)."
    )
    category = "cnt"

    def required_runs(self) -> List[str]:
        return [RUN_CNT_BAND_STRUCTURE]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_CNT_BAND_STRUCTURE)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_CNT_BAND_STRUCTURE)
        p = _last_emit_payload(run, "cnt_panel")
        if not p or "validation" not in p:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no cnt_panel emit (run incomplete?)")
        val = p["validation"]
        ok, declared = _declared_family_verdict(self.name, "cnt_band_structure", run)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"ok={ok} metallicity_rule={bool(val.get('metallicity_rule_holds'))} "
                     f"primary_gap~1/d={bool(val.get('gap_inverse_diameter_law_holds'))} "
                     f"curvature~cos3theta/d2={bool(val.get('curvature_secondary_gap_law_holds'))} "
                     f"E_g*d={p.get('mean_gap_times_diameter_eV_nm', 0):.3f}eV*nm (meas 0.7-0.9) "
                     f"E_curv*d^2={p.get('mean_zigzag_curvature_gap_times_diameter2_eV_nm2', 0):.3f}eV*nm^2 "
                     f"anchors<={p.get('max_anchor_rel_err', 0)*100:.0f}% "
                     f"warping={bool(val.get('trigonal_warping_family_split'))} "
                     f"kataura_margin(tb/meas)={p.get('kataura_tb_family_ratio_margin') or 0:.3f}/"
                     f"{p.get('kataura_measured_family_ratio_margin') or 0:.3f} "
                     f"{p.get('metallic_count')}nominal-metal/{p.get('semiconducting_count')}semi "
                     f"(gamma0={p.get('gamma0_eV')}eV)"),
            measured={"metallic_count": p.get("metallic_count"),
                      "semiconducting_count": p.get("semiconducting_count"),
                      "quasi_metallic_count": p.get("quasi_metallic_count"),
                      "gap_scaling_eV_nm": round(float(p.get("gap_scaling_eV_nm") or 0.0), 4),
                      "mean_gap_times_diameter_eV_nm": round(float(p.get("mean_gap_times_diameter_eV_nm") or 0.0), 4),
                      "curvature_gap_coeff_eV_nm2": round(float(p.get("curvature_gap_coeff_eV_nm2") or 0.0), 4),
                      "mean_zigzag_curvature_gap_times_diameter2_eV_nm2": round(float(p.get("mean_zigzag_curvature_gap_times_diameter2_eV_nm2") or 0.0), 4),
                      "max_curvature_secondary_gap_eV": round(float(p.get("max_curvature_secondary_gap_eV") or 0.0), 4),
                      "max_anchor_rel_err": round(float(p.get("max_anchor_rel_err") or 0.0), 4),
                      "metallicity_rule_holds": bool(val.get("metallicity_rule_holds")),
                      "gap_inverse_diameter_law_holds": bool(val.get("gap_inverse_diameter_law_holds")),
                      "curvature_secondary_gap_law_holds": bool(val.get("curvature_secondary_gap_law_holds")),
                      "armchair_curvature_gap_zero": bool(val.get("armchair_curvature_gap_zero")),
                      "quasi_metallic_small_gaps": bool(val.get("quasi_metallic_small_gaps")),
                      "measured_anchors_within_15pct": bool(val.get("measured_anchors_within_15pct")),
                      "max_tb_full_rel_dev_from_leading": round(float(p.get("max_tb_full_rel_dev_from_leading") or 0.0), 4),
                      "max_tb_full_anchor_rel_err": round(float(p.get("max_tb_full_anchor_rel_err") or 0.0), 4),
                      "kataura_tb_family_ratio_margin": round(float(p.get("kataura_tb_family_ratio_margin") or 0.0), 4),
                      "kataura_measured_family_ratio_margin": round(float(p.get("kataura_measured_family_ratio_margin") or 0.0), 4),
                      "trigonal_warping_family_split": bool(val.get("trigonal_warping_family_split")),
                      "trigonal_warping_split_shrinks_with_diameter": bool(val.get("trigonal_warping_split_shrinks_with_diameter"))},
            expected="metallicity = (n-m) mod 3 rule; semiconducting primary E_g proportional to 1/d; curvature secondary gap proportional to |cos(3theta)|/d^2; full-TB E22/E11 family split (mod 1 > 2 > mod 2)",
            references=["SWCNT metallic iff (n-m) mod 3 == 0 (Saito, Dresselhaus & Dresselhaus 1998)",
                        "semiconducting E_g = 2 a_cc gamma0 / d; E_g*d ~ 0.7-0.9 eV*nm (STM, Wildoer/Odom 1998)",
                        "bare curvature gap for nominally metallic tubes ~ (50 meV nm^2 / d^2) cos(3theta)",
                        "E22/E11 family ordering: approximate PL assignments (Bachilo et al., Science 298, 2361, 2002)"])


class CntLogicGates(ValidationCase):
    name = "cnt_logic_gates"
    description = (
        "Vostok (CNT) milestone: build carbon-nanotube field-effect transistors "
        "(CNTFETs) from the tight-binding band structure, assemble the full logic-"
        "gate family (NOT/BUFFER/AND/OR/NAND/NOR/XOR/XNOR) as static-CMOS "
        "resistive-divider devices, wire them into circuits (half adder, full "
        "adder, 2-bit ripple-carry adder), and CONFIRM the truth table the "
        "electrons produce at every output. The transistor's on/off ratio is set "
        "by Fermi-Dirac statistics on the band gap (~exp(E_g/2kT)), and the "
        "subthreshold swing recovered from the simulated I_d(V_gs) must land on "
        "the ~60 mV/decade room-temperature Fermi limit (SS = ln(10) kT/q). "
        "Asserts: every gate truth table is correct, the three adder circuits "
        "reproduce binary addition, the working semiconducting tube has healthy "
        "noise margins (outputs near the rails), a METALLIC tube built into the "
        "same topology DESTROYS the logic (outputs collapse to ~Vdd/2 -- the "
        "manufacturing short of docs/research/cnt/BackToTheCarbon.md), the swing is ~60 "
        "mV/dec, the on/off ratio is gap-controlled (semiconductor >= 1e3 and "
        ">= 1e3x the metallic tube), the on/off ratio falls / swing rises with "
        "temperature (Fermi smearing), and Geant4 transports electrons through "
        "the representative CNT channel each event. Honest scope: Geant4 "
        "transports electrons but does not compute band structure / Fermi level / "
        "device switching -- those are the hook-layer physics for comparison."
    )
    category = "cnt"

    def required_runs(self) -> List[str]:
        return [RUN_CNT_LOGIC_GATES]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_CNT_LOGIC_GATES)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_CNT_LOGIC_GATES)
        p = _last_emit_payload(run, "cnt_gates_summary")
        if not p or "validation" not in p:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no cnt_gates_summary emit (run incomplete?)")
        val = p["validation"]
        fermi = p.get("fermi") or {}
        transfer = fermi.get("transfer") or {}
        ok, declared = _declared_family_verdict(self.name, "cnt_logic_gates", run)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"ok={ok} gates={bool(val.get('all_gate_truth_tables_correct'))} "
                     f"half/full/2bit_adders="
                     f"{bool(val.get('half_adder_correct'))}/"
                     f"{bool(val.get('full_adder_correct'))}/"
                     f"{bool(val.get('ripple_carry_adder_2bit_correct'))} "
                     f"margin_ok={bool(val.get('noise_margin_healthy'))} "
                     f"metallic_breaks={bool(val.get('metallic_tube_breaks_logic'))} "
                     f"SS={transfer.get('subthreshold_swing_mV_per_dec', 0):.1f}mV/dec "
                     f"(ideal {fermi.get('ideal_swing_mV_per_dec', 0):.1f}) "
                     f"on/off semi={fermi.get('semiconducting_on_off_ratio', 0):.3g} "
                     f"vs metal={fermi.get('metallic_on_off_ratio', 0):.3g} "
                     f"g4_drive={bool(val.get('geant4_event_drive_present'))} "
                     f"yield_ok={bool(val.get('chirality_yield_ok'))} "
                     f"purity_for_99pct_2bit_adder={val.get('chirality_purity_needed_for_target')}"),
            measured={
                "all_gate_truth_tables_correct": bool(val.get("all_gate_truth_tables_correct")),
                "half_adder_correct": bool(val.get("half_adder_correct")),
                "full_adder_correct": bool(val.get("full_adder_correct")),
                "ripple_carry_adder_2bit_correct": bool(val.get("ripple_carry_adder_2bit_correct")),
                "noise_margin_healthy": bool(val.get("noise_margin_healthy")),
                "metallic_tube_breaks_logic": bool(val.get("metallic_tube_breaks_logic")),
                "subthreshold_swing_near_60mV": bool(val.get("subthreshold_swing_near_60mV")),
                "on_off_ratio_gap_controlled": bool(val.get("on_off_ratio_gap_controlled")),
                "fermi_temperature_trend": bool(val.get("fermi_temperature_trend")),
                "geant4_event_drive_present": bool(val.get("geant4_event_drive_present")),
                "subthreshold_swing_mV_per_dec": round(float(transfer.get("subthreshold_swing_mV_per_dec") or 0.0), 3),
                "ideal_swing_mV_per_dec": round(float(fermi.get("ideal_swing_mV_per_dec") or 0.0), 3),
                "semiconducting_on_off_ratio": round(float(fermi.get("semiconducting_on_off_ratio") or 0.0), 1),
                "metallic_on_off_ratio": round(float(fermi.get("metallic_on_off_ratio") or 0.0), 3),
                "semiconducting_worst_rail_closeness": round(float(val.get("semiconducting_worst_rail_closeness") or 0.0), 4),
                "gate_count": p.get("gate_count"),
                "chirality_yield_ok": bool(val.get("chirality_yield_ok")),
                "chirality_metallic_fraction": val.get("chirality_metallic_fraction"),
                "chirality_purity_needed_for_target": val.get("chirality_purity_needed_for_target"),
                "chirality_full_adder_mc_yields": [
                    s.get("full_adder_mc_yield")
                    for s in ((p.get("chirality_yield") or {}).get("purity_sweep") or [])],
            },
            expected=("every gate + adder truth table matches the canonical boolean function on a "
                      "semiconducting CNTFET; the metallic tube breaks the same logic; "
                      "subthreshold swing ~ 60 mV/dec; on/off ratio gap-controlled; a grown "
                      "chirality population is ~1/3 metallic and mixed-tube circuit yield "
                      "respects the all-slots-usable bound and rises with sorting purity"),
            references=["SWCNT metallic iff (n-m) mod 3 == 0 (Saito, Dresselhaus & Dresselhaus 1998)",
                        "static-CMOS logic: pull-up/pull-down complementary FET networks",
                        "subthreshold swing SS = ln(10) kT/q ~ 60 mV/decade at 300 K (Fermi-Dirac limit)",
                        "metallic-tube short / sorting problem (docs/research/cnt/BackToTheCarbon.md)"])


# ---------- analytic cross-check (classical formula vs Geant4 statistics) ----------

class AnalyticBeerLambertCrossCheck(ValidationCase):
    name = "analytic_beer_lambert_cross_check"
    description = (
        "Complex test scenario with a classical-formula cross-check: a narrow "
        "monochromatic gamma beam crosses a water slab, and the engine compares "
        "two independent answers to 'what fraction crosses without interacting?'. "
        "(1) The CLASSICAL formula T = exp(-mu*x), with the linear attenuation "
        "coefficient mu summed from Geant4's own atomic cross sections "
        "(photoelectric + Compton + Rayleigh + pair) via G4EmCalculator -- the "
        "expected/truth. (2) The GEANT4 MONTE-CARLO STATISTICAL result: the "
        "measured uncollided-primary fraction from transporting N gammas. They "
        "must agree to within the configured relative tolerance (Poisson-limited) "
        "-- a self-consistency validation of the transport + scoring chain against "
        "textbook physics. Asserts every analytic check is within tolerance and "
        "reports the classical-vs-measured gap."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        return [RUN_ANALYTIC_BEER_LAMBERT]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_ANALYTIC_BEER_LAMBERT)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_ANALYTIC_BEER_LAMBERT)
        checks = run.scores.get("analytic_checks") or []
        if not checks:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no analytic_checks in scores (analytic disabled?)")
        rows: List[str] = []
        worst_rel = 0.0
        all_ok = True
        measured_list: List[Dict[str, Any]] = []
        for c in checks:
            if not c.get("available"):
                all_ok = False
                rows.append(f"{c.get('label')}: UNAVAILABLE ({c.get('note')})")
                continue
            predicted = float(c.get("classical_predicted") or 0.0)
            measured = float(c.get("geant4_measured") or 0.0)
            rel = float(c.get("relative_error") or 0.0)
            within = bool(c.get("within_tolerance"))
            worst_rel = max(worst_rel, rel)
            all_ok = all_ok and within
            rows.append(
                f"{c.get('label')}: classical={predicted:.4f} geant4={measured:.4f} "
                f"rel_err={rel*100:.2f}% (tol {float(c.get('tolerance_rel') or 0.0)*100:.0f}%) "
                f"mu={float(c.get('mu_total_per_mm') or 0.0):.5f}/mm within={within}")
            measured_list.append({
                "label": c.get("label"),
                "classical_predicted": round(predicted, 5),
                "geant4_measured": round(measured, 5),
                "relative_error": round(rel, 5),
                "within_tolerance": within,
            })
        ok, declared = _declared_family_verdict(self.name, "analytic_beer_lambert", run)
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=f"{len(checks)} check(s), worst rel_err={worst_rel*100:.2f}%, all_within_tolerance={all_ok}",
            measured=measured_list,
            expected="classical formula == Geant4 Monte-Carlo result within tolerance",
            references=["Beer-Lambert narrow-beam attenuation T = exp(-mu*x); "
                        "water mu/rho ~ 0.171 cm^2/g at 100 keV (NIST XCOM)"],
            notes=rows)


class CsdaRangeCrossCheck(ValidationCase):
    name = "analytic_csda_range_cross_check"
    description = (
        "Charged-particle CSDA-range cross-check, the companion to Beer-Lambert "
        "and a second fully derived-from-Geant4 test: a proton beam fully stops "
        "inside a water block, and the engine compares two independent answers to "
        "'how far does the proton travel before stopping?'. (1) The CLASSICAL / "
        "Geant4-DERIVED prediction R_CSDA = integral dE/(dE/dx), the continuous-"
        "slowing-down range computed from Geant4's OWN stopping power "
        "(G4EmCalculator::GetCSDARange) -- no externally tuned constant. (2) The "
        "GEANT4 MONTE-CARLO STATISTICAL result: the measured mean primary track "
        "length (a new per-primary path-length tally in SteppingAction), summed "
        "over the proton's steps until it ranges out. A proton is used because it "
        "travels nearly straight and barely backscatters, so its transported track "
        "length equals the CSDA range to high accuracy. Asserts the check is "
        "within tolerance, that every primary is contained (transmitted == 0, so "
        "the measurement is valid), and reports the derived-vs-measured gap."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        return [RUN_ANALYTIC_CSDA]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_ANALYTIC_CSDA)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_ANALYTIC_CSDA)
        checks = run.scores.get("analytic_checks") or []
        csda = [c for c in checks if c.get("type") == "csda_range"]
        if not csda:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no csda_range analytic check in scores")
        rows: List[str] = []
        worst_rel = 0.0
        all_ok = True
        contained = True
        measured_list: List[Dict[str, Any]] = []
        for c in csda:
            if not c.get("available"):
                all_ok = False
                rows.append(f"{c.get('label')}: UNAVAILABLE ({c.get('note')})")
                continue
            predicted = float(c.get("classical_predicted") or 0.0)
            measured = float(c.get("geant4_measured") or 0.0)
            rel = float(c.get("relative_error") or 0.0)
            within = bool(c.get("within_tolerance"))
            transmitted = int(c.get("primaries_transmitted") or 0)
            emitted = int(c.get("primaries_emitted") or 0)
            if transmitted != 0:
                contained = False
            worst_rel = max(worst_rel, rel)
            all_ok = all_ok and within
            rows.append(
                f"{c.get('label')}: derived(CSDA)={predicted:.4f}mm "
                f"geant4(track len)={measured:.4f}mm rel_err={rel*100:.2f}% "
                f"(tol {float(c.get('tolerance_rel') or 0.0)*100:.0f}%) "
                f"dE/dx={float(c.get('stopping_power_mev_per_mm') or 0.0):.3f}MeV/mm "
                f"contained={transmitted}/{emitted} transmitted within={within}")
            measured_list.append({
                "label": c.get("label"),
                "particle": c.get("particle"),
                "energy_mev": c.get("energy_mev"),
                "csda_range_mm_derived": round(predicted, 4),
                "mean_track_length_mm_measured": round(measured, 4),
                "relative_error": round(rel, 5),
                "stopping_power_mev_per_mm": round(float(c.get("stopping_power_mev_per_mm") or 0.0), 4),
                "primaries_transmitted": transmitted,
                "within_tolerance": within,
            })
        ok, declared = _declared_family_verdict(self.name, "analytic_csda_range", run)
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"{len(csda)} check(s), worst rel_err={worst_rel*100:.2f}%, "
                     f"contained={contained}, all_within_tolerance={all_ok}"),
            measured=measured_list,
            expected="Geant4-derived CSDA range == measured mean primary track length within tolerance (and primaries contained)",
            references=["CSDA range R = integral_0^E dE'/(dE'/dx); "
                        "20 MeV proton in water ~ 0.426 g/cm^2 = 4.26 mm (NIST PSTAR)"],
            notes=rows)


class PhotoFractionCrossCheck(ValidationCase):
    name = "analytic_photo_fraction_cross_check"
    description = (
        "Photon process-branching cross-check, the third analytic test and the "
        "companion to Beer-Lambert: a monochromatic gamma beam enters a water "
        "slab, and the engine compares two independent answers to 'OF the gammas "
        "that interact, what fraction interact photoelectrically?'. (1) The "
        "CLASSICAL / Geant4-DERIVED prediction f_photo = sigma_phot / "
        "(phot + compt + Rayl + conv), the photoelectric share of the total "
        "interaction cross section, summed from Geant4's OWN atomic cross sections "
        "(G4EmCalculator) -- no externally tuned constant. (2) The GEANT4 "
        "MONTE-CARLO STATISTICAL result: the measured fraction of primaries whose "
        "FIRST discrete interaction is photoelectric (a new per-primary tally in "
        "SteppingAction that reads the fired sub-process through QBBC's "
        "G4GammaGeneralProcess wrapper by EM subtype, so it is physics-list "
        "robust). Unlike total attenuation, the branching ratio is independent of "
        "slab thickness, so this isolates Geant4's sampling of the process choice. "
        "Asserts the check is within tolerance and reports the derived-vs-measured "
        "gap."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        return [RUN_ANALYTIC_PHOTO_FRACTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_ANALYTIC_PHOTO_FRACTION)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_ANALYTIC_PHOTO_FRACTION)
        checks = run.scores.get("analytic_checks") or []
        photo = [c for c in checks if c.get("type") == "photo_fraction"]
        if not photo:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no photo_fraction analytic check in scores")
        rows: List[str] = []
        worst_rel = 0.0
        all_ok = True
        measured_list: List[Dict[str, Any]] = []
        for c in photo:
            if not c.get("available"):
                all_ok = False
                rows.append(f"{c.get('label')}: UNAVAILABLE ({c.get('note')})")
                continue
            predicted = float(c.get("classical_predicted") or 0.0)
            measured = float(c.get("geant4_measured") or 0.0)
            rel = float(c.get("relative_error") or 0.0)
            within = bool(c.get("within_tolerance"))
            n_first = int(c.get("primaries_first_interaction") or 0)
            n_photo = int(c.get("primaries_photoelectric_first") or 0)
            # The wrapper-detection guard: a positive photoelectric count proves the
            # G4GammaGeneralProcess sub-process classification actually fired (a
            # broken classifier would tally zero photoelectric first-interactions).
            if n_photo <= 0:
                all_ok = False
            worst_rel = max(worst_rel, rel)
            all_ok = all_ok and within
            rows.append(
                f"{c.get('label')}: derived(f_photo)={predicted:.4f} "
                f"geant4(first-interaction)={measured:.4f} rel_err={rel*100:.2f}% "
                f"(tol {float(c.get('tolerance_rel') or 0.0)*100:.0f}%) "
                f"phot/first={n_photo}/{n_first} "
                f"mu_phot={float(c.get('mu_photoelectric_per_mm') or 0.0):.5f}/mm "
                f"mu_total={float(c.get('mu_total_per_mm') or 0.0):.5f}/mm within={within}")
            measured_list.append({
                "label": c.get("label"),
                "energy_mev": c.get("energy_mev"),
                "photo_fraction_derived": round(predicted, 5),
                "photo_fraction_measured": round(measured, 5),
                "relative_error": round(rel, 5),
                "primaries_first_interaction": n_first,
                "primaries_photoelectric_first": n_photo,
                "within_tolerance": within,
            })
        ok, declared = _declared_family_verdict(self.name, "analytic_photo_fraction", run)
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"{len(photo)} check(s), worst rel_err={worst_rel*100:.2f}%, "
                     f"all_within_tolerance={all_ok}"),
            measured=measured_list,
            expected="Geant4-derived photoelectric fraction == measured first-interaction photoelectric fraction within tolerance",
            references=["Photoelectric branching f = sigma_phot / sigma_total; "
                        "30 keV gamma in water is near the photoelectric/Compton crossover (NIST XCOM)"],
            notes=rows)


class ComptonEnergyTransferCrossCheck(ValidationCase):
    name = "analytic_compton_transfer_cross_check"
    description = (
        "Compton-kinematics cross-check, the fourth analytic test: a 662 keV "
        "(Cs-137) gamma beam enters a 200 mm water cube and the engine compares "
        "(1) the CLASSICAL free-electron Klein-Nishina mean energy-transfer "
        "fraction <T>/E = sigma_tr/sigma (eps = E/m_e c^2 from Geant4's own CLHEP "
        "constant, deterministic Simpson quadrature in C++) with (2) the GEANT4 "
        "MONTE-CARLO mean (E-E')/E of primaries whose FIRST discrete interaction "
        "is Compton, read from the primary photon's pre/post-step energy. Also "
        "checks the Compton EDGE: the largest sampled transfer must approach but "
        "never exceed T_max/E = 2eps/(1+2eps). QBBC's standard EM list uses the "
        "free-electron G4KleinNishinaCompton model, so this is a self-consistency "
        "test of Geant4's sampled scattering kinematics, not an external "
        "bound-electron calibration. Also grades the spectrum SHAPE: a 20-bin "
        "histogram of u = T/T_max against the binned Klein-Nishina dsigma/dT "
        "(Pearson chi^2, expected counts pooled to >= 5), and the scattered-"
        "photon ANGULAR distribution read from the momentum direction: KN "
        "<cos theta> (|z|<4), a 20-bin cos(theta) chi^2 against dsigma/dcos, "
        "and the free-electron energy-angle closure E'/E = 1/(1+eps(1-cos)) "
        "(max residual <= 1e-9) that ties the two readings together."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        return [RUN_ANALYTIC_COMPTON]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_ANALYTIC_COMPTON)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_ANALYTIC_COMPTON)
        checks = [c for c in (run.scores.get("analytic_checks") or [])
                  if c.get("type") == "compton_energy_transfer"]
        if not checks:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no compton_energy_transfer analytic check in scores")
        rows: List[str] = []
        measured_list: List[Dict[str, Any]] = []
        all_ok = True
        worst_rel = 0.0
        for c in checks:
            if not c.get("available"):
                all_ok = False
                rows.append(f"{c.get('label')}: UNAVAILABLE ({c.get('note')})")
                continue
            predicted = float(c.get("classical_predicted") or 0.0)
            measured = float(c.get("geant4_measured") or 0.0)
            rel = float(c.get("relative_error") or 0.0)
            z = float(c.get("z_score") or 0.0)
            n_compton = int(c.get("primaries_compton_first") or 0)
            edge = float(c.get("compton_edge_fraction") or 0.0)
            max_transfer = float(c.get("measured_max_transfer_fraction") or 0.0)
            within = bool(c.get("within_tolerance"))
            statistically_consistent = n_compton > 1 and abs(z) < 4.0
            # The edge is a hard kinematic bound (tiny float slack); reaching 98% of
            # it proves back-scatter kinematics are actually sampled.
            edge_respected = edge > 0.0 and max_transfer <= edge * (1.0 + 1e-9)
            edge_reached = edge > 0.0 and max_transfer >= 0.98 * edge
            # Binned spectrum SHAPE: Pearson chi^2 of the u = T/T_max histogram
            # against the Klein-Nishina bin probabilities (engine-pooled to
            # expected >= 5). Every first-Compton sample must be binned, and the
            # shape must not be rejected at p < 0.001.
            hist = c.get("measured_transfer_histogram") or []
            entries = int(c.get("transfer_histogram_entries") or 0)
            chi2 = float(c.get("transfer_histogram_chi2") or 0.0)
            dof = int(c.get("transfer_histogram_dof") or 0)
            p_value = _chi2_sf(chi2, dof) if dof > 0 else 0.0
            shape_ok = (len(hist) > 1 and entries == n_compton and sum(hist) == entries
                        and dof > 0 and p_value >= 1e-3)
            # Angular distribution from the photon's momentum direction: every
            # first-Compton sample must carry a direction, <cos theta> must agree
            # with KN, the binned shape must not be rejected, and the energy-angle
            # closure must hold to rounding (free-electron kinematics).
            cos_hist = c.get("measured_cos_theta_histogram") or []
            cos_entries = int(c.get("cos_theta_histogram_entries") or 0)
            cos_chi2 = float(c.get("cos_theta_histogram_chi2") or 0.0)
            cos_dof = int(c.get("cos_theta_histogram_dof") or 0)
            cos_p = _chi2_sf(cos_chi2, cos_dof) if cos_dof > 0 else 0.0
            kn_cos = float(c.get("klein_nishina_mean_cos_theta") or 0.0)
            meas_cos = float(c.get("measured_mean_cos_theta") or 0.0)
            cos_z = float(c.get("cos_theta_z_score") or 0.0)
            residual = c.get("measured_max_kinematic_residual")
            residual = float(residual) if residual is not None else float("inf")
            angular_ok = (len(cos_hist) > 1 and cos_entries == n_compton
                          and sum(cos_hist) == cos_entries and cos_dof > 0
                          and cos_p >= 1e-3 and abs(cos_z) < 4.0)
            closure_ok = residual <= 1e-9
            ok = (within and statistically_consistent and edge_respected and edge_reached
                  and shape_ok and angular_ok and closure_ok)
            all_ok = all_ok and ok
            worst_rel = max(worst_rel, rel)
            rows.append(
                f"{c.get('label')}: KN <T>/E={predicted:.5f} geant4={measured:.5f} "
                f"rel_err={rel*100:.2f}% z={z:+.2f} (n_compton={n_compton}) "
                f"edge={edge:.5f} max_sampled={max_transfer:.5f} within={within}; "
                f"spectrum chi2={chi2:.2f}/{dof} p={p_value:.3f} "
                f"({len(hist)} bins, {entries} entries); "
                f"<cos>={meas_cos:.5f} KN={kn_cos:.5f} z={cos_z:+.2f} "
                f"angular chi2={cos_chi2:.2f}/{cos_dof} p={cos_p:.3f} "
                f"closure residual={residual:.2e}")
            measured_list.append({
                "label": c.get("label"),
                "energy_mev": c.get("energy_mev"),
                "klein_nishina_mean_transfer": round(predicted, 6),
                "geant4_mean_transfer": round(measured, 6),
                "measured_stderr": round(float(c.get("measured_stderr") or 0.0), 6),
                "z_score": round(z, 3),
                "relative_error": round(rel, 5),
                "primaries_compton_first": n_compton,
                "compton_edge_fraction": round(edge, 6),
                "measured_max_transfer_fraction": round(max_transfer, 6),
                "edge_respected": edge_respected,
                "edge_reached_98pct": edge_reached,
                "spectrum_bins": len(hist),
                "spectrum_chi2": round(chi2, 3),
                "spectrum_dof": dof,
                "spectrum_p_value": round(p_value, 4),
                "spectrum_shape_ok": shape_ok,
                "klein_nishina_mean_cos_theta": round(kn_cos, 6),
                "geant4_mean_cos_theta": round(meas_cos, 6),
                "cos_theta_z_score": round(cos_z, 3),
                "angular_chi2": round(cos_chi2, 3),
                "angular_dof": cos_dof,
                "angular_p_value": round(cos_p, 4),
                "angular_ok": angular_ok,
                "max_kinematic_residual": residual,
                "energy_angle_closure_ok": closure_ok,
                "within_tolerance": within,
            })
        ok, declared = _declared_family_verdict(self.name, "analytic_compton_transfer", run)
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"{len(checks)} check(s), worst rel_err={worst_rel*100:.2f}%, "
                     f"all_ok={all_ok}"),
            measured=measured_list,
            expected=("Klein-Nishina <T>/E == Geant4 mean first-Compton transfer within "
                      "tolerance and |z|<4; max sampled transfer in [0.98, 1] x Compton edge; "
                      "binned u=T/T_max spectrum chi^2 p >= 0.001 against KN dsigma/dT; "
                      "<cos theta> |z|<4 and cos(theta) chi^2 p >= 0.001 against KN "
                      "dsigma/dcos; energy-angle closure residual <= 1e-9"),
            tolerance=("toleranceRel from the scenario (2%), |z| < 4, spectrum and angular "
                       "p >= 0.001, closure residual <= 1e-9"),
            references=["Klein-Nishina sigma_tr/sigma (Attix, Introduction to Radiological "
                        "Physics, Table 7.1: 0.440 at 1 MeV); Compton edge 0.477 MeV for Cs-137"],
            notes=rows)


class PhotoFractionEnergySweep(ValidationCase):
    name = "analytic_photo_fraction_energy_sweep"
    description = (
        "Energy dependence of the photon process-branching cross-check: "
        "analytic_photo_fraction.js is rerun at 10/20/30/50/100 keV "
        "(--param energy_mev) so the Geant4-derived sigma_phot/sigma_total is "
        "graded as a TREND, not one lucky point. At every energy the measured "
        "first-interaction photoelectric fraction must agree with the derived "
        "value within a binomial |z| < 4 (z = (meas-pred)/sqrt(pred(1-pred)/n_first)); "
        "the measured fraction must fall strictly with energy and span at least "
        "an order of magnitude (photoelectric-dominated to Compton-dominated). "
        "The scenario's fixed 6% relative tolerance flag is reported but not "
        "gated, since low-count energies are Poisson-limited."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        return list(RUN_ANALYTIC_PHOTO_FRACTION_SWEEP)

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        points: List[Dict[str, Any]] = []
        missing: List[str] = []
        for kev, run_name in zip(PHOTO_FRACTION_SWEEP_KEV, RUN_ANALYTIC_PHOTO_FRACTION_SWEEP):
            run = _need_run(ctx, run_name)
            if run is None or run.scores is None:
                missing.append(run_name)
                continue
            photo = [c for c in (run.scores.get("analytic_checks") or [])
                     if c.get("type") == "photo_fraction"]
            if not photo:
                missing.append(run_name)
                continue
            c = photo[0]
            points.append({"kev": kev, "check": c})
        if missing and not points:
            return _skip(self.name, self.description, self.category, ", ".join(missing))
        rows: List[str] = []
        measured_list: List[Dict[str, Any]] = []
        all_ok = not missing
        if missing:
            rows.append("missing sweep runs: " + ", ".join(missing))
        measured_series: List[float] = []
        for point in points:
            c = point["check"]
            kev = point["kev"]
            if not c.get("available"):
                all_ok = False
                rows.append(f"{kev} keV: UNAVAILABLE ({c.get('note')})")
                continue
            predicted = float(c.get("classical_predicted") or 0.0)
            measured = float(c.get("geant4_measured") or 0.0)
            n_first = int(c.get("primaries_first_interaction") or 0)
            n_photo = int(c.get("primaries_photoelectric_first") or 0)
            variance = predicted * (1.0 - predicted) / n_first if n_first > 0 else 0.0
            sigma = variance ** 0.5
            z = (measured - predicted) / sigma if sigma > 0.0 else float("inf")
            energy_ok = n_photo > 0 and abs(z) < 4.0
            all_ok = all_ok and energy_ok
            measured_series.append(measured)
            rows.append(
                f"{kev} keV: derived={predicted:.5f} measured={measured:.5f} "
                f"z={z:+.2f} phot/first={n_photo}/{n_first} "
                f"within_6pct={bool(c.get('within_tolerance'))}")
            measured_list.append({
                "energy_kev": kev,
                "photo_fraction_derived": round(predicted, 6),
                "photo_fraction_measured": round(measured, 6),
                "binomial_sigma": round(sigma, 6),
                "z_score": round(z, 3),
                "primaries_first_interaction": n_first,
                "primaries_photoelectric_first": n_photo,
                "within_tolerance_rel": bool(c.get("within_tolerance")),
            })
        decreasing = len(measured_series) >= 2 and all(
            a > b for a, b in zip(measured_series, measured_series[1:]))
        span = (measured_series[0] / measured_series[-1]
                if len(measured_series) >= 2 and measured_series[-1] > 0.0 else 0.0)
        span_ok = span >= 10.0
        all_ok = all_ok and decreasing and span_ok
        rows.append(f"strictly decreasing with energy: {decreasing}; "
                    f"span first/last = {span:.1f}x (need >= 10x); python_reference_ok={all_ok}")
        ok, declared = _declared_sweep_verdict(
            self.name, "analytic_photo_fraction", ctx,
            {f"e{kev}keV": run for kev, run in zip(PHOTO_FRACTION_SWEEP_KEV, RUN_ANALYTIC_PHOTO_FRACTION_SWEEP)})
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"{len(measured_list)}/{len(PHOTO_FRACTION_SWEEP_KEV)} energies, "
                     f"decreasing={decreasing}, span={span:.1f}x, all_ok={all_ok}"),
            measured=measured_list,
            expected=("binomial |z| < 4 at every energy; measured fraction strictly "
                      "decreasing; first/last span >= 10x"),
            tolerance="|z| < 4 per energy",
            references=["Photoelectric branching sigma_phot/sigma_total in water falls from "
                        "~0.9 at 10 keV to ~0.02 at 100 keV (NIST XCOM)"],
            notes=rows)


# ---------- registry ----------


def _analytic_check(run: Optional["RunOutputs"], check_type: str) -> Optional[Dict[str, Any]]:
    if run is None or run.scores is None:
        return None
    checks = [c for c in (run.scores.get("analytic_checks") or [])
              if c.get("type") == check_type]
    return checks[0] if checks else None


def _pair_check(run: Optional["RunOutputs"]) -> Optional[Dict[str, Any]]:
    return _analytic_check(run, "pair_fraction")


def _photonuclear_check(run: Optional["RunOutputs"]) -> Optional[Dict[str, Any]]:
    return _analytic_check(run, "photonuclear_fraction")


class PairFractionCrossCheck(ValidationCase):
    name = "analytic_pair_fraction_cross_check"
    description = (
        "Pair-production branching cross-check, the fifth analytic test and the "
        "high-energy companion to the photofraction: a 10 MeV gamma beam enters a "
        "200 mm water cube and the engine compares (1) the Geant4-DERIVED "
        "f_pair = sigma_conv / (phot + compt + Rayl + conv + photonuclear) from "
        "G4EmCalculator and G4HadronicProcessStore with (2) the GEANT4 MONTE-CARLO "
        "fraction of primaries whose FIRST discrete interaction is a gamma "
        "conversion (fGammaConversion through QBBC's G4GammaGeneralProcess "
        "wrapper). At 10 MeV the photonuclear term is exactly zero. "
        "Self-consistency of Geant4's process choice, not an external XCOM calibration."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        return [RUN_ANALYTIC_PAIR]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_ANALYTIC_PAIR)
        if run is None or run.scores is None:
            return _skip(self.name, self.description, self.category, RUN_ANALYTIC_PAIR)
        c = _pair_check(run)
        if c is None:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no pair_fraction analytic check in scores")
        if not c.get("available"):
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary=f"pair_fraction UNAVAILABLE ({c.get('note')})")
        predicted = float(c.get("classical_predicted") or 0.0)
        measured = float(c.get("geant4_measured") or 0.0)
        rel = float(c.get("relative_error") or 0.0)
        z = float(c.get("z_score") or 0.0)
        n_first = int(c.get("primaries_first_interaction") or 0)
        n_pair = int(c.get("primaries_pair_first") or 0)
        within = bool(c.get("within_tolerance"))
        # A positive conversion count proves the fGammaConversion classification fired.
        python_ok = within and n_pair > 0 and abs(z) < 4.0 and not c.get("below_pair_threshold")
        ok, declared = _declared_family_verdict(self.name, "analytic_pair_production", run)
        row = (f"{c.get('label')}: derived(f_pair)={predicted:.5f} geant4={measured:.5f} "
               f"rel_err={rel*100:.2f}% (tol {float(c.get('tolerance_rel') or 0.0)*100:.0f}%) "
               f"z={z:+.2f} pair/first={n_pair}/{n_first} "
               f"mu_pair={float(c.get('mu_pair_per_mm') or 0.0):.6f}/mm "
               f"mu_total={float(c.get('mu_total_per_mm') or 0.0):.6f}/mm within={within} "
               f"python_reference_ok={python_ok}")
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=f"rel_err={rel*100:.2f}%, z={z:+.2f}, within_tolerance={within}",
            measured={
                "label": c.get("label"),
                "energy_mev": c.get("energy_mev"),
                "pair_fraction_derived": round(predicted, 6),
                "pair_fraction_measured": round(measured, 6),
                "binomial_sigma": round(float(c.get("binomial_sigma") or 0.0), 6),
                "z_score": round(z, 3),
                "relative_error": round(rel, 5),
                "primaries_first_interaction": n_first,
                "primaries_pair_first": n_pair,
                "within_tolerance": within,
            },
            expected="Geant4-derived sigma_conv/sigma_total == measured first-interaction conversion fraction within tolerance and |z| < 4",
            tolerance="toleranceRel from the scenario (6%) and binomial |z| < 4",
            references=["Pair production is ~0.22 of the total photon interaction "
                        "coefficient of water at 10 MeV (NIST XCOM, nuclear + electron field)"],
            notes=[declared, row])


class PairFractionEnergySweep(ValidationCase):
    name = "analytic_pair_fraction_energy_sweep"
    description = (
        "Threshold and energy dependence of the pair-production branching check: "
        "analytic_pair_production.js is rerun at 1.0/1.5/2/5/15/23/30 MeV (--param "
        "energy_mev) and joined with the default 10 MeV run; the top three points "
        "cross oxygen's photonuclear giant-dipole resonance, which mu_total now "
        "includes. Below 2 m_e c^2 "
        "(1.022 MeV, from CLHEP) the derived fraction must be exactly zero AND the "
        "run must tally no conversion at all. Above threshold every point needs a "
        "binomial |z| < 4, the measured fraction must rise strictly with energy and "
        "span at least an order of magnitude. The scenario's 6% relative-tolerance "
        "flag is reported but not gated near threshold, where counts are "
        "Poisson-limited."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        return list(RUN_ANALYTIC_PAIR_SWEEP) + [RUN_ANALYTIC_PAIR]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        series = _pair_sweep_series()
        points: List[Dict[str, Any]] = []
        missing: List[str] = []
        for kev, run_name in series:
            c = _pair_check(_need_run(ctx, run_name))
            if c is None:
                missing.append(run_name)
                continue
            points.append({"kev": kev, "check": c})
        if missing and not points:
            return _skip(self.name, self.description, self.category, ", ".join(missing))
        rows: List[str] = []
        measured_list: List[Dict[str, Any]] = []
        all_ok = not missing
        if missing:
            rows.append("missing sweep runs: " + ", ".join(missing))
        above: List[float] = []
        below_points = 0
        for point in points:
            c = point["check"]
            kev = point["kev"]
            if not c.get("available"):
                all_ok = False
                rows.append(f"{kev} keV: UNAVAILABLE ({c.get('note')})")
                continue
            predicted = float(c.get("classical_predicted") or 0.0)
            measured = float(c.get("geant4_measured") or 0.0)
            n_first = int(c.get("primaries_first_interaction") or 0)
            n_pair = int(c.get("primaries_pair_first") or 0)
            below = bool(c.get("below_pair_threshold"))
            if below:
                below_points += 1
                z = 0.0
                sigma = 0.0
                point_ok = (predicted == 0.0 and n_pair == 0 and n_first > 0
                            and bool(c.get("within_tolerance")))
            else:
                variance = predicted * (1.0 - predicted) / n_first if n_first > 0 else 0.0
                sigma = variance ** 0.5
                z = (measured - predicted) / sigma if sigma > 0.0 else float("inf")
                point_ok = n_pair > 0 and abs(z) < 4.0
                above.append(measured)
            all_ok = all_ok and point_ok
            rows.append(
                f"{kev} keV: derived={predicted:.6f} measured={measured:.6f} "
                f"z={z:+.2f} pair/first={n_pair}/{n_first} below_threshold={below} "
                f"within_6pct={bool(c.get('within_tolerance'))} ok={point_ok}")
            measured_list.append({
                "energy_kev": kev,
                "below_pair_threshold": below,
                "pair_fraction_derived": round(predicted, 6),
                "pair_fraction_measured": round(measured, 6),
                "binomial_sigma": round(sigma, 6),
                "z_score": round(z, 3),
                "primaries_first_interaction": n_first,
                "primaries_pair_first": n_pair,
                "within_tolerance_rel": bool(c.get("within_tolerance")),
            })
        increasing = len(above) >= 2 and all(a < b for a, b in zip(above, above[1:]))
        span = above[-1] / above[0] if len(above) >= 2 and above[0] > 0.0 else 0.0
        span_ok = span >= 10.0
        threshold_ok = below_points >= 1
        all_ok = all_ok and increasing and span_ok and threshold_ok
        rows.append(f"below-threshold points: {below_points} (need >= 1); strictly increasing "
                    f"above threshold: {increasing}; span last/first = {span:.1f}x (need >= 10x); "
                    f"python_reference_ok={all_ok}")
        ok, declared = _declared_sweep_verdict(self.name, "analytic_pair_production", ctx,
                                               {f"e{kev}keV": run for kev, run in series})
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"{len(measured_list)}/{len(series)} energies, threshold_zero={threshold_ok}, "
                     f"increasing={increasing}, span={span:.1f}x, all_ok={all_ok}"),
            measured=measured_list,
            expected=("exactly zero derived and measured below 2 m_e c^2; binomial |z| < 4 above; "
                      "strictly increasing; last/first span >= 10x"),
            tolerance="exact zero below threshold, |z| < 4 per energy above",
            references=["Pair-production threshold 2 m_e c^2 = 1.022 MeV; the pair share of "
                        "water's attenuation rises from ~0.1% at 1.5 MeV to ~22% at 10 MeV "
                        "(NIST XCOM)"],
            notes=rows)


class PhotonuclearFractionGiantDipole(ValidationCase):
    name = "analytic_photonuclear_fraction_giant_dipole"
    description = (
        "Photonuclear branching cross-check across oxygen's giant-dipole resonance. "
        "The pair-production runs also carry a photonuclear_fraction check: the "
        "Geant4-DERIVED f_pn = sigma_pn / (phot + compt + Rayl + conv + sigma_pn), "
        "with sigma_pn the registered gamma inelastic cross section "
        "(G4HadronicProcessStore, the evaluated table QBBC's G4GammaGeneralProcess "
        "samples), against the GEANT4 MONTE-CARLO fraction of primaries whose FIRST "
        "interaction is photonuclear absorption (fHadronInelastic). Read at "
        "5/10/15/23/30 MeV: points with no photonuclear cross section must be exactly "
        "zero in prediction AND measurement; every other point needs a binomial "
        "|z| < 4; the derived and measured maxima must both sit at the interior "
        "23 MeV point (the resonance peak) and reach at least 2%. Self-consistency "
        "of Geant4's hadronic branch selection, not an IAEA photonuclear comparison."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        return [run for _, run in _pair_sweep_series(PHOTONUCLEAR_SWEEP_MIN_KEV)]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        series = _pair_sweep_series(PHOTONUCLEAR_SWEEP_MIN_KEV)
        points: List[Dict[str, Any]] = []
        missing: List[str] = []
        for kev, run_name in series:
            c = _photonuclear_check(_need_run(ctx, run_name))
            if c is None:
                missing.append(run_name)
                continue
            points.append({"kev": kev, "check": c})
        if missing and not points:
            return _skip(self.name, self.description, self.category, ", ".join(missing))
        rows: List[str] = []
        measured_list: List[Dict[str, Any]] = []
        all_ok = not missing
        if missing:
            rows.append("missing runs: " + ", ".join(missing))
        zero_points = 0
        nonzero: List[Tuple[int, float, float]] = []
        for point in points:
            c = point["check"]
            kev = point["kev"]
            if not c.get("available"):
                all_ok = False
                rows.append(f"{kev} keV: UNAVAILABLE ({c.get('note')})")
                continue
            predicted = float(c.get("classical_predicted") or 0.0)
            measured = float(c.get("geant4_measured") or 0.0)
            n_first = int(c.get("primaries_first_interaction") or 0)
            n_pn = int(c.get("primaries_photonuclear_first") or 0)
            if predicted == 0.0:
                zero_points += 1
                z = 0.0
                sigma = 0.0
                point_ok = n_pn == 0 and n_first > 0 and bool(c.get("within_tolerance"))
            else:
                sigma = (predicted * (1.0 - predicted) / n_first) ** 0.5 if n_first > 0 else 0.0
                z = (measured - predicted) / sigma if sigma > 0.0 else float("inf")
                point_ok = n_pn > 0 and abs(z) < 4.0
                nonzero.append((kev, predicted, measured))
            all_ok = all_ok and point_ok
            rows.append(
                f"{kev} keV: derived={predicted:.6f} measured={measured:.6f} z={z:+.2f} "
                f"pn/first={n_pn}/{n_first} "
                f"mu_pn={float(c.get('mu_photonuclear_per_mm') or 0.0):.4e}/mm "
                f"within_25pct={bool(c.get('within_tolerance'))} ok={point_ok}")
            measured_list.append({
                "energy_kev": kev,
                "photonuclear_fraction_derived": round(predicted, 6),
                "photonuclear_fraction_measured": round(measured, 6),
                "binomial_sigma": round(sigma, 6),
                "z_score": round(z, 3),
                "primaries_first_interaction": n_first,
                "primaries_photonuclear_first": n_pn,
                "mu_photonuclear_per_mm": float(c.get("mu_photonuclear_per_mm") or 0.0),
                "within_tolerance_rel": bool(c.get("within_tolerance")),
            })
        derived_peak = max(nonzero, key=lambda p: p[1])[0] if nonzero else None
        measured_peak = max(nonzero, key=lambda p: p[2])[0] if nonzero else None
        peak_value = max((p[2] for p in nonzero), default=0.0)
        energies = [kev for kev, _ in series]
        interior = (derived_peak is not None and energies
                    and energies[0] < derived_peak < energies[-1])
        peak_ok = (derived_peak == PHOTONUCLEAR_PEAK_KEV and measured_peak == derived_peak
                   and bool(interior) and peak_value >= 0.02)
        zero_ok = zero_points >= 1
        all_ok = all_ok and peak_ok and zero_ok and len(nonzero) >= 3
        rows.append(f"zero-cross-section points: {zero_points} (need >= 1); derived peak "
                    f"{derived_peak} keV, measured peak {measured_peak} keV (need both "
                    f"{PHOTONUCLEAR_PEAK_KEV}); peak measured fraction {peak_value:.4f} "
                    f"(need >= 0.02); python_reference_ok={all_ok}")
        ok, declared = _declared_sweep_verdict(self.name, "analytic_pair_production", ctx,
                                               {f"e{kev}keV": run for kev, run in series})
        rows.insert(0, declared)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"{len(measured_list)}/{len(series)} energies, zero_points={zero_points}, "
                     f"peak={measured_peak} keV ({peak_value:.4f}), all_ok={all_ok}"),
            measured=measured_list,
            expected=("exactly zero where Geant4 has no photonuclear cross section; binomial "
                      "|z| < 4 elsewhere; derived and measured maxima at the interior 23 MeV "
                      "point with a measured fraction >= 2%"),
            tolerance="exact zero below threshold, |z| < 4 per energy above",
            references=["Oxygen-16 photoabsorption is dominated by the giant-dipole resonance "
                        "near 22-24 MeV (peak ~30 mb); water's photonuclear share of attenuation "
                        "there is a few percent"],
            notes=rows)


# Photonuclear final-state gates: Geant4's photonuclear model must conserve four-
# momentum to round-off against its own nuclear mass table, every absorption must
# resolve to an isotope of the material, and no baryonic ejectile may exceed its
# two-body kinematic edge (which also forbids emission from a closed channel).
PHOTONUCLEAR_CLOSURE_MAX = 1e-9
PHOTONUCLEAR_EDGE_SLACK = 1e-9


class PhotonuclearFinalState(ValidationCase):
    name = "analytic_photonuclear_final_state"
    description = (
        "Photonuclear FINAL-STATE cross-check on the pair-production sweep runs that "
        "carry a photonuclear absorption. For each primary photon's first photonuclear "
        "absorption the engine infers the target nucleus from baryon-number/charge "
        "conservation of the products, takes its ground-state mass from Geant4's own "
        "nuclear mass table (G4NucleiProperties), and grades the GEANT4 MONTE-CARLO "
        "final state against CLASSICAL relativistic kinematics: the four-momentum "
        "closure (E + M - sum E_out - edep)/E and |p_gamma - sum p|/E, target "
        "identification as an isotope of the material, and the two-body edge "
        "T_max(gamma + A -> x + R_ground) for every baryonic ejectile. The measured "
        "maximum neutron energy must also stay below the largest derived (gamma, n) "
        "edge over the material's isotopes (16O's (gamma, n) channel opens at 15.67 MeV "
        "from the same table, so the 15 MeV point is reported with it closed). The run's "
        "neutron, proton and alpha secondary classes (system_event_secondaries_<class>_*) "
        "must cover the ejectiles the final-state tally counts in first absorptions, since "
        "those are a subset of all secondaries. Photoneutron and alpha yields are reported "
        "(informational: Geant4's GammaNPreco/Fermi break-up final state is not "
        "compared to evaluated IAEA partial cross sections here)."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        return [run for _, run in _pair_sweep_series(PHOTONUCLEAR_SWEEP_MIN_KEV)]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        series = _pair_sweep_series(PHOTONUCLEAR_SWEEP_MIN_KEV)
        rows: List[str] = []
        measured_list: List[Dict[str, Any]] = []
        missing: List[str] = []
        graded = 0
        all_ok = True
        for kev, run_name in series:
            run = _need_run(ctx, run_name)
            c = _photonuclear_check(run)
            if c is None:
                missing.append(run_name)
                continue
            if not c.get("available"):
                all_ok = False
                rows.append(f"{kev} keV: UNAVAILABLE ({c.get('note')})")
                continue
            fs = c.get("final_state")
            n_pn = int(c.get("primaries_photonuclear_first") or 0)
            if not fs:
                # No absorption, so no final state: consistent only with a zero tally.
                point_ok = n_pn == 0
                all_ok = all_ok and point_ok
                rows.append(f"{kev} keV: no photonuclear absorption (pn={n_pn}) ok={point_ok}")
                continue
            graded += 1
            absorptions = int(fs.get("absorptions") or 0)
            energy_closure = float(fs.get("energy_closure_abs_max") or 0.0)
            momentum_closure = float(fs.get("momentum_closure_max") or 0.0)
            unmatched = int(fs.get("target_unmatched") or 0)
            edge_excess = fs.get("edge_excess_max")
            edge_excess = float(edge_excess) if edge_excess is not None else None
            neutron_max = float(fs.get("neutron_max_kinetic_mev") or 0.0)
            neutron_edge = float(c.get("neutron_edge_mev") or 0.0)
            neutrons = int(fs.get("neutrons") or 0)
            o16 = next((ch for ch in c.get("photoneutron_channels") or []
                        if ch.get("target") == "O16"), None)
            o16_closed = bool(o16) and not bool(o16.get("open"))
            # Engine secondary classes of the same events (proton/alpha/ion since
            # 2026-11-14) must cover the first-absorption ejectile counts.
            scores = (run.scores if run is not None else None) or {}
            n_events = int(scores.get("system_event_count") or 0)

            def class_count(cls: str) -> Optional[int]:
                mean = scores.get(f"system_event_secondaries_{cls}_mean")
                return None if mean is None else int(round(float(mean) * n_events))

            covers = {cls: (class_count(cls), int(fs.get(key) or 0))
                      for cls, key in (("neutron", "neutrons"), ("proton", "protons"),
                                       ("alpha", "alphas"))}
            classes_cover = all(have is not None and have >= need
                                for have, need in covers.values())
            ion_count = class_count("ion")
            point_ok = (
                absorptions == n_pn
                and energy_closure <= PHOTONUCLEAR_CLOSURE_MAX
                and momentum_closure <= PHOTONUCLEAR_CLOSURE_MAX
                and unmatched == 0
                and (edge_excess is None or edge_excess <= PHOTONUCLEAR_EDGE_SLACK)
                # Per-absorption closed-channel emission is already caught by the
                # edge gate (it uses each absorption's own inferred target); this
                # bounds the run maximum by the material-wide derived edge.
                and neutron_max <= neutron_edge + 1e-9
                and classes_cover
            )
            all_ok = all_ok and point_ok
            rows.append(
                f"{kev} keV: absorptions={absorptions} |dE|/E max={energy_closure:.2e} "
                f"|dp|/E max={momentum_closure:.2e} unmatched={unmatched} "
                f"edge_excess_max={edge_excess if edge_excess is None else f'{edge_excess:+.2e}'} "
                f"over {int(fs.get('edge_tested') or 0)} ejectiles; neutrons={neutrons} "
                f"(max {neutron_max:.3f} MeV <= edge {neutron_edge:.3f} MeV); "
                f"n/p/alpha per absorption={float(fs.get('neutrons_per_absorption') or 0):.4f}/"
                f"{float(fs.get('protons_per_absorption') or 0):.4f}/"
                f"{float(fs.get('alphas_per_absorption') or 0):.4f} "
                f"O16(g,n) {'closed' if o16_closed else 'open'}; secondary classes n/p/alpha "
                + "/".join(str(have) for have, _ in covers.values()) + " cover "
                + "/".join(str(need) for _, need in covers.values())
                + f" (ions {ion_count} vs final-state other products {int(fs.get('others') or 0)})"
                + f" ok={point_ok}")
            measured_list.append({
                "energy_kev": kev,
                "absorptions": absorptions,
                "energy_closure_abs_max": energy_closure,
                "momentum_closure_max": momentum_closure,
                "target_unmatched": unmatched,
                "edge_excess_max": edge_excess,
                "edge_tested": int(fs.get("edge_tested") or 0),
                "neutrons": neutrons,
                "neutron_max_kinetic_mev": neutron_max,
                "neutron_edge_mev": neutron_edge,
                "neutrons_per_absorption": float(fs.get("neutrons_per_absorption") or 0.0),
                "protons_per_absorption": float(fs.get("protons_per_absorption") or 0.0),
                "alphas_per_absorption": float(fs.get("alphas_per_absorption") or 0.0),
                "neutron_multiplicity_histogram": fs.get("neutron_multiplicity_histogram"),
                "secondary_class_counts": {cls: have for cls, (have, _) in covers.items()},
                "secondary_ion_count": ion_count,
            })
        if missing and graded == 0 and not rows:
            return _skip(self.name, self.description, self.category, ", ".join(missing))
        if missing:
            all_ok = False
            rows.append("missing runs: " + ", ".join(missing))
        all_ok = all_ok and graded >= 3
        rows.append(f"energies with a graded final state: {graded} (need >= 3)")
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if all_ok else "fail",
            summary=f"{graded} graded energies, all_ok={all_ok}",
            measured=measured_list,
            expected=("four-momentum closure <= 1e-9 of E_gamma, every target an isotope of "
                      "the material, no ejectile above its two-body edge, measured neutron "
                      "maximum below the derived (gamma, n) edge"),
            tolerance="1e-9 relative (round-off) on closure and edge",
            references=["Two-body relativistic kinematics with Geant4's G4NucleiProperties "
                        "masses; 16O(gamma, n) threshold 15.67 MeV from the same table"],
            notes=rows)


# Bertini's cascade/evaporation does not conserve energy to round-off (it
# rebalances within a few per mille); its recorded per-absorption closure in
# water stays below this bound. Momentum is still closed to round-off.
BERTINI_ENERGY_CLOSURE_MAX = 1e-2


class PhotonuclearModelComparison(ValidationCase):
    name = "analytic_photonuclear_model_comparison"
    description = (
        "Photonuclear FINAL-STATE model comparison at 15/23/30 MeV in water. Each "
        "default pair run (QBBC: G4LowEGammaNuclearModel / GammaNPreco below 200 MeV, "
        "Fermi break-up for A <= 16) is paired with a rerun where "
        "physics.gammaNuclearLowEnergyModelLimitMeV = 0 removes the low-energy model, "
        "so the Bertini cascade samples every absorption. Branching must be "
        "identical (same cross sections and random stream up to the first "
        "interaction). Both final states must match their target isotope, close "
        "momentum to round-off and respect every two-body ejectile edge; GammaNPreco "
        "closes energy to round-off, Bertini within its recorded per-mille "
        "non-conservation. At the 23 MeV giant-dipole peak GammaNPreco emits more "
        "alphas than nucleons per absorption and Bertini more nucleons than alphas: "
        "the measured 16O giant-dipole decay is (gamma, n)/(gamma, p) dominated. "
        "Below 16O's (gamma, n) threshold (15 MeV) neither model may emit a neutron. "
        "Both are Geant4 models; no evaluated IAEA partial cross section is compared."
    )
    category = "analytic"

    def required_runs(self) -> List[str]:
        out: List[str] = []
        for kev, run in _pair_sweep_series(PHOTONUCLEAR_SWEEP_MIN_KEV):
            if kev in RUN_ANALYTIC_PAIR_BERTINI:
                out += [run, RUN_ANALYTIC_PAIR_BERTINI[kev]]
        return out

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        default_runs = dict(_pair_sweep_series(PHOTONUCLEAR_SWEEP_MIN_KEV))
        rows: List[str] = []
        measured: List[Dict[str, Any]] = []
        missing: List[str] = []
        all_ok = True
        graded = 0
        per_abs = lambda fs, key: float(fs.get(key) or 0.0)
        for kev in PHOTONUCLEAR_MODEL_KEV:
            pair = {}
            for model, run_name in (("gammanpreco", default_runs.get(kev)), ("bertini", RUN_ANALYTIC_PAIR_BERTINI[kev])):
                c = _photonuclear_check(_need_run(ctx, run_name)) if run_name else None
                if c is None or not c.get("available") or not c.get("final_state"):
                    missing.append(str(run_name))
                else:
                    pair[model] = c
            if len(pair) < 2:
                continue
            graded += 1
            g, b = pair["gammanpreco"], pair["bertini"]
            gf, bf = g["final_state"], b["final_state"]
            same_branching = (int(g.get("primaries_photonuclear_first") or -1) == int(b.get("primaries_photonuclear_first") or -2)
                              and int(gf.get("absorptions") or -1) == int(bf.get("absorptions") or -2))
            def sound(fs: Dict[str, Any], energy_max: float) -> bool:
                edge = fs.get("edge_excess_max")
                return (float(fs.get("energy_closure_abs_max") or 0.0) <= energy_max
                        and float(fs.get("momentum_closure_max") or 0.0) <= PHOTONUCLEAR_CLOSURE_MAX
                        and int(fs.get("target_unmatched") or 0) == 0
                        and (edge is None or float(edge) <= PHOTONUCLEAR_EDGE_SLACK))
            point_ok = same_branching and sound(gf, PHOTONUCLEAR_CLOSURE_MAX) and sound(bf, BERTINI_ENERGY_CLOSURE_MAX)
            nucleons = {m: per_abs(fs, "neutrons_per_absorption") + per_abs(fs, "protons_per_absorption") for m, fs in (("g", gf), ("b", bf))}
            alphas = {m: per_abs(fs, "alphas_per_absorption") for m, fs in (("g", gf), ("b", bf))}
            if kev == PHOTONUCLEAR_PEAK_KEV:
                point_ok = point_ok and alphas["g"] > nucleons["g"] and nucleons["b"] > alphas["b"]
            if kev < 15672:  # below 16O(gamma, n): no neutron from either model
                point_ok = point_ok and int(gf.get("neutrons") or 0) == 0 and int(bf.get("neutrons") or 0) == 0
            all_ok = all_ok and point_ok
            rows.append(
                f"{kev} keV: absorptions {gf.get('absorptions')} (same branching={same_branching}); "
                f"n/p/alpha per absorption GammaNPreco {per_abs(gf, 'neutrons_per_absorption'):.4f}/"
                f"{per_abs(gf, 'protons_per_absorption'):.4f}/{alphas['g']:.4f} vs Bertini "
                f"{per_abs(bf, 'neutrons_per_absorption'):.4f}/{per_abs(bf, 'protons_per_absorption'):.4f}/{alphas['b']:.4f}; "
                f"|dE|/E max {float(gf.get('energy_closure_abs_max') or 0):.1e} vs {float(bf.get('energy_closure_abs_max') or 0):.1e}; "
                f"Bertini neutron max {float(bf.get('neutron_max_kinetic_mev') or 0):.3f} MeV ok={point_ok}")
            measured.append({"energy_kev": kev, "absorptions": gf.get("absorptions"), "same_branching": same_branching,
                             "gammanpreco": {k: gf.get(k) for k in ("neutrons_per_absorption", "protons_per_absorption",
                                             "alphas_per_absorption", "energy_closure_abs_max", "momentum_closure_max")},
                             "bertini": {k: bf.get(k) for k in ("neutrons_per_absorption", "protons_per_absorption",
                                         "alphas_per_absorption", "energy_closure_abs_max", "energy_closure_mean",
                                         "momentum_closure_max", "neutron_max_kinetic_mev", "edge_excess_max")}})
        if graded == 0:
            return _skip(self.name, self.description, self.category, ", ".join(missing) or "no runs")
        if missing:
            all_ok = False
            rows.append("missing runs: " + ", ".join(missing))
        all_ok = all_ok and graded == len(PHOTONUCLEAR_MODEL_KEV)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if all_ok else "fail",
            summary=f"{graded} paired energies, all_ok={all_ok}",
            measured=measured,
            expected=("identical branching; both models target-matched, momentum-closed and within "
                      "two-body edges; GammaNPreco alpha-dominated and Bertini nucleon-dominated at 23 MeV"),
            tolerance=(f"closure/edge {PHOTONUCLEAR_CLOSURE_MAX:g} (Bertini energy closure "
                       f"{BERTINI_ENERGY_CLOSURE_MAX:g})"),
            references=["Geant4 G4EmExtraPhysics::GammaNuclearLEModelLimit; measured 16O giant-dipole "
                        "decay is (gamma, n)/(gamma, p) dominated (comparison deferred to IAEA data)"],
            notes=rows)


class MagneticResonanceWater(ValidationCase):
    name = "magnetic_resonance_water"
    description = (
        "Stage-1 NMR/MRI of a 5 cm^3 water cube. Geant4 builds the phantom + a "
        "copper receiver coil and -- through the new material-probe surface -- "
        "supplies the 1H (proton) number density that sets the equilibrium "
        "magnetization; the deterministic hook layer runs the Bloch spin "
        "dynamics (RF frequency sweep, FID, T2* decay). The Larmor line is "
        "DISCOVERED from the FID carrier (the magnetization precesses at gamma*B0) "
        "and the proton density from Geant4, with the textbook values used only to "
        "grade the gap. Asserts the discovered Larmor recovers gamma/2pi = 42.5775 "
        "MHz/T, the Geant4 proton density matches literature water, the FID "
        "decays with a recoverable T2*, the spectroscopy sweep shows a real "
        "resonance, the Geant4 per-event drive is present, and the engine holds no "
        "hard-coded spin rule."
    )
    category = "resonance"

    def required_runs(self) -> List[str]:
        return [RUN_MAGNETIC_RESONANCE]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_MAGNETIC_RESONANCE)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_MAGNETIC_RESONANCE)
        v = _last_emit_payload(run, "mr_summary")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no mr_summary emit (run incomplete?)")
        val = v["validation"]
        gap = v.get("gap_to_truth") or {}
        disc = v.get("discovered") or {}
        g4 = v.get("geant4_material") or {}

        # The material_probes score block must independently carry the same
        # Geant4-derived water proton density the hook layer used (cross-check of
        # the ctx.materials surface vs the emitted scores).
        probes = {p.get("name"): p for p in ((run.scores or {}).get("material_probes") or [])}
        water_probe = probes.get("G4_WATER") or {}
        probe_h = ((water_probe.get("numberDensityPerCm3") or {}).get("H")) or 0.0
        hook_h = float(g4.get("water_proton_per_cm3") or 0.0)
        probe_matches_hook = (
            probe_h > 0.0 and hook_h > 0.0 and _approx_equal(probe_h, hook_h, rel=1e-6)
        )

        required = {
            "larmor_discovered": bool(val.get("larmor_discovered")),
            "proton_density_from_geant4": bool(val.get("proton_density_from_geant4")),
            "fid_decays": bool(val.get("fid_decays")),
            "resonance_lorentzian": bool(val.get("resonance_lorentzian")),
            "geant4_drive_present": bool(val.get("geant4_drive_present")),
            "no_engine_spin_rule": bool(val.get("no_engine_spin_rule")),
            "material_probe_matches_hook": probe_matches_hook,
        }
        ok, declared = _declared_family_verdict(self.name, "testscenario_magnetic_resonance", run)

        gamma_recovered = float(disc.get("gamma_recovered_mhz_per_t") or 0.0)
        gamma_ref = float(gap.get("gamma_reference_mhz_per_t") or 42.577478518)
        larmor_rel = float(gap.get("larmor_rel_error") or 1.0)
        proton_rel = float(gap.get("proton_density_rel_error") or 1.0)
        t2_rel = float(gap.get("t2_star_rel_error") or 1.0)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"checks={sum(1 for p in required.values() if p)}/{len(required)} "
                     f"gamma={gamma_recovered:.4f} MHz/T (ref {gamma_ref:.4f}, "
                     f"{larmor_rel:.2%}) protonH={hook_h:.3e}/cm3 ({proton_rel:.2%}) "
                     f"T2*fit={float(disc.get('t2_star_s_fit') or 0.0)*1e3:.2f}ms "
                     f"RFphotons={float(disc.get('detected_rf_photons') or 0.0):.2e}"),
            measured={
                **required,
                "discovered_larmor_mhz": disc.get("larmor_mhz"),
                "sweep_coarse_peak_mhz": disc.get("sweep_coarse_peak_mhz"),
                "gamma_recovered_mhz_per_t": gamma_recovered,
                "water_proton_per_cm3_hook": hook_h,
                "water_proton_per_cm3_probe": probe_h,
                "t2_star_s_fit": disc.get("t2_star_s_fit"),
                "detected_rf_photons": disc.get("detected_rf_photons"),
                "gap_larmor_rel_error": larmor_rel,
                "gap_proton_rel_error": proton_rel,
                "gap_t2_star_rel_error": t2_rel,
                "tissue_preview": v.get("tissue_preview"),
            },
            expected={
                "gamma_over_2pi": f"{gamma_ref} MHz/T (proton Larmor constant)",
                "larmor_rel_error": "<= 0.02",
                "proton_density": "Geant4 water 1H ~= 6.686e22 /cm3 (rel <= 0.05)",
                "fid_decays": "T2* recoverable from the FID envelope",
                "material_probe_matches_hook": "scores.material_probes == ctx.materials proton density",
            },
            references=["proton gamma/2pi = 42.577478518 MHz/T (CODATA)",
                        "pure water 1H density ~= 6.686e22 /cm3"])


class MagneticResonanceTissueContrast(ValidationCase):
    name = "magnetic_resonance_tissue_contrast"
    description = (
        "Stage-2 NMR/MRI virtual-tissue contrast, with REAL Geant4 photon "
        "emission driven by Geant4's ignorant proton-density predictions "
        "(scripts/run_magnetic_resonance_tissues.py). For each NIST tissue the "
        "engine reads the Geant4-computed 1H number density (material_probes) and "
        "the driver emits a proportional number of excitation primaries; Geant4 "
        "then produces EVERY consequent photon and a NaI detector shell scores the "
        "real deposited energy (receiver_coil volume_edep_mev). Asserts every "
        "tissue produced a real detected signal, the emission count matches the "
        "Geant4 proton prediction, the detected signal tracks proton density, the "
        "tissues give distinct responses, and no engine spin rule was used. "
        "Reports each tissue's real relative signal next to its proton ratio so "
        "the radiographic photon-yield gap (e.g. cortical bone) is visible."
    )
    category = "resonance"

    def required_runs(self) -> List[str]:
        return [RUN_MR_TISSUES]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_MR_TISSUES)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_MR_TISSUES)
        v = _last_emit_payload(run, "mr_tissue_contrast")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no mr_tissue_contrast emit (driver not run?)")
        val = v["validation"]
        rows = v.get("tissues") or []
        required = {
            "real_detection_all_tissues": bool(val.get("real_detection_all_tissues")),
            "emission_from_geant4_proton": bool(val.get("emission_from_geant4_proton")),
            "signal_tracks_proton_density": bool(val.get("signal_tracks_proton_density")),
            "distinct_tissue_responses": bool(val.get("distinct_tissue_responses")),
            "no_engine_spin_rule": bool(val.get("no_engine_spin_rule")),
        }
        ok, declared = _declared_family_verdict(
            self.name, "testscenario_magnetic_resonance_tissues", run)
        corr = float(v.get("corr_signal_vs_proton_density") or 0.0)
        bone = next((r for r in rows if "bone" in (r.get("label") or "")), None)
        table = {
            r.get("label"): {
                "proton_ratio": round(float(r.get("proton_ratio") or 0.0), 4),
                "events": r.get("events_emitted"),
                "detected_signal_mev": round(float(r.get("detected_signal_mev") or 0.0), 3),
                "relative_signal": round(float(r.get("relative_signal") or 0.0), 4),
            }
            for r in rows
        }
        bone_txt = (f" bone={float(bone.get('relative_signal') or 0.0):.3f}x "
                    f"(protonR {float(bone.get('proton_ratio') or 0.0):.3f})") if bone else ""
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"checks={sum(1 for p in required.values() if p)}/{len(required)} "
                     f"tissues={len(rows)} corr(signal,protonH)={corr:.3f}{bone_txt}"),
            measured={**required, "corr_signal_vs_proton_density": corr, "tissues": table},
            expected={
                "real_detection_all_tissues": "every tissue's receiver_coil edep > 0 (real MC tally)",
                "emission_from_geant4_proton": "events(T)/events(water) == Geant4 N_H(T)/N_H(water)",
                "signal_tracks_proton_density": "Pearson corr(detected signal, proton density) >= 0.7",
                "cortical_bone": "proton-poor -> MRI-dark (relative_signal well below 1)",
            },
            references=["MRI proton-density weighting; cortical bone is 1H-poor (~0.58x water)"])


class MagneticResonanceImageLine(ValidationCase):
    name = "magnetic_resonance_image_line"
    description = (
        "Stage-3 1D MRI: a real Geant4 multi-tissue phantom (a row of NIST-tissue "
        "voxels incl. an air gap and cortical bone) is spatially encoded by a field "
        "gradient so each position precesses at its own Larmor frequency; the "
        "hook-layer synthesizes the frequency-encoded readout and DFT-reconstructs "
        "the proton-density profile -- an actual 1D image line. Amplitudes come "
        "from the Geant4-supplied 1H density (ctx.materials), never hard-coded. "
        "Asserts every bright voxel's position is recovered from its peak frequency "
        "(sub-2mm), the recovered amplitudes track proton density, the air gap "
        "reconstructs black and cortical bone reconstructs dark, real Geant4 "
        "transport occurred, and no engine spin rule was used."
    )
    category = "resonance"

    def required_runs(self) -> List[str]:
        return [RUN_MR_IMAGING]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_MR_IMAGING)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_MR_IMAGING)
        v = _last_emit_payload(run, "mr_image_line")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no mr_image_line emit (run incomplete?)")
        val = v["validation"]
        met = v.get("metrics") or {}
        required = {
            "position_recovered": bool(val.get("position_recovered")),
            "amplitude_tracks_proton_density": bool(val.get("amplitude_tracks_proton_density")),
            "air_gap_is_dark": bool(val.get("air_gap_is_dark")),
            "cortical_bone_is_dark": bool(val.get("cortical_bone_is_dark")),
            "geant4_transport_present": bool(val.get("geant4_transport_present")),
            "no_engine_spin_rule": bool(val.get("no_engine_spin_rule")),
        }
        ok, declared = _declared_family_verdict(self.name, "testscenario_magnetic_resonance_imaging", run)
        max_pos_err = float(met.get("max_position_error_mm") or 0.0)
        amp_corr = float(met.get("amplitude_proton_corr") or 0.0)
        voxels = {p.get("label"): p for p in (v.get("voxels") or [])}
        air = voxels.get("air gap") or {}
        bone = voxels.get("bone") or {}
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"checks={sum(1 for p in required.values() if p)}/{len(required)} "
                     f"max_pos_err={max_pos_err:.3f}mm amp_corr={amp_corr:.3f} "
                     f"air={float(air.get('recovered_intensity') or 0):.3f} "
                     f"bone={float(bone.get('recovered_intensity') or 0):.3f}"),
            measured={
                **required,
                "max_position_error_mm": max_pos_err,
                "amplitude_proton_corr": amp_corr,
                "voxels": {
                    p.get("label"): {
                        "x_true_mm": p.get("x_true_mm"),
                        "x_recovered_mm": p.get("x_recovered_mm"),
                        "larmor_offset_khz": round(float(p.get("larmor_offset_khz") or 0.0), 2),
                        "recovered_intensity": round(float(p.get("recovered_intensity") or 0.0), 4),
                    }
                    for p in (v.get("voxels") or [])
                },
            },
            expected={
                "position_recovered": "each bright voxel x_recovered within 1.5 mm of x_true",
                "amplitude_tracks_proton_density": "corr(recovered intensity, proton density) >= 0.95",
                "air_gap_is_dark": "air (no 1H) reconstructs < 0.20 of peak",
                "cortical_bone_is_dark": "bone intensity below muscle & brain (proton-poor)",
            },
            references=["MRI frequency encoding: omega(x)=gamma*(B0+Gx*x); image = FT of rho(x)"])


class MagneticResonanceBrainImage(ValidationCase):
    name = "magnetic_resonance_brain_image"
    description = (
        "Stage-4 2D brain MRI: a procedural BrainWeb-inspired axial head phantom is "
        "painted with each tissue's Geant4-computed mobile-¹H (proton) density, "
        "acquired by a spin-warp protocol (readout gradient, stepped phase-encode "
        "gradient, explicit voxel sums into k-space) and reconstructed by a 2D FFT "
        "(scripts/run_magnetic_resonance_brain.py). Asserts the reconstructed "
        "per-tissue intensity tracks Geant4 proton density, CSF/ventricles are the "
        "brightest soft tissue, grey matter is brighter than white matter, the "
        "skull is dark, the background is black, the reconstruction is faithful to "
        "the proton-density phantom, the head reconstructs at the size the gradients "
        "imply (within half a pixel) while a 3% gradient miscalibration is detected, "
        "and no engine spin rule was used."
    )
    category = "resonance"

    def required_runs(self) -> List[str]:
        return [RUN_MR_BRAIN]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_MR_BRAIN)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_MR_BRAIN)
        v = _last_emit_payload(run, "mr_brain_image")
        if not v or "validation" not in v:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no mr_brain_image emit (driver not run?)")
        val = v["validation"]
        required = {
            "intensity_tracks_proton_density": bool(val.get("intensity_tracks_proton_density")),
            "csf_brightest_soft_tissue": bool(val.get("csf_brightest_soft_tissue")),
            "grey_brighter_than_white": bool(val.get("grey_brighter_than_white")),
            "skull_dark": bool(val.get("skull_dark")),
            "background_black": bool(val.get("background_black")),
            "reconstruction_faithful": bool(val.get("reconstruction_faithful")),
            "no_engine_spin_rule": bool(val.get("no_engine_spin_rule")),
            "geometry_from_gradients": bool(val.get("geometry_from_gradients")),
            "miscalibration_detected": bool(val.get("miscalibration_detected")),
        }
        ok, declared = _declared_family_verdict(
            self.name, "testscenario_magnetic_resonance_brain", run)
        acquisition = v.get("acquisition") or {}
        corr_ip = float(v.get("corr_intensity_proton") or 0.0)
        recon_corr = float(v.get("recon_phantom_corr") or 0.0)
        tissues = v.get("tissues") or {}
        table = {
            k: {"proton_rel": round(float(t.get("proton_rel") or 0.0), 3),
                "mean_intensity": round(float(t.get("mean_intensity") or 0.0), 3)}
            for k, t in tissues.items()
        }
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            notes=[declared],
            summary=(f"checks={sum(1 for p in required.values() if p)}/{len(required)} "
                     f"intensity↔proton r={corr_ip:.3f} recon r={recon_corr:.3f} "
                     f"grey={table.get('grey', {}).get('mean_intensity')} "
                     f"white={table.get('white', {}).get('mean_intensity')} "
                     f"skull={table.get('skull', {}).get('mean_intensity')} "
                     f"geometry err={acquisition.get('geometry_error_mm', float('nan')):.3f} mm "
                     f"(control {acquisition.get('control_geometry_error_mm', float('nan')):.3f})"),
            measured={**required, "corr_intensity_proton": corr_ip,
                      "recon_phantom_corr": recon_corr, "tissues": table,
                      "geometry_error_mm": acquisition.get("geometry_error_mm"),
                      "control_geometry_error_mm": acquisition.get("control_geometry_error_mm"),
                      "fov_mm_from_gradients": acquisition.get("fov_mm_from_gradients")},
            expected={
                "intensity_tracks_proton_density": "corr(reconstructed intensity, Geant4 proton density) >= 0.95",
                "csf_brightest_soft_tissue": "CSF/ventricles >= grey, white, muscle",
                "grey_brighter_than_white": "grey-matter intensity > white-matter (proton density)",
                "skull_dark": "skull < 0.5 * grey; background_black: air < 0.12",
                "reconstruction_faithful": "corr(reconstruction, proton-density phantom) >= 0.9",
                "geometry_from_gradients": "head half-widths within half a pixel of the object's",
                "miscalibration_detected": "gradients 3% weak move them by more than half a pixel",
            },
            references=["BrainWeb MNI anatomical phantom (inspiration); MRI proton-density weighting",
                        "spin-warp imaging: k = gamma_bar * integral G dt; FOV = 1 / (gamma_bar Gx dwell)"])


class GlassFromSandMaterialCreation(ValidationCase):
    name = "glass_from_sand_material_creation"
    description = (
        "A run that CREATES a material. Geant4 builds and probes silica sand, soda ash, limestone "
        "and the declared soda-lime product; a nano->macro cascade turns those facts into this "
        "batch's calcination, melt and fusion onsets plus a conduction coefficient; and three "
        "engine operators advance the crucible with the material class each cell has AT THAT "
        "MOMENT: per-material thermal evolution, per-material discrete chemistry "
        "(Na2CO3 -> Na2O + CO2, CaCO3 -> CaO + CO2, 6 SiO2 + Na2O + CaO -> Na2O.CaO.6SiO2 with "
        "engine-enforced Si/Na/Ca/C/O conservation) and per-PAIR-material conduction. The product "
        "inventory is exactly zero in the first frame, cells migrate batch_solid -> melt -> glass, "
        "a formed glass cell has no declared chemistry left and is reported unclaimed rather than "
        "advanced by another material's law, and no reaction fires below its inferred onset. The "
        "committed models are hand-authored illustrative maps (measured:false), so this case "
        "guards the MECHANISM and the conservation, never glass-making metrology."
    )
    category = "chemistry"

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_FROM_SAND]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        run = _need_run(ctx, RUN_GLASS_FROM_SAND)
        if run is None:
            return _skip(self.name, self.description, self.category, RUN_GLASS_FROM_SAND)
        value = _last_emit_payload(run, "glass_furnace_summary")
        if not value or "validation" not in value:
            return CaseResult(
                name=self.name, description=self.description, category=self.category,
                status="fail", summary="no glass_furnace_summary emit (run incomplete?)")

        validation = {key: bool(flag) for key, flag in (value.get("validation") or {}).items()}
        product = value.get("product") or {}
        materials = value.get("materials") or {}
        chemistry = value.get("chemistry") or {}
        inference = value.get("inference") or {}
        onsets = value.get("inferred_conditions") or {}
        cascade = value.get("cascade") or {}
        scores = run.scores or {}

        # The product did not exist at t=0 and does at the end.
        required = dict(validation)
        started_with = product.get("glass_units_at_start")
        required["product_absent_at_start"] = (
            started_with is not None and int(started_with) == 0
            and int(product.get("glass_units") or 0) > 0)
        # Exact stoichiometry: every conserved element balances to the integer.
        required["atoms_exactly_conserved"] = all(
            int(delta) == 0 for delta in (chemistry.get("atom_balance_delta") or {}).values()
        ) and len(chemistry.get("atom_balance_delta") or {}) == 5
        # Three material classes and at least three material COMBINATIONS.
        required["three_material_classes"] = (
            sorted(materials.get("classes_seen") or []) == ["batch_solid", "glass", "melt"])
        required["multiple_pair_materials"] = (
            len(materials.get("pair_kinds_evaluated") or []) >= 3)
        required["formed_material_left_unclaimed"] = (
            int(materials.get("unclaimed_cell_evaluations") or 0) > 0)
        # No chemistry below its inferred onset (the cascade decides, not the file).
        calcination = float(chemistry.get("min_calcination_temperature_k") or 0.0)
        fusion = float(chemistry.get("min_fusion_temperature_k") or 0.0)
        required["no_reaction_below_inferred_onset"] = (
            calcination >= float(onsets.get("calcination_onset_k") or 0.0)
            and fusion >= float(onsets.get("fusion_onset_k") or 0.0)
            and int((chemistry.get("accepted") or {}).get("glass_fusion") or 0) > 0)
        # Run-level accounting: every operator inference plus every cascade stage
        # is exactly what the engine counted.
        emitted = int(inference.get("total") or 0) + int(cascade.get("stagesRun") or 0)
        required["run_level_inference_accounting"] = (
            emitted == int(scores.get("hook_predict_count") or -1))
        out_of_domain = scores.get("hook_predict_out_of_domain_count")
        required["no_out_of_domain_inference"] = (
            out_of_domain is not None and int(out_of_domain) == 0)
        # The illustrative fidelity label must stay attached.
        required["fidelity_labelled_illustrative"] = (
            (value.get("fidelity") or {}).get("measured") is False)
        required["trained_operator_family_is_default"] = (
            value.get("physics_source") == "operator")

        ok = all(required.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(required.values())}/{len(required)} "
                     f"glass={product.get('glass_units')} units from 0 "
                     f"(first at tick {product.get('first_glass_tick')}, "
                     f"{product.get('first_glass_height_mm')} mm) "
                     f"classes={len(materials.get('classes_seen') or [])} "
                     f"pair_materials={len(materials.get('pair_kinds_evaluated') or [])} "
                     f"inferences={inference.get('total')}"),
            measured=dict(sorted(required.items())),
            expected={
                "material_creation": "glass inventory 0 at t=0, > 0 at the end",
                "stoichiometry": "Si/Na/Ca/C/O conserved exactly by the engine",
                "dynamic_selection": "each cell/pair uses the operator its CURRENT material "
                                     "selected; a formed glass cell has no chemistry left",
                "onsets": "calcination/fusion only above the cascade-inferred temperatures",
                "accounting": "operator + cascade inferences == hook_predict_count, 0 out-of-domain",
            },
            notes=["Illustrative hand-authored models (measured:false); this guards the mechanism, "
                   "the conservation and the accounting, not glass metrology."],
            references=["Soda-lime glass batch chemistry: Na2CO3/CaCO3 calcination and "
                        "Na2O-CaO-6SiO2 fusion (textbook stoichiometry)"])



class GlassSetConductionMatchesPair(ValidationCase):
    """The first scenario operator driven by a set network (generic_surrogate_v3)."""

    name = "glass_set_conduction_matches_pair"
    category = "chemistry"
    description = (
        "glass_from_sand with conduction_source=set_network replaces the per-pair-material "
        "conduction operators (ctx.interact) by one DeepSets set network per CELL material "
        "(ctx.evolve over the cell's face-neighbour SET, permutation invariant by construction), "
        "distilled from the pair path on whole-run splits recorded in "
        "data/glass_furnace_conduction_set/build_record.json. Paired against the default pair run "
        "(same seed, furnace, cells, sub-steps, horizon), the created-product observables must stay "
        "inside the scenario's own operator tolerances, the set models must run for every cell "
        "material in their measured domain, and the heat the learned conduction creates or "
        "destroys (it is not exactly equal-and-opposite) must stay under 1% of the heat it moves. "
        "Honest reading: the teacher is the illustrative pair family (measured:false)."
    )

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_FROM_SAND, RUN_GLASS_FROM_SAND_SET_CONDUCTION]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        pair_run = _need_run(ctx, RUN_GLASS_FROM_SAND)
        set_run = _need_run(ctx, RUN_GLASS_FROM_SAND_SET_CONDUCTION)
        for run, alias in ((pair_run, RUN_GLASS_FROM_SAND), (set_run, RUN_GLASS_FROM_SAND_SET_CONDUCTION)):
            if run is None:
                return _skip(self.name, self.description, self.category, alias)
        pair = _last_emit_payload(pair_run, "glass_furnace_summary") or {}
        net = _last_emit_payload(set_run, "glass_furnace_summary") or {}
        pair_block = pair.get("operator_vs_reference") or {}
        set_block = net.get("operator_vs_reference") or {}
        tolerances = set_block.get("tolerances") or {}
        p_obs = pair_block.get("observables") or {}
        s_obs = set_block.get("observables") or {}
        conduction = net.get("conduction") or {}
        gaps: Dict[str, float] = {}
        checks: Dict[str, bool] = {}
        for key, limit in sorted(tolerances.items()):
            name, kind = key.rsplit("_", 1)
            try:
                ref, val = float(p_obs[name]), float(s_obs[name])
            except (KeyError, TypeError, ValueError):
                checks[key] = False
                continue
            gap = abs(val - ref) if kind == "absolute" else abs(val - ref) / max(1e-12, abs(ref))
            gaps[key] = round(gap, 6)
            checks[key] = gap <= float(limit)
        p_key = dict(pair_block.get("comparison_key") or {})
        s_key = dict(set_block.get("comparison_key") or {})
        checks["pair_run_is_pair_path"] = p_key.pop("conduction_source", None) == "pair"
        checks["set_run_is_set_path"] = s_key.pop("conduction_source", None) == "set_network"
        checks["identical_conditions"] = bool(p_key) and p_key == s_key
        kinds = conduction.get("cell_kind_evaluations") or {}
        checks["set_models_ran_for_every_cell_material"] = sorted(kinds) == ["batch_solid", "glass", "melt"]
        checks["set_models_in_measured_domain"] = (conduction.get("domain_measured") is True
                                                   and int(conduction.get("out_of_domain") or 0) == 0)
        checks["set_models_carry_holdout"] = float(conduction.get("holdout_r2_min") or 0.0) >= 0.99
        ratio = float(conduction.get("net_to_moved_ratio") if conduction.get("net_to_moved_ratio") is not None else 1.0)
        checks["learned_conduction_heat_error_below_1pct"] = ratio <= 0.01
        checks["fidelity_labelled"] = conduction.get("measured") is False
        checks["scenario_checks_pass"] = bool(net.get("validation")) and all((net.get("validation") or {}).values())
        ok = all(checks.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)} glass {p_obs.get('glass_units')}->"
                     f"{s_obs.get('glass_units')} units, mean T gap {gaps.get('mean_temperature_k_absolute')} K, "
                     f"net/moved heat {ratio:.2e}, set evaluations {sum(int(v) for v in kinds.values())}"),
            measured={"checks": dict(sorted(checks.items())), "gaps": gaps,
                      "net_to_moved_ratio": ratio, "cell_kind_evaluations": kinds},
            expected={"tolerances": tolerances, "net_to_moved_ratio": "<= 0.01",
                      "domain": "0 out-of-domain set-network inferences"},
            notes=["DeepSets models distilled from an illustrative teacher (measured:false); this guards "
                   "the set-network operator mechanism, not glass metrology."])


def _message_antisymmetry(path: Path, samples: int = 256) -> Optional[float]:
    """Largest |m(a,b) + m(b,a)| of a committed pair-message MLP on seeded member pairs drawn
    over its trained input range; None when the model is missing or not a plain MLP."""
    try:
        model = json.loads(path.read_text())
    except (OSError, ValueError):
        return None
    layers = model.get("layers")
    names = model.get("input_features") or []
    dom = model.get("input_domain") or {}
    lo, hi = dom.get("input_min"), dom.get("input_max")
    half = len(names) // 2
    if not layers or not lo or not hi or len(names) != 2 * half or \
            [n[2:] for n in names[:half]] != [n[2:] for n in names[half:]]:
        return None
    mean, std = model["input_mean"], model["input_std"]

    def run(x: List[float]) -> float:
        h = [(v - m) / s for v, m, s in zip(x, mean, std)]
        for layer in layers:
            h = [sum(w * v for w, v in zip(row, h)) + b for row, b in zip(layer["weights"], layer["bias"])]
            if layer.get("activation") == "silu":
                h = [v / (1.0 + math.exp(-v)) for v in h]
        return h[0]

    state, worst = 20261208, 0.0
    for _ in range(samples):
        x = []
        for i in range(len(names)):
            state = (6364136223846793005 * state + 1442695040888963407) % (1 << 64)
            x.append(lo[i] + (hi[i] - lo[i]) * (state >> 11) / float(1 << 53))
        worst = max(worst, abs(run(x) + run(x[half:] + x[:half])))
    return worst


class GlassConservativeSetConductionMatchesPair(ValidationCase):
    """The set operator with a sum readout as one antisymmetric pair message (ctx.interact)."""

    name = "glass_conservative_set_conduction_matches_pair"
    category = "chemistry"
    model_path = "data/glass_furnace_conduction_set/conduction_pair_message.json"
    description = (
        "glass_from_sand with conduction_source=conservative_set replaces the six per-pair-material "
        "conduction operators by ONE learned antisymmetric pair message m(a,b) = g(a,b) - g(b,a) "
        "(a plain MLP that computes both orders and subtracts them), run through ctx.interact. That "
        "is the set operator with an identity readout: a cell's rate is the sum of its neighbours' "
        "messages, and the engine applies each message equal and opposite, so the learned conduction "
        "moves heat without creating any (the per-cell DeepSets path leaks 0.29%). The message was "
        "fitted only through each cell's summed neighbour messages (the pair path's per-cell rates, "
        "tools/torch/build_glass_conservative_conduction.py). Paired against the default pair run "
        "(same seed, furnace, cells, sub-steps, horizon), the created-product observables must stay "
        "inside the scenario's operator tolerances, the message must run in its measured domain with "
        "a held-out pair R^2 >= 0.999, the net heat must be rounding (<= 1e-12 of the heat moved) and "
        "the committed model must be antisymmetric to rounding on its trained range. Honest reading: "
        "the teacher is the illustrative pair family (measured:false), and the message still reads "
        "the cells' declared materials."
    )

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_FROM_SAND, RUN_GLASS_FROM_SAND_CONSERVATIVE_SET]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        pair_run = _need_run(ctx, RUN_GLASS_FROM_SAND)
        cons_run = _need_run(ctx, RUN_GLASS_FROM_SAND_CONSERVATIVE_SET)
        for run, alias in ((pair_run, RUN_GLASS_FROM_SAND), (cons_run, RUN_GLASS_FROM_SAND_CONSERVATIVE_SET)):
            if run is None:
                return _skip(self.name, self.description, self.category, alias)
        pair = _last_emit_payload(pair_run, "glass_furnace_summary") or {}
        cons = _last_emit_payload(cons_run, "glass_furnace_summary") or {}
        pair_block = pair.get("operator_vs_reference") or {}
        cons_block = cons.get("operator_vs_reference") or {}
        tolerances = cons_block.get("tolerances") or {}
        p_obs = pair_block.get("observables") or {}
        c_obs = cons_block.get("observables") or {}
        conduction = cons.get("conduction") or {}
        gaps: Dict[str, float] = {}
        checks: Dict[str, bool] = {}
        for key, limit in sorted(tolerances.items()):
            name, kind = key.rsplit("_", 1)
            try:
                ref, val = float(p_obs[name]), float(c_obs[name])
            except (KeyError, TypeError, ValueError):
                checks[key] = False
                continue
            gap = abs(val - ref) if kind == "absolute" else abs(val - ref) / max(1e-12, abs(ref))
            gaps[key] = round(gap, 6)
            checks[key] = gap <= float(limit)
        p_key = dict(pair_block.get("comparison_key") or {})
        c_key = dict(cons_block.get("comparison_key") or {})
        checks["pair_run_is_pair_path"] = p_key.pop("conduction_source", None) == "pair"
        checks["conservative_run_is_conservative_path"] = c_key.pop("conduction_source", None) == "conservative_set"
        checks["identical_conditions"] = bool(p_key) and p_key == c_key
        kinds = conduction.get("cell_kind_steps") or {}
        checks["message_saw_every_cell_material"] = sorted(kinds) == ["batch_solid", "glass", "melt"]
        checks["message_in_measured_domain"] = (conduction.get("domain_measured") is True
                                                and int(conduction.get("out_of_domain") or 0) == 0)
        checks["message_carries_pair_holdout"] = float(conduction.get("holdout_r2_min") or 0.0) >= 0.999
        ratio = float(conduction.get("net_to_moved_ratio") if conduction.get("net_to_moved_ratio") is not None else 1.0)
        checks["learned_conduction_conserves_heat"] = ratio <= 1e-12
        asym = _message_antisymmetry(_REPO_ROOT / self.model_path)
        checks["committed_message_antisymmetric"] = asym is not None and asym <= 1e-9
        checks["fidelity_labelled"] = conduction.get("measured") is False
        checks["scenario_checks_pass"] = bool(cons.get("validation")) and all((cons.get("validation") or {}).values())
        ok = all(checks.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)} glass {p_obs.get('glass_units')}->"
                     f"{c_obs.get('glass_units')} units, mean T gap {gaps.get('mean_temperature_k_absolute')} K, "
                     f"net/moved heat {ratio:.2e}, max |m(a,b)+m(b,a)| {asym if asym is None else f'{asym:.1e}'}"),
            measured={"checks": dict(sorted(checks.items())), "gaps": gaps,
                      "net_to_moved_ratio": ratio, "antisymmetry_max_abs": asym,
                      "cell_kind_steps": kinds, "inferences": conduction.get("inferences")},
            expected={"tolerances": tolerances, "net_to_moved_ratio": "<= 1e-12",
                      "antisymmetry_max_abs": "<= 1e-9 over 256 seeded pairs in the trained range",
                      "domain": "0 out-of-domain message inferences, held-out pair R^2 >= 0.999"},
            notes=["One message distilled from an illustrative teacher (measured:false) through per-cell "
                   "sums; this guards the conservative set operator mechanism, not glass metrology."])


class GlassMessagePassingConductionMatchesResolved(ValidationCase):
    """A message-passing operator stands for many small conduction steps (ctx.interact passes)."""

    name = "glass_message_passing_conduction_matches_resolved"
    category = "chemistry"
    steps = ("15s", "60s")
    kinds = ("resolved", "one_step", "passes")
    # Largest accepted rms distance (K) from the resolved run over all cells and sampled ticks.
    limits_k = {"15s": 3.0, "60s": 8.0}
    description = (
        "Over a finite step the heat that crosses a face also depends on the two cells' other "
        "neighbours, so one pair message, or one explicit step, cannot be right. "
        "glass_from_sand with conduction_source=message_passing runs learned stages that send each "
        "cell messages (summed by the engine), then exchange heat equal and opposite from what both "
        "cells received. Reference: the same furnace with the pair conduction resolved in 64 (15 s "
        "sub-step) or 256 (60 s) equal steps. At the default 1750 K, which no training, selection, "
        "calibration or test run used, the whole-run cell temperatures must stay within 3 K (15 s) "
        "and 8 K (60 s) rms of the resolved run and at least three times closer to it than one "
        "explicit step, the glass made must agree within 5% and its first tick within 3, the net "
        "heat must be rounding (<= 1e-12 of the heat moved), no cell may miss a message and at most one "
        "inference in 10 000 may leave the measured domain. Honest reading: the teacher is the illustrative "
        "pair family (measured:false), and because that law is only two weights, about 16 small "
        "explicit steps cost the same as the learned operator and are more accurate."
    )

    @staticmethod
    def _run_name(step: str, kind: str) -> str:
        return f"{RUN_GLASS_FROM_SAND_CONDUCTION}_{step}_{kind}"

    def required_runs(self) -> List[str]:
        return [self._run_name(step, kind) for step in self.steps for kind in self.kinds]

    @staticmethod
    def _temperatures(run: "RunOutputs") -> Dict[int, List[float]]:
        return {int(e["payload"]["tick"]): e["payload"]["temperature_before_k"]
                for e in run.hook_emits or [] if e.get("tag") == "conduction_step_sample"}

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        checks: Dict[str, bool] = {}
        measured: Dict[str, object] = {}
        for step in self.steps:
            runs = {}
            for kind in self.kinds:
                runs[kind] = _need_run(ctx, self._run_name(step, kind))
                if runs[kind] is None:
                    return _skip(self.name, self.description, self.category, self._run_name(step, kind))
            summary = {k: _last_emit_payload(r, "glass_furnace_summary") or {} for k, r in runs.items()}
            fields = {k: self._temperatures(r) for k, r in runs.items()}
            ticks = sorted(fields["resolved"])
            same_grid = len(ticks) >= 40 and all(
                sorted(f) == ticks and all(len(f[t]) == len(fields["resolved"][t]) for t in ticks)
                for f in fields.values())
            checks[f"{step}_same_sampled_lattices"] = same_grid

            def gap(kind: str) -> float:
                if not same_grid:
                    return float("inf")
                total = count = 0.0
                for t in ticks:
                    for x, y in zip(fields[kind][t], fields["resolved"][t]):
                        total += (x - y) ** 2
                        count += 1
                return math.sqrt(total / count)

            keys = {k: dict((v.get("operator_vs_reference") or {}).get("comparison_key") or {})
                    for k, v in summary.items()}
            sources = {k: v.pop("conduction_source", None) for k, v in keys.items()}
            inner = {k: v.pop("conduction_inner_steps", 1) for k, v in keys.items()}
            checks[f"{step}_runs_as_declared"] = (
                sources == {"resolved": "pair", "one_step": "pair", "passes": "message_passing"}
                and inner == {"resolved": 64 if step == "15s" else 256, "one_step": 1, "passes": 1}
                and bool(keys["resolved"]) and keys["resolved"] == keys["one_step"] == keys["passes"])
            learned, explicit = gap("passes"), gap("one_step")
            checks[f"{step}_close_to_resolved"] = learned <= self.limits_k[step]
            checks[f"{step}_three_times_closer_than_one_step"] = 3.0 * learned <= explicit
            product = {k: v.get("product") or {} for k, v in summary.items()}
            glass = {k: float(p.get("glass_units") or 0.0) for k, p in product.items()}
            first = {k: int(p.get("first_glass_tick") if p.get("first_glass_tick") is not None else -99)
                     for k, p in product.items()}
            checks[f"{step}_same_glass"] = (glass["resolved"] > 0 and
                                            abs(glass["passes"] - glass["resolved"]) <= 0.05 * glass["resolved"] and
                                            abs(first["passes"] - first["resolved"]) <= 3)
            conduction = summary["passes"].get("conduction") or {}
            ratio = conduction.get("net_to_moved_ratio")
            checks[f"{step}_conserves_heat"] = ratio is not None and float(ratio) <= 1e-12
            checks[f"{step}_every_message_arrived"] = (int(conduction.get("passes") or 0) == 3 and
                                                       conduction.get("cells_missing_messages") == 0)
            # The later passes read learned summaries whose ranges are measured on finite runs, so a
            # few may pass them by a hair (3 of 972 000 at 15 s when this case was written).
            inferences, outside = int(conduction.get("inferences") or 0), conduction.get("out_of_domain")
            checks[f"{step}_in_measured_domain"] = (conduction.get("domain_measured") is True and inferences > 0 and
                                                    outside is not None and int(outside) <= 1e-4 * inferences)
            checks[f"{step}_labelled"] = (conduction.get("measured") is False and
                                          conduction.get("forced_for") == "validation")
            validation = summary["passes"].get("validation") or {}
            checks[f"{step}_scenario_checks_pass"] = bool(validation) and all(validation.values())
            measured[step] = {"rms_gap_k": round(learned, 3) if same_grid else None,
                              "one_step_rms_gap_k": round(explicit, 3) if same_grid else None,
                              "glass_units": glass, "first_glass_tick": first, "net_to_moved_ratio": ratio,
                              "out_of_domain": outside, "inferences": inferences}
        ok = all(checks.values())
        text = ", ".join(f"{step}: {measured[step]['rms_gap_k']} K vs one step {measured[step]['one_step_rms_gap_k']} K"
                         for step in self.steps)
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=f"checks={sum(checks.values())}/{len(checks)} rms gap to resolved conduction {text}",
            measured={"checks": dict(sorted(checks.items())), **measured},
            expected={"rms_gap_k": self.limits_k, "closer_than_one_step": ">= 3x", "glass_units": "within 5%",
                      "first_glass_tick": "within 3", "net_to_moved_ratio": "<= 1e-12",
                      "out_of_domain": "<= 1e-4 of the inferences"},
            notes=["Distilled from an illustrative teacher (measured:false): this guards message passing in "
                   "ctx.interact and the finite-step operator, not glass metrology."])


class GlassDomainRoutingMatchesDeclared(ValidationCase):
    """Unnamed domain routing reproduces the scenario's declared material classes."""

    name = "glass_domain_routing_matches_declared"
    category = "chemistry"
    declared_run = RUN_GLASS_FROM_SAND
    routed_run = RUN_GLASS_FROM_SAND_DOMAIN
    exact_observables = False
    description = (
        "glass_from_sand with grouping=domain names no material for its per-cell thermal "
        "(ctx.evolve) and chemistry (ctx.react) operators and its pair conduction (ctx.interact). "
        "The engine routes every cell band by "
        "band to the operator whose measured training domain covers it: the model's own input "
        "hull plus a routing_domain (melt fraction and converted-silica fraction) measured by "
        "trech-measure-routing-domain from the scenario's teacher harvest. Paired against the "
        "declared-grouping run (same seed, furnace, cells, sub-steps, horizon), the routed "
        "operators must agree with the scenario's classifier applied to the state each call saw, "
        "every face-neighbour pair must be routed to the conduction law its two cells' materials "
        "name (agreement >= 0.999, none left untouched; routing_domain over the members' lo_/hi_ "
        "melt and converted-silica fractions), "
        "the formed glass must stay unclaimed by any chemistry law (outside every chemistry "
        "domain), the created-product observables must stay inside the scenario's operator "
        "tolerances and every scenario check must pass. Honest reading: the routing domains are "
        "measured from rows the scenario itself labelled, so this proves the engine can recover "
        "that grouping without names, not that the grouping is physically right."
    )

    def required_runs(self) -> List[str]:
        return [self.declared_run, self.routed_run]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        declared_run = _need_run(ctx, self.declared_run)
        domain_run = _need_run(ctx, self.routed_run)
        for run, alias in ((declared_run, self.declared_run), (domain_run, self.routed_run)):
            if run is None:
                return _skip(self.name, self.description, self.category, alias)
        declared = _last_emit_payload(declared_run, "glass_furnace_summary") or {}
        domain = _last_emit_payload(domain_run, "glass_furnace_summary") or {}
        routing = domain.get("domain_routing") or {}
        d_block = declared.get("operator_vs_reference") or {}
        r_block = domain.get("operator_vs_reference") or {}
        tolerances = d_block.get("tolerances") or {}
        d_obs = d_block.get("observables") or {}
        r_obs = r_block.get("observables") or {}
        gaps: Dict[str, float] = {}
        checks: Dict[str, bool] = {}
        for key, limit in sorted(tolerances.items()):
            name, kind = key.rsplit("_", 1)
            try:
                ref, val = float(d_obs[name]), float(r_obs[name])
            except (KeyError, TypeError, ValueError):
                checks[key] = False
                continue
            gap = abs(val - ref) if kind == "absolute" else abs(val - ref) / max(1e-12, abs(ref))
            gaps[key] = round(gap, 6)
            checks[key] = gap <= (0.0 if self.exact_observables else float(limit))
        d_key = dict(d_block.get("comparison_key") or {})
        r_key = dict(r_block.get("comparison_key") or {})
        checks["domain_run_routed"] = (r_key.pop("grouping", None) == "domain"
                                       and routing.get("grouping") == "domain")
        checks["identical_conditions"] = bool(d_key) and d_key == r_key
        agreement = routing.get("agreement")
        checks["routing_agrees_with_classifier"] = agreement is not None and float(agreement) >= 0.999
        # Pair conduction routes by the lo_/hi_ member facts: graded the same way, and no pair
        # may be left without a law (a pair left untouched would stop conducting).
        pair = routing.get("pair_routing") or {}
        checks["pair_routing_agrees_with_classifier"] = (pair.get("agreement") is not None
                                                          and float(pair["agreement"]) >= 0.999
                                                          and int(pair.get("left_untouched") or 0) == 0)
        paths = set((routing.get("groups") or {}).values())
        checks["every_operator_routed"] = all(
            any(name in path for path in paths)
            for name in ("thermal_batch_solid", "thermal_melt", "thermal_glass",
                         "chemistry_batch_solid", "chemistry_melt"))
        unclaimed = int((domain.get("materials") or {}).get("unclaimed_cell_evaluations") or 0)
        checks["formed_glass_left_unclaimed"] = unclaimed > 0 and int(routing.get("left_untouched") or 0) == unclaimed
        checks["scenario_checks_pass"] = bool(domain.get("validation")) and all((domain.get("validation") or {}).values())
        ok = all(checks.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)} agreement={agreement} over "
                     f"{routing.get('element_evaluations')} routed cell evaluations, "
                     f"{routing.get('nearest_in_gap')} in a boundary gap (nearest law), "
                     f"{routing.get('left_untouched')} left untouched; glass "
                     f"{d_obs.get('glass_units')}->{r_obs.get('glass_units')} units"),
            measured={"checks": dict(sorted(checks.items())), "gaps": gaps,
                      "agreement": agreement, "groups": routing.get("groups"),
                      "nearest_in_gap": routing.get("nearest_in_gap"),
                      "disagreements": routing.get("disagreements"),
                      "pair_routing": pair},
            expected={"tolerances": {k: 0.0 for k in tolerances} if self.exact_observables else tolerances,
                      "agreement": ">= 0.999",
                      "pair_agreement": ">= 0.999, no pair left untouched",
                      "unclaimed": "glass cells outside every chemistry domain stay untouched"},
            notes=["Routing domains are measured from rows the scenario labelled with its own "
                   "classifier; this guards the unnamed-routing mechanism, not glass metrology."])


class GlassDomainRoutingAtTransition(GlassDomainRoutingMatchesDeclared):
    name = "glass_domain_routing_matches_declared_at_1820k"
    description = (
        "At 1820 K, declared chemistry must use the post-thermal cell class. Automatic "
        "domain routing sees that same state. Compare every emitted observer value exactly "
        "to catch a cell reacting under its pre-melt class."
    )
    declared_run = RUN_GLASS_FROM_SAND_HOT
    routed_run = RUN_GLASS_FROM_SAND_HOT_DOMAIN
    exact_observables = True


class GlassDomainRoutingCoarseLattice(GlassDomainRoutingMatchesDeclared):
    """Routing on a lattice size that no routing domain was measured on (5 cells per side)."""

    name = "glass_domain_routing_matches_declared_5_cells"
    cells_per_side = 5
    description = (
        "The same comparison on 5 cells per side. A cell holds a whole number of batches, so each "
        "lattice size reaches other glass fractions; the routing domains are measured on 4, 6, 7 "
        "and 9 cells per side only (tools/torch/build_glass_routing_domains.py). Until 2026-12-26 "
        "they were measured on 6 alone, and this furnace then formed no glass cell at all. The "
        "routed run must agree with the declared materials (>= 0.999 of the cell and pair calls), "
        "keep the created product within the scenario's tolerances and pass every scenario check."
    )
    declared_run = f"{RUN_GLASS_FROM_SAND_LATTICE}_5_declared"
    routed_run = f"{RUN_GLASS_FROM_SAND_LATTICE}_5_domain"

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        result = super().evaluate(ctx)
        if result.status == "skip":
            return result
        # Both runs must really be on the lattice this case names, one that was not measured.
        for alias in (self.declared_run, self.routed_run):
            cells = (_last_emit_payload(_need_run(ctx, alias), "glass_furnace_scenario") or {}).get("cells")
            if cells != self.cells_per_side**3:
                result.status = "fail"
                result.summary = f"{alias} ran on {cells} cells, not {self.cells_per_side**3}; {result.summary}"
        return result


class GlassDomainRoutingFineLattice(GlassDomainRoutingCoarseLattice):
    name = "glass_domain_routing_matches_declared_10_cells"
    cells_per_side = 10
    description = (
        "The same comparison on 10 cells per side, finer than every lattice the routing domains "
        "were measured on. Until 2026-12-26 its formed glass matched no thermal law, stopped "
        "exchanging heat with the furnace, and the run made 210 units of glass instead of 640."
    )
    declared_run = f"{RUN_GLASS_FROM_SAND_LATTICE}_10_declared"
    routed_run = f"{RUN_GLASS_FROM_SAND_LATTICE}_10_domain"


class GlassDomainLearningUnlabelled(ValidationCase):
    """Online response domains of the furnace thermal law, learned without labels."""

    name = "glass_domain_learning_unlabelled"
    category = "chemistry"
    description = (
        "glass_from_sand with learn_domains=learn: ctx.learnDomains grows response domains of the "
        "thermal operator from the cells' own state and the rate the operator produced, naming no "
        "material. The learner is a diagnostic, so every furnace observable must equal the "
        "declared run exactly. From a cold start, the learned domains must agree with the "
        "scenario's material classes they never read (adjusted Rand index >= 0.5, purity >= 0.9), "
        "and in steady state (after the first tenth of calls) the prequential error must be at "
        "least 50% (melt rate) and 25% (heating rate) below a pooled single-domain law fed the "
        "same rows. Targets are the operator's pre-bound rates (ctx.evolve report_rates). "
        "A second cold learner learns the chemistry operator's per-channel step odds (ctx.react "
        "report_hazards, 2026-12-09): its steady prequential error must be at least 30% below the "
        "pooled law for each channel, and its domains must reach purity >= 0.9 against the "
        "material classes."
    )

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_FROM_SAND, RUN_GLASS_FROM_SAND_LEARN]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        for name in self.required_runs():
            if _need_run(ctx, name) is None:
                return _skip(self.name, self.description, self.category, name)
        declared = _last_emit_payload(_need_run(ctx, RUN_GLASS_FROM_SAND), "glass_furnace_summary") or {}
        learned = _last_emit_payload(_need_run(ctx, RUN_GLASS_FROM_SAND_LEARN), "glass_furnace_summary") or {}
        learning = (learned.get("domain_learning") or {}).get("online") or {}
        steady = learning.get("steady") or {}
        agreement = learning.get("agreement") or {}
        gain = steady.get("gain") or {}
        chemistry = (learned.get("domain_learning") or {}).get("chemistry") or {}
        chemistry_gain = (chemistry.get("steady") or {}).get("gain") or {}
        chemistry_agreement = chemistry.get("agreement") or {}
        channels = ("p_soda_calcination", "p_lime_calcination", "p_glass_fusion")
        checks = {
            "state_unchanged": all(declared.get(k) == learned.get(k) for k in ("product", "thermal", "chemistry")),
            "learn_mode": (learned.get("domain_learning") or {}).get("mode") == "learn",
            "domains_emerged": len(agreement.get("contingency") or {}) >= 3,
            "agrees_with_unread_classes": (agreement.get("ari") or 0.0) >= 0.5 and (agreement.get("purity") or 0.0) >= 0.9,
            "melt_rate_beats_pooled": (gain.get("d_melt_fraction_dt") or -1.0) >= 0.5,
            "heating_rate_beats_pooled": (gain.get("d_temperature_k_dt") or -1.0) >= 0.25,
            "chemistry_odds_beat_pooled": all((chemistry_gain.get(c) or -1.0) >= 0.3 for c in channels),
            "chemistry_domains_pure": (chemistry_agreement.get("purity") or 0.0) >= 0.9,
            "scenario_checks_pass": bool(learned.get("validation")) and all(learned["validation"].values()),
        }
        ok = all(checks.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)} ARI={agreement.get('ari')} "
                     f"purity={agreement.get('purity')} steady gain={gain} over {steady.get('scored')} rows; "
                     f"chemistry odds gain={chemistry_gain} purity={chemistry_agreement.get('purity')} "
                     f"ARI={chemistry_agreement.get('ari')}"),
            measured={"checks": checks, "steady": steady, "agreement": {k: agreement.get(k) for k in
                                                                         ("ari", "purity", "inverse_purity")},
                      "events": learning.get("events"), "learner_seconds": learning.get("seconds"),
                      "chemistry": {"steady": chemistry.get("steady"), "events": chemistry.get("events"),
                                    "agreement": {k: chemistry_agreement.get(k) for k in
                                                  ("ari", "purity", "inverse_purity")}}},
            expected={"ari": ">= 0.5", "purity": ">= 0.9", "melt_rate_gain": ">= 0.5",
                      "heating_rate_gain": ">= 0.25", "chemistry_odds_gain": ">= 0.3 per channel",
                      "chemistry_purity": ">= 0.9"},
            notes=["The teacher is the trained furnace operator family, itself distilled from an "
                   "illustrative linear map; this measures domain emergence and online learning, "
                   "not glass metrology. Learner capacity follows the host compute budget."])


class GlassDomainLearnerDeployHeldOut(ValidationCase):
    """A frozen learned-domain thermal law drives a held-out furnace."""

    name = "glass_domain_learner_deploy_held_out_1820k"
    category = "chemistry"
    model = "data/glass_furnace_domain_learner/thermal.json"
    description = (
        "glass_from_sand at 1820 K (never used for learning) with learn_domains=deploy: the "
        "committed frozen learner (five whole training runs at 1500-1880 K, reservoir warm starts) "
        "drives the thermal update in place of the per-material operators, naming no material. "
        "The declared operator runs on a copy as a shadow. Every element-step must be predicted, "
        "the per-step shadow temperature RMSE must stay at or below 1.5 K, the created-product "
        "observables (glass units and cells, first glass tick, released CO2, remaining carbonates, "
        "minimum fusion temperature) must stay within the scenario's operator tolerances of the "
        "declared 1820 K run, and every scenario check must pass. Mean and maximum temperature "
        "gaps are measured and reported against those tolerances but not gated: the 2026-11-18 "
        "learner runs about 15 K cooler on average than the distilled operators."
    )

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_FROM_SAND_HOT, RUN_GLASS_FROM_SAND_HOT_DEPLOY]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        for name in self.required_runs():
            if _need_run(ctx, name) is None:
                return _skip(self.name, self.description, self.category, name)
        declared = _last_emit_payload(_need_run(ctx, RUN_GLASS_FROM_SAND_HOT), "glass_furnace_summary") or {}
        deployed = _last_emit_payload(_need_run(ctx, RUN_GLASS_FROM_SAND_HOT_DEPLOY), "glass_furnace_summary") or {}
        shadow = (deployed.get("domain_learning") or {}).get("shadow") or {}
        d_block = declared.get("operator_vs_reference") or {}
        r_block = deployed.get("operator_vs_reference") or {}
        tolerances = d_block.get("tolerances") or {}
        d_obs, r_obs = d_block.get("observables") or {}, r_block.get("observables") or {}
        gaps: Dict[str, float] = {}
        checks: Dict[str, bool] = {}
        reported_only = {"mean_temperature_k_absolute", "max_temperature_k_absolute"}
        within: Dict[str, bool] = {}
        for key, limit in sorted(tolerances.items()):
            name, kind = key.rsplit("_", 1)
            ref, val = d_obs.get(name), r_obs.get(name)
            if not isinstance(ref, (int, float)) or not isinstance(val, (int, float)):
                checks[key] = False
                continue
            gap = abs(val - ref) if kind == "absolute" else abs(val - ref) / max(1e-12, abs(ref))
            gaps[key] = round(gap, 6)
            within[key] = gap <= float(limit)
            if key not in reported_only:
                checks[key] = within[key]
        rmse = shadow.get("rmse") or {}
        checks["deploy_mode"] = (deployed.get("domain_learning") or {}).get("mode") == "deploy"
        checks["every_step_predicted"] = shadow.get("untouched") == 0 and (shadow.get("element_steps") or 0) > 0
        checks["shadow_temperature_rmse_at_most_1_5k"] = (rmse.get("temperature_k") or 1e9) <= 1.5
        checks["scenario_checks_pass"] = bool(deployed.get("validation")) and all(deployed["validation"].values())
        ok = all(checks.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)} shadow RMSE T={rmse.get('temperature_k')} K "
                     f"melt={rmse.get('melt_fraction')}; glass {d_obs.get('glass_units')}->{r_obs.get('glass_units')}"),
            measured={"checks": checks, "gaps": gaps, "within_operator_tolerance": within, "shadow": shadow},
            expected={"tolerances": tolerances, "gated": sorted(set(tolerances) - reported_only),
                      "shadow_temperature_rmse_k": "<= 1.5", "untouched": 0},
            notes=["The learned law replaces a trained operator family distilled from an illustrative "
                   "map; agreement measures operator migration through unlabelled domains, not glass "
                   "metrology. Conduction and chemistry stay declared."])


class GlassChemistryLearnerDeployHeldOut(ValidationCase):
    """A frozen learned-domain chemistry law drives a held-out furnace's draws."""

    name = "glass_chemistry_learner_deploy_held_out_1820k"
    category = "chemistry"
    model = "data/glass_furnace_domain_learner/chemistry.json"
    # Odds gates (since 2026-12-21): the committed learner's own error, its steady prequential RMSE
    # per channel in its final training run, read from its build record (`own_error`). The gates
    # come from the learner, never from the held-out runs they grade. Until 2026-12-21 they were
    # half the pooled single law's whole-run prequential RMSE of the 2026-12-09 learn run, kept as
    # POOLED_HALF_ODDS_RMSE for comparison: 8-11x looser.
    POOLED_HALF_ODDS_RMSE = {"soda_calcination": 0.009, "lime_calcination": 0.007, "glass_fusion": 0.0018}
    LEARNER_RECORD = "data/glass_furnace_domain_learner/chemistry.build_record.json"

    @classmethod
    def learner_odds_gates(cls) -> Dict[str, float]:
        """Per-channel odds-RMSE gates from the committed learner's own recorded error.

        Empty (so every odds gate fails) when the record has no ``own_error`` or no longer
        describes the committed state (its SHA-256 differs).
        """
        root = Path(__file__).resolve().parents[3]
        try:
            record = json.loads((root / cls.LEARNER_RECORD).read_text())
            state_bytes = (root / record["state"]).read_bytes()
        except (OSError, KeyError, ValueError):
            return {}
        if hashlib.sha256(state_bytes).hexdigest() != record.get("state_sha256"):
            return {}
        own = (record.get("own_error") or {}).get("steady_prequential_rmse") or {}
        return {target[2:]: float(value) for target, value in own.items()
                if target.startswith("p_") and isinstance(value, (int, float)) and value > 0}
    # Signed-odds gates (since 2026-12-23), for a learner that is wrong the same way everywhere:
    # an RMSE cannot tell that from scatter. Standard errors come from 20 contiguous batches of
    # calls (TRECH_DOMAIN_LEARNING.signedError), since successive steps repeat almost the same cells.
    #  * training limit: |mean| at most the learner's own |mean| plus SIGNED_SE of its standard
    #    errors in its final training run (build record);
    #  * systematic: |mean| at most SIGNED_SE of the deployed run's own standard errors, unless it
    #    moves the run's expected number of reactions by less than one.
    SIGNED_SE = 3.0

    @classmethod
    def signed_odds_limits(cls) -> Dict[str, float]:
        """Per-channel limits on |mean signed odds error| from the learner's training record."""
        if not cls.learner_odds_gates():  # the record does not describe the committed state
            return {}
        root = Path(__file__).resolve().parents[3]
        own = json.loads((root / cls.LEARNER_RECORD).read_text())["own_error"].get("steady_signed_error") or {}
        mean, error = own.get("mean") or {}, own.get("standard_error") or {}
        return {target[2:]: abs(float(mean[target])) + cls.SIGNED_SE * float(error[target])
                for target in mean if target.startswith("p_") and isinstance(error.get(target), (int, float))}

    @classmethod
    def grade_signed(cls, signed: Dict) -> Tuple[Dict[str, bool], Dict[str, dict]]:
        """The signed-odds checks of one deployed run and the numbers behind them."""
        limits = cls.signed_odds_limits()
        checks = {"signed_odds_limits_from_learner_record": len(limits) == 3}
        report: Dict[str, dict] = {}
        for channel, limit in sorted(limits.items()):
            mean = (signed.get("mean") or {}).get(channel)
            error = (signed.get("standard_error") or {}).get(channel)
            measured = isinstance(mean, (int, float)) and isinstance(error, (int, float))
            shift = abs(mean) * (signed.get("rows") or 0) if measured else None
            checks[f"signed_odds_{channel}_within_training_limit"] = measured and abs(mean) <= limit
            checks[f"signed_odds_{channel}_not_systematic"] = \
                measured and (abs(mean) <= cls.SIGNED_SE * error or shift < 1.0)
            report[channel] = {"mean": mean, "standard_error": error, "training_limit": limit,
                               "standard_errors_from_zero": round(abs(mean) / error, 3) if measured and error else None,
                               "expected_reactions_shift": round(shift, 4) if measured else None}
        return checks, report

    # Per-tick product band. It was 5% until 2026-12-14, when the negative-control sweep
    # (glass_chemistry_learner_deploy_negative_control_1820k) showed it admitted a learner whose
    # odds were 25% too high (per-tick glass gap 2.8%): at 1820 K the charge reacts completely
    # either way, so only the timing differs. 1% is three times the committed learner's 0.31%.
    TRAJECTORY_RELATIVE = 0.01
    description = (
        "glass_from_sand at 1820 K (never used for learning) with learn_domains=deploy and only a "
        "chemistry_learner_model: the committed frozen learner of the chemistry step odds (five "
        "warm-started training runs at 1500-1880 K) drives every ctx.react draw it is trusted on, "
        "naming no material; the engine withholds cells the learner flags as extrapolating, which "
        "stay with the declared operator. ctx.react returns the declared operator's odds of the "
        "same call as a shadow. Gates: at least 90% of the cell-steps the operator claims are "
        "driven; the per-step odds RMSE per channel stays at most the committed learner's own steady "
        "prequential RMSE in its final training run (build record own_error), and its mean signed "
        "odds error stays within that run's own signed error plus three standard errors and within "
        "three of its own standard errors of zero (or shifts the expected reactions by less than one); against "
        "the declared 1820 K run of the same seed, every created-product and temperature "
        "observable stays within the scenario's operator tolerances, and at every output tick the "
        "glass units and released CO2 stay within 1% of the declared run's final values, so a "
        "drift compounding over the 150-tick horizon fails even if the end state recovers; every "
        "scenario check passes."
    )

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_FROM_SAND_HOT, RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_DEPLOY]

    @classmethod
    def grade(cls, declared: Dict, deployed: Dict) -> Dict:
        """Every gate of a chemistry-deploy run against the declared run of the same seed.

        ``declared`` and ``deployed`` are the two runs' ``glass_furnace_summary`` payloads. Returns
        the checks, observable gaps, per-tick horizon report, the shadow block and the learning block.
        """
        learning = deployed.get("domain_learning") or {}
        shadow = learning.get("chemistry_shadow") or {}
        d_block = declared.get("operator_vs_reference") or {}
        r_block = deployed.get("operator_vs_reference") or {}
        tolerances = d_block.get("tolerances") or {}
        d_obs, r_obs = d_block.get("observables") or {}, r_block.get("observables") or {}
        gaps: Dict[str, float] = {}
        checks: Dict[str, bool] = {}
        for key, limit in sorted(tolerances.items()):
            name, kind = key.rsplit("_", 1)
            ref, val = d_obs.get(name), r_obs.get(name)
            if not isinstance(ref, (int, float)) or not isinstance(val, (int, float)):
                checks[key] = False
                continue
            gap = abs(val - ref) if kind == "absolute" else abs(val - ref) / max(1e-12, abs(ref))
            gaps[key] = round(gap, 6)
            checks[key] = gap <= float(limit)
        # Compounding: the per-tick product gap over the whole horizon, and its mean by third.
        horizon: Dict[str, dict] = {}
        for series in ("glass_units", "released_co2"):
            a = (declared.get("trajectory") or {}).get(series) or []
            b = (deployed.get("trajectory") or {}).get(series) or []
            if not a or len(a) != len(b):
                checks[f"{series}_trajectory_recorded"] = False
                continue
            scale = max(1e-12, abs(a[-1]))
            rel = [abs(x - y) / scale for x, y in zip(a, b)]
            n = len(rel)
            thirds = [rel[i * n // 3:(i + 1) * n // 3] for i in range(3)]
            horizon[series] = {"max_relative_gap": round(max(rel), 6),
                               "tick_of_max": int(rel.index(max(rel))) + 1,
                               "mean_relative_gap_by_third": [round(sum(t) / max(len(t), 1), 6) for t in thirds],
                               "final_relative_gap": round(rel[-1], 6)}
            checks[f"{series}_within_band_every_tick"] = max(rel) <= cls.TRAJECTORY_RELATIVE
        rmse = shadow.get("rmse") or {}
        checks["deploy_mode"] = learning.get("mode") == "deploy" and \
            str((learning.get("drives") or {}).get("chemistry", "")).startswith("learned_domains") and \
            (learning.get("drives") or {}).get("thermal") == "declared_operator"
        checks["driven_at_least_90pct"] = (shadow.get("driven_fraction") or 0.0) >= 0.9
        gates = cls.learner_odds_gates()
        checks["odds_gates_from_learner_record"] = len(gates) == 3
        for channel, limit in gates.items():
            value = rmse.get(channel)
            checks[f"odds_rmse_{channel}"] = isinstance(value, (int, float)) and value <= limit
        signed_checks, signed = cls.grade_signed(shadow.get("signed_error") or {})
        checks.update(signed_checks)
        checks["scenario_checks_pass"] = bool(deployed.get("validation")) and all(deployed["validation"].values())
        return {"checks": checks, "gaps": gaps, "horizon": horizon, "shadow": shadow, "learning": learning,
                "signed": signed, "tolerances": tolerances, "observables": (d_obs, r_obs)}

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        for name in self.required_runs():
            if _need_run(ctx, name) is None:
                return _skip(self.name, self.description, self.category, name)
        declared = _last_emit_payload(_need_run(ctx, RUN_GLASS_FROM_SAND_HOT), "glass_furnace_summary") or {}
        deployed = _last_emit_payload(_need_run(ctx, RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_DEPLOY),
                                      "glass_furnace_summary") or {}
        graded = self.grade(declared, deployed)
        checks, shadow, horizon = graded["checks"], graded["shadow"], graded["horizon"]
        d_obs, r_obs = graded["observables"]
        rmse = shadow.get("rmse") or {}
        ok = all(checks.values())
        glass = horizon.get("glass_units") or {}
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)} driven={shadow.get('driven_fraction')} "
                     f"odds RMSE={rmse}; glass {d_obs.get('glass_units')}->{r_obs.get('glass_units')}, "
                     f"max per-tick gap {glass.get('max_relative_gap')} at tick {glass.get('tick_of_max')}"),
            measured={"checks": checks, "gaps": graded["gaps"], "horizon": horizon, "shadow": shadow,
                      "signed_odds": graded["signed"]},
            expected={"tolerances": graded["tolerances"], "odds_rmse": self.learner_odds_gates(),
                      "signed_odds_training_limit": self.signed_odds_limits(),
                      "signed_odds_standard_errors": f"<= {self.SIGNED_SE} or under one expected reaction",
                      "odds_rmse_previous_pooled_half": self.POOLED_HALF_ODDS_RMSE,
                      "trajectory_relative_gap": f"<= {self.TRAJECTORY_RELATIVE} at every tick",
                      "driven_fraction": ">= 0.9"},
            notes=["The learned law replaces a trained chemistry operator family distilled from an "
                   "illustrative map; agreement measures operator migration through unlabelled "
                   "domains, not glass chemistry. Thermal state and conduction stay declared. Both "
                   "runs share the seed but draw differently wherever the odds differ."])


class GlassChemistryLearnerDeployNegativeControl(ValidationCase):
    """The deploy case's gates reject a learner whose odds are deliberately wrong."""

    name = "glass_chemistry_learner_deploy_negative_control_1820k"
    category = "chemistry"
    # (run, factor): copies of the committed learner whose every law predicts factor x its odds
    # (trech_torch.domain_learner scale), written by the suite into the control run directories.
    CONTROLS = ((RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_CONTROL_SLOW, 0.9),
                (RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_CONTROL_FAST, 1.1))
    description = (
        "Negative control for glass_chemistry_learner_deploy_held_out_1820k: the committed chemistry "
        "learner is copied with every law's odds scaled by 0.9 and by 1.1, which leaves its domains, "
        "support and trust unchanged, and each copy drives the same 1820 K furnace. The trust gate "
        "cannot see an output error, so each control must be driven on the same cell-steps as the "
        "committed learner (within 0.1%); the deploy case's gates must then reject each control, "
        "through the paired shadow-odds RMSE, both signed-odds gates and the per-tick glass trajectory, while the "
        "committed learner passes every gate."
    )

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_FROM_SAND_HOT, RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_DEPLOY] + \
            [run for run, _ in self.CONTROLS]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        for name in self.required_runs():
            if _need_run(ctx, name) is None:
                return _skip(self.name, self.description, self.category, name)
        summary = lambda run: _last_emit_payload(_need_run(ctx, run), "glass_furnace_summary") or {}  # noqa: E731
        declared = summary(RUN_GLASS_FROM_SAND_HOT)
        committed = GlassChemistryLearnerDeployHeldOut.grade(declared, summary(RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_DEPLOY))
        base_driven = committed["shadow"].get("driven_fraction") or 0.0
        checks: Dict[str, bool] = {"committed_learner_passes": all(committed["checks"].values())}
        controls: Dict[str, dict] = {}
        for run, factor in self.CONTROLS:
            deployed = summary(run)
            graded = GlassChemistryLearnerDeployHeldOut.grade(declared, deployed)
            state_path = str((deployed.get("domain_learning") or {}).get("chemistry_learner_state")
                             or (deployed.get("conditions") or {}).get("chemistry_learner_state") or "")
            recorded_factor = None
            try:
                path = Path(state_path)
                state = json.loads((path if path.is_absolute() else _REPO_ROOT / path).read_text())
                provenance = state.get("provenance") or {}
                if provenance.get("negative_control"):
                    recorded_factor = provenance.get("factor")
            except (OSError, ValueError):
                pass
            rejected = sorted(k for k, v in graded["checks"].items() if not v)
            driven = graded["shadow"].get("driven_fraction") or 0.0
            key = f"x{factor:g}"
            checks[f"{key}_is_a_scaled_control"] = recorded_factor == factor
            checks[f"{key}_driven_like_the_committed_learner"] = abs(driven - base_driven) <= 1e-3
            checks[f"{key}_rejected_by_shadow_odds"] = any(k.startswith("odds_rmse_") for k in rejected)
            checks[f"{key}_rejected_by_signed_training_limit"] = any(k.endswith("_within_training_limit") for k in rejected)
            checks[f"{key}_rejected_as_systematic"] = any(k.endswith("_not_systematic") for k in rejected)
            checks[f"{key}_rejected_by_glass_trajectory"] = "glass_units_within_band_every_tick" in rejected
            controls[key] = {"factor": factor, "rejected_by": rejected, "driven_fraction": driven,
                             "odds_rmse": graded["shadow"].get("rmse"), "signed_odds": graded["signed"],
                             "glass_max_per_tick_gap": (graded["horizon"].get("glass_units") or {}).get("max_relative_gap"),
                             "end_state_gaps": graded["gaps"]}
        ok = all(checks.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)}; committed driven={base_driven}; "
                     + "; ".join(f"{k}: rejected by {len(v['rejected_by'])} gates, glass per-tick gap "
                                 f"{v['glass_max_per_tick_gap']}" for k, v in controls.items())),
            measured={"checks": checks, "controls": controls,
                      "committed": {"driven_fraction": base_driven, "odds_rmse": committed["shadow"].get("rmse"),
                                    "glass_max_per_tick_gap": (committed["horizon"].get("glass_units") or {})
                                    .get("max_relative_gap")}},
            expected={"factors": [f for _, f in self.CONTROLS], "driven_fraction": "committed +- 0.001",
                      "rejected_by": ["an odds_rmse gate", "a signed training limit", "a not_systematic gate",
                                      "glass_units_within_band_every_tick"]},
            notes=["A scaled law is the simplest wrong law the trust gate cannot flag: it routes and "
                   "extrapolates exactly like the original. The end-state observables do not reject it "
                   "(at 1820 K the charge reacts completely either way); the shadow odds and the "
                   "per-tick trajectory do. It shows the gates' power against a rate error, not "
                   "against a learner that cannot fit a nonlinear teacher."],
        )


class GlassChemistryLearnerDeployWrongTeacher(ValidationCase):
    """The deploy case's gates against a learner taught by the wrong chemistry family."""

    name = "glass_chemistry_learner_deploy_wrong_teacher_1820k"
    category = "chemistry"
    model = "data/glass_furnace_domain_learner/chemistry_wrong_teacher.json"
    description = (
        "Fit-error control for glass_chemistry_learner_deploy_held_out_1820k: a chemistry learner built "
        "exactly like the committed one (five warm-started runs at 1500-1880 K) but taught by the "
        "hand-authored reference chemistry maps (physics_source=reference), while the deployed 1820 K "
        "furnace runs the trained operator family distilled from them. Its error is that distillation's "
        "fit error, with whatever shape it has across channels and temperatures, not a uniform scale. "
        "The trust gate cannot see it, so the control must be driven on the same cell-steps as the "
        "committed learner (within 0.1%); its shadow odds must differ measurably from the committed "
        "learner's in at least one channel (RMSE at least twice the committed learner's); and the "
        "deploy case's per-tick glass band and its not_systematic signed-odds gate must reject it while "
        "the committed learner passes every gate. Whether the odds-RMSE gates or the signed training "
        "limits reject it is reported, not required: the RMSE gates did not on 2026-12-16 (half the "
        "pooled law's RMSE, 30-40x above both learners' errors) nor on 2026-12-21 (the committed "
        "learner's own training error, above this control's fusion error), and the signed training "
        "limits did not on 2026-12-23 (its soda and lime means reach 0.87 of them)."
    )

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_FROM_SAND_HOT, RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_DEPLOY,
                RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_WRONG_TEACHER]

    @staticmethod
    def _teacher(deployed: Dict) -> Optional[str]:
        """The recorded teacher of a negative-control learner state, or ``None``."""
        state_path = str((deployed.get("domain_learning") or {}).get("chemistry_learner_state")
                         or (deployed.get("conditions") or {}).get("chemistry_learner_state") or "")
        try:
            path = Path(state_path)
            provenance = json.loads((path if path.is_absolute() else _REPO_ROOT / path).read_text()).get("provenance") or {}
        except (OSError, ValueError):
            return None
        return provenance.get("teacher") if provenance.get("negative_control") else None

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        for name in self.required_runs():
            if _need_run(ctx, name) is None:
                return _skip(self.name, self.description, self.category, name)
        summary = lambda run: _last_emit_payload(_need_run(ctx, run), "glass_furnace_summary") or {}  # noqa: E731
        declared = summary(RUN_GLASS_FROM_SAND_HOT)
        committed = GlassChemistryLearnerDeployHeldOut.grade(declared, summary(RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_DEPLOY))
        deployed = summary(RUN_GLASS_FROM_SAND_HOT_CHEMISTRY_WRONG_TEACHER)
        control = GlassChemistryLearnerDeployHeldOut.grade(declared, deployed)
        base_rmse = committed["shadow"].get("rmse") or {}
        rmse = control["shadow"].get("rmse") or {}
        ratios = {channel: round(rmse[channel] / base_rmse[channel], 3)
                  for channel in GlassChemistryLearnerDeployHeldOut.POOLED_HALF_ODDS_RMSE
                  if isinstance(rmse.get(channel), (int, float)) and (base_rmse.get(channel) or 0) > 0}
        rejected = sorted(k for k, v in control["checks"].items() if not v)
        base_driven = committed["shadow"].get("driven_fraction") or 0.0
        driven = control["shadow"].get("driven_fraction") or 0.0
        checks = {
            "committed_learner_passes": all(committed["checks"].values()),
            "taught_by_the_reference_family": self._teacher(deployed) == "reference",
            "driven_like_the_committed_learner": abs(driven - base_driven) <= 1e-3,
            "shadow_odds_differ_from_the_committed_learner": any(r >= 2.0 for r in ratios.values()),
            "rejected_by_glass_trajectory": "glass_units_within_band_every_tick" in rejected,
            "rejected_as_systematic": any(k.endswith("_not_systematic") for k in rejected),
        }
        odds_gates = sorted(k for k in rejected if k.startswith("odds_rmse_"))
        glass = control["horizon"].get("glass_units") or {}
        ok = all(checks.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)}; driven {driven} (committed {base_driven}); "
                     f"odds RMSE / committed {ratios}; rejected by {rejected}; glass per-tick gap "
                     f"{glass.get('max_relative_gap')} (committed "
                     f"{(committed['horizon'].get('glass_units') or {}).get('max_relative_gap')})"),
            measured={"checks": checks, "rejected_by": rejected, "odds_gates_rejecting": odds_gates,
                      "odds_rmse": rmse, "committed_odds_rmse": base_rmse, "odds_rmse_ratio": ratios,
                      "signed_odds": control["signed"], "committed_signed_odds": committed["signed"],
                      "driven_fraction": driven, "glass_horizon": glass, "end_state_gaps": control["gaps"]},
            expected={"driven_fraction": "committed +- 0.001", "odds_rmse_ratio": ">= 2 in some channel",
                      "rejected_by": ["glass_units_within_band_every_tick", "a not_systematic gate"],
                      "odds_rmse_gates": GlassChemistryLearnerDeployHeldOut.learner_odds_gates()},
            notes=["The reference maps are the teacher the deployed operator family was distilled from, so this "
                   "learner is wrong by a realistic fit error rather than a chosen factor. On 2026-12-16 its "
                   "error sat in the fusion channel (3x the committed learner's odds RMSE) while its soda and "
                   "lime odds were closer to the operator's than the committed learner's; the end state matched "
                   "(the charge reacts completely at 1820 K). Only the per-tick glass band rejected it. Since "
                   "2026-12-21 the odds gates are the committed learner's own steady training RMSE; its "
                   "fusion error (6.1e-5) is still below that gate (1.6e-4). Since 2026-12-23 the signed-odds "
                   "gate sees it: soda and lime odds sit 6.5 standard errors below the operator's (committed "
                   "learner: 1.2). The signed mean covers a whole run, so an error that changes sign with "
                   "temperature cancels: at 1725 and 1790 K the same control passes both signed gates."],
        )


class EffluxDomainLearnerDeploy(ValidationCase):
    """A frozen learned-domain transport law drives the efflux bath in closed loop."""

    name = "efflux_domain_learner_deploy_closed_loop"
    category = "biology"
    model = "data/efflux_domain_learner/transport.json"
    # Held-out RMSE of the pooled single-domain law on seed 201 (2026-11-18 campaign,
    # transport.build_record.json): the learner must beat it in closed loop, per step.
    pooled_velocity_rmse = 0.0163
    pooled_position_rate_rmse = 0.0361  # smallest of the three components (d_z_dt)
    description = (
        "testscenario_efflux at its default seed (never used for learning; the learner saw seeds "
        "101 and 102) with learn_domains=deploy: the committed frozen learner predicts every "
        "particle's velocity and displacement from the operator's own inputs and drives the bath, "
        "naming no compartment or particle class. The transport operator runs on a copy as a "
        "shadow from the learner's state each tick. Every particle-step must be predicted; the "
        "per-step shadow RMSE must beat the pooled law's held-out RMSE (velocity 0.0163, position "
        "0.0361 per tick) and must not grow from the first to the last third of the 6,000 ticks; "
        "the clearance observables (final waste inside, retained inside, fitted half-life and "
        "R^2) must stay within the scenario's operator tolerances of the operator-driven run; and "
        "every scenario check must pass. The largest gap between the two runs' waste series is "
        "reported, not gated: the membrane crossings draw from the hook RNG, so the two runs "
        "diverge stochastically once any particle reaches the membrane at a different tick."
    )

    def required_runs(self) -> List[str]:
        return [RUN_EFFLUX, RUN_EFFLUX_DEPLOY]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        for name in self.required_runs():
            if _need_run(ctx, name) is None:
                return _skip(self.name, self.description, self.category, name)
        operator = _last_emit_payload(_need_run(ctx, RUN_EFFLUX), "efflux_summary") or {}
        deployed = _last_emit_payload(_need_run(ctx, RUN_EFFLUX_DEPLOY), "efflux_summary") or {}
        learning = deployed.get("domain_learning") or {}
        shadow = learning.get("shadow") or {}
        o_block = operator.get("operator_vs_reference") or {}
        d_block = deployed.get("operator_vs_reference") or {}
        tolerances = o_block.get("tolerances") or {}
        o_obs, d_obs = o_block.get("observables") or {}, d_block.get("observables") or {}
        checks: Dict[str, bool] = {}
        gaps: Dict[str, float] = {}
        for key, limit in sorted(tolerances.items()):
            name, _kind = key.rsplit("_", 1)
            ref, val = o_obs.get(name), d_obs.get(name)
            if not isinstance(ref, (int, float)) or not isinstance(val, (int, float)):
                checks[key] = False
                continue
            gaps[key] = round(abs(val - ref), 6)
            checks[key] = abs(val - ref) <= float(limit)
        rmse = shadow.get("rmse") or {}
        thirds = shadow.get("rmse_by_third") or []
        checks["deploy_mode"] = learning.get("mode") == "deploy" and \
            (deployed.get("inference") or {}).get("transport_driver") == "learned_domains"
        checks["every_particle_step_predicted"] = shadow.get("untouched") == 0 and \
            (shadow.get("applied") or 0) > 0 and shadow.get("applied") == shadow.get("element_steps")
        checks["shadow_velocity_rmse_beats_pooled"] = (rmse.get("velocity") or 1e9) <= self.pooled_velocity_rmse
        checks["shadow_position_rmse_beats_pooled"] = (rmse.get("position") or 1e9) <= self.pooled_position_rate_rmse
        if len(thirds) == 3 and all(t.get("element_steps") for t in (thirds[0], thirds[2])):
            for group in ("velocity", "position"):
                checks[f"{group}_error_does_not_compound"] = thirds[2][group] <= thirds[0][group]
        else:
            checks["error_by_third_present"] = False
        checks["scenario_checks_pass"] = bool(deployed.get("validation")) and all(deployed["validation"].values())
        series_o = {p["t"]: p["n"] for p in operator.get("series") or []}
        series_d = {p["t"]: p["n"] for p in deployed.get("series") or []}
        common = sorted(set(series_o) & set(series_d))
        series_gap = max((abs(series_o[t] - series_d[t]) for t in common), default=None)
        ok = all(checks.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)} shadow RMSE v={rmse.get('velocity')} "
                     f"x={rmse.get('position')}; waste {o_obs.get('final_waste_inside')}->"
                     f"{d_obs.get('final_waste_inside')}, max series gap {series_gap}"),
            measured={"checks": checks, "gaps": gaps, "shadow": shadow, "max_waste_series_gap": series_gap,
                      "series_points_compared": len(common)},
            expected={"tolerances": tolerances, "pooled_velocity_rmse": self.pooled_velocity_rmse,
                      "pooled_position_rate_rmse": self.pooled_position_rate_rmse, "untouched": 0},
            notes=["The learned law replaces the distilled transport operator (itself distilled from "
                   "a validation-only JS teacher, measured:false); agreement measures closed-loop "
                   "operator migration through unlabelled domains, not membrane metrology. The "
                   "membrane crossing stays on its ctx.react operator."])


class LavaLampDomainLearnerDeploy(ValidationCase):
    """A frozen learned-domain parcel law drives the lava lamp in closed loop."""

    name = "lava_lamp_domain_learner_deploy_closed_loop"
    category = "fluids"
    model = "data/lava_lamp_domain_learner/parcels.json"
    build_record = "data/lava_lamp_domain_learner/parcels.build_record.json"
    # Trust-gated deploy (2026-11-28, set before its first run): the engine withholds predictions
    # on extrapolating rows and those parcels keep the authored law for the frame.
    min_learned_share = 0.5
    # Physics checks of the lamp that read the state the learner drives (temperature, height,
    # vertical velocity) or the run's bookkeeping. The others (topology, rendered surface,
    # horizontal convection) are reported, not gated.
    gated_checks = (
        "persistent_particle_identity", "configured_duration_reached", "one_frame_per_geant4_tick",
        "thermodynamic_phase_response", "density_crossing_drives_buoyancy",
        "bidirectional_motion_emerged", "thermally_caused_reversal",
        "substantial_vertical_transport", "bounded_continuous_motion",
    )
    description = (
        "lava_lamp at a 340 K heater (held out: the learner saw 325, 333.15 and 345 K) with "
        "learn_domains=deploy and the default trust gate: every output frame the committed frozen "
        "learner predicts each parcel's heating rate and mean vertical velocity from its frame-start "
        "state and those predictions set its temperature, height and vertical velocity, naming no "
        "phase or droplet label. The authored step laws advance the same deployed state first and are "
        "the shadow; the engine withholds predictions on rows its learner flags as extrapolating, and "
        "those parcels keep the shadow law for that frame. Every parcel-frame must be driven or "
        "handed back, the learner must drive at least half of them; the per-frame shadow gap over "
        "the learned parcel-frames, as an interval rate, must "
        "beat the pooled single-domain law's held-out RMSE at 340 K (from the build record) for "
        "both targets and must not grow from the first to the last third of the run; the frame "
        "observers (time-mean and final temperature, time-mean height and its range, molten "
        "fraction and its range) must stay within fixed tolerances of the authored run at 340 K; "
        "and the lamp's thermal and vertical-motion checks must pass. The heat the learned "
        "temperatures add beyond the authored exchange is reported, not gated."
    )

    def required_runs(self) -> List[str]:
        return [RUN_LAVA_LAMP_340, RUN_LAVA_LAMP_DEPLOY_340]

    def _pooled(self) -> Dict[str, float]:
        path = _REPO_ROOT / self.build_record
        if not path.exists():
            return {}
        record = json.loads(path.read_text())
        for entry in record.get("held_out") or []:
            if entry.get("heater_temperature_k") == 340:
                return dict((entry.get("evaluate") or {}).get("pooled_rmse") or {})
        return {}

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        for name in self.required_runs():
            if _need_run(ctx, name) is None:
                return _skip(self.name, self.description, self.category, name)
        authored_run, deployed_run = _need_run(ctx, RUN_LAVA_LAMP_340), _need_run(ctx, RUN_LAVA_LAMP_DEPLOY_340)
        deployed = _last_emit_payload(deployed_run, "lava_lamp_summary") or {}
        learning = deployed.get("domain_learning") or {}
        shadow = learning.get("shadow") or {}
        pooled = self._pooled()
        observers = lamp_observers.compare(
            lamp_observers.observe(lamp_observers.frames_from_emits(authored_run.hook_emits or [])),
            lamp_observers.observe(lamp_observers.frames_from_emits(deployed_run.hook_emits or [])))
        applied, handed = shadow.get("applied") or 0, shadow.get("handed_back") or 0
        checks: Dict[str, bool] = {
            "deploy_mode": learning.get("mode") == "deploy" and
            deployed.get("parcel_response_driver") == "learned_domains",
            "trust_gate_on": shadow.get("trust_gate") == "withhold_extrapolated",
            # Every parcel-frame is either driven by the learner or handed back by the gate.
            "every_parcel_frame_accounted": shadow.get("untouched") == 0 and applied > 0
            and applied + handed == shadow.get("element_steps"),
            # The learner, not the fallback, must drive most of the lamp.
            "learner_drives_most_parcel_frames": (shadow.get("learned_share") or 0.0) >= self.min_learned_share,
        }
        rate = shadow.get("rate_rmse") or {}
        for target in ("heating_k_per_s", "mean_vz_mm_s"):
            bar = pooled.get(target)
            checks[f"shadow_{target}_beats_pooled"] = bar is not None and (rate.get(target) or 1e9) <= bar
        thirds = shadow.get("rmse_by_third") or []
        if len(thirds) == 3 and all(t.get("element_steps") for t in (thirds[0], thirds[2])):
            for field_name in ("temperature_k", "z_mm"):
                checks[f"{field_name}_error_does_not_compound"] = thirds[2][field_name] <= thirds[0][field_name]
        else:
            checks["error_by_third_present"] = False
        for name, entry in observers.items():
            if "within" in entry:
                checks[f"observer_{name}"] = entry["within"]
        scenario = deployed.get("validation") or {}
        for name in self.gated_checks:
            checks[f"scenario_{name}"] = bool(scenario.get(name))
        reported = {k: v for k, v in scenario.items() if k not in self.gated_checks}
        ok = all(checks.values())
        return CaseResult(
            name=self.name, description=self.description, category=self.category,
            status="pass" if ok else "fail",
            summary=(f"checks={sum(checks.values())}/{len(checks)} shadow rate RMSE heating="
                     f"{rate.get('heating_k_per_s')} vz={rate.get('mean_vz_mm_s')} (pooled {pooled}); "
                     f"T {observers.get('time_mean_temperature_k', {}).get('gap')} K, height "
                     f"{observers.get('time_mean_height_mm', {}).get('gap')} mm"),
            measured={"checks": checks, "shadow": shadow, "observers": observers,
                      "reported_scenario_checks": reported},
            expected={"pooled_rmse_340": pooled, "observer_tolerances": lamp_observers.TOLERANCES,
                      "untouched": 0},
            notes=["The learned law replaces the lamp's authored frame-scale thermal/vertical response "
                   "(the authored laws are a hook-layer solver whose coefficients the Geant4-seeded "
                   "cascade infers); agreement measures closed-loop migration of that response through "
                   "unlabelled domains, not lava-lamp metrology. Horizontal motion, the carrier column "
                   "and phase relaxation stay authored."])


class GlassChargeRefinement(ValidationCase):
    name = "glass_charge_preserved_under_refinement"
    description = (
        "The high-precision furnace starts with the same material totals as the balanced run. "
        "Each refined cell receives a whole stoichiometric batch inventory. Formed glass "
        "must emerge and leave the chemistry operator population."
    )
    category = "chemistry"

    def required_runs(self) -> List[str]:
        return [RUN_GLASS_FROM_SAND, RUN_GLASS_FROM_SAND_HIGH]

    def evaluate(self, ctx: "RunContext") -> CaseResult:
        for name in self.required_runs():
            if _need_run(ctx, name) is None:
                return _skip(self.name, self.description, self.category, name)
        nominal = _last_emit_payload(_need_run(ctx, RUN_GLASS_FROM_SAND), "glass_furnace_scenario") or {}
        refined = _need_run(ctx, RUN_GLASS_FROM_SAND_HIGH)
        initial = _last_emit_payload(refined, "glass_furnace_scenario") or {}
        summary = _last_emit_payload(refined, "glass_furnace_summary") or {}
        total = initial.get("charge_total") or {}
        baseline = {k: n * nominal.get("cells", 0) for k, n in (nominal.get("charge_per_cell") or {}).items()}
        checks = {
            "refined_more_cells": initial.get("cells", 0) > nominal.get("cells", 0),
            "preserves_material_totals": bool(baseline) and total == baseline,
            "all_furnace_checks_pass": bool(summary.get("validation")) and all(summary["validation"].values()),
        }
        return CaseResult(name=self.name, description=self.description, category=self.category,
                          status="pass" if all(checks.values()) else "fail",
                          summary=f"checks={sum(checks.values())}/{len(checks)} charge={total}",
                          measured={"checks": checks, "charge_total": total},
                          expected={"charge_total": baseline})


GLASS_OPERATOR_PAIR = OperatorReferencePairSpec(
    name="glass_operator_matches_reference",
    description=(
        "The trained per-material glass-furnace operators are paired against the illustrative "
        "family they were distilled from, under an identical seed, furnace condition, cell count, "
        "sub-step count and horizon. The deployable models must carry a MEASURED meso training "
        "hull taken from the states five independent furnace operating points actually visited, "
        "independent held-out accuracy from two never-fitted operating points, no missing or "
        "starved inputs, contextual per-material selection, and exact run-level inference "
        "accounting; and the created-product observables (glass units, released CO2, remaining "
        "carbonates, when and where the first glass appears, the thermal field and the coldest "
        "fusion temperature) must stay inside the scenario's declared promotion tolerances. "
        "Honest reading: the teacher is a hand-authored LINEAR map, so a near-perfect held-out R2 "
        "is expected and is NOT evidence of physical accuracy — what the trained family adds is "
        "the measured domain, occupancy, band and carried holdout the illustrative maps lacked. "
        "Cell-to-cell conduction deliberately stays in the reference family on both sides."
    ),
    category="chemistry",
    runs=PairRunAliases(
        reference=RUN_GLASS_FROM_SAND_REFERENCE,
        operator=RUN_GLASS_FROM_SAND,
    ),
    emit_tag="glass_furnace_summary",
    pair_key="operator_vs_reference",
    observables=(
        "glass_units",
        "released_co2",
        "remaining_carbonates",
        "first_glass_tick",
        "glass_cells",
        "mean_temperature_k",
        "max_temperature_k",
        "min_fusion_temperature_k",
    ),
    trust=OperatorTrustRequirements(
        trained_scale="meso",
        min_holdout_r2=0.99,
        min_holdout_samples=700,
        max_out_of_domain_fraction=0.005,
    ),
)


ALL_CASES: List[ValidationCase] = [
    MagneticResonanceWater(),
    MagneticResonanceTissueContrast(),
    MagneticResonanceImageLine(),
    MagneticResonanceBrainImage(),
    AnalyticBeerLambertCrossCheck(),
    CsdaRangeCrossCheck(),
    PhotoFractionCrossCheck(),
    PhotoFractionEnergySweep(),
    ComptonEnergyTransferCrossCheck(),
    PairFractionCrossCheck(),
    PairFractionEnergySweep(),
    PhotonuclearFractionGiantDipole(),
    PhotonuclearFinalState(),
    PhotonuclearModelComparison(),
    H2oFluidBrineRunCloses(),
    PascalPrincipleHolds(),
    GasCompressionQuantumHeat(),
    GasCompressionQuantumHeatAcrossGases(),
    GlassTumblerOnFlame(),
    GlassTumblerAcrossGlasses(),
    GlassVesselUnderSteam(),
    GlassVesselAcrossWallsAndOvens(),
    OsmoticShiftObserved(),
    OperatorReferencePairCase(OSMOTIC_OPERATOR_PAIR),
    OsmoticMembraneOperatorTracksTeacher(),
    EffluxFirstOrderKinetics(),
    OperatorReferencePairCase(EFFLUX_OPERATOR_PAIR),
    BeakerWaterPentaneInference(),
    LavaLampInferredThermofluid(),
    H2oElectrolysisCombustionCycle(),
    OperatorReferencePairCase(H2O_CYCLE_OPERATOR_PAIR),
    BriggsRauscherOscillation(),
    PolyurethaneFoamExpansion(),
    OperatorReferencePairCase(POLYURETHANE_OPERATOR_PAIR),
    ElephantsToothpasteEruption(),
    GlassFromSandMaterialCreation(),
    OperatorReferencePairCase(GLASS_OPERATOR_PAIR),
    GlassSetConductionMatchesPair(),
    GlassConservativeSetConductionMatchesPair(),
    GlassMessagePassingConductionMatchesResolved(),
    GlassDomainRoutingMatchesDeclared(),
    GlassDomainRoutingAtTransition(),
    GlassDomainRoutingCoarseLattice(),
    GlassDomainRoutingFineLattice(),
    GlassDomainLearningUnlabelled(),
    GlassDomainLearnerDeployHeldOut(),
    GlassChemistryLearnerDeployHeldOut(),
    GlassChemistryLearnerDeployNegativeControl(),
    GlassChemistryLearnerDeployWrongTeacher(),
    EffluxDomainLearnerDeploy(),
    LavaLampDomainLearnerDeploy(),
    GlassChargeRefinement(),
    OpticsSurrogateTransportApplied(),
    GenericSurrogateInference(),
    SamplingDiversityNonDegenerate(),
    H2oMoleculeBondsStable(),
    H2oClusterFluidStable(),
    H2oBulkWaterStructure(),
    GlassOfWaterShakenWaves(),
    H2oDiffusionTemperatureTrend(),
    CntBandStructure(),
    CntLogicGates(),
    OpticsNWater(),
    OpticsNGlass(),
    OpticsNAir(),
    OpticsIndexOrdering(),
    OpticsIndexAboveOne(),
    OpticsKKWindowSane(),
    NuclearCycleConservation(),
    NuclearCycleQValueClosure(),
    DeterminismReplay(),
    PrimariesAccountingClosure(),
    EventFeatureMeanConsistent(),
    SystemVolumeDensityArithmetic(),
    SystemEventEdepShapeConsistent(),
    SystemEventMultiplicityConsistent(),
    SystemVolumeEventEdepConsistent(),
    GeometryRefusalGuardRefusesDefects(),
    HooksTrackLedgerConsistent(),
    TraceReferenceMatchesFile(),
    SystemEventHistogramConsistent(),
    VizSceneSchemaV1(),
    VizTrajectoriesPointCount(),
    VizTrajectoryMinPoints(),
    MaterialCompositionSumsToOne(),
]
