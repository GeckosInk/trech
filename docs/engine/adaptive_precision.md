# Adaptive precision and work budgets

TRECH has no fixed three-level simulation or inference limit. Scale bands describe physical
scales; each band can contain any number of models. Precision presets remain convenient
starting points, with continuous refinement and explicit work bounds alongside them.

## Scenario precision

<img src="../../studio/previews/lava_lamp.gif" width="360" alt="Studio replay of the lava-lamp scenario used to demonstrate refinement factors">

For scenarios using `TRECH_HELPERS.precision.resolve`, pass any finite positive factor relative
to the balanced reference:

```sh
build/dev/trech inspect examples/scenarios/lava_lamp/lava_lamp.js --refinement 1.375
build/dev/trech run examples/scenarios/lava_lamp/lava_lamp.js --refinement 1.375 --output build/refined_lamp
```

The same helper accepts `factor: 1.375` in its JS specification. Counts multiply and time/grid
steps divide by the factor according to the scenario's axis declarations. Scenario minima,
maxima, integer rounding and explicit per-axis overrides still apply. The actual axes travel
in config/provenance/scores; a factor differing from the requested preset is labelled `custom`.
A CLI request on a scenario that does not use the helper fails explicitly. Refinement cannot
add absent physics or turn an illustrative model into a validated model.

## Prediction depth

`ctx.cascade(seed?, modelNames?, options?)` accepts optional deterministic limits:

```js
const prediction = ctx.cascade(undefined, undefined, {
  maxStages: 24,                 // 0 or omitted: all declared stages
  targetOutputs: ["response"]  // optional: stop when all these facts exist
});
ctx.emit("prediction", prediction);
```

Stages execute in ascending scale bands. Within each band the first dependency-ready model
runs next, preserving registration order among ready peers; reverse-declared chains work too.
Each model runs at most once. Cycles and absent inputs remain blocked, and higher-band facts
cannot feed a lower band. `maxStages` counts successful model evaluations. Skipped stages publish
no synthetic output and add no inference count. The trace records `skipReason`; `__cascade`
adds `stagesLimited`, `targetsReached` and `stopReason` when options are supplied. Missing target
facts are reported as `targets_unavailable` when no work limit stopped execution. Strict mode
still returns `null` before inference. These limits apply to `ctx.cascade`; batched operators
retain their existing material-selection and complete-call semantics.

## Predictive simulation time

```sh
build/dev/trech run experiment.js --events 100000 --time-budget 2.5 --output build/timed
```

The scenario must select `determinism.mode: "predictive"`. The equivalent config field is
`run.timeBudgetSeconds`; zero/absent keeps fixed work and historical config serialization.
Timed runs use a serial Geant4 manager and record `run.threads: 1`. Strict runs reject timing
budgets; a machine-dependent stopping decision cannot satisfy their fixed-work reproducibility.
UI/macro runs and persistent lab kernels reject this batch-only option.

`SimulationBudget` measures full event cost and uses an EWMA to stop before starting an event
estimated not to fit. At least one event completes. It is a **soft** bound: Geant4 initialization
and model loading are excluded, and one long event or hook callback can exceed the allowance.
Run-end hooks/output flushing also take time. No physics or inference result is replaced with
an approximation to meet a deadline.

Run-start metadata retains the requested count. Run-end scores and provenance report actual
`n_events`, `requested_events`, `time_budget_seconds`, `simulation_wall_seconds`, and
`stop_reason` (`time_budget` or `event_limit`). The scene manifest is updated to the actual
count. Config JSON/hash retains the requested workload and budget. Studio displays both counts.
The live lab's existing measured rounds-per-tick planner remains available independently.

## Statistical precision target

```sh
build/dev/trech run experiment.js --events 100000 --precision-target 0.02 --output build/precise
```

A precision target stops the run once its main tally is statistically precise enough, instead
of after a fixed number of events. After each event the engine adds that event's total deposited
energy, the same per-event value behind `system_event_edep_*`. It stops (after that event, like
the time budget) once the standard error of the mean is at most the target fraction of the mean.
For example, 0.02 means the mean deposit per event is known to ±2 % (one standard error).
`--events`/`run.nEvents` stays the upper limit.

