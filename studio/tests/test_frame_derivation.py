"""Renderer CPU data built by the prefetch worker equals what the UI thread would build."""

import threading
from types import SimpleNamespace

import numpy as np
import pytest

from trech_studio.render import derivation_pool
from trech_studio.render import frame_derivation as derivation
from trech_studio.render.density import DensityDisplay
from trech_studio.render.playback import (FrameMeta, FrameSequence, bond_vertices,
                                          build_material_frame_playback, take_derived,
                                          vector_segments)
from trech_studio.render.probability import ScalarDensity


def _payload(k, n=30):
    rng = np.random.default_rng(k)
    payload = {"positions_mm": rng.normal(scale=2.0, size=(n, 3)).round(3).tolist(),
               "colors_rgba": rng.random((n, 4)).round(3).tolist(),
               "radii": [0.3] * n, "bonds": [[0, 1], [1, 2], [2, 3]],
               "time_s": float(k),
               "render_surface": {"mode": "metaball", "grid_spacing_mm": 0.6, "sigma_mm": 0.8,
                                  "iso_level": 0.52}}
    if k % 4 == 0:  # camera framing reads every frame with vectors
        payload["vectors"] = rng.normal(size=(n, 3)).round(3).tolist()
    return payload


def _emits(count=12):
    return [SimpleNamespace(tag="material_frame", payload=_payload(k)) for k in range(count)]


def _load(emits):
    return lambda i: build_material_frame_playback([emits[i]]).frames[0]


def _sequence(emits, **kwargs):
    frames = build_material_frame_playback(emits).frames
    return FrameSequence([FrameMeta.of(f) for f in frames], _load(emits), **kwargs)


SETTINGS = derivation.DerivationSettings(detail=1.5, memory_mib=16, merge_scale=1.0)


def _same_mesh(a, b):
    assert a.index_count == b.index_count
    np.testing.assert_array_equal(a.vertices, b.vertices)
    np.testing.assert_array_equal(a.indices, b.indices)


def test_derived_frame_data_equals_a_synchronous_build():
    frame = _load(_emits())(4)
    fresh = _load(_emits())(4)
    derivation.derive_frame(frame, SETTINGS)
    surface = derivation.render_surface(fresh, SETTINGS)
    assert surface is not None and surface.grid_spacing_mm >= 0.4, "detail 1.5, then the memory bound"
    assert set(frame.derived) == {("bonds",), ("vectors",), derivation.surface_key(surface)}
    np.testing.assert_array_equal(frame.derived[("bonds",)], bond_vertices(fresh))
    np.testing.assert_array_equal(frame.derived[("vectors",)], vector_segments(fresh))
    assert len(frame.derived[("vectors",)]) == 6 * 30, "one shaft and two head strokes per arrow"
    mesh = frame.derived[derivation.surface_key(surface)]
    assert mesh.index_count > 0
    _same_mesh(mesh, derivation.surface_mesh(fresh, surface))
    np.testing.assert_array_equal(frame.positions, fresh.positions)  # read, never changed


def test_other_settings_name_other_surface_data():
    frame = _load(_emits())(0)
    derivation.derive_frame(frame, SETTINGS)
    coarse = derivation.DerivationSettings(detail=0.5, memory_mib=16, merge_scale=1.25)
    surface = derivation.render_surface(frame, coarse)
    assert surface.neck_mode == "none" and surface.sigma_mm == pytest.approx(1.0)
    assert derivation.surface_key(surface) not in frame.derived, "a renderer on other settings rebuilds"


def _density(quantity="number_density"):
    x, y, z = np.meshgrid(*(np.linspace(-1, 1, 9),) * 3, indexing="ij")
    values = np.exp(-(x * x + y * y + z * z) * 3).astype(np.float32)
    density = ScalarDensity(values, np.zeros(3, np.float32), 0.25, 0.3, "e/A^3", "recorded")
    density.quantity = quantity
    density.statistics = {"mass_levels": [{"threshold": 0.2}] * 100}
    density.amplitude = np.sqrt(values)
    density.overlays = {"mo1": {"amplitude": values - 0.4, "origin": np.zeros(3, np.float32),
                                "spacing": 0.25, "statistics": None}}
    return density


