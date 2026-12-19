"""Recorded density/ensemble playback. No wavefunction, sampling or dynamics is computed here."""
from __future__ import annotations
import json
import mmap
import tempfile
from dataclasses import dataclass
from typing import Any, Sequence
import numpy as np
from .playback import (FrameMeta, FrameSequence, ParticleFrame, Playback, _collect_frames, _read_payload,
                       _streamed, frame_metas)


@dataclass
class ScalarDensity:
    values: np.ndarray
    origin: np.ndarray
    spacing: float
    isovalue: float
    density_unit: str
    source_note: str
    rgba: tuple = (0.28, 0.64, 1.0, 0.30)
    amplitude: Any = None
    statistics: Any = None
    quantity: str = "number_density"
    comparison: Any = None
    atom_labels: Any = None
    overlays: Any = None
    energy_components: Any = None


def _quantum(emits):
    streamed = _streamed(emits)
    for emit in emits:
        if getattr(emit, "tag", "") == "quantum_frame":
            payload = _read_payload(emit, streamed)
            if isinstance(payload, dict):
                yield payload


def probability_views(emits: Sequence[Any]) -> list[tuple[str, str]]:
    views = [("structure", "Molecular structures")]
    seen = set()
    for payload in _quantum(emits):
        for f in payload.get("fields", []):
            if f["id"] in seen:
                continue
            seen.add(f["id"])
            orbital = f.get("orbital")
            label = (f'MO {orbital["index"]} · {orbital["occupation"]:g} e [{f["source"]["kind"]}]'
                     if orbital else f'{f["particle"]}: {f["id"]} [{f["source"]["kind"]}]')
            if f.get("energy_components"): label = "Occupied energy contributions · electron density"
            if f.get("quantity") == "density_difference": label = "Redistribution: joint − isolated fragments"
            views.append(("density:" + f["id"], label + " · explore field"))
            if f.get("samples"):
                views.append(("samples:" + f["id"], label + " probability samples"))
    streamed = _streamed(emits)
    for emit in emits:
        if getattr(emit, "tag", "") != "chemistry_nuclear_ensemble":
            continue
        for ensemble in _read_payload(emit, streamed).get("ensembles", []):
            data = ensemble["data"]
            if not data.get("available"):
                continue
            key = f'nuclear:{ensemble["element"]}:{data["a"]}'
            if key in seen:
                continue
            seen.add(key)
            for component in ("both", "protons", "neutrons"):
                if component == "neutrons" and data["a"] == data["z"]:
                    continue
                views.append((key + ":" + component, f'{ensemble["element"]}-{data["a"]}: one nucleus · {data["z"]} p + {data["a"]-data["z"]} n · {component} (fm)'))
    return views


def _background(structure):
    palette = {"H": [.9, .94, 1, 1], "C": [.32, .39, .48, 1], "N": [.37, .48, 1, 1], "O": [1, .34, .28, 1]}
    atoms = structure.get("atoms", [])
    return (np.asarray([a["position"] for a in atoms], np.float32).reshape(-1, 3),
            np.asarray([palette.get(a["element"], [.65, .8, .6, 1]) for a in atoms], np.float32).reshape(-1, 4),
            np.asarray([.16 if a["element"] == "H" else .25 for a in atoms], np.float32),
            np.asarray([b[:2] for b in structure.get("bonds", [])], np.int32).reshape(-1, 2))


def _nuclear_guides(statistics):
    """Three circles mark the recorded sample's extent; these are not physical shells."""
    if not statistics:
        return None
    centre = np.asarray(statistics["centre_fm"], np.float32)
    radius = max(statistics[s]["max_radius_fm"] for s in ("protons", "neutrons"))
    angles = np.linspace(0, 2*np.pi, 97)
    segments = []
    for x, y in ((0, 1), (1, 2), (0, 2)):
        points = np.tile(centre, (len(angles), 1))
        points[:, x] += radius*np.cos(angles)
        points[:, y] += radius*np.sin(angles)
        segments.extend(np.stack((points[:-1], points[1:]), axis=1).reshape(-1, 3))
    return np.asarray(segments, np.float32)


