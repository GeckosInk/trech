"""Adaptive controls change representation work, never the emitted state."""
import math
import os
from pathlib import Path
import sys

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import numpy as np
from trech_studio.render.adaptive import RenderBudget, suggested_memory_mib
from trech_studio.render.mesh import for_shape
from trech_studio.scene.model import Shape


def test_frame_feedback_is_continuous_bounded_and_optional():
    policy = RenderBudget(target_fps=60)
    for _ in range(16):
        policy.observe(0.1)
    assert 0.125 <= policy.detail < 1
    slow = policy.detail
    for _ in range(80):
        policy.observe(0.001)
    assert policy.detail > slow
    before = policy.detail
    assert not policy.observe(math.nan)
    assert policy.detail == before
    policy.adaptive = False
    for _ in range(40):
        policy.observe(1)
    assert policy.detail == before


def test_memory_and_tessellation_are_dynamic():
    low, high = RenderBudget(memory_mib=16), RenderBudget(memory_mib=512)
    assert low.trajectory_limits()[0] < high.trajectory_limits()[0]
    assert low.trajectory_limits()[1] < high.trajectory_limits()[1]
    assert low.cache_frames(16 * 2**20) == 1
    assert high.cache_frames(16 * 2**20) == 8
    assert 64 <= suggested_memory_mib() <= 1024
    shape = Shape(type="sphere", outer_radius_mm=2)
    indices = [for_shape(shape, x).index_count for x in (0.5, 0.75, 1, 1.25, 1.5, 2)]
    assert len(set(indices)) == 6


def test_controls_enable_only_supported_simulation_axes():
    from PySide6.QtWidgets import QApplication
    from trech_studio.ui.adaptive_controls import AdaptiveControls
    app = QApplication.instance() or QApplication([])
    panel = AdaptiveControls()
    panel.set_config({"determinism": {"mode": "strict"}})
    assert not panel.refine.isEnabled() and not panel.seconds.isEnabled()
    panel.set_config({"precision": {"axes": [{"role": "spatial"}]},
                      "determinism": {"mode": "predictive"}})
    panel.refine.setChecked(True)
    panel.refinement.setValue(3.125)
    panel.seconds.setValue(0.25)
    assert panel.command_args() == ["--refinement", "3.125", "--time-budget", "0.25"]
    panel.set_config({"determinism": {"mode": "strict"}})
    assert panel.command_args() == []
    # The statistical precision target works in strict mode (serial stop) and starts from the
    # scenario's own value; a multi-threaded scenario cannot take one.
    panel.set_config({"determinism": {"mode": "strict"},
                      "run": {"precisionTarget": {"relativeStderr": 0.02, "minEvents": 30}}})
    assert panel.target.isEnabled() and panel.command_args() == ["--precision-target", "0.02"]
    panel.target.setValue(5.0)
    assert panel.command_args() == ["--precision-target", "0.05"]
    panel.set_config({"determinism": {"mode": "strict"}, "run": {"threads": 4}})
    assert not panel.target.isEnabled() and panel.command_args() == []
    panel.set_config({"determinism": {"mode": "strict"}})
    assert panel.target.value() == 0 and panel.command_args() == []
    panel.detail.setValue(2.25)
    panel.merge_radius.setValue(1.2)
    assert panel.render_budget().detail == 2.25
    assert panel.render_budget().merge_radius_scale == 1.2
    panel.show_precision(dict(gaussian_merge_available=False, recorded_particle_count=216))
    assert not panel.merge_radius.isEnabled() and '216 recorded particles' in panel.status.text()
    panel.show_precision(dict(gaussian_merge_available=True))
    assert panel.merge_radius.isEnabled()
    panel.close()


