"""Model definitions and checkpoint store, as Studio shows them (pure: no Qt, no IO).

The registry (``trech_model_registry_v1``) and definition inspections
(``trech_ml_inspection_v1``) are written by ``tools/ml/bin/trech-ml.cjs``; Studio only parses
them. A checkpoint is a learned comparison model: nothing here ranks, trains or predicts, and
every number shown (uses, sizes, carried metrics) is a recorded value, never a Studio estimate.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from datetime import datetime, timezone
import json
import os
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

REGISTRY_SCHEMA = "trech_model_registry_v1"
INSPECTION_SCHEMA = "trech_ml_inspection_v1"
DEFINITION_SUFFIXES = (".model.js", ".search.js")
SORT_KEYS = ("uses", "recent", "name", "size")

MODEL_TEMPLATE = """// Fixed-structure model definition (see ml/README.md).
TRECH_ML.defineModel({
  name: "%(name)s",
  description: "",
  scale: "meso",
  inputs: ["input_a", "input_b"],
  outputs: ["output_y"],
  structure: { family: "mlp", width: 16, depth: 2 },
  training: {
    source: "scores",
    runs: ["build/runs/train_*"],
    validationRuns: [],
    testRuns: []
  }
});
"""

SEARCH_TEMPLATE = """// Structure search (see ml/README.md). Candidates rank on validationRuns;
// the winner is re-trained with testRuns as its carried holdout.
TRECH_ML.defineSearch({
  name: "%(name)s",
  scale: "meso",
  inputs: ["input_a", "input_b"],
  outputs: ["output_y"],
  training: {
    source: "scores",
    runs: ["build/runs/train_*"],
    validationRuns: ["build/runs/valid_*"],
    testRuns: ["build/runs/test_*"]
  },
  strategy: "grid",
  space: { families: ["linear", "mlp"], width: [8, 16, 32], depth: [1, 2] },
  budget: { maxCandidates: 12, maxParameters: 20000 },
  objective: "r2_min"
});
"""


HARVEST_TEMPLATE = """// Harvest (see ml/README.md): the trech runs that produce training data. Each params
// entry is a typed scenario value (TRECH_VALUE); an array is an axis of the grid. Paths are
// repository-relative. trech-ml harvest resumes: a finished run with the same run hash and
// scenario bytes is reused. A model in this file can train on h.dirs.
const h = TRECH_ML.defineHarvest({
  name: "%(name)s",
  scenario: "examples/scenarios/my_scenario/my_scenario.js",
  output: "build/harvest/%(name)s",
  params: { temperature_k: [300, 350] },
  seeds: [1, 2]
});
"""


INFERENCE_TEMPLATE = """// Inference job (see ml/README.md): which models to apply to which inputs. The engine runs the
// models lowest scale first, each reading the outputs of the ones below. An array in inputs is an
// axis of the grid; to grade predictions, give rows: [{ inputs: {...}, reference: {...} }] and
// maxRmse: { output: limit } instead. References are never given to the models.
// To step a state through time give trajectories, to lift a set of elements give groups.
TRECH_ML.defineInference({
  name: "%(name)s",
  models: [{ model: "my_model", scale: "meso" }],   // a stored model; or { path, name, scale }
  inputs: { input_a: [0.5, 1.0], input_b: 2.0 },
  output: "build/inference/%(name)s"
});
"""


def human_bytes(value: Optional[int]) -> str:
    if value is None:
        return "–"
    size, unit = float(value), 0
    units = ("B", "KiB", "MiB", "GiB", "TiB")
    while size >= 1024 and unit < len(units) - 1:
        size /= 1024
        unit += 1
    return f"{int(size)} B" if unit == 0 else f"{size:.1f} {units[unit]}"


def parse_time(text: Optional[str]) -> Optional[datetime]:
    if not text:
        return None
    try:
        return datetime.fromisoformat(text.replace("Z", "+00:00"))
    except ValueError:
        return None


def relative_time(text: Optional[str], now: Optional[datetime] = None) -> str:
    """'never' for an unrecorded use; otherwise a coarse age of the recorded timestamp."""
    when = parse_time(text)
    if when is None:
        return "never"
    now = now or datetime.now(timezone.utc)
    seconds = max(0.0, (now - when).total_seconds())
    for limit, size, unit in ((60, 1, "s"), (3600, 60, "min"), (86400, 3600, "h"), (86400 * 60, 86400, "d")):
        if seconds < limit:
            return f"{int(seconds // size)} {unit} ago"
    return when.date().isoformat()


@dataclass(frozen=True)
class Checkpoint:
    id: str
    name: str
    version: int
    role: str
    structure_id: str
    structure_label: str
    parameter_count: Optional[int]
    inputs: Tuple[str, ...]
    outputs: Tuple[str, ...]
    scale: Optional[str]
    size_bytes: int
    created_at: Optional[str]
    last_used_at: Optional[str]
    use_count: int
    pinned: bool
    active: bool
    holdout_source: Optional[str]
    metrics: Optional[Dict[str, Any]]
    files: Tuple[Dict[str, Any], ...]
    definition_file: Optional[str]
    search: Optional[Dict[str, Any]]
    note: Optional[str]
    validation: Optional[Dict[str, Any]] = None
    # (run directory, when) of the most recent runs that loaded it, newest last (store-bounded).
    used_by_runs: Tuple[Tuple[str, Optional[str]], ...] = ()
    # Inference jobs it must pass before it can become active, and the outcome of each one run.
    acceptance_required: Tuple[str, ...] = ()
    acceptance: Optional[Dict[str, Any]] = None

    def runs_summary(self, limit: int = 5) -> str:
        """The runs that used this checkpoint, newest first; honest about older uncounted ones."""
        if not self.used_by_runs:
            return ("no run recorded" if not self.use_count else
                    f"{self.use_count} use(s), none from a recorded run (touched by id, or recorded before runs were kept)")
        shown = list(reversed(self.used_by_runs))[:limit]
        lines = [f"{run} ({relative_time(at)})" for run, at in shown]
        more = len(self.used_by_runs) - len(shown)
        if more > 0:
            lines.append(f"… {more} more")
        older = self.use_count - len(self.used_by_runs)
        if older > 0:
            lines.append(f"{older} earlier use(s) not listed (the store keeps the 20 most recent runs)")
        return "\n  ".join(lines)

    @property
    def formats(self) -> Tuple[str, ...]:
        return tuple(str(f.get("format")) for f in self.files)

    def metric_summary(self) -> str:
        """Carried held-out accuracy in words; absent stays absent (never a 0)."""
        metrics = self.metrics
        if not isinstance(metrics, dict) or not metrics:
            return "no carried accuracy"
        if "r2_min" in metrics:
            r2 = metrics.get("r2_min")
            return f"R²min {r2:.3f}" if isinstance(r2, (int, float)) else "no carried accuracy"
        r2s = [m.get("r2") for m in metrics.values() if isinstance(m, dict) and isinstance(m.get("r2"), (int, float))]
        return f"R²min {min(r2s):.3f}" if r2s else "no carried accuracy"

    def validation_summary(self) -> str:
        """The latest `trech-ml validate` verdict in words; never validated stays explicit."""
        v = self.validation
        if not isinstance(v, dict) or not v.get("status"):
            return "not validated"
        parts = [str(v["status"])]
        if v.get("failed"):
            parts.append("failed " + ", ".join(map(str, v["failed"])))
        if v.get("warned"):
            parts.append("warn " + ", ".join(map(str, v["warned"])))
        return " · ".join(parts)

    def acceptance_summary(self) -> str:
        """Which inference jobs it must pass and how each one went; a job not run stays explicit."""
        recorded = self.acceptance or {}
        refs = list(self.acceptance_required) + [ref for ref in recorded if ref not in self.acceptance_required]
        if not refs:
            return "no inference job required"
        words = {"pass": "passed", "fail": "FAILED"}
        return "; ".join(f"{ref}: " + words.get(str((recorded.get(ref) or {}).get("status")), "not run yet") for ref in refs)

    def holdout_note(self) -> str:
        return {
            "test_runs": "held-out test runs",
            "validation_runs": "independent validation runs",
            "selection_runs": "selection runs (optimistic: used to rank)",
            "random_rows": "random row split",
            "carried": "as carried by the imported file",
        }.get(self.holdout_source or "", "unrecorded holdout")


@dataclass(frozen=True)
class RegisteredModel:
    name: str
    active: Optional[str]
    checkpoints: Tuple[Checkpoint, ...]

    @property
    def use_count(self) -> int:
        return sum(c.use_count for c in self.checkpoints)

    @property
    def last_used_at(self) -> Optional[str]:
        times = sorted(c.last_used_at for c in self.checkpoints if c.last_used_at)
        return times[-1] if times else None

    @property
    def size_bytes(self) -> int:
        return sum(c.size_bytes for c in self.checkpoints)

    @property
    def latest_version(self) -> int:
        return max((c.version for c in self.checkpoints), default=0)

    @property
    def structures(self) -> int:
        return len({c.structure_id for c in self.checkpoints})


@dataclass(frozen=True)
class Registry:
    store: Optional[Path]
    models: Tuple[RegisteredModel, ...] = ()
    searches: Tuple[Dict[str, Any], ...] = ()
    updated_at: Optional[str] = None
    error: Optional[str] = None
    # The store's standing disk budget (`trech-ml budget`), enforced after every train, register and search.
    budget: Optional[Dict[str, Any]] = None

    def budget_summary(self) -> str:
        b = self.budget
        if not isinstance(b, dict):
            return "no budget (prune by hand)"
        parts = []
        if b.get("max_bytes") is not None:
            parts.append(f"at most {human_bytes(b['max_bytes'])}")
        if b.get("unused_days") is not None:
            parts.append(f"unused {b['unused_days']} d deleted")
        if b.get("roles"):
            parts.append("roles " + ",".join(map(str, b["roles"])))
        parts.append(f"keep last {b.get('keep_last', 3)}")
        return "budget " + ", ".join(parts) + " (after every train, register and search)"

    @property
    def total_bytes(self) -> int:
        return sum(m.size_bytes for m in self.models)

    @property
    def is_empty(self) -> bool:
        return not self.models

    def checkpoint(self, checkpoint_id: str) -> Optional[Checkpoint]:
        for model in self.models:
            for checkpoint in model.checkpoints:
                if checkpoint.id == checkpoint_id:
                    return checkpoint
        return None

    def fingerprint(self) -> Tuple:
        """What the Run summary's checkpoint links depend on: each checkpoint's id, role,
        structure and file hashes (use counts and times are left out)."""
        if self.error:
            return ("error", self.error)
        return tuple((c.id, c.role, c.structure_label, tuple(sorted(str(f.get("sha256")) for f in c.files)))
                     for m in self.models for c in m.checkpoints)

    def checkpoint_for_sha256(self, sha256: Optional[str]) -> Optional[Tuple[Checkpoint, Dict[str, Any]]]:
        """The stored checkpoint and file whose recorded SHA-256 equals ``sha256`` (a run's
        loaded-model identity), or None. Matching is by bytes, never by name or path."""
        if not isinstance(sha256, str) or not sha256:
            return None
        for model in self.models:
            for checkpoint in model.checkpoints:
                for file in checkpoint.files:
                    if file.get("sha256") == sha256:
                        return checkpoint, file
        return None

    def sorted_models(self, key: str = "uses") -> List[RegisteredModel]:
        if key not in SORT_KEYS:
            raise ValueError(f"sort key must be one of {SORT_KEYS}")
        models = list(self.models)
        models.sort(key=lambda m: m.name)
        if key == "uses":
            models.sort(key=lambda m: m.last_used_at or "", reverse=True)
            models.sort(key=lambda m: m.use_count, reverse=True)
        elif key == "recent":
            models.sort(key=lambda m: m.last_used_at or "", reverse=True)
        elif key == "size":
            models.sort(key=lambda m: m.size_bytes, reverse=True)
        return models


# Carried metric names whose direction is known: higher is better, or lower is better.
_HIGHER_BETTER = ("r2", "r2_min", "accuracy", "auc", "coverage")
_LOWER_BETTER = ("rmse", "mae", "mse", "loss", "error", "nll", "max_abs_error")


def _flat_metrics(metrics: Any) -> Dict[str, Any]:
    """Carried metrics as ``{"output.metric": value}`` (flat keys kept as they are)."""
    flat: Dict[str, Any] = {}
    if not isinstance(metrics, dict):
        return flat
    for key, value in metrics.items():
        if isinstance(value, dict):
            for inner, number in value.items():
                flat[f"{key}.{inner}"] = number
        else:
            flat[str(key)] = value
    return flat


def _direction(metric_key: str) -> int:
    name = metric_key.rsplit(".", 1)[-1].lower()
    if name in _HIGHER_BETTER or name.startswith("r2"):
        return 1
    if name in _LOWER_BETTER or name.endswith(("_rmse", "_mae", "_loss")):
        return -1
    return 0


@dataclass(frozen=True)
class MetricDiffRow:
    metric: str
    base: Any
    other: Any
    delta: Optional[float]
    verdict: str  # "better", "worse", "same", "only in base", "only in other", "not comparable", "direction unknown"


@dataclass(frozen=True)
class CheckpointComparison:
    base: str
    other: str
    rows: Tuple[MetricDiffRow, ...]
    notes: Tuple[str, ...]

    def describe(self) -> str:
        """Plain-text table for the details pane; never fills a missing metric with 0."""
        def fmt(value: Any) -> str:
            if value is None:
                return "—"
            return f"{value:.4g}" if isinstance(value, float) else str(value)
        lines = [f"Compared with {self.base} (base → {self.other}):"]
        if not self.rows:
            lines.append("  neither checkpoint carries metrics")
        for row in self.rows:
            delta = "" if row.delta is None else f" ({row.delta:+.4g})"
            lines.append(f"  {row.metric}: {fmt(row.base)} → {fmt(row.other)}{delta} {row.verdict}")
        lines.extend("  Note: " + note for note in self.notes)
        return "\n".join(lines)


def compare_checkpoints(base: Checkpoint, other: Checkpoint) -> CheckpointComparison:
    """Metric-by-metric diff of two checkpoints' carried held-out metrics.

    Each metric appears once, in the base's order, then the other's new ones. A metric only one
    side carries stays one-sided (no value is invented). "better"/"worse" follows the metric's
    known direction (R², accuracy higher; RMSE, MAE, loss lower); an unknown name is reported as
    such. The notes flag what makes the numbers hard to compare: different holdouts, different
    inputs/outputs, and an optimistic selection-run holdout.
    """
    a, b = _flat_metrics(base.metrics), _flat_metrics(other.metrics)
    rows: List[MetricDiffRow] = []
    for key in list(a) + [k for k in b if k not in a]:
        x, y = a.get(key), b.get(key)
        if key not in b:
            rows.append(MetricDiffRow(key, x, None, None, "only in base"))
            continue
        if key not in a:
            rows.append(MetricDiffRow(key, None, y, None, "only in other"))
            continue
        numeric = all(isinstance(v, (int, float)) and not isinstance(v, bool) for v in (x, y))
        if not numeric:
            rows.append(MetricDiffRow(key, x, y, None, "same" if x == y else "not comparable"))
            continue
        delta = float(y) - float(x)
        direction = _direction(key)
        if delta == 0:
            verdict = "same"
        elif direction == 0:
            verdict = "direction unknown"
        else:
            verdict = "better" if delta * direction > 0 else "worse"
        rows.append(MetricDiffRow(key, x, y, delta, verdict))
    notes: List[str] = []
    if base.holdout_source != other.holdout_source:
        notes.append(f"different holdouts ({base.holdout_note()} vs {other.holdout_note()}): the numbers are not measured on the same rows")
    if "selection_runs" in (base.holdout_source, other.holdout_source):
        notes.append("a selection-run holdout is optimistic (the same runs ranked the candidates)")
    if base.inputs != other.inputs or base.outputs != other.outputs:
        notes.append("the checkpoints have different inputs or outputs")
    return CheckpointComparison(base.id, other.id, tuple(rows), tuple(notes))


def _checkpoint(raw: Dict[str, Any], active: Optional[str]) -> Checkpoint:
    definition = raw.get("definition") or {}
    return Checkpoint(
        id=str(raw["id"]), name=str(raw.get("name", "")), version=int(raw.get("version", 0)), role=str(raw.get("role", "")),
        structure_id=str(raw.get("structure_id", "")), structure_label=str(raw.get("structure_label", "")),
        parameter_count=raw.get("parameter_count") if isinstance(raw.get("parameter_count"), int) else None,
        inputs=tuple(raw.get("inputs") or ()), outputs=tuple(raw.get("outputs") or ()), scale=raw.get("scale"),
        size_bytes=int(raw.get("size_bytes") or 0), created_at=raw.get("created_at"), last_used_at=raw.get("last_used_at"),
        use_count=int(raw.get("use_count") or 0), pinned=bool(raw.get("pinned")), active=raw.get("id") == active,
        holdout_source=raw.get("holdout_source"), metrics=raw.get("metrics") if isinstance(raw.get("metrics"), dict) else None,
        files=tuple(f for f in (raw.get("files") or ()) if isinstance(f, dict)),
        definition_file=definition.get("file") if isinstance(definition, dict) else None,
        search=raw.get("search") if isinstance(raw.get("search"), dict) else None, note=raw.get("note"),
        validation=raw.get("validation") if isinstance(raw.get("validation"), dict) else None,
        used_by_runs=tuple((str(r["run"]), r.get("at")) for r in (raw.get("used_by_runs") or ())
                           if isinstance(r, dict) and r.get("run")),
        acceptance_required=tuple(map(str, raw.get("acceptance_required") or ())),
        acceptance=raw.get("acceptance") if isinstance(raw.get("acceptance"), dict) else None,
    )


def parse_registry(data: Any, store: Optional[Path] = None) -> Registry:
    """A registry index (or None for an absent store) → Registry; malformed input → error, never a guess."""
    if data is None:
        return Registry(store=store)
    if not isinstance(data, dict) or data.get("schema") != REGISTRY_SCHEMA:
        return Registry(store=store, error=f"not a {REGISTRY_SCHEMA} index")
    models = []
    try:
        for name, entry in sorted((data.get("models") or {}).items()):
            active = entry.get("active")
            checkpoints = tuple(sorted((_checkpoint(c, active) for c in entry.get("checkpoints") or ()),
                                       key=lambda c: c.version, reverse=True))
            models.append(RegisteredModel(name=name, active=active, checkpoints=checkpoints))
    except (KeyError, TypeError, ValueError, AttributeError) as error:
        return Registry(store=store, error=f"malformed registry: {error}")
    return Registry(store=store, models=tuple(models), searches=tuple(s for s in data.get("searches") or () if isinstance(s, dict)),
                    updated_at=data.get("updated_at"),
                    budget=data.get("budget") if isinstance(data.get("budget"), dict) else None)


@dataclass(frozen=True)
class InspectionError:
    message: str
    line: Optional[int] = None
    column: Optional[int] = None
    warning: bool = False

    def describe(self) -> str:
        where = f"line {self.line}: " if self.line else ""
        return ("warning: " if self.warning else "") + where + self.message


def inference_size(job: Dict[str, Any]) -> str:
    """What an inference job applies its models to: '12 rows', '2 trajectories' or '1 group'."""
    count, kind = len(job.get("rows") or []), str(job.get("kind") or "rows")
    singular = {"trajectories": "trajectory", "groups": "group", "rows": "row"}.get(kind, kind)
    return f"{count} {singular if count == 1 else kind}"


def describe_inference_entry(job: Dict[str, Any], entry: Dict[str, Any]) -> str:
    """One row, trajectory or group in a line; a row's inputs in full, larger states by name."""
    kind = job.get("kind")
    if kind == "trajectories":
        return (f"{entry.get('elements')} element(s) · {', '.join(entry.get('state') or {})} · "
                f"{entry.get('steps')} steps of {entry.get('dt')}")
    if kind == "groups":
        return f"{entry.get('elements')} element(s) · {', '.join(entry.get('features') or {})}"
    return json.dumps(entry.get("inputs"), sort_keys=True)


