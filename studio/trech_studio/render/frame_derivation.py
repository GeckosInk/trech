"""CPU-side renderer data for one particle frame, built the same way on either thread.

The renderer turns a held :class:`~.playback.ParticleFrame` into line segments, fused-surface
meshes, density isosurfaces and material boundaries before it uploads them. These functions do
that CPU part only: they take the frame and plain settings and never touch the GPU or live
renderer state, so a streamed playback's background prefetch can build a frame's data with
:func:`derive_frame` while the UI thread draws the previous one. The renderer then takes each
result from :attr:`ParticleFrame.derived` with :func:`~.playback.take_derived`, or builds it
itself with the same function when the prefetch did not (or derived it for other settings).

Everything here is a display representation of recorded frames: positions, colours and grids
are read, never changed, and no physics, RNG or emitted field depends on it.
"""
from __future__ import annotations

from dataclasses import astuple, dataclass, field, replace
from typing import Any, List, Optional, Tuple

import numpy as np

from .apparatus import LINE_HALF_WIDTH, frame_diagonal, pack
from .density import DensityDisplay, mass_level
from .materials import colored_material_mesh, material_meshes
from .metaballs import DensityGrid, density_surface_mesh, gaussian_surface_mesh
from .playback import ParticleFrame, ParticleSurface, bond_vertices, store_derived, vector_segments

# Density display modes drawn as GPU volumes or slices: nothing to extract on the CPU.
GPU_DENSITY_MODES = ("volume", "slice", "levels")


@dataclass(frozen=True)
class DerivationSettings:
    """The renderer settings a frame's CPU data depends on, captured when a prefetch is asked.

    ``memory_mib`` is ``None`` without a render budget (no grid bound, as in the renderer).
    ``density_display`` is the renderer's display at capture time; a frame's own recorded
    display wins, exactly as when the renderer shows that frame.
    """

    detail: float = 1.0
    memory_mib: Optional[int] = None
    merge_scale: float = 1.0
    density_display: DensityDisplay = field(default_factory=DensityDisplay)


