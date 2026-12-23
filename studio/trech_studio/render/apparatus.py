"""Moving apparatus a scenario records in its frames: glass, pistons, membranes, periodic cells.

``material_frame.apparatus`` lists shapes that the scenario's own solver may move, deform or break
from frame to frame, unlike the static Geant4 scene. Studio draws them from the recorded numbers:

* boxes, cylinders, spheres and authored triangle meshes become triangles;
* segments and ``wire`` shapes become thin tubes, whose width is a display choice;
* opaque parts write depth, so they hide what is behind them;
* translucent parts are sorted triangle by triangle, together with the frame's fused surface when it
  has one. That is what puts the near wall of a vessel in front of its water and the far wall behind.

Nothing here moves, interpolates or invents geometry. A malformed part is dropped, never repaired,
as in the classic viewer.
"""
from __future__ import annotations

from dataclasses import dataclass
from typing import Any, List, Optional, Sequence, Tuple

import numpy as np

from . import mesh as meshgen

SHAPES = ("box", "cylinder", "sphere", "segment", "mesh")
# Tube half-width of drawn lines, as a fraction of the frame's diagonal.
LINE_HALF_WIDTH = 0.0012
_ORDER = {"y": (0, 1, 2), "z": (0, 2, 1), "x": (1, 0, 2)}  # as playback._to_yup
_AXES = {"x": 0, "y": 1, "z": 2}


@dataclass
class ApparatusPart:
    """One recorded part in the viewport's y-up frame: triangles, or line segments."""

    label: str
    shape: str
    rgba: np.ndarray                         # (4,) or one row per vertex
    vertices: np.ndarray                     # (N, 3) float32; (2S, 3) end points for lines
    normals: Optional[np.ndarray] = None     # (N, 3); None: smooth normals from the triangles
    faces: Optional[np.ndarray] = None       # (M, 3) uint32; None: the vertices are line ends

    @property
    def opaque(self) -> bool:
        return bool(np.all(self.rgba[..., 3] >= 0.999))


def _vector(raw: Any, default=(0.0, 0.0, 0.0)) -> np.ndarray:
    values = np.asarray(default if raw is None else raw, dtype=np.float64)
    if values.shape != (3,) or not np.all(np.isfinite(values)):
        raise ValueError("a vector needs three finite numbers")
    return values


def _colour(raw: Any) -> np.ndarray:
    values = np.asarray((0.8, 0.8, 0.8, 1.0) if raw is None else raw, dtype=np.float32)
    if values.shape == (3,):
        values = np.append(values, np.float32(1.0))
    if values.shape != (4,) or not np.all(np.isfinite(values)):
        raise ValueError("a colour needs three or four finite numbers")
    return np.clip(values, 0.0, 1.0)


def _yup(points: np.ndarray, up_axis: str) -> np.ndarray:
    return np.ascontiguousarray(np.asarray(points)[..., _ORDER[up_axis]], dtype=np.float32)


def _box_edges(centre: np.ndarray, size: np.ndarray) -> np.ndarray:
    corner = centre + (np.array([[i, j, k] for i in (0, 1) for j in (0, 1) for k in (0, 1)]) - 0.5) * size
    pairs = [(a, b) for a in range(8) for b in range(a + 1, 8) if bin(a ^ b).count("1") == 1]
    return corner[np.asarray(pairs)].reshape(-1, 3)


def _circle(centre: np.ndarray, radius: float, axis: int, sides: int = 48) -> np.ndarray:
    angle = np.linspace(0, 2 * np.pi, sides + 1)
    ring = np.zeros((sides + 1, 3))
    ring[:, (axis + 1) % 3], ring[:, (axis + 2) % 3] = radius * np.cos(angle), radius * np.sin(angle)
    return np.stack((ring[:-1], ring[1:]), axis=1).reshape(-1, 3) + centre


def _wire(shape: str, centre, size, radius: float, height: float, axis: int) -> np.ndarray:
    if shape == "box":
        return _box_edges(centre, size)
    if shape == "sphere":
        return np.concatenate([_circle(centre, radius, k) for k in range(3)])
    up = np.zeros(3)
    up[axis] = 0.5 * height
    sides = np.zeros((4, 3))
    sides[[0, 1], (axis + 1) % 3] = radius, -radius
    sides[[2, 3], (axis + 2) % 3] = radius, -radius
    uprights = np.stack((centre + sides - up, centre + sides + up), axis=1).reshape(-1, 3)
    return np.concatenate((_circle(centre - up, radius, axis), _circle(centre + up, radius, axis), uprights))


