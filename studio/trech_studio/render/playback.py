"""Time-indexed playback data for the viewport (trajectories + particle frames).

This turns an already-parsed run (sampled trajectories and/or hook emits) into GPU-ready
arrays the renderer can draw at a given time cursor. It is the model behind the **timeline**:
scrubbing a cursor ``t`` selects how much of each trajectory has been traced, or which
particle frame is shown.

Honesty (root AGENTS.md): every position and time here comes straight from an engine output
— trajectory points/`time_ns` from ``trech_viz_trajectories.jsonl`` and particle frames from
``trech_hook_emits.jsonl`` (e.g. ``fluid_frame``). The only *rendering choices* are the
trajectory colour (wavelength→RGB for optical photons, a per-particle palette otherwise) and
the particle tint; both are look, not physics, exactly like ``scene.volume_color``.

Layering: this file is part of ``render`` and must not import ``engine``. Builders therefore
accept **duck-typed** inputs (objects exposing ``.points``/``.times_ns``/``.particle`` for
trajectories, ``.tag``/``.payload`` for emits), so the real ``engine.outputs`` types and plain
test stand-ins both work without a cross-layer import.
"""

from __future__ import annotations

import os
import tempfile
import threading
from concurrent.futures import CancelledError, Future, ThreadPoolExecutor
from dataclasses import dataclass, field
from typing import Any, Dict, Iterable, List, Optional, Sequence, Set, Tuple

import numpy as np

RGB = Tuple[float, float, float]
RGBA = Tuple[float, float, float, float]

# Per-particle trajectory colours (a rendering choice). Optical photons are recoloured per
# segment from their energy (wavelength), so their entry here is only a fallback.
_PARTICLE_COLORS = {
    "opticalphoton": (0.95, 0.9, 0.5),
    "gamma": (0.45, 0.9, 0.55),
    "e-": (0.45, 0.7, 1.0),
    "e+": (1.0, 0.55, 0.55),
    "proton": (1.0, 0.72, 0.32),
    "neutron": (0.72, 0.72, 0.78),
    "geantino": (0.6, 0.6, 0.66),
}
_DEFAULT_PARTICLE_COLOR: RGB = (0.82, 0.84, 0.9)

# Particle-frame families we know how to place spatially, with the unit->mm scale of their
# emitted positions and the emit's *up axis*. ``fluid_frame`` positions are metres with **z up**
# (the glass fill/wall height runs along z in the fluid solver), whereas Studio's viewport and
# scene are **y up** — so those frames are remapped z-up→y-up (see ``_UP_AXIS_TO_YUP``) to stand
# the water column upright instead of laying it on its side. Fields: (tag, mm_scale, up_axis).
_PARTICLE_FAMILIES: Tuple[Tuple[str, float, str], ...] = (
    ("fluid_frame", 1000.0, "z"),
)
_FLUID_TINT: RGBA = (0.35, 0.62, 0.95, 0.85)


def _to_yup(pos: np.ndarray, up_axis: str) -> np.ndarray:
    """Remap an (M, 3) point cloud whose vertical axis is ``up_axis`` into the viewport's y-up
    frame (a pure axis relabel — a rendering choice, it moves no particle relative to another)."""
    up = (up_axis or "y").lower()
    if up == "z":                       # (x, y, z_up) -> (x, z_up, y)
        return np.ascontiguousarray(pos[:, [0, 2, 1]], dtype=np.float32)
    if up == "x":                       # (x_up, y, z) -> (y, x_up, z)
        return np.ascontiguousarray(pos[:, [1, 0, 2]], dtype=np.float32)
    return np.ascontiguousarray(pos, dtype=np.float32)  # already y-up


def _particle_color(particle: str) -> RGB:
    return _PARTICLE_COLORS.get((particle or "").lower(), _DEFAULT_PARTICLE_COLOR)


def wavelength_rgb(energy_ev: float) -> RGB:
    """Approximate visible-wavelength → RGB (compact Bruton/CIE), matching tools/viz colours."""
    if energy_ev <= 0.0:
        return (1.0, 1.0, 1.0)
    wl = 1239.841984 / energy_ev
    if wl < 380.0:
        return (0.4, 0.0, 0.6)
    if wl > 780.0:
        return (0.35, 0.0, 0.0)
    if wl < 440.0:
        r, g, b = -(wl - 440.0) / 60.0, 0.0, 1.0
    elif wl < 490.0:
        r, g, b = 0.0, (wl - 440.0) / 50.0, 1.0
    elif wl < 510.0:
        r, g, b = 0.0, 1.0, -(wl - 510.0) / 20.0
    elif wl < 580.0:
        r, g, b = (wl - 510.0) / 70.0, 1.0, 0.0
    elif wl < 645.0:
        r, g, b = 1.0, -(wl - 645.0) / 65.0, 0.0
    else:
        r, g, b = 1.0, 0.0, 0.0
    clamp = lambda x: max(0.0, min(1.0, x))
    return (clamp(r), clamp(g), clamp(b))


@dataclass
class ParticleSurface:
    """Scenario-emitted fused-surface representation for an unchanged particle frame."""

    mode: str = "metaball"
    kernel: str = "gaussian"
    grid_spacing_mm: float = 1.25
    sigma_mm: float = 2.0
    iso_level: float = 0.52
    clip_axis: str = "y"
    clip_radius_mm: Optional[float] = None
    clip_min_mm: Optional[float] = None
    clip_max_mm: Optional[float] = None
    fresnel_r0: float = 0.04
    gloss: float = 0.7
    opacity: float = 0.9
    positions_unmodified: bool = True
    policy: str = "representation only"
    neck_mode: str = "none"
    neck_min_distance_mm: float = 0.0
    neck_max_distance_mm: float = 0.0
    neck_samples: int = 0
    neck_weight: float = 0.0
    neck_preserves_topology: bool = True


