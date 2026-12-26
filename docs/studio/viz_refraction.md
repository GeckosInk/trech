# Viz refraction demo — design note

## Goal

<img src="../../studio/previews/viz_refraction_demo.gif" width="360" alt="Studio replay of optical photons bending as they cross glass and water">

Show, in a 3D view, a light beam crossing **air → glass slab → water bulk → air**, with the refraction emerging from TRECH's engine rather than from classical Snell's-law plumbing. The viz layer must be accessible (no commercial ray-tracer dependency) and faithful to the JS → JSON → C++ boundary.

## Non-negotiables

1. The macroscopic optical constants for each material must be **derived from particle-level interactions** that Geant4 already simulates (photoelectric, Compton, Rayleigh atomic cross sections). Hardcoded handbook values (n_water = 1.333, etc.) are reference / validation only — they never feed into transport.
2. The 3D representation is **statistical, not exhaustive**. We don't render 10⁵ photons; we sample a representative subset, exactly the same trick Geant4 uses internally to scale microscopic physics to macroscopic predictions.
3. Materials are declared by **chemical composition** at the JS layer (`materials[].components` with G4-NIST element refs). Forced optical properties at the C++ level are forbidden for physics; *purely visual* forcing (e.g., "the emitter is a white box") is allowed and lives on volume `tags`.

## Pipeline

```
 JS scenario  ─┐                                                  ┌─►  trech_viz_scene.json
               │                                                  │
               ▼                                                  │
        configFromJsonString                                      │
               │                                                  │
               ▼                                                  │
        Geant4 RunManager.Initialize()                            │
               │  (physics list materializes EM atomic data)      │
               ▼                                                  │
   MolecularOpticsExtractor                                       │
        - G4EmCalculator over [E_min .. E_max]                    │
        - μ_abs = σ_PE + σ_Compton,  μ_scat = σ_Rayleigh           │
        - k(E) = μ_abs · λ / (4π)                                  │
        - Kramers-Kronig:  n(E) - 1 = (2/π) P ∫ E' k(E') / (E'² - E²) dE'
        - + f-sum valence oscillator:  χ = (ħω_p)² / (E₀² - E²)     │
        - attach G4MaterialPropertiesTable (RINDEX, ABSLENGTH, RAYLEIGH)
               │                                                  │
               ▼                                                  │
       Geant4 BeamOn — optical photon transport with the derived  │
       (n, μ_abs, μ_scat) tables; refraction is sampled by        │
       G4OpBoundaryProcess at each interface.                     │
               │                                                  │
               ▼                                                  │
       SteppingAction ─► VizRecorder (sampled polylines)          │
       RunAction ─► writes scene + flushes trajectories ──────────┘
                                                                  │
                                                                  ▼
                                                       tools/viz/  (PyVista)
                                                       trech-viz --scene ... --trajectories ...
```

## Derivation provenance

`trech_viz_scene.json` carries the full `derived_optics` block: per-material number density, mean refractive index across the visible band, spectrum samples (E, λ, n, κ, absorption length, scatter length), and any `reference_deltas` against user-supplied handbook values. All of this is also reachable from the `trech_provenance.jsonl` config hash. Reproducibility is end-to-end.

## Visible-band dispersion: the f-sum-rule valence oscillator

Geant4's atomic photoabsorption tables (Livermore/Penelope models) cover X-ray and gamma energies cleanly but thin out below ~100 eV. The visible-band absorption/scatter values you see in the manifest are therefore close to zero (very long lengths). The problem is the **real part**: the visible refractive index of condensed matter is dominated by valence-electron oscillator strength in the deep UV (~10–25 eV), exactly the band the atomic tables miss. Kramers-Kronig over the truncated (>100 eV) extinction spectrum alone yields **n ≈ 1** for glass and water (~1 % of the real refraction) — and lowering the KK floor does *not* help: below model validity Geant4's photoabsorption is a ~1/E³·⁵ Born extrapolation that blows up to n = 2–3 and renders the media opaque.

We restore the missing dispersion with a single physics-based **Lorentz valence oscillator** added to the KK susceptibility:

```
χ_valence(E) = (ħω_p)² / (E₀² − E²),     n = √(1 + χ_KK + χ_valence)
```

- **Strength** `(ħω_p)²` is fixed by the **f-sum rule** from the *valence* electron density — summed per element via the closed-shell (noble-gas core) rule, exact from the Geant4 material composition. Using *total* electrons over-counts tightly bound core shells (which resonate at keV, not optical energies) and overshoots badly (glass ~169 %); valence counting is the physical choice.
- **Resonance** `E₀` is one global constant (`optics.derive.valenceResonanceEv`, default **22 eV** — the valence-plasmon scale of light-element condensed matter). It is *not* a per-material handbook lookup; that one number recovers ~100 % of water, glass *and* air refraction, which is strong evidence the model captures real physics rather than curve-fitting.