def _solid(shape: str, size, radius: float, height: float, axis: int, capped: bool):
    if shape == "box":
        return meshgen.box(tuple(np.abs(size)))
    if shape == "sphere":
        return meshgen.sphere(radius, rings=16, sectors=24)
    data = meshgen.cylinder(radius, height, sectors=40)  # along z
    if not capped:  # keep the wall only
        flat = np.abs(data.vertices[:, 5]) > 0.5
        triangles = data.indices.reshape(-1, 3)
        data = meshgen.MeshData(data.vertices, triangles[~flat[triangles].any(axis=1)].ravel())
    if axis != 2:  # a cyclic turn of the axes takes z to x, and twice takes it to y
        order = (2, 0, 1) if axis == 0 else (1, 2, 0)
        data = meshgen.MeshData(np.column_stack((data.vertices[:, :3][:, order], data.vertices[:, 3:][:, order])),
                                data.indices)
    return data


def _part(item: dict, up_axis: str) -> Optional[ApparatusPart]:
    shape = str(item.get("shape") or "").lower()
    if shape not in SHAPES:
        return None
    label, rgba = str(item.get("label") or "")[:120], _colour(item.get("color_rgba"))
    style = str(item.get("style") or "surface").lower()
    if shape == "segment":
        ends = np.stack((_vector(item.get("from")), _vector(item.get("to"))))
        return ApparatusPart(label, shape, rgba, _yup(ends, up_axis))
    if shape == "mesh":
        vertices = np.asarray(item.get("vertices"), dtype=np.float32)
        faces = np.asarray(item.get("faces"))
        if (vertices.ndim != 2 or vertices.shape[1] != 3 or not np.all(np.isfinite(vertices)) or faces.ndim != 2
                or faces.shape[1] != 3 or not len(faces) or faces.dtype.kind not in "iu"
                or faces.min() < 0 or faces.max() >= len(vertices)):
            return None
        if item.get("vertex_rgba") is not None:
            colours = np.asarray(item["vertex_rgba"], dtype=np.float32)
            if colours.shape == (len(vertices), 4) and np.all(np.isfinite(colours)):
                rgba = np.clip(colours, 0.0, 1.0)
        if style == "wire":
            edges = np.unique(np.sort(faces[:, [[0, 1], [1, 2], [2, 0]]].reshape(-1, 2), axis=1), axis=0)
            return ApparatusPart(label, shape, rgba[edges].reshape(-1, 4) if rgba.ndim == 2 else rgba,
                                 _yup(vertices[edges].reshape(-1, 3), up_axis))
        return ApparatusPart(label, shape, rgba, _yup(vertices, up_axis), None, faces.astype(np.uint32))
    centre, size = _vector(item.get("center")), _vector(item.get("size"))
    radius, height = float(item.get("radius") or 0.0), float(item.get("height") or 0.0)
    axis = _AXES[str(item.get("axis") or "z").lower()]
    if not np.isfinite([radius, height]).all() or (shape == "box" and not np.any(size)) or (shape != "box" and radius <= 0):
        return None
    if style == "wire":
        return ApparatusPart(label, shape, rgba, _yup(_wire(shape, centre, np.abs(size), radius, height, axis), up_axis))
    data = _solid(shape, size, radius, height, axis, style != "open")
    return ApparatusPart(label, shape, rgba, _yup(data.vertices[:, :3] + centre, up_axis),
                         _yup(data.vertices[:, 3:6], up_axis), data.indices.reshape(-1, 3))


def parse_apparatus(raw: Any, up_axis: str) -> Tuple[ApparatusPart, ...]:
    """The valid parts of a frame's ``apparatus`` list, in the viewport's y-up frame."""
    parts: List[ApparatusPart] = []
    for item in raw if isinstance(raw, list) else []:
        try:
            part = _part(item, up_axis) if isinstance(item, dict) else None
        except (KeyError, TypeError, ValueError, OverflowError):
            continue
        if part is not None:
            parts.append(part)
    return tuple(parts)


def parse_view_bounds(raw: Any, up_axis: str) -> Optional[Tuple[np.ndarray, np.ndarray]]:
    """The recorded region to look at, ``{min, max}``, as (low, high) corners in the viewport frame."""
    try:
        ends = _yup(np.stack((_vector(raw["min"]), _vector(raw["max"]))), up_axis)
    except (KeyError, TypeError, ValueError):
        return None
    return (ends[0], ends[1]) if np.all(ends[1] > ends[0]) else None


