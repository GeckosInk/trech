"""Out-of-core particle playback: frames from streamed emits equal the in-memory ones."""

import json

import numpy as np
import pytest

from trech_studio.engine.outputs import EMITS_FILE, load_run_result
from trech_studio.render.playback import (FrameSequence, build_material_frame_playback,
                                          build_playback, frame_metas)
from trech_studio.render.probability import probability_views


def _line(event_id, payload, tag="material_frame"):
    return json.dumps({"event_id": event_id, "hook": "onEventEnd", "payload": payload,
                       "step_index": -1, "tag": tag}, separators=(",", ":"), sort_keys=True)


def _frame(k, n=50, stream="", unit=None, vectors=False):
    rng = np.random.default_rng(k)
    payload = {"positions_mm": rng.normal(size=(n, 3)).round(4).tolist(),
               "colors_rgba": rng.random((n, 4)).round(3).tolist(),
               "radii": [0.2] * n, "time_s": float(9 - k) if k < 10 else float(k),
               "physical_time_s": 2.0 * k, "time_scale": 2.0, "stream": stream,
               "render_camera": {"yaw_deg": 10 + k, "pitch_deg": 5}}
    if unit:
        payload["length_unit"] = unit
        payload["positions"] = payload.pop("positions_mm")
    if vectors:
        payload["vectors"] = rng.normal(size=(n, 3)).round(3).tolist()
    return payload


def _write(tmp_path):
    lines = [_line(k, _frame(k, n=40 + k, vectors=(k == 7))) for k in range(24)]
    lines.insert(3, _line(99, _frame(99, stream="other")))      # a second stream: skipped
    lines.insert(5, _line(98, _frame(98, unit="angstrom")))     # a unit change: skipped
    lines.insert(8, _line(97, {"positions_mm": [[0, 0, 0]]}))  # no colours: skipped
    lines.insert(9, _line(96, {"xyz": [[0, 0, 1]]}, tag="fluid_frame"))
    (tmp_path / EMITS_FILE).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return tmp_path


def _same(a, b):
    for name in ("time", "physical_time_s", "time_scale", "tag", "phase", "camera", "camera_projection"):
        assert getattr(a, name) == getattr(b, name), name
    for name in ("positions", "colors", "radii", "bonds", "vectors"):
        x, y = getattr(a, name), getattr(b, name)
        assert (x is None) == (y is None), name
        if x is not None:
            assert np.array_equal(x, y), name


def test_streamed_frames_equal_in_memory_frames(tmp_path):
    out = _write(tmp_path)
    eager = build_playback([], load_run_result(out, stream_emits=False).emits)
    streamed = build_playback([], load_run_result(out, stream_emits=True).emits)
    assert isinstance(streamed.frames, FrameSequence) and isinstance(eager.frames, list)
    assert len(streamed.frames) == len(eager.frames) == 24
    assert np.array_equal(streamed.frame_times, eager.frame_times)
    for field in ("unit", "t_min", "t_max", "label", "length_unit", "physical_t_min",
                  "physical_t_max", "time_accelerated", "show_geant4_scene"):
        assert getattr(streamed, field) == getattr(eager, field), field
    assert frame_metas(streamed.frames) == frame_metas(eager.frames)
    for i in range(len(eager.frames)):
        _same(streamed.frames[i], eager.frames[i])
    bs, be = streamed.particle_bounds(), eager.particle_bounds()
    assert np.array_equal(bs[0], be[0]) and np.array_equal(bs[1], be[1])


def test_opening_keeps_metadata_and_the_cache_stays_bounded(tmp_path):
    result = load_run_result(_write(tmp_path), stream_emits=True)
    pb = build_material_frame_playback(list(result.emits))
    frames = pb.frames
    assert frames.loads == 0, "opening must not keep any frame"
    assert result.emits._cache == {} or len(result.emits._cache) == 0, "frames bypass the emit cache"
    assert frames.meta[-1].point_count == pb.frames[-1].positions.shape[0]
    assert sum(meta.has_vectors for meta in frames.meta) == 1
    first = frames[0]
    assert frames[0] is first and frames.loads == 2, "a cached frame is the same object"
    frames.cache_size = 3
    for i in range(len(frames)):
        frames[i]
    assert len(frames._cache) <= 3
    rebuilt = frames[0]
    assert rebuilt is not first
    _same(rebuilt, first)
    assert frames[-1] is frames[len(frames) - 1] and frames[2:4][0].time == frames.meta[2].time
    with pytest.raises(IndexError):
        frames[len(frames)]


def test_small_runs_stay_in_memory(tmp_path):
    result = load_run_result(_write(tmp_path), stream_emits=False)
    assert isinstance(build_playback([], result.emits).frames, list)