@dataclass(frozen=True)
class Inspection:
    file: Optional[str]
    ok: bool
    definitions: Tuple[Dict[str, Any], ...] = ()
    searches: Tuple[Dict[str, Any], ...] = ()
    errors: Tuple[InspectionError, ...] = ()
    harvests: Tuple[Dict[str, Any], ...] = ()
    inferences: Tuple[Dict[str, Any], ...] = ()
    logs: Tuple[str, ...] = ()

    def summary_lines(self) -> List[str]:
        lines = []
        for d in self.definitions:
            io = f"[{', '.join(d.get('inputs', []))}] → [{', '.join(d.get('outputs', []))}]"
            lines.append(f"model {d.get('name')}: {d.get('structure_label')} · {d.get('structure_id')} · "
                         f"{d.get('parameter_count')} params · {io}" + (f" @ {d['scale']}" if d.get("scale") else ""))
        for s in self.searches:
            lines.append(f"search {s.get('name')}: {s.get('strategy')} · objective {s.get('objective')} · "
                         f"{len(s.get('candidates') or [])} candidates" +
                         (f" ({len(s.get('skipped') or [])} skipped)" if s.get("skipped") else "") +
                         (f" · {s['candidate_note']}" if s.get("candidate_note") else ""))
        for h in self.harvests:
            lines.append(f"harvest {h.get('name')}: {len(h.get('runs') or [])} runs of {h.get('scenario')} → {h.get('output')}")
        for j in self.inferences:
            chain = " → ".join(f"{m.get('name')}@{m.get('scale') or '?'}" for m in j.get("models") or [])
            lines.append(f"inference {j.get('name')}: {inference_size(j)} through {chain} → {j.get('output')}")
        return lines


