"""Models dock: registry/inspection parsing and the offscreen panel against the real trech-ml CLI.

    QT_QPA_PLATFORM=offscreen python -m pytest tests/test_models.py
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from PySide6.QtCore import QProcess  # noqa: E402
from PySide6.QtWidgets import QApplication  # noqa: E402

from trech_studio.engine import models as bridge  # noqa: E402
from trech_studio.models import (  # noqa: E402
    describe_inference_entry, inference_size,
    definition_kind, discover_definition_files, human_bytes, job_command, ml_include_line, model_entry_snippet, new_definition_source,
    parse_inspection, parse_prune, parse_registry, relative_time,
)
from trech_studio.ui.code_editor import CodeEditor  # noqa: E402
from trech_studio.ui.models import ModelsPanel, PruneDialog  # noqa: E402

_APP = QApplication.instance() or QApplication([])
REPO = Path(__file__).resolve().parents[2]
NODE = bridge.node_executable()
needs_node = pytest.mark.skipif(NODE is None, reason="Node.js is required for the trech-ml CLI")

VALID = """TRECH_ML.defineModel({name: "demo", inputs: ["a", "b"], outputs: ["y"], scale: "meso",
  structure: {family: "mlp", width: 4, depth: 1}, training: {runs: ["runs/train"]}});