@pytest.mark.parametrize("view", [None, "structure", "samples:joint"])
def test_streamed_probability_holds_recorded_frames_and_evicts_grids(tmp_path, view):
    lines = []
    for k in reversed(range(12)):
        field = {"id": "joint", "particle": "electron", "owner_ids": ["one"],
                 "source": {"kind": "reference", "method": f"grid {k}"},
                 "length_unit": "angstrom", "density_unit": "electrons/angstrom^3",
                 "grid": {"shape": [2, 2, 2], "origin": [0, 0, 0], "spacing": 1,
                          "values": [0, 1, 0, 1, 0, 1, 0, k]},
                 "amplitude": {"values": [-1, 1] * 4}, "isovalue": 0.5,
                 "samples": [[k, 0, 0]], "sampling_note": "recorded positions"}
        payload = {"time_kind": "physical", "cursor": k, "physical_time_s": k,
                   "structure": {"atoms": [{"element": "H", "position": [0, 0, 0]}],
                                 "molecule_ids": ["one"]},
                   "fields": [] if k == 4 else [field]}
        lines.append(_line(k, payload, tag="quantum_frame"))
    (tmp_path / EMITS_FILE).write_text("\n".join(lines) + "\n", encoding="utf-8")
    streamed = load_run_result(tmp_path, stream_emits=True).emits
    eager = load_run_result(tmp_path, stream_emits=False).emits
    assert probability_views(streamed) == probability_views(eager)
    lazy_pb = build_playback([], streamed, quantum_view=view)
    eager_pb = build_playback([], eager, quantum_view=view)
    assert isinstance(lazy_pb.frames, FrameSequence)
    assert lazy_pb.frames.loads == 0
    assert frame_metas(lazy_pb.frames) == frame_metas(eager_pb.frames)
    assert (lazy_pb.t_min, lazy_pb.t_max, lazy_pb.label) == (0, 11, eager_pb.label)
    first = lazy_pb.frames[0]
    for index, frame in enumerate(eager_pb.frames):
        actual = lazy_pb.frames[index]
        _same(actual, frame)
        assert actual.details == frame.details
        if frame.density is not None:
            np.testing.assert_array_equal(actual.density.values, frame.density.values)
            np.testing.assert_array_equal(actual.density.amplitude, frame.density.amplitude)
    assert lazy_pb.frames[0] is not first
    assert len(lazy_pb.frames._cache) == 8
    assert len(streamed._cache) == 0
    if view != "structure":
        missing = lazy_pb.frames[lazy_pb.frame_index_at(4)]
        assert missing.density is None and "unavailable" in missing.phase


def test_prefetch_builds_the_next_frames_in_the_background(tmp_path):
    result = load_run_result(_write(tmp_path), stream_emits=True)
    eager = build_material_frame_playback(list(load_run_result(tmp_path, stream_emits=False).emits))
    frames = build_material_frame_playback(list(result.emits)).frames
    frames.prefetch_ahead = 2
    assert frames[0] is not None and frames.loads == 1
    assert frames.prefetch(0) == [1, 2]
    assert frames.prefetch(0) == [], "frames in flight or cached are not scheduled twice"
    frames.wait_prefetch(timeout=10)
    assert frames.prefetched == 2 and frames.loads == 3
    for i in (1, 2):
        _same(frames[i], eager.frames[i])
    assert frames.prefetch_hits == 2 and frames.loads == 3, "prefetched frames serve the scrub"
    # A backward scrub prefetches the frames before the one shown.
    last = len(frames) - 1
    frames[last]
    assert frames.prefetch(last, -1) == [last - 1, last - 2]
    frames.wait_prefetch(timeout=10)
    _same(frames[last - 2], eager.frames[last - 2])
    assert frames.prefetch(last) == [] and frames.prefetch(0, -1) == [], "nothing past the ends"


def test_prefetch_never_evicts_the_frame_shown(tmp_path):
    frames = build_material_frame_playback(
        list(load_run_result(_write(tmp_path), stream_emits=True).emits)).frames
    frames.cache_size = 3
    frames.prefetch_ahead = 10
    shown = frames[5]
    assert frames.prefetch(5) == [6, 7], "bounded by cache_size - 1"
    frames.wait_prefetch(timeout=10)
    assert frames[5] is shown
    frames.prefetch_ahead = 0
    assert frames.prefetch(5) == []