def max_grid_cells(memory_mib: Optional[int]) -> int:
    """Grid-cell bound shared by surface extraction and material boundaries."""
    return max(8, memory_mib * 2**20 // 512) if memory_mib is not None else 500000


def render_surface(frame: ParticleFrame, settings: DerivationSettings) -> Optional[ParticleSurface]:
    """The emitted fused surface at this render's merge scale and grid bound, or ``None``.

    Every centre, kernel width and iso level is kept; only the merge scale (a display choice)
    and the extraction grid spacing (bounded by the memory allowance) change.
    """
    if frame.surface is None or not frame.surface.positions_unmodified:
        return None
    scale = settings.merge_scale
    surface = replace(frame.surface, sigma_mm=frame.surface.sigma_mm * scale,
                      neck_mode=frame.surface.neck_mode if scale == 1 else "none")
    if settings.memory_mib is not None:
        # Bound the grid estimate (including extraction temporaries).
        span = (np.ptp(frame.positions, axis=0) + 6.5 * surface.sigma_mm
                if len(frame.positions) else np.ones(3))
        spacing = max(0.05, surface.grid_spacing_mm / settings.detail)
        max_cells = max_grid_cells(settings.memory_mib)
        for _ in range(16):
            cells = float(np.prod(np.ceil(span / spacing) + 3))
            if cells <= max_cells:
                break
            spacing *= max(1.05, (cells / max_cells) ** (1 / 3))
        surface = replace(surface, grid_spacing_mm=spacing)
    return surface


def surface_key(surface: ParticleSurface) -> Tuple:
    return ("surface",) + astuple(surface)


def surface_mesh(frame: ParticleFrame, surface: ParticleSurface):
    return gaussian_surface_mesh(frame.positions, surface)


def frame_display(frame: ParticleFrame, display: DensityDisplay) -> DensityDisplay:
    """The display a frame is drawn with: its recorded one, else the renderer's."""
    return frame.display if frame.display is not None else display


def density_threshold(density, display: DensityDisplay) -> float:
    level = mass_level(density, display.mass_percent)
    return level["threshold"] if level else density.isovalue


def density_key(display: DensityDisplay, threshold: float) -> Tuple:
    return ("density", display.mode, threshold, display.opacity)


def density_layer_meshes(density, display: DensityDisplay, threshold: float) -> List[Tuple[Any, tuple]]:
    """(mesh, RGBA) isosurfaces for a surface/contour/phase density display, empty ones left out."""
    layers = []
    if display.mode == "contours":
        for percent, alpha in ((90, .12), (50, .24), (10, .55)):
            contour = mass_level(density, percent)
            if contour:
                if density.quantity == "density_difference":
                    layers.extend([(density.values, contour["threshold"], (1., .43, .16, alpha)),
                                   (-density.values, contour["threshold"], (.18, .66, 1., alpha))])
                else:
                    layers.append((density.values, contour["threshold"], (.18, .68, 1., alpha)))
    elif display.mode == "phase" and density.amplitude is not None:
        layers = [(density.amplitude, np.sqrt(threshold), (1., .43, .16, display.opacity)),
                  (-density.amplitude, np.sqrt(threshold), (.18, .66, 1., display.opacity))]
    elif density.quantity == "density_difference":
        layers = [(density.values, threshold, (1., .43, .16, .55)),
                  (-density.values, threshold, (.18, .66, 1., .55))]
    else:
        layers = [(density.values, threshold, density.rgba)]
    meshes = []
    for values, iso, color in layers:
        if iso <= 0 and density.quantity != "scalar":
            continue
        if density.quantity == "scalar":
            color = (*density.rgba[:3], display.opacity)
        mesh = density_surface_mesh(DensityGrid(values, density.origin, density.spacing), iso,
                                    density.active_mask if density.quantity == "scalar" else None)
        if mesh.index_count:
            meshes.append((mesh, color))
    return meshes


def overlay_threshold(overlay: dict, display: DensityDisplay) -> float:
    levels = (overlay["statistics"] or {}).get("mass_levels", [])
    return levels[display.mass_percent - 1]["threshold"] if levels else .02


def overlay_key(overlay_id: str, threshold: float) -> Tuple:
    return ("overlay", overlay_id, threshold)


def overlay_meshes(overlay: dict, threshold: float) -> List[Tuple[Any, tuple]]:
    """Signed-amplitude lobes of an orbital overlaid on a density, as (mesh, RGBA)."""
    meshes = []
    for sign, color in ((1, (1., .43, .16, .5)), (-1, (.18, .66, 1., .5))):
        mesh = density_surface_mesh(DensityGrid(sign * overlay["amplitude"], overlay["origin"],
                                                overlay["spacing"]), np.sqrt(threshold))
        if mesh.index_count:
            meshes.append((mesh, color))
    return meshes


def material_key(settings: DerivationSettings) -> Tuple:
    return ("materials", settings.detail, max_grid_cells(settings.memory_mib), settings.merge_scale)


def material_data(frame: ParticleFrame, settings: DerivationSettings):
    """(vertices, indices, descriptions, keep) for a frame's material grid or groups."""
    layers, descriptions, keep = material_meshes(frame, settings.detail,
                                                 max_grid_cells(settings.memory_mib),
                                                 settings.merge_scale)
    vertices, indices = colored_material_mesh(layers)
    return vertices, indices, descriptions, keep


def apparatus_key(frame: ParticleFrame, settings: DerivationSettings) -> Tuple:
    surface = render_surface(frame, settings)
    return ("apparatus",) + (astuple(surface) if surface is not None else ())


def apparatus_data(frame: ParticleFrame, settings: DerivationSettings):
    """((vertices, indices) of the opaque parts, the same of the translucent ones, merged).

    ``merged`` says that the frame's fused surface is among the translucent triangles, so that one
    sort by depth covers a vessel and what it holds.
    """
    half = LINE_HALF_WIDTH * frame_diagonal(frame.apparatus, frame.positions)
    layers = []
    surface = render_surface(frame, settings)
    if surface is not None and len(frame.positions) and any(not part.opaque for part in frame.apparatus):
        rgb = np.mean(frame.colors[:, :3], axis=0) if frame.colors is not None else frame.color[:3]
        layers.append((surface_mesh(frame, surface), np.array([*rgb, surface.opacity], dtype=np.float32)))
    return pack(frame.apparatus, True, half), pack(frame.apparatus, False, half, layers), bool(layers)


def derive_frame(frame: ParticleFrame, settings: DerivationSettings) -> None:
    """Store every piece of CPU data the renderer will need to show ``frame`` with
    ``settings`` in ``frame.derived`` (the prefetch worker's side)."""
    store_derived(frame, ("bonds",), lambda: bond_vertices(frame))
    store_derived(frame, ("vectors",), lambda: vector_segments(frame))
    if frame.material_grid is not None or frame.material_groups:
        store_derived(frame, material_key(settings), lambda: material_data(frame, settings))
    merged = False
    if frame.apparatus:
        key = apparatus_key(frame, settings)
        store_derived(frame, key, lambda: apparatus_data(frame, settings))
        merged = frame.derived[key][2]
    surface = render_surface(frame, settings)
    if surface is not None and not merged:
        store_derived(frame, surface_key(surface), lambda: surface_mesh(frame, surface))
    density = frame.density
    if density is None:
        return
    display = frame_display(frame, settings.density_display)
    if display.mode not in GPU_DENSITY_MODES:
        threshold = density_threshold(density, display)
        store_derived(frame, density_key(display, threshold),
                      lambda: density_layer_meshes(density, display, threshold))
    overlay = (density.overlays or {}).get(display.overlay_id)
    if overlay:
        threshold = overlay_threshold(overlay, display)
        store_derived(frame, overlay_key(display.overlay_id, threshold),
                      lambda: overlay_meshes(overlay, threshold))
