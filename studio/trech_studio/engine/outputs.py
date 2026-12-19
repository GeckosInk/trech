"""Parse a TRECH run output directory into typed Python objects.

Studio never interprets the on-disk JSONL layout outside this module. The field names and
files below track ``docs/engine/output_schema.md`` at the repo root — if the schema changes there,
update the parsing here in the same change (see root AGENTS.md, "Output contracts Studio depends on").

Files consumed:
  trech_provenance.jsonl      run_start / run_end provenance (seed, determinism, physics list)
  trech_scores.jsonl          run_end tallies (edep, optics, primaries, analytic_checks, cascade)
  trech_hook_emits.jsonl      scenario sideband emits (fluid_frame, md_snapshot, ...)
  trech_viz_scene.json        geometry + materials + derived optics (parsed by scene.loader)
  trech_viz_trajectories.jsonl sampled photon/particle polylines
"""

from __future__ import annotations

import json
import os
import re
import threading
from collections import OrderedDict
from collections.abc import Sequence
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, Iterator, List, Optional, Union


# --- filenames (single source of truth) ------------------------------------------------

PROVENANCE_FILE = "trech_provenance.jsonl"
SCORES_FILE = "trech_scores.jsonl"
EMITS_FILE = "trech_hook_emits.jsonl"
VIZ_SCENE_FILE = "trech_viz_scene.json"
VIZ_TRAJECTORIES_FILE = "trech_viz_trajectories.jsonl"
EVENT_SCORES_FILE = "trech_event_scores.jsonl"