def _nuclear_frames(data, element, component, tag, streamed):
    """One emit holds all configurations. Index each independently for random seeks."""
    samples = data["configurations"]
    count = len(samples)
    a, z = data["a"], data["z"]
    distribution = data.get("radial_distribution")

    def build(i, sample):
        protons = sample["protons"] if component != "neutrons" else []
        neutrons = sample["neutrons"] if component != "protons" else []
        positions = np.asarray(protons + neutrons, np.float32).reshape(-1, 3)
        colors = np.asarray([[1, .3, .24, 1]] * len(protons) +
                            [[.3, .65, 1, 1]] * len(neutrons), np.float32).reshape(-1, 4)
        statistics = sample.get("statistics")
        detail = {"kind": "nuclear", "element": element, "a": a, "z": z, "statistics": statistics,
                  "radial_distribution": distribution, "configuration": i+1,
                  "configuration_count": count, "component": component}
        return ParticleFrame(time=float(i), positions=positions, colors=colors,
            radii=np.full(len(positions), .48, np.float32), tag=tag, guides=_nuclear_guides(statistics),
            details=detail, phase=f'ONE {element}-{a} nucleus · {z} protons (red) + {a-z} neutrons (blue) · '
                                  f'configuration {i+1}/{count}; no physical time')

    if not streamed or not count:
        return [build(i, sample) for i, sample in enumerate(samples)]

    # A private, anonymous mapping keeps worker and UI reads independent (no shared seek).
    # Capture only the index and shared diagnostics, never the source configuration list.
    offsets = [0]
    metas = []
    with tempfile.TemporaryFile() as spool:
        for i, sample in enumerate(samples):
            points = ((len(sample["protons"]) if component != "neutrons" else 0) +
                      (len(sample["neutrons"]) if component != "protons" else 0))
            metas.append(FrameMeta(float(i), None, 1.0, points, False, tag))
            spool.write(json.dumps(sample, separators=(",", ":")).encode())
            offsets.append(spool.tell())
        spool.flush()
        records = mmap.mmap(spool.fileno(), 0, access=mmap.ACCESS_READ)

    def load(i):
        return build(i, json.loads(records[offsets[i]:offsets[i+1]]))

    return FrameSequence(metas, load)