"""


def _model_json(path: Path, width: int = 4, bias: float = 0.0) -> Path:
    layers = [{"weights": [[0.1, 0.2]] * width, "bias": [bias] * width, "activation": "silu"},
              {"weights": [[0.3] * width], "bias": [0.0], "activation": "none"}]
    path.write_text(json.dumps({"model": "generic_surrogate_v1", "input_features": ["a", "b"], "output_features": ["y"],
                                "input_mean": [0, 0], "input_std": [1, 1], "output_mean": [0], "output_std": [1], "layers": layers,
                                "holdout": {"r2_min": 0.91, "n": 12}}))
    return path


def _cli(store: Path, *args: str):
    proc = subprocess.run([NODE, str(REPO / bridge.CLI), *args, "--store", str(store), "--json"], capture_output=True, text=True, cwd=REPO)
    assert proc.returncode == 0, proc.stderr
    return json.loads(proc.stdout.strip().splitlines()[-1])


@pytest.fixture
def workspace(tmp_path):
    ml_root = tmp_path / "ml"
    (ml_root / "definitions").mkdir(parents=True)
    (ml_root / "definitions" / "demo.model.js").write_text(VALID)
    store = tmp_path / "store"
    return ml_root, store


def test_registry_parsing_sorting_and_honest_absence():
    assert parse_registry(None).is_empty
    assert parse_registry({"schema": "other"}).error
    raw = {"schema": "trech_model_registry_v1", "models": {
        "a": {"active": "a@v2", "checkpoints": [
            {"id": "a@v1", "name": "a", "version": 1, "role": "final", "structure_id": "s1", "structure_label": "linear", "size_bytes": 100,
             "use_count": 1, "last_used_at": "2026-01-01T00:00:00Z", "files": [{"format": "generic_surrogate"}], "metrics": None},
            {"id": "a@v2", "name": "a", "version": 2, "role": "best", "structure_id": "s2", "structure_label": "mlp", "size_bytes": 50,
             "use_count": 0, "files": [], "metrics": {"y": {"r2": 0.8}, "z": {"r2": 0.6}}, "holdout_source": "selection_runs",
             "validation": {"status": "warn", "failed": [], "warned": ["beats_linear_baseline"], "report": "validations/a/x.json"}}]},
        "b": {"active": None, "checkpoints": [
            {"id": "b@v1", "name": "b", "version": 1, "role": "final", "structure_id": "s3", "structure_label": "mlp", "size_bytes": 900,
             "use_count": 5, "last_used_at": "2025-06-01T00:00:00Z", "files": []}]}}}
    registry = parse_registry(raw)
    assert [m.name for m in registry.sorted_models("uses")] == ["b", "a"]
    assert [m.name for m in registry.sorted_models("recent")] == ["a", "b"]
    assert [m.name for m in registry.sorted_models("size")] == ["b", "a"]
    a = registry.models[0]
    assert [c.id for c in a.checkpoints] == ["a@v2", "a@v1"] and a.checkpoints[0].active
    assert a.checkpoints[1].metric_summary() == "no carried accuracy"
    assert a.checkpoints[0].metric_summary() == "R²min 0.600"
    assert "optimistic" in a.checkpoints[0].holdout_note()
    assert a.checkpoints[0].validation_summary() == "warn · warn beats_linear_baseline"
    assert a.checkpoints[1].validation_summary() == "not validated"
    assert registry.total_bytes == 1050 and a.structures == 2
    now = datetime(2026, 1, 1, 2, 0, tzinfo=timezone.utc)
    assert relative_time(None) == "never"
    assert relative_time("2026-01-01T00:00:00Z", now) == "2 h ago"
    assert human_bytes(1536) == "1.5 KiB" and human_bytes(None) == "–"


def test_inspection_and_prune_parsing():
    bad = parse_inspection({"schema": "trech_ml_inspection_v1", "ok": False, "errors": [{"message": "boom", "line": 3}]})
    assert not bad.ok and bad.errors[0].describe() == "line 3: boom"
    assert not parse_inspection(None).ok
    assert parse_inspection({"event": "error", "message": "no node"}).errors[0].message == "no node"
    plan = parse_prune({"delete": [{"id": "x@v1"}], "total_bytes": 2048, "bytes_freed": 1024, "dry_run": True, "fits": False})
    assert "Would delete 1 checkpoint(s), freeing 1.0 KiB of 2.0 KiB" in plan.describe() and "cannot be met" in plan.describe()
    with pytest.raises(ValueError):
        parse_prune({})
    assert "defineSearch" in new_definition_source("search", "s") and "defineModel" in new_definition_source("model", "m")


def test_definition_discovery(workspace):
    ml_root, _ = workspace
    (ml_root / "shared").mkdir()
    (ml_root / "shared" / "columns.js").write_text("globalThis.X = 1;")
    (ml_root / "searches").mkdir()
    (ml_root / "searches" / "s.search.js").write_text("")
    assert [p.relative_to(ml_root).as_posix() for p in discover_definition_files(ml_root)] == ["definitions/demo.model.js", "searches/s.search.js"]


@needs_node
def test_live_inspection_follows_the_unsaved_draft(workspace):
    ml_root, store = workspace
    panel = ModelsPanel(REPO, store, confirm=lambda *_: True, ml_root=ml_root)
    assert panel.files.count() == 1
    panel.load_definition(ml_root / "definitions" / "demo.model.js")
    panel.inspector.wait()
    assert panel.inspection.ok and panel.inspection.definitions[0]["parameter_count"] == 2 * 4 + 4 + 4 + 1
    assert panel.run_button.isEnabled() and panel.run_button.text() == "Train ▶"
    panel.editor.setPlainText(VALID.replace("width: 4", "width: 0"))
    assert panel.is_dirty() and panel.save_button.isEnabled()
    inspection = panel.inspect_now()
    assert not inspection.ok and inspection.errors[0].line == 1 and "structure.width" in inspection.errors[0].message
    assert "line 1" in panel.validation.text() and not panel.run_button.isEnabled()
    # Debounced async path: wait for the timer and the inspector process.
    panel.editor.setPlainText(VALID.replace("width: 4", "width: 8"))
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline and (panel.inspection is None or not panel.inspection.ok):
        _APP.processEvents()
        panel.inspector.wait(200)
    assert panel.inspection.ok and panel.inspection.definitions[0]["structure"]["width"] == 8
    assert (ml_root / "definitions" / "demo.model.js").read_text() == VALID, "inspection never writes the file"
    panel.save()
    assert (ml_root / "definitions" / "demo.model.js").read_text().count("width: 8") == 1 and not panel.is_dirty()
    created = panel.create_definition("search", "fresh")
    assert created == ml_root / "searches" / "fresh.search.js" and panel.run_button.text() == "Search ▶"
    panel.shutdown()


@needs_node
def test_checkpoint_management_through_the_cli(workspace, tmp_path):
    ml_root, store = workspace
    first = _cli(store, "register", str(_model_json(tmp_path / "m1.json")), "--name", "demo")
    second = _cli(store, "register", str(_model_json(tmp_path / "m2.json", bias=1.0)), "--name", "demo", "--role", "candidate")
    asked = []
    panel = ModelsPanel(REPO, store, confirm=lambda title, text: asked.append((title, text)) or True, ml_root=ml_root)
    rows = panel.checkpoint_rows()
    assert rows[0][0] == "demo" and rows[1][0] == second["id"] and rows[2][0] == first["id"]
    assert rows[2][8] == "R²min 0.910" and rows[2][5] == "never"
    assert panel.select(first["id"])
    panel.toggle_pin()
    assert panel.registry.checkpoint(first["id"]).pinned and "PINNED" in panel.checkpoint_rows()[2][7]
    panel.select(first["id"])
    panel.activate_selected()
    assert panel.registry.models[0].active == first["id"]
    # Prune: preview first; pinned/active/candidate rules come from the CLI.
    dialog = PruneDialog(panel.prune_preview)
    dialog.keep_last.setValue(0)
    dialog.run_preview()
    assert [d["id"] for d in dialog.plan.delete] == [second["id"]] and dialog.delete_button.isEnabled()
    dialog.keep_last.setValue(1)
    assert not dialog.delete_button.isEnabled(), "changing the policy invalidates the preview"
    plan = panel.prune(["--keep-last", "0"])
    assert plan.removed and panel.registry.checkpoint(second["id"]) is None
    # Usage is recorded from run provenance hashes, once per run.
    run = tmp_path / "run"
    run.mkdir()
    sha = panel.registry.checkpoint(first["id"]).files[0]["sha256"]
    (run / "trech_provenance.jsonl").write_text(json.dumps({"phase": "run_start", "config_hash": "c",
                                                            "model_artifacts": {"models": [{"loaded": True, "sha256": sha}]}}) + "\n")
    assert first["id"] in panel.record_run_usage(run)
    assert panel.record_run_usage(run) is None
    assert panel.registry.checkpoint(first["id"]).use_count == 1
    # A run outside Studio: the engine journals it in the store, and the dock counts it on refresh.
    outside = (tmp_path / "outside").resolve()
    line = {"schema": "trech_model_usage_v1", "run": str(outside), "config_hash": "c", "provenance_bytes": 1,
            "at": "2026-12-01T00:00:00.000Z", "nonce": "e" * 32, "models": [{"name": "demo", "sha256": sha}]}
    (store / "usage.jsonl").write_text(json.dumps(line) + "\n")
    assert bridge.pending_usage(store) == 1
    panel.refresh_registry()
    assert bridge.pending_usage(store) == 0 and not (store / "usage.jsonl").exists()
    counted = panel.registry.checkpoint(first["id"])
    assert counted.use_count == 2 and str(outside) in counted.runs_summary()
    assert panel.ingest_engine_usage() is None, "nothing pending, no CLI call"
    # Delete asks about the protected (pinned + active) checkpoint, then for final confirmation.
    panel.select("demo")
    assert panel.delete_selected()
    assert any("protected" in text for _, text in asked) and any("cannot be undone" in text for _, text in asked)
    assert panel.registry.is_empty and not (store / "checkpoints" / "demo").exists()
    panel.shutdown()


def _evaluate_entry(snippet: str, source: Path) -> dict:
    """Evaluate a modelEntry snippet with the real js/trech_ml.js, reading JSON relative to ``source``."""
    script = """