The equivalent config block is `run.precisionTarget: {relativeStderr: 0.02, minEvents: 30}`.
`relativeStderr` must be in (0, 1), and `minEvents` (at least 2, default 30) keeps a few lucky
early events from ending the run. The block is serialized only when set, so other configs keep
their bytes. The CLI flag sets `relativeStderr` and keeps the config's `minEvents`, or 30.

Unlike the time budget, the stop depends only on the events themselves. The run uses a serial
Geant4 manager, so the stopping event is a function of the seed and the config. Strict runs accept
a precision target and still replay byte for byte. `run.threads` above 1 is refused, as are lab,
UI and macro sessions. A run whose events deposit nothing (mean 0) never reaches a target and
runs every event. Since 2026-12-21 the tallies must also show some spread: while every event
so far has given the same value, the standard error is exactly 0, which says nothing about the
real error, so the run keeps going. This matters most for the fraction tallies below. With a
single primary per event each tally is 0 or 1. If 95% of photons cross a slab, the first 30
events are all 1 in about 21% of runs (0.95³⁰), and those runs used to stop at event 30
reporting ±0%. They now continue until the first 0 arrives and the estimate means something.
`achieved_relative_stderr` still reads 0 while `reached` is false. Both stops can be combined;
the run ends at whichever comes first. The rule and the running mean and variance behind it
have a [Lean pair](formal_laws.md), `Trech.Methods.Welford`.

This is the engine's estimate of its own Monte Carlo **sampling** error. It says nothing about
whether a physics model or a learned operator is accurate.

Scores carry `precision_target` (schema `trech_precision_target_v1`: `tally`
(`event_edep_mev`), `relative_stderr`, `min_events`, `reached`, `events`, `mean_mev`,
`achieved_relative_stderr`, which is null before two events or with a zero mean), plus
`requested_events` and `stop_reason` (`precision_target`, `time_budget` or `event_limit`).
Provenance carries the target on `run_start`, and the outcome and `stop_reason` on `run_end`.
Measured on a 1 MeV photon beam into a 200 mm water world: a 5 % target stopped after 564 of 4000
events, with an achieved 4.997 % that equals the run's own
`system_event_edep_stderr_mev / system_event_edep_mean_mev`. `tests/test_precision_target.py`
(CTest `trech_precision_target`) checks this, strict replay, the CLI flag, an unreachable target, a
zero-deposit beam and the threads refusal.

### Watching one scored volume

By default the stop watches the whole event's deposit. When the quantity you care about is the
dose in one part of the setup, name that volume instead (2026-12-01):

```sh
build/dev/trech run experiment.js --events 100000 --precision-target 0.1 --precision-volume slab --output build/precise
```

or `run.precisionTarget: {relativeStderr: 0.1, volume: "slab"}`. The volume must be a geometry
volume with `scoreEdep: true`, since the engine tallies per-event deposits only for those. The
run then stops once the slab's per-event deposit mean is known to ±10 %, using the same estimator
as that volume's `volume_event_edep.slab` statistics. An unknown or unscored volume, an empty
name, or a volume with no target is refused before Geant4 starts. Scores and provenance name the
tally (`volume_event_edep_mev`) and the `volume`. A total-deposit target writes neither key, so
its records keep their bytes. Measured: a 30 mm water slab across a 1 MeV photon beam reached
10 % after 1036 events, while the whole-event deposit reached it after 137. The slab sees fewer
and sparser interactions, so its estimate needs more events.

### Watching the transmitted fraction

For a shielding or attenuation question, the quantity that matters is how many primaries get
through, not how much energy stays behind. Name that tally instead (2026-12-02):

```js
run: { nEvents: 100000, precisionTarget: { relativeStderr: 0.05, tally: "primaries_transmitted_fraction" } }
```

After each event the engine adds the fraction of that event's primaries that reached the world
boundary (0 or 1 for a single-particle gun) and stops once that mean is known to ±5 %. The
mean is the run's `primaries_transmitted_fraction`, and for one primary per event the achieved
error is the binomial `sqrt(p(1-p)/(n-1))/p`. Measured: 50 keV photons in a 200 mm water world
(about 43 % leave it) reached 5 % after 531 events. A low transmission needs many more events,
since the relative error grows as `p` shrinks; a beam that is never transmitted (mean 0) never
reaches the target. `--precision-tally primaries_transmitted_fraction` sets it from the command
line. `primaries_uncollided_fraction` instead watches the primaries that reach the boundary
without interacting, the narrow-beam attenuation quantity (measured: 1 MeV photons in the same
world, about 46 % uncollided, reached 5 % after 467 events). `--precision-tally event_edep_mev`
returns a run to the total deposit. Either fraction cannot be combined with
`volume` or `--precision-volume`, which choose a deposit tally, and an unknown tally name is
refused before Geant4 starts. Scores and provenance name the tally, and scores report the mean
as `mean` (a fraction) instead of `mean_mev`. The deposit tallies may be spelled out
(`"event_edep_mev"`, or `"volume_event_edep_mev"` with a `volume`); they are stored as the
default, so such a config keeps the default's bytes.

