# Shared TRECH JavaScript modules

Reusable authoring, inference adapters, process libraries and labelled comparison solvers live
here. They are dependencies, not runnable scenarios. `TRECH_INCLUDE` resolves their imports
relative to each module. Scenario bundles live in [`examples/scenarios/`](../examples/scenarios).
See [the bundle contract](../docs/scenarios/scenario_bundles.md).
`trech_ml.js` holds the host-neutral ML model definition/search library and registry resolver
shared with the `tools/ml` CLI ([contract](../docs/inference/ml_models.md)).
`trech_formal_laws.js` (`TRECH_FORMAL_LAWS`) holds classic Compton and Beer–Lambert references for validation companions, each naming its optional Lean pair, with law-check records; `TRECH_FORMAL_LAWS.record(checks)` writes them into the run's `law_checks` ([guide](../docs/engine/formal_laws.md#law-checks-in-run-outputs)).
`trech_molecular_levels.js` (`TRECH_MOLECULAR_LEVELS`) turns a declared molecular structure
(atom positions, nuclear spin, vibrational fundamentals) and Geant4's isotope masses into quantized
level ladders: a rigid rotor whose rotational constant `B = ħ²/2I` comes from the geometry, harmonic
modes with their degeneracies, and the nuclear-spin classes (even/odd J, held at their normal
fractions). For nitrogen it gives B = 1.990 cm⁻¹, against 1.998 cm⁻¹ measured. Its `reference`
namespace (partition-function heat capacity and entropy, the exact isentrope, classical
equipartition) is validation-only and records `ctx.authored` use
([gas compression guide](../docs/scenarios/gas_compression_heat.md)).
`trech_glass.js` (`TRECH_GLASS`) describes a glass from its batch of raw materials, the melt reaction
and how it is cooled; `TRECH_GLASS.define("soda_lime", { cooling: "tempered" })` returns a material.
Its properties come from cascade models that read the composition Geant4 reports.
`trech_cad.js` (`TRECH_CAD`) holds ideal shapes (`vessel`, the closed `capsule`, `plate`) and `solid`, which gives a shape a
material and lets the engine evolve the object through `ctx.evolveSolid`
([guide with an example](../docs/scenarios/glass_tumbler_flame.md#use-the-glass-and-the-shapes-in-your-own-scenario)).
`trech_geometry.js` (`TRECH_GEOMETRY`) generates procedural assemblies (grids, rings, layer
stacks, concentric shells) as plain engine volumes and audits them for overlaps/containment
before the config reaches Geant4; it decides no physics.
