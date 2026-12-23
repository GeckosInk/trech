# Solid bodies — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [JavaScript host and live lab](../runtime/AGENTS.md) · [Reusable solution and material processes](../../scenarios/processes/AGENTS.md) · [Playback and rendering](../../studio/rendering/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

## Goal

The "CAD inverse" of the thesis: a scenario declares an ideal object (shape, material, how it was
made) and the object behaves as its material does from the small scale up. The material's
properties are lifted by the [cascade](../inference/AGENTS.md) from the composition Geant4 reports.
This branch owns what happens to the *object*: heat, residual stress, cracking and falling apart.
Contract for scenario authors: [`ctx.evolveSolid`](../../../docs/engine/scenario_hooks.md#ctxevolvesolid).
Users: [`glass_tumbler_flame`](../../../docs/scenarios/glass_tumbler_flame.md) (thermal and residual stress) and
[`glass_vessel_burst`](../../../docs/scenarios/glass_vessel_burst.md) (steam pressure), both 2026-12-23.

## Source map

| File | Owns | Test (CTest) |
| --- | --- | --- |
| [`BrittleSolid`](../../../include/trech/core/BrittleSolid.hpp) | linear-tetrahedron body: implicit heat, Maxwell relaxation, static equilibrium under pressures on named surfaces, explicit fracture with cohesive cuts | [`test_brittle_solid.cpp`](../../../tests/test_brittle_solid.cpp) (`trech_brittle_solid_*`) |
| [`DebrisDynamics`](../../../include/trech/core/DebrisDynamics.hpp) | rigid pieces and a free-surface liquid under gravity on supports (position based) | [`test_debris_dynamics.cpp`](../../../tests/test_debris_dynamics.cpp) |
| [`SolidProcess`](../../../include/trech/core/SolidProcess.hpp) | JSON contract, phases and hand-over between the two | through [`test_glass_solid.py`](../../../tests/test_glass_solid.py) (`trech_glass_solid`) |
| [`JsRuntime.cpp`](../../../src/js/JsRuntime.cpp) `jsHookEvolveSolid` | binding, one process per `name` for the run | same |
| [`trech_cad.js`](../../../js/trech_cad.js), [`trech_glass.js`](../../../js/trech_glass.js) | shapes, meshes, Geant4 volumes; glass chemistry and forming | same |

## Points to keep stable

1. **The body's state decides the phase.** `intact → fracturing → debris` never comes from a scenario.
   No argument asks for a break, a crack path or a piece count.
2. **No material name and no scenario in C++.** Properties arrive as numbers or tables. The glass lives in
   `trech_glass.js`, whose object is any material with the interface at the top of `trech_cad.js`.
3. **Residual stress is a consequence.** `relax()` removes deviatoric stress at rate G/viscosity(T).
   "Tempered" and "annealed" only name how fast `trech_glass.js` cools. Never add a stress profile.
4. **Every joule of the break is booked.** `initialElastic + pressure work = elastic + kinetic + cohesion +
   contact + damping` holds to 3·10⁻³ of the left side at every step (measured worst 1.1·10⁻³, end 10⁻⁶;
   burst tube 2·10⁻³ and 4·10⁻⁵).
   The pressure's work uses the same half-kick speeds as the losses.
   Losses use the leapfrog's own half-kick speeds; a lagged speed or a contact force booked as a loss
   breaks the balance. `surfaceEnergyJ` is a comparison and not a term of it.
5. **Deterministic, no inference, no random draw.** It runs in strict mode. Piece counts are sensitive
   to small changes, so tests grade energies and contrasts, never an exact count.
6. **The film exchange is explicit in the film coefficient.** `heat()` is implicit in temperature for a
   given coefficient. A coefficient that depends steeply on the wall (boiling) must be linearised by the
   caller, as `wallExchange` in the tumbler does; otherwise the wall temperature oscillates.
7. **Relaxation steps stay near 2 K** around the transition (`trech_cad.js` `form`), or the residual
   stress is wrong by more than the 3 % quoted in the roadmap.

8. **A pressure is a load for one call.** `setPressure` replaces all pressures; `loads` left out means none.
   It follows the surface as it moves and is part of the pull that decides whether a crack opens. It never
   enters the cracks and stops when the pieces come loose. A push that does not balance is carried by
   the body's own inertia, because the static body has no supports: do not read support reactions from it.
9. **The caller owns what makes the pressure.** The engine reports `swept_cm3` per loaded surface; how a gas
   answers that volume is the scenario's operator or its authored law.
10. **Pieces driven by pressure are as small as the mesh.** The work exceeds what cracks need a hundredfold, so
    counts follow the mesh size (about three tetrahedra per piece). Never grade them.

## Fracture in short

A flawed vertex starts a crack at K_IC / (1.12 √(πa)). A vertex ahead of a crack is cut when its largest
principal stress reaches the mean opening stress a K_IC tip gives over its patch, or when the crack's own
opening behind it implies K_IC. The second rule lets a crack cross a compressed skin thinner than the mesh.
Cuts follow element faces no faster than half the Rayleigh speed, may fork above `branching_ratio` · K_IC,
and hand their force back linearly while they open.

## Checks

```bash
ctest --test-dir build/rel -R "brittle|debris|glass_solid" -j 6 --output-on-failure
```

The unit tests compare heat against the exact slab series, thermal bending and a quenched plate against
closed forms, thin and thick tubes under pressure against Lamé (hoop within 2.5 %, displacement 0.3 %), a
burst tube against its closed-form pressure, crack speed against its bound and the energy balance against zero. A changed constant
needs the tumbler and vessel blocks (four runs each) of [`run_validation_suite.sh`](../../../scripts/run_validation_suite.sh) too.
