"""Recorded moving apparatus (``material_frame.apparatus``) and recorded view bounds in Studio."""

from types import SimpleNamespace

import numpy as np
import pytest

from trech_studio.render import frame_derivation as derivation
from trech_studio.render.apparatus import pack, parse_apparatus, parse_view_bounds, smooth_normals
from trech_studio.render.playback import build_material_frame_playback

SETTINGS = derivation.DerivationSettings(detail=1.0, memory_mib=16, merge_scale=1.0)
GLASS, STEEL = [0.7, 0.9, 0.9, 0.3], [0.4, 0.4, 0.5, 1.0]
SQUARE = dict(shape="mesh", vertices=[[0, 0, 0], [2, 0, 0], [2, 2, 0], [0, 2, 0]], faces=[[0, 1, 2], [0, 2, 3]])


def _playback(*payloads):
    return build_material_frame_playback([SimpleNamespace(tag="material_frame", payload=p) for p in payloads])


def _frame(time_s, apparatus, **extra):
    rng = np.random.default_rng(3)
    return dict(time_s=time_s, up_axis="z", positions_mm=rng.normal(size=(12, 3)).round(2).tolist(),
                colors_rgba=[[0.2, 0.5, 0.9, 0.5]] * 12, apparatus=apparatus, **extra)


def _span(part):
    return part.vertices.min(axis=0).tolist(), part.vertices.max(axis=0).tolist()


def test_shapes_keep_their_recorded_place_in_the_y_up_view():
    box, rod, ball, line = parse_apparatus([
        dict(shape="box", center=[1, 2, 3], size=[2, 4, 6], color_rgba=STEEL),
        dict(shape="cylinder", center=[0, 0, 5], radius=1, height=4, axis="z"),
        dict(shape="sphere", center=[0, 0, 0], radius=2, color_rgba=[1, 0, 0]),
        {"shape": "segment", "from": [0, 0, 0], "to": [1, 2, 3]}], "z")
    assert _span(box) == ([0, 0, 0], [2, 6, 4])       # recorded z is the viewport's y
    low, high = _span(rod)
    assert np.allclose([low[1], high[1]], [3, 7]) and np.allclose([low[0], high[0]], [-1, 1], atol=0.01)
    assert np.allclose(np.linalg.norm(ball.vertices, axis=1), 2) and ball.opaque
    assert line.faces is None and line.vertices.tolist() == [[0, 0, 0], [1, 3, 2]]


def test_open_and_wire_cylinders_lose_their_caps_or_faces():
    closed, tube, wire = parse_apparatus(
        [dict(shape="cylinder", center=[0, 0, 0], radius=1, height=2, axis="y", style=s) for s in ("solid", "open", "wire")], "y")
    assert len(tube.faces) == len(closed.faces) // 2
    corner = tube.vertices[tube.faces.ravel()]
    assert np.allclose(np.hypot(corner[:, 0], corner[:, 2]), 1), "only the wall is left"
    assert wire.faces is None


def test_malformed_parts_are_dropped_and_never_repaired():
    bad = [None, dict(shape="cone"), dict(shape="sphere", radius=0), dict(shape="box", center=[0, 0], size=[1, 1, 1]),
           dict(SQUARE, faces=[[0, 1, 9]]), dict(SQUARE, faces=[[0.0, 1.0, 2.0]]),
           dict(SQUARE, vertices=[[0, 0, float("nan")]] * 4), dict(shape="box", size=[1, 1, 1], color_rgba=[1, 2])]
    assert parse_apparatus(bad + [SQUARE], "z")[0].label == "" and len(parse_apparatus(bad + [SQUARE], "z")) == 1
    assert parse_apparatus({"shape": "box"}, "z") == ()


def test_vertex_colours_decide_opacity_and_reach_the_buffers():
    colours = [[1, 0, 0, 1], [0, 1, 0, 1], [0, 0, 1, 1], [1, 1, 1, 1]]
    solid, clear = parse_apparatus([dict(SQUARE, vertex_rgba=colours), dict(SQUARE, vertex_rgba=[c[:3] + [0.4] for c in colours])], "z")
    assert solid.opaque and not clear.opaque
    rows, indices = pack((solid, clear), True, 0.1)
    assert np.allclose(rows[:, 6:], colours) and len(indices) == 6
    assert np.allclose(pack((solid, clear), False, 0.1)[0][:, 9], 0.4)


