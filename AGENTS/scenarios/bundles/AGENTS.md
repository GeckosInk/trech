# Scenario bundles and shared helpers — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [JavaScript host and live lab](../../engine/runtime/AGENTS.md) · [Scenario and process editing](../../studio/authoring/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

**Scenario bundles:** all 74 scenario entry points live in `examples/scenarios/<name>/` with
`<name>.js` (physics), `.view.js` (presentation), `.validation.js` (expectations and
validation-only declarations), and `.ui.js` (typed controls/Studio descriptions, data
categorization and rendering indications). A companion may record classic law-check verdicts in the run's `law_checks` with `TRECH_FORMAL_LAWS.record`, under the `validation` role (`analytic_compton_transfer` does; [formal laws](../../engine/formal/AGENTS.md)). Shared TRECH JS lives in `js/`; failure fixtures live in
`tests/fixtures/js/`. The C++ loader loads companions for roots and nested includes; CLI/library
and Studio share parameter validation. Source inventory includes companions. Contract:
[`docs/scenarios/scenario_bundles.md`](../../../docs/scenarios/scenario_bundles.md). Historical media identities are retained.
Every bundle has a generated section in
[`docs/validation/TRECH_current_scenarios_purity.md`](../../../docs/validation/TRECH_current_scenarios_purity.md). Adding,
removing or editing a bundle fails CTest `trech_scenario_purity_report` until it is regenerated with
`PYTHONPATH=tools/validation python3 -m trech_validation.purity`
([owner](../../tooling/validation/AGENTS.md)).

- **Accumulating hook scenarios MUST set `run.threads: 1`.** Hook-layer state that grows across
  events (MD baths, Bloch, reaction ledgers, fluid solvers) is non-reproducible under Geant4 MT
  because worker event-completion order varies. This is the single most common determinism bug.

### JS scenario bundles — [`examples/scenarios/`](../../../examples/scenarios) and [`js/`](../../../js)

