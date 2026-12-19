"""The Studio main window: a dockable editor shell wiring the panels to the engine.

Layout (industry-standard editor shape):
    ┌──────────────┬───────────────────────────┬──────────────┐
    │  Outliner    │                           │  Inspector   │
    ├──────────────┤        3D Viewport        ├──────────────┤
    │ Code editor  │        (wgpu)             │              │
    └──────────────┴───────────────────────────┴──────────────┘
    │              Timeline                                    │
    │   Console · Engine trace · Run summary · Emits (tabbed)  │
    └──────────────────────────────────────────────────────────┘

The window owns the engine bridge objects (locator + runner + lab session) and the current
``SceneModel``; panels are pure views/controllers over those.
"""

from __future__ import annotations

from copy import deepcopy
from pathlib import Path
import json
import uuid
from typing import Any, Dict, List, Optional

from PySide6.QtCore import Qt, QTimer
from PySide6.QtGui import QKeySequence
from PySide6.QtWidgets import (
    QDockWidget,
    QFileDialog,
    QLabel,
    QMainWindow,
    QMessageBox,
    QWidget,
)

from ..engine.locator import EngineLocation, locate_engine
from ..engine.outputs import RunResult, load_run_result
from ..engine.parameters import inspect_keeping_valid_overrides, inspect_scenario
from ..engine.chemistry import read_scene, write_scene, stage_scene_parameters
from ..engine.runner import EngineRunner
from ..engine.live_lab import LiveScenarioLab, describe_batch, describe_status
from ..engine.quantum import QuantumReferenceJob, geometry_request
from ..engine.preview import PreviewExport
from ..engine.spectra import SCENARIO as SPECTRUM_SCENARIO, SpectrumTrainingJob
from ..render.playback import build_playback, build_material_frame_playback
from ..render.probability import probability_views, build_probability_playback
from ..render.viewport import create_viewport
from ..scene.loader import placeholder_scene, scene_from_output_dir, scene_from_viz_data
from ..scene.history import SceneHistory
from ..scene.model import SceneModel
from ..scene.dependencies import run_search_dirs
from ..scene.writer import live_config_patch, scene_to_bundle
from ..precision import build_precision_report
from ..settings import StudioSettings
from ..run_summary import (build_run_summary, engine_field_diagnostics, geometry_resolution_marks,
                           recorded_js_engine)
from ..bundle_checks import bundle_check_section, grade_run
from ..cascade import build_scale_ladder
from ..spectra import is_spectrum_mode
from .cascade import ScaleLadderPanel
from .console import Console
from .trace_log import TraceLogPanel
from .emits import EmitInspector
from .js_engines import JsEngineProbe
from .inspector import Inspector
from .outliner import Outliner
from .run_summary import RunSummaryPanel
from .code_editor import CodeEditor
from .scenarios import ScenarioBrowser
from .scenario_options import ScenarioOptions
from .timeline import Timeline
from .adaptive_controls import AdaptiveControls
from .chemistry import ChemistryPanel
from .processes import ProcessesPanel
from .spectra import SpectraPanel
from .model_browser import ModelBrowser
from .models import ModelsPanel


def _scene_bundle(scene: SceneModel, result, config, dependency_dir: str = "scene_deps"):
    """The exportable bundle of ``scene``: its JS plus model files verified by digest.

    Relative model paths are searched from the recorded experiment's directory, Studio's
    working directory and the repository root (provenance does not record the run's cwd).
    """
    search_dirs = run_search_dirs(result.run_start_provenance(),
                                  [Path.cwd(), Path(__file__).resolve().parents[3]])
    return scene_to_bundle(scene, config, artifacts=result.model_artifacts(),
                           search_dirs=search_dirs, dependency_dir=dependency_dir,
                           js_engine=recorded_js_engine(result))


