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

### The last error at the element

Two situations leave the arbiter without a good choice. The leader may **abstain** at a cell, or
the cell may be **unseen**: the arbiter was restored from an earlier run and every method's error
law is far outside the conditions it learned. Until 2026-12-23 the first case went to the next
method in the global order and the second always to the median prediction. Both ignore the best evidence
available, which is how each method did *at this very cell* one call ago.

Since 2026-12-23 the arbiter uses that evidence in exactly those two cases, once it has a ranking:

1. choose the predicting method with the lowest error of its own at this cell, read as described
   in [the next section](#two-readings-of-a-methods-own-errors);
2. if no own error is known there (the first call, or after an ungraded one): an unseen cell
   takes a method that [earned that](#where-no-error-is-known-a-method-that-earned-it), else
   the median, and any other cell of a restored arbiter takes the lowest predicted error among
   the laws that are not remote;
3. otherwise, the leader order.

For example, a furnace trained at 1750 K is replayed at 1600 K, where 90 % of cell selections are
unseen. If at one cell persistence missed by 0.2 K last tick and the set operator by 3 K, this tick
takes persistence there, while a cell at the heating front can take the set operator.

The rule has no tuning parameter. Its guarantee is proved in Lean: if every method's error at
the cell changes by at most δ between two calls, the chosen method's error is at most 2δ above the
best available ([last-error law](formal_laws.md)). It needs a graded call one interval back, so
it helps a deployment that is observed as it runs, not one left without references. The summary
reports `last_error_selection_share` and `near_law_selection_share` when they are used.

### When a cell counts as unseen

Every method has an **error law**: a small model, learned in the earlier run, that predicts how far
the method will be off in a given context. A law is **remote** at a cell when the cell's context lies
beyond the rows it was fitted on. It still returns a number there, but the number is an extrapolation.

How many remote laws it takes depends on what the arbiter is doing with them (since 2026-12-25):

- Under the **learned policy** the arbiter compares the predicted errors of all methods and takes the
  lowest. One remote law is enough to make the cell unseen, because one wrong promise wins the whole
  comparison.
- Under the **leader policy** it follows the method that did best lately and needs a law only where
  that method abstains. One law that holds will do, so a cell is unseen only when all are remote.

For example, an experimental furnace state had learned from the calm end of its runs that persistence
is almost exact. In the first interval at 1680 K its law promised an error of 0.0013 K on all 216
cells, far outside its support. The true error was 251 K, and the learned operator, 19 K off, was
passed over. Before this rule that state ended the run 22.6 K off; now it is 5.7 K off. (The state
came from a variant of the learned operator that forgets nothing. The states the engine saves today
follow the leader policy on both scenarios, so their results did not change.)

How far is remote? A law keeps up to 32 of its rows as landmarks and a radius: the largest distance
from a row to its nearest landmark. A context more than three radii away is remote. That fails for a
law with few rows. If all 19 of its rows are landmarks, the radius is zero, and a context halfway
between two of them counts as infinitely far. While fewer rows are left over than there are landmarks,
the error laws therefore use at least the average distance between neighbouring landmarks (since
2026-12-25). On test data, the share of ordinary new contexts called remote drops from all of them to
at most 8 %, and contexts that break the learned pattern are still caught.

Two shortcuts were measured and rejected. Ranking only the laws that hold made the same state worse
(31.6 K), because the best method may be among those left out. Treating one remote law as enough under
the leader policy too doubled the frozen lamp's error at all seven held-out temperatures. Lean states
both sides ([unseen law](formal_laws.md)): a comparison is good to within twice its worst law, and
neither keeping nor dropping a law that does not hold gives any bound.

### Where no error is known: a method that earned it

A restored arbiter has one more piece of evidence about an unseen cell: how its methods did over
*everything* it learned from. Until 2026-12-24 it ignored that and always took the **median** of the
candidates' predictions, as if it had learned nothing. That is safe when methods trade places
between regimes. It is costly when one method was better throughout. In the first interval of a
frozen furnace the median was off by 79 to 100 K, where the leader was off by about 0.00001 K.
(That leader is the learned operator, which imitates the scenario law it is graded against, so the
gap shows the cost of the median, not physical accuracy. The
[particle observer](../inference/particle_observer.md#two-trained-observers-as-rivals) shows the
same effect against independent Geant4 runs.)

The arbiter now compares each method with that median over the whole learning run and keeps three
totals per method: how many calls compared them, the summed log ratio of their squared errors, and
both summed squared errors. A method is **trusted** when all three speak for it:

- at least `evidence_calls` calls compared the two (default 2);
- the log ratio favours the method (it is usually closer);
- its summed squared error is no larger (it does not win often and lose badly).

An unseen cell takes the leader if it is trusted. Otherwise (since 2026-12-25) it takes the trusted
method with the best average log ratio per call among those that predict the cell, and the median only
when there is none. That matters when a run ends calm: the leader is then often persistence, which is
right while nothing happens and wrong as soon as something does.

For example, a method with errors of 0.01 K on most
calls and 5 K on a few is usually closer than a median that is always off by 0.5 K, but its total is
larger, so it is not trusted.

Older calls count as much as recent ones. The arbiter's other scores forget, because the next call
resembles the last one. An unseen context is a new place, not the next moment.

The rule adds no parameter. **It cannot promise that the new conditions resemble the learned ones.**
What is proved is this: if neither mean error moves by more than δ, a trusted method is at most 2δ
worse than the median ([transfer law](formal_laws.md)). The summary reports
`unseen_trusted_selection_share` (`unseen_leader_selection_share` until 2026-12-25). A state saved before 2026-12-24 lacks the totals and keeps
the median.

### Two readings of a method's own errors

The last error is the freshest evidence, and also the noisiest. Take a furnace cell that is nearly
steady: persistence misses by 0.10 K on every tick, while another method misses by 0.01 K on one
tick and 0.40 K on the next. After each lucky tick the last error picks the second method, and the
following tick pays for it. An average over earlier ticks would keep persistence. At a heating
front the opposite holds: the average still remembers the calm before the front, and only the last
error has seen the change.

Later on 2026-12-23 the engine began to keep both readings for every cell and method:

- the **last** error, from the last graded interval;
- the **mean** error: a geometric mean of all graded errors at the cell, in which each older
  interval counts 0.8 times the one after it.

It then asks the evidence which reading to use. On every graded call it scores the two methods the
readings would have picked, on just those cells that own errors decide, and keeps a decayed sum of
log(squared error of the last reading's picks / squared error of the mean's picks). While that
score is positive the mean is in use, otherwise the last error is. A new field starts with the last
error. An ungraded interval clears both readings and keeps the score.

No number was fitted for this. The factor 0.8 is the arbiter's existing `policy_forgetting`, and
the small floor added before each logarithm is the one its scores already use. The summary reports
`own_error_reading`: which reading is `in_use`, the `score`, and how many calls used the mean
(`mean_calls`) or were scored (`scored_calls`).

Neither reading could simply be fixed. Lean proves that each can be the wrong one
([error-reading law](formal_laws.md)), and the synthetic test shows it: under changing errors the
last reading's RMSE is 0.364 against 0.579 for the mean, and under noisy errors 0.753 against
0.523. Choosing by the score gives 0.399 and 0.490.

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
scored 0.0548 K there. (These are the 2026-12-20 figures; the last-error rule above changes them.)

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
python3 scripts/validate_field_transfer.py build/rel/trech lava_lamp build/field-lamp --law-checker build/rel/tests/test_formal_laws
python3 scripts/validate_field_transfer.py build/rel/trech glass_from_sand build/field-furnace --law-checker build/rel/tests/test_formal_laws
```

Each scenario trains once at its default temperature, then replays the frozen state at several
held-out temperatures side by side (`--jobs`, default 3; choose others with `--held-out 320 340`).
To learn at several temperatures first, name them in order with `--train-at 1750 1600`
([what that gives](#learning-at-more-than-one-temperature)).

The first run sets `--param export_field_state=true`. The validator saves the final
`field_evolution` record's `payload.state` as `state.json`, without training rows. Every
held-out run sets `frozen_field_state` to that file and exports again to verify the learned
state stayed identical. The validator checks the saved file’s SHA-256 against the run’s
recorded data inputs. For a manual replay, pass a JSON string, for example
`--param 'frozen_field_state="build/field-lamp/state.json"'`. Both options require
`engine_field_evolution=true` (the default). Numerical lattices start from the new
conditions. Each prediction is graded before the methods observe the new reference.

Read `comparison.json` for the overall and three consecutive phase scores. A method
with `coverage` below 1 skipped cells. Compare its RMSE with `arbitrated_rmse_own` on
the same cells. The best **full-coverage** method must predict every graded cell.
Add `--require-gain` to exit with a failure if any frozen selection fails to beat that
method over its whole run. The report is still written.

| Training → held-out temperature | Frozen RMSE | Before 2026-12-23 | Best full-coverage RMSE |
| --- | ---: | ---: | ---: |
| Lamp 333.15 → 318 K | 0.03187 K | 0.06424 K | 0.06293 K |
| Lamp 333.15 → 325 K | 0.04171 K | 0.08731 K | 0.08844 K |
| Lamp 333.15 → 343 K | 0.07100 K | 0.16777 K | 0.16496 K |
| Lamp 333.15 → 350 K | 0.09949 K | not run | 0.19243 K |
| Furnace 1750 → 1600 K | 5.750 K | 11.261 K | 10.800 K |
| Furnace 1750 → 1680 K | 7.212 K | 12.653 K | 12.553 K |
| Furnace 1750 → 1715 K | 7.002 K | not run | 13.013 K |
| Furnace 1750 → 1785 K | 7.575 K | not run | 14.180 K |
| Furnace 1750 → 1820 K | 7.568 K | 14.287 K | 14.842 K |
| Furnace 1750 → 1850 K | 7.224 K | not run | 15.296 K |
| Furnace 1750 → 1880 K | 8.613 K | 14.997 K | 13.580 K |

The [last-error rule](#the-last-error-at-the-element), its
[two readings](#two-readings-of-a-methods-own-errors) and, since 2026-12-24, the
[trusted leader](#where-no-error-is-known-a-method-that-earned-it) account for the difference.
The last one only acts where a cell has no error of its own yet, which is a run's first interval: it
lowers every furnace result by 7 to 11 % and leaves the lamp's unchanged. Five more
temperatures (lamp 312, 329 and 338 K, furnace 1550 and 1640 K) were run as well.

Read the windows too. Over all 16 held-out temperatures there are 48 windows. 46 beat the best
full-coverage method and two tie it exactly (1820 and 1850 K last, where one method is chosen
everywhere). None loses. With the last error alone, five furnace windows lost to persistence. Add
`--require-windows` to fail when any window is worse than the best full-coverage method.

Three cautions:

- **Some wins are thin.** At 1680 K the last window is 0.42060 against 0.42066 K.
- **The mean reading costs something at the furnace's start.** Up to 2026-12-23 its opening window
  was up to 6 % worse than with the last error alone (1820 K: 14.24 against 13.42 K), because the
  mean can come into use one call before a jump. The trusted leader has since taken that window to
  13.11 K, but the late switch remains. The engine beats the best full-coverage method in every furnace
  opening, by 17 to 37 %.
- **One method can still be better where it predicts.** On the cells the learned operator covers,
  that operator alone is more accurate in three of nine frozen furnace openings (1680, 1715 and
  1785 K, by up to 4 %; it was eight before 2026-12-24) and at the lamp's 343 and 350 K.

These are one-step comparisons against the scenarios' own temperature predictions. Both companions
keep the selected field out of the simulation.
[Window results and remaining work](../../AGENTS/engine/lattice/ROADMAP.md#2026-12-24-unseen-leader)

### Learning at more than one temperature

A field can go on learning where an earlier run stopped. The validator does this when `--train-at`
names several temperatures; they are learned in the order given, and the last state is then frozen and
graded as above:

```sh
python3 scripts/validate_field_transfer.py build/rel/trech glass_from_sand build/field-furnace-two --train-at 1750 1600 --held-out 1550 1680 1820 1880
```

By hand, the first run sets `export_field_state=true` and `export_field_rows=true`, and the second
loads the saved state with `continue_field_state` instead of `frozen_field_state`. The rows matter: a
learned model without the examples it was fitted on can predict but not refit, so a state saved without
them is refused. The two options exclude each other.

**Today a second temperature does not help.** It makes the frozen result worse at every held-out
temperature (overall RMSE):

| Learned at | Furnace 1550 K | 1680 K | 1820 K | 1880 K | Lamp 312 K | 325 K | 343 K |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| One temperature (furnace 1750 K, lamp 333.15 K) | 5.291 | 7.212 | 7.568 | 8.613 | 0.0233 | 0.0417 | 0.0710 |
| Two in turn (then 1600 K, 350 K) | 6.655 | 8.127 | 9.881 | 10.722 | 0.0420 | 0.0854 | 0.1594 |

The runs still beat the best full-coverage method overall, but in four of the seven the first window
does not.

The reason is that the engine's learners forget: each call counts a little less than the next, which is
what lets a running field follow its own changes. After the second run almost nothing of the first is
left, and what remains describes the calm end of the second. An operator that forgets nothing does gain
from a second temperature on the furnace, but it spoils the lamp's first interval, so the engine does
not use it yet. The [measurements](../../AGENTS/engine/lattice/ROADMAP.md#2026-12-25-two-learning-temperatures)
and the [next step](../../AGENTS/engine/inference/ROADMAP.md#comparing-only-laws-that-hold-2026-12-25)
are recorded. Until then, learn at one temperature near the ones you will deploy at.

### Check the arbiter's laws on the recorded runs

Each run also sets `record_field_arbitration=true`, so every `field_evolution` record carries an
`arbitration_record`: the exact inputs the arbiter saw on that call and what it chose. With
`--law-checker`, the validator replays those records through a fresh copy of the saved state and
checks the properties proved in Lean on the real deployment rather than on synthetic data:

- each call's choice is the one the saved state makes for that call alone;
- other references, no references, or the calls in reverse order change nothing;
- both readings of the own errors equal the ones recomputed from the earlier calls' predictions and
  references, and the one in use is the one the score names;
- a cell decided by own errors takes the lowest one, and its error stays within the 2δ bound;
- an unseen cell without an own error takes the leader when the saved totals trust it, else the best
  other method they trust, and the lower median exactly when they trust none.

All 16 held-out runs pass (2,206 calls, 313,872 cell selections; the mean was in use on 1,031 of
the calls). To replay one run by hand:

```sh
build/rel/tests/test_formal_laws --recorded-arbitration build/field-lamp/held_out_318k/trech_hook_emits.jsonl build/field-lamp/state.json
```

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