@pytest.mark.parametrize("mode", ["surface", "contours", "phase"])
def test_density_isosurfaces_derive_for_the_display_in_force(mode):
    frame = _load(_emits())(1)
    frame.density = _density()
    display = DensityDisplay(mode=mode, mass_percent=50, overlay_id="mo1")
    derivation.derive_frame(frame, derivation.DerivationSettings(density_display=display))
    threshold = derivation.density_threshold(frame.density, display)
    assert threshold == 0.2
    stored = frame.derived[derivation.density_key(display, threshold)]
    direct = derivation.density_layer_meshes(frame.density, display, threshold)
    assert len(stored) == len(direct) > 0
    for (a, color_a), (b, color_b) in zip(stored, direct):
        assert color_a == color_b
        _same_mesh(a, b)
    overlay = frame.derived[derivation.overlay_key("mo1", 0.02)]
    assert [c for _, c in overlay] == [c for _, c in derivation.overlay_meshes(frame.density.overlays["mo1"], 0.02)]


def test_gpu_drawn_density_displays_extract_nothing_on_the_cpu():
    frame = _load(_emits())(1)
    frame.density = _density()
    for mode in derivation.GPU_DENSITY_MODES:
        display = DensityDisplay(mode=mode)
        derivation.derive_frame(frame, derivation.DerivationSettings(density_display=display))
        assert not any(key[0] == "density" for key in frame.derived)


def test_a_frame_s_recorded_display_wins_over_the_renderer_s():
    frame = _load(_emits())(1)
    frame.density = _density()
    frame.display = DensityDisplay(mode="surface", mass_percent=10)
    derivation.derive_frame(frame, derivation.DerivationSettings(
        density_display=DensityDisplay(mode="volume")))
    assert derivation.density_key(frame.display, 0.2) in frame.derived


def test_take_derived_hands_over_once_then_builds():
    frame = _load(_emits())(0)
    derivation.derive_frame(frame, SETTINGS)
    stored = frame.derived[("bonds",)]
    value, prefetched = take_derived(frame, ("bonds",), lambda: pytest.fail("must not rebuild"))
    assert prefetched and value is stored and ("bonds",) not in frame.derived
    value, prefetched = take_derived(frame, ("bonds",), lambda: bond_vertices(frame))
    assert not prefetched
    np.testing.assert_array_equal(value, stored)


def test_prefetch_derives_on_the_worker_before_the_frame_is_served():
    frames = _sequence(_emits(), prefetch_ahead=2)
    threads = []

    def derive(frame):
        threads.append(threading.current_thread().name)
        derivation.derive_frame(frame, SETTINGS)

    frames[0]
    assert frames.prefetch(0, derive=derive) == [1, 2]
    frames.wait_prefetch(timeout=30)
    assert len(threads) == 2 and all(name.startswith("trech-frame-prefetch") for name in threads)
    surface = derivation.render_surface(frames[1], SETTINGS)
    assert derivation.surface_key(surface) in frames[1].derived
    assert ("bonds",) in frames[2].derived and frames.prefetch_hits == 2
    assert not frames[0].derived, "the frame built on request is left to the renderer"


def test_a_failed_derivation_still_serves_the_frame():
    frames = _sequence(_emits(), prefetch_ahead=1)

    def derive(frame):
        frame.derived[("bonds",)] = bond_vertices(frame)
        raise MemoryError("surface grid too large")

    frames[0]
    frames.prefetch(0, derive=derive)
    frames.wait_prefetch(timeout=30)
    assert frames.derive_failures == 1 and frames.prefetched == 1
    assert list(frames[1].derived) == [("bonds",)], "what was derived stays usable"


def _same_entries(frame, settings=SETTINGS):
    """``frame.derived`` holds exactly what a synchronous build of a fresh copy gives."""
    fresh = _load(_emits())(int(frame.time))
    derivation.derive_frame(fresh, settings)
    assert set(frame.derived) == set(fresh.derived)
    for key, value in fresh.derived.items():
        if hasattr(value, "index_count"):
            _same_mesh(frame.derived[key], value)
        elif isinstance(value, np.ndarray):
            np.testing.assert_array_equal(frame.derived[key], value)