def test_a_request_waits_for_its_prefetch_instead_of_building_twice():
    import threading

    gate = threading.Event()
    built = []

    def load(i):
        if i == 1:
            gate.wait(10)
        built.append(i)
        return _particle(i)

    frames = FrameSequence([_meta(i) for i in range(4)], load, prefetch_ahead=1)
    frames[0]
    assert frames.prefetch(0) == [1]
    threading.Timer(0.05, gate.set).start()
    frame = frames[1]
    assert built.count(1) == 1 and frames.prefetch_waits == 1 and frame.time == 1.0
    assert frames[1] is frame


def test_a_failed_or_cancelled_prefetch_falls_back_to_a_synchronous_build():
    attempts = {}

    def load(i):
        attempts[i] = attempts.get(i, 0) + 1
        if i == 2 and attempts[i] == 1:
            raise OSError("transient read failure")
        return _particle(i)

    frames = FrameSequence([_meta(i) for i in range(5)], load, prefetch_ahead=2)
    frames.prefetch(0)
    frames.wait_prefetch(timeout=10)
    assert frames.prefetched == 1 and attempts[2] == 1
    assert frames[2].time == 2.0 and attempts[2] == 2
    frames.cancel_prefetch()  # nothing pending: harmless
    assert frames[4].time == 4.0


def _particle(i):
    from trech_studio.render.playback import ParticleFrame
    return ParticleFrame(time=float(i), positions=np.zeros((2, 3), np.float32),
                         colors=np.ones((2, 4), np.float32))


def _meta(i):
    from trech_studio.render.playback import FrameMeta
    return FrameMeta.of(_particle(i))


def test_renderer_prefetches_in_the_scrub_direction():
    from trech_studio.render.renderer import SceneRenderer

    calls = []

    class _Frames(list):
        def prefetch(self, i, step=1, derive=None):
            calls.append((i, step))
            assert callable(derive), "the renderer hands its frame derivation to the worker"
            return []

    class _Playback:
        kind = "particles"
        frames = _Frames([_particle(i) for i in range(6)])

    renderer = SceneRenderer.__new__(SceneRenderer)  # no GPU device
    renderer._playback = _Playback()
    renderer._particle_frame_idx = -1
    renderer._particle_vbo = None
    renderer._particle_surface = None
    renderer._grouped_material = None
    # Without a device the frame setup stops after the fetch; prefetch has been asked by then.
    with pytest.raises(AttributeError):
        renderer._set_particle_frame(3)
    with pytest.raises(AttributeError):
        renderer._set_particle_frame(1)
    assert calls == [(3, 1), (1, -1)]


def test_eviction_keeps_prefetched_frames_nobody_has_asked_for_yet():
    # A prefetched frame is stored before the frames shown after it; plain LRU evicted it
    # first, so a window as deep as the cache rebuilt every frame (2026-12-14).
    built = []

    def load(i):
        built.append(i)
        return _particle(i)

    frames = FrameSequence([_meta(i) for i in range(12)], load, cache_size=4, prefetch_ahead=3)
    for k in range(10):
        frames[k]
        frames.prefetch(k)
        frames.wait_prefetch(timeout=10)
    assert sorted(built) == list(range(12)), "every frame built exactly once"
    assert frames.prefetch_hits == 9 and len(frames._cache) == 4


def test_small_playback_files_stream_by_default_and_respect_overrides(tmp_path, monkeypatch):
    monkeypatch.delenv("TRECH_STUDIO_STREAM_EMITS_BYTES", raising=False)
    result = load_run_result(_write(tmp_path))
    assert result.emits_streamed and result.emits.payload_reads == 0
    assert isinstance(build_playback(emits=result.emits).frames, FrameSequence)
    # A panel scanning all payloads must not keep an extra copy of every recorded frame.
    assert all(emit.payload for emit in result.emits)
    assert not result.emits._cache
    monkeypatch.setenv("TRECH_STUDIO_STREAM_EMITS_BYTES", "100000000")
    assert not load_run_result(tmp_path).emits_streamed
    assert load_run_result(tmp_path, stream_emits=True).emits_streamed
    monkeypatch.setenv("TRECH_STUDIO_STREAM_EMITS_BYTES", "invalid")
    assert load_run_result(tmp_path).emits_streamed
    (tmp_path / EMITS_FILE).write_text(_line(0, {"summary": True}, "other"))
    assert not load_run_result(tmp_path).emits_streamed