Result (validation_glass_of_water): **n_water ≈ 1.33 (99 %), n_glass ≈ 1.47 (103 %), n_air ≈ 1.0004**, and Geant4's optical transport then refracts at the textbook Snell angles. The full derivation (electron densities, ħω_p, E₀, mean excitation energy) is carried in `derived_optics` for provenance.

## Where one oscillator energy fails

One global oscillator energy is right for water, air and silica glass, and too weak for most other materials. Across the 40 materials of the [optics training panel](../../examples/scenarios/optics_training_panel/optics_training_panel.js) the derived index is off by 0.17 on average, and nearly always low: n-pentane comes out at 1.217 instead of 1.358, benzene at 1.259 instead of 1.501. What is missing is how strongly each kind of atom holds its outer electrons, which Geant4's data do not carry at these energies.

## Learning the missing part from measured indices

A predictive run can correct the index with a model trained on the measured indices of other materials:

```js
determinism: { mode: "predictive" },
optics: { enable: true, derive: { enable: true, surrogateModelPath: "data/optics_refraction.json" } }
```

**What it learns.** Light slows in a material because its electrons respond to the field. Dividing that response by the density leaves a property of the molecules alone, the *specific refraction* `(n² − 1) / (n² + 2) / density`. The model learns how much each element's outer electrons contribute to it, plus a small correction shared by materials with similar proportions of atoms. Its inputs are the composition and density Geant4 reports. It is a Gaussian process, a method that also states how uncertain each prediction is ([`refraction_model.py`](../../scripts/refraction_model.py)).

**When the engine uses it.** Only where the model's standard error is below 0.194, the derivation's own rms error on the panel. Otherwise, and for a material holding an element the model has no data for, the derived index stays. The whole `n² − 1` curve is scaled to meet the learned value at 589 nm. Strict runs never open the model.

**How good it is.** Mean error of the index, on materials the model had not seen ([full tables](../validation/validation_optics_surrogate.md)):

| Test | Derived | Earlier linear model | Learned |
|---|---:|---:|---:|
| Four liquids never trained on | 0.185 | 0.064 | **0.013** |
| Each of 40 materials left out in turn | 0.171 | 0.046 | **0.039** |
| Each chemical family left out whole | 0.171 | **0.064** | 0.112 |

n-pentane is one of the four sealed liquids. The [water and n-pentane beaker](../../examples/scenarios/beaker_water_n_pentane/beaker_water_n_pentane.js) uses the model and gets 1.351 ± 0.014 against a measured 1.3575.

**What to be careful with.**

- *A new chemical family.* Without any fluoride to learn from, the model is wrong by up to 1.2 for one. Its stated error is then also large, so the engine refuses it: with that choice applied, the error in the last row is 0.076. That is still worse than the linear model, which stays close to the average index whatever the material.
- *Simple salts.* These are the weakest group. For potassium fluoride the model says 1.16 ± 0.07, while the real value is near 1.36, so the stated error is too small there.
- *Crystals and mixtures* get one index, averaged over directions. Metals are outside its purpose.
- *Dispersion.* The model learns one wavelength. How the index varies with colour still comes from the derivation, which gives a third to a half of the real variation.
- *The bonding correction adds little:* 0.042 without it, 0.039 with it.

The measured indices are in [`optics_handbook_anchors.json`](../../data/optics_handbook_anchors.json) with the reference each one came from. For 36 of the 44 that is a cited handbook, through PubChem; the eight others are approximate values not traced to an edition. The sealed liquids are n-pentane and the alphabetically first liquid of each other organic family. They were chosen by that rule, but after a first look at all materials together, so they are a fair test rather than a blind one.

To retrain after changing the panel or the measured values:

```bash
./build/dev/trech run examples/scenarios/optics_training_panel/optics_training_panel.js --events 1 --output build/dev/out_optics_panel
```

```bash
python3 scripts/validate_optics_surrogate.py --run build/dev/out_optics_panel --export data/optics_surrogate_ridge.json --export-refraction data/optics_refraction.json
```

A microscale visible-band Geant4 sub-simulation that *measures* the low-energy cross sections would remove the need for measured indices. That is a research project not attempted here.

## Visualization choices

Two volume-tag conventions are visualization-only, never physics:

- `viz_emitter` — render as a white box even if the material would otherwise be transparent.
- `viz_forced_white` — generic forced-color marker for non-physical scene aids.

Anything else gets its tint from `derived_optics.display_rgb` and its opacity from the mean absorption length divided by the volume characteristic size.

## Sampling

`viz.maxTrajectories` caps the number of distinct photon polylines kept. `viz.sampleEveryNth` is a deterministic stride over `(event_id, track_id)` mixed with the run seed, so reruns with the same seed produce the same polyline set. `viz.maxSegmentsPerTrajectory` truncates very long tracks (the `capped` flag in the JSONL record tells the viewer it happened).
