# Water and fluid comparisons — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

## Choose a subcategory

| Scope | Context | Work remaining |
| --- | --- | --- |
| Foam mechanics and validation | [AGENTS.md](foams/AGENTS.md) | [ROADMAP.md](foams/ROADMAP.md) |
| Lava lamp thermofluid | [AGENTS.md](lava/AGENTS.md) | [ROADMAP.md](lava/ROADMAP.md) |

Related owners: [Project workflow and shared status](../../project/ROADMAP.md) · [Scenario law migration ledger](../migrations/ROADMAP.md).

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P1** · R2 · A particle-derived (Geant4-trained) water operator that freezes, replacing the literature mW potential (closes the engine-thesis gap of the freeze/boil program). ([detail](#water-phase-program-h2o_bulk_freeze_boil))
- **P2** · R5 · Measure a boiling point: liquid–vapour coexistence at 1 atm (barostat or slab with a pressure observable). ([detail](#water-phase-program-h2o_bulk_freeze_boil))
- **P2** · R5 · A validation-suite family case for freeze/boil (needs a shorter program; ~2 h today). ([detail](#water-phase-program-h2o_bulk_freeze_boil))
- **P2** · R7 · A physics-agnostic C++ operator for the mW force loop (~26 ms/step for 792 sites in QuickJS). ([detail](#water-phase-program-h2o_bulk_freeze_boil))
- **P3** · R5 · Realistic nucleating wall (measured ice-binding affinity) and conduction-limited latent heat removal. ([detail](#water-phase-program-h2o_bulk_freeze_boil))
- **P2** · R2 · Gas compression: derive the level inputs from the particle base instead of declaring them. Vibrational fundamentals, rotational/vibrational collision numbers and hard-sphere diameters are literature values today; only the isotope masses (and so the moments of inertia) come from Geant4. ([detail](#gas-compression-quantum-heat-2026-12-10))
- **P2** · R4 · Gas compression error budget: the end-of-stroke standard error covers only the frozen-time window, not the finite-ensemble draw before the stroke or the entropy that the rotational lag across 4 substeps per event produces (an offline replica of the scheme puts N₂ +0.3 % above the isentrope). Add replicate seeds to the case, report a seed-to-seed spread, and add a long fixed-temperature stationarity check of `ctx.react` detailed balance on this scenario's engine path (the balance is proved in Lean and checked on a synthetic six-level ladder through `DiscreteTransition::react` since 2026-12-21, `Trech.Methods.DetailedBalance`; not yet on the gas compression run's own ladders). ([detail](#gas-compression-quantum-heat-2026-12-10))
- **P3** · R5 · Gas compression level physics: anharmonicity, centrifugal distortion, rotation–vibration coupling and CO₂'s Fermi resonance (Cp 0.2–0.3 % low at 300 K for CO₂/H₂), real-gas (virial) pressure, ortho/para conversion, and heat leaving through the PTFE barrel (axial slabs only today). ([detail](#gas-compression-quantum-heat-2026-12-10))
- **P3** · R5 · Gas compression conductivity: the operator's Chapman–Enskog + Eucken teacher sits about 5 % under measured gas conductivities, so the hold's cooling time is about 5 % long; anchor it to measured or particle-derived transport. ([detail](#gas-compression-quantum-heat-2026-12-10))
- **P2** · R5 · Gas compression: run the full validation suite so `gas_compression_quantum_heat` and `gas_compression_quantum_heat_across_gases` enter the committed [validation report](../../../docs/validation/validation_report.md). They pass on the runs of 2026-12-10, evaluated directly, but the report has not been regenerated. ([detail](#gas-compression-quantum-heat-2026-12-10))
- **gated** · R6 · Gas compression Studio preview and reference capture (media recapture). ([detail](#gas-compression-quantum-heat-2026-12-10))

## Gas compression quantum heat (2026-12-10)

`gas_compression_heat` grades whether TRECH predicts where compression work goes once it enters
quantized molecular levels. A piston compresses a declared gas 5× in 0.5 s and holds it for
120 s. Representative molecules carry rotational and vibrational quantum numbers built by
`js/trech_molecular_levels.js` from declared geometry and Geant4's isotope masses. `ctx.react`
relaxes them with a new engine feature, channel `log_balance`, which multiplies each channel's
odds by `min(1, e^L)`, together with `hazardMode: "uniform"`. Up and down jumps therefore share one
learned attempt and settle on the exact Boltzmann populations whatever the fit error. Before
this, a learned per-transition kernel was off by 28–135 % in equilibrium energy on long
rotational ladders, because its errors compound rung by rung.

Results (default 600 molecules per slab), end-of-stroke core temperature against the exact
quantum isentrope: argon +0.001 %, CO₂ −0.02 %, hydrogen at 77 K −0.16 %, N₂ +0.27 % (all within 1.6 window standard errors). Classical
equipartition misses by 16 % (N₂, CO₂) and 33 % (H₂). Two scenario defects were found and fixed
on the way. Pressure equalisation between slabs used to drain energy and book it as piston work
(the ledger closed but the core ran 1 % cold). The finite-ensemble draw at the end of
preparation was invisible to the window's standard error, so the isentrope now starts from the
core's energy at release. Suite cases: `gas_compression_quantum_heat` and
`gas_compression_quantum_heat_across_gases`. Guide:
[gas compression](../../../docs/scenarios/gas_compression_heat.md).

## Water phase program (`h2o_bulk_freeze_boil`)

[`h2o_bulk_freeze_boil.js`](../../../examples/scenarios/h2o_bulk_freeze_boil/h2o_bulk_freeze_boil.js)
drives 600 coarse-grained mW molecules ([`trech_water_mw.js`](../../../js/trech_water_mw.js)) on a fixed
ice Ih floor through 10 → −1 → 100 °C. The water really freezes at −1 °C: an ice front grows from the floor,
and CHILL+ detects every molecule's phase. On heating the ice melts back to a hot liquid. Open gaps:

- [ ] **Nucleation is heterogeneous by construction.** The ice floor is an ideal, fixed, perfectly
  matched template. Homogeneous nucleation at −1 °C would need far more than the reachable
  nanoseconds. A realistic wall (a material surface with a measured ice-binding affinity) is not modelled.
- [ ] **mW is coarse-grained.** One site per molecule, no hydrogens or electrostatics. Its dynamics
  are ~3× faster than real water, so the growth rate (≈ 18 Å/ns over the first 0.5 ns at 2.5 K
  supercooling) is not a real-water front velocity. A particle-derived (Geant4-trained) water operator
  that freezes would close the engine-thesis gap; today the forces are a literature potential
  ("physics for comparison").
- [ ] **The thermostat removes latent heat instantly.** Velocity rescaling on odd ticks, NVT. Growth
  is not limited by heat conduction as it is in a real glass.
- [ ] **Boiling is not measured.** The free surface evaporates into vacuum at fixed thermostat
  temperature, with no pressure control. A boiling point needs liquid–vapour coexistence at 1 atm
  (barostat or slab with a pressure observable). `boiling_point_measured` is always `false`.
- [ ] **No validation-suite family case.** The bundle's declarative checks gate
  `freeze_melt_cycle_reproduced`. It is not exported as a `family_case` in
  `tools/validation/trech_validation/cases.py`, and at ~2 h it is too slow for `scripts/run_validation_suite.sh`.
- [ ] **QuickJS cost.** ~26 ms per step for 792 sites (cell list, O(N)). A shorter program would
  need a C++ operator for the mW force loop, which must stay physics-agnostic.
