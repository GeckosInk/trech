# Gas compression and quantized heat

[Documentation index](../README.md) · [Scenario index](README.md) · [Scenario catalog](catalog.md) · [Hook reference: `ctx.react`](../engine/scenario_hooks.md#ctxreact)

Source: [`examples/scenarios/gas_compression_heat/`](../../examples/scenarios/gas_compression_heat)
(added 2026-12-10). Status: experimental, purity grade C.

## What it asks

A piston compresses a gas quickly, so the gas heats. The question is where that work goes and how
much the gas heats. For a monatomic gas such as argon all of it goes into translation, the
motion of the atoms. A molecule can also rotate and vibrate, and those motions are **quantized**:
a molecule holds rotational energy only in steps of `B·J(J+1)` and vibrational energy only in
steps of `θ`. Whether a level can take up energy depends on how its spacing compares with `kT`:

- **Nitrogen at 300 K.** Rotational spacing ≈ 3 K ≪ 300 K, so rotation takes its full classical
  share. Vibration (θ ≈ 3350 K) is frozen.
- **Carbon dioxide at 300 K.** The bend (θ ≈ 960 K) is partly excited, and more so as the stroke
  heats the gas.
- **Normal hydrogen at 77 K.** Rotation (spacing ≈ 170 K) is mostly frozen. The nuclear spins
  hold ortho and para hydrogen at 3:1, so the molecules cannot all fall to J = 0.

A classical model gives every rotational or vibrational degree of freedom `kT/2` per quadratic
term (*equipartition*) and gets the final temperature badly wrong. The exact answer follows from
the quantum partition function. The scenario grades whether TRECH's engine reproduces that
exact answer when it moves energy between levels one molecule at a time.

After the stroke the piston holds still for 120 s and the heat disperses through the gas into
the steel head and piston.

## Run it

```bash
build/rel/trech run examples/scenarios/gas_compression_heat/gas_compression_heat.js --output out_co2
```

```bash
build/rel/trech run examples/scenarios/gas_compression_heat/gas_compression_heat.js --param 'gas="hydrogen"' --param initial_temperature_k=77 --param fill_amount_mol=0.0622 --output out_h2
```

Parameters (`trech inspect` lists them): `gas` (`carbon_dioxide` default, `nitrogen`, `argon`,
`hydrogen`), `initial_temperature_k`, `fill_amount_mol`, `compression_ratio` (5),
`compression_time_s` (0.5), `hold_time_s` (120) and `molecules_per_slab` (600). Runtimes on an
Apple-silicon laptop: argon 4 s, hydrogen 20 s, nitrogen 28 s, carbon dioxide 55 s. The result
is the last `gas_compression_summary` emit. Its `validation` block holds every grade, and the
`material_frame` emits drive Studio's replay.

## How the system is declared

The scenario declares only the system:

- **Molecules.** Atom positions (bond lengths), nuclear spin, vibrational fundamentals with
  their degeneracies, collision numbers and a hard-sphere diameter, all literature inputs.
- **Material.** The fill is a Geant4 material with explicit isotopes. `materialProbe` returns
  Geant4's isotope masses and number density, from which
  [`js/trech_molecular_levels.js`](../../js/trech_molecular_levels.js) computes the moment of
  inertia and the rotational constant `B = ħ²/2I`. For nitrogen that gives 1.990 cm⁻¹, against
  1.998 cm⁻¹ measured.
- **Apparatus.** A 25 mm bore, a 200 mm stroke, a PTFE barrel, a steel head and piston.

The gas is cut into 16 slabs along the axis. Each slab holds 600 representative molecules, and
each molecule carries one quantum number per mode. Slabs share one pressure, so a hotter slab is
longer.

## How the engine predicts it

- **Level relaxation: `ctx.react` with detailed balance.** For each mode and each jump size (1, 3,
  9, … up to the populated ladder width), one `ctx.react` call offers every molecule an `up` and a
  `down` channel. The learned operator `gas_level_relaxation_operator` predicts only how likely a
  molecule is to *attempt* a jump in this call, from the logarithm of the number of relaxing
  collisions. The engine then accepts the jump with probability `min(1, e^L)`, where
  `L = ln(g'/g) − ΔE/kT` comes from the level ladder. That is the
  [`log_balance` feature](../engine/scenario_hooks.md#ctxreact), added for this scenario. Up and
  down share one learned attempt, so the populations settle on the exact Boltzmann distribution
  however imperfect the fit. Lean proves this step keeps the declared distribution
  stationary (`Trech.Methods.DetailedBalance`, [formal laws](../engine/formal_laws.md)).
  Every accepted jump's energy is taken from or given to its slab's
  translational energy.
- **Heat conduction: `ctx.evolve`.** `gas_conductivity_operator` predicts each slab face's
  thermal conductivity from its temperature, the molecular mass, the collision diameter and the
  internal heat capacity the engine's own level populations show, measured as the fluctuation
  `Var(E_int)/T²`. A face flux `q = λ ΔT / Δx` then moves heat between slabs and into the walls,
  which stay at the starting temperature.
- **Authored laws (migration debt).** Three laws remain authored, and the trace reports each one
  ([migration ledger](../../AGENTS/scenarios/migrations/ROADMAP.md#priority-queue)):
  `translational_piston_work`, the ideal-gas adiabat `T V^(2/3)` together with energy-conserving
  pressure equalisation between slabs; `hard_sphere_collision_rate`; and `face_heat_flux`.

Both operators are distilled from validation-only teachers (`measured: false`), and their
manifests name them. See [the distiller](../../tools/torch/README.md#gas-compression-operator-distillation).

## How the run unfolds

1. **Preparation** (2 events, no physical time). Translation is held at T0 while the levels
   relax, and the last 40 substeps measure the populations and the internal heat capacity.
2. **Stroke** (100 events over 0.5 s). The piston moves at constant speed and the levels relax
   with the physical collision rate.
3. **End-of-stroke window** (40 substeps, no physical time). The compressed state is sampled
   after the levels have fully relaxed.
4. **Hold** (120 events over 120 s). Heat leaves through the head and piston, and the slabs
   re-equalise pressure as they cool.

## How it is graded

All references live in the validation companion and run under the `validation` role. Nothing
they compute feeds back into the run.

| Check | Reference | Tolerance |
| --- | --- | --- |
| Level populations at T0 (mean energy per mode) | Exact Boltzmann sum over the declared ladder | 4 standard errors + 0.5 % of T0 |
| Internal heat capacity at T0 | Partition-function `Var(E)/T²` | 4 standard errors + 0.03 |
| End-of-stroke core temperature | Exact quantum isentrope, `S(T₁, V₁) = S(T₀, V₀)`, at the core's own volume ratio | 1 % |
| Classical equipartition rejected | `T₀ r^(1/c_v)` with every mode at kT/2 per quadratic term | its miss > 5× the run's error |
| First-law ledger | `U_end − U_0 − W + Q = 0` | 10⁻⁹ relative |
| Heat leaves the gas | Heat into the walls positive; under half the stroke's temperature rise left at the end | — |
| Engine paths | Detailed-balance acceptance finite and positive; operators in domain | ≤ 1 % out of domain |
| Cp against NIST (reported, not gated) | NIST Shomate fit, where it covers T0 | — |

Two details make the isentrope grade fair.

- **The core's own volume ratio.** Heat leaving the slabs next to the walls lowers the pressure,
  so the core is compressed a little less than the cylinder (4.93–4.99 rather than 5).
- **The core's own starting energy.** When preparation ends, the internal energy of the 6000
  core molecules is one random draw, a few kelvin per molecule off the canonical mean. The stroke
  conserves that energy, so the reference isentrope starts from the equilibrium state that holds
  exactly the core's energy at release (`release_temperature_k`).

## Results (2026-12-10)

Defaults (600 molecules per slab, compression ratio 5 in 0.5 s, 120 s hold):

| Gas | End of stroke | Exact quantum | Error | Classical equipartition | Cp vs NIST |
| --- | --- | --- | --- | --- | --- |
| Argon (300 K) | 869.16 K | 869.14 K | +0.001 % | same (no internal levels) | 20.786 vs 20.786 J/mol/K |
| Nitrogen (300 K) | 563.8 K | 562.2 K | +0.27 % | 471.8 K (−16 %) | 29.03 vs 29.12 |
| Carbon dioxide (300 K) | 460.0 K | 460.1 K | −0.02 % | 387.3 K (−16 %) | 37.38 vs 37.22 |
| Normal hydrogen (77 K) | 182.0 K | 182.3 K | −0.16 % | 121.9 K (−33 %) | outside NIST's range |

Every first-law ledger closes to about 10⁻¹⁴. In every run the heat disperses: after 120 s, CO₂'s
core is back to 323 K from 460 K, and 74 J of the 81 J of work has left through the walls.
The two validation-suite cases are `gas_compression_quantum_heat` (the CO₂ run) and
`gas_compression_quantum_heat_across_gases` (all four, declared as a `family_sweeps` gate).

## Limits

- **Levels.** Rigid rotor and harmonic oscillators: no anharmonicity, centrifugal distortion,
  rotation–vibration coupling or CO₂ Fermi resonance. This leaves Cp 0.2–0.3 % low for CO₂ and H₂
  at 300 K.
- **Gas.** Ideal, with no virial correction. Ortho/para hydrogen is held at its normal 3:1 ratio.
- **Inputs.** Fundamentals, collision numbers and diameters are literature inputs, not
  Geant4-derived. Only the masses come from Geant4.
- **Transport.** The conductivity teacher (hard-sphere Chapman–Enskog with the Eucken
  correction) is about 5 % under measured values. Heat leaves only axially: the PTFE barrel is
  treated as insulating.
- **Precision.** The end-of-stroke standard error covers only the sampling window, not the draw
  before the stroke or the entropy the rotational lag produces across 4 substeps per event (about
  +0.3 % for N₂).
- **Media.** No Studio preview has been captured yet.

Each of these is queued in the
[fluids roadmap](../../AGENTS/scenarios/fluids/ROADMAP.md#priority-queue), the
[migration ledger](../../AGENTS/scenarios/migrations/ROADMAP.md#priority-queue) and the
[formal-laws roadmap](../../AGENTS/engine/formal/ROADMAP.md#priority-queue) (a Lean statement of
detailed balance).