def parse_inspection(data: Any) -> Inspection:
    if not isinstance(data, dict):
        return Inspection(file=None, ok=False, errors=(InspectionError("inspector returned no JSON"),))
    if data.get("event") == "error":
        return Inspection(file=None, ok=False, errors=(InspectionError(str(data.get("message"))),))
    if data.get("schema") != INSPECTION_SCHEMA:
        return Inspection(file=None, ok=False, errors=(InspectionError(f"not a {INSPECTION_SCHEMA} result"),))
    errors = tuple(InspectionError(str(e.get("message")), e.get("line"), e.get("column"), bool(e.get("warning")))
                   for e in data.get("errors") or () if isinstance(e, dict))
    return Inspection(file=data.get("file"), ok=bool(data.get("ok")), definitions=tuple(data.get("definitions") or ()),
                      searches=tuple(data.get("searches") or ()), errors=errors, logs=tuple(map(str, data.get("logs") or ())),
                      harvests=tuple(data.get("harvests") or ()), inferences=tuple(data.get("inferences") or ()))


def definition_kind(path: Path) -> Optional[str]:
    name = path.name
    if name.endswith(".model.js"):
        return "model"
    if name.endswith(".search.js"):
        return "search"
    if name.endswith(".harvest.js"):
        return "harvest"
    if name.endswith(".inference.js"):
        return "inference"
    return None