def test_js_engine_selector_follows_the_engine_report():
    from PySide6.QtWidgets import QApplication
    from trech_studio.engine.locator import JsEngines
    from trech_studio.ui.adaptive_controls import AdaptiveControls
    app = QApplication.instance() or QApplication([])
    panel = AdaptiveControls()
    # No report (engine missing or too old): the selector is off and passes nothing.
    assert not panel.js_engine.isEnabled() and panel.js_engine_args() == []
    # A QuickJS-only binary: nothing to choose.
    panel.set_js_engines(JsEngines(["quickjs"], "quickjs", {"quickjs": "quickjs 2026-06-04"}))
    assert not panel.js_engine.isEnabled() and panel.js_engine_args() == []
    # A V8 build: the default passes nothing, an explicit choice passes --js-engine.
    both = JsEngines(["quickjs", "v8"], "quickjs", {"quickjs": "quickjs 2026-06-04", "v8": "v8 15.9.128.11"})
    panel.set_js_engines(both)
    assert panel.js_engine.isEnabled() and panel.js_engine.count() == 3
    assert panel.js_engine.itemText(0) == "Engine default (quickjs 2026-06-04)" and panel.js_engine_args() == []
    panel.js_engine.setCurrentIndex(panel.js_engine.findData("v8"))
    assert panel.js_engine_args() == ["--js-engine", "v8"]
    # A refreshed report keeps the choice; the precision arguments stay separate.
    panel.set_js_engines(both)
    assert panel.js_engine_args() == ["--js-engine", "v8"] and "--js-engine" not in panel.command_args()
    panel.js_engine.setCurrentIndex(panel.js_engine.findData("quickjs"))
    assert panel.js_engine_args() == ["--js-engine", "quickjs"]
    # Refresh asks again; while the probe runs the button says so, and a report re-enables it.
    asked = []
    panel.js_engines_refresh_requested.connect(lambda: asked.append(True))
    panel.js_engine_refresh.click()
    assert asked == [True]
    panel.set_js_engines_probing()
    assert not panel.js_engine_refresh.isEnabled()
    panel.set_js_engines(JsEngines([], error="engines probe timed out after 3 seconds"))
    assert panel.js_engine_refresh.isEnabled() and "timed out" in panel.js_engine.toolTip()
    panel.close()


def test_budgeted_output_reports_completed_counts_and_limit_badges(tmp_path):
    import json
    from trech_studio.engine.outputs import load_run_result
    from trech_studio.precision import build_precision_report
    from trech_studio.render.playback import Playback
    from trech_studio.run_summary import build_run_summary
    from trech_studio.cascade import build_scale_ladder
    scores = {"phase": "run_end", "n_events": 4, "requested_events": 400,
              "time_budget_seconds": 0.5, "simulation_wall_seconds": 0.6,
              "stop_reason": "time_budget"}
    (tmp_path / "trech_scores.jsonl").write_text(json.dumps(scores))
    (tmp_path / "trech_hook_emits.jsonl").write_text(json.dumps({
        "tag": "depth", "payload": {"trace": [
            {"model": "stage", "scale": "nano", "ran": False,
             "outputs": [], "skipReason": "stage_budget"}]}}))
    run = load_run_result(tmp_path)
    precision = build_precision_report(run, Playback(kind="empty"))
    assert precision.simulation["events"] == 4
    assert precision.simulation["requested_events"] == 400
    assert build_run_summary(run).section("Adaptive simulation budget") is not None
    ladder = build_scale_ladder(run)
    assert "STAGE BUDGET" in ladder.passes[0].stages[0].badges


def test_actual_renderer_detail_preserves_native_state_and_camera():
    import pytest
    from types import SimpleNamespace
    from trech_studio.capture import _offscreen_renderer, _frame_rgb
    from trech_studio.scene.model import SceneModel
    from trech_studio.render.playback import build_material_frame_playback
    canvas, renderer, reason = _offscreen_renderer(320, 240, "dark")
    if renderer is None:
        pytest.skip(reason)
    payload = {"positions": [[-1, 0, 0], [1, 0, 0]], "radii": [0.5, 0.7],
               "colors_rgba": [[1, 0, 0, 1], [0, 1, 0, 1]],
               "length_unit": "angstrom", "time_s": 0}
    pb = build_material_frame_playback([SimpleNamespace(tag="material_frame", payload=payload)])
    renderer.set_scene(SceneModel())
    renderer.set_playback(pb)
    original = pb.frames[0].positions.copy()
    yaw, distance = renderer.camera.yaw, renderer.camera.distance
    for detail in [0.5, 1.375, 3]:
        renderer.set_render_budget(RenderBudget(adaptive=False, detail=detail, memory_mib=16))
        assert _frame_rgb(canvas, 320, 240) is not None
        assert renderer.precision_info()["sphere_sectors"] == round(16 * detail)
        assert renderer.camera.yaw == yaw and renderer.camera.distance == distance
        np.testing.assert_array_equal(pb.frames[0].positions, original)
    surface_payload = dict(payload, length_unit="mm", render_surface={
        "mode": "metaball", "grid_spacing_mm": 0.5, "sigma_mm": 0.6,
        "iso_level": 0.52})
    surface_pb = build_material_frame_playback([
        SimpleNamespace(tag="material_frame", payload=surface_payload)])
    renderer.set_playback(surface_pb)
    for detail in [0.5, 1.5]:
        renderer.set_render_budget(RenderBudget(adaptive=False, detail=detail, memory_mib=16))
        assert _frame_rgb(canvas, 320, 240) is not None
        info = renderer.precision_info()
        assert info["particle_representation"] == "gaussian_density_surface"
        assert info["surface_grid_spacing_mm"] == 0.5 / detail
        assert surface_pb.frames[0].surface.grid_spacing_mm == 0.5
    original = surface_pb.frames[0].positions.copy()
    images = []
    for scale in (.5, 1.5):
        renderer.set_render_budget(RenderBudget(adaptive=False, detail=1.5, merge_radius_scale=scale))
        images.append(_frame_rgb(canvas, 320, 240).copy())
        info = renderer.precision_info()
        assert info['effective_surface_sigma_mm'] == .6 * scale
        assert not info['authored_merge_parameters_preserved']
        np.testing.assert_array_equal(surface_pb.frames[0].positions, original)
        assert surface_pb.frames[0].surface.sigma_mm == .6
    assert not np.array_equal(*images)


