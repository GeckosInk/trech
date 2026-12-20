# Fields and field evolution

[Documentation home](../README.md) · [Engine index](README.md) · [What is a field?](../concepts.md#field) · [Scientific foundations →](../research/foundations.md#continuum-fields-and-lattices)

`ctx.evolveField(spec)` asks the engine to advance a named scalar field to a supplied
physical time. A field here is a value for each spatial cell, for example temperature in kelvin.
The method may represent the same region internally at a different resolution and
map its results back to those cells. This API runs in predictive mode. Current calls
come from validation companions observing the lava lamp and the glass furnace.

## Walk through a lava-lamp frame

<img src="../../studio/previews/lava_lamp.gif" width="360" alt="Recorded wax motion from the lamp scenario used in the scalar-field comparison">

The replay shows the lamp’s parcel state. The validation compares carrier temperatures in a
separate output stream.

1. On frame zero the [lamp's validation companion](../../examples/scenarios/lava_lamp/lava_lamp.validation.js)
   supplies a cylinder and the bounding boxes of its horizontal slabs, plus the
   initial temperature of each slab. Transport properties include diffusivity and,
   for the flow candidate, viscosity. The companion uses the same field `name` on
   later calls so the engine can retain its state.
2. At each output time the companion supplies the heater and cooler exchanges,
   the wax heat load, and the carrier-column temperatures as the grading reference.
   The field's `time_s` is the scenario's physical time. Several internal lattice
   steps can fit between two calls.
3. The engine's registry creates candidates that can represent the field. Each
   predicts separately, then a shared arbiter chooses per cell from available
   predictions. Reference values arriving on the call are used to score those
   predictions and update the state for the next interval.
4. The companion writes `field_evolution` records. `field` contains the arbitrated
   values, `selection` identifies choices and `methods` reports each candidate. The
   final summary compares their shared coverage, errors and policy choices.

```mermaid
flowchart LR
    A["Previous observed field + current interval conditions"] --> B["Engine candidates predict"]
    B --> C["Arbiter selects by context and past evidence"]
    R["Reference at the new time"] --> D["Grade and update"]
    C --> D --> E["Next interval"]
    C --> F["Emit predictions and diagnostics"]
    D --> F
```

| Candidate | How it proposes the next field |
| --- | --- |
| `persistence` | Carries the previous state forward as a baseline. |
| `lattice_conductive` | Uses a D3Q7 scalar lattice for diffusion and exchanges, with zero-flux walls. Each step's exchange moves a cell toward its target by the fraction rate·dt, without passing it while that fraction is at most 1 (the [relaxation-source law](formal_laws.md)). A lattice method whose fraction would exceed 1 in any cell fails with a reason and drops out of the arbitration instead of overshooting; the committed lamp and furnace stay below 0.031. If a cell's value becomes non-finite (infinite or NaN), the lattice stops before that step changes anything and the method drops out with a reason naming the failing step; before 2026-11-30 a scalar-only lattice kept stepping and only its growing error removed it. The fraction is the explicit rate·dt, the same step the lamp's and furnace's reference columns take; the exact 1 − exp(−rate·dt) matched those references slightly worse. |
| `lattice_dirichlet` | The same lattice with the declared `boundary.walls` held at their values. It is a candidate only when walls are declared. The walls are the only place the field gains or loses its total, and a channel between two walls settles on the exact linear profile between their values (the [Dirichlet-wall law](formal_laws.md)). |
| `lattice_convective` | Couples D3Q19 flow and D3Q7 scalar transport with buoyancy. Each step adds exactly the buoyancy force's momentum to a cell and no mass (the [Guo-force law](formal_laws.md)), and the temperature is carried at the flow's velocity (the [advection-flux law](formal_laws.md)). The buoyancy is measured about the instantaneous mean temperature, so it sums to zero and a uniformly warming region gains no momentum from it (the [mean-buoyancy law](formal_laws.md)). Each step updates flow and temperature simultaneously from the start-of-step state, so their order does not matter (the [step-order law](formal_laws.md)). When walls are declared, its temperature lattice and its twin hold them by the same links as `lattice_dirichlet`, with a timestep short enough to place them as exactly (it then matches `lattice_dirichlet` on the two-wall conduction test), so a heated floor under a cooled roof can drive convection. Between such walls a still layer starts to roll at the Rayleigh number linear stability predicts: the lattice test finds the onset at Ra 1714 against 1708.5. Here Ra = g·β·ΔT·H³/(ν·κ) compares buoyancy with viscous and thermal damping across a layer of height H. If a cell reaches a non-positive density, a non-finite momentum or a non-finite temperature, the lattice stops before that step changes anything and the method drops out of the arbitration with a reason naming the failing step and the time of the last completed one, for example `lattice diverged (nonphysical state) in step 154 of 400, after t = 12.3 s` (the [stop law](formal_laws.md)). |
| `lattice_shallow_water` | Only for a field declared as a free-surface height (`properties.quantity: "free_surface_height"`, since 2026-12-05). A D2Q9 shallow-water lattice over the region's horizontal extent carries each column's depth and its depth-averaged velocity under the declared gravity (the body acceleration's z component), any horizontal acceleration (x, y) and the viscosity. The velocity is the method's own hidden state: it starts at rest, is never observed, and is kept when the depths are nudged to a reference, so the method carries a wave from one call to the next. It is excluded on any other field, on cells stacked in one column, with declared `boundary.walls`, or without downward gravity. See [Free-surface fields](#free-surface-fields). |
| `learned_operator` | Learns cell increments from earlier transitions. It abstains when a cell's context is outside its support, and (since 2026-12-08) when the cell's leverage under its law's fit exceeds 1: the law would extrapolate along a direction no training row pins down. See [Leverage](#leverage-extrapolation-the-box-cannot-see). |
| `neighbour_set_operator` | Learns one transport law from earlier transitions and applies it to every cell's set of face neighbours. For each neighbour it forms four pair terms from the two values: their difference *d*, *d* times their mean, *d* times the mean squared, and *d*·\|*d*\|. Each term is weighted by the shared face's conductance (area over centre distance) and summed over the set, so the order of the neighbours never matters. A declared wall the cell touches joins the set at the wall's value. One linear readout over these sums and the call's exchange and load drives is fitted by ridge regression. The mean-dependent and \|*d*\| terms enter only when a BIC test says they reduce the error enough. Because every cell uses the same law and every pair term changes sign when the two cells swap, what one cell gains its neighbour loses: a closed field keeps its volume-weighted total (the [neighbour-set law](formal_laws.md)). The fitted first weight is an effective diffusivity, reported in `inferred_transport` next to the declared one. A prediction never leaves the range of the field, its exchange targets and its walls before the load is added. It abstains before its first fit and where a cell is far outside the rows it was fitted on. |

<details>
<summary>What the neighbour-set operator infers: lamp and furnace, 2026-12-04</summary>

The operator reads its transport from the observed field rather than from the declared
property, so its weights are a measurement. Both runs below used the default settings and a
pinned compute budget.

| Run | Declared diffusivity | Inferred diffusivity | Exchange weight | Its RMSE, last window | Best lattice, last window |
| --- | --- | --- | --- | --- | --- |
| Lava lamp (600 s) | 18.1 mm²/s | 14.1 mm²/s | 0.81 | 0.016 K | 0.089 K |
| Glass furnace (150 ticks) | 7.4 mm²/s | 1.5 mm²/s | 0.57 | 12.3 K | 74.6 K |

An exchange weight below 1 means the reference relaxes more weakly than the declared rate.
The furnace's inferred 1.5 mm²/s agrees with the run's own pair conduction law
(0.004 s⁻¹ × 20² mm² ≈ 1.6 mm²/s), not with the declared value. That is evidence for the
queued finding that the furnace declares the wrong diffusivity. Both references are the
scenarios' own outputs (`reference_kind: "teacher"`), so these values describe the teacher.
They are not measured material properties. The furnace's later windows still show 12–14 K
error: one global law cannot follow the per-material operators after heating, and the
arbitration selects other methods there. The full record is in the
[lattice handbook](../../AGENTS/engine/lattice/AGENTS.md#neighbour-set-operator-on-the-lamp-and-the-furnace-2026-12-04).

</details>

<details>
<summary>Run a short lamp case and inspect its field output</summary>

```sh
./build/rel/trech run examples/scenarios/lava_lamp/lava_lamp.js \
  --strict-config --param duration_s=30 --param simulation_ticks=10 \
  --output build/rel/out_lamp_field
```

In `trech_hook_emits.jsonl`, look for `tag: "field_evolution"`. Read the initial
`payload.field`, then pick one cell and compare its later values in `payload.methods`
with the chosen method in `payload.selection`. Read the final `payload.summary` to
compare candidate coverage. The short run illustrates the output format. The longer
[recorded study](../../AGENTS/engine/lattice/AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19)
contains the phase-by-phase results and the compute budget.

</details>

## Free-surface fields

A field can also be the **height of a free liquid surface**: one declared cell per column of
liquid (cells must not overlap in x–y), each value the surface height in mm above the
region's bottom face. Declare it with `properties.quantity: "free_surface_height"` and a
downward body acceleration. For example, a validation companion grading a 400 mm basin filled
to 20 mm might declare:

```js
ctx.evolveField({
  name: "basin_surface", time_s: t, reference_kind: "analytic",
  region: { shape: "box", size_mm: [400, 20, 100] },
  cells: { min_mm: columnsMin, max_mm: columnsMax },   // 20 columns of 20 mm, z from 0 to 100
  values: heightsMm,                                     // about 20 mm each
  properties: { quantity: "free_surface_height", kinematic_viscosity_m2_s: 1e-4,
                body_acceleration_m_s2: [0, 0, -9.81] },
  reference: observedHeightsMm,
});
```

The scalar lattices need a diffusivity, so on such a field they are excluded with "no positive
scalar diffusivity declared" unless one is declared. `lattice_shallow_water` joins the
arbitration beside `learned_operator`, `neighbour_set_operator` and `persistence`.

**What the method solves.** The depth-averaged (shallow-water) mass and momentum equations
over a flat bed, by Zhou's D2Q9 lattice Boltzmann scheme (2004). Box faces are free-slip walls
(the liquid slides along them); a cylinder's side is a staircase of no-slip nodes. Its time step
makes the fastest long wave cross `options.wave_courant` (default 0.3, at most 1) of a lattice
cell per step at the highest declared level. Each call is reached exactly: the interval is split
into the fewest steps no longer than that, and the lattice is rescaled when the step changes,
keeping every column's depth and physical velocity. The equilibrium's moments, the force and
source terms, the nudge, the rescale and the non-negative starting state are proved in Lean
(the [shallow-water law](formal_laws.md)).

**What the tests show.** In `trech_shallow_water` the kernel keeps a lake at rest exactly and a
closed basin's volume to 1e-15, a box seiche oscillates within 0.01 % of √(gH)·π/L, the first
sloshing mode of a cylinder within 1.3 % of √(gH)·1.8412/R (the staircase wall), and a constant
horizontal acceleration a tilts the surface to the slope a/g. In `trech_field_evolution_free_surface`
the references are analytic solutions of the linearised shallow-water equations
(`reference_kind: "analytic"`) at 0.5 % of the depth:

| Reference (20 columns, calls every 0.05 s) | `lattice_shallow_water` | `learned_operator` | `neighbour_set_operator` | `persistence` |
| --- | --- | --- | --- | --- |
| Standing wave (seiche), 9 s | 0.00009 mm | 0.00014 mm | 0.0086 mm | 0.0085 mm |
| Travelling pulse (100 modes), 9 s | 0.0002 mm | 0.0030 mm | 0.0090 mm | 0.0098 mm |
| Basin set into constant acceleration from rest, 4 s | 0.0010 mm | 0.0071 mm | 0.031 mm | 0.030 mm |

The shallow-water lattice is selected for every cell of the pulse's later windows and for 93–100 %
of the accelerated basin's. On the seiche the learned operator wins after its first window and
is exact there: one standing mode makes each cell a damped oscillator, whose next value is an
affine function of its level and its recent change, the operator's own context. A travelling
pulse is not, which is where carrying a velocity matters.

**Limits** (each queued in the [lattice roadmap](../../AGENTS/engine/lattice/ROADMAP.md#priority-queue)):

- long waves only: no dispersion, so a wave whose length is not much larger than the depth
  (kH ≳ 0.5, such as the sloshing of a glass of water) runs too fast;
- verified against linear references only. At 5 % of the depth the lattice departs from the
  linear solution by about a tenth of a call's change, as nonlinear advection should, but no
  nonlinear analytic solution checks it yet;
- a compressive wave damps at (τ − ½)(1 − gH)k²/2 per step, about 2.7 times the ν k²/2 of the
  shallow-water equations at the default Courant number. That rate follows from the
  equilibrium's third moment (proved in Lean) and is measured to 0.1 %;
- below τ = 0.501 the lattice runs at that floor: water at 10 mm cells runs at about 5·10⁻⁶ m²/s
  instead of 10⁻⁶, and the summary reports `tau_floor_applied` and `lattice_viscosity_m2_s`;
- a flat bed, no wetting and drying (a column that empties fails the method), and a body
  acceleration that is constant over the run, so a shaken container cannot be declared yet.

## How selection uses evidence

The comparison is **prequential**. Predict from the evidence accumulated so far, score
against the new reference, then update. One learner per candidate estimates local log
error. The arbiter also tracks a recent global leader and uses the more detailed
per-context policy when its past results justify it. Within that policy a cell leaves the
leader only when the predicted advantage exceeds a margin: the combined standard error of the
two predicted errors, which shrinks as each error law gathers rows. So the policy never picks a
method predicted worse than the leader, and a kept leader is at most the margin worse than the
best method ([hysteresis law](formal_laws.md)). Until 2026-12-05 the margin was the spread of
single-cell errors, which on noisy cells kept most of them on the leader. Before evidence separates methods,
the lower median of distinct predictions is used. Evidence separates them once two graded calls
have (the arbiter's `evidence_calls` option), each with mean squared errors differing by more
than the error floor. A ranking from one call has no spread across calls, so one call does not
decide alone.

The first observation sets the clock for every lattice, including the coarser twin. For
example, a declaration at 32 s followed by a call at 36 s advances four seconds.
A call over **no elapsed interval** tests no prediction. Every
method returns the observed state up to its mapping round-off. Its rows still teach the error
laws their zero-drive limit, but it does not rank the methods and stays out of the run's totals
and phases. Until 2026-12-05 that round-off chose the second call's leader blind. On the furnace
that cost the heating window 44.9 K against 39.9 K now.

### Leverage: extrapolation the box cannot see

`learned_operator` checks two kinds of support before it predicts a cell. The box and joint
support tests ask whether the cell's context lies near the rows its law was fitted on. Since
2026-12-08 it also asks whether those rows pin down the law along the direction the cell differs
from them. That is the cell's **leverage** under the law's fit: h = φᵀA⁻¹φ, where φ is the
cell's basis row and A the regularised, weighted sum of the training rows' φφᵀ. Every training
row has h ≤ 1. A cell with h > 1 would be predicted from a coefficient that no row determines,
so the operator abstains there (`leverage_abstained_share` in the step reports and summary) and
the arbiter chooses among the other methods.

The lamp shows why the box is not enough. One of the learned operator's domains held 351 rows.
Exactly one of them, from the first call after the load appears, had a nonzero load drive
(3·10⁻⁶), and one heating-front row carried the exchange, exposure and load drives together.
The fit passed exactly through the lone row (its leverage 0.998), which left the load drive
with a weight of 370 per standard deviation. At call 56 cell 22 had a load drive of 5·10⁻⁶,
inside the box and near the joint support (remoteness 0.6), and its leverage was 5.7. The law
predicted a 3 K rise where the column rose 0.1 K. Abstention reduced the lamp's middle-window
root mean squared error (RMSE) from 0.0975 K to 0.0160 K in the original comparison.

The arbiter also checks leverage when estimating **how certain it is about each method's
error**. For a law with residual spread σ, basis size p and effective sample count n, the
standard error is σ√max(h, min(1, p/n)). The average variance factor sets a floor. A large
h widens the margin required to leave the leader even if the candidate itself can predict.

For example, at 50 s the lamp's learned operator missed one cell by just 0.003 K. Its
error estimate extrapolated so far that the previous policy switched to persistence,
which missed by 0.535 K. Accounting for local uncertainty lowered opening-window RMSE
on the cells covered by the operator from 0.0552 K to **0.0401 K**. The operator alone
scored 0.0548 K there. In the last window the arbiter still trails it slightly on those
cells (0.001214 K vs 0.001194 K).

Field exports now preserve both checks, including during frozen replay. An older state
without the inverse Gram matrix uses the average variance factor and skips the operator's
leverage check until refitting. Export a fresh state to include both checks from the first call.

Candidate failures and abstentions
are recorded. Compare candidates on common cells as well as checking how many cells
each covers. The oracle score uses the best prediction after seeing the answer and
serves as a diagnostic.

After grading, a lattice nudges its scalar toward the reference for the next interval.
It projects fine lattice cells onto each declared cell by overlap volume, then distributes
each reference residual back by that overlap. Aligned grids recover the reference means up
to rounding. If a fine cell straddles the boundary between two declared cells, it can take a
blend of their corrections and leave a residual. [Projection law](formal_laws.md)

<details>
<summary>What changes when there is no reference?</summary>

The selected field becomes the engine's next internal state. A coarser twin can supply
a self-consistency comparison for convection, which measures sensitivity between
discretizations. Scoring against an external reference instead measures agreement with
that reference. To compare across runs, a caller can export learned state and restore
it frozen. The numerical lattices start again from declared field values.
[Warm start and frozen contract](scenario_hooks.md#engine-field-evolution)

</details>

<details>
<summary>Does the lamp or furnace run on the returned field?</summary>

Both companions emit `feeds_back: false`. The lamp grades against its authored carrier
column, and the furnace grades against temperatures produced by its normal operators.
The results show one-step agreement with those teachers. Both declare
`reference_kind: "teacher"`, so the run summary carries `reference_kind: "teacher"`,
`independent_anchor: false` and a `grading_note` saying so. A field graded against an exact
solution declares `"analytic"` instead. The validation companion's
returned field stays outside the scenario state. Automatic discovery of fields from
a declared physical system is tracked in the
[field roadmap](../../AGENTS/engine/lattice/ROADMAP.md#priority-queue).

</details>

## Grade a frozen state at another temperature

Run the [transfer validator](../../scripts/validate_field_transfer.py) from the repository root
with a built engine and a fresh output directory for each case. It fixes the compute budget at
300 GFLOPS and excludes optional offline models so the candidate set stays the same.

```sh
python3 scripts/validate_field_transfer.py build/rel/trech lava_lamp build/field-lamp
python3 scripts/validate_field_transfer.py build/rel/trech glass_from_sand build/field-furnace
```

The first run sets `--param export_field_state=true`. The validator saves the final
`field_evolution` record's `payload.state` as `state.json`, without training rows. The
second sets `frozen_field_state` to that file and exports again to verify the learned
state stayed identical. The validator checks the saved file’s SHA-256 against the run’s
recorded data inputs. For a manual replay, pass a JSON string, for example
`--param 'frozen_field_state="build/field-lamp/state.json"'`. Both options require
`engine_field_evolution=true` (the default). Numerical lattices start from the new
conditions. Each prediction is graded before the methods observe the new reference.

Read `comparison.json` for the overall and three consecutive phase scores. A method
with `coverage` below 1 skipped cells. Compare its RMSE with `arbitrated_rmse_own` on
the same cells. The best **full-coverage** method must predict every graded cell.
Add `--require-gain` to exit with a failure if the frozen selection fails to beat that
method over the whole run. The report is still written.

| Training → held-out temperature | Frozen RMSE | Best full-coverage RMSE | Persistence RMSE |
| --- | ---: | ---: | ---: |
| Lamp 333.15 → 318 K | 0.06424 K | 0.06293 K | 0.19340 K |
| Furnace 1750 → 1820 K | 14.287 K | 14.842 K | 29.975 K |

The neighbour-set operator was the best full-coverage method overall in both runs.
The lamp lost its opening window and won the next two. The furnace won overall but
lost each window to a different best method. These are one-step comparisons against
the scenarios' own temperature predictions. Both companions keep the selected field
out of the simulation. [Phase results and remaining work](../../AGENTS/engine/lattice/ROADMAP.md#2026-12-20-field-transfer)

## Add a trained model as a candidate

A model trained offline can compete with the built-in methods without changing any scenario.
The engine treats it as a *field surrogate*: a frozen model that reads a cell's drives and
predicts how much the cell changes over the interval.

The contract is about inputs and outputs, not about a material. Inputs are any of the six
context drives (`diffusive_drive`, `exchange_drive`, `load_drive`, `recent_change`,
`field_level`, `exposed_fraction`), which are already divided by the *field span* (the range of
the initial values and exchange targets), plus `interval_s`. The single output is
`d_field_span`, the change divided by that span. Working in span units lets one model serve
fields in kelvin or in concentration alike.

1. **Record rows.** A validation companion passes `options: {record_transitions: true}` on the
   call that creates its field and emits each result's `transitions`, for example
   `ctx.emit("field_transitions", {rows: out.transitions})`. Each row is one cell over one
   graded interval.
2. **Train.** From the run directory:

   ```bash
   cd tools/torch && python -m trech_torch.train_surrogate --runs <run_dir> --source hook_emits --tag field_transitions --expand rows --inputs diffusive_drive,exchange_drive,load_drive,interval_s --outputs d_field_span --out-json field_model.json
   ```

   Add `--linear` for a least-squares model. The JSON carries its training domain.
3. **Give it to the engine.** Set `TRECH_FIELD_MODELS` to the file or to a directory of
   models, then run as usual. The summary lists the model as `surrogate:field_model` with its
   SHA-256 under `field_surrogates`, and files that do not meet the contract under `skipped`
   with the reason.

The arbiter judges the model by evidence like every other candidate. Outside the range of its
training rows the model abstains for that cell instead of extrapolating. For example, a model
trained without loads abstains on a cell that receives one. It learns nothing during a run,
so its errors on a new regime stay. Check its `selected_share`: in the engine test, a
surrogate selected for 0.2 % of cells still lowered the arbitrated error, because before any
evidence the arbiter takes the lower median of the candidates' predictions, and one more
candidate can move that median to another method's prediction
([median prior law](formal_laws.md#the-first-law-pairs)). Compare with a run without the model
before crediting it.

[Input and return schema](scenario_hooks.md#engine-field-evolution) ·
[Emit fields](output_schema.md#engine-field-evolution-emits) ·
[FieldEvolution source](../../src/ml/FieldEvolution.cpp) ·
[Candidate registry](../../src/ml/FieldMethods.cpp) ·
[Numerical verification tests](../../tests/test_lattice_continuum.cpp)