def job_command(path: Path) -> str:
    """The ``trech-ml`` command a definition file runs: ``search``, ``harvest``, ``infer`` or ``train``."""
    return {"search": "search", "harvest": "harvest", "inference": "infer"}.get(definition_kind(path) or "", "train")


def discover_definition_files(ml_root: Path) -> List[Path]:
    """Every *.model.js / *.search.js / *.harvest.js / *.inference.js under the ml/ tree, sorted by relative path."""
    if not ml_root.is_dir():
        return []
    files = [p for p in ml_root.rglob("*.js") if definition_kind(p)]
    return sorted(files, key=lambda p: p.relative_to(ml_root).as_posix())


def new_definition_source(kind: str, name: str) -> str:
    templates = {"model": MODEL_TEMPLATE, "search": SEARCH_TEMPLATE, "harvest": HARVEST_TEMPLATE,
                 "inference": INFERENCE_TEMPLATE}
    if kind not in templates:
        raise ValueError("kind must be 'model', 'search', 'harvest' or 'inference'")
    return templates[kind] % {"name": name}


def _relative_posix(target: Path, source: Path) -> str:
    """``target`` relative to ``source``'s directory (how TRECH_READ_JSON/TRECH_INCLUDE resolve a
    relative path at a file's top level). Absolute when the two share nothing but the filesystem
    root (or sit on different drives), where a relative path would only climb to the root."""
    target, base = Path(target).resolve(), Path(source).resolve().parent
    try:
        common = Path(os.path.commonpath([str(target), str(base)]))
    except ValueError:
        return target.as_posix()
    if common == common.parent:
        return target.as_posix()
    return Path(os.path.relpath(target, base)).as_posix()