def test_invalid_merge_scale_cannot_enter_renderer_budget():
    import pytest
    for value in (0, .49, 2.01, math.inf, math.nan):
        with pytest.raises(ValueError):
            RenderBudget(merge_radius_scale=value)


def test_precision_target_output_is_summarised(tmp_path):
    import json
    from trech_studio.engine.outputs import load_run_result
    from trech_studio.precision import build_precision_report
    from trech_studio.render.playback import Playback
    from trech_studio.run_summary import build_run_summary
    target = {"schema": "trech_precision_target_v1", "tally": "event_edep_mev", "relative_stderr": 0.05,
              "min_events": 30, "reached": True, "events": 564, "mean_mev": 0.298,
              "achieved_relative_stderr": 0.04997}
    scores = {"phase": "run_end", "n_events": 564, "requested_events": 5000,
              "stop_reason": "precision_target", "precision_target": target}
    (tmp_path / "trech_scores.jsonl").write_text(json.dumps(scores))
    run = load_run_result(tmp_path)
    assert build_precision_report(run, Playback(kind="empty")).simulation["precision_target"] == target
    summary = build_run_summary(run)
    section = next(s for s in summary.sections if s.title == "Statistical precision target")
    rows = {r.label: r.value for r in section.rows}
    assert rows["events completed / limit"] == "564 / 5000"
    assert rows["stop reason"] == "precision_target" and rows["reached"] == "yes"
    assert rows["achieved"] == "4.997 %" and rows["target (relative standard error)"] == "5 %"
    assert "not the accuracy of any physics model" in section.note
    assert rows["tally"] == "event_edep_mev" and rows["mean deposit per event (MeV)"] == "0.298"
    # A transmitted-fraction tally (2026-12-02) shows its mean as a fraction, not MeV.
    fraction = dict(target, tally="primaries_transmitted_fraction", mean=0.431)
    fraction.pop("mean_mev")
    (tmp_path / "trech_scores.jsonl").write_text(json.dumps(dict(scores, precision_target=fraction)))
    section = next(s for s in build_run_summary(load_run_result(tmp_path)).sections
                   if s.title == "Statistical precision target")
    rows = {r.label: r.value for r in section.rows}
    assert rows["tally"] == "primaries_transmitted_fraction" and rows["mean transmitted fraction per event"] == "0.431"
    assert "mean deposit per event (MeV)" not in rows and "reaching the world boundary" in section.note
    uncollided = dict(fraction, tally="primaries_uncollided_fraction", mean=0.46)
    (tmp_path / "trech_scores.jsonl").write_text(json.dumps(dict(scores, precision_target=uncollided)))
    section = next(s for s in build_run_summary(load_run_result(tmp_path)).sections
                   if s.title == "Statistical precision target")
    rows = {r.label: r.value for r in section.rows}
    assert rows["mean uncollided fraction per event"] == "0.46" and "without interacting" in section.note
    hit = dict(fraction, tally="volume_hit_fraction", volume="slab", mean=0.15)
    (tmp_path / "trech_scores.jsonl").write_text(json.dumps(dict(scores, precision_target=hit)))
    section = next(s for s in build_run_summary(load_run_result(tmp_path)).sections
                   if s.title == "Statistical precision target")
    rows = {r.label: r.value for r in section.rows}
    assert rows["tally"] == "volume_hit_fraction (slab)" and rows["fraction of events with a deposit"] == "0.15"
    assert "deposit energy in the volume" in section.note