### Watching how often a volume is hit

`tally: "volume_hit_fraction"` with a `volume` watches whether each event deposited any energy in
that scored volume: the engine adds 1 for an event with a deposit there and 0 otherwise, and stops
once the share of hit events is known to the target. It answers "how often does the beam reach
this detector?" rather than "how much energy does it leave there?":

```js
run: { nEvents: 100000, precisionTarget: { relativeStderr: 0.05, volume: "slab", tally: "volume_hit_fraction" } }
```

The mean equals 1 minus the volume's own `volume_event_edep.<volume>.zero_fraction`, and the
achieved error is the binomial `sqrt(p(1-p)/(n-1))/p`. Measured: 1 MeV photons through a 30 mm
scored water slab (about 15 % of events deposit in it) reached 5 % after 2280 events. The
command-line form is `--precision-tally volume_hit_fraction --precision-volume slab`. Without a
volume it is refused before Geant4 starts; the volume must be a geometry volume with
`scoreEdep: true`, as for the volume deposit tally.

## Studio and captures

The **Precision and resources** dock exposes continuous scenario refinement, predictive time
budgets, a **Statistical precision** target (percent; it passes `--precision-target`, starts
from the scenario's own `run.precisionTarget`, and is disabled for multi-threaded scenarios),
surface/mesh detail, Gaussian parcel merge radius, target frame rate and a preview
working-memory allowance. Typed particle/cell counts live in Scenario options and require a rerun.
Automatic rendering adjusts detail smoothly from measured CPU preparation/submission cost,
with an eight-observation cadence and hysteresis. Viewport pixel area, particle count and the
working allowance also bound tessellation. Sphere/tube meshes and surface extraction grids
change detail; emitted positions, radii, bonds, vectors and time remain unchanged. Surface
kernel width and threshold retain authored values at merge radius 1×. An explicit 0.5–2× radius
override scales Gaussian sigma only, disables authored neck samples and can change apparent
connections. Emitted membership, positions, original topology counts and physical state remain
unchanged. Class-grid boundaries ignore the radius control; surface detail changes their sampling.
The panel reports the recorded particle count, actual detail and timing.

**GPU time is measured where the device allows it.** When the graphics adapter offers
WebGPU's `timestamp-query` feature (Metal on Apple Silicon, most Vulkan and D3D12 drivers),
Studio asks for it and times the viewport's main render pass on one frame in eight: the GPU
writes a timestamp at the start and end of the pass, and Studio reads the difference back after
the frame is submitted. The detail control then schedules on the slower of the CPU
preparation/submission time and this GPU pass time, because the two overlap rather than add up.
So a scene that is cheap to submit but expensive to draw now lowers its detail. The panel shows,
for example, `CPU frame 1.8 ms · GPU pass 0.06 ms (timestamps, 1 frame in 8)`; without the
feature it says `GPU time unmeasured:` and the reason, and scheduling uses CPU time alone, as
before. A sampled frame waits for the GPU to finish, which is why only one frame in eight is
timed. The pass time covers the main pass only, not presentation or other passes.

The default working allowance uses physical RAM where available (portable fallback: 256 MiB).
It determines trajectory loading/segment limits and GPU cache lengths. This is an estimate,
not a hard RSS/VRAM cap: WebGPU exposes no query for the video memory a device has free.

**Studio's own GPU memory is measured** (since 2026-12-19). The graphics library Studio uses
(wgpu-py) counts every live buffer and texture with its exact size, adding it when Studio creates
one and subtracting it when Studio releases it. Studio sums them and the panel shows, for
example, `GPU memory 12.4 MiB measured (Studio's buffers and textures)`. The figure covers every
Studio renderer in the process (the viewport and any offscreen capture), not the driver's
overhead or other programs. Studio also enforces the allowance with it. Recently shown playback
frames stay on the GPU so that scrubbing back is instant. Their number is first bounded by an
estimate of one frame's size. After each frame is shown, if the measured total still exceeds
the allowance, Studio drops the oldest cached frames until it fits or each cache holds only
its newest entry. That happens, for instance, when a large scene, trajectories or a density
volume already occupy most of the allowance, which the per-frame estimate cannot see. The frame
on screen always stays drawn. The panel's precision info reports `gpu_resource_bytes` (with
buffer and texture parts), `gpu_cached_frame_entries` and `gpu_cache_evictions_measured`, the
number of cached frames dropped this way. Studio streams playback records at any size
and other emit files from 64 MiB by default. [Playback storage](../../studio/README.md#precision-and-resources)
covers the frame cache and temporary disk use for trajectories. Changing the allowance
affects trajectory loading the next time the recording is opened or its default stream reselected. Truncation remains
visible in the precision report. Capture settings are fixed for reproducibility:

```sh
PYTHONPATH=studio python -m trech_studio.capture --run build/run --out build/capture \
  --trajectory-limit 12000 --segment-budget 1200000 --render-detail 2 --render-memory-mib 512 \
  --merge-radius-scale 1.1
```

Zero trajectory/segment limits request all recorded samples. Omitting the new capture options
keeps the historical capture detail and limits. Fixed representation choices enter the sidecar;
ordinary captures do not adapt to transient frame timings or update reference GIFs.
Preview exports use the selected dock values with fixed detail, rather than silently reverting
to defaults. The classic material GIF CLI accepts the same `--render-detail` and
`--merge-radius-scale` switches and writes `<gif stem>.render.json` with its display overrides.

`glass_of_water_shaken` exposes `particle_count_factor` in [0.25,2] as a spatial axis. It resolves
an approximate requested count to an actual integer fill lattice (4301 balanced, 8841 at 2×),
adjusts spacing/kernel support and preserves the balanced total water mass. Its `render_grid_mm`
in [0.5,4] is a separate representation axis. `beaker_water_n_pentane` (including the Studio wrapper)
exposes `particle_count_factor` in [0.25,4] as representation only: 440 balanced water/pentane
representatives become 880 at 2×; display sigma and spacing scale with representative spacing.
The 60 Geant4 events, physical volumes and cascade endpoint stay fixed. Furnace `cells_per_side`
remains the spatial control, with N³ total cells. Larger counts/refined displays do not establish
physical convergence; full-horizon convergence at new shaken-water counts remains open.

## Evolvo model definitions and search

[Evolvo](https://github.com/Geckos-Ink/evolvo) is pinned as `thirds/evolvo`, an optional Python
source dependency (MIT). Initialize it with `git submodule update --init thirds/evolvo`.
The C++ runtime and Studio do not import it. The generic `search_structure(score, ...)` adapter
accepts a validation-loss callback and evolves bounded MLP width/depth definitions using actual
GFSL genomes, mutation and crossover. The caller can set generation, population, depth, width
and soft time bounds. Fixed-work searches preserve seeded Python/NumPy RNG state. Evolved
control-flow programs are rejected before execution.

With NumPy and optional PyTorch installed, the offline trainer harvests TRECH outputs, trains
candidate structures, selects on validation runs and tests the selected weights on untouched
runs. The three sets must contain disjoint run directories. Use Geant4-driven training labels
for learned physical predictions; comparison-only teachers remain comparison data.

```sh
PYTHONPATH=tools/torch python -m trech_torch.evolve_structure \
  --runs build/training --validation-runs build/selection --test-runs build/test \
  --source hook_emits --tag observations --inputs input_a,input_b --outputs response \
  --max-depth 16 --max-width 128 --max-parameters 200000 --time-budget 60 \
  --out-json build/evolved_response.json
```

Candidate fitting is atomic, so the search time bound can overrun by one candidate. The exported
portable `generic_surrogate_v1` includes the selected structure/search provenance, measured input
domain and final test accuracy, and is usable by the existing C++ loader. Search loss is
selection data, never reported as independent test accuracy. This is an offline tool; it does
not replace running models automatically. The ordinary surrogate trainer also supports
`--depth N` (default 2) for any positive hidden-layer count.