@pytest.fixture
def two_processes(monkeypatch):
    monkeypatch.setenv("TRECH_STUDIO_DERIVE_PROCESSES", "2")
    yield
    derivation_pool.shutdown_pool()


def test_streamed_prefetch_derives_in_worker_processes(two_processes, monkeypatch):
    def not_here(frame, settings):
        raise AssertionError("derived in the UI process")

    monkeypatch.setattr(derivation_pool, "derive_frame", not_here)  # the workers import their own
    frames = _sequence(_emits(), prefetch_ahead=3)
    frames[0]
    assert frames.prefetch(0, derive=derivation_pool.Deriver(SETTINGS)) == [1, 2, 3]
    frames.wait_prefetch(timeout=60)
    assert frames.derive_failures == 0 and frames.prefetched == 3
    for i in (1, 2, 3):
        _same_entries(frames[i])
    assert frames.prefetch_hits == 3 and frames.loads == 4


def test_a_failed_worker_derivation_still_serves_the_frame(two_processes):
    frames = _sequence(_emits(), prefetch_ahead=1)
    frames[0]
    frames.prefetch(0, derive=derivation_pool.Deriver(None))  # settings the worker cannot use
    frames.wait_prefetch(timeout=60)
    assert frames.derive_failures == 1 and frames.prefetched == 1
    assert not frames[1].derived, "the renderer builds it, as without prefetch"


def test_no_processes_derives_on_the_prefetch_thread(monkeypatch):
    monkeypatch.setenv("TRECH_STUDIO_DERIVE_PROCESSES", "0")
    assert derivation_pool.Deriver(SETTINGS).submit(_load(_emits())(1)) is None
    frames = _sequence(_emits(), prefetch_ahead=1)
    frames[0]
    frames.prefetch(0, derive=derivation_pool.Deriver(SETTINGS))
    frames.wait_prefetch(timeout=30)
    _same_entries(frames[1])


def test_prefetch_depth_defaults_to_one_more_than_the_processes(monkeypatch):
    from trech_studio.render import playback
    monkeypatch.delenv("TRECH_STUDIO_PREFETCH_FRAMES", raising=False)
    monkeypatch.setenv("TRECH_STUDIO_DERIVE_PROCESSES", "4")
    assert playback.prefetch_frames_default() == 5 == derivation_pool.derive_ahead_default()
    monkeypatch.setenv("TRECH_STUDIO_DERIVE_PROCESSES", "0")
    assert playback.prefetch_frames_default() == playback.PREFETCH_FRAMES
    monkeypatch.setenv("TRECH_STUDIO_PREFETCH_FRAMES", "1")
    assert derivation_pool.derive_ahead_default() == 1
    monkeypatch.delenv("TRECH_STUDIO_DERIVE_PROCESSES")
    assert 1 <= playback.derive_processes_default() <= 4


@pytest.mark.parametrize("processes", ["2", "0"])
def test_in_memory_frames_derive_ahead_and_release_what_they_held(processes, monkeypatch):
    monkeypatch.setenv("TRECH_STUDIO_DERIVE_PROCESSES", processes)
    frames = build_material_frame_playback(_emits()).frames
    ahead = derivation_pool.DeriveAhead(frames, ahead=3)
    deriver = derivation_pool.Deriver(SETTINGS)
    try:
        assert ahead.claim(0) is False, "nothing was scheduled for the first frame"
        assert ahead.schedule(0, 1, deriver) == [1, 2, 3]
        assert ahead.schedule(0, 1, deriver) == [], "in flight already"
        ahead.wait(timeout=60)
        assert not frames[1].derived, "nothing touches a frame before it is claimed"
        assert ahead.claim(1) is True and ahead.merged == 1
        _same_entries(frames[1])
        frames[1].derived[("left", "over")] = object()  # what the renderer did not take
        assert ahead.schedule(1, 1, deriver) == [4]
        assert ahead.claim(2) is True
        assert not frames[1].derived, "the frame no longer shown holds nothing"
        _same_entries(frames[2])
        # A backward scrub drops the forward window and derives behind the cursor.
        assert ahead.schedule(2, -1, deriver) == [1, 0]
        ahead.wait(timeout=60)
        assert set(ahead._pending) == {1, 0}
        assert ahead.claim(1) is True and ahead.failures == 0
        ahead.cancel()
        assert not ahead._pending
    finally:
        derivation_pool.shutdown_pool()


