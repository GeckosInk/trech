# A sealed glass vessel in an oven

[Documentation index](../README.md) · [Scenario index](README.md) · [Scenario catalog](catalog.md) · [Hook reference: `ctx.evolveSolid`](../engine/scenario_hooks.md#ctxevolvesolid) · [The open tumbler](glass_tumbler_flame.md)

Source: [`examples/scenarios/glass_vessel_burst/`](../../examples/scenarios/glass_vessel_burst)
(added 2026-12-23). Status: experimental, purity grade C.

<img src="../../tools/viz/demos/glass_vessel_burst.gif" width="720" alt="A sealed glass capsule, half full of water, heats on a stand in an oven and bursts into splinters; charts show the pressure, the pull on the glass and where the work of the pressure goes">

## What it asks

A glass capsule is half filled with water, sealed and put in a hot oven. Nothing can get out, so the
pressure climbs as the water warms: at 100 °C the steam alone pushes as hard as the air outside, at
200 °C fifteen times as hard. Does the glass hold?

[The open tumbler](glass_tumbler_flame.md) breaks from stress inside the glass. Here something pushes
on it. The scenario declares the vessel, its glass, what is sealed inside and the oven. It never says
at what pressure, when or whether the vessel bursts:

| Vessel | Oven | What happens | Closed-form burst pressure |
| --- | --- | --- | --- |
| Annealed, 2 mm wall (default) | 525 K | bursts at 2.42 MPa after 34 min, water at 493 K | 2.51 MPa |
| Annealed, 3 mm wall | 525 K | bursts at 3.96 MPa after 74 min, water at 521 K | 3.94 MPa |
| Tempered, 2 mm wall | 525 K | holds at 4.15 MPa, as hot as the oven makes it | 5.25 MPa |
| Annealed, 2 mm wall | 470 K | holds at 1.52 MPa, as hot as the oven makes it | 2.69 MPa |

Pressures are above the air outside (one atmosphere is 0.1 MPa). Tempering helps because the quench
leaves the skin pressed together by 30 MPa, and the steam has to undo that before it can pull on a
scratch.

## Run it

```bash
build/rel/trech run examples/scenarios/glass_vessel_burst/glass_vessel_burst.js --output out_vessel
```

```bash
build/rel/trech run examples/scenarios/glass_vessel_burst/glass_vessel_burst.js --param 'cooling="tempered"' --output out_vessel_tempered
```

A run that bursts takes about a minute on an Apple-silicon laptop and records about 100 MB; one that
holds takes about half a minute. Use a new output folder for each run, because records are appended.

`trech inspect` lists the parameters: `glass`, `cooling`, `wall_mm`, `fill_fraction`,
`oven_temperature_k`, `oven_film_w_m2k`, `heating_limit_s` and `mesh_mm`. The oven temperature sets the
highest pressure the water can reach. The film coefficient, how strongly the oven hands over its heat,
mostly sets how long it takes.

## From the oven to the burst

1. **The glass** is lifted from its batch exactly as for [the tumbler](glass_tumbler_flame.md#from-the-batch-to-the-break):
   Geant4's element densities, then learned models for stiffness, expansion, heat and viscosity, then
   its own cooling in the engine.
2. **The sealed water.** A learned operator (`sealed_water_state_operator`) turns the heat the water has
   taken into its temperature, the pressure and the space it leaves free. It was fitted to the
   international equations for water and steam, with the sealed air added as an ideal gas. A second one
   (`sealed_water_film_operator`) says how fast a wet wall hands its heat to the water.
3. **The pressure pushes on the glass.** Each step the scenario passes that pressure to the engine as a
   load on the vessel's inner surface: `loads: [{surface: "inside", pressure_mpa}]`. The engine solves
   the stress it causes together with the thermal and the locked-in stress.
4. **The burst.** When the pull at a scratch reaches its strength, a crack starts and the pressure
   drives it. The engine counts the work the pressure does and reports how far the glass has moved
   out. The steam loses pressure as it expands into that space.

## Put a pressure on your own object

`loads` works with any declared solid and any named surface. In the hook of the
[tumbler guide's cup](glass_tumbler_flame.md#use-the-glass-and-the-shapes-in-your-own-scenario), add
it to the call:

```js
const seen = body.advance(ctx, { dt_s: 0.5, loads: [{ surface: "inside", pressure_mpa: 1.5 }] });
```

The pressure acts for that call only. The next call names it again, with a new value if it has changed,
or leaves it out to release it. `TRECH_CAD.capsule({ innerRadiusMm, bodyMm, wallMm })` is the closed
shape used here: a tube between two half spheres, with the surfaces `inside` and `outside`.

## What is measured, and against what

`glass_vessel_summary` carries the result and its `validation` block. The checks of the default run:

| Check | Result | Reference |
| --- | --- | --- |
| Burst pressure | 2.42 MPa (−3.5 %) | 2.51 MPa, closed form (below) |
| Where the crack starts | the same scratch | the first scratch to give way in the closed form |
| Pressure of the sealed water | 2.522 MPa (+0.6 %) | 2.508 MPa, steam table plus the sealed air |
| Heat the water has taken | +0.3 % | energy difference in the steam table |
| Heat balance of the glass | closed to 2·10⁻¹² of the heat | conservation |
| Energy balance of the burst | closed to 2·10⁻⁶ of stored energy plus work | conservation |

**The closed form.** Lamé's equations give the stress in a thick tube and a thick sphere per unit of
pressure. Near the seam a correction accounts for the round ends widening less than the tube. Two
stresses exist before the steam adds its own: what the cooling left, and what uneven warming causes,
because the wall above the water runs hotter than the wall below it. The reference takes the wall
temperatures from the run and everything else from formulas. It then finds the scratch that gives way at the
lowest pressure. Ignoring uneven warming gives 2.68 MPa, so here it costs the vessel about 6 % of its strength.

The two suite cases are `glass_vessel_under_steam` (the default run) and
`glass_vessel_across_walls_and_ovens` (the four rows of the first table). CTests
`trech_brittle_solid_pressure` and `trech_glass_solid` check the load itself: thin and thick tubes
against Lamé, a tube that bursts, and the energy balance with the work of the pressure in it.

**Where the energy goes.** Only 0.13 J is stored in the glass when it gives way. The steam then does
171 J of work on it: 141 J becomes motion, 14 J is lost where crack faces knock together, 15 J is
ringing too fast for the mesh, and 0.3 J opens the cracks. The tempered tumbler, which has nothing pushing it, stored
1.13 J in all.

## Limits

- **A real burst would be more violent.** At 220 °C the water is far above its boiling point, and once
  the pressure is gone a good part of it flashes to steam. That is not modelled, so the film stops 1.5 ms after
  the glass has come apart and the speeds (up to 560 m/s) are not a forecast.
- **The expansion while the glass comes apart is an authored law**, `p V^1.3` constant, reported as
  `glass_vessel_burst.gas_expansion`. The engine supplies the volume. Steam does not leak through the
  cracks or push on their faces, and once the pieces are loose no pressure acts on them.
- **The number of pieces is set by the mesh.** The steam has far more energy than the cracks need, so
  the glass breaks almost everywhere it can: 3885, 5571 and 11100 pieces with mesh sizes of 6, 5 and
  3.5 mm (540 K oven). Do not read the count as a prediction.
- **Scratches are drawn at random** from a declared distribution, per point of the mesh. Another mesh is
  another vessel: those three burst at 3.10, 2.24 and 2.67 MPa. Compare each with its own closed form.
- **No measured burst is compared**, and the water models are fitted to published equations, not to Geant4
  transport.
- **Left out or declared:** the film of steam and air on the dry wall (25 W/m²K), the weight of the water
  (0.5 kPa against megapascals), and the vessel's weight on its stand while it is whole.
- **Do not try this at home.** Heating a sealed glass vessel is dangerous.

Each limit is queued in the [solid-body roadmap](../../AGENTS/engine/solids/ROADMAP.md#priority-queue),
the [process roadmap](../../AGENTS/scenarios/processes/ROADMAP.md#priority-queue) or the
[migration ledger](../../AGENTS/scenarios/migrations/ROADMAP.md#priority-queue).

## Sources

- Saturation pressure, densities and heat content of water: the IAPWS supplementary release SR1-86
  equations, checked against steam-table values at 293, 373, 473 and 573 K.
- The wall-to-water film uses standard correlations with a table of saturated-water properties entered
  from memory. [Teachers and errors](../../tools/torch/README.md#glass-property-distillation)
- Steam table of the validation companion: the usual engineering values, 20 to 300 °C.
- Thick tube and sphere: Lamé. Seam and uneven warming: bending theory of cylindrical shells
  (Timoshenko, *Theory of Plates and Shells*).