def smooth_normals(vertices: np.ndarray, faces: np.ndarray) -> np.ndarray:
    """Area-weighted vertex normals; unused or degenerate vertices point up."""
    a, b, c = (vertices[faces[:, k]].astype(np.float64) for k in range(3))
    across = np.cross(b - a, c - a)
    normals = np.zeros((len(vertices), 3))
    for k in range(3):
        for axis in range(3):
            normals[:, axis] += np.bincount(faces[:, k], across[:, axis], len(vertices))
    length = np.linalg.norm(normals, axis=1)
    flat = length < 1e-12
    normals[flat], length[flat] = (0.0, 1.0, 0.0), 1.0
    return (normals / length[:, None]).astype(np.float32)


def _tubes(ends: np.ndarray, rgba: np.ndarray, half: float) -> Tuple[np.ndarray, np.ndarray]:
    """Four-sided tubes along (2S, 3) end points, as packed vertices and triangles."""
    start, stop = ends[::2].astype(np.float64), ends[1::2].astype(np.float64)
    colours = np.broadcast_to(rgba, (len(ends), 4))
    along = stop - start
    length = np.linalg.norm(along, axis=1)
    keep = length > 0
    start, stop, along, length = start[keep], stop[keep], along[keep], length[keep]
    colours = np.stack((colours[::2][keep], colours[1::2][keep]), axis=1)
    count = len(start)
    if not count:
        return np.empty((0, 10), np.float32), np.empty((0, 3), np.uint32)
    along /= length[:, None]
    helper = np.zeros_like(along)
    helper[np.arange(count), np.argmin(np.abs(along), axis=1)] = 1.0
    u = np.cross(along, helper)
    u /= np.linalg.norm(u, axis=1)[:, None]
    v = np.cross(along, u)
    out = np.stack((u, v, -u, -v), axis=1)  # (S, 4, 3) outward
    corners = np.stack((start[:, None] + half * out, stop[:, None] + half * out), axis=1)  # (S, 2, 4, 3)
    normals = np.broadcast_to(out[:, None], corners.shape)
    shade = np.broadcast_to(colours[:, :, None], (count, 2, 4, 4))
    vertices = np.concatenate((corners, normals, shade), axis=3).reshape(-1, 10)
    side = np.arange(4)
    pattern = np.concatenate([np.stack((side, side + 4, (side + 1) % 4 + 4), axis=1),
                              np.stack((side, (side + 1) % 4 + 4, (side + 1) % 4), axis=1)])
    faces = (pattern[None] + 8 * np.arange(count)[:, None, None]).reshape(-1, 3)
    return vertices.astype(np.float32), faces.astype(np.uint32)


def frame_diagonal(parts: Sequence[ApparatusPart], positions: np.ndarray) -> float:
    clouds = [part.vertices for part in parts] + ([positions] if len(positions) else [])
    low = np.min([cloud.min(axis=0) for cloud in clouds], axis=0)
    high = np.max([cloud.max(axis=0) for cloud in clouds], axis=0)
    return float(np.linalg.norm(high - low)) or 1.0


def pack(parts: Sequence[ApparatusPart], opaque: bool, line_half_width: float,
         extra: Sequence[Tuple[Any, np.ndarray]] = ()) -> Tuple[np.ndarray, np.ndarray]:
    """Interleaved [position, normal, RGBA] vertices and triangle indices of the opaque or the
    translucent parts. ``extra`` adds (mesh, RGBA) layers, such as the frame's fused surface."""
    vertices, indices, offset = [], [], 0

    def add(rows: np.ndarray, faces: np.ndarray) -> None:
        nonlocal offset
        if len(faces):
            vertices.append(rows)
            indices.append(faces.astype(np.uint32) + np.uint32(offset))
            offset += len(rows)

    for part in parts:
        if part.opaque != opaque:
            continue
        if part.faces is None:
            add(*_tubes(part.vertices, part.rgba, line_half_width))
            continue
        normals = part.normals if part.normals is not None else smooth_normals(part.vertices, part.faces)
        add(np.column_stack((part.vertices, normals, np.broadcast_to(part.rgba, (len(part.vertices), 4)))), part.faces)
    for mesh, rgba in extra:
        add(np.column_stack((mesh.vertices, np.broadcast_to(rgba, (len(mesh.vertices), 4)))), mesh.indices.reshape(-1, 3))
    if not vertices:
        return np.empty((0, 10), np.float32), np.empty(0, np.uint32)
    return (np.ascontiguousarray(np.concatenate(vertices), dtype=np.float32),
            np.ascontiguousarray(np.concatenate(indices).ravel(), dtype=np.uint32))