def test_gpu_time_bounds_the_scheduled_frame_cost():
    policy = RenderBudget(target_fps=60)
    assert policy.to_dict()["render_timing_source"].endswith("GPU time unmeasured")
    assert policy.to_dict()["gpu_frame_seconds_ewma"] is None
    for bad in (None, math.nan, 0.0, -1.0):
        policy.observe_gpu(bad)
    assert policy.gpu_observations == 0
    # A cheap CPU submission with an expensive GPU pass: the GPU bounds the frame.
    for _ in range(4):
        policy.observe_gpu(0.05)
    for _ in range(16):
        policy.observe(0.001)
    assert math.isclose(policy.cost_seconds(), 0.05)
    assert policy.detail < 1, "GPU-bound frames must lower the representation detail"
    info = policy.to_dict()
    assert info["gpu_frame_observations"] == 4
    assert info["render_timing_source"].startswith("max(CPU")
    # The budget names its allowance; the renderer reports the measured use (gpu_memory_source).
    assert info["memory_allowance_source"].startswith("RAM-based")
    assert "gpu_memory_source" not in info


class _FakeQueue:
    def __init__(self, values):
        self.values = values

    def read_buffer(self, _buffer):
        return np.asarray(self.values, dtype=np.uint64).tobytes()


class _FakeEncoder:
    def __init__(self):
        self.resolved = 0

    def resolve_query_set(self, *args):
        self.resolved += 1


class _FakeDevice:
    def __init__(self, features):
        self.features = set(features)

    def create_query_set(self, **_):
        return object()

    def create_buffer(self, **_):
        return object()


def test_gpu_timer_samples_every_nth_frame_in_nanoseconds():
    import pytest
    from trech_studio.render.gpu_timing import GpuFrameTimer
    none = GpuFrameTimer(_FakeDevice([]))
    assert not none.supported and "timestamp-query" in none.reason
    assert none.pass_timestamp_writes() is None and none.read(_FakeQueue([0, 1])) is None
    with pytest.raises(ValueError):
        GpuFrameTimer(_FakeDevice(["timestamp-query"]), every=0)
    timer = GpuFrameTimer(_FakeDevice(["timestamp-query"]), every=3)
    sampled = []
    for frame in range(7):
        writes = timer.pass_timestamp_writes()
        encoder = _FakeEncoder()
        timer.resolve(encoder)
        seconds = timer.read(_FakeQueue([1000, 3500]))
        sampled.append(writes is not None)
        assert encoder.resolved == (1 if writes else 0)
        assert (seconds is not None) == (writes is not None)
    assert sampled == [True, False, False, True, False, False, True]
    assert timer.samples == 3 and math.isclose(timer.last_seconds, 2.5e-6)
    # Equal (or reset) timestamps are not a measurement.
    timer.pass_timestamp_writes()
    timer.pass_timestamp_writes()
    timer.pass_timestamp_writes()
    assert timer.read(_FakeQueue([7, 7])) is None and timer.samples == 3


def test_actual_renderer_reports_sampled_gpu_pass_time():
    import pytest
    from trech_studio.capture import _offscreen_renderer
    canvas, renderer, reason = _offscreen_renderer(160, 120, "dark")
    if renderer is None:
        pytest.skip(reason)
    samples = []
    for _ in range(9):
        canvas.draw()
        sample = renderer.take_gpu_sample()
        if sample is not None:
            samples.append(sample)
    info = renderer.precision_info()
    if not info["gpu_timestamps_supported"]:
        assert info["gpu_timestamps_reason"] and not samples
        return
    assert info["gpu_timing_samples"] == len(samples) >= 1
    assert all(0 < s < 1 for s in samples)
    assert renderer.take_gpu_sample() is None, "a sample is handed over once"


def test_precision_status_names_the_gpu_measurement():
    from PySide6.QtWidgets import QApplication
    from trech_studio.ui.adaptive_controls import AdaptiveControls
    QApplication.instance() or QApplication([])
    controls = AdaptiveControls()
    controls.show_precision({"cpu_frame_seconds_ewma": 0.004, "gpu_timestamps_reason": "device has no timestamp-query feature"})
    assert "GPU time unmeasured: device has no timestamp-query feature" in controls.status.text()
    controls.show_precision({"cpu_frame_seconds_ewma": 0.004, "gpu_frame_seconds_ewma": 0.0021,
                             "gpu_timing_interval_frames": 8})
    assert "GPU pass 2.10 ms (timestamps, 1 frame in 8)" in controls.status.text()
    assert "GPU memory unmeasured" in controls.status.text()
    controls.show_precision({"cpu_frame_seconds_ewma": 0.004, "gpu_resource_bytes": 3 * 2**20 + 2**19})
    assert "GPU memory 3.5 MiB measured (Studio's buffers and textures)" in controls.status.text()