def model_entry_snippet(checkpoint: Checkpoint, store: Path, source: Path, fmt: str = "generic_surrogate") -> str:
    """A ``TRECH_ML.modelEntry(...)`` expression that loads exactly this checkpoint from ``source``.

    The version and structure id are pinned (``resolve`` then refuses any other structure, and the
    config hash stays fixed), and the index path is relative to the file the snippet goes into.
    Raises ValueError when the checkpoint has no file in the engine's model format.
    """
    if not any(str(f.get("format")) == fmt for f in checkpoint.files):
        raise ValueError(f"checkpoint {checkpoint.id} has no {fmt} file; the engine cannot load it")
    fields = [("index", _relative_posix(Path(store) / "index.json", source)), ("version", checkpoint.version),
              ("structure_id", checkpoint.structure_id)]
    if checkpoint.scale:
        fields.append(("scale", checkpoint.scale))
    if fmt != "generic_surrogate":
        fields.append(("format", fmt))
    body = ",\n".join(f"  {key}: {json.dumps(value)}" for key, value in fields)
    note = (f"  // {checkpoint.id}: {checkpoint.role}, {checkpoint.structure_label}, {checkpoint.metric_summary()}"
            " -- a learned comparison model, not a Geant4 result; needs determinism.mode \"predictive\"")
    return f"TRECH_ML.modelEntry({json.dumps(checkpoint.name)}, {{\n{note}\n{body}\n}})"