const fs = require('node:fs'), path = require('node:path'), vm = require('node:vm');
const [lib, dir, snippet] = process.argv.slice(1);
const context = vm.createContext({TRECH_READ_JSON: (p) => JSON.parse(fs.readFileSync(path.resolve(dir, p), 'utf8'))});
vm.runInContext(fs.readFileSync(lib, 'utf8'), context);
process.stdout.write(JSON.stringify(vm.runInContext(snippet, context)));
"""
    proc = subprocess.run([NODE, "-e", script, str(REPO / "js" / "trech_ml.js"), str(source.parent), snippet],
                          capture_output=True, text=True)
    assert proc.returncode == 0, proc.stderr
    return json.loads(proc.stdout)


@needs_node
def test_model_entry_snippet_pins_the_selected_checkpoint(workspace, tmp_path):
    ml_root, store = workspace
    first = _cli(store, "register", str(_model_json(tmp_path / "m1.json")), "--name", "demo")
    second = _cli(store, "register", str(_model_json(tmp_path / "m2.json", width=6)), "--name", "demo")
    source = tmp_path / "scenarios" / "probe" / "probe.js"
    source.parent.mkdir(parents=True)
    source.write_text('TRECH_INCLUDE("../../js/trech_helpers.js");\n// config\nconst cfg = {models: []};\n')
    panel = ModelsPanel(REPO, store, confirm=lambda *_: True, ml_root=ml_root)
    assert not panel.insert_entry_button.isEnabled()
    with pytest.raises(ValueError, match="select a checkpoint"):
        panel.model_entry_for(source)
    # The older checkpoint stays loadable by name even though resolve() would pick the newest.
    assert panel.select(first["id"]) and panel.insert_entry_button.isEnabled()
    snippet, include = panel.model_entry_for(source, source.read_text())
    assert '"index": ' not in snippet and 'index: "../../store/index.json"' in snippet and "version: 1" in snippet
    assert "not a Geant4 result" in snippet and "scale" not in snippet, "an imported checkpoint records no scale"
    entry = _evaluate_entry(snippet, source)
    checkpoint = panel.registry.checkpoint(first["id"])
    assert entry["registry"]["checkpoint"] == first["id"] and entry["registry"]["resolved_by"] == "version"
    assert entry["registry"]["structure_id"] == checkpoint.structure_id and "scale" not in entry
    assert (source.parent / entry["path"]).resolve().is_file(), "the checkpoint path resolves from the scenario file"
    assert entry["registry"]["sha256"] == checkpoint.files[0]["sha256"]
    assert include == ml_include_line(source, REPO) and include.endswith('js/trech_ml.js");')
    assert (source.parent / include[len('TRECH_INCLUDE("'):-len('");')]).resolve() == (REPO / "js" / "trech_ml.js").resolve()
    assert panel.model_entry_for(source, 'TRECH_INCLUDE("x/trech_ml.js");')[1] == "", "an existing include is kept"
    # The newer checkpoint pins its own version and structure.
    panel.select(second["id"])
    other = _evaluate_entry(panel.model_entry_for(source)[0], source)
    assert other["registry"]["checkpoint"] == second["id"] and "scale" not in other
    # Through the signal: no open scenario is refused; an open one receives snippet + include.
    received = []
    panel.insert_snippet_requested.connect(lambda text, inc: received.append((text, inc)))
    assert not panel.request_model_entry() and received == []
    panel.scenario_source = lambda: (source, source.read_text())
    assert panel.request_model_entry() and received[0][1].endswith('trech_ml.js");')
    panel.shutdown()


def test_model_entry_snippet_scale_and_unloadable_checkpoints(tmp_path):
    registry = parse_registry({"schema": "trech_model_registry_v1", "models": {"m": {"checkpoints": [
        {"id": "m@v1", "name": "m", "version": 1, "role": "final", "structure_id": "s1", "structure_label": "linear",
         "files": [{"format": "torchscript", "path": "x.pt", "sha256": "0"}]},
        {"id": "m@v2", "name": "m", "version": 2, "role": "final", "structure_id": "s1", "structure_label": "linear",
         "scale": "meso", "files": [{"format": "generic_surrogate", "path": "m.json", "sha256": "1"}]}]}}}, tmp_path)
    with pytest.raises(ValueError, match="no generic_surrogate file"):
        model_entry_snippet(registry.checkpoint("m@v1"), tmp_path, tmp_path / "s.js")
    snippet = model_entry_snippet(registry.checkpoint("m@v2"), tmp_path / "store", tmp_path / "a" / "s.js")
    assert 'index: "../store/index.json"' in snippet and 'scale: "meso"' in snippet and "version: 2" in snippet
    assert ml_include_line(Path("/elsewhere/s.js"), REPO) == f'TRECH_INCLUDE("{(REPO / "js" / "trech_ml.js").resolve().as_posix()}");', \
        "a file sharing only the root gets an absolute include"


def test_editor_inserts_a_snippet_and_its_include_as_one_undoable_edit(tmp_path):
    source = tmp_path / "s.js"
    original = '// header\nTRECH_INCLUDE("a.js");\nTRECH_INCLUDE("b.js");\nconst cfg = {models: []};\n'
    source.write_text(original)
    editor = CodeEditor()
    assert not editor.insert_snippet("X")
    editor.load_file(source)
    cursor = editor.editor.textCursor()
    cursor.setPosition(original.index("[]") + 1)
    editor.editor.setTextCursor(cursor)
    assert editor.insert_snippet('TRECH_ML.modelEntry("m", {})', 'TRECH_INCLUDE("ml.js");')
    text = editor.text()
    assert text.splitlines()[3] == 'TRECH_INCLUDE("ml.js");', "after the last top-of-file include"
    assert 'models: [TRECH_ML.modelEntry("m", {})]' in text
    assert text[:editor.editor.textCursor().position()].endswith('modelEntry("m", {})'), "cursor ends after the snippet"
    assert editor.dirty_paths() == (source.resolve(),) and source.read_text() == original, "inserted, not saved"
    editor.insert_snippet("Y", 'TRECH_INCLUDE("ml.js");')
    assert editor.text().count("ml.js") == 1, "an include already present is not repeated"
    editor.editor.undo()
    editor.editor.undo()
    assert editor.text() == original


@needs_node
def test_delete_is_cancelled_without_confirmation(workspace, tmp_path):
    ml_root, store = workspace
    record = _cli(store, "register", str(_model_json(tmp_path / "m.json")), "--name", "keep")
    panel = ModelsPanel(REPO, store, confirm=lambda *_: False, ml_root=ml_root)
    panel.select(record["id"])
    assert not panel.delete_selected()
    assert panel.registry.checkpoint(record["id"]) is not None
    panel.shutdown()


def test_read_only_without_node(workspace, monkeypatch):
    ml_root, store = workspace
    monkeypatch.setattr(bridge, "node_executable", lambda: None)
    with pytest.raises(bridge.CliError, match="read-only"):
        bridge.run_cli(REPO, "list")
    panel = ModelsPanel(REPO, store, confirm=lambda *_: True, ml_root=ml_root)
    panel.load_definition(ml_root / "definitions" / "demo.model.js")
    assert "read-only" in panel.validation.text()
    panel.shutdown()


def _comparison_registry():
    def checkpoint(cid, version, metrics, holdout="test_runs", outputs=("y", "z")):
        return {"id": cid, "name": "a", "version": version, "role": "final", "structure_id": f"s{version}",
                "structure_label": "mlp", "size_bytes": 10, "use_count": 0, "files": [], "inputs": ["x"],
                "outputs": list(outputs), "metrics": metrics, "holdout_source": holdout}
    return parse_registry({"schema": "trech_model_registry_v1", "models": {"a": {"active": None, "checkpoints": [
        checkpoint("a@v1", 1, {"y": {"r2": 0.80, "rmse": 0.20}, "z": {"r2": 0.60}}),
        checkpoint("a@v2", 2, {"y": {"r2": 0.85, "rmse": 0.25, "epochs": 40}, "z": {"r2": 0.60}}),
        checkpoint("a@v3", 3, {"r2_min": 0.9}, holdout="selection_runs", outputs=("y",)),
        checkpoint("a@v4", 4, None)]}}})


def test_two_checkpoint_metric_diff():
    from trech_studio.models import compare_checkpoints
    registry = _comparison_registry()
    v1, v2, v3, v4 = (registry.checkpoint(f"a@v{i}") for i in range(1, 5))
    diff = compare_checkpoints(v1, v2)
    rows = {r.metric: r for r in diff.rows}
    assert list(rows) == ["y.r2", "y.rmse", "z.r2", "y.epochs"], "base order first, then the other's new metrics"
    assert rows["y.r2"].verdict == "better" and abs(rows["y.r2"].delta - 0.05) < 1e-12
    assert rows["y.rmse"].verdict == "worse", "a higher RMSE is worse"
    assert rows["z.r2"].verdict == "same" and rows["y.epochs"].verdict == "only in other" and rows["y.epochs"].base is None
    assert diff.notes == ()
    mixed = compare_checkpoints(v1, v3)
    assert {r.metric: r.verdict for r in mixed.rows}["r2_min"] == "only in other"
    assert any("different holdouts" in n for n in mixed.notes) and any("optimistic" in n for n in mixed.notes)
    assert any("inputs or outputs" in n for n in mixed.notes)
    empty = compare_checkpoints(v4, v4)
    assert empty.rows == () and "neither checkpoint carries metrics" in empty.describe()
    text = diff.describe()
    assert "y.r2: 0.8 → 0.85 (+0.05) better" in text and "y.epochs: — → 40 only in other" in text


def test_models_panel_compares_two_selected_checkpoints(tmp_path, monkeypatch):
    monkeypatch.setattr(ModelsPanel, "refresh_registry", lambda self: None)
    panel = ModelsPanel(REPO, tmp_path / "store", confirm=lambda *_: True, ml_root=tmp_path / "ml")
    panel.show_registry(_comparison_registry())
    assert panel.select("a@v1") and panel.compare_button.isEnabled()
    panel.toggle_compare_base()
    assert panel.compare_base == "a@v1" and panel.compare_button.text() == "Clear comparison"
    assert "Comparison base" in panel.details.toPlainText()
    assert panel.select("a@v2")
    assert "Compared with a@v1 (base → a@v2)" in panel.details.toPlainText()
    assert "y.rmse: 0.2 → 0.25 (+0.05) worse" in panel.details.toPlainText()
    assert panel.select("a@v1")
    panel.toggle_compare_base()
    assert panel.compare_base is None and panel.comparison() is None
    panel.select("a@v1"); panel.toggle_compare_base(); panel.select("a@v2")
    reduced = parse_registry({"schema": "trech_model_registry_v1", "models": {"a": {"active": None, "checkpoints": [
        {"id": "a@v2", "name": "a", "version": 2, "role": "final", "structure_id": "s", "structure_label": "mlp", "files": []}]}}})
    panel.show_registry(reduced)
    assert panel.comparison() is None and panel.compare_base is None, "a deleted base is forgotten"


def test_models_array_detection_skips_strings_comments_and_entries():
    from trech_studio.models import array_entry_text, in_models_array, models_array_spans
    text = ('// models: [ in a comment\nconst s = "models: [";\nconst cfg = {\n  models: [\n    modelEntry("a", {x: [1]}),\n  ],\n'
            '  "other": [],\n};\n')
    spans = models_array_spans(text)
    assert len(spans) == 1 and text[spans[0][0]] == "[" and text[spans[0][1]] == "]"
    inside = text.index("    modelEntry")
    assert in_models_array(text, inside)
    assert not in_models_array(text, text.index("{x:") + 1), "inside an entry is not directly in the array"
    assert not in_models_array(text, text.index("[1]") + 1)
    assert not in_models_array(text, text.index('"other": [') + 10)
    assert not in_models_array(text, text.index('models: [";') + 9), "a string is not code"
    assert in_models_array('{"models": [ ]}', 13), "a quoted key counts"
    assert array_entry_text("[]", 1, "E") == "E"
    assert array_entry_text("[a]", 2, "E") == ", E"
    assert array_entry_text("[a, b]", 3, "E") == "E, ", "after a comma, before another entry"
    assert array_entry_text("[a, ]", 3, "E") == "E", "after a trailing comma, before the close"
    assert array_entry_text("[a b]", 2, "E") == ", E, "


def test_editor_places_model_entries_in_a_models_array(tmp_path):
    source = tmp_path / "s.js"
    source.write_text('const cfg = {\n  run: {nEvents: 1},\n  models: [first],\n};\n')
    editor = CodeEditor()
    assert editor.insert_model_entry("E") == (False, "no scenario source is open")
    editor.load_file(source)
    cursor = editor.editor.textCursor()
    cursor.setPosition(editor.text().index("nEvents"))
    editor.editor.setTextCursor(cursor)
    ok, message = editor.insert_model_entry("E")
    assert ok and "line 3" in message and "models: [first, E]," in editor.text(), "moved to the only array's end"
    editor.editor.undo()
    cursor.setPosition(editor.text().index("first"))
    editor.editor.setTextCursor(cursor)
    ok, message = editor.insert_model_entry("E")
    assert ok and "at the cursor" in message and "models: [E, first]" in editor.text()
    two = tmp_path / "two.js"
    two.write_text("const a = {models: [x]};\nconst b = {models: []};\nconst c = 1;\n")
    editor.load_file(two)
    cursor = editor.editor.textCursor()
    cursor.setPosition(editor.text().index("c = 1"))
    editor.editor.setTextCursor(cursor)
    ok, message = editor.insert_model_entry("E")
    assert not ok and "2 models: [...] arrays" in message and editor.dirty_paths() == ()
    none = tmp_path / "none.js"
    none.write_text("const c = {run: {}};\n")
    editor.load_file(none)
    ok, message = editor.insert_model_entry("E")
    assert not ok and "has no models: [...] array" in message


def test_checkpoint_lists_the_runs_that_used_it():
    registry = parse_registry({"schema": "trech_model_registry_v1", "models": {"m": {"checkpoints": [
        {"id": "m@v1", "name": "m", "version": 1, "use_count": 3, "files": [],
         "used_by_runs": [{"run": "/runs/a", "at": "2026-01-01T00:00:00Z"}, {"run": "/runs/b", "at": "2026-01-02T00:00:00Z"},
                          {"bad": 1}]},
        {"id": "m@v2", "name": "m", "version": 2, "use_count": 2, "files": []},
        {"id": "m@v3", "name": "m", "version": 3, "files": []}]}}})
    v1, v2, v3 = (registry.checkpoint(f"m@v{i}") for i in (1, 2, 3))
    assert [r for r, _ in v1.used_by_runs] == ["/runs/a", "/runs/b"], "malformed entries are dropped"
    text = v1.runs_summary()
    assert text.index("/runs/b") < text.index("/runs/a"), "newest first"
    assert "1 earlier use(s) not listed" in text
    assert "none from a recorded run" in v2.runs_summary() and v3.runs_summary() == "no run recorded"


@needs_node
def test_models_dock_shows_runs_recorded_from_provenance(workspace, tmp_path):
    ml_root, store = workspace
    record = _cli(store, "register", str(_model_json(tmp_path / "m.json")), "--name", "used")
    run = tmp_path / "run"
    run.mkdir()
    (run / "trech_provenance.jsonl").write_text(json.dumps({"phase": "run_start", "config_hash": "c", "model_artifacts": {
        "models": [{"name": "used", "loaded": True, "sha256": record["files"][0]["sha256"]}]}}) + "\n")
    panel = ModelsPanel(REPO, store, confirm=lambda *_: True, ml_root=ml_root)
    assert panel.record_run_usage(run) == f"model checkpoints used: {record['id']}"
    assert panel.select(record["id"])
    assert f"Used by runs:\n  {run.resolve()}" in panel.details.toPlainText()
    panel.shutdown()


def test_registry_changed_fires_only_when_checkpoints_change(tmp_path, monkeypatch):
    monkeypatch.setattr(ModelsPanel, "refresh_registry", lambda self: None)
    panel = ModelsPanel(REPO, tmp_path / "store", confirm=lambda *_: True, ml_root=tmp_path / "ml")
    seen = []
    panel.registry_changed.connect(seen.append)
    registry = _comparison_registry()
    panel.show_registry(registry)
    assert len(seen) == 1
    panel.show_registry(registry)
    assert len(seen) == 1, "re-showing the same checkpoints is not a change"
    used = parse_registry({"schema": "trech_model_registry_v1", "models": {"a": {"active": None, "checkpoints": [
        dict(id=c.id, name="a", version=c.version, role=c.role, structure_id=c.structure_id, structure_label=c.structure_label,
             files=list(c.files), use_count=9) for m in registry.models for c in m.checkpoints]}}})
    panel.show_registry(used)
    assert len(seen) == 1, "a use count is not a change the run summary depends on"
    panel.show_registry(parse_registry({"schema": "trech_model_registry_v1", "models": {}}))
    assert len(seen) == 2


def test_store_budget_is_shown_in_the_dock(tmp_path, monkeypatch):
    registry = parse_registry({"schema": "trech_model_registry_v1", "models": {},
                               "budget": {"max_bytes": 2 * 1024 ** 3, "unused_days": None, "roles": ["candidate"], "keep_last": 2}})
    assert registry.budget_summary() == "budget at most 2.0 GiB, roles candidate, keep last 2 (after every train, register and search)"
    assert parse_registry({"schema": "trech_model_registry_v1", "models": {}}).budget_summary() == "no budget (prune by hand)"
    monkeypatch.setattr(ModelsPanel, "refresh_registry", lambda self: None)
    panel = ModelsPanel(REPO, tmp_path / "store", confirm=lambda *_: True, ml_root=tmp_path / "ml")
    panel.show_registry(registry)
    assert "budget at most 2.0 GiB" in panel.store_label.text()


@needs_node
def test_stopping_a_model_job_cancels_it_cleanly(tmp_path, monkeypatch):
    """Stop sends SIGTERM; trech-ml stops its trainer, removes staging and registers nothing."""
    fake = [NODE, str(REPO / "tools/ml/test/fake_python.cjs")]
    definition = tmp_path / "slow.model.js"
    definition.write_text('TRECH_ML.defineModel({name: "slow", inputs: ["a", "b"], outputs: ["y"], '
                          'structure: {family: "mlp", width: 8, depth: 2}, '
                          'training: {runs: ["runs/train"], validationRuns: ["runs/valid"]}});', encoding="utf-8")
    store = tmp_path / "store"
    monkeypatch.setenv("FAKE_SLEEP_MS", "20000")
    job = bridge.ModelJob(REPO)
    lines, done = [], []
    job.message.connect(lines.append)
    job.finished.connect(lambda ok, summary: done.append((ok, summary)))
    assert job.start("train", definition, "--activate", "--python", json.dumps(fake), store=store)
    app = QApplication.instance()
    deadline = time.monotonic() + 15
    while not any("fake trainer started" in line for line in lines) and time.monotonic() < deadline:
        app.processEvents()
        time.sleep(0.01)
    assert any("fake trainer started" in line for line in lines), lines
    stopping = []
    job.stopping.connect(lambda: stopping.append(True))
    started = time.monotonic()
    job.stop()
    assert time.monotonic() - started < 0.5, "Stop returns at once; it never waits on the UI thread"
    assert stopping == [True] and job.is_stopping() and not done
    job.stop()  # a second Stop while one is pending sends nothing new
    assert stopping == [True]
    while not done and time.monotonic() < deadline:
        app.processEvents()
        time.sleep(0.01)
    assert time.monotonic() - started < 8, "the job stopped within the grace period"
    assert done and done[0][0] is False and done[0][1].startswith("cancelled"), done
    assert any(line.startswith("CANCELLED") for line in lines), lines
    registry = bridge.read_registry(store)
    assert all(not m.checkpoints for m in registry.models)
    assert not any((store / "staging").iterdir())


def test_harvest_definitions_are_discovered_inspected_and_run_as_harvest_jobs(tmp_path):
    ml_root = tmp_path / "ml"
    (ml_root / "harvests").mkdir(parents=True)
    harvest = ml_root / "harvests" / "grid.harvest.js"
    harvest.write_text(new_definition_source("harvest", "grid"))
    assert "defineHarvest" in harvest.read_text() and 'name: "grid"' in harvest.read_text()
    assert definition_kind(harvest) == "harvest" and job_command(harvest) == "harvest"
    assert job_command(Path("a.model.js")) == "train" and job_command(Path("a.search.js")) == "search"
    assert discover_definition_files(ml_root) == [harvest]
    inspection = parse_inspection({"schema": "trech_ml_inspection_v1", "ok": True, "harvests": [
        {"name": "grid", "scenario": "s.js", "output": "build/harvest/grid", "runs": [{"name": "grid-000"}, {"name": "grid-001"}]}]})
    assert inspection.harvests and inspection.summary_lines() == ["harvest grid: 2 runs of s.js → build/harvest/grid"]
    with pytest.raises(ValueError):
        new_definition_source("other", "x")


@needs_node
def test_harvest_template_inspects_cleanly():
    """The New harvest… template is a valid definition: the CLI inspector expands its grid."""
    from trech_studio.engine.models import inspect_source
    source = new_definition_source("harvest", "grid")
    inspection = parse_inspection(inspect_source(REPO, REPO / "ml" / "harvests" / "grid.harvest.js", source=source))
    assert inspection.ok, [e.describe() for e in inspection.errors]
    assert [len(h["runs"]) for h in inspection.harvests] == [4]


def test_inference_definitions_are_discovered_inspected_and_run_as_infer_jobs(tmp_path, monkeypatch):
    dock = ModelsPanel(repo_root=REPO, ml_root=tmp_path / "ml", store=tmp_path / "store")
    path = dock.create_definition("inference", "sweep")
    assert path == tmp_path / "ml" / "inferences" / "sweep.inference.js"
    assert definition_kind(path) == "inference" and job_command(path) == "infer"
    assert discover_definition_files(tmp_path / "ml") == [path]
    assert dock.run_button.text() == "Infer ▶" and dock.harvest_jobs.isHidden()
    started = []
    monkeypatch.setattr(dock.job, "start", lambda command, path, *args, store=None: started.append((command, args)) or True)
    assert dock.start_job() and started == [("infer", ())]
    inspection = parse_inspection({"schema": "trech_ml_inspection_v1", "ok": True, "inferences": [
        {"name": "sweep", "output": "out", "models": [{"name": "low", "scale": "nano"}, {"name": "high", "scale": None}],
         "rows": [{"index": 0, "inputs": {"a": 1}}]}]})
    assert inspection.summary_lines() == ["inference sweep: 1 row through low@nano → high@? → out"]


@needs_node
def test_the_committed_inference_job_and_the_template_inspect_cleanly():
    from trech_studio.engine.models import inspect_source
    folder = REPO / "ml" / "inferences"
    template = parse_inspection(inspect_source(REPO, folder / "new.inference.js", source=new_definition_source("inference", "sweep")))
    assert template.ok and [len(j["rows"]) for j in template.inferences] == [2], [e.describe() for e in template.errors]
    committed = parse_inspection(inspect_source(REPO, folder / "observer_held_out.inference.js"))
    assert committed.ok and [len(j["rows"]) for j in committed.inferences] == [32]
    rollout = parse_inspection(inspect_source(REPO, folder / "furnace_conduction_rollout.inference.js"))
    assert rollout.ok and [inference_size(j) for j in rollout.inferences] == ["2 trajectories"] * 4
    assert describe_inference_entry(rollout.inferences[0], rollout.inferences[0]["rows"][0]) == "216 element(s) · temperature_k · 40 steps of 30"
    assert "message_passing_30s: 2 trajectories through send_1@micro" in rollout.summary_lines()[0]


@needs_node
def test_a_checkpoint_that_must_pass_a_job_is_not_activated_before_it_does(workspace, tmp_path, monkeypatch):
    ml_root, store = workspace
    record = _cli(store, "register", str(_model_json(tmp_path / "m1.json")), "--name", "demo")
    index = json.loads((store / "index.json").read_text())
    index["models"]["demo"]["checkpoints"][0]["acceptance_required"] = ["ml/inferences/gate.inference.js"]
    (store / "index.json").write_text(json.dumps(index))
    panel = ModelsPanel(REPO, store, confirm=lambda *_: True, ml_root=ml_root)
    panel.select(record["id"])
    assert "Acceptance: ml/inferences/gate.inference.js: not run yet" in panel.details.toPlainText()
    panel.activate_selected()
    assert panel.registry.models[0].active is None and "has not been run on it" in panel.log.toPlainText()
    started = []
    monkeypatch.setattr(panel.job, "start", lambda command, ref, *args, store=None: started.append((command, ref)) or True)
    assert panel.accept_button.isEnabled() and panel.accept_selected() and started == [("accept", record["id"])]
    # The outcome of each job is shown, a failed one as such.
    index["models"]["demo"]["checkpoints"][0]["acceptance"] = {"ml/inferences/gate.inference.js": {"status": "fail", "jobs": []}}
    checkpoint = parse_registry(index).checkpoint(record["id"])
    assert checkpoint.acceptance_summary() == "ml/inferences/gate.inference.js: FAILED"
    panel.shutdown()


@needs_node
@pytest.mark.parametrize("limit, ok", ((1.0, True), (0.01, False)))
def test_an_inference_job_says_when_it_misses_its_limit(tmp_path, limit, ok):
    """Exit 1 is a finished job whose predictions missed maxRmse, not a crash: the dock says which."""
    model = tmp_path / "m.json"
    model.write_text(json.dumps({"input_features": ["a"], "output_features": ["y"]}))
    definition = tmp_path / "probe.inference.js"
    definition.write_text("TRECH_ML.defineInference(" + json.dumps({
        "name": "probe", "output": str(tmp_path / "out"), "models": [{"name": "m", "scale": "nano", "path": str(model)}],
        "rows": [{"inputs": {"a": 1}, "reference": {"y": 1.1}}], "maxRmse": {"y": limit}}) + ");")
    fake = [NODE, str(REPO / "tools/ml/test/fake_trech.cjs")]
    job, results = bridge.ModelJob(REPO), []
    job.finished.connect(lambda *result: results.append(result))
    assert job.start("infer", definition, "--trech", json.dumps(fake), store=tmp_path / "store")
    app = QApplication.instance()
    deadline = time.monotonic() + 15
    while not results and time.monotonic() < deadline:
        app.processEvents()
        time.sleep(0.01)
    assert results and results[0][0] is ok, results
    if not ok:
        assert results[0][1].startswith("missed its error limit: probe: 1 row(s); y RMSE 0.1")
    assert json.loads((tmp_path / "out" / "inference.json").read_text())["status"] == ("pass" if ok else "fail")


def test_harvest_options_show_only_for_harvests_and_reach_the_command(tmp_path, monkeypatch):
    """"Runs at once" and "keep runs of a rebuilt engine" become --jobs and --reuse-engine-change."""
    for name in ("m.model.js", "g.harvest.js"):
        (tmp_path / name).write_text("// draft\n", encoding="utf-8")
    dock = ModelsPanel(repo_root=REPO, ml_root=tmp_path, store=tmp_path / "store")
    started = []
    monkeypatch.setattr(dock.job, "start", lambda command, path, *args, store=None: started.append((command, args)) or True)
    dock.load_definition(tmp_path / "g.harvest.js")
    assert not dock.harvest_jobs.isHidden() and not dock.keep_engine_runs.isHidden()
    assert dock.start_job() and started.pop() == ("harvest", ())
    dock.harvest_jobs.setMaximum(8)
    dock.harvest_jobs.setValue(4)
    dock.keep_engine_runs.setChecked(True)
    assert dock.start_job() and started.pop() == ("harvest", ("--jobs", "4", "--reuse-engine-change"))
    dock.load_definition(tmp_path / "m.model.js")
    assert dock.harvest_jobs.isHidden() and dock.keep_engine_runs.isHidden()
    assert dock.start_job() and started.pop() == ("train", ()), "a model never gets harvest options"


@needs_node
def test_a_harvest_started_with_several_jobs_overlaps_its_runs(tmp_path, monkeypatch):
    """The job surface's --jobs reaches the engine processes: three runs are alive together."""
    fake = [NODE, str(REPO / "tools/ml/test/fake_trech.cjs")]
    (tmp_path / "probe.js").write_text("// scenario stand-in\n")
    gate = tmp_path / "gate"
    gate.mkdir()
    definition = tmp_path / "probe.harvest.js"
    definition.write_text(f'TRECH_ML.defineHarvest({{name: "probe", scenario: {json.dumps(str(tmp_path / "probe.js"))}, '
                          f'output: {json.dumps(str(tmp_path / "runs"))}, seeds: [1, 2, 3]}});', encoding="utf-8")
    monkeypatch.setenv("FAKE_TRECH_BARRIER", f"{gate}|3")
    job = bridge.ModelJob(REPO)
    done = []
    job.finished.connect(lambda ok, summary: done.append((ok, summary)))
    assert job.start("harvest", definition, "--jobs", "3", "--trech", json.dumps(fake), store=tmp_path / "store")
    app = QApplication.instance()
    deadline = time.monotonic() + 15
    while not done and time.monotonic() < deadline:
        app.processEvents()
        time.sleep(0.01)
    assert done and done[0][0] is True, done
    assert max(int(n) for n in (gate / "alive.log").read_text().split()) == 3
    manifest = json.loads((tmp_path / "runs" / "harvest_manifest.json").read_text())
    assert (manifest["status"], manifest["jobs"], manifest["ran"]) == ("complete", 3, 3)