# Resource measurements, not representation: they depend on what each path cached and on every
# GPU object alive in the process, so two paths that draw the same frame may differ in them.
_RESOURCE_KEYS = {"gpu_resource_bytes", "gpu_buffer_bytes", "gpu_texture_bytes", "gpu_buffers",
                  "gpu_textures", "gpu_cached_frame_entries", "gpu_cache_evictions_measured"}


def _representation(info: dict) -> dict:
    return {k: v for k, v in info.items() if k not in _RESOURCE_KEYS}


def test_the_renderer_derives_in_memory_frames_ahead_and_draws_the_same_frame(two_processes, monkeypatch):
    from trech_studio.capture import _frame_rgb, _offscreen_renderer
    from trech_studio.render.adaptive import RenderBudget
    from trech_studio.scene.model import SceneModel

    canvas, renderer, reason = _offscreen_renderer(160, 120, "dark")
    if renderer is None:
        pytest.skip(reason)
    renderer.set_scene(SceneModel())
    budget = RenderBudget(adaptive=False, detail=1.5, memory_mib=16)

    def show(playback, *times):
        renderer.set_playback(playback)
        renderer.set_render_budget(budget)
        for t in times:
            renderer.set_playback_time(t)
        return _frame_rgb(canvas, 160, 120), renderer.precision_info()

    monkeypatch.setenv("TRECH_STUDIO_PREFETCH_FRAMES", "0")
    eager = build_material_frame_playback(_emits())
    expected = show(eager, 2.0)
    assert renderer._derive_ahead.ahead == 0
    monkeypatch.setenv("TRECH_STUDIO_PREFETCH_FRAMES", "2")
    playback = build_material_frame_playback(_emits())
    renderer.set_playback(playback)
    renderer.set_render_budget(budget)
    renderer.set_playback_time(0.0)
    renderer.set_playback_time(1.0)  # a forward scrub: frames 2 and 3 derive in the workers
    ahead = renderer._derive_ahead
    ahead.wait(timeout=60)
    stats = renderer.__dict__.setdefault("_derived_stats", {"prefetched": 0, "built": 0})
    before = dict(stats)
    renderer.set_playback_time(2.0)
    assert ahead.merged >= 1 and ahead.failures == 0  # the cursor opened at the end, then 0
    assert stats["prefetched"] - before["prefetched"] == 3, "bonds, vectors and the surface"
    assert stats["built"] == before["built"], "nothing rebuilt on the UI thread"
    assert not playback.frames[1].derived, "the frame shown before holds nothing"
    image, info = _frame_rgb(canvas, 160, 120), renderer.precision_info()
    assert _representation(info) == _representation(expected[1])
    assert image is not None and expected[0] is not None
    np.testing.assert_array_equal(image, expected[0])
    renderer.set_playback(None)
    assert not ahead._pending, "a replaced playback's queue is dropped"