def _iter_jsonl(path: Path) -> Iterator[Dict[str, Any]]:
    """Yield parsed objects from a JSONL file, skipping blank/comment/garbage lines.

    The engine appends to some files (e.g. hook emits) across reruns, so tolerate a stray
    unparseable line rather than aborting the whole load.
    """
    if not path.is_file():
        return
    with path.open("r", encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            try:
                obj = json.loads(line)
            except json.JSONDecodeError:
                continue
            if isinstance(obj, dict):
                yield obj


@dataclass
class HookEmit:
    """One ``ctx.emit(tag, payload)`` record from trech_hook_emits.jsonl."""

    hook: str
    tag: str
    event_id: int
    step_index: int
    payload: Any

    @classmethod
    def from_raw(cls, raw: Dict[str, Any]) -> "HookEmit":
        return cls(
            hook=str(raw.get("hook") or ""),
            tag=str(raw.get("tag") or ""),
            event_id=int(raw.get("event_id", -1)),
            step_index=int(raw.get("step_index", -1)),
            payload=raw.get("payload"),
        )


class StreamedHookEmit:
    """A hook emit whose payload stays on disk until read (see :class:`EmitStore`).

    It has the same attributes as :class:`HookEmit`. ``payload`` parses the record's line each
    time it is not in the store's cache, so a consumer that filters by ``tag`` first never
    loads the payloads it skips. Payloads are read-only: a change to one is not kept.
    """

    __slots__ = ("hook", "tag", "event_id", "step_index", "_store", "_index")

    def __init__(self, store: "EmitStore", index: int, hook: str, tag: str, event_id: int,
                 step_index: int):
        self._store, self._index = store, index
        self.hook, self.tag, self.event_id, self.step_index = hook, tag, event_id, step_index

    @property
    def payload(self) -> Any:
        return self._store.payload(self._index)

    def read_payload(self, cache: bool = True) -> Any:
        """The payload; ``cache=False`` parses it without keeping it in the store's cache, for a
        consumer (out-of-core playback) that keeps its own bounded cache of what it built."""
        return self._store.payload(self._index, cache=cache)

    def __repr__(self) -> str:
        return (f"StreamedHookEmit(hook={self.hook!r}, tag={self.tag!r}, event_id={self.event_id}, "
                f"step_index={self.step_index})")


# The engine writes each emit as one line of a JSON object with sorted keys (nlohmann::json):
# {"event_id":N,"hook":"...","payload":...,"step_index":N,"tag":"..."}. The index reads the
# header fields from the line's two ends without parsing the payload; any other layout falls
# back to a full parse of that line.
_JSON_STRING = rb'"(?:[^"\\]|\\.)*"'
_HEAD = re.compile(rb'^\{"event_id":(-?\d+),"hook":(' + _JSON_STRING + rb'),"payload":')
_TAIL = re.compile(rb',"step_index":(-?\d+),"tag":(' + _JSON_STRING + rb')\}\s*$')

# Emit files at least this large are streamed instead of loaded whole
# (environment TRECH_STUDIO_STREAM_EMITS_BYTES overrides; 0 streams every file).
STREAM_EMITS_BYTES = 64 * 1024 * 1024
_PLAYBACK_TAGS = frozenset({"material_frame", "fluid_frame", "quantum_frame", "chemistry_nuclear_ensemble"})


def _explicit_threshold() -> Optional[int]:
    value = os.environ.get("TRECH_STUDIO_STREAM_EMITS_BYTES")
    try:
        return max(0, int(value)) if value is not None else None
    except ValueError:
        return None


def stream_emits_threshold() -> int:
    threshold = _explicit_threshold()
    return STREAM_EMITS_BYTES if threshold is None else threshold


class EmitStore(Sequence):
    """Out-of-core view of ``trech_hook_emits.jsonl``: a read-only sequence of emits.

    Opening it makes one pass over the file and keeps, per record, its byte offset and its
    header (hook, tag, event and step), not its payload. Payloads are parsed on demand and the
    last ``cache_size`` non-playback payloads are kept. Playback caches frames separately.
    Records match the in-memory loader: blank, ``#`` and
    unparseable lines are skipped, and a line appended after opening is not seen (reopen the
    output, as before). Safe to read from several threads.
    """

    def __init__(self, path: Union[str, Path], cache_size: int = 256):
        self.path = Path(path)
        self.cache_size = max(1, int(cache_size))
        self._offsets: List[int] = []
        self._headers: List[tuple] = []
        self._cache: "OrderedDict[int, Any]" = OrderedDict()
        self._lock = threading.Lock()
        self._handle = None
        self.payload_reads = 0  # lines parsed for a payload (cache misses), for diagnostics
        self.bytes = self.path.stat().st_size if self.path.is_file() else 0
        if self.path.is_file():
            self._index()

    def _index(self) -> None:
        with self.path.open("rb") as fh:
            offset = 0
            for line in fh:
                start, offset = offset, offset + len(line)
                stripped = line.strip()
                if not stripped or stripped.startswith(b"#"):
                    continue
                head, tail = _HEAD.match(stripped), _TAIL.search(stripped)
                if head and tail:
                    try:
                        hook, tag = json.loads(head.group(2)), json.loads(tail.group(2))
                    except ValueError:
                        continue
                    header = (hook, tag, int(head.group(1)), int(tail.group(1)))
                else:
                    try:
                        obj = json.loads(stripped)
                    except ValueError:
                        continue
                    if not isinstance(obj, dict):
                        continue
                    e = HookEmit.from_raw(obj)
                    header = (e.hook, e.tag, e.event_id, e.step_index)
                self._offsets.append(start)
                self._headers.append(header)

    def __len__(self) -> int:
        return len(self._offsets)

    def _emit(self, i: int) -> StreamedHookEmit:
        hook, tag, event_id, step_index = self._headers[i]
        return StreamedHookEmit(self, i, hook, tag, event_id, step_index)

    def __getitem__(self, i):
        if isinstance(i, slice):
            return [self._emit(k) for k in range(*i.indices(len(self)))]
        n = len(self)
        if i < 0:
            i += n
        if not 0 <= i < n:
            raise IndexError("emit index out of range")
        return self._emit(i)

    def __iter__(self) -> Iterator[StreamedHookEmit]:
        for i in range(len(self)):
            yield self._emit(i)

    def tags(self) -> List[str]:
        seen: Dict[str, None] = {}
        for header in self._headers:
            seen.setdefault(header[1], None)
        return list(seen.keys())

    def payload(self, i: int, cache: bool = True) -> Any:
        with self._lock:
            if i in self._cache:
                self._cache.move_to_end(i)
                return self._cache[i]
            if self._handle is None:
                self._handle = self.path.open("rb")
            self._handle.seek(self._offsets[i])
            raw = json.loads(self._handle.readline())
            self.payload_reads += 1
            value = raw.get("payload") if isinstance(raw, dict) else None
            # Panel scans (including the scale ladder) must not fill a second frame cache.
            if not cache or self._headers[i][1] in _PLAYBACK_TAGS:
                return value
            self._cache[i] = value
            if len(self._cache) > self.cache_size:
                self._cache.popitem(last=False)
            return value

    def close(self) -> None:
        with self._lock:
            if self._handle is not None:
                self._handle.close()
                self._handle = None

    def __del__(self):  # pragma: no cover - interpreter shutdown order varies
        try:
            self.close()
        except Exception:
            pass


@dataclass
class Trajectory:
    """One sampled particle/photon polyline from trech_viz_trajectories.jsonl.

    Mirrors ``tools/viz/trech_viz/trajectories.py`` so the two viewers agree on the schema.
    Positions are millimetres and times are nanoseconds — the engine's own per-step ``time_ns``,
    which is what the Studio timeline scrubs (never a Studio-invented clock).
    """

    event_id: int
    track_id: int
    particle: str
    capped: bool
    points: List[Any] = field(default_factory=list)      # list of (x_mm, y_mm, z_mm)
    energies_ev: List[float] = field(default_factory=list)
    times_ns: List[float] = field(default_factory=list)
    materials: List[str] = field(default_factory=list)
    volumes: List[str] = field(default_factory=list)
    processes: List[str] = field(default_factory=list)
    interactions: List[str] = field(default_factory=list)

    @classmethod
    def from_raw(cls, raw: Dict[str, Any]) -> "Trajectory":
        traj = cls(
            event_id=int(raw.get("event_id", -1)),
            track_id=int(raw.get("track_id", -1)),
            particle=str(raw.get("particle") or ""),
            capped=bool(raw.get("capped") or False),
        )
        for p in raw.get("points") or []:
            traj.points.append(
                (float(p.get("x_mm") or 0.0), float(p.get("y_mm") or 0.0), float(p.get("z_mm") or 0.0))
            )
            traj.energies_ev.append(float(p.get("energy_ev") or 0.0))
            traj.times_ns.append(float(p.get("time_ns") or 0.0))
            traj.materials.append(str(p.get("material") or ""))
            traj.volumes.append(str(p.get("volume") or ""))
            traj.processes.append(str(p.get("process") or ""))
            traj.interactions.append(str(p.get("interaction") or ""))
        return traj


def iter_trajectories(path: Path, limit: Optional[int] = None) -> Iterator[Trajectory]:
    """Read one nonempty polyline at a time, applying the track budget before playback."""
    if limit is not None and limit <= 0:
        return
    for raw in _iter_jsonl(Path(path)):
        if not raw.get("points"):
            continue
        yield Trajectory.from_raw(raw)
        if limit is not None:
            limit -= 1
            if limit == 0:
                return


def load_trajectories(path: Path, limit: Optional[int] = None) -> List[Trajectory]:
    """Materialize the requested tracks for callers that need random access."""
    return list(iter_trajectories(path, limit))


@dataclass
class RunResult:
    """Everything Studio needs to view one run, parsed from an output directory."""

    output_dir: Path
    provenance: List[Dict[str, Any]] = field(default_factory=list)
    scores: List[Dict[str, Any]] = field(default_factory=list)
    # A list of HookEmit, or an EmitStore (a read-only sequence) for a large emit file.
    emits: Sequence = field(default_factory=list)
    viz_scene_path: Optional[Path] = None
    trajectories_path: Optional[Path] = None

    # --- convenience accessors -----------------------------------------------------------

    def iter_trajectories(self, limit: Optional[int] = None) -> Iterator[Trajectory]:
        if self.trajectories_path is not None:
            yield from iter_trajectories(self.trajectories_path, limit)

    def load_trajectories(self, limit: Optional[int] = None) -> List[Trajectory]:
        """Read the sampled trajectories for this run (empty if the file is absent)."""
        return list(self.iter_trajectories(limit))


    def run_end_scores(self) -> Optional[Dict[str, Any]]:
        for rec in self.scores:
            if rec.get("phase") == "run_end":
                return rec
        return self.scores[-1] if self.scores else None

    def run_start_provenance(self) -> Optional[Dict[str, Any]]:
        for rec in self.provenance:
            if rec.get("phase") == "run_start":
                return rec
        return self.provenance[0] if self.provenance else None

    def model_artifacts(self) -> Optional[Dict[str, Any]]:
        """Engine loader snapshot; never hash the current files in the viewer.

        Older runs have no manifest. Prefer completed scores, then the latest
        provenance (including run_start for an interrupted run).
        """
        for record in [self.run_end_scores(), *reversed(self.provenance)]:
            if record is not None and "model_artifacts" in record:
                value = record["model_artifacts"]
                return value if isinstance(value, dict) else None
        return None

    def recorded_config(self) -> Optional[Dict[str, Any]]:
        """Latest canonical config snapshot, detached from the recorded objects.

        Do not recover from an invalid latest record by returning an older run's config.
        A viz scene alone does not record complete materials, beam sources or processes.
        """
        for record in reversed(self.provenance):
            if "config_json" not in record:
                if record.get("phase") == "run_start":
                    return None
                continue
            value = record["config_json"]
            try:
                config = json.loads(value) if isinstance(value, str) else None
            except (ValueError, TypeError):
                return None
            return config if isinstance(config, dict) else None
        return None

    def summary(self) -> Dict[str, Any]:
        """A compact, honest run header for the UI (seed / determinism / physics list / tallies)."""
        prov = self.run_start_provenance() or {}
        scores = self.run_end_scores() or {}
        return {
            "seed": scores.get("seed", prov.get("seed")),
            "n_events": scores.get("n_events", prov.get("n_events")),
            "determinism_mode": scores.get("determinism_mode", prov.get("determinism_mode")),
            "predictive_mode": scores.get("predictive_mode", prov.get("predictive_mode")),
            "physics_list": scores.get("physics_list", prov.get("physics_list")),
            "geant4_version": prov.get("geant4_version"),
            "total_edep_mev": scores.get("total_edep_mev"),
            "primaries_transmitted_fraction": scores.get("primaries_transmitted_fraction"),
            "primaries_uncollided_fraction": scores.get("primaries_uncollided_fraction"),
            "analytic_checks_within_tolerance": scores.get("analytic_checks_within_tolerance"),
            "hook_emit_count": scores.get("hook_emit_count", prov.get("hook_emit_count")),
            "emits_streamed": self.emits_streamed,
        }

    @property
    def emits_streamed(self) -> bool:
        """True when the emits are read from disk on demand (an :class:`EmitStore`)."""
        return isinstance(self.emits, EmitStore)

    def emit_tags(self) -> List[str]:
        if isinstance(self.emits, EmitStore):
            return self.emits.tags()
        seen: Dict[str, None] = {}
        for e in self.emits:
            seen.setdefault(e.tag, None)
        return list(seen.keys())

    def emits_by_tag(self, tag: str) -> List[HookEmit]:
        return [e for e in self.emits if e.tag == tag]


def load_run_result(output_dir: Path, stream_emits: Optional[bool] = None) -> RunResult:
    """Parse an output directory. Missing files are tolerated (partial runs still view).

    By default, stream playback records even in files below the byte threshold. An explicit
    threshold selects by size alone. True or False forces streaming or eager loading.
    """
    output_dir = Path(output_dir)
    result = RunResult(output_dir=output_dir)
    result.provenance = list(_iter_jsonl(output_dir / PROVENANCE_FILE))
    result.scores = list(_iter_jsonl(output_dir / SCORES_FILE))
    emits_path = output_dir / EMITS_FILE
    threshold = _explicit_threshold()
    if stream_emits is None and threshold is not None:
        stream_emits = emits_path.is_file() and emits_path.stat().st_size >= threshold
    if stream_emits is not False and emits_path.is_file():
        # Inspect the index before decoding small files too. A single record may contain an
        # entire ensemble, and even a short recording can expand into large frame arrays.
        store = EmitStore(emits_path)
        if stream_emits or store.bytes >= STREAM_EMITS_BYTES or not _PLAYBACK_TAGS.isdisjoint(store.tags()):
            result.emits = store
        del store
    if not result.emits_streamed:
        result.emits = [HookEmit.from_raw(r) for r in _iter_jsonl(emits_path)]

    viz_scene = output_dir / VIZ_SCENE_FILE
    if viz_scene.is_file():
        result.viz_scene_path = viz_scene
    trajectories = output_dir / VIZ_TRAJECTORIES_FILE
    if trajectories.is_file():
        result.trajectories_path = trajectories
    return result
