"""Independent simulation and representation controls; physics stays in TRECH."""
from __future__ import annotations

from PySide6.QtCore import Signal
from PySide6.QtWidgets import (QCheckBox, QComboBox, QDoubleSpinBox, QFormLayout, QHBoxLayout, QLabel, QSpinBox,
                               QToolButton, QWidget)

from ..render.adaptive import RenderBudget, suggested_memory_mib


class AdaptiveControls(QWidget):
    render_changed = Signal()
    js_engines_refresh_requested = Signal()

    def __init__(self, target_fps: int = 60, parent=None):
        super().__init__(parent)
        form = QFormLayout(self)
        self.refine = QCheckBox("Override scenario profile", self)
        self.refinement = QDoubleSpinBox(self)
        self.refinement.setRange(0.01, 1024.0)
        self.refinement.setDecimals(3)
        self.refinement.setValue(1.0)
        self.refinement.setSingleStep(0.125)
        self.refinement.setToolTip("Continuous factor relative to balanced. Scenario axis bounds and explicit overrides still apply.")
        self.refinement.setEnabled(False)
        self.refine.toggled.connect(self.refinement.setEnabled)
        self.seconds = QDoubleSpinBox(self)
        self.seconds.setRange(0, 86400 * 30)
        self.seconds.setSuffix(" s")
        self.seconds.setSpecialValueText("Fixed work")
        self.seconds.setToolTip("Predictive runs only. Soft simulation budget checked after full events; initialization is excluded.")
        # Convergence control: the engine stops the run once the Monte Carlo standard error of its
        # mean per-event deposit reaches this fraction of the mean (run.precisionTarget). It is a
        # statistical stop on the engine's own tally, not a claim about model accuracy.
        self.target = QDoubleSpinBox(self)
        self.target.setRange(0.0, 50.0)
        self.target.setDecimals(2)
        self.target.setSingleStep(0.5)
        self.target.setSuffix(" %")
        self.target.setSpecialValueText("Run every event")
        self.target.setToolTip(
            "Stop once the standard error of the mean per-event deposited energy is at most this "
            "percentage of the mean (at least 30 events; the event count stays the limit). Serial "
            "run; strict runs still replay byte for byte. Statistical precision of the Geant4 "
            "tally only, not the accuracy of any model.")
        # The JavaScript engine a scenario's script and hooks run on (`--js-engine`). Filled from
        # the engine's own `trech engines` report; the first entry passes nothing, so the run uses
        # the engine's default ($TRECH_JS_ENGINE, else the build default).
        self.js_engine = QComboBox(self)
        self._js_engine_tooltip = (
            "JavaScript engine for the scenario's script and hooks (runs and the live lab). V8 is "
            "listed only when the engine binary was built with it. Physics and strict-mode bytes "
            "do not depend on the choice; heavy hooks finish sooner on V8.")
        self.js_engine.setToolTip(self._js_engine_tooltip)
        self.set_js_engines(None)
        # Asks the engine binary again (a rebuilt or swapped binary shows its engines at once).
        self.js_engine_refresh = QToolButton(self)
        self.js_engine_refresh.setText("Refresh")
        self.js_engine_refresh.setToolTip("Ask the engine binary again which JavaScript engines it has.")
        self.js_engine_refresh.clicked.connect(self.js_engines_refresh_requested.emit)
        self.auto = QCheckBox("Adapt rendering to frame cost", self)
        self.auto.setChecked(True)
        self.detail = QDoubleSpinBox(self)
        self.detail.setRange(0.125, 8.0)
        self.detail.setSingleStep(0.125)
        self.detail.setValue(1.0)
        self.detail.setSuffix(" ×")
        self.detail.setToolTip("Higher values sample merged material boundaries more finely and add mesh detail. Does not add simulated particles. Working budget may limit the effective detail.")
        self.merge_radius = QDoubleSpinBox(self)
        self.merge_radius.setRange(.5, 2.0)
        self.merge_radius.setDecimals(2)
        self.merge_radius.setSingleStep(.1)
        self.merge_radius.setValue(1.0)
        self.merge_radius.setSuffix(" ×")
        self.merge_radius.setToolTip("Gaussian parcel surfaces only: larger values fuse nearby representatives more strongly. Can change apparent connections, never recorded material membership or physical coalescence. Class-grid boundaries stay fixed.")
        self.fps = QSpinBox(self)
        self.fps.setRange(1, 240)
        self.fps.setValue(target_fps)
        self.memory = QSpinBox(self)
        self.memory.setRange(16, 16384)
        self.memory.setSuffix(" MiB")
        self.memory.setValue(suggested_memory_mib())
        self.memory.setToolTip("Estimated preview loading/cache allowance; applied when opening output. This is not a hard process memory limit.")
        self.status = QLabel("Rendering choices preserve emitted positions and time.", self)
        self.status.setWordWrap(True)
        self.axes_info = QLabel("Particle/cell counts are set in Scenario options, then Run again.", self)
        self.axes_info.setWordWrap(True)
        form.addRow(self.axes_info)
        form.addRow("Run precision profile", self.refine)
        form.addRow("Refinement factor", self.refinement)
        form.addRow("Simulation time", self.seconds)
        form.addRow("Statistical precision", self.target)
        js_row = QHBoxLayout()
        js_row.setContentsMargins(0, 0, 0, 0)
        js_row.addWidget(self.js_engine, 1)
        js_row.addWidget(self.js_engine_refresh)
        form.addRow("JavaScript engine", js_row)
        form.addRow("Preview", self.auto)
        form.addRow("Surface / mesh detail", self.detail)
        form.addRow("Parcel merge radius", self.merge_radius)
        form.addRow("Target frame rate", self.fps)
        form.addRow("Preview working budget", self.memory)
        form.addRow(self.status)
        for control in (self.auto, self.detail, self.merge_radius, self.fps, self.memory):
            signal = control.toggled if isinstance(control, QCheckBox) else control.valueChanged
            signal.connect(lambda *_: self.render_changed.emit())

    def set_config(self, config: dict) -> None:
        supported = bool((config.get("precision") or {}).get("axes"))
        self.refine.setEnabled(supported)
        if not supported:
            self.refine.setChecked(False)
        axes = (config.get('precision') or {}).get('axes', [])
        summary = '; '.join(f"{a.get('name', '')}: {a.get('value', '?')} {a.get('unit', '')} ({a.get('role', '')})"
                            for a in axes if a.get('role') in ('spatial', 'representation'))
        self.axes_info.setText("Particle/cell counts: Scenario options → Run again." +
                               ("\nResolved sampling: " + summary if summary else ''))
        # A scenario's own target is shown as the starting value; the engine refuses it with threads.
        own = ((config.get("run") or {}).get("precisionTarget") or {}).get("relativeStderr")
        threads = int((config.get("run") or {}).get("threads") or 0)
        self.target.setEnabled(threads <= 1)
        self.target.setValue(float(own) * 100.0 if own and threads <= 1 else 0.0)
        predictive = (config.get("determinism") or {}).get("mode") == "predictive"
        self.seconds.setEnabled(predictive)
        if not predictive:
            self.seconds.setValue(0)

    def command_args(self) -> list[str]:
        args = []
        if self.refine.isChecked():
            args += ["--refinement", str(self.refinement.value())]
        if self.seconds.value() > 0:
            args += ["--time-budget", str(self.seconds.value())]
        if self.target.isEnabled() and self.target.value() > 0:
            args += ["--precision-target", f"{self.target.value() / 100.0:g}"]
        return args

    def set_js_engines(self, engines) -> None:
        """Offer the engines a ``trech engines`` report lists (``engine.locator.JsEngines``).

        With no report, or one listing a single engine, the selector stays on the default and is
        disabled; its tooltip says why."""
        previous = self.js_engine.currentData()
        self.js_engine.clear()
        available = list(getattr(engines, "available", None) or [])
        default = getattr(engines, "default", None)
        label = f"Engine default ({engines.describe(default)})" if default else "Engine default"
        self.js_engine.addItem(label, None)
        for name in available:
            self.js_engine.addItem(engines.describe(name), name)
        index = self.js_engine.findData(previous) if previous else 0
        self.js_engine.setCurrentIndex(max(index, 0))
        self.js_engine.setEnabled(len(available) > 1)
        error = getattr(engines, "error", "") if engines is not None else ""
        self.js_engine.setStatusTip(error)
        self.js_engine.setToolTip(self._js_engine_tooltip + (f"\n\nLast probe: {error}" if error else ""))
        refresh = getattr(self, "js_engine_refresh", None)
        if refresh is not None:
            refresh.setEnabled(True)
            refresh.setText("Refresh")

    def set_js_engines_probing(self) -> None:
        """Show that a ``trech engines`` probe is running; the current choice is kept meanwhile."""
        self.js_engine_refresh.setEnabled(False)
        self.js_engine_refresh.setText("Probing…")

    def js_engine_args(self) -> list[str]:
        """``--js-engine`` arguments for a run or live lab (none for the engine default)."""
        name = self.js_engine.currentData()
        return ["--js-engine", name] if self.js_engine.isEnabled() and name else []

    def render_budget(self) -> RenderBudget:
        return RenderBudget(self.auto.isChecked(), self.fps.value(), self.detail.value(), self.memory.value(),
                            merge_radius_scale=self.merge_radius.value())

    def show_precision(self, info: dict) -> None:
        self.merge_radius.setEnabled(info.get('gaussian_merge_available', True))
        merge_note = (f"merge radius {info.get('merge_radius_scale', 1):.2g}×" if info.get('gaussian_merge_available', True)
                      else 'class/recorded boundaries unchanged')
        gpu = info.get('gpu_frame_seconds_ewma')
        if gpu is not None:
            gpu_note = f"GPU pass {gpu * 1000:.2f} ms (timestamps, 1 frame in {info.get('gpu_timing_interval_frames', 8)})"
        else:
            gpu_note = f"GPU time unmeasured: {info.get('gpu_timestamps_reason') or 'no sample yet'}"
        gpu_bytes = info.get('gpu_resource_bytes')
        memory_note = (f"GPU memory {gpu_bytes / 2**20:.1f} MiB measured (Studio's buffers and textures)"
                       if gpu_bytes is not None else "GPU memory unmeasured")
        self.status.setText(
            f"Representation only · detail {info.get('render_detail_factor', 1):.3g} · "
            f"{info.get('recorded_particle_count', 0)} recorded particles · "
            f"{merge_note} · "
            f"{info.get('sphere_sectors', 16)} sphere sectors · "
            f"CPU frame {info.get('cpu_frame_seconds_ewma', 0) * 1000:.1f} ms · "
            f"{gpu_note} · {memory_note}. Positions and clock unchanged."
        )