def test_the_renderer_takes_prefetched_meshes_and_draws_the_same_frame():
    from trech_studio.capture import _frame_rgb, _offscreen_renderer
    from trech_studio.render.adaptive import RenderBudget
    from trech_studio.scene.model import SceneModel

    canvas, renderer, reason = _offscreen_renderer(160, 120, "dark")
    if renderer is None:
        pytest.skip(reason)
    emits = _emits()
    eager = build_material_frame_playback(emits)
    streamed = build_material_frame_playback(emits)
    streamed.frames = _sequence(emits, prefetch_ahead=2)
    renderer.set_scene(SceneModel())
    budget = RenderBudget(adaptive=False, detail=1.5, memory_mib=16)

    def show(playback, t):
        renderer.set_playback(playback)
        renderer.set_render_budget(budget)
        renderer.set_playback_time(t)
        return _frame_rgb(canvas, 160, 120), renderer.precision_info()

    expected = show(eager, 2.0)
    stats = renderer.__dict__.setdefault("_derived_stats", {"prefetched": 0, "built": 0})
    renderer.set_playback(streamed)
    renderer.set_render_budget(budget)
    renderer.set_playback_time(0.0)
    renderer.set_playback_time(1.0)  # a forward scrub: frames 2 and 3 are prefetched
    streamed.frames.wait_prefetch(timeout=30)
    assert streamed.frames.derive_failures == 0
    assert 2 in streamed.frames._cache and streamed.frames._cache[2].derived
    before = dict(stats)
    renderer.set_playback_time(2.0)
    assert stats["prefetched"] - before["prefetched"] == 3, "bonds, vectors and the surface"
    assert stats["built"] == before["built"], "nothing rebuilt on the UI thread"
    assert not streamed.frames[2].derived, "taken once, so the cached frame holds no copy"
    image, info = _frame_rgb(canvas, 160, 120), renderer.precision_info()
    assert _representation(info) == _representation(expected[1])
    assert image is not None and expected[0] is not None
    np.testing.assert_array_equal(image, expected[0])


def test_held_bytes_counts_each_array_once():
    a = np.zeros(100, dtype=np.float32)
    view = a[10:20]
    assert derivation_pool.held_bytes(a) == 400
    assert derivation_pool.held_bytes({"a": a, "again": [a, view], "text": "x", "n": 3}) == 400
    assert derivation_pool.held_bytes((np.ones(3), SimpleNamespace(v=np.ones(5)))) == 64
    frame = _load(_emits())(4)
    derivation.derive_frame(frame, SETTINGS)
    entries = frame.derived
    mesh = next(v for v in entries.values() if hasattr(v, "index_count"))
    expected = (entries[("bonds",)].nbytes + entries[("vectors",)].nbytes
                + mesh.vertices.nbytes + mesh.indices.nbytes)
    assert derivation_pool.held_bytes(entries) == expected
    inputs = derivation_pool.frame_input_bytes(frame)
    assert inputs >= frame.positions.nbytes + frame.colors.nbytes
    assert inputs == derivation_pool.frame_input_bytes(_load(_emits())(4)), "derived data are not input"


def test_budget_setting(monkeypatch):
    monkeypatch.delenv("TRECH_STUDIO_DERIVE_BUDGET_MB", raising=False)
    assert derivation_pool.derive_budget_bytes_default() == 256 * 1024 * 1024
    monkeypatch.setenv("TRECH_STUDIO_DERIVE_BUDGET_MB", "1.5")
    assert derivation_pool.derive_budget_bytes_default() == int(1.5 * 1024 * 1024)
    monkeypatch.setenv("TRECH_STUDIO_DERIVE_BUDGET_MB", "lots")
    assert derivation_pool.derive_budget_bytes_default() == 256 * 1024 * 1024
    assert derivation_pool.Deriver(SETTINGS).budget is derivation_pool.derivation_budget()


def _frame_cost(i=4):
    """(input bytes, derived bytes) of test frame ``i``."""
    frame = _load(_emits())(i)
    inputs = derivation_pool.frame_input_bytes(frame)
    derivation.derive_frame(frame, SETTINGS)
    return inputs, derivation_pool.held_bytes(frame.derived)


