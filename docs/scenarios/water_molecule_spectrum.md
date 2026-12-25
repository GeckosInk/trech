# Water molecules and clusters

[Scenario documentation](README.md) · [Documentation index](../README.md)

The [single-water scenario](../../examples/scenarios/h2o_molecule_stability/h2o_molecule_stability.js)
is the first step of the project's north-star "Sputnik" milestone: one H₂O molecule whose bonds
stay stable over time. Its three nuclei are point masses on a classical potential-energy surface,
integrated with velocity Verlet in the hook layer. Geant4 cannot form bound molecules, so the
surface is physics for comparison, and Geant4 only clocks the ticks.

The run measures the molecule's vibrations two ways and grades both against measured water:

- a **300 K thermal ensemble** (since 2026-11-28), whose spectrum gives the surface's harmonic
  frequencies;
- **quasi-classical trajectories** (since 2026-12-09), whose spectrum gives the fundamentals,
  the frequencies a spectrometer actually measures, for H₂O and for heavy water D₂O.

A second stage adds a second molecule and measures the
[hydrogen-bonded water dimer](#the-hydrogen-bonded-dimer): its structure, how strongly it binds,
and how the hydrogen bond shifts the vibrations. The final five records test the
[cyclic trimer](#the-cyclic-trimer), [water with one deuterium](#mixed-isotope-water), the
[cyclic tetramer](#the-cyclic-tetramer), the [cyclic pentamer](#the-cyclic-pentamer) and the four
shapes of the [hexamer](#the-water-hexamer).

## The force field

Since 2026-12-09 the molecule moves on an anharmonic valence force field. Before that date the two
O–H bonds and the angle were independent harmonic springs, and the spectrum sat 1.3 %, 9.5 % and
2.6 % below measured water. Every constant now comes from a published measurement. None of them is
fitted to the frequencies graded below.

| Term | Form | Constant | Source |
| --- | --- | --- | --- |
| O–H stretch | Morse: D_e (1 − e^(−a Δr))² | D_e = 5.447 eV; a = √(f_rr / 2D_e) = 2.20 Å⁻¹ | D_e is the HO–H dissociation energy (D₀ = 41 146 cm⁻¹, Boyarkin et al. 2013, plus the zero-point difference of H₂O and OH). a keeps the curvature f_rr. |
| Bond curvature | f_rr | 8.4537 aJ Å⁻² | Hoy, Mills & Strey, Mol. Phys. 24, 1265 (1972) |
| Stretch–stretch coupling | f_rr′ Δr₁ Δr₂ | −0.1013 aJ Å⁻² | same |
| Stretch–bend coupling | f_rθ (Δr₁ + Δr₂) Δθ | 0.2588 aJ Å⁻¹ rad⁻¹ | same |
| Bend | ½ f_θθ Δθ² | 0.6972 aJ rad⁻² | same |
| Geometry | r₀, θ₀ | 0.9572 Å, 104.52° | measured equilibrium geometry |

The masses are isotopic (¹⁶O 15.994915, ¹H 1.007825, ²H 2.014102 amu), because measured spectra
refer to H₂¹⁶O and D₂¹⁶O. A **Morse potential** rises steeply when a bond is compressed and
flattens towards the dissociation energy when it is stretched, which is why a real bond's
vibration slows as it gains energy. The coupling terms let one bond's stretch change the other
bond's and the angle's restoring force.

The stability run starts from a kicked geometry (H₁ stretched 0.20 Å, H₂ bent 6°) and must stay
bound for 400 fs. Because the Morse well is asymmetric, the mean bond length is now 0.983 Å, longer
than r₀; the angle averages 103.5° and the energy drifts 0.74 %.

## The thermal ensemble

After the stability run, the scenario samples the surface at 300 K:

1. **Eight replicas** start at the equilibrium geometry. Each nucleus gets a velocity drawn from
   the Maxwell–Boltzmann distribution at 300 K, using the hook's seeded `ctx.rng`.
2. The scenario removes centre-of-mass motion and rigid rotation, which leaves only vibration,
   and scales the velocities to a vibrational energy of 3 kT, the canonical mean energy of three
   near-harmonic modes. The measured kinetic temperature is 299.5 K.
3. Each replica runs 8192 steps of 0.2 fs (1.64 ps). The scenario records three internal
   coordinates: the symmetric stretch (r₁ + r₂)/2, the antisymmetric stretch (r₁ − r₂)/2, and
   the bend angle.
4. The power spectrum of each coordinate (Hann window, FFT, summed over replicas) peaks at that
   mode's frequency. A bin is 20.4 cm⁻¹ wide, and a parabola through the peak's neighbours refines
   its position.

At 300 K the molecule holds about 200 cm⁻¹ of energy per mode, far less than one vibrational
quantum, so it stays near the bottom of the well. A classical trajectory there vibrates at the
surface's **harmonic** frequencies. That is why the thermal spectrum is graded against measured
harmonic constants and not against fundamentals.

## Quasi-classical fundamentals

A measured fundamental is the quantum transition from the ground state (v = 0) to the first
excited state (v = 1) of a mode. Anharmonicity puts it below the harmonic frequency. Bohr's
correspondence principle gives a classical route to it: the transition frequency equals the
classical frequency of a trajectory whose action lies halfway between the two levels. Here that
means one quantum of action (J = ħ) in the excited mode and the zero-point half quantum in each
other mode. For the usual expansion of vibrational energy in the quantum numbers this is exact to
second order: the classical frequency comes out as ω_k + 2x_kk + ½ Σ x_kj, which is the fundamental.

The scenario computes the surface's normal modes from a numerical Hessian (a central difference of
the forces, mass-weighted and diagonalised by Jacobi rotations). For each mode it runs four
trajectories with random phases from `ctx.rng`, puts each mode's energy ħω·J in its normal
coordinate, and measures the excited coordinate's spectrum as above. It then repeats all of this
with deuterium masses. The Born–Oppenheimer surface does not depend on the isotopes, so D₂O tests
the surface under a change it was not run for.

The result is emitted as `molecule_fundamentals`, with `isotopologues.H2O` and
`isotopologues.D2O`, each carrying `harmonic_cm1`, `fundamentals_cm1` and the worst energy drift.

## How it is graded

The validation companion grades both measurements. None of its references feeds back into the
simulation.

| Mode | 300 K MD (H₂O) | Measured harmonic | Quasi-classical H₂O | Measured fundamental | Quasi-classical D₂O | Measured D₂O |
| --- | --- | --- | --- | --- | --- | --- |
| Symmetric stretch (ν₁) | 3819 (−0.3 %) | 3832 | 3624 (−0.9 %) | 3657 | 2661 (−0.4 %) | 2672 |
| Bend (ν₂) | 1640 (−0.5 %) | 1648 | 1617 (+1.4 %) | 1595 | 1190 (+1.0 %) | 1178 |
| Antisymmetric stretch (ν₃) | 3930 (−0.3 %) | 3943 | 3782 (+0.7 %) | 3756 | 2777 (−0.4 %) | 2788 |

All frequencies are in cm⁻¹. Measured fundamentals are from Shimanouchi (NIST CCCBDB); measured
harmonic constants are from Benedict, Gailar & Plyler (1956).

The suite case `h2o_molecule_bonds_stable` gates ten checks:

- **Stability:** no bond exceeds 1.6 r₀, the mean geometry stays near equilibrium, and the energy
  drifts less than 2 %.
- **Integrator and analysis:** the 300 K spectrum lies within 1 % of the force field's own
  harmonic modes from a Wilson GF analysis, the textbook normal-mode calculation for a bent
  three-atom molecule, here with the coupled quadratic field. It lands within 0.34 %. The
  scenario's numerical-Hessian modes match the GF modes within 0.1 % for both isotopologues
  (within 10⁻⁷ in practice).
- **Against measured water:** the 300 K spectrum lies within 1 % of measured harmonic constants
  (worst 0.49 %), and the H₂O and D₂O fundamentals lie within 2 % of measured fundamentals (worst
  1.4 %, the H₂O bend). Both spectra keep measured water's mode order (ν₃ > ν₁ > ν₂).
- **Ensemble health:** the 300 K temperature is within 10 % and every replica, thermal and
  quasi-classical, conserves energy within 2 %.

The run is deterministic: two runs write byte-identical emits, and QuickJS and V8 write the same
outputs.

## What the remaining gap says

The anharmonic shifts the surface produces show where it still falls short:

| Shift from harmonic (cm⁻¹) | ν₁ | ν₂ | ν₃ |
| --- | --- | --- | --- |
| This surface, H₂O | −208 | −26 | −160 |
| Measured, H₂O | −175 | −54 | −187 |

- **The bend is half as anharmonic as real water.** The surface has no cubic or quartic bend
  terms, so the bend's shift comes only from the Cartesian kinetic coupling and the Morse
  stretches. This is the 1.4 % bend gap.
- **The stretch shifts are split the wrong way round.** Their sum is close to measured, but ν₁
  shifts too much and ν₃ too little. In water the two O–H stretches behave as nearly independent
  local bonds, and their anharmonic mixing (the Darling–Dennison coupling between ν₁ and ν₃)
  needs stretch–stretch cubic terms the field does not have.

Both are queued in the [north-star roadmap](../../AGENTS/project/north-star/ROADMAP.md#priority-queue),
together with more atoms beyond the pentamer and a water operator trained from Geant4 particle data. The surface is
still an authored literature force field, the scenario's purity grade stays E (authored forward
law), and the force loop remains a residual authored law in the
[migration ledger](../../AGENTS/scenarios/migrations/ROADMAP.md).

## The hydrogen-bonded dimer

A **hydrogen bond** forms when one molecule (the **donor**) points one of its hydrogens at an
oxygen lone pair of another (the **acceptor**). The water dimer, (H₂O)₂, is the smallest
system that has one, so it is the first step from one molecule towards liquid water.

### The surface

Each molecule keeps the valence force field above. Between the molecules the scenario uses the
**TIP4P** intermolecular potential (Jorgensen et al., J. Chem. Phys. 79, 926, 1983):

| Term | Constant |
| --- | --- |
| Charge on each H | +0.52 e |
| Charge on a massless site M, 0.15 Å from O along the H–O–H bisector | −1.04 e |
| O–O Lennard-Jones A/r¹² − C/r⁶ | A = 600 000 kcal Å¹² mol⁻¹, C = 610 kcal Å⁶ mol⁻¹ |

TIP4P was chosen for two reasons. Its monomer geometry (0.9572 Å, 104.52°) is the measured one
the valence surface already uses. And its constants were fitted to liquid water at 298 K
(density and heat of vaporization), not to the gas-phase dimer graded below, so the grading
is a real test. On a flexible molecule the M site is the fixed mix
O + g_M((H₁ − O) + (H₂ − O)) with g_M = 0.128. That puts it 0.15 Å along the bisector at
equilibrium, and its force is shared out to O, H₁ and H₂ with the same weights. Charges within
one molecule do not interact, because the valence surface already describes the molecule.

### What the stage measures

1. **The minimum.** A FIRE descent (a damped-dynamics minimiser) followed by Newton steps on
   the numerical Hessian finds the lowest-energy arrangement. The residual force is below
   10⁻¹² kJ mol⁻¹ Å⁻¹.
2. **The binding energy.** D_e is the energy released when two molecules at rest at their own
   minima form the dimer at its minimum.
3. **The normal modes.** The mass-weighted Hessian of the six nuclei gives six rigid-body modes
   (near zero) and twelve vibrations: six intramolecular modes, each named by the bond or angle
   it moves most, and six soft intermolecular modes. This is done for (H₂O)₂ and (D₂O)₂.
4. **D₀, the measurable binding energy.** A molecule never rests at its minimum: it keeps a
   zero-point energy of half a quantum in every mode. Binding adds six intermolecular modes and
   shifts the others, so the measured dissociation energy is D₀ = D_e − ΔZPE, where ΔZPE is the
   dimer's zero-point energy minus that of two free molecules. The stage uses harmonic
   zero-point energies.
5. **Fundamentals.** Quasi-classical trajectories as for the monomer: one quantum in the excited
   intramolecular mode and half a quantum in the five others. The intermolecular modes start at
   rest, because a classical zero-point energy there (about half the well depth) would leak into
   the dissociation coordinate, a known failure of classical zero-point energy in weakly bound
   complexes.

The results are emitted as `dimer_structure` (minimum, binding, harmonic modes and D₀ per
isotopologue) and `dimer_fundamentals`, each with its `validation` block.

### How it compares

| Quantity | This surface | Reference | Gap |
| --- | --- | --- | --- |
| D_e against the published rigid TIP4P dimer | 26.9 kJ/mol | 26.1 kJ/mol | +3.2 % |
| R(O···O) against the published rigid TIP4P dimer | 2.733 Å | 2.75 Å | −0.017 Å |
| R(O···O), measured (vibrationally averaged) | 2.733 Å | 2.976 Å | −0.24 Å |
| R(O···O), CCSD(T) equilibrium (quantum comparison) | 2.733 Å | 2.912 Å | −0.18 Å |
| D_e, CCSD(T) (quantum comparison) | 26.9 kJ/mol | 21.0 kJ/mol | +28 % |
| D₀ (H₂O)₂, measured | 1510 cm⁻¹ | 1105 ± 10 cm⁻¹ | +37 % |
| D₀ (D₂O)₂, measured | 1684 cm⁻¹ | 1244 ± 10 cm⁻¹ | +35 % |
| D₀(D₂O)₂ − D₀(H₂O)₂ | 174 cm⁻¹ | 139 cm⁻¹ | +25 % |
| Donated O–H stretch fundamental | 3465 cm⁻¹ | 3601 cm⁻¹ | −3.8 % |
| Its shift from the monomer's ν₁ | −159 cm⁻¹ | −56 cm⁻¹ | 2.8× too large |

Sources: D₀ from velocity-map imaging of the dimer's predissociation (Rocher-Casterline et al.,
J. Chem. Phys. 134, 211101, 2011; Ch'ng et al., J. Am. Chem. Soc. 134, 15430, 2012); R(O···O)
from molecular-beam electric resonance (Dyke, Mack & Muenter, J. Chem. Phys. 66, 498, 1977); the
donated O–H stretch from jet-cooled infrared spectra (Huang & Miller, J. Chem. Phys. 91, 6613,
1989). The CCSD(T) values (Klopper et al., Phys. Chem. Chem. Phys. 2, 2227, 2000) are an
independent quantum calculation, not a measurement, and are labelled so.

The hydrogen bond is nearly linear (O–H···O 178°, H···O 1.76 Å) and stretches the donated O–H
bond to 0.975 Å, 0.018 Å longer than the donor's free O–H. The other quasi-classical
fundamentals are reported, not graded, because no single measured set covers them: donor free
O–H 3701, acceptor symmetric 3587 and antisymmetric 3705, donor bend 1643, acceptor bend
1615 cm⁻¹. The harmonic intermolecular modes lie between 114 and 701 cm⁻¹. In every trajectory
the dimer stays bound (R(O···O) between 2.54 and 3.03 Å).

The same suite case, `h2o_molecule_bonds_stable`, gates eight dimer checks:

- **Implementation:** the analytic forces equal the energy's gradient (central difference,
  relative error 5·10⁻⁹, gated at 10⁻⁶); the minimum is converged (rigid-body modes below
  5 cm⁻¹, all twelve vibrations real); and it reproduces the published rigid TIP4P dimer (D_e
  within 5 %, R(O···O) within 0.03 Å; the flexible molecules relax a little into the bond).
- **Physics a hydrogen bond must show:** a near-linear bond (above 160°) with H···O under 2.2 Å
  that stretches the donated O–H; heavy water binding more strongly than light water, as
  measured; the donated O–H stretch below both the monomer's ν₁ and the donor's free O–H.
- **Trajectories:** they stay bound (R(O···O) under 3.5 Å) and conserve energy within 2 %.

The gaps to the measured D₀, R(O···O) and red shift are reported, not gated.

### What the dimer's gap says

TIP4P gives each molecule a dipole of 2.18 D, against 1.85 D for a free water molecule. Its
charges are enlarged on purpose: in the liquid every molecule is polarized by its neighbours,
and a fixed-charge model can only include that by building it in. An isolated pair has no such
neighbours, so the model overbinds the dimer by about a third and pulls the two molecules about
0.2 Å too close. The shorter, stronger hydrogen bond then pulls the donated O–H harder, which
is why its red shift is nearly three times too large.

This is the expected failure of a liquid-fitted fixed-charge potential, and it is what the
north-star direction is meant to fix: an intermolecular response learned from particle data
rather than fitted to one phase. It is queued in the
[north-star roadmap](../../AGENTS/project/north-star/ROADMAP.md#priority-queue).

## The cyclic trimer

Three water molecules can form a ring in which each donates and accepts one hydrogen bond.
The run starts the oxygens 2.9 Å apart with two free hydrogens above their plane and one
below. The dimer minimizer relaxes all 27 coordinates without restraints. Each molecule
interacts with both neighbours through the same TIP4P terms. The companion checks that the
interaction energy equals the sum over three separately evaluated pairs and that the forces
match a numerical energy gradient.

At this local minimum the three O–H···O angles span 154.8° to 157.9°. The donated bonds
are longer than the free ones. The mass-weighted Hessian gives six nearly zero rigid motions
and 21 positive vibrational frequencies for both light and heavy water. Subtracting the
change in harmonic zero-point energy gives two distinct separation energies.

| Products | (H₂O)₃ D₀, cm⁻¹ | (D₂O)₃ D₀, cm⁻¹ |
| --- | ---: | ---: |
| Three free molecules | 4,411 | 4,799 |
| Dimer and one free molecule | 2,901 | 3,115 |

These are harmonic estimates. The second row subtracts the matching dimer's binding energy.
After displacing each coordinate by up to 0.02 Å, the run follows each isotope for 5,000
steps of 0.2 fs. All three links survive. The energy range stays below 0.41% of the initial
excitation above the minimum.

**The model misses the observed contraction.** The ring's mean oxygen spacing is 2.738 Å,
0.005 Å longer than the model dimer. The [spectroscopic average](https://pmc.ncbi.nlm.nih.gov/articles/PMC58500/)
is 2.85 Å, 0.126 Å shorter than the measured dimer. A minimum and a vibrational average
differ, and the model has no explicit three-body interaction. The electronic well depth
of 73.31 kJ/mol also exceeds the [CCSD(T) quantum calculation](https://doi.org/10.1063/1.4922262)
of 15.8 kcal/mol (66.11 kJ/mol) by 10.9%. The suite reports both gaps separately from
its six checks on the calculation and ring stability.

## The cyclic tetramer

Since 2026-12-21 a fourth stage builds a ring of four molecules, the next cluster on the way
from one molecule to liquid water. The run starts the oxygens on a 2.8 Å square, each donating
one hydrogen to the next. The free hydrogens alternate above and below the oxygen plane
("up, down, up, down"), the pattern measured for the gas-phase tetramer and called S4 after
its four-fold rotation-reflection symmetry. The same minimizer then relaxes all 36 coordinates
without restraints, and every pair interacts, including the two diagonal pairs across the ring.
This stage draws no random numbers and runs after every earlier stage, so all earlier records
stay byte-identical.

The minimum keeps the alternating pattern and four equivalent hydrogen bonds:

| Quantity | Run |
| --- | ---: |
| Free-H pattern | up, down, up, down |
| Oxygen out of the mean plane | 0.081 Å |
| O···O, neighbours / diagonal | 2.698 / 3.809 Å |
| O–H···O angle | 170.9° |
| Donated / free O–H | 0.984 / 0.960 Å |
| Pair energy, neighbours / diagonal | −28.39 / −8.45 kJ/mol each |
| Well depth De | 123.00 kJ/mol |

The companion checks that the interaction energy equals the sum of the six separately
evaluated pairs, and that the forces match a numerical energy gradient. The Hessian gives six
nearly zero rigid motions and 30 positive vibrations for both isotopes; the softest is
41 cm⁻¹ for (H₂O)₄. The harmonic zero-point correction gives three separation energies:

| Products | (H₂O)₄ D₀, cm⁻¹ | (D₂O)₄ D₀, cm⁻¹ |
| --- | ---: | ---: |
| Four free molecules | 7,676 | 8,256 |
| Trimer and one free molecule | 3,265 | 3,457 |
| Two dimers | 4,656 | 4,888 |

All three are positive, so the ring is bound against every way of breaking it. The same
5,000-step trajectory as for the trimer keeps all four links for both isotopes, with the
energy range below 0.37% of the excitation.

**The ring is closer to the measurement than the trimer.** Its mean O···O spacing, 2.698 Å,
is 0.092 Å shorter than the [spectroscopic average](https://pmc.ncbi.nlm.nih.gov/articles/PMC58500/)
of 2.79 Å, and 0.042 Å shorter than the 2.74 Å ab initio minimum that paper quotes. The model
contracts by 0.040 Å from trimer to tetramer; the measured averages contract by 0.060 Å. Its
well depth exceeds the [CCSD(T) value](https://doi.org/10.1063/1.4922262) of 27.39 kcal/mol
(114.60 kJ/mol) by 7.3%, against 10.9% for the trimer. Per hydrogen bond, the model's binding
grows from 24.4 kJ/mol in the trimer to 30.7 kJ/mol here; CCSD(T) grows from 22.0 to
28.6 kJ/mol. A fixed-charge model has no three-body term, so this growth comes from the less
strained ring and the diagonal pairs, not from the polarization that makes real hydrogen bonds
cooperative. The suite reports these gaps; its seven tetramer checks gate only the calculation
and the ring's stability.

## The cyclic pentamer

Since 2026-12-23 a fifth stage builds a ring of five molecules. A regular pentagon's inner angle,
108°, is almost the tetrahedral 109.5° that hydrogen bonds around a water molecule prefer, so this
ring is under little strain. The run starts the oxygens on a regular pentagon with 2.75 Å sides, each donating one hydrogen to
the next, and relaxes all 45 coordinates without restraints. It draws no random numbers, so all
1,029 earlier records stay byte-identical.

**An odd ring cannot alternate.** In the tetramer the free hydrogens go up, down, up, down. With
five, one neighbouring pair has to share a side: up, down, up, down, up. The run does not take that
on trust. It relaxes one ring of each of the four arrangements that differ by more than a rotation,
a reflection or turning the ring over:

| Started as | Relaxed to | Well depth De |
| --- | --- | ---: |
| u d u d u (one same-side pair) | u d u d u | 160.45 kJ/mol |
| u u u d d (three pairs) | u d u d d (one pair) | 160.45 kJ/mol |
| u u u u d (three pairs) | u d d u d (one pair) | 160.45 kJ/mol |
| u u u u u (five pairs) | d d u u u (three pairs) | 157.34 kJ/mol |

Two of them flip hydrogens on their own until one same-side pair is left, and reach the same
minimum. The fourth stops in a shallower one.

| Quantity | Run |
| --- | ---: |
| Oxygen out of the mean plane | up to 0.308 Å (puckered) |
| O···O, neighbours (mean) / across the ring | 2.698 / 4.30–4.36 Å |
| O–H···O angle | 175–180° |
| Donated / free O–H | 0.984 / 0.959 Å |
| Pair energy, neighbours / across | −27.5 to −28.6 / −5.5 to −5.9 kJ/mol each |
| Well depth De | 160.45 kJ/mol |

The weakest and longest bond (2.706 Å) is one of the five, so the bonds are no longer equivalent
as they were in the tetramer. The interaction energy equals the sum of the ten separately
evaluated pairs, the forces match a numerical gradient, and the Hessian gives 39 positive
vibrations for both isotopes. The softest is 17 cm⁻¹ for (H₂O)₅, a slow puckering of the ring.

| Products | (H₂O)₅ D₀, cm⁻¹ | (D₂O)₅ D₀, cm⁻¹ |
| --- | ---: | ---: |
| Five free molecules | 10,213 | 10,923 |
| Tetramer and one free molecule | 2,537 | 2,666 |
| Trimer and dimer | 4,291 | 4,439 |

The ring is bound against all three, and the 5,000-step trajectory keeps all five links for both
isotopes with the energy range below 0.35% of the excitation.

**The model stops contracting where real water does not.** Measured rings tighten with every
molecule added, because each hydrogen bond polarises its neighbours. Side by side, from two
molecules to five:

| Molecules | Model O···O | Measured average O···O | Model De per bond | CCSD(T) De per bond |
| --- | ---: | ---: | ---: | ---: |
| 2 | 2.733 Å | 2.976 Å | 26.9 kJ/mol | 20.9 kJ/mol |
| 3 | 2.738 Å | 2.85 Å | 24.4 kJ/mol | 22.0 kJ/mol |
| 4 | 2.698 Å | 2.79 Å | 30.7 kJ/mol | 28.6 kJ/mol |
| 5 | 2.698 Å | 2.76 Å | 32.1 kJ/mol | 30.0 kJ/mol |

From dimer to pentamer the measured spacing shrinks by 0.216 Å and the model's by 0.035 Å, with
nothing left between four and five (0.0003 Å). The gap to the
[measured average](https://pmc.ncbi.nlm.nih.gov/articles/PMC58500/) still closes, from 0.24 to
0.06 Å, but only because real water moves toward the model. TIP4P was fitted to the liquid: its
charges carry the liquid's average polarisation at every cluster size, so it is wrong for two
molecules and nearly right for five. The well depth tells the same story: 29% too deep for the
dimer against CCSD(T), 6.8% for the pentamer
([35.9 ± 0.3 kcal/mol](https://doi.org/10.1063/1.4922262), 150.2 kJ/mol). A learned water operator
has to earn this contraction from its inputs, which makes the table a direct test for it. The
suite reports these gaps; its seven pentamer checks gate only the calculation, the arrangement of
the free hydrogens and the ring's stability.

## The water hexamer

Since 2026-12-26 a sixth stage adds the hexamer. Up to five molecules, the most stable cluster is a
ring. With six, compact three-dimensional shapes win, and four shapes lie within 2 kcal/mol of one
another. The question changes from "does this ring hold?" to "does the model put the shapes in the
right order?"

| Shape | What it looks like | Hydrogen bonds |
| --- | --- | ---: |
| Prism | two stacked triangles | 9 |
| Cage | a puckered ring of four, bridged above and below | 8 |
| Book | two rings of four sharing an edge | 7 |
| Ring | one ring of six | 6 |

**Every hydrogen arrangement is tried.** The oxygens alone do not define a cluster: each hydrogen
bond can point either way, and a free hydrogen can sit on either side. The run directs the bonds of
each shape in every way that lets each molecule donate one or two hydrogens and accept at least one
bond, drops duplicates that differ only by symmetry, and relaxes what remains: 10 prisms, 12 cages,
26 books and 8 rings. A relaxed structure is named by the bonds and small rings it ends with, not
by where it started. Five of the books closed up into prisms, and one prism lost a bond and became
a fifth shape (49.18 kcal/mol). The lowest structure of each shape is then relaxed to
convergence. Nothing is random, so all 1,030 earlier records stay byte-identical, and QuickJS and V8
agree exactly.

A separate one-off check, outside the engine, relaxed random starting positions from 4,000
attempts. It found nothing below the cage, and no lower prism or book.

| Shape | De, model | De, CCSD(T) | Above the cage, model | Above the cage, CCSD(T) | O···O, model | O···O, MP2 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Prism | 49.66 | 45.92 | +0.20 | −0.25 | 2.762 Å | 2.84 Å |
| Cage | 49.85 | 45.67 | 0 | 0 | 2.732 Å | 2.81 Å |
| Book | 48.62 | 45.20 | +1.24 | +0.47 | 2.709 Å | 2.77 Å |
| Ring | 46.78 | 44.12 | +3.08 | +1.55 | 2.698 Å | 2.72 Å |

Energies are in kcal/mol. The CCSD(T) values are from Bates and Tschumper (2009), as tabulated in the
[supporting information of Yu et al.](https://arxiv.org/abs/2204.01804); the MP2 distances are from
Losada and Leutwyler (J. Chem. Phys. 117, 2003, 2002).

**The right shape wins, but not for the right reason.** Experiment finds the
[cage lowest](https://pubmed.ncbi.nlm.nih.gov/22605772/), and so does the model. CCSD(T), however,
puts the prism 0.25 kcal/mol below the cage before zero-point motion is counted, and the model has
them the other way round. Harmonic zero-point energy does not change the model's order for either
isotope: cage, prism, book, ring.

**The ring is penalised twice as much as it should be.** Splitting the CCSD(T) energy shows why.
Counting only pairs of molecules, the real ring lies 5.76 kcal/mol above the cage. The terms beyond
pairs, where each hydrogen bond strengthens the next one around the loop, bring that down to 1.55.
The model has no such terms. Its charges carry the average effect, which is why it lands between the
two at 3.08, but that average cannot depend on the shape. This is the same missing response that
keeps the model's rings from contracting, now seen in the energy order.

The cage is also the one hexamer here with a measured structure. Its rotational constants, which grow as
a molecule gets more compact, were measured as 2.164, 1.131 and 1.069 GHz (Saykally and co-workers,
quoted by Losada and Leutwyler). The model gives 2.346, 1.243 and 1.180 GHz, 8 to 10% too high, so
its cage is too tight. Part of that gap is vibrational averaging, which the model's rigid minimum leaves out.

| Products | Prism | Cage | Book | Ring |
| --- | ---: | ---: | ---: | ---: |
| Six free molecules | 12,856 | 12,955 | 12,736 | 12,495 |
| Pentamer and one free molecule | 2,643 | 2,742 | 2,523 | 2,282 |
| Tetramer and dimer | 3,670 | 3,769 | 3,550 | 3,309 |
| Two trimers | 4,033 | 4,132 | 3,913 | 3,672 |

These are harmonic D₀ values in cm⁻¹ for (H₂O)₆. All four shapes are bound against every channel for both
isotopes, have 48 positive vibrations, and keep every hydrogen bond through a 1 ps trajectory. The
suite gates seven checks on the calculation: the four shapes, the forces, convergence, that no
relaxed arrangement lies below the one reported, binding, survival and energy conservation. The
order of the shapes and every gap to a reference are reported only. Matching the order is a test for
the learned water operator, not something to tune this surface for.

## Mixed-isotope water

Replacing one H with D leaves the force field unchanged. For HDO the two stretches
mainly move individual bonds. The run names each stretch by the bond with the larger
extension in its normal mode and measures that bond's spectrum using the same four
random-phase trajectories per mode as for H₂O.

| Mode | Run, cm⁻¹ | [Gas infrared spectrum](https://webbook.nist.gov/cgi/cbook.cgi?ID=C14940637&Mask=800), cm⁻¹ | Gap |
| --- | ---: | ---: | ---: |
| O–D stretch | 2721.55 | 2726.73 | −0.19% |
| Bend | 1423.87 | 1402.20 | +1.55% |
| O–H stretch | 3674.09 | 3707.47 | −0.90% |

Three checks cover the 2% frequency tolerance, energy conservation and invariance of
the harmonic frequencies when H and D exchange positions.

## Run it

```bash
trech run examples/scenarios/h2o_molecule_stability/h2o_molecule_stability.js --events 2000 --output build/dev/out_h2o_molecule
```

The full 2,000 ticks are required for all 48 checks of `h2o_molecule_bonds_stable`.
`trech_hook_emits.jsonl` carries `molecule_summary`, `molecule_spectrum`,
`molecule_fundamentals`, `dimer_structure`, `dimer_fundamentals`, `trimer_structure`,
`hdo_fundamentals`, `tetramer_structure`, `pentamer_structure` and `hexamer_structure`, each with
its `validation` block.