@needs_node
def test_stopping_a_harvest_job_removes_the_unfinished_run_and_keeps_finished_ones(tmp_path, monkeypatch):
    """Stop on a ``trech-ml harvest`` job: the running trech is stopped, its unfinished run removed,
    finished runs kept and the manifest says cancelled."""
    fake = [NODE, str(REPO / "tools/ml/test/fake_trech.cjs")]
    scenario = tmp_path / "probe.js"
    scenario.write_text("// scenario stand-in\n")
    output = tmp_path / "runs"
    definition = tmp_path / "probe.harvest.js"
    definition.write_text(f'TRECH_ML.defineHarvest({{name: "probe", scenario: {json.dumps(str(scenario))}, '
                          f'output: {json.dumps(str(output))}, params: {{a: 1}}, seeds: [1, 2, 3]}});', encoding="utf-8")
    monkeypatch.setenv("FAKE_TRECH_SLEEP_MS", "20000")
    monkeypatch.setenv("FAKE_TRECH_SLEEP_SEED", "2")
    job = bridge.ModelJob(REPO)
    lines, done = [], []
    job.message.connect(lines.append)
    job.finished.connect(lambda ok, summary: done.append((ok, summary)))
    assert job.start("harvest", definition, "--trech", json.dumps(fake), store=tmp_path / "store")
    assert any("runs trech once per grid point" in line for line in lines)
    app = QApplication.instance()
    deadline = time.monotonic() + 15
    while not any("fake trech started" in line for line in lines) and time.monotonic() < deadline:
        app.processEvents()
        time.sleep(0.01)
    assert any("fake trech started" in line for line in lines), lines
    assert any("probe-000 → " in line for line in lines), lines
    job.stop()
    while not done and time.monotonic() < deadline:
        app.processEvents()
        time.sleep(0.01)
    assert done and done[0][0] is False and done[0][1].startswith("cancelled"), done
    assert (output / "probe-000" / "harvest_run.json").is_file()
    assert not (output / "probe-001").exists()
    assert json.loads((output / "harvest_manifest.json").read_text())["status"] == "cancelled"