def test_budget_admits_the_first_and_refuses_what_does_not_fit():
    inputs, derived = _frame_cost()
    frame = _load(_emits())(1)
    budget = derivation_pool.DerivationBudget(limit_bytes=1)  # smaller than any frame
    first = budget.reserve(frame)
    assert first is not None, "one frame in flight is always admitted"
    assert budget.reserve(frame) is None and budget.refused == 1
    first.settle({"mesh": np.zeros(derived // 8)})
    assert budget.in_flight == 0 and budget.in_flight_bytes == 0
    assert budget.derived_estimate() == derived // 8 * 8, "the estimate learns the derived size"
    first.settle({}), first.release()  # closing twice changes nothing
    assert budget.in_flight_bytes == 0 and budget.derived_estimate() == derived // 8 * 8
    unlimited = derivation_pool.DerivationBudget(limit_bytes=0)
    held = [unlimited.reserve(frame) for _ in range(20)]
    assert all(held) and unlimited.refused == 0
    for reservation in held:
        reservation.release()
    assert unlimited.in_flight_bytes == 0


@pytest.mark.parametrize("processes", ["2", "0"])
def test_in_memory_derive_ahead_stays_within_its_budget(processes, monkeypatch):
    monkeypatch.setenv("TRECH_STUDIO_DERIVE_PROCESSES", processes)
    costs = {i: _frame_cost(i) for i in range(1, 11)}
    derived = max(costs[i][1] for i in range(1, 6))  # the estimate after frames 1-5
    inputs = max(costs[i][0] for i in range(6, 11))
    budget = derivation_pool.DerivationBudget(limit_bytes=int(2.5 * (inputs + derived)))
    frames = build_material_frame_playback(_emits()).frames
    ahead = derivation_pool.DeriveAhead(frames, ahead=5)
    deriver = derivation_pool.Deriver(SETTINGS, budget=budget)
    try:
        ahead.claim(0)
        # Nothing measured yet: each reservation is its inputs only, so the window fills.
        assert ahead.schedule(0, 1, deriver) == [1, 2, 3, 4, 5]
        ahead.wait(timeout=60)
        for i in (1, 2, 3, 4, 5):
            assert ahead.claim(i) is True
            _same_entries(frames[i])
        assert budget.in_flight == 0 and budget.derived_estimate() == derived
        # Measured: two frames fit (2.5 frames of budget), so the window stops at the third.
        assert ahead.schedule(5, 1, deriver) == [6, 7] and ahead.budget_stops == 1
        assert budget.in_flight_bytes == costs[6][0] + costs[7][0] + 2 * derived <= budget.limit_bytes
        ahead.wait(timeout=60)
        assert ahead.claim(6) is True
        assert ahead.schedule(6, 1, deriver) == [8], "a claimed frame frees its share"
        ahead.wait(timeout=60)
        assert ahead.claim(7) is True and ahead.claim(8) is True
        assert ahead.claim(9) is False, "a frame the budget held back is built when shown"
        assert not frames[9].derived
        ahead.schedule(9, 1, deriver)
        ahead.cancel()
        assert budget.in_flight == 0 and budget.in_flight_bytes == 0
        assert budget.peak_bytes <= max(budget.limit_bytes, inputs * 5)
    finally:
        derivation_pool.shutdown_pool()


@pytest.mark.parametrize("processes", ["2", "0"])
def test_streamed_prefetch_defers_what_the_budget_cannot_hold(processes, monkeypatch):
    monkeypatch.setenv("TRECH_STUDIO_DERIVE_PROCESSES", processes)
    inputs, derived = _frame_cost()
    budget = derivation_pool.DerivationBudget(limit_bytes=inputs + derived)
    budget.reserve(_load(_emits())(0)).settle({"m": np.zeros(derived // 8)})  # learn the size
    frames = _sequence(_emits(), prefetch_ahead=3)
    try:
        frames[0]
        frames.prefetch(0, derive=derivation_pool.Deriver(SETTINGS, budget=budget))
        frames.wait_prefetch(timeout=60)
        assert frames.prefetched == 3 and frames.derive_failures == 0
        derived_frames = [i for i in (1, 2, 3) if frames[i].derived]
        if processes == "0":  # one thread derives one frame at a time: never two in flight
            assert derived_frames == [1, 2, 3] and frames.derive_deferred == 0
        else:  # the loader outruns the workers, so the budget holds frames back
            assert 1 <= len(derived_frames) < 3 and frames.derive_deferred == 3 - len(derived_frames)
        for i in derived_frames:
            _same_entries(frames[i])
        assert budget.in_flight == 0 and budget.in_flight_bytes == 0
        if processes != "0":  # alone, one frame may exceed the budget: it is always admitted
            assert budget.peak_bytes <= budget.limit_bytes
    finally:
        derivation_pool.shutdown_pool()