@pytest.mark.parametrize("component", ["both", "protons", "neutrons"])
def test_nuclear_configuration_index_survives_eviction(tmp_path, component, monkeypatch):
    monkeypatch.delenv("TRECH_STUDIO_STREAM_EMITS_BYTES", raising=False)
    stats = {"centre_fm": [0, 0, 0], "protons": {"max_radius_fm": 1},
             "neutrons": {"max_radius_fm": 2}}
    samples = [{"protons": [[i, 1, 0]], "neutrons": [[0, -i, 0]], "statistics": stats}
               for i in range(19)]
    data = {"a": 2, "z": 1, "available": True, "source": {"scope": "initial states"},
            "radial_distribution": {"bins": [1, 2]}, "configurations": samples}
    payload = {"ensembles": [{"element": "H", "data": data}]}
    (tmp_path / EMITS_FILE).write_text(_line(0, payload, "chemistry_nuclear_ensemble"))
    view = f"nuclear:H:2:{component}"
    emits = load_run_result(tmp_path).emits
    lazy = build_playback(emits=emits, quantum_view=view)
    eager = build_playback(emits=load_run_result(tmp_path, stream_emits=False).emits, quantum_view=view)
    assert lazy.unit == "ensemble sample" and lazy.length_unit == "fm" and lazy.physical_t_max is None
    assert isinstance(lazy.frames, FrameSequence) and lazy.frames.loads == 0
    assert frame_metas(lazy.frames) == frame_metas(eager.frames)
    reads = emits.payload_reads
    first = lazy.frames[0]
    for i in reversed(range(1, len(samples))):
        actual, expected = lazy.frames[i], eager.frames[i]
        _same(actual, expected)
        assert np.array_equal(actual.guides, expected.guides) and actual.details == expected.details
    assert lazy.frames[0] is not first and len(lazy.frames._cache) == 8
    _same(lazy.frames[0], first)
    assert not emits._cache and emits.payload_reads == reads


def test_file_backed_trajectory_chunks_preserve_ties_and_budget(tmp_path, monkeypatch):
    from trech_studio.engine.outputs import VIZ_TRAJECTORIES_FILE
    from trech_studio.render import playback

    monkeypatch.setattr(playback, "_SEGMENT_CHUNK", 2)
    records = [{"points": []}]
    for i in range(6):
        records.append({"particle": "opticalphoton" if i else "gamma", "track_id": i,
                        "points": [{"x_mm": i, "material": "G4_AIR", "energy_ev": 2.2},
                                   {"x_mm": i, "y_mm": 1, "time_ns": 2 if i % 2 else 1,
                                    "energy_ev": 2.2, "interaction": "scatter"}]})
    (tmp_path / VIZ_TRAJECTORIES_FILE).write_text("\n".join(map(json.dumps, records)))
    result = load_run_result(tmp_path)
    assert [t.track_id for t in result.iter_trajectories(2)] == [0, 1]
    assert list(result.iter_trajectories(0)) == []
    pb = build_playback(result.iter_trajectories(5), max_segments=4)
    assert pb.segment_budget_reached and pb.segment_count == 4
    assert (pb.source_track_count, pb.optical_track_count) == (5, 4)
    assert pb.medium_interaction_counts == {"G4_AIR:scatter": 4}
    assert pb.count_at(1) == 2 and pb.count_at(2) == 4 and pb.mean_step_length_mm == 1
    assert isinstance(pb.segment_vertices, np.memmap) and pb.segment_vertices.flags.c_contiguous
    assert isinstance(pb.segment_t_end, np.memmap) and pb.segment_t_end.dtype == np.float64
    assert pb.segment_vertices[::2, 0].tolist() == [0, 2, 1, 3]
    assert pb.segment_vertices[0, 6] == np.float32(pb.ribbon_width_scale * .58 * 1.18)
    assert pb.segment_vertices[0, 7] == np.float32(pb.ribbon_opacity * .72 * 1.12)
    full = build_playback(result.iter_trajectories(5), max_segments=5)
    assert not full.segment_budget_reached and full.segment_count == 5
    assert full.segment_vertices[::2, 0].tolist() == [0, 2, 4, 1, 3]


def test_mapped_trajectory_upload_and_reverse_scrub():
    from trech_studio.capture import _offscreen_renderer, _frame_rgb
    from trech_studio.engine.outputs import Trajectory
    from trech_studio.scene.model import SceneModel

    canvas, renderer, reason = _offscreen_renderer(240, 160, "dark")
    if renderer is None:
        pytest.skip(reason)
    tracks = (Trajectory(i, 1, "gamma", False, points=[(-5, i, 0), (5, i, 0)],
                         times_ns=[0, 1]) for i in range(-4, 5))
    pb = build_playback(tracks)
    renderer.set_scene(SceneModel(world_size_mm=20))
    renderer.set_playback(pb)
    renderer.camera.fit_bounds(np.array([-6, -6, -6]), np.array([6, 6, 6]))
    images = []
    for t in (1, 0, 1):
        renderer.set_playback_time(t)
        images.append(_frame_rgb(canvas, 240, 160))
    assert all(image is not None for image in images)
    assert not np.array_equal(images[0], images[1])
    assert np.array_equal(images[0], images[2])