def _surface_to_yup(raw: Any, up_axis: str) -> Optional[ParticleSurface]:
    """Validate a compact surface hint and remap its clip axis beside the positions."""
    if not isinstance(raw, dict) or str(raw.get("mode") or "").lower() != "metaball":
        return None
    clip = raw.get("clip_cylinder")
    clip = clip if isinstance(clip, dict) else {}
    axis = str(clip.get("axis") or up_axis or "y").lower()
    source_up = (up_axis or "y").lower()
    if source_up == "z":
        axis = {"x": "x", "y": "z", "z": "y"}.get(axis, "y")
    elif source_up == "x":
        axis = {"x": "y", "y": "x", "z": "z"}.get(axis, "y")
    else:
        axis = axis if axis in ("x", "y", "z") else "y"
    try:
        grid = float(raw.get("grid_spacing_mm", 1.25))
        sigma = float(raw.get("sigma_mm", 2.0))
        iso = float(raw.get("iso_level", 0.52))
        if (not np.all(np.isfinite([grid, sigma, iso])) or min(grid, sigma, iso) <= 0
                or str(raw.get('kernel', 'gaussian')).lower() != 'gaussian'):
            return None
        radius_raw = clip.get("radius_mm")
        minimum_raw = clip.get("min_mm")
        maximum_raw = clip.get("max_mm")
        optional = [float(v) for v in (radius_raw, minimum_raw, maximum_raw) if v is not None]
        if (not np.all(np.isfinite(optional)) or (radius_raw is not None and float(radius_raw) <= 0)
                or (minimum_raw is not None and maximum_raw is not None and float(minimum_raw) >= float(maximum_raw))):
            return None
        neck = raw.get("fluid_necking")
        neck = neck if isinstance(neck, dict) else {}
        return ParticleSurface(
            mode="metaball", kernel=str(raw.get("kernel") or "gaussian").lower(),
            grid_spacing_mm=max(grid, 0.05), sigma_mm=max(sigma, 0.05),
            iso_level=max(iso, 1e-6), clip_axis=axis,
            clip_radius_mm=float(radius_raw) if radius_raw is not None else None,
            clip_min_mm=float(minimum_raw) if minimum_raw is not None else None,
            clip_max_mm=float(maximum_raw) if maximum_raw is not None else None,
            fresnel_r0=float(np.clip(raw.get("fresnel_r0", 0.04), 0.0, 1.0)),
            gloss=float(np.clip(raw.get("gloss", 0.7), 0.0, 1.0)),
            opacity=float(np.clip(raw.get("opacity", 0.9), 0.0, 1.0)),
            positions_unmodified=bool(raw.get("positions_unmodified", True)),
            policy=str(raw.get("policy") or "representation only"),
            neck_mode=str(neck.get("mode") or "none").lower(),
            neck_min_distance_mm=max(float(neck.get("min_distance_mm", 0.0)), 0.0),
            neck_max_distance_mm=max(float(neck.get("max_distance_mm", 0.0)), 0.0),
            neck_samples=max(0, min(int(neck.get("samples_per_pair", 0)), 4)),
            neck_weight=float(np.clip(neck.get("weight", 0.0), 0.0, 1.0)),
            neck_preserves_topology=bool(neck.get("preserves_component_topology", True)),
        )
    except (TypeError, ValueError):
        return None


@dataclass
class ParticleFrame:
    """One particle-cloud snapshot (e.g. a ``fluid_frame``) at a given time."""

    time: float                       # native units (seconds for fluid_frame)
    positions: np.ndarray             # (M, 3) float32, mm or a material stream's native unit
    tag: str = ""
    phase: str = ""                   # scenario phase label ("pour"/"settle"/"shake"…)
    color: RGBA = _FLUID_TINT
    colors: Optional[np.ndarray] = None  # (M, 4) float32; engine/scenario-emitted per particle
    physical_time_s: Optional[float] = None  # retained when an emitted playback clock is accelerated
    time_scale: float = 1.0                # physical seconds / playback second, scenario-emitted
    surface: Optional[ParticleSurface] = None  # scenario-emitted representation; never feeds physics
    radii: Optional[np.ndarray] = None  # (M,) in the same length unit as positions
    bonds: Optional[np.ndarray] = None  # (B, 2) validated point indices
    vectors: Optional[np.ndarray] = None  # (M, 3) emitted displacements in native units
    density: Any = None  # recorded scalar grid; separate from Gaussian display splats
    guides: Optional[np.ndarray] = None  # (2*L,3) representation guides, never bonds/particle positions
    details: Any = None  # engine-emitted probability/inventory diagnostics
    clock_text: str = ""
    hud_lines: Tuple[str, ...] = ()
    legend: Any = ()  # labelled display RGBA; no inferred material appearance
    display: Any = None  # validated scenario-authored scalar representation
    camera: Any = None  # scenario-authored yaw/pitch; never physics
    camera_projection: str = 'perspective'  # display only; legacy recordings keep perspective
    interface: Any = None  # recorded triangle interface, no generated morphology
    material_grid: Any = None  # explicit solver class grid, never inferred from colours
    material_groups: tuple = ()  # disjoint declared parcel groups
    apparatus: tuple = ()  # recorded, possibly moving parts (render.apparatus.ApparatusPart)
    view_bounds: Any = None  # (low, high) region the scenario asks to be framed; display only
    # Renderer-side CPU data (segments, surface meshes) a background prefetch built for this
    # frame, keyed by what it depends on; the renderer takes each entry once. Never physics.
    derived: Dict[Any, Any] = field(default_factory=dict, compare=False, repr=False)


