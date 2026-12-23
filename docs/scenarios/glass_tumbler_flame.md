# A glass of water on a flame

[Documentation index](../README.md) · [Scenario index](README.md) · [Scenario catalog](catalog.md) · [Hook reference: `ctx.evolveSolid`](../engine/scenario_hooks.md#ctxevolvesolid)

Source: [`examples/scenarios/glass_tumbler_flame/`](../../examples/scenarios/glass_tumbler_flame)
(added 2026-12-23). Status: experimental, purity grade C.

<img src="../../tools/viz/demos/glass_tumbler_flame.gif" width="720" alt="A tempered tumbler of water on a flame shatters into splinters; charts show the stress, the temperatures and where the stored energy goes">

## What it asks

TRECH usually climbs: it starts from particles and lifts their behaviour to the scale you can see.
This scenario goes the other way, as a designer does. It declares an **ideal object**, a tumbler with
a radius, a height and a wall, and says what it is **made of**. The object must then behave as that
material does, from the small scale up. We call this the *CAD inverse*.

The question is what a flame does to the full tumbler, and the answer depends on the glass:

| Glass | Cooling | Tension left inside the base | What happens |
| --- | --- | --- | --- |
| Soda-lime | tempered (quenched by air jets) | 37.2 MPa | breaks after 20.0 s into 3480 pieces, the largest 7.7 % of the glass |
| Soda-lime | annealed (cooled slowly) | 0.35 MPa | breaks after 3.5 s; the base falls out, one piece keeps 87.5 % |
| Borosilicate 3.3 | tempered | 14.1 MPa | holds for the full 60 s |
| Borosilicate 3.3 | annealed | 0.11 MPa | holds for the full 60 s |

The scenario never says when, where or whether the glass breaks. Only the declared batch and cooling
differ between the rows.

## Run it

```bash
build/rel/trech run examples/scenarios/glass_tumbler_flame/glass_tumbler_flame.js --output out_tumbler
```

```bash
build/rel/trech run examples/scenarios/glass_tumbler_flame/glass_tumbler_flame.js --param 'cooling="annealed"' --output out_tumbler_annealed
```

Tempered soda-lime takes about 70 s on an Apple-silicon laptop, annealed 55 s, borosilicate 20 s.
The recording is about 115 MB when the glass shatters. Use a new output folder for each run, because
records are appended. To watch it, open the run in Studio, or render it as described in the
[capture guides](../media/README.md).

`trech inspect` lists the parameters: `glass`, `cooling`, `wall_mm`, `water_level_mm`,
`water_temperature_k`, `flame_temperature_k`, `flame_film_w_m2k`, `flame_radius_mm`,
`heating_limit_s` and `mesh_mm`. The flame film coefficient matters most. It says how strongly the hot
gas hands its heat to the glass. At 250 W/m²K (the default, a hard burner jet) the tempered tumbler
breaks after 20 s, at 220 after 27.5 s, and at 190 it survives 70 s, just below its strength.

## Use the glass and the shapes in your own scenario

Two shared modules do the work, and neither knows about flames or water. Save this next to the other
scenarios as `examples/scenarios/cup/cup.js` and run it from the repository root, because the glass loads
its models from `data/glass_material/`:

```js
TRECH_INCLUDE("../../../js/trech_glass.js");
TRECH_INCLUDE("../../../js/trech_cad.js");

const glass = TRECH_GLASS.define("soda_lime", { cooling: "tempered" });
const cup = TRECH_CAD.vessel({ innerRadiusMm: 30, heightMm: 90, wallMm: 3.5, baseMm: 3.5 });
const body = TRECH_CAD.solid({ name: "cup", shape: cup, material: glass });

globalThis.TRECH_CONFIG = {
  determinism: { mode: "predictive" },
  materials: [body.geant4Material()],
  materialProbe: { enable: true, materials: [glass.name] },
  geometry: { volumes: body.volumes() },
  models: body.models(),
  beam: { particle: "geantino", energyMeV: 0, direction: [0, 0, 1] },   // no radiation: one event is one step
  run: { nEvents: 60, seed: 7, threads: 1 }
};
globalThis.TRECH_HOOKS = {
  onRunStart(ctx) {
    body.create(ctx);
    while (!body.form(ctx, 100).done) {}          // the object's own making: it cools
  },
  onEventEnd(ctx) {
    const seen = body.advance(ctx, { dt_s: 0.5, exchanges: [{ surface: "outside", film_w_m2k: 50, ambient_k: 900 }] });
    ctx.emit("cup", { phase: seen.phase, failure_index: seen.failure_index });
  }
};
```

This cup is warmed evenly from all sides by 900 K gas for 30 s and stays whole: its weakest scratch
starts at 66 % of its strength, from the quench alone, and ends at 62 %.

- **[`js/trech_glass.js`](../../js/trech_glass.js)** describes a glass from its chemistry and its
  making. The batch (`silica_sand`, `soda_ash`, `limestone`, `borax` …) melts into oxides and gives off
  CO₂ and water; atoms are counted through the reaction. Declare your own glass by passing
  `{ batch, densityGcm3, toughnessMpaSqrtM }` instead of a preset name.
- **[`js/trech_cad.js`](../../js/trech_cad.js)** holds ideal shapes: `vessel`, `capsule` (closed) and `plate`, each with
  Geant4 volumes and a mesh. `solid` makes a shape out of a material. Any object with the small
  interface listed at the top of that file can be a material, so other materials can follow.

## From the batch to the break

1. **Atoms (Geant4).** The oxides' elements become a Geant4 material. The run's material probe returns
   the number density of each element, and every model below starts from those.
2. **Network (nano).** `ctx.cascade` predicts how tightly the ions pack and how much energy the bonds
   hold per volume.
3. **Bulk glass (micro).** From those it predicts stiffness and thermal expansion. `ctx.evolve` gives
   conductivity, heat capacity and viscosity against temperature. Two viscosity models share one role,
   and the engine picks by composition; the scenario never names one.
4. **The object's making (macro).** The tumbler starts at 950 K, free of stress. As its skin stiffens
   before its core, cooling locks stress in: the skin ends in compression, the inside in tension. Fast
   cooling leaves a lot (tempered glass), slow cooling almost none. Nobody declares "tempered".
5. **Flame and water.** Hot gas heats the base from below while the water holds its upper face near its
   own temperature. The hot side wants to be larger than the cold side, and that pulls on the cold side.
6. **The break.** Scratches weaken the surface. When the pull at a scratch reaches its strength, a crack
   starts there. How far it runs and whether it forks depends on the stored elastic energy.
7. **After the break.** Pieces and water fall, collide and spread under gravity.

Steps 4 to 7 are one engine method, [`ctx.evolveSolid`](../engine/scenario_hooks.md#ctxevolvesolid).

## What is measured, and against what

`glass_tumbler_summary` carries the result and its `validation` block. The checks of the default run:

| Check | Result | Reference |
| --- | --- | --- |
| Stiffness (Young's modulus) | 61.7 GPa (−14 %) | 72 GPa, measured container glass |
| Thermal expansion | 8.84 ppm/K (−2 %) | 9.0 ppm/K, measured |
| Temperature of 10¹² Pa·s | 837 K (−1 %) | 846 K, measured |
| Tension inside the quenched base | 37.2 MPa (−1.3 %) | 37.7 MPa, a plate frozen in its slowest cooling mode |
| Heat balance of the glass | closed to 10⁻¹¹ of the heat | conservation |
| Energy balance of the break | closed to 10⁻⁶ of the stored energy | conservation |
| Where it breaks | the water side of the base | the side the temperature difference pulls on |

For borosilicate: stiffness 57.8 GPa against 64 (−10 %), expansion 3.32 against 3.3 ppm/K, conductivity
1.00 against 1.2 W/mK (−17 %), heat capacity 779 against 830 J/kgK (−6 %), and quench tension
14.1 against 12.8 MPa (+10 %).

The two suite cases are `glass_tumbler_on_flame` (the default run) and `glass_tumbler_across_glasses`
(all four glasses, a `family_sweeps` gate). CTests `trech_glass_solid`, `trech_brittle_solid_*` and
`trech_debris_dynamics` check the modules and the engine method on smaller bodies.

**Where the stored energy goes.** The tempered tumbler holds 1.13 J of elastic energy when it cracks.
Afterwards 0.21 J is still stored in the pieces and 0.22 J is motion. Opening the cracks took 0.14 J,
crack faces knocking together 0.08 J, and 0.47 J went into ringing too fast for the mesh to carry.

## Limits

- **The property models are not trained on measurements or on Geant4 transport.** They are distilled
  from published composition formulas, and Geant4 supplies the composition they read. The stiffness
  formula is known to read low; it is not adjusted to fit.
  [Teachers and errors](../../tools/torch/README.md#glass-property-distillation)
- **Declared, not predicted:** density, fracture toughness, the depth of the scratches and the stress
  intensity at which a crack forks (twice the toughness).
- **No measured break is compared.** The table at the top shows contrasts between glasses. Treat the
  times and stresses as this model's answer, not as a forecast for a real tumbler.
- **Cracks follow the mesh.** Pieces below about 5 mm are not resolved, and piece counts and break times
  shift by several per cent with small changes (halving the heating step gives 3310 pieces instead of
  3480). Opening cracks take only about 60 % of the toughness times their area.
- **The flame is a boundary condition**, hot gas with a film coefficient, not combustion.
- **The water is one well-mixed parcel** with an authored first-law balance. It does not press on the
  glass while it cracks, and steam plays no part: the glass breaks from its own stress, not from
  pressure. [A sealed vessel that bursts](glass_vessel_burst.md) is a different experiment.
- **Do not try this at home:** glass really does shatter on a flame.

Each limit is queued in the [solid-body roadmap](../../AGENTS/engine/solids/ROADMAP.md#priority-queue) or
the [process roadmap](../../AGENTS/scenarios/processes/ROADMAP.md#priority-queue).

## The same glass, cooled slowly

<img src="../../tools/viz/demos/glass_tumbler_flame_annealed.gif" width="720" alt="The annealed tumbler loses its base while its wall stays on the tripod and the water pours out">

Without the quench's stored stress there is six times less energy to spend. Cracks tear the base out,
the wall stays standing on the ring and the water pours through.
[Studio replay of the tempered tumbler](../../studio/previews/glass_tumbler_flame.gif)

In both films the colour of the glass is a false colour for temperature (clear at 300 K, orange from
800 K), and playback slows by about a million while the cracks run. The printed clock is the physical time.

## Sources

- Stiffness: A. Makishima and J. D. Mackenzie's formula, with the constants and the bias over 155
  measured glasses from [Shi et al., *Acta Materialia* 195 (2020) 252](https://par.nsf.gov/servlets/purl/10188596).
- Expansion: [Appen's additive factors](https://glassproperties.com/expansion/Old-Thermal-Expansion-Models.htm).
- Measured glasses: [physical properties of glass](https://en.wikipedia.org/wiki/List_of_physical_properties_of_glass)
  (viscosity curves, expansion, density, stiffness) and the
  [DURAN data sheet](https://psec.uchicago.edu/glass/schott_DURAN_datasheet.pdf).
- Viscosity (Lakatos 1972), heat capacity (Richet) and Poisson's ratio: coefficients entered from memory
  and checked only against the measured glasses above, not against the original papers.
- Cracks fork at about twice the stress intensity that starts them:
  [Auburn dissertation on glass crack branching](https://etd.auburn.edu/handle/10415/8444); the branching
  constant of about 2 MPa√m: [NASA report](https://ntrs.nasa.gov/api/citations/19980137602/downloads/19980137602.pdf).
- Tempered glass breaks finer the more elastic energy it stores:
  [Glass Structures & Engineering (2018)](https://link.springer.com/doi/10.1007/s40940-018-00091-1).