def build_probability_playback(emits: Sequence[Any], view: str | None = None) -> Playback:
    if view is None:
        view = next(("density:" + f["id"] for payload in _quantum(emits)
                     for f in payload.get("fields", [])), "structure")
    frames = []
    unit = "angstrom"
    note = ""
    clock = "snapshot"
    source_tag = "quantum_frame"
    if view.startswith("nuclear:"):
        _, element, mass, component = view.split(":")
        streamed = _streamed(emits)
        for emit in emits:
            if getattr(emit, "tag", "") != "chemistry_nuclear_ensemble":
                continue
            for ensemble in _read_payload(emit, streamed).get("ensembles", []):
                data = ensemble["data"]
                if ensemble["element"] != element or data["a"] != int(mass) or not data.get("available"):
                    continue
                frames = _nuclear_frames(data, element, component, emit.tag, streamed)
                note = f'ONE {element}-{mass} nucleus · {data["z"]} protons (red) + {data["a"]-data["z"]} neutrons (blue). Glyph radii and extent guides are display choices. ' + data["source"]["scope"]
                unit, clock, source_tag = "fm", "ensemble_index", emit.tag
                break
            if frames:
                break
        metas = frame_metas(frames)
    else:
        def build(payload, _ordinal):
            nonlocal clock, unit, note
            if not isinstance(payload, dict):
                return None
            clock = payload["time_kind"]
            frame_note = ""
            positions, colors, radii, bonds = _background(payload["structure"])
            density = None
            details = {"kind": "electronic", "particle_inventory": payload.get("particle_inventory"),
                       "electronic_structure": payload.get("electronic_structure"), "selected_field": None}
            if view != "structure":
                # Tiny centre markers leave the core density visible; these are
                # screen-context glyphs, not physical nuclear/atomic radii.
                radii = np.full(len(positions), .04, np.float32)
                kind, field_id = view.split(":", 1)
                field = next((f for f in payload["fields"] if f["id"] == field_id), None)
                if field is None:
                    # Explicit missing frame clears the previous surface/cloud.
                    # Skipping it would hold stale probability as if still recorded.
                    return ParticleFrame(time=float(payload["cursor"]), positions=positions, colors=colors,
                        radii=radii, bonds=bonds, tag="quantum_frame", physical_time_s=payload.get("physical_time_s"),
                        phase="Probability field unavailable at this recorded frame")
                unit = field["length_unit"]
                details["selected_field"] = {k: field[k] for k in ("id", "orbital", "sampling_note", "isovalue", "density_unit") if k in field}
                if unit != "angstrom":
                    positions, colors, radii, bonds = _background({}) # nuclear and molecular scales stay separate
                frame_note = field["source"]["kind"] + ": " + field["source"]["method"] + "; owners: " + ", ".join(field["owner_ids"])
                if kind == "density":
                    g = field["grid"]
                    values = np.asarray(g["values"], np.float32).reshape(g["shape"])
                    if np.any(~np.isfinite(values)) or (np.any(values < 0) and field.get("quantity") != "density_difference"):
                        raise ValueError("invalid recorded density field")
                    density = ScalarDensity(values, np.asarray(g["origin"], np.float32), float(g["spacing"]),
                        float(field["isovalue"]), field["density_unit"], frame_note)
                    density.statistics = field.get("statistics")
                    density.energy_components = field.get("energy_components")
                    density.quantity = field.get("quantity", "orbital_probability" if field.get("orbital") else "number_density")
                    density.comparison = field.get("comparison")
                    density.atom_labels = [(a["element"], a["position"], owner) for a, owner in
                        zip(payload["structure"].get("atoms", []), payload["structure"].get("molecule_ids", []))]
                    density.overlays = {}
                    if not field.get("orbital"):
                        for other in payload["fields"]:
                            if not other.get("amplitude") or not other.get("orbital"): continue
                            og = other["grid"]
                            density.overlays[other["id"]] = {
                                "orbital": other["orbital"], "amplitude": np.asarray(other["amplitude"]["values"], np.float32).reshape(og["shape"]),
                                "origin": np.asarray(og["origin"],np.float32), "spacing": float(og["spacing"]), "statistics": other.get("statistics")}
                    if field.get("amplitude"):
                        density.amplitude = np.asarray(field["amplitude"]["values"], np.float32).reshape(g["shape"])
                    if field.get("orbital"):
                        density.rgba = (.72, .46, 1., .48) if field["orbital"]["occupation"] else (1., .68, .25, .48)
                else:
                    points = np.asarray(field["samples"], np.float32).reshape(-1, 3)
                    positions = np.concatenate((positions, points))
                    colors = np.concatenate((colors, np.tile([.3, .68, 1, .25], (len(points), 1)).astype(np.float32)))
                    radii = np.concatenate((radii, np.full(len(points), .025 if unit == "angstrom" else .12, np.float32)))
                    frame_note += "; " + field["sampling_note"]
                note = frame_note
            return ParticleFrame(time=float(payload["cursor"]), positions=positions, colors=colors,
                radii=radii, bonds=bonds, density=density, tag="quantum_frame",
                physical_time_s=payload.get("physical_time_s"), phase=frame_note or "Authored molecular structures", details=details)

        frames, metas = _collect_frames(emits, source_tag, build)
    if not metas:
        return Playback()
    times = np.asarray([m.time for m in metas], np.float64)
    physical = [m.physical_time_s for m in metas if m.physical_time_s is not None]
    return Playback(kind="particles", unit="s" if clock == "physical" else "parameter" if clock == "parameter_scan" else "ensemble sample" if clock == "ensemble_index" else "snapshot",
        t_min=float(times[0]), t_max=float(times[-1]), frames=frames, frame_times=times,
        source_tag=source_tag, length_unit=unit, label=view + " · " + note,
        physical_t_min=min(physical) if physical else None, physical_t_max=max(physical) if physical else None)