@dataclass
class Playback:
    """Time-indexed renderable derived from a run. ``kind`` selects how a cursor is read."""

    kind: str = "empty"               # "trajectory" | "particles" | "empty"
    unit: str = "ns"                  # display unit of the cursor ("ns" | "s" | "frame")
    t_min: float = 0.0
    t_max: float = 0.0

    # Trajectory mode: flat segment instances, 2 rows/segment, each
    # [x,y,z,r,g,b,width_scale,opacity]. Medium + measured beam strength select
    # only the last two *rendering-choice* fields; positions/times/colour remain engine output.
    segment_vertices: Optional[np.ndarray] = None   # (2*S, 8) float32
    segment_t_end: Optional[np.ndarray] = None       # (S,)   float64, ascending
    medium_counts: Dict[str, int] = field(default_factory=dict)
    interaction_counts: Dict[str, int] = field(default_factory=dict)
    medium_interaction_counts: Dict[str, int] = field(default_factory=dict)
    material_label_coverage: float = 0.0
    interaction_label_coverage: float = 0.0
    source_track_count: int = 0
    optical_track_count: int = 0
    display_strength: float = 0.0
    ribbon_width_scale: float = 0.0
    ribbon_opacity: float = 0.0
    mean_step_length_mm: float = 0.0
    segment_budget: int = 0
    segment_budget_reached: bool = False

    # Particle mode.
    frames: Sequence[ParticleFrame] = field(default_factory=list)  # list, or FrameSequence (streamed)
    frame_times: Optional[np.ndarray] = None         # (F,) float64, ascending

    label: str = ""
    source_tag: str = ""
    length_unit: str = "mm"  # non-mm material streams are independent of the Geant4 scene
    show_geant4_scene: bool = True  # explicit false separates comparison geometry from transport probes
    physical_t_min: Optional[float] = None
    physical_t_max: Optional[float] = None
    time_accelerated: bool = False

    # --- queries ------------------------------------------------------------------------

    @property
    def is_empty(self) -> bool:
        return self.kind == "empty" or (self.segment_vertices is None and not self.frames)

    @property
    def segment_count(self) -> int:
        return 0 if self.segment_t_end is None else int(self.segment_t_end.shape[0])

    @property
    def frame_count(self) -> int:
        return len(self.frames)

    def count_at(self, t: float) -> int:
        """Trajectory mode: number of segments whose end-time is <= ``t`` (a growing beam)."""
        if self.segment_t_end is None:
            return 0
        return int(np.searchsorted(self.segment_t_end, t, side="right"))

    def frame_index_at(self, t: float) -> int:
        """Particle mode: index of the last frame at or before ``t`` (hold-last semantics)."""
        if self.frame_times is None or self.frame_times.shape[0] == 0:
            return 0
        idx = int(np.searchsorted(self.frame_times, t, side="right")) - 1
        return max(0, min(idx, self.frame_times.shape[0] - 1))

    def recorded_view(self) -> Optional[Tuple[np.ndarray, np.ndarray]]:
        """The region the recording asks to be framed (its first frame's ``view_bounds``). Splinters
        or splashes that fly out of it then leave the picture instead of shrinking it."""
        return self.frames[0].view_bounds if self.frames else None

    def particle_bounds(self) -> Optional[Tuple[np.ndarray, np.ndarray]]:
        """(lo, hi) in viewport units for camera framing: the recorded view when there is one, else
        the extent of sampled particle frames.

        Samples first / middle / last cloud frames plus every frame with vectors, so rotating
        arrows cannot be cropped at intervening extrema. ``None`` without particle frames.
        """
        if not self.frames:
            return None
        recorded = self.recorded_view()
        if recorded is not None:
            return recorded
        n = len(self.frames)
        # Rotating fields can reach extrema between the sampled cloud frames. Metadata decides
        # which frames to read, so a streamed playback loads only those.
        idxs = sorted({0, n // 2, n - 1} |
                      {i for i, meta in enumerate(frame_metas(self.frames)) if meta.has_vectors or
                       meta.tag in ("quantum_frame", "chemistry_nuclear_ensemble")})
        bounds = []
        for i in idxs:
            frame = self.frames[i]
            if frame.material_grid is not None:
                g = frame.material_grid
                bounds.append((g.origin - g.spacing * .5,
                               g.origin + (np.asarray(g.values.shape) - .5) * g.spacing))
            if frame.density is not None:
                d = frame.density
                if d.quantity == 'scalar':
                    bounds.append((d.origin-d.spacing*.5, d.origin+(np.asarray(d.values.shape)-.5)*d.spacing))
                active = np.argwhere(np.abs(d.values) >= d.isovalue)
                if len(active):
                    # Camera framing of the visible threshold surface, not a
                    # truncation or resampling of the recorded density grid.
                    lo = np.maximum(active.min(axis=0) - 1, 0)
                    hi = np.minimum(active.max(axis=0) + 1, np.asarray(d.values.shape) - 1)
                    bounds.append((d.origin + lo * d.spacing, d.origin + hi * d.spacing))
            bounds += [(part.vertices.min(axis=0), part.vertices.max(axis=0)) for part in frame.apparatus]
            if frame.positions.shape[0] == 0:
                continue
            pad = frame.radii[:, None] if frame.radii is not None else 0.0
            lo, hi = (frame.positions - pad).min(axis=0), (frame.positions + pad).max(axis=0)
            arrows = vector_segments(frame)
            if arrows.size:
                lo, hi = np.minimum(lo, arrows.min(axis=0)), np.maximum(hi, arrows.max(axis=0))
            bounds.append((lo, hi))
        if not bounds:
            return None
        return np.min([b[0] for b in bounds], axis=0), np.max([b[1] for b in bounds], axis=0)


def particle_instances(frame: ParticleFrame, fallback_radius: float) -> np.ndarray:
    """Instance rows: emitted centre + RGBA + radius. No motion or interpolation."""
    n = frame.positions.shape[0]
    colors = (frame.colors if frame.colors is not None else
              np.tile(np.asarray(frame.color, dtype=np.float32), (n, 1)))
    radii = frame.radii if frame.radii is not None else np.full(n, fallback_radius)
    return np.ascontiguousarray(np.column_stack((frame.positions, colors, radii)), dtype=np.float32)


def bond_segments(frame: ParticleFrame) -> np.ndarray:
    """Only declared bonds, anchored to this held frame's emitted centres."""
    if frame.bonds is None or not frame.bonds.size:
        return np.empty((0, 3), dtype=np.float32)
    return np.ascontiguousarray(frame.positions[frame.bonds].reshape(-1, 3), dtype=np.float32)


def bond_vertices(frame: ParticleFrame) -> np.ndarray:
    """The frame's line-list vertices: declared bonds, then its representation guides."""
    segments = bond_segments(frame)
    if frame.guides is not None:
        segments = np.concatenate((segments, frame.guides))
    return segments


_MISSING = object()


def store_derived(frame: ParticleFrame, key: Any, build) -> None:
    """Build ``key``'s renderer data for ``frame`` unless it is already stored (prefetch side)."""
    if key not in frame.derived:
        frame.derived[key] = build()


def take_derived(frame: ParticleFrame, key: Any, build):
    """Return the data a prefetch derived for ``key`` and drop it from the frame, else
    ``build()`` it here. Taking it once keeps a cached frame from holding a copy of what the
    renderer has already uploaded. Returns ``(value, prefetched)``."""
    value = frame.derived.pop(key, _MISSING)
    if value is _MISSING:
        return build(), False
    return value, True


def vector_segments(frame: ParticleFrame) -> np.ndarray:
    """3D arrows from emitted vectors. Shafts preserve magnitude/direction exactly;
    arrowheads are a display choice (15% of length, 6% half width), with no motion added.
    """
    if frame.vectors is None or not frame.vectors.size:
        return np.empty((0, 3), dtype=np.float32)
    # Native units can make a valid magnitude too small/large to square in float32.
    delta64 = frame.vectors.astype(np.float64)
    length = np.linalg.norm(delta64, axis=1)
    active = length > 0
    origin = frame.positions[active].astype(np.float64)
    delta = delta64[active]
    length = length[active, None]
    if not len(origin):
        return np.empty((0, 3), dtype=np.float32)
    unit = delta / length
    basis = np.zeros_like(unit)
    basis[np.arange(len(unit)), np.argmin(np.abs(unit), axis=1)] = 1
    side = np.cross(unit, basis)
    side /= np.linalg.norm(side, axis=1)[:, None]
    tip = origin + delta
    root = tip - delta * 0.15
    segments = np.stack((origin, tip, root + side * length * 0.06, tip,
                         root - side * length * 0.06, tip), axis=1)
    # The GPU stores float32 vertices; discard an unrepresentable arrow as a unit.
    segments = segments[np.all(np.abs(segments) <= np.finfo(np.float32).max, axis=(1, 2))]
    return np.ascontiguousarray(segments.reshape(-1, 3), dtype=np.float32)


def _radii_and_bonds(payload: dict, count: int):
    radii = bonds = None
    try:
        raw = np.asarray(payload.get("radii"), dtype=np.float32)
        if raw.shape == (count,) and np.all(np.isfinite(raw)) and np.all(raw >= 0):
            radii = np.ascontiguousarray(raw)
    except (ValueError, TypeError):
        pass
    # Validate before integer conversion: fractional/negative/NaN indices must
    # not be truncated into invented bonds. Drop malformed rows independently.
    valid = []
    raw = payload.get("bonds")
    if isinstance(raw, list):
        for pair in raw:
            if not isinstance(pair, (list, tuple)) or len(pair) != 2:
                continue
            if all(isinstance(i, (int, float)) and not isinstance(i, bool) and
                   0 <= i < count and np.isfinite(i) and i == int(i) for i in pair):
                valid.append(pair)
        bonds = np.ascontiguousarray(valid, dtype=np.int64).reshape(-1, 2)
    return radii, bonds


EMPTY = Playback(kind="empty")


def build_trajectory_playback(trajectories: Iterable[Any], max_segments: int = 400_000) -> Playback:
    """Flatten sampled trajectories into time-sorted, medium-aware ribbon instances.

    Geant4 owns each segment's medium and the process ending it. Studio uses that metadata to
    make air paths visibly finer/more transparent and to report real scatter separately from
    boundary refraction. Ribbon width/opacity also follow sampled optical-track count: a weak
    beam is tight and transparent; many overlapping photons build a broader/brighter beam.
    """
    with tempfile.TemporaryFile() as spool:
        return _pack_trajectories(trajectories, max_segments, spool)


# Store both endpoints only once until the source track count fixes the beam strength.
# Keep the time key in float64 so a scrub never merges distinct engine timestamps.
_SEGMENT = np.dtype([("time", "f8"), ("length", "f8"), ("points", "f4", (2, 3)),
                     ("colour", "f4", 3), ("air", "?"), ("scatter", "?")])
_SEGMENT_CHUNK = 8192


def _pack_trajectories(trajectories, max_segments, spool) -> Playback:
    chunk = np.empty(_SEGMENT_CHUNK, dtype=_SEGMENT)
    source_tracks = optical_tracks = count = 0
    medium_counts: Dict[str, int] = {}
    interaction_counts: Dict[str, int] = {}
    medium_interactions: Dict[str, int] = {}
    labelled_materials = 0
    labelled_interactions = 0
    segment_budget_reached = False
    for tr in trajectories:
        source_tracks += 1
        particle = getattr(tr, "particle", "") or ""
        optical = "optical" in particle.lower()
        optical_tracks += int(optical)
        pts = getattr(tr, "points", None) or []
        if len(pts) < 2:
            continue
        if max_segments > 0 and count >= max_segments:
            # Tracks past the segment cut still contribute to the displayed beam strength.
            segment_budget_reached = True
            continue
        times = getattr(tr, "times_ns", None) or []
        energies = getattr(tr, "energies_ev", None) or []
        materials = getattr(tr, "materials", None) or []
        interactions = getattr(tr, "interactions", None) or []
        base = _particle_color(particle)
        for i in range(len(pts) - 1):
            if max_segments > 0 and count >= max_segments:
                segment_budget_reached = True
                break
            p0, p1 = pts[i], pts[i + 1]
            if optical and i + 1 < len(energies):
                color = wavelength_rgb(0.5 * (energies[i] + energies[i + 1]))
            else:
                color = base
            material = materials[i] if i < len(materials) else ""
            # The process/interaction stored at p1 ended this incoming segment.
            interaction = interactions[i + 1] if i + 1 < len(interactions) else ""
            medium_label = material or "(unlabelled medium)"
            interaction_label = interaction or "unknown"
            medium_counts[medium_label] = medium_counts.get(medium_label, 0) + 1
            interaction_counts[interaction_label] = interaction_counts.get(interaction_label, 0) + 1
            pair = f"{medium_label}:{interaction_label}"
            medium_interactions[pair] = medium_interactions.get(pair, 0) + 1
            labelled_materials += int(bool(material))
            labelled_interactions += int(bool(interaction))

            t_end = times[i + 1] if i + 1 < len(times) else float(i + 1)
            length = float(np.linalg.norm(np.asarray(p1) - np.asarray(p0)))
            chunk[count % _SEGMENT_CHUNK] = (t_end, length, (p0, p1), color,
                                              "air" in material.lower(), interaction == "scatter")
            count += 1
            if count % _SEGMENT_CHUNK == 0:
                spool.write(chunk)
    if not count:
        return Playback(kind="empty")
    spool.write(chunk[:count % _SEGMENT_CHUNK])
    spool.flush()
    segments = np.memmap(spool, mode="r", dtype=_SEGMENT, shape=(count,))

    strength_tracks = optical_tracks or source_tracks
    # 192 is the shipped focused-optics budget. sqrt gives a gentle intensity response while
    # preserving a visible single-photon trace. These are labelled rendering choices.
    display_strength = float(np.clip(np.sqrt(strength_tracks / 192.0), 0.08, 1.0))
    base_width_scale = 0.14 + 0.86 * display_strength
    base_opacity = 0.055 + 0.34 * display_strength

    # Stable sorting keeps file order for simultaneous hits. Gather only a chunk at a time
    # into contiguous, file-backed arrays that the GPU uploader and searchsorted can use as-is.
    order = np.argsort(segments["time"], kind="stable")
    with tempfile.TemporaryFile() as vertex_file, tempfile.TemporaryFile() as time_file:
        verts = np.memmap(vertex_file, mode="w+", dtype=np.float32, shape=(count, 2, 8))
        t_sorted = np.memmap(time_file, mode="w+", dtype=np.float64, shape=(count,))
        for start in range(0, count, _SEGMENT_CHUNK):
            block = slice(start, start + _SEGMENT_CHUNK)
            rows = segments[order[block]]
            t_sorted[block] = rows["time"]
            verts[block, :, :3] = rows["points"]
            verts[block, :, 3:6] = rows["colour"][:, None, :]
            width = base_width_scale * np.where(rows["air"], 0.58, 1.0)
            opacity = base_opacity * np.where(rows["air"], 0.72, 1.0)
            width[rows["scatter"]] *= 1.18
            opacity[rows["scatter"]] *= 1.12
            verts[block, :, 6] = width[:, None]
            verts[block, :, 7] = np.minimum(opacity, 0.72)[:, None]
    media_label = ", ".join(f"{k} {v}" for k, v in sorted(medium_counts.items()))
    return Playback(
        kind="trajectory",
        unit="ns",
        t_min=0.0,
        t_max=float(t_sorted[-1]) if t_sorted[-1] > 0.0 else float(len(t_sorted)),
        segment_vertices=verts.reshape(-1, 8),
        segment_t_end=t_sorted,
        medium_counts=medium_counts,
        interaction_counts=interaction_counts,
        medium_interaction_counts=medium_interactions,
        material_label_coverage=labelled_materials / count,
        interaction_label_coverage=labelled_interactions / count,
        source_track_count=source_tracks,
        optical_track_count=optical_tracks,
        display_strength=display_strength,
        ribbon_width_scale=base_width_scale,
        ribbon_opacity=base_opacity,
        mean_step_length_mm=float(np.mean(segments["length"])),
        segment_budget=max_segments,
        segment_budget_reached=segment_budget_reached,
        label=(f"{count} trajectory segments · strength {display_strength:.0%} · "
               f"media {media_label}"),
        source_tag="trajectories",
    )


@dataclass(frozen=True)
class FrameMeta:
    """What a playback needs about a frame without holding its arrays."""

    time: float
    physical_time_s: Optional[float]
    time_scale: float
    point_count: int
    has_vectors: bool
    tag: str

    @staticmethod
    def of(frame: ParticleFrame) -> "FrameMeta":
        return FrameMeta(float(frame.time), frame.physical_time_s, float(frame.time_scale),
                         int(frame.positions.shape[0]), frame.vectors is not None, frame.tag)


# Frames a scrub prefetches ahead of the one shown, at least (environment
# TRECH_STUDIO_PREFETCH_FRAMES overrides; 0 turns prefetch off). Bounded by the cache so a
# prefetch never evicts the frame shown.
PREFETCH_FRAMES = 2

_PREFETCH_EXECUTOR: Optional[ThreadPoolExecutor] = None
_PREFETCH_EXECUTOR_LOCK = threading.Lock()


def prefetch_frames_default() -> int:
    """``TRECH_STUDIO_PREFETCH_FRAMES``, else ``PREFETCH_FRAMES`` raised to one more than the
    derivation processes, so each process has a frame to derive while one is shown."""
    value = os.environ.get("TRECH_STUDIO_PREFETCH_FRAMES")
    if value is not None:
        try:
            return max(0, int(value))
        except ValueError:
            pass
    return max(PREFETCH_FRAMES, derive_processes_default() + 1)


def derive_processes_default() -> int:
    """Worker processes that derive frames' renderer data (``derivation_pool``):
    ``TRECH_STUDIO_DERIVE_PROCESSES``, else half the CPUs, at least 1 and at most 4; 0 derives
    on the prefetch thread instead."""
    value = os.environ.get("TRECH_STUDIO_DERIVE_PROCESSES")
    if value is not None:
        try:
            return max(0, int(value))
        except ValueError:
            pass
    return min(4, max(1, (os.cpu_count() or 2) // 2))


def _prefetch_executor() -> ThreadPoolExecutor:
    """One background worker shared by every streamed playback: prefetch must not compete with
    itself for the emit file or the GIL, and a closed run leaves no thread behind."""
    global _PREFETCH_EXECUTOR
    with _PREFETCH_EXECUTOR_LOCK:
        if _PREFETCH_EXECUTOR is None:
            _PREFETCH_EXECUTOR = ThreadPoolExecutor(max_workers=1,
                                                    thread_name_prefix="trech-frame-prefetch")
        return _PREFETCH_EXECUTOR


class FrameSequence(Sequence):
    """Particle frames rebuilt on demand from their emits, with the last ``cache_size`` kept.

    Used when a run's emits stream from disk (see ``engine.outputs.EmitStore``): opening keeps
    one :class:`FrameMeta` per frame instead of its positions, colours and grids. A frame is the
    same object while it stays cached; after eviction it is rebuilt from the same emit, equal in
    every value. Frames are read-only: a change to one is lost when it leaves the cache.

    :meth:`prefetch` builds the next frames of a scrub on a shared background thread, so a
    sequential playback finds them cached. Indexing never prefetches by itself; a request for a
    frame that is being prefetched waits for that build instead of building it twice. A
    prefetch may also run the renderer's ``derive(frame)`` before the frame is stored, so its
    segments and surface meshes are ready too (:attr:`ParticleFrame.derived`). When ``derive``
    can ``submit`` the frame to worker processes (``derivation_pool.Deriver``), the prefetch
    thread only loads: it hands each frame to a process and moves on to the next, and the frame
    is stored once its entries come back, so several frames derive at once. A ``derive`` with a
    ``budget`` (``derivation_pool.DerivationBudget``) reserves each frame's share before deriving
    it; a frame the budget refuses is still loaded and cached, underived (``derive_deferred``),
    and the renderer builds its geometry when it is shown.
    """

    def __init__(self, metas: Sequence[FrameMeta], loader, cache_size: int = 8,
                 prefetch_ahead: Optional[int] = None):
        self.meta: List[FrameMeta] = list(metas)
        self._loader = loader
        self.cache_size = max(1, int(cache_size))
        self.prefetch_ahead = (prefetch_frames_default() if prefetch_ahead is None
                               else max(0, int(prefetch_ahead)))
        self._cache: "Dict[int, ParticleFrame]" = {}
        self._order: List[int] = []
        self._lock = threading.Lock()
        self._pending: "Dict[int, Future]" = {}
        self._unclaimed: Set[int] = set()  # prefetched frames not yet requested
        self.loads = 0  # frames built (cache misses and prefetches), for diagnostics and tests
        self.prefetched = 0  # of ``loads``, the frames built in the background
        self.prefetch_hits = 0  # requests served by a frame a prefetch built before it was asked for
        self.prefetch_waits = 0  # requests that waited for a prefetch still in flight
        self.derive_failures = 0  # background derivations that raised (the renderer rebuilds)
        self.derive_deferred = 0  # prefetched frames left underived because the budget was full

    def __len__(self) -> int:
        return len(self.meta)

    def _store(self, i: int, frame: ParticleFrame) -> None:
        """Insert ``frame`` as the most recent entry and evict the oldest. Holds ``_lock``.

        Frames already requested go first: a prefetched frame nobody has asked for yet is the
        one about to be shown, even when it was stored before the frames shown since."""
        self._cache[i] = frame
        self._order.append(i)
        while len(self._order) > self.cache_size:
            evicted = next((j for j in self._order if j not in self._unclaimed and j != i), self._order[0])
            self._order.remove(evicted)
            self._cache.pop(evicted, None)
            self._unclaimed.discard(evicted)

    def _cached(self, i: int) -> Optional[ParticleFrame]:
        """The cached frame ``i`` marked most recent, or ``None``. Holds ``_lock``."""
        frame = self._cache.get(i)
        if frame is None:
            return None
        self._order.remove(i)
        self._order.append(i)
        if i in self._unclaimed:
            self._unclaimed.discard(i)
            self.prefetch_hits += 1
        return frame

    def _frame(self, i: int) -> ParticleFrame:
        with self._lock:
            frame = self._cached(i)
            if frame is not None:
                return frame
            future = self._pending.get(i)
        if future is not None:
            try:
                future.result()  # the background build stores its frame and never raises
            except CancelledError:  # cancelled before it started: build it here
                pass
            with self._lock:
                self.prefetch_waits += 1
                frame = self._cached(i)
                if frame is not None:
                    return frame
        frame = self._loader(i)
        if frame is None:  # the emit no longer builds the frame it built when opened
            raise RuntimeError(f"particle frame {i} could not be rebuilt from its emit")
        with self._lock:
            cached = self._cached(i)  # a prefetch scheduled meanwhile may have stored it
            if cached is not None:
                return cached
            self.loads += 1
            self._store(i, frame)
        return frame

    def _background_load(self, i: int, derive, chain: Future) -> None:
        # ``chain`` is the pending entry a request waits on; it completes only when the frame is
        # stored, after a remote derivation too. A request that cancelled it first builds the
        # frame itself.
        if not chain.set_running_or_notify_cancel():
            return
        try:
            frame = self._loader(i)
        except Exception:  # the synchronous request rebuilds it and reports the error
            frame = None
        budget = getattr(derive, "budget", None) if frame is not None and derive is not None else None
        reservation = budget.reserve(frame) if budget is not None else None
        if budget is not None and reservation is None:
            with self._lock:
                self.derive_deferred += 1
            derive = None  # loaded and cached; the renderer derives it when shown
        if frame is not None and derive is not None:
            submit = getattr(derive, "submit", None)
            remote = submit(frame) if submit is not None else None
            if remote is not None:
                remote.add_done_callback(
                    lambda done: self._finish_remote(i, frame, done, chain, reservation))
                return
            # Before the frame is stored: a request for it waits here instead of deriving twice.
            try:
                derive(frame)
            except Exception:  # whatever was not derived is built on request, as without prefetch
                with self._lock:
                    self.derive_failures += 1
            if reservation is not None:
                reservation.settle(frame.derived)
        self._finish(i, frame, chain)

    def _finish_remote(self, i: int, frame: ParticleFrame, done: Future, chain: Future,
                       reservation=None) -> None:
        try:
            entries = done.result()
        except BaseException:  # noqa: BLE001 - cancelled or failed: the renderer builds it
            entries = None
            with self._lock:
                self.derive_failures += 1
        for key, value in (entries or {}).items():
            frame.derived.setdefault(key, value)
        if reservation is not None:
            # The worker's copy is gone and the entries live in the cached frame from here on,
            # bounded by ``cache_size``.
            reservation.settle(entries)
        self._finish(i, frame, chain)

    def _finish(self, i: int, frame: Optional[ParticleFrame], chain: Future) -> None:
        with self._lock:
            self._pending.pop(i, None)
            if frame is not None and i not in self._cache:
                self.loads += 1
                self.prefetched += 1
                self._store(i, frame)
                self._unclaimed.add(i)
        chain.set_result(None)

    def prefetch(self, i: int, step: int = 1, derive=None) -> List[int]:
        """Build the ``prefetch_ahead`` frames after ``i`` (before it when ``step`` is negative)
        in the background and return the indices scheduled. Frames already cached or in flight
        are skipped. At most ``cache_size - 1`` frames are prefetched, so the frame shown stays
        cached. ``derive(frame)``, when given, runs on the worker after each build; it must read
        only the frame and values it captured, never live renderer or GPU state."""
        ahead = min(self.prefetch_ahead, self.cache_size - 1)
        if ahead <= 0:
            return []
        n = len(self)
        if i < 0:
            i += n
        direction = -1 if step < 0 else 1
        scheduled: List[int] = []
        with self._lock:
            for k in range(1, ahead + 1):
                j = i + k * direction
                if not 0 <= j < n:
                    break
                if j in self._cache or j in self._pending:
                    continue
                chain: Future = Future()
                self._pending[j] = chain
                _prefetch_executor().submit(self._background_load, j, derive, chain)
                scheduled.append(j)
        return scheduled

    def cancel_prefetch(self) -> None:
        """Drop prefetches that have not started (a closed or replaced playback)."""
        with self._lock:
            pending = list(self._pending.items())
        for j, future in pending:
            if future.cancel():
                with self._lock:
                    self._pending.pop(j, None)

    def wait_prefetch(self, timeout: Optional[float] = None) -> None:
        """Wait until every scheduled prefetch has finished (tests, measurements)."""
        with self._lock:
            futures = list(self._pending.values())
        for future in futures:
            try:
                future.result(timeout=timeout)
            except Exception:
                pass

    def __getitem__(self, i):
        if isinstance(i, slice):
            return [self._frame(k) for k in range(*i.indices(len(self)))]
        n = len(self)
        if i < 0:
            i += n
        if not 0 <= i < n:
            raise IndexError("particle frame index out of range")
        return self._frame(i)

    def __iter__(self):
        for i in range(len(self)):
            yield self._frame(i)

    def __bool__(self) -> bool:
        return bool(self.meta)


def frame_metas(frames: Sequence[ParticleFrame]) -> List[FrameMeta]:
    """Per-frame metadata without loading frames that stream from disk."""
    if isinstance(frames, FrameSequence):
        return frames.meta
    return [FrameMeta.of(frame) for frame in frames]


def _streamed(emits: Sequence[Any]) -> bool:
    """True when the emits come from an out-of-core store (their payloads stay on disk)."""
    return any(hasattr(emit, "read_payload") for emit in emits[:1])


def _read_payload(emit: Any, streamed: bool) -> Any:
    return emit.read_payload(cache=False) if streamed else getattr(emit, "payload", None)


def _collect_frames(emits: Sequence[Any], tag: str, build) -> Tuple[Sequence[ParticleFrame], List[FrameMeta]]:
    """Run ``build(payload, ordinal)`` over the ``tag`` emits, in emit order, and return the
    frames sorted by time with their metadata. In-memory emits give a list; streamed emits give a
    :class:`FrameSequence` whose frames are rebuilt by the same ``build`` call on demand. ``build``
    may carry state fixed by the first accepted frame (a stream, a length unit); on demand it is
    called again with that state already fixed, so it accepts exactly the frames it accepted."""
    streamed = _streamed(emits)
    if not streamed:
        frames: List[ParticleFrame] = []
        for emit in emits:
            if getattr(emit, "tag", None) != tag:
                continue
            frame = build(getattr(emit, "payload", None), len(frames))
            if frame is not None:
                frames.append(frame)
        frames.sort(key=lambda frame: frame.time)
        return frames, [FrameMeta.of(frame) for frame in frames]
    records = []
    for emit in emits:
        if getattr(emit, "tag", None) != tag:
            continue
        frame = build(_read_payload(emit, True), len(records))
        if frame is not None:
            records.append((FrameMeta.of(frame), emit, len(records)))
        del frame
    records.sort(key=lambda record: record[0].time)
    metas = [record[0] for record in records]

    def load(i: int) -> Optional[ParticleFrame]:
        _, emit, ordinal = records[i]
        return build(_read_payload(emit, True), ordinal)

    return FrameSequence(metas, load), metas


def build_particle_playback(emits: Sequence[Any], tag: str, unit_scale_mm: float,
                            up_axis: str = "y") -> Playback:
    """Collect ``tag`` emits (each carrying an ``xyz`` position array) into ordered frames.

    ``up_axis`` names the emit's vertical axis; frames are remapped to the viewport's y-up frame
    so an emit that uses z-up (e.g. ``fluid_frame``) stands upright instead of lying flat.
    """
    def build(payload: Any, ordinal: int) -> Optional[ParticleFrame]:
        if not isinstance(payload, dict):
            return None
        xyz = payload.get("xyz") or payload.get("positions") or payload.get("particles")
        if not xyz:
            return None
        pos = np.asarray(xyz, dtype=np.float32)
        if pos.ndim != 2 or pos.shape[1] < 3:
            return None
        pos = _to_yup(pos[:, :3] * float(unit_scale_mm), up_axis)
        t = payload.get("time_s")
        if t is None:
            t = payload.get("time")
        if t is None:
            t = payload.get("tick")
        if t is None:
            t = float(ordinal)
        return ParticleFrame(time=float(t), positions=pos, tag=tag, phase=str(payload.get("phase") or ""))

    frames, metas = _collect_frames(emits, tag, build)
    if not metas:
        return Playback(kind="empty")
    times = np.asarray([meta.time for meta in metas], dtype=np.float64)
    unit = "s" if any(getattr(e, "tag", None) == tag for e in emits) else "frame"
    return Playback(
        kind="particles",
        unit=unit,
        t_min=float(times[0]),
        t_max=float(times[-1]),
        frames=frames,
        frame_times=np.ascontiguousarray(times),
        label=f"{len(metas)} {tag} frames",
        source_tag=tag,
    )


def build_material_frame_playback(emits: Sequence[Any], tag: str = "material_frame",
                                  up_axis: str = "z", stream_name: Optional[str] = None) -> Playback:
    """Build multi-material particle frames emitted with per-particle RGBA.

    Contract: payload ``positions_mm`` (or ``positions`` for a frame declaring a non-mm
    ``length_unit``) is Mx3 and ``colors_rgba`` is Mx3/Mx4. The scenario/engine owns both
    positions and derived colours; Studio only remaps the declared up axis (a frame's own
    ``up_axis`` wins over the caller default). Frames may additionally request a labelled fused
    density surface; frames without that hint remain sprites. A run may emit several independent
    timelines distinguished by ``stream``; one is played (the first emitted), like classic
    ``trech-viz``. Emitted radii draw true-size spheres and bonds join the held
    centres. Non-mm streams retain their native units and hide the Geant4 scene.
    Remaining observer extensions are tracked in the shared ``ROADMAP.md`` (Studio desktop UI).
    Streamed emits give frames rebuilt on demand (:class:`FrameSequence`).
    """
    st: Dict[str, Any] = {"stream": None, "length_unit": None, "clock_unit": "s", "show_geant4_scene": True}

    def build(payload: Any, ordinal: int) -> Optional[ParticleFrame]:
        if not isinstance(payload, dict):
            return None
        frame_stream = str(payload.get("stream") or "")
        if stream_name is not None and frame_stream != stream_name:
            return None
        if st["stream"] is not None and frame_stream != st["stream"]:
            return None
        raw_pos = payload.get("positions_mm")
        if raw_pos is None:
            raw_pos = payload.get("positions")
        raw_col = payload.get("colors_rgba")
        if raw_pos is None or raw_col is None:
            return None
        pos = np.asarray(raw_pos, dtype=np.float32)
        colors = np.asarray(raw_col, dtype=np.float32)
        if pos.size == 0 and colors.size == 0:
            pos = np.empty((0, 3), dtype=np.float32)
            colors = np.empty((0, 4), dtype=np.float32)
        if pos.ndim != 2 or pos.shape[1] < 3 or colors.ndim != 2 or colors.shape[0] != pos.shape[0]:
            return None
        if colors.shape[1] == 3:
            colors = np.concatenate(
                [colors, np.full((colors.shape[0], 1), 0.75, dtype=np.float32)], axis=1
            )
        if colors.shape[1] < 4:
            return None
        frame_up = str(payload.get("up_axis") or up_axis).lower()
        if frame_up not in ("x", "y", "z"):
            frame_up = up_axis
        frame_unit = str(payload.get("length_unit") or "mm").lower()
        if st["length_unit"] is None:
            st["stream"] = frame_stream
            st["length_unit"] = frame_unit
            st["clock_unit"] = str(payload.get("time_unit") or "s")
            st["show_geant4_scene"] = payload.get("show_geant4_scene") is not False
        elif frame_unit != st["length_unit"]:
            return None  # one stream cannot silently change its spatial scale
        radii, bonds = _radii_and_bonds(payload, pos.shape[0])
        vectors = None
        try:
            raw_vectors = np.asarray(payload.get("vectors"), dtype=np.float32)
            if raw_vectors.shape == (pos.shape[0], 3) and np.all(np.isfinite(raw_vectors)):
                vectors = _to_yup(raw_vectors, frame_up)
        except (TypeError, ValueError):
            pass
        pos = _to_yup(pos[:, :3], frame_up)
        colors = np.ascontiguousarray(np.clip(colors[:, :4], 0.0, 1.0), dtype=np.float32)
        # A scenario may emit a shortened, observer-readable clock while retaining physical
        # time. Studio follows that emitted mapping; it does not choose or infer acceleration.
        time = payload.get(
            "playback_time_s",
            payload.get("time_s", payload.get("time", payload.get("minute", ordinal))),
        )
        physical_time = payload.get("physical_time_s", payload.get("time_s"))
        time_scale = float(payload.get("time_scale", 1.0) or 1.0)
        hud = payload.get("hud_lines")
        legend = payload.get("legend")
        hud = hud if isinstance(hud, (list, tuple)) else []
        legend = legend if isinstance(legend, (list, tuple)) else []
        frame = ParticleFrame(
            time=float(time), positions=pos, tag=tag,
            phase=str(payload.get("phase") or ""), colors=colors,
            physical_time_s=float(physical_time) if physical_time is not None else None,
            time_scale=time_scale,
            surface=_surface_to_yup(payload.get("render_surface"), frame_up),
            radii=radii, bonds=bonds, vectors=vectors,
            clock_text=str(payload.get("clock_text") or "")[:240],
            hud_lines=tuple(str(line)[:240] for line in hud[:6]),
            legend=tuple((str(item["label"])[:120], item.get("color_rgba", [1, 1, 1, 1]))
                for item in legend[:12]
                if isinstance(item, dict) and isinstance(item.get("label"), str)),
        )
        from .scalar import scalar_grid, recorded_camera, recorded_projection
        frame.camera = recorded_camera(payload.get('render_camera'))
        frame.camera_projection = recorded_projection(payload.get('render_camera'))
        if 'scalar_field' in payload:
            frame.density, frame.display = scalar_grid(payload['scalar_field'], frame_up)
        if 'interface_mesh' in payload:
            from .interfaces import interface_mesh
            frame.interface = interface_mesh(payload['interface_mesh'], frame_up)
        from .apparatus import parse_apparatus, parse_view_bounds
        frame.apparatus = parse_apparatus(payload.get('apparatus'), frame_up)
        frame.view_bounds = parse_view_bounds(payload.get('view_bounds'), frame_up)
        from .materials import phase_grid, MaterialGroup
        frame.material_grid = phase_grid(payload.get('grid'), frame_up)
        groups, used = [], set()
        if payload.get('material_groups') and frame_unit != 'mm':
            raise ValueError('Material group Gaussian parameters currently require mm frames')
        for raw in payload.get('material_groups', []):
            indices = np.asarray(raw['point_indices'])
            rgba = np.asarray(raw['color_rgba'], dtype=np.float32)
            surface = _surface_to_yup(raw.get('render_surface'), frame_up)
            if (indices.ndim != 1 or (indices.size and indices.dtype.kind not in 'iu')
                    or np.any(indices < 0) or np.any(indices >= len(pos))
                    or len(set(indices)) != len(indices) or used.intersection(indices)
                    or rgba.shape != (4,) or not np.all(np.isfinite(rgba))
                    or np.any((rgba < 0) | (rgba > 1)) or surface is None
                    or not surface.positions_unmodified or raw.get('phase') not in ('solid', 'liquid', 'gas', 'grains')):
                raise ValueError('Invalid material group declaration')
            used.update(indices)
            groups.append(MaterialGroup(str(raw['label']), raw['phase'], indices.astype(np.int64), rgba, surface))
        frame.material_groups = tuple(groups)
        if groups and (frame.material_grid is not None or frame.surface is not None):
            raise ValueError('Material groups cannot overlap a whole-frame grid/surface declaration')
        return frame

    frames, metas = _collect_frames(emits, tag, build)
    if not metas:
        return Playback(kind="empty")
    times = np.asarray([meta.time for meta in metas], dtype=np.float64)
    physical_times = [meta.physical_time_s for meta in metas if meta.physical_time_s is not None]
    accelerated = any(meta.time_scale > 1.0 + 1e-9 for meta in metas)
    return Playback(
        kind="particles", unit="playback s" if accelerated else st["clock_unit"],
        t_min=float(times[0]), t_max=float(times[-1]),
        frames=frames, frame_times=np.ascontiguousarray(times),
        label=(f"{len(metas)} material-resolved frames" +
               (" · emitted accelerated observer clock" if accelerated else "")),
        source_tag=tag, length_unit=st["length_unit"] or "mm", show_geant4_scene=st["show_geant4_scene"],
        physical_t_min=min(physical_times) if physical_times else None,
        physical_t_max=max(physical_times) if physical_times else None,
        time_accelerated=accelerated,
    )


def build_playback(trajectories: Optional[Iterable[Any]] = None,
                   emits: Optional[Sequence[Any]] = None,
                   *, max_segments: int = 400_000, quantum_view: Optional[str] = None) -> Playback:
    """Pick the richest available preview for a run: trajectories first, then particle frames.

    Trajectories (optics/particle runs) win when present because they carry per-step time;
    otherwise a known particle family (``fluid_frame`` — the shaken glass of water) is placed
    spatially. Returns :data:`EMPTY` when a run has neither.
    """
    from .probability import build_probability_playback
    pb = build_probability_playback(emits or (), quantum_view)
    if not pb.is_empty:
        return pb
    pb = build_trajectory_playback(trajectories if trajectories is not None else (), max_segments=max_segments)
    if not pb.is_empty:
        return pb
    pb = build_material_frame_playback(emits or ())
    if not pb.is_empty:
        return pb
    for tag, scale, up_axis in _PARTICLE_FAMILIES:
        pb = build_particle_playback(emits or (), tag=tag, unit_scale_mm=scale, up_axis=up_axis)
        if not pb.is_empty:
            return pb
    return EMPTY