@needs_node
def test_stop_kills_a_job_that_ignores_sigterm_after_the_grace_period(monkeypatch):
    """The grace period is a timer: a process that ignores SIGTERM is killed when it fires,
    and the event loop runs meanwhile."""
    monkeypatch.setattr(bridge, "STOP_GRACE_MS", 300)
    job = bridge.ModelJob(REPO)
    lines, done = [], []
    job.message.connect(lines.append)
    job.finished.connect(lambda ok, summary: done.append((ok, summary)))
    proc = QProcess(job)
    job.process = proc
    proc.finished.connect(job._finished)
    proc.start(NODE, ["-e", "process.on('SIGTERM', () => {}); console.log('up'); setInterval(() => {}, 1000)"])
    assert proc.waitForStarted(5000) and proc.waitForReadyRead(5000)
    app = QApplication.instance()
    started = time.monotonic()
    job.stop()
    assert time.monotonic() - started < 0.2 and job.is_stopping()
    ticks = 0
    while not done and time.monotonic() - started < 10:
        app.processEvents()
        ticks += 1
        time.sleep(0.01)
    assert done and done[0][0] is False, done
    assert ticks > 10, "the event loop kept running during the grace period"
    assert any("killed it" in line for line in lines), lines
    assert not job.is_running() and not job.is_stopping()


def test_job_events_describe_progress_activation_and_cancel():
    assert bridge.describe_event({"event": "progress", "done": 2, "total": 6, "message": "s: candidate 3 of 6"}) == \
        "[3/6] s: candidate 3 of 6"
    assert bridge.describe_event({"event": "activation", "checkpoint": "m@v2", "activated": False,
                                  "reason": "validation failed (test_accuracy)"}) == \
        "not activated m@v2: validation failed (test_accuracy)"
    assert bridge.describe_event({"event": "cancelled", "message": "job cancelled"}) == "CANCELLED job cancelled"