def test_smooth_normals_of_a_flat_sheet_are_its_normal():
    faces = np.asarray(SQUARE["faces"], np.uint32)
    vertices = np.asarray(SQUARE["vertices"] + [[9, 9, 9]], np.float32)
    assert np.allclose(smooth_normals(vertices, faces), [[0, 0, 1]] * 4 + [[0, 1, 0]]), "an unused vertex points up"


def test_line_tubes_enclose_the_line():
    line, = parse_apparatus([{"shape": "segment", "from": [0, 0, 0], "to": [0, 0, 5], "color_rgba": STEEL}], "y")
    rows, indices = pack((line,), True, 0.25)
    assert len(rows) == 8 and len(indices) == 24
    assert np.allclose(np.linalg.norm(rows[:, :2], axis=1), 0.25) and set(rows[:, 2]) == {0.0, 5.0}
    assert np.allclose((rows[:, 3:6] * [1, 1, 0] * 0.25), rows[:, :3] * [1, 1, 0]), "normals point away from the line"


def test_translucent_parts_share_one_sorted_mesh_with_the_fused_surface():
    surface = dict(mode="metaball", grid_spacing_mm=0.6, sigma_mm=0.8, iso_level=0.4)
    parts = [dict(SQUARE, color_rgba=GLASS), dict(shape="box", center=[0, 0, 0], size=[1, 1, 1], color_rgba=STEEL)]
    frame = _playback(_frame(0, parts, render_surface=surface)).frames[0]
    (solid, _), (clear, _), merged = derivation.apparatus_data(frame, SETTINGS)
    assert merged and len(solid) == 24 and len(clear) > 4
    assert np.allclose(clear[:4, 6:], GLASS, atol=1e-6)
    frame = _playback(_frame(0, parts[1:], render_surface=surface)).frames[0]
    assert not derivation.apparatus_data(frame, SETTINGS)[2], "an opaque part needs no sorting with the liquid"


def test_recorded_view_bounds_frame_the_scene_instead_of_far_splinters():
    far = dict(shape="sphere", center=[5000, 0, 0], radius=1)
    view = dict(min=[-10, -20, -30], max=[10, 20, 30])
    loose = _playback(_frame(0, []), _frame(1, [far]))
    assert loose.recorded_view() is None and loose.particle_bounds()[1][0] > 4000
    framed = _playback(_frame(0, [], view_bounds=view), _frame(1, [far], view_bounds=view))
    low, high = framed.particle_bounds()
    assert low.tolist() == [-10, -30, -20] and high.tolist() == [10, 30, 20]
    for bad in (None, {}, dict(min=[0, 0, 0]), dict(min=[0, 0, 0], max=[1, 0, 1]), dict(min=[0, 0, 0], max=[1, "x", 1])):
        assert parse_view_bounds(bad, "z") is None


def test_gpu_draws_parts_that_move_and_uses_the_recorded_view():
    from trech_studio.capture import _offscreen_renderer
    from trech_studio.scene.model import SceneModel
    view = dict(min=[-6, -6, -6], max=[6, 6, 6])
    parts = [[dict(shape="box", center=[x, 0, 0], size=[3, 3, 3], color_rgba=[1, 0.2, 0.1, 1])] for x in (-3, 3)]
    pb = _playback(*[_frame(t, p, view_bounds=view, show_geant4_scene=False) for t, p in enumerate(parts)])
    canvas, renderer, reason = _offscreen_renderer(240, 160, "dark")
    if renderer is None:
        pytest.skip(reason)
    renderer.set_scene(SceneModel(world_size_mm=20))
    renderer.set_playback(pb)
    assert renderer.camera.distance == pytest.approx(np.linalg.norm([6, 6, 6]) / np.tan(renderer.camera.fov_y / 2), rel=1e-5)
    renderer.set_playback_time(0)
    first = np.asarray(canvas.draw()).copy()
    info = renderer.precision_info()
    assert info["apparatus_parts"] == 1 and info["apparatus_triangles"] == 12
    assert info["camera_framing"] == "recorded view_bounds"
    renderer.set_playback_time(1)
    assert not np.array_equal(first, np.asarray(canvas.draw()))
    renderer.set_playback_time(0)
    assert np.array_equal(first, np.asarray(canvas.draw()))