The physics content: scenarios set `TRECH_CONFIG` (+ optional `TRECH_HOOKS`). The shipped set
doubles as the manual regression corpus and as Studio's test tree. Shared modules:
[`trech_trace.js`](../../../js/trech_trace.js) (host-neutral `TRECH_TRACE` logging API: inside
`trech` the engine's own object is returned, in Node it installs an environment-configured
implementation; see the [engine trace guide](../../../docs/engine/engine_trace.md)). Every
shared library opens a channel with the same three-way accessor (`TRECH_TRACE`, else
`require("./trech_trace.js")`, else a no-op) and never writes warn/error; reference solvers call
`TRECH_TRACE.authored("<library>.<step>")` per public step (channel table in that guide),
[`trech_helpers.js`](../../../js/trech_helpers.js) (constants, `spectra`,
`helpers.beamProfiles.spread` presets, `observer.linearClock`, and the common-library entry point),
[`trech_math.js`](../../../js/trech_math.js) (`helpers.math`: numeric bounds/coercion,
interpolation, rounding and finite-output checks),
[`trech_random.js`](../../../js/trech_random.js) (`helpers.random`: Mulberry32,
two-draw Box–Muller and stateless parcel noise), and
[`trech_material_facts.js`](../../../js/trech_material_facts.js) (`helpers.materialFacts`:
recorded optics plus comparison-only PubChem identity/lexical element checks).
[`trech_geometry.js`](../../../js/trech_geometry.js) (`TRECH_GEOMETRY`, standalone include) holds
procedural assembly generators and the read-only overlap/containment audit; it only emits volumes
in the engine's nested `shape`/`placement` form ([`geometry_procedural_assembly`](../../../examples/scenarios/geometry_procedural_assembly/geometry_procedural_assembly.js)
is the worked example). Every example scenario authors the neutral `environment` block; the
canonical config and its hash still serialize `detector`. The JS audit is an authoring pre-flight;
the engine's post-construction overlap check (provenance `geometry_overlap_check`) is the record
of what Geant4 actually built.
Imports consume no RNG; solver modules can load these dependencies independently. Mulberry32
remains callable and supplies `.uniform` for the same Gaussian sampler as `ctx.rng`; engine
methods retain their receiver and no spare Gaussian is cached. `observer.linearClock` retains
physical and playback clocks; piecewise clocks stay scenario-owned. Helper contracts are tested
through QuickJS in `tests/test_scenario_helpers.cpp`. No shared utility is a new material law.
[`trech_cad.js`](../../../js/trech_cad.js) (`TRECH_CAD`: ideal `vessel`/`capsule`/`plate` shapes with Geant4
volumes and a mesh, and `solid`, which gives a shape a material and drives `ctx.evolveSolid`),
[`trech_glass.js`](../../../js/trech_glass.js) (`TRECH_GLASS`: a glass from its batch, melt reaction and
cooling; its properties come from the cascade; see [solid bodies](../../engine/solids/AGENTS.md)),
[`trech_water_md.js`](../../../js/trech_water_md.js)
(`TRECH_WATER_MD.create(cfg)` — the shared rigid-SPC/E MD core: force loop, SHAKE/RATTLE,
velocity-Verlet; both bulk water and the D(T) sweep build on it),
[`trech_water_mw.js`](../../../js/trech_water_mw.js)
(`TRECH_WATER_MW.create(cfg)` — the coarse-grained mW water core: Stillinger–Weber two- and
three-body forces on a cell list, fixed sites, velocity-Verlet; plus `iceIhSites` and the
`chillPlus` per-molecule phase detector; `h2o_bulk_freeze_boil` builds on it), and
[`trech_foam_solver.js`](../../../js/trech_foam_solver.js) (`TRECH_FOAM.create(cfg)` — a
chemistry-agnostic **growing viscoelastic bonded-parcel network under standard gravity**: the
scenario supplies per-parcel `growthRatePerS`/`relaxRatePerS`/`strengthScale`/`dragPerS` and the
module grows bond rest lengths, creeps stress away, breaks bonds past the failure strain, solves
contact/wall/ground constraints, and lets detached fragments fall ballistically and land — so
leaning, cracking, shedding and where debris lands are consequences, never scheduled. Both foam
scenarios build on it; gravity enters as a labelled physical constant, every material coefficient
is cascade-inferred). Families (see
[Features](../AGENTS.md#features-and-recurring-development-pitfalls) for behavior/status):

| Family | Canonical scenarios | Guard (category) |
| --- | --- | --- |
| Fluids / H₂O MD | `h2o_molecule_stability`, `h2o_cluster_fluid`, `h2o_bulk_water`, `h2o_diffusion_temperature`, `h2o_bulk_freeze_boil`, `glass_of_water_shaken`, `lava_lamp` | `*_stable`/`*_structure`/`*_trend`/`glass_of_water_shaken_waves`/`lava_lamp_inferred_thermofluid` (`fluid`) |
| Optics | `viz_refraction_demo`, `validation_glass_of_water`, `glass_of_water_varied`, `glass_of_water_spectral`, `optics_surrogate_demo` | glass-of-water + `optics_surrogate_transport_applied` |
| Chemistry cycles | `testscenario_h2o_electrolysis_combustion`, `config_nitrogen_carbon_cycle`, `briggs_rauscher_oscillator`, `polyurethane_foam`, `elephants_toothpaste`, `glass_from_sand` | `h2o_electrolysis_combustion_cycle` + `h2o_cycle_operator_matches_reference`, nuclear cycle checks, `briggs_rauscher_oscillation`, `polyurethane_foam_expansion`, `elephants_toothpaste_eruption`, `glass_from_sand_material_creation` + `glass_operator_matches_reference` + `glass_set_conduction_matches_pair` + `glass_conservative_set_conduction_matches_pair` + `glass_message_passing_conduction_matches_resolved` |
| Molecular series | `molecular_01_ethane` through `molecular_06_acetamide` (incl. butane/dimethyl ether; shared `molecular_series.js`) | `test_molecular_series.py`, `test_particle_molecule.py`, `scripts/run_molecular_series.py` (12 runs), `scripts/validate_particle_molecule.py` (15 runs incl. 90,000 MC photons) |
| Biology / membranes | `testscenario_efflux`, `testscenario_osmotic`, `testscenario_pascal` | `efflux_first_order_kinetics` + `efflux_operators_match_reference`, `osmotic_shift_observed`, `pascal_principle_holds` |
| Quantum thermodynamics (experimental) | `gas_compression_heat` (`gas`: carbon_dioxide, nitrogen, argon, hydrogen) | `gas_compression_quantum_heat` + `gas_compression_quantum_heat_across_gases` (`fluid`); quantized rotational/vibrational levels relaxed through `ctx.react` detailed balance, graded against the exact quantum isentrope ([guide](../../../docs/scenarios/gas_compression_heat.md)) |
| Solid objects (experimental) | `glass_tumbler_flame` (`glass`: soda_lime, borosilicate; `cooling`: tempered, annealed) | `glass_tumbler_on_flame` + `glass_tumbler_across_glasses` (`materials`), CTest `trech_glass_solid`; a declared tumbler lifted from its batch chemistry, cooled, heated and broken by `ctx.evolveSolid` ([guide](../../../docs/scenarios/glass_tumbler_flame.md)). `glass_vessel_burst` (`wall_mm`, `fill_fraction`, `oven_temperature_k`): `glass_vessel_under_steam` + `glass_vessel_across_walls_and_ovens`, CTest `trech_brittle_solid_pressure`; a sealed capsule under its own steam ([guide](../../../docs/scenarios/glass_vessel_burst.md)) |
| CNT electronics | `cnt_band_structure`, `cnt_logic_gates` (+ `config_cnt_*_stub`) | `cnt_band_structure`, `cnt_logic_gates` (`cnt`) |
| Magnetic resonance | `testscenario_magnetic_resonance`(`_tissues`/`_imaging`/`_brain`) | `magnetic_resonance_*` (`resonance`) |
| Analytic cross-checks | `analytic_beer_lambert`, `analytic_csda_range`, `analytic_photo_fraction` (`energy_mev` param), `analytic_compton_transfer`, `analytic_pair_production` (`energy_mev` param) | `analytic_*_cross_check`, `analytic_photo_fraction_energy_sweep`, `analytic_pair_fraction_energy_sweep`, `analytic_photonuclear_fraction_giant_dipole`, `analytic_photonuclear_final_state` (`analytic`) |
| Cascade / ML | `cascade_multiscale_demo`, `surrogate_generic_demo`, `beaker_water_n_pentane` | `generic_surrogate_inference`, `beaker_water_n_pentane_inference` |
| Spectrum prediction (experimental) | `spectrum_prediction` (`selection`, `studio_mode`) | `trech_spectrum_prediction_js`, `scripts/validate_spectrum_prediction.py` ([branch](../spectra/AGENTS.md)) |
| Particle → observer (experimental) | `particle_observer_cascade` | `test_particle_observer.py`, `scripts/validate_particle_observer.py`, `scripts/validate_observer_rivals.py`; learned atomic/nano/meso transport, independent MC error gates and visible sparse-coverage warnings |

Lab bootstrap: [`examples/lab/`](../../../examples/lab). By-design failing demo: `include_error_demo.js`.

- **MT nondeterminism in accumulating hooks.** Symptom: a fixed-seed hook scenario gives different
  tallies across runs. Cause: Geant4 MT event order. Fix: `run.threads: 1`. Prevention:
  cross-check reruns are byte-identical.