def ml_include_line(source: Path, repo_root: Path) -> str:
    """The ``TRECH_INCLUDE`` that defines ``TRECH_ML`` for ``source``."""
    return f"TRECH_INCLUDE({json.dumps(_relative_posix(Path(repo_root) / 'js' / 'trech_ml.js', source))});"


@dataclass(frozen=True)
class PrunePlan:
    delete: Tuple[Dict[str, Any], ...] = ()
    keep: Tuple[Dict[str, Any], ...] = ()
    total_bytes: int = 0
    bytes_freed: int = 0
    fits: Optional[bool] = None
    dry_run: bool = True
    removed: Tuple[Dict[str, Any], ...] = field(default_factory=tuple)

    def describe(self) -> str:
        verb = "Would delete" if self.dry_run else "Deleted"
        text = f"{verb} {len(self.delete)} checkpoint(s), freeing {human_bytes(self.bytes_freed)} of {human_bytes(self.total_bytes)}."
        if self.fits is False:
            text += " The size limit cannot be met without deleting pinned/active/newest checkpoints."
        return text


def parse_prune(data: Any) -> PrunePlan:
    if not isinstance(data, dict) or "delete" not in data:
        raise ValueError("not a prune plan")
    return PrunePlan(delete=tuple(data.get("delete") or ()), keep=tuple(data.get("keep") or ()),
                     total_bytes=int(data.get("total_bytes") or 0), bytes_freed=int(data.get("bytes_freed") or 0),
                     fits=data.get("fits"), dry_run=bool(data.get("dry_run")), removed=tuple(data.get("removed") or ()))