def _device_or_skip():
    import pytest
    try:
        import wgpu
        adapter = wgpu.gpu.request_adapter_sync(power_preference="high-performance")
        return adapter.request_device_sync()
    except Exception as exc:  # noqa: BLE001 - no adapter on this host
        pytest.skip(f"no wgpu device: {exc}")


def test_gpu_memory_counts_live_buffers_and_textures_exactly():
    import gc
    import pytest
    import wgpu
    from trech_studio.render import gpu_memory
    device = _device_or_skip()
    gc.collect()  # earlier tests' renderers sit in reference cycles until collected
    before = gpu_memory.measure()
    if before is None:
        pytest.skip("this wgpu-py reports no resource sizes")
    buffer = device.create_buffer(size=4 * 2**20, usage=wgpu.BufferUsage.VERTEX | wgpu.BufferUsage.COPY_DST)
    texture = device.create_texture(size=(256, 256, 1), format=wgpu.TextureFormat.rgba8unorm,
                                    usage=wgpu.TextureUsage.RENDER_ATTACHMENT)
    during = gpu_memory.measure()
    assert during["buffer_bytes"] - before["buffer_bytes"] == 4 * 2**20
    assert during["texture_bytes"] - before["texture_bytes"] == 256 * 256 * 4
    assert during["buffers"] == before["buffers"] + 1 and during["textures"] == before["textures"] + 1
    del buffer, texture
    gc.collect()
    assert gpu_memory.measure()["total_bytes"] == before["total_bytes"], "a released object is no longer counted"
    fields = gpu_memory.info(during)
    assert fields["gpu_resource_bytes"] == during["total_bytes"] and fields["gpu_memory_source"].startswith("measured")
    assert gpu_memory.info(None)["gpu_resource_bytes"] is None


def test_renderer_trims_cached_frames_to_measured_gpu_memory():
    """The count bound sees one frame's estimate; the measurement sees everything Studio holds.
    With 18 MiB of other GPU resources resident, a 16 MiB allowance leaves no room for cached
    frames, so they are dropped (the frame on screen still draws). Without it they are kept."""
    import gc
    import pytest
    import wgpu
    from types import SimpleNamespace
    from trech_studio.capture import _offscreen_renderer, _frame_rgb
    from trech_studio.render import gpu_memory
    from trech_studio.render.playback import build_material_frame_playback
    from trech_studio.scene.model import SceneModel
    canvas, renderer, reason = _offscreen_renderer(160, 120, "dark")
    if renderer is None:
        pytest.skip(reason)
    if gpu_memory.measure() is None:
        pytest.skip("this wgpu-py reports no resource sizes")
    rng = np.random.default_rng(7)
    emits = [SimpleNamespace(tag="material_frame", payload={
        "positions": rng.normal(size=(400, 3)).tolist(), "radii": [0.1] * 400,
        "colors_rgba": [[1, 1, 1, 1]] * 400, "length_unit": "angstrom", "time_s": float(i)}) for i in range(6)]
    pb = build_material_frame_playback(emits)
    renderer.set_scene(SceneModel())
    renderer.set_render_budget(RenderBudget(adaptive=False, memory_mib=16))
    renderer.set_playback(pb)

    def play():
        for i in range(len(pb.frames)):
            renderer.set_playback_time(pb.frames[i].time)
        return renderer.precision_info()

    info = play()
    assert info["gpu_cache_frame_limit"] == 8, "the estimate alone allows every frame"
    assert len(renderer._particle_frame_cache) == len(pb.frames)
    assert info["gpu_cache_evictions_measured"] == 0
    assert info["gpu_resource_bytes"] <= 16 * 2**20
    ballast = renderer.device.create_buffer(size=18 * 2**20, usage=wgpu.BufferUsage.VERTEX)
    info = play()
    assert info["gpu_cache_evictions_measured"] > 0
    assert all(len(cache) <= 1 for cache in renderer._frame_caches())
    assert info["gpu_cached_frame_entries"] <= 4
    assert _frame_rgb(canvas, 160, 120) is not None, "the frame on screen still draws"
    del ballast
    gc.collect()
    evictions = renderer.precision_info()["gpu_cache_evictions_measured"]
    info = play()
    assert info["gpu_cache_evictions_measured"] == evictions, "with room again nothing is dropped"
    assert len(renderer._particle_frame_cache) == len(pb.frames)