class StudioWindow(QMainWindow):
    def __init__(self, settings: StudioSettings) -> None:
        super().__init__()
        self.settings = settings
        # Options the last re-inspection reset because the new declarations rejected them.
        self.dropped_overrides: list = []
        self.setWindowTitle("TRECH Studio")
        self.resize(1500, 950)

        self._engine: EngineLocation = locate_engine(settings.repo_root, settings.engine_bin)
        self._runner = EngineRunner(self._engine, self)
        # Live scenario lab: Options changes and saved hook edits re-evaluate the running
        # scenario between batches on one Geant4 kernel (engine/live_lab.py).
        self._live_lab = LiveScenarioLab(self._engine, self)
        # Live batches redraw the viewport from the lab's output, at most every 250 ms.
        self._live_refresh = QTimer(self)
        self._live_refresh.setSingleShot(True)
        self._live_refresh.setInterval(250)
        self._live_refresh.timeout.connect(self._refresh_live_view)
        self._live_selection = ("world", "")
        self._live_draft_noted = False
        self._preview_export = PreviewExport(settings.repo_root, self)
        self._scene: SceneModel = placeholder_scene()
        self._scene_is_draft = False
        self._scene_dirty = False
        # Undo/redo of applied Inspector drafts. _scene_saved is the last scene with nothing to
        # export (the loaded scene or the last export), so an undo back to it leaves no draft.
        self._scene_history = SceneHistory()
        self._scene_saved: SceneModel = deepcopy(self._scene)

        # --- central viewport --------------------------------------------------------
        self.viewport = create_viewport(background=settings.background, parent=self)
        self.setCentralWidget(self.viewport)

        # --- docks -------------------------------------------------------------------
        self.scenarios = ScenarioBrowser([settings.examples_root()], self)
        self.outliner = Outliner(self)
        self.inspector = Inspector(self)
        self.scenario_options = ScenarioOptions(self)
        self.adaptive_controls = AdaptiveControls(settings.target_fps, self)
        # The engines probe runs asynchronously so Studio opens at once; Refresh asks again.
        self._js_engine_probe = JsEngineProbe(self)
        self._js_engine_probe.finished.connect(self.adaptive_controls.set_js_engines)
        self.adaptive_controls.js_engines_refresh_requested.connect(self._probe_js_engines)
        if self._engine.available:
            self._probe_js_engines()
        self.chemistry = ChemistryPanel(self)
        self._quantum_job = QuantumReferenceJob(settings.repo_root, self)
        self.spectra = SpectraPanel(self)
        self._spectrum_job = SpectrumTrainingJob(settings.repo_root, self)
        self.models = ModelsPanel(settings.repo_root, settings.model_store, self)
        self.console = Console(self)
        self.trace_log = TraceLogPanel(self)
        self.run_summary = RunSummaryPanel(self)
        self.emit_inspector = EmitInspector(self)
        self.scale_ladder = ScaleLadderPanel(self)
        self.code_editor = CodeEditor(self)
        self.processes = ProcessesPanel(self)
        self.timeline = Timeline(self)
        self.timeline.setMaximumHeight(74)

        scen_dock = self._add_dock("Scenarios", self.scenarios, Qt.LeftDockWidgetArea)
        out_dock = self._add_dock("Outliner", self.outliner, Qt.LeftDockWidgetArea)
        self.tabifyDockWidget(scen_dock, out_dock)
        scen_dock.raise_()
        self._code_dock = self._add_dock("Scenario", self.code_editor, Qt.LeftDockWidgetArea)
        options_dock = self._add_dock("Options", self.scenario_options, Qt.RightDockWidgetArea)
        adaptive_dock = self._add_dock("Precision and resources", self.adaptive_controls, Qt.RightDockWidgetArea)
        self.tabifyDockWidget(options_dock, adaptive_dock)
        self._chemistry_dock = self._add_dock("Chemistry", self.chemistry, Qt.RightDockWidgetArea)
        self.tabifyDockWidget(options_dock, self._chemistry_dock)
        # Spectrum-prediction extension: hidden unless a scenario declares it (studio_mode).
        self._spectra_dock = self._add_dock("Spectra", self.spectra, Qt.RightDockWidgetArea)
        self.tabifyDockWidget(options_dock, self._spectra_dock)
        self._spectra_dock.setVisible(False)
        self._models_dock = self._add_dock("Models", self.models, Qt.RightDockWidgetArea)
        self.tabifyDockWidget(options_dock, self._models_dock)
        options_dock.raise_()
        inspector_dock = self._add_dock("Inspector", self.inspector, Qt.RightDockWidgetArea)
        self.splitDockWidget(options_dock, inspector_dock, Qt.Vertical)
        timeline_dock = self._add_dock("Timeline", self.timeline, Qt.BottomDockWidgetArea)
        console_dock = self._add_dock("Console", self.console, Qt.BottomDockWidgetArea)
        self._console_dock = console_dock
        self.splitDockWidget(timeline_dock, console_dock, Qt.Vertical)
        trace_dock = self._add_dock("Engine trace", self.trace_log, Qt.BottomDockWidgetArea)
        self._trace_dock = trace_dock
        summary_dock = self._add_dock("Run summary", self.run_summary, Qt.BottomDockWidgetArea)
        emits_dock = self._add_dock("Emits", self.emit_inspector, Qt.BottomDockWidgetArea)
        ladder_dock = self._add_dock("Scale ladder", self.scale_ladder, Qt.BottomDockWidgetArea)
        processes_dock = self._add_dock("Processes", self.processes, Qt.BottomDockWidgetArea)
        self._script_docks = {"options": options_dock, "scenario": self._code_dock,
                              "processes": processes_dock, "emits": emits_dock,
                              "scale_ladder": ladder_dock}
        self.tabifyDockWidget(console_dock, trace_dock)
        self.tabifyDockWidget(trace_dock, summary_dock)
        self.tabifyDockWidget(summary_dock, emits_dock)
        self.tabifyDockWidget(emits_dock, ladder_dock)
        self.tabifyDockWidget(ladder_dock, processes_dock)
        self._processes_dock = processes_dock
        self._options_dock = options_dock
        console_dock.raise_()
        self._summary_dock = summary_dock

        self._build_menu()
        self._wire_signals()
        self._apply_render_budget()
        self._apply_scene(self._scene)
        self._announce_engine()
        QTimer.singleShot(0, self._balance_docks)

    def _balance_docks(self):
        # Leave room for the viewport instead of accepting large hidden-panel hints.
        self.resizeDocks([self._code_dock, self._options_dock], [320, 350], Qt.Horizontal)
        self.resizeDocks([self._console_dock], [180], Qt.Vertical)

    # --- assembly ----------------------------------------------------------------------

    def _add_dock(self, title: str, widget: QWidget, area: Qt.DockWidgetArea) -> QDockWidget:
        dock = QDockWidget(title, self)
        dock.setObjectName(f"dock_{title.lower()}")
        dock.setWidget(widget)
        dock.setAllowedAreas(Qt.AllDockWidgetAreas)
        self.addDockWidget(area, dock)
        return dock

    def _build_menu(self) -> None:
        bar = self.menuBar()
        file_menu = bar.addMenu("&File")
        file_menu.addAction("Open scenario…", self._pick_scenario)
        file_menu.addAction("Open run output…", self._pick_output_dir)
        file_menu.addSeparator()
        file_menu.addAction("Save scenario", self._save_scenario)
        file_menu.addAction("Export scene scenario…", self._export_scene_scenario)
        file_menu.addSeparator()
        file_menu.addAction("Quit", self.close)

        edit_menu = bar.addMenu("&Edit")
        # Window-wide shortcuts; a focused text editor keeps Ctrl+Z for its own text history.
        self._undo_scene_action = edit_menu.addAction("Undo scene edit", self.undo_scene_edit)
        self._undo_scene_action.setShortcut(QKeySequence.Undo)
        self._redo_scene_action = edit_menu.addAction("Redo scene edit", self.redo_scene_edit)
        self._redo_scene_action.setShortcut(QKeySequence.Redo)
        self._sync_scene_history_actions()

        run_menu = bar.addMenu("&Run")
        run_menu.addAction("Run scenario ▶", self._run_scenario)
        run_menu.addAction("Stop", self._runner.stop)
        run_menu.addSeparator()
        run_menu.addAction("Start live lab ▶", self._start_live_lab)
        run_menu.addAction("Live lab: run batch", self._live_lab.batch)
        self._live_continuous_action = run_menu.addAction("Live lab: run continuously")
        self._live_continuous_action.setCheckable(True)
        self._live_continuous_action.toggled.connect(self._live_lab.set_continuous)
        run_menu.addAction("Stop live lab", self._live_lab.stop)
        preview_menu = bar.addMenu("&Preview")
        preview_menu.addAction("Export image…", lambda: self._export_preview(False))
        preview_menu.addAction("Export animation (GIF + MP4)…", lambda: self._export_preview(True))
        preview_menu.addAction("Cancel export", self._preview_export.stop)
        chemistry_menu = bar.addMenu("&Chemistry")
        chemistry_menu.addAction("Open chemistry workspace", self._open_chemistry)
        chemistry_menu.addAction("Run chemistry experiment ▶", self._run_chemistry)
        chemistry_menu.addAction("Atomic core/valence reference (Ne)", lambda: self.open_scenario(self.settings.examples_dir()/"chemistry_atomic_levels_reference"/"chemistry_atomic_levels_reference.js"))
        spectra_menu = bar.addMenu("&Spectra")
        spectra_menu.addAction("Open spectrum prediction workspace", self._open_spectra)
        spectra_menu.addAction("Run spectrum prediction ▶", self._run_spectra)
        spectra_menu.addAction("Train spectrum models (JS pipeline)", lambda: self._train_spectra(True, True))
        models_menu = bar.addMenu("&Models")
        models_menu.addAction("Open model definitions and checkpoints", self._open_models)
        models_menu.addAction("Browse all models (architectures and contexts)…", self._open_model_browser)
        models_menu.addAction("New model definition…", lambda: self._open_models() and self.models.create_definition("model"))
        models_menu.addAction("New structure search…", lambda: self._open_models() and self.models.create_definition("search"))
        models_menu.addAction("Free checkpoint disk space…", lambda: self._open_models() and self.models.open_prune())

    def _wire_signals(self) -> None:
        self.chemistry.open_requested.connect(self._open_chemistry)
        self.chemistry.run_requested.connect(self._run_chemistry)
        self.chemistry.scaffold_requested.connect(self._load_chemistry_scaffold)
        self.chemistry.import_requested.connect(self._import_chemistry_scene)
        self.chemistry.export_requested.connect(self._export_chemistry_scene)
        self.chemistry.view_requested.connect(self._set_probability_view)
        self.chemistry.field_explorer.display_changed.connect(self._set_density_display)
        self.chemistry.quantum_requested.connect(self._calculate_quantum_reference)
        self._quantum_job.message.connect(self.console.log_info)
        self.spectra.open_requested.connect(self._open_spectra)
        self.spectra.run_requested.connect(self._run_spectra)
        self.spectra.train_requested.connect(self._train_spectra)
        self.spectra.use_run_requested.connect(self._use_spectrum_run)
        self._spectrum_job.message.connect(self.spectra.training_message)
        self._spectrum_job.finished.connect(self.spectra.training_finished)
        self._spectrum_job.failed.connect(self.spectra.training_failed)
        self._spectrum_job.failed.connect(self.console.log_stderr)
        self._quantum_job.finished.connect(self._quantum_reference_ready)
        self.models.status_message.connect(self.console.log_info)
        self.models.scenario_source = lambda: (self.code_editor.current_path(), self.code_editor.text())
        self.models.insert_snippet_requested.connect(self._insert_model_entry)
        self.models.registry_changed.connect(self._refresh_model_artifacts)
        self._quantum_job.failed.connect(self._quantum_reference_failed)
        self.adaptive_controls.render_changed.connect(self._apply_render_budget)
        if hasattr(self.viewport, "precision_changed"):
            self.viewport.precision_changed.connect(self.adaptive_controls.show_precision)
        self.outliner.node_selected.connect(self.inspector.show_node)
        self.inspector.edit_requested.connect(self._apply_scene_edit)
        self.code_editor.run_requested.connect(self._run_scenario)
        self.code_editor.save_requested.connect(self._save_scenario)
        self.processes.streams.currentIndexChanged.connect(self._select_recorded_stream)
        self.scenarios.scenario_activated.connect(self._open_scenario_from_browser)
        self.timeline.cursor_changed.connect(self.viewport.set_playback_time)
        self.timeline.cursor_changed.connect(self.processes.set_cursor)
        self._preview_export.message.connect(self.console.log_info)
        self._preview_export.failed.connect(self.console.log_stderr)
        self._preview_export.finished.connect(lambda prefix: self.console.log_info(f"Preview saved: {prefix} (.png / .gif / .mp4 / .json as available)"))
        self.timeline.cursor_changed.connect(self.chemistry.probability_details.set_cursor)
        self.timeline.cursor_changed.connect(self.chemistry.field_explorer.set_cursor)
        self.timeline.cursor_changed.connect(self.chemistry.electron_levels.set_cursor)
        # The emit inspector jumps the shared cursor; the timeline stays the only clock.
        self.emit_inspector.cursor_requested.connect(self._jump_to_emit_time)
        self.trace_log.emit_requested.connect(self._show_trace_emits)

        self._runner.started.connect(lambda: self.console.log_info("run started"))
        self._runner.stdout_line.connect(self.console.log_stdout)
        self._runner.stderr_line.connect(self.console.log_stderr)
        self._runner.finished.connect(self._on_run_finished)
        self._runner.failed.connect(lambda msg: self.console.log_stderr(f"run failed: {msg}"))
        self._runner.finished.connect(lambda _code, _out: self.trace_log.finish())
        self._live_lab.stopped.connect(lambda _code: self.trace_log.finish())
        self._live_lab.info.connect(self.console.log_info)
        self._live_lab.error.connect(lambda msg: self.console.log_stderr(f"live lab: {msg}"))
        self._live_lab.batch_finished.connect(lambda result: self.console.log_info(describe_batch(result)))
        self._live_lab.batch_finished.connect(self._on_live_batch)
        self._live_status = QLabel(describe_status(self._live_lab.status()))
        self._live_status.setObjectName("liveLabStatus")
        self._live_status.setVisible(False)
        self.statusBar().addPermanentWidget(self._live_status)
        self._live_lab.status_changed.connect(self._show_live_status)
        self.scenario_options.values_changed.connect(self._live_lab.values_changed)

    def _announce_engine(self) -> None:
        if self._engine.available:
            self.console.log_info(f"engine: {self._engine.describe()}")
        else:
            self.console.log_stderr(f"engine: {self._engine.describe()}")
        fallback_reason = getattr(self.viewport, "fallback_reason", "")
        if fallback_reason:
            self.console.log_stderr(f"3D viewport running in fallback mode. {fallback_reason}")
        self.statusBar().showMessage(
            f"engine {'ready' if self._engine.available else 'missing'} · "
            f"viewport {'fallback' if fallback_reason else 'wgpu'}"
        )

    # --- scene / run flow --------------------------------------------------------------

    def _apply_scene(self, scene: SceneModel) -> None:
        self._scene_is_draft = False
        self._scene_dirty = False
        self._scene = scene
        self._scene_saved = deepcopy(scene)
        self._scene_history.clear()
        self._sync_scene_history_actions()
        self.inspector.set_editing(False, "Load an exportable transport run to edit its scene.")
        self.inspector.set_field_diagnostics(None)
        self.outliner.set_scene(scene)
        self.inspector.set_scene(scene)
        self.inspector.set_precision(None)
        if hasattr(self.viewport, "set_scene"):
            self.viewport.set_scene(scene)

    def _live_output_loaded(self) -> bool:
        """The loaded run is the active live lab's output: Inspector edits become patches."""
        lab = getattr(self, "_live_lab", None)
        loaded = getattr(self, "_loaded_output_dir", None)
        return bool(lab is not None and lab.is_active() and lab.output_dir is not None and loaded is not None
                    and Path(loaded).resolve() == Path(lab.output_dir).resolve())

    def _configure_scene_editing(self) -> None:
        result = getattr(self, "_loaded_run", None)
        if self._live_output_loaded() and result is not None:
            try:
                live_config_patch(self._scene, result.recorded_config())
            except ValueError as exc:
                self.inspector.set_editing(False, str(exc))
            else:
                self.inspector.set_editing(True, draft=self._scene_is_draft, config=result.recorded_config())
            return
        try:
            if (result is None or result.recorded_config() is None or result.viz_scene_path is None
                    or self._scene.source_path is None
                    or Path(self._scene.source_path).resolve() != result.viz_scene_path.resolve()):
                raise ValueError("Load a transport run with its full recorded config to edit the scene.")
            _scene_bundle(self._scene, result, result.recorded_config())
        except ValueError as exc:
            self.inspector.set_editing(False, str(exc))
        else:
            self.inspector.set_editing(True, draft=self._scene_is_draft, config=result.recorded_config())

    def _apply_scene_edit(self, candidate: SceneModel, kind: str, name: str) -> None:
        if self._live_output_loaded():
            self._apply_live_scene_edit(candidate, kind, name)
            return
        result = getattr(self, "_loaded_run", None)
        try:
            if result is None:
                raise ValueError("Load a transport run before editing its scene")
            _scene_bundle(candidate, result, result.recorded_config())
        except ValueError as exc:
            self.inspector.show_edit_error(str(exc))
            return
        if candidate == self._scene:
            self.inspector.show_edit_error("No scene fields changed.")
            return
        before_selection = (kind, name) if kind != "volume" or self._scene.volume_by_name(name) else ("world", "")
        if kind == "beam":
            # An unnamed single beam is selected by its particle label, which may have changed.
            old_index = next(i for i, b in enumerate(self._scene.beams) if (b.name or b.particle) == name)
            beam = candidate.beams[old_index]
            name = beam.name or beam.particle
        label = {"world": "world", "beam": f"beam {name}"}.get(kind, f"{kind} {name}")
        self._scene_history.record(self._scene, before_selection, candidate, (kind, name), label)
        self._install_scene_draft(candidate, kind, name, result)
        self.console.log_info("Applied scene draft. Recorded playback hidden; source files and active jobs are unchanged.")

    def _apply_live_scene_edit(self, candidate: SceneModel, kind: str, name: str) -> None:
        """An Inspector edit of the live lab's output: send it as a config patch.

        The edited scene shows at once as a draft; the next batch's output replaces it with
        what the engine built (a kernel-bound edit restarts the lab first).
        """
        result = self._loaded_run
        if candidate == self._scene:
            self.inspector.show_edit_error("No scene fields changed.")
            return
        try:
            patch = live_config_patch(candidate, result.recorded_config())
        except ValueError as exc:
            self.inspector.show_edit_error(str(exc))
            return
        if not patch:
            self.inspector.show_edit_error("No config fields changed.")
            return
        if kind == "beam":
            old_index = next(i for i, b in enumerate(self._scene.beams) if (b.name or b.particle) == name)
            beam = candidate.beams[old_index]
            name = beam.name or beam.particle
        if not self._live_lab.patch(patch):
            self.inspector.show_edit_error("The live lab did not accept the patch; is it still running?")
            return
        self._live_selection = (kind, name)
        self._install_scene_draft(candidate, kind, name, result)
        self.statusBar().showMessage("Sent to the live lab; the next batch redraws this scene.")

    def _on_live_batch(self, result: dict) -> None:
        if result.get("viz_scene") and not self._live_refresh.isActive():
            self._live_refresh.start()

    def _refresh_live_view(self) -> None:
        """Show the live lab's latest batch: its scene, trajectories and results."""
        out = self._live_lab.output_dir
        if out is None or not (Path(out) / "trech_viz_scene.json").is_file():
            return
        if getattr(self, "_scene_dirty", False) and not self._live_output_loaded():
            if not self._live_draft_noted:
                self.console.log_info("live lab batches are not shown while another scene draft is open; "
                                      "export or discard it to follow the lab")
                self._live_draft_noted = True
            return
        kind, name = self._live_selection
        self.open_output_dir(Path(out), live=True)
        if self._node_exists(self._scene, kind, name):
            self.inspector.show_node(kind, name)
            self.outliner.select_node(kind, name)

    def _show_live_status(self, status: dict) -> None:
        self._live_status.setText(describe_status(status))
        self._live_status.setVisible(status.get("state") != "stopped" or bool(status.get("restarts")))
        if status.get("state") == "stopped" and self._live_continuous_action.isChecked():
            self._live_continuous_action.setChecked(False)

    def _node_exists(self, scene: SceneModel, kind: str, name: str) -> bool:
        if kind == "world":
            return True
        if kind == "volume":
            return scene.volume_by_name(name) is not None
        if kind == "beam":
            return any((b.name or b.particle) == name for b in scene.beams)
        if kind == "material":
            return scene.material_by_name(name) is not None
        return False

    def _install_scene_draft(self, candidate: SceneModel, kind: str, name: str, result) -> None:
        """Show ``candidate`` as the current draft and select ``kind``/``name`` (or the world)."""
        if not self._node_exists(candidate, kind, name):
            kind, name = "world", ""
        self._scene = candidate
        self._scene_is_draft = True
        self._scene_dirty = candidate != self._scene_saved
        # Results belong to the recorded geometry. Do not overlay them on an authored draft.
        self.processes.set_streams([])
        self.processes.set_recipe_reports([])
        self.processes.set_playback(None)
        self.viewport.set_playback(None)
        self.timeline.set_playback(None)
        self.emit_inspector.set_playback(None)
        self.chemistry.probability_details.set_playback(None)
        self.chemistry.field_explorer.set_playback(None)
        self.chemistry.electron_levels.set_playback(None)
        self.outliner.set_scene(candidate)
        self.inspector.set_scene(candidate)
        self.inspector.set_precision(None)
        self.inspector.set_editing(True, draft=True, config=result.recorded_config())
        self.inspector.show_node(kind, name)
        self.outliner.select_node(kind, name)
        self.viewport.set_scene(candidate)
        self._sync_scene_history_actions()
        self.statusBar().showMessage("Scene draft — export scene scenario to save; no simulation results for these edits.")

    def _sync_scene_history_actions(self) -> None:
        history = self._scene_history
        undo = getattr(self, "_undo_scene_action", None)
        redo = getattr(self, "_redo_scene_action", None)
        if undo is not None:
            undo.setEnabled(history.can_undo)
            undo.setText(f"Undo scene edit ({history.undo_label})" if history.can_undo else "Undo scene edit")
        if redo is not None:
            redo.setEnabled(history.can_redo)
            redo.setText(f"Redo scene edit ({history.redo_label})" if history.can_redo else "Redo scene edit")

    def _restore_scene_state(self, state, verb: str) -> bool:
        result = getattr(self, "_loaded_run", None)
        if state is None or result is None:
            return False
        kind, name = state.selection
        self._install_scene_draft(state.scene, kind, name, result)
        saved = "" if self._scene_dirty else " Scene matches the last saved state; reload the run to restore playback."
        self.console.log_info(f"{verb} scene draft.{saved}")
        return True

    def undo_scene_edit(self) -> bool:
        """Restore the scene before the last applied Inspector edit. Physics and sources are untouched."""
        return self._restore_scene_state(self._scene_history.undo(), "Undid")

    def redo_scene_edit(self) -> bool:
        """Re-apply the last undone Inspector edit."""
        return self._restore_scene_state(self._scene_history.redo(), "Redid")

    def _resolve_scene_draft(self) -> bool:
        if not getattr(self, "_scene_dirty", False):
            return True
        prompt = QMessageBox(self)
        prompt.setWindowTitle("Unsaved scene draft")
        prompt.setText("Export scene changes before replacing this scene?")
        prompt.setInformativeText("Save exports a separate scenario. Discard leaves the recorded run and source files unchanged.")
        prompt.setStandardButtons(QMessageBox.Save | QMessageBox.Discard | QMessageBox.Cancel)
        prompt.setDefaultButton(QMessageBox.Cancel)
        choice = prompt.exec()
        if choice == QMessageBox.Save:
            return bool(self._export_scene_scenario())
        if choice == QMessageBox.Discard:
            restored = scene_from_viz_data(self._scene.raw)
            restored.source_path = self._scene.source_path
            self._apply_scene(restored)
            self._configure_scene_editing()
            self.statusBar().showMessage("Scene draft discarded. Reload the recorded run to restore playback.")
            return True
        return False

    def _clear_playback(self) -> None:
        self._loaded_run = None
        self._sync_model_browser()
        self.inspector.set_editing(False, "Load an exportable transport run to edit its scene.")
        self.processes.set_streams([])
        self.processes.set_recipe_reports([])
        self.processes.set_playback(None)
        self.viewport.set_playback(None)
        self.timeline.set_playback(None)
        self.emit_inspector.set_playback(None)

    def _probe_js_engines(self) -> None:
        self.adaptive_controls.set_js_engines_probing()
        self._js_engine_probe.start(self._engine)

    def _show_trace_emits(self, hook: str, event: int) -> None:
        """Open the Emits tab at what the selected trace record's hook invocation emitted, and move
        the timeline to that emit's frame when the timeline is playing its tag."""
        if self.emit_inspector.select_emit(hook, event):
            self._script_docks["emits"].raise_()
            frame_time = self.emit_inspector.selected_timeline_time()
            if frame_time is not None:
                self._jump_to_emit_time(frame_time)
        else:
            where = f"in event {event}" if event >= 0 else "outside events"
            self.console.log_info(f"trace: {hook} wrote no emit {where} of the loaded run")

    def _jump_to_emit_time(self, t: float) -> None:
        if not self.timeline.set_cursor(t):
            self.console.log_stderr(
                f"timeline: {t:g} is outside this run's playable span — cursor unchanged"
            )

    def _export_scene_scenario(self) -> bool:
        result = getattr(self, "_loaded_run", None)
        try:
            if (result is None or result.viz_scene_path is None or self._scene.source_path is None
                    or Path(self._scene.source_path).resolve() != result.viz_scene_path.resolve()):
                raise ValueError("Load a transport run with a recorded scene and provenance config first")
            config = result.recorded_config()
            if config is None:
                raise ValueError("This run has no valid recorded config; the scene alone is incomplete")
            # Validate (and locate every dependency by its recorded digest) before asking where.
            _scene_bundle(self._scene, result, config)
        except ValueError as exc:
            QMessageBox.warning(self, "Cannot export scene scenario", str(exc))
            return False
        path, _ = QFileDialog.getSaveFileName(
            self, "Export transport scene scenario", str(self.settings.output_root / "scene.js"),
            "JavaScript scenario (*.js)")
        if not path:
            return False
        target = Path(path).resolve()
        if target in self.code_editor.source_paths():
            QMessageBox.warning(self, "Cannot export scene scenario",
                                "Choose a new file; use Save scenario for the open source workspace")
            return False
        try:
            # Each export gets its own dependency folder, so several drafts can share a directory.
            bundle = _scene_bundle(self._scene, result, config, f"{target.stem}_deps")
            copies = []
            for relative, source_file in bundle.files.items():
                destination = target.parent / relative
                data = source_file.read_bytes()
                if destination.exists() and destination.read_bytes() != data:
                    raise ValueError(f"{destination} already exists with different content; "
                                     "choose another file name or folder")
                copies.append((destination, data))
            for destination, data in copies:
                destination.parent.mkdir(parents=True, exist_ok=True)
                destination.write_bytes(data)
            target.write_text(bundle.source, encoding="utf-8")
        except (OSError, ValueError) as exc:
            QMessageBox.warning(self, "Cannot export scene scenario", str(exc))
            return False
        self._scene_dirty = False
        self._scene_saved = deepcopy(self._scene)
        packaged = f" with {len(bundle.files)} model file(s) in {target.stem}_deps/" if bundle.files else ""
        self.console.log_info(f"Exported transport scene draft: {target}{packaged}")
        return True

    def _bundle_declarations(self, scenario: Path, parameter_args: List[str]) -> Dict[str, Any]:
        """The scenario's declared validation, read through the engine's own loader."""
        return inspect_scenario(self._engine, scenario, parameter_args=parameter_args).validation

    def open_output_dir(self, output_dir: Path, live: bool = False) -> None:
        """Load a run's output. ``live``: the live lab's latest batch, whose scene replaces a
        draft that was already sent to it as a patch (no prompt), and whose bundle checks
        (they re-inspect the scenario) are left for an explicit open."""
        output_dir = Path(output_dir)
        scene = scene_from_output_dir(output_dir)
        if scene is None:
            self.console.log_stderr(f"no trech_viz_scene.json in {output_dir}; current run remains open")
            return
        result = load_run_result(output_dir)
        if not live and not self._resolve_scene_draft():
            return
        self._apply_scene(scene)
        self._loaded_run = result
        self._sync_model_browser()
        self._loaded_output_dir = output_dir
        # An opened run's engine trace (a run still being followed keeps its live feed).
        trace_file = self.trace_log.trace_path(output_dir)
        if trace_file.exists() and not self.trace_log.is_following():
            self.trace_log.load_file(trace_file)
        self.outliner.set_resolution_marks(geometry_resolution_marks(result))
        self.inspector.set_field_diagnostics(engine_field_diagnostics(result))
        self._configure_scene_editing()
        self.processes.set_streams(result.emits)
        self.processes.set_recipe_reports(result.emits, result.recorded_config())
        summary = build_run_summary(result, self.models.registry)
        if not summary.is_empty and not live:
            inspect = self._bundle_declarations if self._engine.available else None
            summary.sections.append(bundle_check_section(grade_run(result, inspect, self.settings.repo_root)))
        self.run_summary.show_summary(summary)
        self.emit_inspector.set_run(result)
        self.scale_ladder.show_ladder(build_scale_ladder(result, str(output_dir)))
        self.chemistry.show_run(result)
        if any(e.tag == "chemistry_state" for e in result.emits):
            self._chemistry_dock.raise_()
        if not self.spectra.show_run(result).is_empty:
            self._spectra_dock.setVisible(True)
            self._spectra_dock.raise_()

        # Build the animation preview (trajectories, or a particle family like fluid_frame) and
        # hand it to the viewport + timeline. Everything here is engine output on the engine clock.
        tracks, segments = self.adaptive_controls.render_budget().trajectory_limits()
        playback = build_playback(result.iter_trajectories(limit=tracks), result.emits, max_segments=segments)
        views = probability_views(result.emits)
        default_view = next((key for key, _ in views if key.startswith("density:")), "structure")
        self.chemistry.set_views(views, default_view)
        self.chemistry.probability_details.set_playback(playback)
        self.chemistry.field_explorer.set_playback(playback)
        self.chemistry.electron_levels.set_playback(playback)
        self.processes.set_playback(playback)
        self.viewport.set_playback(playback)
        self._set_density_display(self.chemistry.field_explorer.display)
        self.timeline.set_playback(playback)
        self.emit_inspector.set_playback(playback)
        precision = build_precision_report(
            result, playback, scene=self._scene,
            output_px=(max(1, self.viewport.width()), max(1, self.viewport.height())),
            supersample=1, purpose="preview",
        )
        self.inspector.set_precision(precision)
        self.console.log_info(precision.preview_summary())
        self.statusBar().showMessage(precision.preview_summary())
        if not playback.is_empty:
            self.console.log_info(f"timeline: {playback.label} ({playback.kind})")
        else:
            self.console.log_info("timeline: no trajectories or playable frames in this run")

    def _select_recorded_stream(self, index) -> None:
        if getattr(self, "_scene_is_draft", False):
            return
        result = getattr(self, "_loaded_run", None)
        if result is None:
            return
        stream = self.processes.streams.itemData(index)
        tracks, segments = self.adaptive_controls.render_budget().trajectory_limits()
        playback = (build_material_frame_playback(result.emits, stream_name=stream) if stream is not None
                    else build_playback(result.iter_trajectories(limit=tracks), result.emits, max_segments=segments))
        self.viewport.set_playback(playback)
        self.processes.set_playback(playback)
        self.timeline.set_playback(playback)
        self.emit_inspector.set_playback(playback)
        self.chemistry.probability_details.set_playback(playback)
        self.chemistry.field_explorer.set_playback(playback)
        self.chemistry.electron_levels.set_playback(playback)
        report = build_precision_report(result, playback, scene=self._scene,
            output_px=(max(1, self.viewport.width()), max(1, self.viewport.height())), supersample=1, purpose="preview")
        self.inspector.set_precision(report)
        self.statusBar().showMessage(report.preview_summary())

    def _export_preview(self, video) -> None:
        if getattr(self, "_scene_is_draft", False):
            self.console.log_stderr("Scene drafts have no recorded results. Export the scene scenario and run it before capturing a preview.")
            return
        if getattr(self, "_loaded_run", None) is None:
            self.console.log_stderr("Open or run an experiment before exporting a preview.")
            return
        directory = QFileDialog.getExistingDirectory(self, "Export Studio preview", str(self.settings.output_root))
        if directory:
            prefix = Path(directory) / ("preview_" + uuid.uuid4().hex[:8])
            self._preview_export.start(self._loaded_output_dir, prefix, video=video,
                                       stream=self.processes.streams.currentData(),
                                       render_budget=self.adaptive_controls.render_budget())

    def _resolve_unsaved_sources(self) -> bool:
        if not self._resolve_scene_draft():
            return False
        paths = self.code_editor.dirty_paths()
        if not paths:
            return True
        prompt = QMessageBox(self)
        prompt.setWindowTitle("Unsaved source changes")
        prompt.setText("Save source changes before leaving this scenario?")
        prompt.setInformativeText(f"{len(paths)} changed source file(s). Discard leaves their files unchanged.")
        prompt.setDetailedText("\n".join(str(path) for path in paths))
        prompt.setStandardButtons(QMessageBox.Save | QMessageBox.Discard | QMessageBox.Cancel)
        prompt.setDefaultButton(QMessageBox.Cancel)
        choice = prompt.exec()
        if choice == QMessageBox.Save:
            try:
                self.code_editor.save()
            except (OSError, UnicodeError) as exc:
                self.console.log_stderr(f"Could not save source: {exc}")
                QMessageBox.warning(self, "Source changes were not saved", str(exc))
                return False
            return True
        return choice == QMessageBox.Discard

    def open_scenario(self, path: Path) -> bool:
        path = Path(path)
        if path.suffix.lower() == ".json":
            try:
                scene = read_scene(path)
            except (OSError, ValueError):
                pass
            else:
                if not self._open_chemistry():
                    return False
                self.chemistry.set_scene_document(scene)
                return True
        if not self._resolve_unsaved_sources():
            return False
        try:
            self.code_editor.load_file(path)
        except (OSError, UnicodeError) as exc:
            self.console.log_stderr(f"Could not open scenario: {exc}")
            return False
        self.chemistry.set_active(False)
        self._refresh_scenario_parameters(path, preserve_values=False)
        return True

    def _open_chemistry(self) -> bool:
        if not self.open_scenario(self.settings.examples_dir() / "chemistry_mode" / "chemistry_mode.js"):
            return False
        self._clear_playback()
        self._chemistry_dock.raise_()

        self.resizeDocks([self._code_dock, self._chemistry_dock], [320, 430], Qt.Horizontal)
        self.resizeDocks([self._console_dock], [140], Qt.Vertical)
        return True

    # --- spectrum-prediction extension -------------------------------------------------
    def _refresh_model_artifacts(self, registry) -> bool:
        """Re-link the loaded run's Model artifacts rows to the changed store, keeping every
        other section (the bundle checks are not re-graded) and the panel's collapse/filter."""
        result = getattr(self, "_loaded_run", None)
        current = self.run_summary.summary() if hasattr(self, "run_summary") else None
        if result is None or current is None:
            return False
        fresh = build_run_summary(result, registry).section("Model artifacts")
        if fresh is None or not current.replace_section(fresh):
            return False
        self.run_summary.show_summary(current)
        return True

    def _insert_model_entry(self, snippet: str, include: str) -> None:
        inserted, message = self.code_editor.insert_model_entry(snippet, include or None)
        (self.console.log_info if inserted else self.console.log_stderr)(f"modelEntry: {message}")
        if inserted:
            self._code_dock.setVisible(True)
            self._code_dock.raise_()
            self.code_editor.editor.setFocus()

    def _open_models(self) -> bool:
        self._models_dock.setVisible(True)
        self._models_dock.raise_()
        return True

    def _open_model_browser(self) -> ModelBrowser:
        browser = getattr(self, "_model_browser", None)
        if browser is None:
            browser = ModelBrowser(self.settings.repo_root, self.settings.model_store, self)
            self._model_browser = browser
        else:
            browser.refresh()
        self._sync_model_browser()
        browser.show()
        browser.raise_()
        return browser

    def _sync_model_browser(self) -> None:
        browser = getattr(self, "_model_browser", None)
        if browser is None:
            return
        result = getattr(self, "_loaded_run", None)
        browser.set_run_manifest(result.model_artifacts() if result is not None else None)

    def _spectrum_scenario(self) -> Path:
        return self.settings.repo_root / SPECTRUM_SCENARIO

    def _open_spectra(self) -> bool:
        path = self._spectrum_scenario()
        if not self.open_scenario(path):
            return False
        # Activate the scenario's UI extension mode, then re-inspect so the engine declares it.
        if not self.scenario_options.set_value("studio_mode", True):
            self.spectra.status.setText("This scenario does not declare studio_mode; the Spectra extension stays off.")
            return False
        self._refresh_scenario_parameters(path, preserve_values=True)
        self._clear_playback()
        self._spectra_dock.setVisible(True)
        self._spectra_dock.raise_()
        return True

    def _run_spectra(self) -> None:
        experiment = self.code_editor.scenario_path()
        if experiment is None or experiment.resolve() != self._spectrum_scenario().resolve():
            if not self._open_spectra():
                return
        self._run_scenario()

    def _train_spectra(self, offline: bool, family_cv: bool) -> None:
        out_dir = self.settings.output_root / f"spectrum_training_{uuid.uuid4().hex[:8]}"
        if self._spectrum_job.start(out_dir, offline=offline, family_cv=family_cv):
            self.spectra.training_started()
            self._spectra_dock.setVisible(True)
            self.spectra.tabs.setCurrentIndex(2)

    def _use_spectrum_run(self, data_dir: str) -> None:
        required = ("dataset.json", "report.json", "models/spectrum_atomic.json", "models/spectrum_molecular.json")
        missing = [name for name in required if not (Path(data_dir) / name).is_file()]
        if missing:
            self.spectra.status.setText(f"{data_dir} is not a complete spectrum run (missing {', '.join(missing)}); data_dir unchanged.")
            return
        # Keep the user's selections when the scenario is already open; reopening resets them.
        experiment = self.code_editor.scenario_path()
        already_open = (experiment is not None and experiment.resolve() == self._spectrum_scenario().resolve()
                        and self.scenario_options.values().get("studio_mode") is True)
        if not already_open and not self._open_spectra():
            return
        if self.scenario_options.set_value("data_dir", data_dir):
            # The molecule/element choices come from the dataset: re-inspect, keeping only the
            # selections the new dataset still offers.
            if not self._refresh_scenario_parameters(self._spectrum_scenario(), preserve_values=True,
                                                     pinned=("data_dir",)):
                self.spectra.status.setText(f"data_dir = {data_dir} was rejected by the scenario; see the console.")
                return
            reset = "".join(f" {d.id} {d.value} is not in the new dataset; reset to "
                            f"{json.dumps(self.scenario_options.values().get(d.id))}."
                            for d in self.dropped_overrides)
            self.spectra.status.setText(f"data_dir = {data_dir}.{reset} Run prediction to evaluate the trained models through TRECH.")

    def _set_density_display(self, display):
        if hasattr(self.viewport, "set_density_display"):
            self.viewport.set_density_display(display)

    def _set_probability_view(self, view: str) -> None:
        if getattr(self, "_scene_is_draft", False):
            return
        result = getattr(self, "_loaded_run", None)
        if result is None:
            return
        previous = self.timeline._playback
        previous_cursor = self.timeline.cursor_time()
        playback = build_probability_playback(result.emits, view)
        if playback.is_empty and view == "structure":
            playback = build_playback([], result.emits)
        if playback.is_empty:
            self.chemistry.status.setText("No recorded frames for this view.")
            return
        self.processes.set_playback(playback)
        self.viewport.set_playback(playback)
        self.chemistry.probability_details.set_playback(playback)
        self.chemistry.field_explorer.set_playback(playback)
        self.chemistry.electron_levels.set_playback(playback)
        self.timeline.set_playback(playback)
        if previous is not None and previous.unit == playback.unit:
            self.timeline.set_cursor(previous_cursor)
        self.emit_inspector.set_playback(playback)
        self._set_density_display(self.chemistry.field_explorer.display)
        self.chemistry.tabs.setCurrentWidget(self.chemistry.probability_details if view.startswith("nuclear:") else self.chemistry.field_explorer)
        self.chemistry.status.setText(playback.label + "; held recorded frames, no invented particle paths.")

    def _calculate_quantum_reference(self):
        if self._runner.is_running() or self._quantum_job.is_running():
            self.chemistry.status.setText("Wait for the current engine/reference job to finish.")
            return
        try:
            scene = geometry_request(self.chemistry.reference_scene())
            # Validate through TRECH before the optional solver. Remove stale fields
            # intentionally: this action recalculates them for the edited geometry.
            args = stage_scene_parameters(["--param", "scene_json="+json.dumps(json.dumps(scene)),
                                           "--param", 'scene_file=""'], self.settings.output_root/"chemistry_drafts")
            inspect_scenario(self._engine, self.settings.examples_dir()/"chemistry_mode"/"chemistry_mode.js", parameter_args=args)
            self._quantum_request = scene
            self._quantum_job.start(scene, self.settings.output_root/"quantum_reference")
            self.chemistry.quantum_button.setEnabled(False)
            self.chemistry.status.setText("Calculating independent electronic reference. The result will be validated and replayed by TRECH.")
        except (ValueError, RuntimeError, OSError) as error:
            self._quantum_reference_failed(str(error))

    def _quantum_reference_failed(self, message):
        self.chemistry.quantum_button.setEnabled(self.chemistry.run_button.isEnabled())
        self.chemistry.status.setText(message)
        self.console.log_stderr(message)

    def _quantum_reference_ready(self, path):
        self.chemistry.quantum_button.setEnabled(self.chemistry.run_button.isEnabled())
        try:
            if not self.chemistry.run_button.isEnabled() or geometry_request(self.chemistry.reference_scene()) != self._quantum_request:
                self.chemistry.status.setText(f"Reference saved to {path}. The draft changed during calculation; import the result to inspect it.")
                return
            self.chemistry.set_scene_document(read_scene(path))
        except (ValueError, OSError) as error:
            self._quantum_reference_failed(str(error))
            return
        self._run_chemistry()
        self.chemistry.tabs.setCurrentWidget(self.chemistry.field_explorer)

    def _import_chemistry_scene(self) -> None:
        path, _ = QFileDialog.getOpenFileName(self, "Import chemistry scene", str(self.settings.repo_root), "Scene (*.json)")
        if not path:
            return
        try:
            scene = read_scene(Path(path))
            if not self.chemistry.run_button.isEnabled():
                if not self._open_chemistry():
                    return
            self.chemistry.set_scene_document(scene)
        except (OSError, ValueError) as exc:
            self.chemistry.status.setText(f"Could not import scene: {exc}")

    def _export_chemistry_scene(self) -> None:
        path, _ = QFileDialog.getSaveFileName(self, "Export chemistry scene", str(self.settings.repo_root / "build" / "chemistry_scene.json"), "Scene (*.json)")
        if not path:
            return
        try:
            write_scene(Path(path), self.chemistry.scene_document())
            self.chemistry.status.setText(f"Saved authored scene to {path}; TRECH validates it before running.")
        except (OSError, ValueError) as exc:
            self.chemistry.status.setText(f"Could not export scene: {exc}")

    def _run_chemistry(self) -> None:
        if not self.chemistry.run_button.isEnabled():
            if not self._open_chemistry():
                return
        self._run_scenario()

    def _chemistry_command_args(self) -> list[str]:
        return stage_scene_parameters(self.chemistry.command_args(), self.settings.output_root / "chemistry_drafts")

    def _load_chemistry_scaffold(self) -> None:
        if not self._engine.available:
            self.chemistry.status.setText(self._engine.describe())
            return
        try:
            inspection = inspect_scenario(self._engine, self.settings.examples_dir() / "chemistry_mode" / "chemistry_mode.js",
                                          self.scenario_options.command_args())
            self.chemistry.set_structure(inspection.config["hooks"]["inputs"]["structure"])
        except (OSError, RuntimeError, ValueError, KeyError) as exc:
            self.chemistry.status.setText(f"Could not load scaffold: {exc}")

    def _apply_render_budget(self) -> None:
        self.viewport.set_render_budget(self.adaptive_controls.render_budget())

    def _refresh_scenario_parameters(self, path: Path, preserve_values: bool = True,
                                     pinned: tuple = ()) -> bool:
        """Evaluate declarations through TRECH itself; never parse JavaScript in Studio.

        Carried-over values the new declarations reject (a choice that left the list) are
        dropped back to their defaults and listed in ``self.dropped_overrides``; an option in
        ``pinned`` (the one just changed) is never dropped."""
        self.dropped_overrides = []
        if not self._engine.available:
            self.scenario_options.show_error(
                "The TRECH engine is unavailable, so custom scenario options cannot be inspected."
            )
            return False
        try:
            # Refresh declarations first: a saved module may remove/rename a
            # control. Only replay overrides that still belong to this source.
            inspection = inspect_scenario(self._engine, path)
            if preserve_values:
                allowed = {p.id for p in inspection.parameters}
                old_args = self.scenario_options.command_args() + self._chemistry_command_args()
                args = []
                for flag, value in zip(old_args[::2], old_args[1::2]):
                    if value.split("=", 1)[0] in allowed:
                        args.extend((flag, value))
                if args:
                    inspection, self.dropped_overrides = inspect_keeping_valid_overrides(
                        self._engine, path, args, pinned=pinned, inspect=inspect_scenario)
                    for dropped in self.dropped_overrides:
                        self.console.log_stderr(f"option {dropped.id} = {dropped.value} {dropped.reason} after the "
                                                f"change; reset to its default")
        except (OSError, RuntimeError, ValueError) as exc:
            if self.chemistry.run_button.isEnabled():
                self.chemistry.status.setText(f"TRECH rejected the draft: {exc}")
            else:
                self.scenario_options.show_error(f"Could not inspect scenario options:\n{exc}")
            self.console.log_stderr(f"scenario inspection failed: {exc}")
            return False
        chemistry_inputs = inspection.config.get("hooks", {}).get("inputs", {})
        is_chemistry = chemistry_inputs.get("schema") == "trech_chemistry_inputs_v1"
        self.chemistry.set_active(is_chemistry)
        self._chemistry_dock.setVisible(is_chemistry)
        is_spectra = is_spectrum_mode(inspection.config, inspection.studio)
        self.spectra.set_active(is_spectra)
        self._spectra_dock.setVisible(is_spectra)
        if is_chemistry and not preserve_values:
            self.chemistry.set_structure(chemistry_inputs["structure"])
            self.chemistry.reaction.clear()
            self.chemistry.scene_enabled.setChecked(False)
            self.chemistry.scene_json.clear()
            scene = chemistry_inputs.get("scene")
            if scene and (len(scene["molecules"]) > 1 or scene["frames"]):
                self.chemistry.set_scene_document(scene)
        self.scenario_options.set_parameters(
            (p for p in inspection.parameters if not is_chemistry or p.id not in ("structure_json", "reaction_json", "scene_json", "scene_file")),
            preserve_values=preserve_values, unknown_keys=inspection.unknown_keys,
            config_error=inspection.config_error)
        if inspection.config_error:
            self.console.log_stderr(f"config refused by the engine: {inspection.config_error}")
        for key in inspection.unknown_keys:
            self.console.log_stderr(f"config key ignored by the engine: {key}")
        self.adaptive_controls.set_config(inspection.config)
        self.code_editor.set_sources(inspection.sources)
        self.code_editor.set_unknown_keys(inspection.unknown_keys)
        self.processes.set_description(inspection.studio, inspection.config.get("models", []))
        self.setWindowTitle(inspection.studio.get("title") or "TRECH Studio")
        # Reset script-owned visibility before applying the new description.
        for key, dock in self._script_docks.items():
            dock.setVisible(inspection.studio.get("panels", {}).get(key, True))
        if inspection.studio.get("processes") and inspection.studio.get("panels", {}).get("processes", True):
            self._processes_dock.raise_()
        if inspection.parameters:
            self.console.log_info(
                f"scenario options: {len(inspection.parameters)} typed value(s)"
            )
        return True

    def _open_scenario_from_browser(self, path: str) -> None:
        """Open a scenario picked in the browser; auto-load its last run if one exists."""
        p = Path(path)
        if not self.open_scenario(p):
            return
        if p.suffix.lower() == ".js":
            out_dir = self.settings.output_root / f"studio_{p.stem}"
            if (out_dir / "trech_viz_scene.json").is_file():
                self.console.log_info(f"loading existing run for {p.name}")
                self.open_output_dir(out_dir)
                return
        self._clear_playback()

    def _pick_scenario(self) -> None:
        start = str(self.settings.examples_dir())
        path, _ = QFileDialog.getOpenFileName(self, "Open scenario", start, "Scenario (*.js *.json)")
        if path:
            self.open_scenario(Path(path))

    def _pick_output_dir(self) -> None:
        start = str(self.settings.output_root.parent)
        path = QFileDialog.getExistingDirectory(self, "Open run output directory", start)
        if path:
            self.open_output_dir(Path(path))

    def _save_scenario(self) -> None:
        try:
            saved = self.code_editor.save()
        except (OSError, UnicodeError) as exc:
            self.console.log_stderr(f"Could not save source: {exc}")
            return
        if saved is not None:
            self.console.log_info(f"saved {saved}")
            self._refresh_scenario_parameters(saved, preserve_values=True)
            self._live_lab.source_saved(Path(saved))

    def _start_live_lab(self) -> None:
        """Run the open scenario in a live lab: Options edits become `params`, saves `reload`."""
        if not self._engine.available:
            QMessageBox.warning(self, "Engine missing", self._engine.describe())
            return
        experiment = self.code_editor.scenario_path()
        if experiment is None:
            QMessageBox.information(self, "No scenario", "Open a scenario .js first.")
            return
        try:
            self.code_editor.save()
        except (OSError, UnicodeError) as exc:
            self.console.log_stderr(f"Could not save source: {exc}")
            return
        if not self._refresh_scenario_parameters(experiment, preserve_values=True):
            return
        out_dir = self.settings.output_root / f"studio_lab_{experiment.stem}_{uuid.uuid4().hex[:8]}"
        # Every batch captures its scene and trajectories (observation only) so the viewport can
        # redraw it; the trajectory cap follows the render budget.
        tracks, _segments = self.adaptive_controls.render_budget().trajectory_limits()
        capture = ["--viz-all", "--viz-max-trajectories", str(max(1, int(tracks or 256)))]
        self._live_draft_noted = False
        if self._live_lab.start(experiment, self.scenario_options.values(), out_dir,
                                extra_args=(capture + self.adaptive_controls.js_engine_args() +
                                            self.trace_log.command_args(out_dir))):
            self.trace_log.begin(out_dir, f"live lab {experiment.name}")

    def _run_scenario(self) -> None:
        if not self._engine.available:
            QMessageBox.warning(self, "Engine missing", self._engine.describe())
            return
        experiment = self.code_editor.scenario_path()
        if experiment is None:
            QMessageBox.information(self, "No scenario", "Open a scenario .js first.")
            return
        # Save edits before running so what runs matches what is shown.
        try:
            self.code_editor.save()
        except (OSError, UnicodeError) as exc:
            self.console.log_stderr(f"Could not save source: {exc}")
            return
        if not self._refresh_scenario_parameters(experiment, preserve_values=True):
            return

        out_dir = self.settings.output_root / f"studio_{experiment.stem}_{uuid.uuid4().hex[:8]}"
        self.console.log_info(f"running {experiment.name} -> {out_dir}")
        started = self._runner.run(
            experiment, out_dir, extra_args=(self.scenario_options.command_args() + self._chemistry_command_args() +
                                             self.adaptive_controls.command_args() +
                                             self.adaptive_controls.js_engine_args() +
                                             self.trace_log.command_args(out_dir))
        )
        if started:
            self.trace_log.begin(out_dir, experiment.name)

    def _on_run_finished(self, exit_code: int, output_dir: Path) -> None:
        if exit_code == 0:
            self.console.log_info(f"run finished OK -> {output_dir}")
            self.open_output_dir(output_dir)
            usage = self.models.record_run_usage(output_dir)
            if usage:
                self.console.log_info(usage)
        else:
            self.console.log_stderr(f"run exited with code {exit_code}")

    def closeEvent(self, event) -> None:  # noqa: N802 (Qt naming)
        if not self._resolve_unsaved_sources():
            event.ignore()
            return
        self._preview_export.stop()
        self._js_engine_probe.stop()
        self._quantum_job.stop()
        self._spectrum_job.stop()
        self.models.shutdown()
        self._runner.stop()
        self._live_lab.stop()
        super().closeEvent(event)