def _js_brackets(text: str, stop: Optional[int] = None):
    """Yield ``(kind, index, key)`` for every bracket outside strings, template text and comments
    up to ``stop``: kind is the bracket character, key the identifier written just before the
    ``:`` that precedes an opening bracket (``models`` in ``models: [``), else None."""
    end = len(text) if stop is None else min(stop, len(text))
    i = 0
    last_word: Optional[str] = None
    after_colon = False
    while i < end:
        ch = text[i]
        if ch in "\"'`":
            j = i + 1
            while j < len(text) and text[j] != ch:
                j += 2 if text[j] == "\\" else 1
            # A quoted key (`"models": [`) counts like a bare one; a template literal never does.
            last_word, after_colon = (text[i + 1:j] if ch != "`" else None), False
            i = j + 1
            continue
        if text.startswith("//", i):
            nl = text.find("\n", i)
            i = len(text) if nl < 0 else nl
            continue
        if text.startswith("/*", i):
            close = text.find("*/", i + 2)
            i = len(text) if close < 0 else close + 2
            continue
        if ch.isalnum() or ch in "_$":
            j = i
            while j < len(text) and (text[j].isalnum() or text[j] in "_$"):
                j += 1
            last_word, after_colon = text[i:j], False
            i = j
            continue
        if ch == ":":
            after_colon = last_word is not None
        elif ch in "[{(":
            yield ch, i, last_word if after_colon else None
            last_word, after_colon = None, False
        elif ch in "]})":
            yield ch, i, None
            last_word, after_colon = None, False
        elif not ch.isspace():
            last_word, after_colon = None, False
        i += 1


