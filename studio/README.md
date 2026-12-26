# TRECH Studio

Shipped JavaScript scenarios are four-file bundles in `examples/scenarios/<name>/`: physics,
`.view.js`, `.validation.js`, and `.ui.js`. Studio opens the physics entry point and exposes all
companions in the source editor. Typed input definitions also work in CLI/library runs.
See [scenario bundles](../docs/scenarios/scenario_bundles.md).

Refresh experiment images/animations for both engine and Studio with
`scripts/update_experiment_media.sh` from the repo root. It includes slow runs and writes an
[indexed Studio preview set](previews/README.md), JSON audit/hashes and curated GIF references.
Use `--list` for coverage or `--resume build/media_refresh/<session>` after interruption.
Unavailable models/playback are reported; native window screenshots remain historical captures.

A desktop app for TRECH: a **real-time 3D scenario editor**, a **simulation viewer**, and a
**scenario code editor** in one window. Studio is the observer-scale window onto the engine —
it runs scenarios, watches the macroscopic answers the engine inferred from the Geant4
particle/nano base, and lets you edit the scene that produced them.

> Studio is a **client, not a second physics engine.** Everything it draws comes from a real
> TRECH run or a live `trech lab` session, parsed from the documented outputs. See
> the [project handbook](../AGENTS/studio/AGENTS.md#studio-desktop-ui) for the honesty rules and the
> [project roadmap](../AGENTS/studio/ROADMAP.md#studio-desktop-ui) for status.

Material-frame replay also draws emitted radii as true-size spheres and declared bonds between
held centres. Non-mm molecular streams retain native units and hide the unrelated Geant4 mm scene.
Emitted vectors draw arrows in the same units, preserving their recorded direction and magnitude.
Arrowheads and cyan tint are display choices disclosed in capture metadata. Apparatus recorded in the
frames (a glass that breaks, a piston, a membrane) is drawn where the scenario's solver put it, with its
recorded colours. Chart overlays remain tracked in the roadmap.

Bulk materials use continuous boundaries from recorded class grids or explicitly grouped parcels.
The furnace's sand, melt and glass are translucent for inspection; water/pentane retains separate
liquid bodies and a transparent vapor envelope. Group membership comes from the scenario, and
the renderer never infers phase from color. Render detail changes boundary sampling only. Held
frame times and particle/cell data remain unchanged; capture metadata identifies display opacity
and grouping. Molecular and particle diagnostics continue to show individual emitted particles.

The Scenario editor's source selector opens included JS process/model helpers while Run keeps
the root scenario as its target. **Save + apply UI** refreshes typed options, titles, panel
visibility and process descriptions declared with `TRECH_STUDIO` without restarting the app.
Changed source names show `*`. Opening another scenario or closing offers Save, Discard or
Cancel for all changed root/include files. Cancel or a failed Save keeps the current source
workspace and running jobs. These controls protect JS drafts; session recovery and persistence
of unsaved Chemistry/typed-option edits remain roadmap work.
When the engine reports config keys it never reads (usually a misspelling such as `nEvent` for
`nEvents`), the editor highlights the line that writes each one and lists them under the text,
for example *Ignored by the engine: `run.nEvent` (scenario.js:5)*. Click a key to open its file
at that line. The engine reports a config path, not a line, so Studio finds the key by name as
an object member, skipping comments and string values; with several matches it takes the one
nearest after the parent name (`run`). A key built at run time (a computed name or a spread) is
listed as *not written by name*, and no line is guessed.
Processes also selects any recorded material stream and, for solution recipes, lists each
planned stage's recorded execution (calls, committed/blocked/rejected, engine error code,
inference accounting; unreported stages read "not reached"). [Authoring contract](../docs/studio/studio_authoring.md).
**File → Export scene scenario…** saves a loaded transport run as a separate runnable `.js`
draft using its full recorded config. Source origins/spreads, isotope composition and unedited
physics settings survive; derived appearance stays a result. Model files the run loaded are
copied into a `<name>_deps/` folder beside the export after their SHA-256 matches the run's
recorded manifest, and volumes are written parents first. Callback-bearing scenarios still
require the original source. Export leaves the current source
workspace and workers in place. The Inspector edits world size/material, primitive volume
shape/pose/material and single/named beam particle/energy, direction/origin, disk spot radius,
divergence cone half-angle and fractional energy sigma through **Apply scene draft**. Use
**Add primitive volume…** in World and **Remove volume from draft** on a leaf volume; the
**parent** control nests a new volume or reparents an existing one (position and rotation are
relative to the parent, and the viewport composes parents). **Add custom material…** in World
defines a `materials[]` entry (density plus element/material components by fraction or atoms,
optional isotope mass number), and an authored material's Inspector edits or removes it
([guide](../docs/studio/studio_authoring.md)). Source
controls start from the recorded config and preserve untouched spectrum/polarization settings. The
viewport updates after validation; recorded playback is hidden because it belongs to the original
geometry. Run summary and Emits retain the original recorded results. Export and open the new JS
to run the draft; Run continues targeting the source editor. Unsaved scene replacement/close offers
Save(export), Discard or default-Cancel. Drafts cannot export a recorded preview. Inspector edits
of a running live lab's output are sent to it as patches instead ([live lab](#live-lab)). Gizmos
and full companion/source round-trip remain roadmap work.
The new [NaCl dehydration and airflow fixtures](../docs/scenarios/process_references.md) use this path;
their displayed crystal/temperature/pressure results are independent comparisons.

**Chemistry → Open chemistry workspace** starts the initial molecular workbench. Edit atoms,
isotope mass numbers, Å coordinates, net charge and declared bonds, then run TRECH to inspect
the emitted structure in 3D. Options supplies probe conditions and six independent starting
scaffolds. The results tab shows Geant4 isotope/photon facts, bounded learned particle response,
and missing model coverage. Optional reaction experiments use supplied learned hazards and
derived atom/isotope/charge conservation; atomistic reaction paths and general chemical
stability/polarization remain future engine work. [Usage and scope](../docs/studio/chemistry_mode.md).

The **Scene JSON** tab now imports/exports multi-molecule scenarios and can append the current
atomic structure as another placed entity. The view selector switches between structures, joint
electron density, supplied probability samples and fm nuclear proton/neutron ensembles. Open
`chemistry_probability_reference.js` for the labelled joint water/D2 quantum comparison and
Geant4 nuclear samples. [Data format and interpretation](../docs/studio/chemistry_probability.md).

**Spectra → Open spectrum prediction workspace** activates the optional spectrum-prediction
extension (`studio_mode` of `spectrum_prediction.js`). The Spectra dock plots each emitted
measured reference against the learned prediction on its own grid, with the engine's trust badges
and the held-out/training split. It also lists the emitted architecture leaderboard and runs the
Node.js training pipeline; **Use trained run** points `data_dir` at the new models, which are
shown only after a TRECH run. The molecule and element lists come from the dataset, so Studio
re-inspects them from the new run and keeps your other selections. A selection the new dataset
lacks returns to its default, and the dock says so: for example, `molecule "benzene" is not in
the new dataset; reset to "naphthalene"`. The same rule applies whenever a re-inspection
rejects a carried-over option in any scenario: only that option is reset, and the console names
it. **Compare with run…** on the Architectures tab pairs this run's
leaderboard with another run's output folder by task and architecture: each row shows both ranks,
both CV RMSEs, the change and a verdict. Lower CV RMSE is better, but a change no larger than the
larger of the two CV standard deviations reads "within CV noise", not as a gain; an architecture
in one run only stays one-sided. For example, a cascade at 0.230 ± 0.010 in this run and 0.200 in
the other reads `-0.030 better`, while a baseline moving from 0.250 to 0.255 reads "within CV
noise". [Contract](../docs/research/spectrum_prediction.md).

[Native Chemistry workspace screenshots](../README.md) show the structure editor, shared
electron density, probability samples and O-16 nuclear ensembles. Full-size images and their
[capture provenance](../docs/media/images/studio-chemistry/README.md) are kept with the documentation.

## Rendered by Studio

**Preview → Export image… / Export animation (GIF + MP4)…** renders the loaded run through
Studio's capture path in a separate process. The image is the final held frame; animation spans
the recorded timeline with a fixed standard camera. The selected material stream is preserved.
Phase, native clock, emitted HUD values and display-legend text match the Processes readout.
Choose a destination folder; each export receives a fresh name and a JSON provenance sidecar.
**Cancel export** stops the export without stopping the engine. GIF/MP4 needs healthy ffmpeg;
missing video output is reported as incomplete even when the still image succeeded.
The export does not yet copy a manually orbited camera or every probability/field-display setting.

The [historical workspaces and GIFs](../docs/previews.md#retired-and-historical-captures) retain their capture
identities. The current airflow example evolves an independent 3D Euler comparison; Options
authors its perspective/orthographic camera, scalar volume/slice/surface, linear gradient,
opacity and threshold. Engine CFL and physical-duration options support common-time refinement.
Exact periodic 3D entropy/shear verification checks numerical convergence; obstacle accuracy
and particle-trained aerodynamic response remain open.
From the repo root, run `studio/run_examples_suite.sh aerodynamics` for a fresh capture.
Salt inventory animation is retired. Supply a calibrated `interface_file` to replay measured
native-um triangles; absent data is reported rather than generating geometry. The supplied
microscope photograph is a visual target without 3D/time calibration. See the
[data and representation contract](../docs/scenarios/process_references.md).

The same example scenarios shown in the [repo README](../README.md) — drawn by **Studio's own
wgpu viewport** (offscreen capture path), not bespoke demo renderers. These are the scenarios
Studio renders faithfully today: optics **trajectory** scenes, shaken-glass **fluid particle**
playback, and material-resolved observer frames. Each Studio capture is a small committed
reference GIF under [`tests/reference/`](tests/reference) (regenerated only on demand — see
below); the final lava-lamp pair also shows the same run through classic `trech-viz` for a direct
renderer comparison.

<table>
<tr>
<td width="50%" valign="top" align="center">
<img src="tests/reference/viz_refraction.gif" width="260" alt="Photons refracting through a glass slab and water"><br>
<b>Refraction</b><br>
A <b>glowing beam</b> of optical photons bends through a <b>see-through</b> glass slab into water.
The beam is the run's real trajectories (wavelength→RGB, additive glow); air/water/glass and
boundary-vs-scatter labels come from Geant4, so a bend is never guessed to be scattering. The glass look — clear
body, Fresnel-defined edges — is <b>derived from the run's Geant4 optics</b> (refractive index →
reflectivity, Beer–Lambert → transparency), not painted on.
</td>
<td width="50%" valign="top" align="center">
<img src="tests/reference/validation_gow.gif" width="260" alt="Single-photon glass of water optics"><br>
<b>Glass of water</b><br>
Strict single-photon optics through a glass cup of water — Studio's take on the repo's
<a href="../README.md">glass-of-water beam</a> demo. The photon beam grows on the engine's
per-step <code>time_ns</code> clock, bending as it enters and leaves the clear cup.
</td>
</tr>
<tr>
<td width="50%" valign="top" align="center">
<img src="tests/reference/glass_shaken.gif" width="260" alt="Shaken glass of water fluid particles"><br>
<b>Shaken glass of water</b><br>
The cascade hero: ~4,300 <code>fluid_frame</code> particles poured + shaken. Studio scrubs the
emitted frames as <b>camera-facing sprite billboards</b> — an upright body of water that fills and
sloshes in the glass (the repo's metaball isosurface is a bespoke renderer; a compute-metaball
overlay in Studio is <a href="../AGENTS/studio/workspace/ROADMAP.md#milestone-3--the-cascade-made-legible">project roadmap M3</a>).
</td>
<td width="50%" valign="top" align="center">
<img src="tests/reference/beaker_water_pentane.gif" width="260" alt="Water and n-pentane layers in an open beaker with evaporation"><br>
<b>Water + n-pentane beaker</b><br>
Geant4 material/optics facts plus a two-stage cascade infer two colourless phases, the
lower-density n-pentane layer above water, and 13.99% evaporation over 60 minutes at 30 °C.
The 61 held <code>material_frame</code>s start empty, pour water then pentane, show transient
intermixing/phase separation, then replay a rising/drifting/fading plume on the emitted 545×
clock while retaining physical time—no fixed points appear. Blue/gold are explicitly
labelled <b>representation-only tints</b> from
<code>beaker_water_n_pentane_studio.js</code>; they expose the otherwise colourless interface and
never feed the inferred layout or evaporation.
</td>
</tr>
<tr>
<td width="50%" valign="top" align="center">
<img src="tests/reference/lava_lamp.gif" width="220" alt="Ten physical minutes simulated in 100 Geant4 ticks and rendered as a ten-second Studio GIF"><br>
<b>10 simulated minutes in 10 seconds · Studio</b><br>
This is a dedicated <b>600-second, 100-tick simulation at the default 333.15 K heater condition</b>.
It emits 101 distinct states of the same 240 wax parcels over ten physical minutes (6 s per
Geant4-driven update) on a 10-second observer clock. Studio maps post-tick states 1–100 directly
to the GIF's 100 frames:
no repeated sparse frames, optical flow, or temporal interpolation. Geant4 water/reference-blend
facts seed the cascade, whose heat/phase/expansion/drag/cohesion coefficients are consumed at every
bounded solver step. Parcel temperature, liquid fraction, density, buoyancy, position, and velocity
persist across frames; nothing is regenerated when motion reverses. Orange wax, blue carrier, and
housing colours are authored display choices. The fluid surface grows a continuous 3D waist during
merging and thins it during separation; the earlier fine parcel lineage is retained independently.
</td>
<td width="50%" valign="top" align="center">
<img src="../tools/viz/demos/lava_lamp_trech_viz.gif" width="220" alt="The same lava-lamp TRECH run rendered by the classic PyVista 3D viewer"><br>
<b>Same run · classic TRECH 3D</b><br>
The upgraded <code>trech-viz</code> path reads the <em>same</em> scene and
<code>material_frame</code> JSONL—no second animation. It now honours placed volume rotations,
Studio's labelled <code>viz_*</code> hints, per-particle RGBA, physical/playback clocks, and the
same Gaussian fluid-neck contract, then adds only PyVista surface shading, a ground grid, clock
label, and slow camera orbit. Its 00:06→10:00 HUD follows the same 100 post-tick simulation states;
the GIF lasts ten seconds.
</td>
</tr>
</table>

> Honest scope: every GIF is the named viewer's render of engine output on its emitted
> physical/playback clocks; accelerated playback is used only when the scenario retains physical
> time. Studio produces all reference GIFs under `tests/reference/`; the explicitly labelled
> classic lava-lamp comparison uses PyVista. The slow turntable, trajectory/fluid colours, and
> labelled beaker/lava-lamp tints are rendering choices. Scenarios whose
> output is a bespoke 2D plot (g(r), D(T), MRI, CNT band structure) are **not** shown here —
> Studio's 3D viewport does not reproduce them, and an empty stage would be dishonest.

## Precision is part of the view

Studio reports simulation and representation precision separately. The preview status/console
and world inspector show Monte-Carlo event count, trajectory samples/caps, medium/process-label
coverage and native segment/frame resolution. A weak sampled optical beam is deliberately tight
and translucent; overlapping photons build width/brightness, and air paths remain labelled while
rendering finer and fainter than paths in water/glass. Only a recorded Geant4 scatter process gets
scatter emphasis.

Every headless render writes the same structured report to its JSON sidecar, together with output
pixels, supersampling, hold/prefix policy and other display choices. Coordinates, time and
material-frame RGBA stay engine-owned; ribbon/sprite width and alpha stay labelled representation.
Preview and capture disclose loaded-vs-recorded trajectory counts and whether the exact segment
budget truncated any engine samples.

For live labs, the engine also emits planned rounds, measured wall time and achieved Hz. The
round count adapts online, and compatible batches reuse one initialized Geant4 kernel. The UI must
still show measured `achieved_hz`, not imply that a planned count achieved 60 Hz. Geometry, beam,
physics, scoring, or output edits after initialization need a new kernel: Studio's live lab
restarts the session for you ([live lab](#live-lab)), at the cost of a fresh Geant4 initialization.

## Scenario options

A JavaScript scenario can expose only the values it intends users to tune with
`TRECH_VALUE.number`, `integer`, `boolean`, `string`, or `choice`. Studio asks the engine's
Geant4-free `trech inspect` command to evaluate those declarations, then builds grouped native
controls in the right-side **Options** panel. Pressing Run sends the selected JSON values back as
validated `--param` arguments. Studio does not parse JavaScript or infer which constants are safe
to edit; ordinary TRECH runs use each declaration's default.

The shipped `viz_refraction_demo.js`, `h2o_fluid.js`, and `config_cnt_stub.js` examples expose
representative sizes/levels, temperatures, source settings, and sampling levels.

### Live lab

**Run ▸ Start live lab ▶** runs the open scenario in a persistent
[`trech lab <scenario.js> --watch`](../docs/engine/cli.md#scenario-backed-lab-re-tune-hooks-between-batches)
session instead of a one-off run. Geant4 initializes once, and you personalise the scenario
while it keeps running:

- **Change a value in Options.** Studio sends only the values that changed, as one `params`
  command (a dragged slider sends one command after it settles), then runs one batch.
- **Save an edited hook** (the scenario, an include, or a `TRECH_READ_JSON` data file it read).
  Studio runs one batch, and the engine first re-evaluates the scenario if those files' bytes
  changed. Edits saved by another editor are picked up the same way.
- **Edit the scene in the Inspector.** Each batch's scene loads into the viewport, so you can
  select the beam or a volume and change it. Studio sends the changed config sections to the
  lab as one `patch` command, shows your edit at once as a draft, and runs a batch. When that
  batch finishes, the viewport redraws from the scene and trajectories the engine wrote, and
  the selection stays.
- **Run ▸ Live lab: run batch** runs another batch on the current script. **Run ▸ Live lab:
  run continuously** keeps batches coming, one at a time, paced to the lab's target rate (each
  waits for the rest of its `1/target_hz` slot). **Stop live lab** ends the session.

The console shows each script generation, why it was made (`start`, `params`, `watch`) and the
JavaScript engine it runs on (`on QuickJS`, or `on v8 15.9.128.11` with a V8 build), and one line
per batch with its generation, engine, event count, rate and the `onRunEnd` emits it wrote. For example,
with [`examples/lab/live_hook_tuning.js`](../examples/lab/live_hook_tuning.js), lowering
**Deposit threshold** from 0.5 to 0.1 MeV logs generation 2 and a `deposit_tally` with
`"threshold_mev":0.1`.

The engine decides what can change live. A value or edit that only the hooks read runs on the
same Geant4 kernel, as a new script generation. One that changes the beam, geometry, physics,
scoring, models or the set of hooks needs a new kernel, and the engine says so
(the [restart handshake](../docs/engine/cli.md#restart-handshake-kernel-bound-edits---patches-and-per-batch-capture)).
Studio then restarts the lab with the same scenario, the Options values you last chose and
every patch sent so far, and runs a batch on the new kernel. The console logs
`live lab: restarted on a fresh Geant4 kernel for a kernel-bound params (restart 1, 0 patch(es))`.
A batch that was already queued on the old kernel is dropped, not shown. In the example,
changing **Beam energy** from 1.25 to 2 MeV restarts the lab, and the next scene shows the 2 MeV
beam; lowering **Deposit threshold** does not.

A restart costs a full Geant4 initialization, and the script generation starts again at 1. A
patch stays in force for the session, so after an Inspector beam edit the Options panel's beam
value no longer changes the beam; stop and start the lab to clear patches. Live edits have no
undo yet.

The status bar shows the lab while it runs, for example
`Live lab · gen 2 · QuickJS · 9.8/10 Hz · 20 events · 1 patch · 1 restart · continuous`: the
script generation, JavaScript engine, measured and target rate, the last batch's event count,
and the patches, restarts and continuous mode so far.

Batches write to `studio_lab_<scenario>_<id>/` under the Studio output root. Every batch captures
its scene and every particle's trajectories (`--viz-all`, capped by the render budget's
trajectory limit), and the viewport redraws from them. Only observation is added: the capture
changes no physics. If another scene draft is open, Studio keeps it and says so in the console
instead of redrawing. The Precision and resources and Chemistry options apply to normal runs only.

To run the scenario's JavaScript on V8 instead of QuickJS, use an engine built with
`-DTRECH_ENABLE_V8=ON` and choose **V8** in **Precision and resources ▸ JavaScript engine**.
Studio asks the engine which JavaScript engines it has (`trech engines`) in the background when
it starts, so the window opens at once and the selector fills in when the answer arrives. It
lists V8 only for a V8 build and stays disabled otherwise. After rebuilding or swapping the
engine binary, press **Refresh** beside the selector to ask again without restarting Studio; if
the probe fails or times out (3 s), the selector's tooltip says why. Runs and the live lab then
pass `--js-engine v8`. **Engine default** passes nothing: the run uses `TRECH_JS_ENGINE` from
Studio's environment, else the build default. Hooks that compute a lot per batch finish sooner
on V8 ([V8 guide](../docs/engine/v8.md)); physics and strict-mode output do not change.

An opened run says which engine its hooks ran on: the **Run summary** row
**Determinism & provenance ▸ JavaScript engine** shows the recorded engine (for example
`v8 15.9.128.11`) or **QuickJS (default)**. A run without hooks has no row, because provenance
records only the hook engine. When you export the scene of a V8 run, the exported `.js` names the
engine in a header comment with the command that runs it there again
(`trech run --js-engine v8 <this-file.js>`); the config itself is unchanged, and a QuickJS run's
export has no such line.

## Stack

- **PySide6 (Qt 6)** — dockable editor shell (viewport, outliner, inspector, console, code editor)
- **wgpu-py (WebGPU)** — WGSL shaders → **Vulkan** on Linux/Windows, **Metal** on macOS, via `naga`
- **numpy** — camera + mesh math

No OpenGL (deprecated on macOS), no hand-managed MoltenVK, no per-platform graphics branch.

## Install & run

```bash
cd studio
python -m venv .venv && source .venv/bin/activate
pip install -e .
python -m trech_studio            # launch (or: trech-studio)
```

Open an existing run directly:

```bash
python -m trech_studio --open ../build/dev/out_viz_refraction
```

Studio honors explicit engine overrides and `$TRECH_BIN`, resolving relative paths before any
subprocess changes directory. Automatic discovery tries newest executable builds under
`build/**/trech`, then PATH, checking typed overrides, bundle sources and Studio metadata with a
Geant4-free inspection probe (three-second timeout per candidate). This checks the bridge protocol;
it cannot establish every scenario/backend or source/version compatibility. Invalid explicit choices
report their path without fallback. When the wgpu stack is unavailable or Qt runs on its
`offscreen` or `minimal` platform, Studio shows a message in place of the interactive viewport
so you can edit code and inspect outputs.
Headless capture finds `ffmpeg` on `PATH`, or accepts an explicit healthy binary via
`$TRECH_FFMPEG`; a missing or broken encoder now degrades to the built-in PNG writer.

## Layout

```
trech_studio/
  __main__.py        # entry: python -m trech_studio
  app.py             # QApplication + main window bootstrap
  capture.py         # headless offscreen capture: run -> PNG + MP4/GIF (python -m trech_studio.capture)
  precision.py       # simulation counts/caps/errors + representation/raster precision report
  settings.py        # engine path, viewport defaults
  engine/            # the ONLY code that talks to the engine binary
    locator.py       #   find build/**/trech (or $TRECH_BIN)
    parameters.py    #   `trech inspect` → typed TRECH_VALUE metadata
    runner.py        #   `trech run exp.js --output dir` (QProcess, streamed)
    lab.py           #   `trech lab` bridge (snapshots + adaptive-round telemetry)
    trace_feed.py    #   live tail of trech_trace.jsonl, --trace arguments, display filter (Qt-free)
    outputs.py       #   parse an output dir → typed run results
  scene/             # the editable scenario model
    model.py         #   SceneModel (world, volumes, materials, beams, run)
    loader.py        #   trech_viz_scene.json → SceneModel
  render/            # wgpu real-time viewport (pure rendering)
    camera.py mesh.py viewport.py renderer.py
    playback.py      #   medium/process trajectories + fluid/material frames for the timeline
    shaders/surface.wgsl shaders/lines.wgsl shaders/vertex_color.wgsl
  ui/                # PySide6 panels (glue only)
    main_window.py outliner.py inspector.py scenario_options.py code_editor.py console.py theme.py
    run_summary.py   #   sectioned, honesty-labelled run header (provenance/tallies/gaps)
    emits.py         #   tag-filtered hook-emit browser + "show on timeline"
    trace_log.py     #   Engine trace panel: live engine log at the requested level
    scenarios.py     #   left-sidebar scenario tree (defaults to examples/)
    timeline.py      #   playback bar scrubbing the animation preview
tests/               # headless unit tests (playback + appearance + offscreen Qt + capture/animation)
  reference/         #   committed compact "rendered by Studio" GIFs (gated; see its README)
run_examples_suite.sh # run the example scenarios + capture PNG/MP4/GIF for validation
```

Layering rule: `ui → scene/engine/render`, never the reverse. See the [project handbook](../AGENTS/studio/AGENTS.md#studio-desktop-ui).

## Engine trace panel

The **Engine trace** tab in the bottom dock shows the engine's verbose log while a run or a live
lab is running. For what the engine records, see the [engine trace guide](../docs/engine/engine_trace.md).

- **Level** and **Categories** set what Studio asks the engine to record. Studio passes them to
  the next run or live lab as `--trace <level>[:<categories>] --trace-file <output>/trech_trace.jsonl`.
  Studio remembers both settings. The default is `info`, and *Off* passes nothing.
- The panel reads the file as the engine writes it (about four times per second). Each record
  appears as a row with its level, category, hook and event, message and data. Select a row to
  see the full record. Lowering the level, narrowing the categories or typing in the filter box
  changes what is shown immediately. Raising the level applies from the next run, because a
  running engine records only what it was asked for. Warnings, errors and the summary are
  always shown.
- When each batch ends (one per `trech run`, one per *Simulate* in a live lab), the banner shows
  that **batch's attribution** verdict. When the run ends, it shows the **run attribution**
  verdict, for example *"0 of 4 ctx inference calls returned an engine result … 3 of 3 emits came
  from hook calls with no engine-backed inference"*. It also names any model that failed to load.
- The **Attribution** tab, next to the selected record, breaks a summary down per hook. Choose
  *Run* or one *Batch* in the list above the table. Each row shows the hook's invocations, how
  many of them had an engine result, its emits, the emits with no engine result behind them, and
  the share of emits that were engine-backed. Hooks with the most unbacked emits come first, so
  the hooks that rest on authored JavaScript or bare Geant4 tallies stand out. Work done by a
  validation companion is not counted here (see
  [roles](../docs/engine/engine_trace.md#validation-and-reference-code-roles)). When the summary
  has a `roles` block, a second table below lists that work per role (`validation`, `reference`,
  `teacher`, `forced`): its `ctx.*` calls, how many were engine-backed, its authored-law uses, and
  the busiest calls and laws by name, for example *"ctx.evolveField x6, law lamp.column x3"*. It is
  hidden for a run with no role work.
- A record written inside a hook invocation names that hook and its event. Select it and press
  **Show its emits** (or double-click the row) to open the **Emits** tab at the first emit that
  hook wrote in that event. If the loaded run has no such emit, for example because the hook only
  logged, the console says so and the Emits tab is left as it was. A record that names a hook but
  no event, such as one written in `onRunEnd`, opens the first emit that hook wrote outside any
  event (for example the lamp's `lava_lamp_summary`). When the timeline is playing that emit's tag,
  the timeline cursor also moves to the emit's frame, as **Show on timeline** would. Records with
  no hook have nothing to link to, so the button stays disabled.
- Opening a finished output directory loads its `trech_trace.jsonl`. If Studio was started with
  `TRECH_TRACE` set, a run's trace is shown even when the panel is set to *Off*.

`console.log`, `TRECH_TRACE.info(...)` and `ctx.log(...)` in a scenario all appear here under
their categories (`console`, `script` or a channel name, `scenario`).

## Run summary + emits + scale ladder

The bottom dock tabs are **Console** (the streamed `trech run` log), **Engine trace** (above),
**Run summary**, **Emits** and **Scale ladder**.
Run summary groups what the engine recorded for the loaded run — determinism mode and seed
(a `predictive` run is flagged: its inferred results are not strict Geant4 tallies), physics list
and config hash, Geant4's primary tallies (each fraction with a labelled binomial sampling error),
every analytic cross-check as *classical prediction vs this run's measurement plus the gap*, and
the learned-inference counters including how many predictions ran outside their model's trained
domain. Studio computes nothing physical there.

Each section's title is a button that collapses or expands it, and the filter box under the run
header matches its text against section titles and, since 2026-12-04, row content (labels, values
and notes). A section whose title matches shows all its rows; a section where only some rows
match shows just those rows; the rest are hidden. A run with many scored volumes writes three
histograms per volume, so when a run has more than six histogram sections they start collapsed
and the tables above stay in view; type a volume name, such as `slab`, to see that volume's
histogram sections and its row in every per-volume table. A section you open or close keeps that state, and the filter keeps its text,
when you open another run in the same Studio session.

The **Model artifacts** section displays the engine's scenario-model registry and separate
optics/stratifier snapshots: loaded and missing models, declared paths/roles/scales, exact
loaded-byte SHA-256 and byte sizes, failures and intentional strict/disabled statuses.
Hashes remain those of the loaded model if files were later replaced. Studio reads the manifest
without reopening model files; older output says when identities were not recorded. When the
model store changes while a run is loaded (a checkpoint registered, deleted, re-roled, or the
store index rewritten by a CLI or a training job), these rows are re-linked to the store at once;
the other sections, the filter and your collapsed sections are kept, and the bundle checks are
not re-graded. A change in use counts alone does not count as a change. Byte identity
does not establish physical validity or prove that inference ran.

**Models → Browse all models (architectures and contexts)…** lists every learned model file
Studio can find in `data/`, `examples/`, `projects/`, `ml/`, the `trech-ml` store, `build/arch`
and folders you add. That covers `generic_surrogate` JSON models, TorchScript modules (described
by an evolved `.arch.json` twin or, since 2026-12-02, only by their `.pt.io.json` sidecar), the
optics ridge (`ridge_optics_n_v1`) and the event stratifier (`logistic_stratifier_v1`). For those
two fixed formats the inputs and outputs shown are the names the engine's loader gives them
(for example `refractive_index`), marked as such. A sidecar whose `model_sha256` does not match
its module, or whose module is missing, is listed with the problem: the engine would refuse to
load it. **Reveal in folder** shows the selected file in Finder or Explorer; **Open in viewer**
shows its readable file (the JSON, or a module's twin or sidecar) in Studio's own read-only
viewer (since 2026-12-04; it opened in your default application before). Stored checkpoints are
hash-checked, so the viewer never changes a file: a single-line JSON weights file is shown
indented, with a note that the file itself is unchanged, and a file over 8 MB shows its first
8 MB. The viewer has a find box (Enter for the next match) and **Open with system app**.
A bare TorchScript `.pt` module, with neither a twin nor a sidecar, is listed too (since
2026-12-02) with its inputs and outputs marked *positional*: the engine runs it by position only,
so named `ctx.predict` calls, cascades and operators cannot use it until you write a
`trech_torchscript_io_v1` sidecar for it. **Open in viewer** is disabled for it because the
module is binary. A `.pt` that is a weights-only `torch.save` checkpoint (no compiled code) is
not a loadable module and is not listed.

A model that a `trech arch` job produced shows the job's decision (chosen, classic reference,
evolved but not chosen) and, since 2026-12-03, the Evolvo search behind it: the evaluation
count, the number of unique architectures, why the search stopped, and one row per evaluated
candidate (generation, origin, signature, parameters, selection loss, score, epochs, stop reason,
cached). The row the worker returned is marked *selected* and the search's best-scoring row
*overall best*; the two can differ because the selection loss favours small models less than the
score does. The rows come from the `.search.json` file the outcome names; when that file is gone
the details say so. Only the first 200 candidates are listed.

The **Models** dock (**Models** menu) lists the `ml/` definition files (`*.model.js`,
`*.search.js`, `*.harvest.js`, `*.inference.js`) in a JS editor. Each edit is re-inspected from the unsaved draft by
`tools/ml/bin/trech-ml.cjs`, so structure IDs, parameter counts, search candidates, a harvest's
runs and errors with line numbers update while typing. Files changed on disk reload when the
draft is clean; nothing is written until Save. **Train ▶ / Search ▶** run the CLI and stream its
progress. **Harvest ▶** runs the engine once per grid point of a
[harvest](../docs/inference/ml_models.md#harvests-the-engine-runs-a-model-learns-from), reusing
runs already finished unless their scenario sources, the `trech` binary, a loaded model, a
PubChem record or a result-changing environment variable changed since (it reruns those);
**Stop** removes only the runs in progress. For a harvest file, **runs at once** sets how many
engine processes run side by side, and **keep runs of a rebuilt engine** reuses runs made by an
older `trech` binary. **Infer ▶** applies models to the rows of an
[inference job](../docs/inference/ml_models.md#inference-jobs-applying-models-to-a-table-of-inputs),
or steps them through time or lifts them over groups, and says whether it met its error limits. The
checkpoint table shows every version with its role (final/best/candidate/intermediate),
structure, recorded uses, last use, size, active/pinned state and carried accuracy, sortable by
most used, recently used, name or size. It offers pin, activate, delete and **Free space…**
(prune policy, dry-run preview first). Deleting a pinned or active checkpoint asks twice. A model
can name [jobs it must pass](../docs/inference/ml_models.md#jobs-a-model-must-pass-before-it-becomes-active)
before it becomes active: the details list them with their outcome, **Accept ▶** runs them, and
**Activate** is refused until they pass. After
every successful run Studio records which stored checkpoints the engine loaded, by SHA-256 from
provenance. **Compare from here** makes the selected checkpoint the comparison base: selecting
another checkpoint then lists both checkpoints' carried metrics side by side, with the change
and whether it is better or worse (R² and accuracy higher, RMSE, MAE and loss lower). A metric
only one checkpoint carries is shown as one-sided, never as 0, and a note warns when the two were
measured on different holdouts, on an optimistic selection-run holdout, or have different inputs
or outputs. For example, base `a@v1` (y R² 0.80, RMSE 0.20) against `a@v2` (R² 0.85, RMSE 0.25)
reads `y.r2: 0.8 → 0.85 (+0.05) better` and `y.rmse: 0.2 → 0.25 (+0.05) worse`.
The details also list the runs that loaded the checkpoint, newest first (the store keeps the 20
most recent per checkpoint; older uses and uses recorded by id are counted, not named).
**Insert in scenario** puts a `TRECH_ML.modelEntry(...)` that pins the selected checkpoint's
version and structure into a `models: [...]` array of the open scenario, adding the
`trech_ml.js` include when the file lacks it; the edit is unsaved and undoable. The entry goes
at the cursor when the cursor sits in such an array, otherwise at the end of the file's only
`models: [...]` array; with none or several, nothing is inserted and the console says to place
the cursor in one. Run summary's **Model
artifacts** rows name the stored checkpoint whose bytes (SHA-256) the run loaded, or say the model
is not a stored checkpoint. Without Node.js the dock is
read-only. See [ML model definitions](../docs/inference/ml_models.md).

The **Bundle validation checks** section grades the loaded run's recorded outputs against the
checks its scenario bundle declares (`<name>.validation.js`: output integrity and any exported
suite family gate), using the validation suite's own evaluator and the declarations read through
`trech inspect` with the run's recorded `--param` values. Each check shows pass/FAIL with the
recorded value and the declared comparison; multi-run sweep gates are listed but need their
sibling runs (`scripts/validate_scenario.py --sweep`). Without the engine, a recorded
`trech run <scenario>` invocation or the scenario file on disk, the section says why it was not
graded. Declarations are read from the current source and may postdate the run; a pass means only
that the recorded value met the declared tolerance.

**Emits** browses `trech_hook_emits.jsonl` by tag, pretty-prints a payload (long arrays are
truncated for display, and say so), and "Show on timeline" moves the cursor to the selected
frame's own emitted time — scenario emits are hook-layer sideband data, not Geant4 tallies, and
the panel says so.

**Scale ladder** is the multi-scale cascade made legible: every inference pass the run recorded —
a `ctx.cascade` property pass or a `ctx.evolve`/`ctx.react`/`ctx.interact` operator pass — with the
dimension bands it bridged (nano → meso → macro), which seed facts came from the **Geant4 base**
rather than from the scenario, and, per stage, what it predicted and how much it should be trusted.
The trust flags are the engine's own, shown as badges: `EXTRAPOLATING` (predicting outside the
model's trained domain), `STARVED REGION` (inside the trained hull but where training data never
landed), `STARVED REGION (JOINT)` (in range on every axis yet far from any training point — the
multivariate hole no per-feature check can see), `OFF TRAINED BAND`, `HEURISTIC DOMAIN` (the hull
was assumed, not measured) and `NO MEASURED ACCURACY`. A trained stage also shows its held-out R² and its measured per-output error,
including a measured 1-σ residual. Studio adds no judgement of its own, and a model nobody measured
is described as exactly that rather than shown with a flattering blank.

## Scenario tree + timeline

The left sidebar has a **Scenarios** tree rooted at `examples/` — the shipped experiment
scenarios double as Studio's test suite for opening and rendering complex runs. Double-click a
scenario to open it in the code editor; if it has a previous Studio run, that run loads too.
"Add folder…" adds your own scenario folders. The filter box matches every typed word against the
file name, its folder and the scenario's leading comment; two selectors narrow by validation family
and the validation status recorded in the committed purity index
(`docs/validation/TRECH_current_scenarios_purity.json`), and the same facts are typeable as `family:fluid`,
`validation:pass`, `grade:c` or `physics:operator_partial`. The tooltip says which checkout the
status was recorded at; it is not a verdict on your working tree.

The bottom **Timeline** bar plays back a loaded run's animation preview in the viewport: for
trajectory runs it grows the sampled photon/particle polylines along the engine's per-step
`time_ns`; for particle-family runs (e.g. the shaken glass of water's `fluid_frame` emits) it
scrubs the emitted frames. `material_frame` adds per-particle engine RGBA plus optional radii/bonds;
non-mm streams retain native units. Millimetre frames are used by
the water/n-pentane 60-minute beaker and duration-independent lava lamp. Everything shown is engine output replayed on emitted
clocks; frames are held, not interpolated. When a scenario declares accelerated playback while
retaining physical time, the timeline shows both values and the acceleration factor.

## Examples capture suite (for AI / human validation)

`run_examples_suite.sh` runs the example scenarios through the engine, then renders **each
run's Studio viewport** (scene + timeline playback) offscreen to a still **PNG** and an
**MP4 + GIF**, and writes a `manifest.json` + `index.md` so a human or an AI can check that
Studio handles each complex scenario and renders it correctly. It uses Studio's own wgpu
renderer (`trech_studio.capture`) — the real viewport path — and `ffmpeg` for encoding.

```bash
studio/run_examples_suite.sh --list                     # show the scenario table
studio/run_examples_suite.sh                            # default set (fast+medium), PNG+MP4+GIF
studio/run_examples_suite.sh --still viz_refraction glass_shaken   # only these, PNG only
studio/run_examples_suite.sh --all                      # add the slow MD/fluid scenarios
studio/run_examples_suite.sh --no-run cnt_band          # re-render an existing run only
```

Output lands in `build/studio/examples_suite/` (`captures/<id>.{png,mp4,gif,json}` +
`index.md` + `manifest.json`). Capture a single run directly with
`python -m trech_studio.capture --run <dir> --out <prefix>`. Everything degrades gracefully:
no GPU → JSON sidecar only; no ffmpeg → still PNG via a built-in encoder.

To refresh the committed **reference GIFs** shown above, add `--update-refs` (or
`TRECH_STUDIO_UPDATE_REFS=1`); it promotes a curated small subset into
[`tests/reference/`](tests/reference). It's **off by default** so the repo isn't churned with
binary diffs on every run. A one-off compact GIF:
`python -m trech_studio.capture --run <dir> --reference tests/reference/<id>.gif`.

## Status

Basis / skeleton (2026-07-11): app shell, panels, engine locator/runner/lab bridge, output
parsing, scene model + loader, camera, mesh gen, and a wgpu viewport that draws lit volumes +
a grid are implemented. Added 2026-07-12: the **scenario browser**, the **timeline** with
trajectory + particle-frame playback in the viewport, and the **examples capture suite**
(offscreen PNG/MP4/GIF). Added 2026-07-13: **physics-derived material appearance** (transparency
from Beer–Lambert, reflectivity from Fresnel(n), a CIE transmission tint — glass renders
transparent + glossy straight from the Geant4 optics), an authored `viz_*` render-hint channel,
and the gated **reference GIFs** shown above. Fixed 2026-07-13: fluid clouds are remapped
z-up→y-up (the shaken glass stood on its side before), particle frames draw as camera-facing
sprite billboards (an upright body of water, not sparse dots), the camera frames the placed
volumes so the subject fills the frame, and the capture supersamples + builds the GIF from
lossless frames (no more background speckle). **Optics made legible (same day):** photon
trajectories render as glowing beam ribbons and clear glass renders see-through, so the beam reads
*through* the container; an authored `viz_shell` hint forces a clear glass shell for emphasis
(a "forced parameter, easy to disable"). **Added 2026-07-15:** medium/process-exact optical
playback, weak-beam intensity styling, preview/capture precision reports, per-particle RGBA
`material_frame` playback, adaptive lab-round telemetry, and true annular tube meshes (so a
beaker stays hollow). Typed `TRECH_VALUE` scenario controls now populate the right-side Options
panel through real engine inspection and feed validated selections back into batch runs. The
Inspector now edits bounded transport drafts and, since 2026-12-05, a live lab's running
scene (as patches); gizmos remain open.
`SceneModel → .js` exports transport drafts with their full provenance config; callback/companion reconstruction and
dependency packaging remain tracked in the [project roadmap](../AGENTS/studio/ROADMAP.md#studio-desktop-ui).
Corrected 2026-07-16: `lava_lamp.js` supplies a duration-independent persistent thermofluid case.
Geant4 material facts feed inferred coefficients used by a bounded-step 240-parcel solver; the
duration value only selects its horizon, and heater/ambient controls change its state evolution.
The committed Studio and classic GIFs share a separate default-condition 600 s, 100-tick /
101-state run compressed into ten display seconds. A matching 60 s horizon and a 310 K control
guard against duration-coupled or canned animation.
Nearby wax parcels now merge into a scenario-declared Gaussian-density surface instead of staying
as disconnected sprites. Studio extracts an interpolated mesh and sends it through the existing
WGSL surface shader; classic TRECH contours the same field with PyVista. The reconstruction leaves
all emitted centres untouched and is representation-only. A `fluid_necking` sub-contract adds
smoothstep-faded in-gap density only for parcel pairs already within the observer interface's
connection radius. It therefore grows/thins a continuous waist without changing component
topology. The prior fine interface remains independently measured (19 merges, 18 splits, 43/101
merged states), while the fluid interface records 8 merges, 10 splits, and 90/101 merged states.
The scenario now consumes cascade-
inferred 3D circulation, vorticity, lateral-plume strength, and interfacial velocity coupling.
Initial thermal fluctuations choose its convection orientation; the README centroid spans
38.73 × 36.52 mm, travels 123.41 mm laterally, and occupies 10/12 azimuth sectors instead of
remaining on the vertical axis. Its persistent lineage records 19 coalescences, 18 fissions, and
merged bodies in 43/101 states at the retained fine parcel scale; the fluid interface separately
records 8 merges, 10 splits, and 90/101 merged states.
Studio displays those simulated changes; it does not create them. Precision controls are independent:
parcel count refines a fixed wax inventory, maximum physics step refines integration, tick count
refines output sampling, and surface-grid spacing changes only the display. The validation's
480-parcel/0.2 s run agrees in aggregate with the 240-parcel/0.4 s baseline, demonstrating why
increasing particles alone is not a complete accuracy setting.
Camera bounds respect placed tube rotations and
frame the scene apparatus together with particle playback, preventing a tall lamp cap/base from
being cropped; capture also detects an installed-but-unusable `ffmpeg` and falls back cleanly.

## Precision and resources

Use **Scenario options → Particles and sampling** to change the points/cells emitted by a new run.
Shaken water offers **Simulation particle count ×** (4301 balanced; approximately 8841 at 2×,
same total water mass). Water/pentane offers **Display particle count ×** (260 water + 180 pentane
representatives balanced; 880 total at 2×). The furnace exposes cells per side, with total N³.
Beaker representatives are display sampling, not additional Geant4 events or improved learned physics.

| Control | Default / range | Effect |
| --- | --- | --- |
| Surface / mesh detail | 1× / 0.125–8× | Finer boundary sampling and mesh detail; no new simulation particles |
| Parcel merge radius | 1× / 0.5–2× | Wider/narrower Gaussian display kernels; larger values fuse nearby samples more strongly |
| Merge surface grid spacing (shaken-water options) | 2 mm / 0.5–4 mm | Smaller authored grid spacing gives a finer water surface |

Start with 2× particle sampling and 2× surface detail when more detail is needed; keep merge radius
at 1× to preserve the authored width. Radius changes can change apparent connections, not recorded
material identity or physical coalescence. The radius control is disabled for class grids. Automatic
rendering and the working allowance can reduce effective detail; turn off automatic rendering for
a fixed interactive detail. Preview export freezes the selected detail/radius/memory settings and
records them in its JSON sidecar. Simulation count changes require Run again.

The dock exposes continuous scenario refinement, predictive simulation time budgets and a
**Statistical precision** target. Set it to, say, 2 % and the engine stops the run once the mean
deposited energy per event is known to ±2 % (one standard error), after at least 30 events; the
event count stays the limit. It works in strict mode and starts from the scenario's own
`run.precisionTarget`. It is disabled when the scenario asks for more than one thread. The run
summary's **Statistical precision target** section shows how many events ran, why the run
stopped, and the precision it reached. This is the Geant4 tally's sampling precision, not a
model's accuracy. Automatic
preview detail responds to measured frame cost (the slower of CPU submission and, where the
adapter supports timestamp queries, the sampled GPU pass time), viewport size and estimated
resource budgets;
geometry tessellation and surface grids change, while emitted coordinates/time stay fixed. The
working allowance also controls preview trajectory loading and GPU cache lengths. Studio's own
GPU memory (its live buffers and textures) is measured and shown in the dock; cached playback
frames are dropped, oldest first, while it exceeds the allowance. Free video memory has no
WebGPU query, and this is not a hard process-memory cap. Capture CLI overrides are fixed.
See [adaptive precision](../docs/engine/adaptive_precision.md) for options and limits.

**Playback files stream from disk at any size.** Studio indexes `trech_hook_emits.jsonl`
when it contains fluid, material, electronic or nuclear frames, or reaches 64 MiB. A single
pass records each emit's location, hook, tag, event and step. Panels read payloads on demand.
Studio caches the last 256 ordinary payloads and keeps playback frames separately. Panels that
filter by tag first never load the payloads they skip. On a 459 MB glass-furnace run this opens
in 0.6 s with a 24 MB peak, against 4.1 s and 1.1 GB when loaded whole, and the run summary is
identical. Set `TRECH_STUDIO_STREAM_EMITS_BYTES` to select by file size alone. For example,
`0` streams every file and `67108864` restores the previous 64 MiB rule.
As before, emits appended after the output was opened appear when it is reopened.

**Particle playbacks from a streamed run load frames on demand.** When the emits stream from
disk, fluid, material and electronic probability playbacks index each frame's time, point
count and a few flags. Studio rebuilds the frame it shows from its emit and caches the eight
most recently used frames. Rebuilt frames have the same values as frames loaded in memory.
For a fluid playback, a 285 MB run of 300 frames with 20,000 particles each peaks at
90 MB instead of 2.7 GB; each newly shown frame takes about 21 ms to rebuild.

**Nuclear configurations share the eight-frame cache.** Studio reads the selected ensemble
record into memory once to index its configurations in a temporary file. Scrubbing then reads
one sample at a time. The Chemistry report shows configuration counts. Use the Emits panel
to inspect the full record. The timeline counts samples without assigning a physical time.

**Trajectory playback reads one track at a time.** Studio and capture use temporary disk
space for the ribbon vertices and times. Simultaneous hits stay in file order. The sort
index uses memory and the GPU still holds the displayed segments, so the preview budget
and the capture track and segment limits still apply. In a synthetic test with 240,000
segments, peak memory for loading and reading the arrays fell from 251 to 63 MiB. Small
particle runs may take longer to scrub because evicted frames need decoding again.
See the [measurements](../AGENTS/studio/workspace/ROADMAP.md#adaptive-precision-and-resources).

**Playback prefetches the next frames.** While a streamed frame is shown, a background thread
rebuilds the next frames (at least two) in the direction you are scrubbing (backwards when you drag the
cursor back), so timer-driven playback finds them ready. On a 57 MB run of 60 frames with
20,000 points each, played at 24 frames per second, the median wait for a new frame fell from
25.4 ms to 0.1 ms; only the first frame still waits for a rebuild. A jump to a distant frame
still rebuilds it on the spot. Set `TRECH_STUDIO_PREFETCH_FRAMES` to change how many frames are
prefetched (0 turns prefetch off); it never exceeds the cache, so the shown frame stays cached.

**Prefetched frames arrive with their surfaces.** Before a prefetched frame is drawn, Studio
still has to turn it into drawable geometry: bond and arrow line segments, the fused Gaussian
surface of a fluid, density isosurfaces and material boundaries. The background thread now
builds that geometry too, for the render detail, memory allowance and density display in force
when it was asked, so the viewport only uploads it. The result is the same geometry the
viewport would have built itself, and the same image. If you change the detail or the display
between frames, the next frame is built on the spot for the new settings. Surfaces are the
costly part: on 48 frames of 4,000 points with a fused surface (about 0.2 s to extract each),
a new frame took a median 236 ms on the viewport's thread and now takes 26 ms when playback
leaves the worker time to keep up (one frame every quarter second). At 24 frames per second the
single worker falls behind and the wait only halves (216 → about 110 ms), because one surface
takes longer to extract than a frame interval; with 1,000-point surfaces (about 0.1 s each) it
fell from 129 ms to 38 ms at 24 frames per second.

**Surfaces are built in worker processes, also for playbacks loaded whole (2026-12-14).**
Surface extraction is Python and NumPy work that holds Python's global interpreter lock, so a
second thread cannot run it at the same time, and it slows the viewport while it runs. Studio
now builds this geometry in separate worker processes. Each one works on a different upcoming
frame, and none of them competes with the viewport. Playbacks small enough to load whole get the
same background build as streamed ones. By default Studio starts half as many processes as the
machine has CPUs, between 1 and 4, and looks that many frames plus one ahead. Set
`TRECH_STUDIO_DERIVE_PROCESSES` to choose the count; `0` goes back to the single background
thread. On an M1 Pro with 4 processes, a 48-frame playback of 4,000-point fused surfaces at 24
frames per second now waits a median 30 ms per new frame when loaded whole (216 ms before) and
20 ms when streamed (234 ms with one thread). 1,000-point surfaces wait 12 ms. The image is the
same as a frame built on the viewport's thread. A jump to a distant frame still builds that frame
on the spot.

**The frames built ahead share a memory budget (2026-12-16).** Each frame built in the background
holds a copy of its points and the geometry built from them until it is shown, for a 4,000-point
fused surface about 5.6 MB (up to about 15 MB at finer surface detail). Studio now caps the
total held this way at 256 MB by default. Set `TRECH_STUDIO_DERIVE_BUDGET_MB` to change it (`0`
removes the cap). When the cap is reached, Studio builds fewer frames ahead. A frame that does
not fit is built when it is shown, as without background building, so the image never changes,
only the wait. One frame is always allowed, however large. On an M1 Pro, a 48-frame playback of
4,000-point surfaces at 24 frames per second holds at most 28 MB without a cap, so the default
changes nothing there. With a 24 MB cap it held 22.5 MB, with no longer waits. A cap smaller
than two frames (8 MB here) makes Studio build every frame when it is shown: a median wait of
128 ms per frame.


Chemistry's **States & particles** tab lists computed orbital energies/occupations and particle
counts; select an occupied or virtual state to inspect its recorded spatial probability. Nuclear
views group one nucleus and report species counts/RMS/radial distributions. **Calculate electronic
reference (RHF/6-31g)** delegates to the optional shared PySCF engine tool, then validates/runs
TRECH. Configure `TRECH_QUANTUM_PYTHON` if needed. These geometry-conditioned electronic results
are independent references, not Geant4 molecular dynamics. See
[calculation and limitations](../docs/studio/chemistry_probability.md#shared-electronic-reference-calculation-and-quantum-states).


**Field explorer:** move X/Y/Z sections through numeric density gradients, adjust the enclosed
finite-grid mass and log color window, inspect signed orbital phase lobes, and overlay a recorded
orbital on the joint density. The **redistribution** field compares joint and independently solved
isolated-fragment densities; its increase/decrease colors do not by themselves establish bonding.
[Controls, definitions and capture options](../docs/studio/chemistry_probability.md#explore-gradients-phase-and-density-redistribution).

The **Atomic core/valence reference (Ne)** Chemistry menu example opens a computed ten-electron
reference. **Electron levels** plots each occupied-energy group's nonuniform density through a
nucleus or its spherical radial distribution; the latter includes the 4πr² volume measure.
The cloud colors local recorded contributions and offers a cutaway section. Group energies,
occupations, nodes and spatial widths come from the independent RHF reference; no fixed shell
radii or circular orbits are supplied. [Details](../docs/studio/chemistry_probability.md#nonuniform-occupied-level-distributions-through-an-atom).