def models_array_spans(text: str) -> List[Tuple[int, int]]:
    """``(open, close)`` indices of every ``models: [...]`` array literal (outside comments and
    strings); ``close`` is the matching ``]`` (or ``len(text)`` when it is never closed)."""
    stack: List[Tuple[str, int, Optional[str]]] = []
    spans: List[Tuple[int, int]] = []
    for kind, index, key in _js_brackets(text):
        if kind in "[{(":
            stack.append((kind, index, key))
        elif stack:
            opened, at, key = stack.pop()
            if opened == "[" and key == "models":
                spans.append((at, index))
    spans.extend((at, len(text)) for opened, at, key in stack if opened == "[" and key == "models")
    return sorted(spans)


def in_models_array(text: str, position: int) -> bool:
    """True when ``position`` sits directly in a ``models: [...]`` array, not inside an entry
    (object, call or nested array) within it."""
    stack: List[Tuple[str, Optional[str]]] = []
    for kind, _index, key in _js_brackets(text, position):
        if kind in "[{(":
            stack.append((kind, key))
        elif stack:
            stack.pop()
    return bool(stack) and stack[-1] == ("[", "models")


def array_entry_text(text: str, position: int, entry: str) -> str:
    """``entry`` with the commas it needs at ``position`` inside an array literal."""
    before = text[:position].rstrip()
    after = text[position:].lstrip()
    prefix = "" if not before or before[-1] in "[," else ", "
    suffix = "" if not after or after[0] in "]," else ", "
    return prefix + entry + suffix
