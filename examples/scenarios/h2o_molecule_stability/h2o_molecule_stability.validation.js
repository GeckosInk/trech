// Expected output contract plus the exported suite family gate (family_checks).
TRECH_VALIDATIONS["h2o_molecule_stability"] = {
  "schema": "trech_scenario_validation_v1",
  "scenario": "h2o_molecule_stability",
  "scope": "Sputnik north-star item: simulate a single H2O molecule and show that its bonds are STABLE OVER TIME -- it oscillates around its equilibrium geometry without \"exploding\" (atoms flying apart).",
  "checks": [
    {
      "file": "trech_scores.jsonl",
      "phase": "run_end",
      "field": "n_events",
      "op": "gt",
      "expected": 0
    },
    {
      "file": "trech_scores.jsonl",
      "phase": "run_end",
      "field": "hook_emit_dropped_count",
      "op": "eq",
      "expected": 0,
      "missing": 0
    }
  ],
  "family_case": "h2o_molecule_bonds_stable",
  "family_summary": "Scenario stability verdict (bounded bonds near r0, total-energy drift below 2%) plus the 300 K thermal ensemble: its MD spectrum matches the force field's harmonic modes and measured harmonic constants within 1%, keeps measured water's mode order, holds its temperature within 10% and conserves energy in every replica. Quasi-classical fundamentals of H2O and of D2O (same surface, deuterium masses) lie within 2% of measured gas-phase fundamentals, and the numerical-Hessian modes match the GF analysis within 0.1%. The hydrogen-bonded dimer (the same surface per molecule plus TIP4P intermolecular terms) has analytic forces equal to its energy gradient, a converged minimum that reproduces the published rigid TIP4P dimer (De within 5%, R(O...O) within 0.03 A), a near-linear hydrogen bond that stretches the donated O-H, heavy water binding more strongly than light water, and a donated O-H stretch red-shifted below the monomer's nu1 and the donor's free O-H in quasi-classical trajectories that stay bound and conserve energy. Its gaps to the measured D0, R(O...O) and red shift are reported, not gated. The cyclic trimer must be a mechanically stable minimum with three hydrogen bonds and remain bound in both isotope runs; the cyclic tetramer likewise with four hydrogen bonds, the S4 alternating free-H pattern, and positive D0 into monomers, a trimer plus a monomer, and two dimers; the cyclic pentamer likewise with five hydrogen bonds, exactly one neighbouring pair of free H on the same side (the lowest of the four possible arrangements), and positive D0 into monomers, a tetramer plus a monomer, and a trimer plus a dimer. The hexamer's prism, cage, book and ring must each be a true minimum with 9, 8, 7 and 6 hydrogen bonds, the lowest found among every relaxed hydrogen arrangement of its shape, bound against four fragmentations and intact for 1 ps; their order against CCSD(T) and the cage's measured rotational constants are reported, not gated. HDO must reproduce gas-phase fundamentals within 2% and preserve harmonic modes when the isotope positions swap.",
  "family_checks": [
    {"id": "stable_without_exploding", "tag": "molecule_summary", "field": "validation.stable_without_exploding", "op": "eq", "expected": true},
    {"id": "md_matches_force_field_modes", "tag": "molecule_spectrum", "field": "validation.md_matches_force_field_modes", "op": "eq", "expected": true},
    {"id": "mode_order_as_measured", "tag": "molecule_spectrum", "field": "validation.mode_order_as_measured", "op": "eq", "expected": true},
    {"id": "ensemble_temperature_ok", "tag": "molecule_spectrum", "field": "validation.ensemble_temperature_ok", "op": "eq", "expected": true},
    {"id": "replicas_energy_conserved", "tag": "molecule_spectrum", "field": "validation.replicas_energy_conserved", "op": "eq", "expected": true},
    {"id": "md_matches_measured_harmonic", "tag": "molecule_spectrum", "field": "validation.md_matches_measured_harmonic", "op": "eq", "expected": true},
    {"id": "fundamentals_within_2pct", "tag": "molecule_fundamentals", "field": "validation.fundamentals_within_2pct", "op": "eq", "expected": true},
    {"id": "fundamentals_mode_order_as_measured", "tag": "molecule_fundamentals", "field": "validation.mode_order_as_measured", "op": "eq", "expected": true},
    {"id": "hessian_matches_gf", "tag": "molecule_fundamentals", "field": "validation.hessian_matches_gf", "op": "eq", "expected": true},
    {"id": "fundamentals_replicas_energy_conserved", "tag": "molecule_fundamentals", "field": "validation.replicas_energy_conserved", "op": "eq", "expected": true},
    {"id": "dimer_forces_consistent", "tag": "dimer_structure", "field": "validation.forces_consistent", "op": "eq", "expected": true},
    {"id": "dimer_minimum_converged", "tag": "dimer_structure", "field": "validation.minimum_converged", "op": "eq", "expected": true},
    {"id": "dimer_matches_published_tip4p", "tag": "dimer_structure", "field": "validation.matches_published_tip4p", "op": "eq", "expected": true},
    {"id": "dimer_hydrogen_bond_formed", "tag": "dimer_structure", "field": "validation.hydrogen_bond_formed", "op": "eq", "expected": true},
    {"id": "dimer_isotope_order_as_measured", "tag": "dimer_structure", "field": "validation.isotope_order_as_measured", "op": "eq", "expected": true},
    {"id": "dimer_donor_oh_red_shifted", "tag": "dimer_fundamentals", "field": "validation.donor_oh_red_shifted", "op": "eq", "expected": true},
    {"id": "dimer_stays_bound", "tag": "dimer_fundamentals", "field": "validation.stays_bound", "op": "eq", "expected": true},
    {"id": "dimer_replicas_energy_conserved", "tag": "dimer_fundamentals", "field": "validation.replicas_energy_conserved", "op": "eq", "expected": true},
    {"id": "trimer_forces_consistent", "tag": "trimer_structure", "field": "validation.forces_consistent", "op": "eq", "expected": true},
    {"id": "trimer_minimum_converged", "tag": "trimer_structure", "field": "validation.minimum_converged", "op": "eq", "expected": true},
    {"id": "trimer_cyclic_hydrogen_bonds", "tag": "trimer_structure", "field": "validation.cyclic_hydrogen_bonds", "op": "eq", "expected": true},
    {"id": "trimer_bound_against_fragmentation", "tag": "trimer_structure", "field": "validation.bound_against_fragmentation", "op": "eq", "expected": true},
    {"id": "trimer_ring_survives", "tag": "trimer_structure", "field": "validation.ring_survives", "op": "eq", "expected": true},
    {"id": "trimer_energy_conserved", "tag": "trimer_structure", "field": "validation.energy_conserved", "op": "eq", "expected": true},
    {"id": "tetramer_forces_consistent", "tag": "tetramer_structure", "field": "validation.forces_consistent", "op": "eq", "expected": true},
    {"id": "tetramer_minimum_converged", "tag": "tetramer_structure", "field": "validation.minimum_converged", "op": "eq", "expected": true},
    {"id": "tetramer_cyclic_hydrogen_bonds", "tag": "tetramer_structure", "field": "validation.cyclic_hydrogen_bonds", "op": "eq", "expected": true},
    {"id": "tetramer_s4_alternating_free_h", "tag": "tetramer_structure", "field": "validation.s4_alternating_free_h", "op": "eq", "expected": true},
    {"id": "tetramer_bound_against_fragmentation", "tag": "tetramer_structure", "field": "validation.bound_against_fragmentation", "op": "eq", "expected": true},
    {"id": "tetramer_ring_survives", "tag": "tetramer_structure", "field": "validation.ring_survives", "op": "eq", "expected": true},
    {"id": "tetramer_energy_conserved", "tag": "tetramer_structure", "field": "validation.energy_conserved", "op": "eq", "expected": true},
    {"id": "pentamer_forces_consistent", "tag": "pentamer_structure", "field": "validation.forces_consistent", "op": "eq", "expected": true},
    {"id": "pentamer_minimum_converged", "tag": "pentamer_structure", "field": "validation.minimum_converged", "op": "eq", "expected": true},
    {"id": "pentamer_cyclic_hydrogen_bonds", "tag": "pentamer_structure", "field": "validation.cyclic_hydrogen_bonds", "op": "eq", "expected": true},
    {"id": "pentamer_one_frustrated_pair", "tag": "pentamer_structure", "field": "validation.one_frustrated_pair", "op": "eq", "expected": true},
    {"id": "pentamer_bound_against_fragmentation", "tag": "pentamer_structure", "field": "validation.bound_against_fragmentation", "op": "eq", "expected": true},
    {"id": "pentamer_ring_survives", "tag": "pentamer_structure", "field": "validation.ring_survives", "op": "eq", "expected": true},
    {"id": "pentamer_energy_conserved", "tag": "pentamer_structure", "field": "validation.energy_conserved", "op": "eq", "expected": true},
    {"id": "hexamer_four_shapes", "tag": "hexamer_structure", "field": "validation.four_shapes", "op": "eq", "expected": true},
    {"id": "hexamer_forces_consistent", "tag": "hexamer_structure", "field": "validation.forces_consistent", "op": "eq", "expected": true},
    {"id": "hexamer_minima_converged", "tag": "hexamer_structure", "field": "validation.minima_converged", "op": "eq", "expected": true},
    {"id": "hexamer_lowest_of_each_shape", "tag": "hexamer_structure", "field": "validation.lowest_of_each_shape", "op": "eq", "expected": true},
    {"id": "hexamer_bound_against_fragmentation", "tag": "hexamer_structure", "field": "validation.bound_against_fragmentation", "op": "eq", "expected": true},
    {"id": "hexamer_shapes_survive", "tag": "hexamer_structure", "field": "validation.shapes_survive", "op": "eq", "expected": true},
    {"id": "hexamer_energy_conserved", "tag": "hexamer_structure", "field": "validation.energy_conserved", "op": "eq", "expected": true},
    {"id": "hdo_within_2pct", "tag": "hdo_fundamentals", "field": "validation.within_2pct", "op": "eq", "expected": true},
    {"id": "hdo_isotope_swap_invariant", "tag": "hdo_fundamentals", "field": "validation.isotope_swap_invariant", "op": "eq", "expected": true},
    {"id": "hdo_energy_conserved", "tag": "hdo_fundamentals", "field": "validation.energy_conserved", "op": "eq", "expected": true}
  ],
  "physics_status": "reference_only",
  "limitations": "authored anharmonic valence force field (Morse stretches, coupled harmonic bend; literature constants), not a particle-derived operator; no cubic/quartic bend terms; the dimer, trimer, tetramer and pentamer intermolecular terms are TIP4P, fitted to the liquid, so the gas-phase dimer overbinds (D0 +37%) and its hydrogen bond is 0.24 A short",
  "reference": "tools/validation/trech_validation/cases.py"
};

globalThis.TRECH_CHECKS = globalThis.TRECH_CHECKS || {};
TRECH_CHECKS["h2o_molecule_stability"] = Object.assign(TRECH_CHECKS["h2o_molecule_stability"] || {}, {
"checks0": function(bondsStable, energyConserved, exploded) { return {
          stable_without_exploding: bondsStable && energyConserved,
          bonds_stable: bondsStable,
          energy_conserved: energyConserved,
          exploded: exploded
        }; },
// Validation only: the force field's harmonic normal modes from a Wilson GF analysis in symmetry
// coordinates (S1 = (r1 + r2)/sqrt2, S2 = theta, S3 = (r1 - r2)/sqrt2) for a bent XY2 molecule with
// the coupled quadratic field f_rr, f_rr', f_rt, f_tt. Independent of the integrator and of the
// scenario's numerical Hessian.
"gfModes": function(ff, mX, mY) {
  const muY = 1 / mY, muX = 1 / mX, a = ff.theta0, r = ff.r0;
  const g11 = muY + muX * (1 + Math.cos(a)), g12 = -Math.SQRT2 * muX * Math.sin(a) / r;
  const g22 = 2 / (r * r) * (muY + muX * (1 - Math.cos(a))), g33 = muY + muX * (1 - Math.cos(a));
  const f11 = ff.frr + ff.frr2, f12 = Math.SQRT2 * ff.frt, f22 = ff.ftt, f33 = ff.frr - ff.frr2;
  const tr = g11 * f11 + 2 * g12 * f12 + g22 * f22;
  const det = (g11 * g22 - g12 * g12) * (f11 * f22 - f12 * f12);
  const disc = Math.sqrt(tr * tr - 4 * det);
  const cm1 = (lambda) => Math.sqrt(lambda) / (2 * Math.PI * ff.cCmPerFs);
  return { symmetric_stretch: cm1((tr + disc) / 2), bend: cm1((tr - disc) / 2),
           antisymmetric_stretch: cm1(g33 * f33) };
},
// Measured gas-phase vibrations (cm^-1). Fundamentals: Shimanouchi, NIST CCCBDB. Harmonic
// constants (anharmonicity removed from the measured levels): Benedict, Gailar & Plyler,
// J. Chem. Phys. 24, 1139 (1956).
"measured": {
  H2O: { fundamental: { symmetric_stretch: 3657.05, bend: 1594.75, antisymmetric_stretch: 3755.93 },
         harmonic: { symmetric_stretch: 3832.17, bend: 1648.47, antisymmetric_stretch: 3942.53 } },
  D2O: { fundamental: { symmetric_stretch: 2671.65, bend: 1178.38, antisymmetric_stretch: 2787.72 },
         harmonic: { symmetric_stretch: 2763.80, bend: 1206.39, antisymmetric_stretch: 2888.78 } }
},
"relativeGaps": function(values, reference) {
  const gaps = {};
  for (const m of Object.keys(reference)) gaps[m] = (values[m] - reference[m]) / reference[m];
  return gaps;
},
"worstGap": function(gaps) { return Math.max(...Object.keys(gaps).map((m) => Math.abs(gaps[m]))); },
// Validation only: grades the 300 K thermal-ensemble spectrum. (1) Against this force field's own
// harmonic normal modes, which checks the integrator and the spectral analysis. (2) Against measured
// harmonic constants: a classical trajectory at 300 K samples the bottom of the well, so its
// frequencies are harmonic ones. (3) Against measured fundamentals, as before 2026-12-09. None
// feeds back.
"spectrum0": function(md, ff) {
  const self = TRECH_CHECKS["h2o_molecule_stability"];
  const harmonic = self.gfModes(ff, ff.isotope.O, ff.isotope.H);
  const gapForceField = self.relativeGaps(md.peaks_cm1, harmonic);
  const gapHarmonic = self.relativeGaps(md.peaks_cm1, self.measured.H2O.harmonic);
  const gapMeasured = self.relativeGaps(md.peaks_cm1, self.measured.H2O.fundamental);
  const p = md.peaks_cm1;
  return {
    harmonic_reference_cm1: harmonic,
    measured_harmonic_cm1: self.measured.H2O.harmonic,
    measured_reference_cm1: self.measured.H2O.fundamental,
    relative_gap_to_harmonic: gapForceField,
    relative_gap_to_measured_harmonic: gapHarmonic,
    relative_gap_to_measured: gapMeasured,
    max_abs_gap_to_harmonic: self.worstGap(gapForceField),
    max_abs_gap_to_measured_harmonic: self.worstGap(gapHarmonic),
    max_abs_gap_to_measured: self.worstGap(gapMeasured),
    // The MD spectrum reproduces the force field's normal modes (within one percent).
    md_matches_force_field_modes: self.worstGap(gapForceField) <= 0.01,
    // A classical 300 K trajectory measures harmonic frequencies: they match measured ones (1 %).
    md_matches_measured_harmonic: self.worstGap(gapHarmonic) <= 0.01,
    // Same mode order as measured water: antisymmetric stretch > symmetric stretch > bend.
    mode_order_as_measured: p.antisymmetric_stretch > p.symmetric_stretch && p.symmetric_stretch > p.bend,
    ensemble_temperature_ok: Math.abs(md.temperature_kinetic_k / md.temperature_target_k - 1) <= 0.1,
    replicas_energy_conserved: md.worst_energy_drift_fraction < 0.02
  };
},
// Validation only: grades the quasi-classical fundamentals of H2O and D2O against measured gas-phase
// fundamentals, and the numerical-Hessian harmonic modes against the GF analysis and against the
// measured harmonic constants. D2O uses the same surface with deuterium masses, so its gap tests
// the surface under an isotopic change it was not run for. None feeds back.
"fundamentals0": function(qc, ff) {
  const self = TRECH_CHECKS["h2o_molecule_stability"];
  const out = {};
  for (const [name, hydrogen] of [["H2O", ff.isotope.H], ["D2O", ff.isotope.D]]) {
    const run = qc.isotopologues[name], ref = self.measured[name];
    const gf = self.gfModes(ff, ff.isotope.O, hydrogen);
    const gapHessian = self.relativeGaps(run.harmonic_cm1, gf);
    const gapHarmonic = self.relativeGaps(run.harmonic_cm1, ref.harmonic);
    const gapFundamental = self.relativeGaps(run.fundamentals_cm1, ref.fundamental);
    const shift = {}, measuredShift = {};
    for (const m of Object.keys(ref.fundamental)) {
      shift[m] = run.fundamentals_cm1[m] - run.harmonic_cm1[m];
      measuredShift[m] = ref.fundamental[m] - ref.harmonic[m];
    }
    const f = run.fundamentals_cm1;
    out[name] = {
      gf_harmonic_cm1: gf,
      measured_harmonic_cm1: ref.harmonic,
      measured_fundamental_cm1: ref.fundamental,
      anharmonic_shift_cm1: shift,
      measured_anharmonic_shift_cm1: measuredShift,
      relative_gap_hessian_to_gf: gapHessian,
      relative_gap_harmonic_to_measured: gapHarmonic,
      relative_gap_to_measured: gapFundamental,
      max_abs_gap_hessian_to_gf: self.worstGap(gapHessian),
      max_abs_gap_harmonic_to_measured: self.worstGap(gapHarmonic),
      max_abs_gap_to_measured: self.worstGap(gapFundamental),
      mode_order_as_measured: f.antisymmetric_stretch > f.symmetric_stretch && f.symmetric_stretch > f.bend,
      // Every mode is shifted down by anharmonicity, as measured.
      anharmonic_shifts_negative: Object.keys(shift).every((m) => shift[m] < 0)
    };
  }
  return Object.assign(out, {
    // Quasi-classical fundamentals within two percent of measured, for H2O and for D2O.
    fundamentals_within_2pct: out.H2O.max_abs_gap_to_measured <= 0.02 && out.D2O.max_abs_gap_to_measured <= 0.02,
    mode_order_as_measured: out.H2O.mode_order_as_measured && out.D2O.mode_order_as_measured,
    // The scenario's numerical Hessian reproduces the analytic GF modes (0.1 %) for both isotopologues.
    hessian_matches_gf: out.H2O.max_abs_gap_hessian_to_gf <= 0.001 && out.D2O.max_abs_gap_hessian_to_gf <= 0.001,
    replicas_energy_conserved: qc.isotopologues.H2O.worst_energy_drift_fraction < 0.02 &&
                               qc.isotopologues.D2O.worst_energy_drift_fraction < 0.02
  });
},
// NIST Chemistry WebBook, Water-d, gas IR (Shimanouchi 1972, CAS 14940-63-7).
"hdo0": function(hdo, swapped, ff) {
  const self = TRECH_CHECKS["h2o_molecule_stability"];
  const measured = { od_stretch: 2726.73, bend: 1402.20, oh_stretch: 3707.47 };
  const gaps = self.relativeGaps(hdo.fundamentals_cm1, measured);
  const reverse = {};
  for (const mode of swapped) reverse[mode.name] = mode.omega / (2 * Math.PI * ff.cCmPerFs);
  const swapGaps = self.relativeGaps(reverse, hdo.harmonic_cm1);
  return {
    measured_fundamentals_cm1: measured, relative_gap_to_measured: gaps,
    swapped_harmonic_cm1: reverse, relative_gap_to_swapped: swapGaps,
    within_2pct: self.worstGap(gaps) <= 0.02,
    isotope_swap_invariant: Object.keys(reverse).length === 3 && self.worstGap(swapGaps) < 1e-6,
    energy_conserved: hdo.worst_energy_drift_fraction < 0.02
  };
},
// Gas-phase vibrational average (Keutsch & Saykally, PNAS 2001), and independent
// electronic well depth (Miliordos & Xantheas, JCP 142, 234303, 2015, CCSD(T)/CBS).
"trimer0": function(t, dimer) {
  const measured = 2.85, quantum = 15.8 * 4.184;
  const iso = [t.isotopologues.H2O, t.isotopologues.D2O];
  return {
    measured_mean_r_oo_A: measured, mean_r_oo_gap_to_measured_A: t.mean_r_oo_A - measured,
    quantum_De_kj_mol: quantum, relative_gap_De_to_quantum: t.De_kj_mol / quantum - 1,
    mean_r_oo_change_from_dimer_A: t.mean_r_oo_A - dimer.minimum.r_oo_A,
    measured_change_from_dimer_A: measured - this.dimerMeasured.r_oo_vibrationally_averaged_A,
    forces_consistent: t.force_check_max_relative_error < 1e-6 &&
      Math.abs(t.pair_interactions_kj_mol.reduce((a, b) => a + b, 0) - t.interaction_kj_mol) < 1e-9,
    minimum_converged: t.residual_force_kj_mol_A < 1e-6 && iso.every((i) =>
      i.rigid_body_max_abs_cm1 < 5 && i.harmonic_cm1.length === 21 &&
      i.harmonic_cm1.every((w) => Number.isFinite(w) && w > 0)),
    cyclic_hydrogen_bonds: t.links.length === 3 && t.links.every((l) =>
      l.hbond_angle_deg > 135 && l.r_h_o_A < 2.2 && l.donated_oh_A > l.free_oh_A),
    bound_against_fragmentation: iso.every((i) =>
      i.D0_to_monomers_harmonic_cm1 > 0 && i.D0_to_dimer_harmonic_cm1 > 0),
    ring_survives: iso.every((i) => i.trajectory.max_r_oo_A < 3.5 &&
      i.trajectory.max_r_h_o_A < 2.5 && i.trajectory.min_hbond_angle_deg > 120),
    energy_conserved: iso.every((i) => i.trajectory.energy_drift_fraction < 0.02)
  };
},
// Cyclic tetramer. Vibrationally averaged O...O distance 2.79 A from terahertz VRT spectroscopy
// (Cruzan et al., Science 271, 59, 1996), as summarised by Keutsch & Saykally (PNAS 98, 10533,
// 2001), whose ab initio equilibrium value is 2.74 A. Independent electronic well depth
// -27.39 kcal/mol (Miliordos & Xantheas, JCP 142, 234303, 2015, CCSD(T)/CBS). The minimum is S4:
// free H alternate above and below the quasi-planar oxygen ring.
"tetramer0": function(t, trimer) {
  const measured = 2.79, equilibrium = 2.74, quantum = 27.39 * 4.184;
  const iso = [t.isotopologues.H2O, t.isotopologues.D2O];
  const pairs = t.pair_interactions_kj_mol.concat(t.diagonal_pair_interactions_kj_mol);
  return {
    measured_mean_r_oo_A: measured, ab_initio_equilibrium_r_oo_A: equilibrium,
    mean_r_oo_gap_to_measured_A: t.mean_r_oo_A - measured,
    mean_r_oo_gap_to_ab_initio_equilibrium_A: t.mean_r_oo_A - equilibrium,
    quantum_De_kj_mol: quantum, relative_gap_De_to_quantum: t.De_kj_mol / quantum - 1,
    mean_r_oo_change_from_trimer_A: t.mean_r_oo_A - trimer.mean_r_oo_A,
    measured_change_from_trimer_A: measured - 2.85,
    // Well depth per hydrogen bond; cooperativity makes it grow with ring size in real water.
    De_per_hbond_kj_mol: t.De_kj_mol / 4, trimer_De_per_hbond_kj_mol: trimer.De_kj_mol / 3,
    quantum_De_per_hbond_kj_mol: quantum / 4, quantum_trimer_De_per_hbond_kj_mol: 15.77 * 4.184 / 3,
    forces_consistent: t.force_check_max_relative_error < 1e-6 &&
      Math.abs(pairs.reduce((a, b) => a + b, 0) - t.interaction_kj_mol) < 1e-9,
    minimum_converged: t.residual_force_kj_mol_A < 1e-6 && iso.every((i) =>
      i.rigid_body_max_abs_cm1 < 5 && i.harmonic_cm1.length === 30 &&
      i.harmonic_cm1.every((w) => Number.isFinite(w) && w > 0)),
    cyclic_hydrogen_bonds: t.links.length === 4 && t.links.every((l) =>
      l.hbond_angle_deg > 135 && l.r_h_o_A < 2.2 && l.donated_oh_A > l.free_oh_A),
    s4_alternating_free_h: (t.free_h_pattern === "udud" || t.free_h_pattern === "dudu") &&
      t.oxygen_max_out_of_plane_A < 0.2,
    bound_against_fragmentation: iso.every((i) => i.D0_to_monomers_harmonic_cm1 > 0 &&
      i.D0_to_trimer_harmonic_cm1 > 0 && i.D0_to_two_dimers_harmonic_cm1 > 0),
    ring_survives: iso.every((i) => i.trajectory.max_r_oo_A < 3.5 &&
      i.trajectory.max_r_h_o_A < 2.5 && i.trajectory.min_hbond_angle_deg > 120),
    energy_conserved: iso.every((i) => i.trajectory.energy_drift_fraction < 0.02)
  };
},
// Cyclic pentamer. Vibrationally averaged O...O distance 2.76 A from terahertz VRT spectroscopy
// (Liu et al., Science 271, 62, 1996), as summarised by Keutsch & Saykally (PNAS 98, 10533, 2001).
// Independent electronic well depth -35.9 +/- 0.3 kcal/mol (Miliordos & Xantheas, JCP 142, 234303,
// 2015, CCSD(T)/CBS). Five free H cannot alternate, so exactly one neighbouring pair shares a side.
"pentamer0": function(p, tetramer, trimer, dimer) {
  const measured = 2.76, kcal = 4.184, quantum = 35.9 * kcal;
  const iso = [p.isotopologues.H2O, p.isotopologues.D2O];
  const pairs = p.pair_interactions_kj_mol.concat(p.diagonal_pair_interactions_kj_mol);
  const samePairs = (pattern) => Array.from(pattern).filter((s, k) => s === pattern[(k + 1) % pattern.length]).length;
  const lowest = Math.max(...p.free_h_arrangements.map((a) => a.De_kj_mol));
  return {
    measured_mean_r_oo_A: measured, mean_r_oo_gap_to_measured_A: p.mean_r_oo_A - measured,
    quantum_De_kj_mol: quantum, quantum_De_uncertainty_kj_mol: 0.3 * kcal,
    relative_gap_De_to_quantum: p.De_kj_mol / quantum - 1,
    // The contraction and the strengthening with ring size, dimer to pentamer: the model's
    // minima beside the measured averages, and the well depth per hydrogen bond beside CCSD(T).
    r_oo_by_size_A: [dimer.minimum.r_oo_A, trimer.mean_r_oo_A, tetramer.mean_r_oo_A, p.mean_r_oo_A],
    measured_r_oo_by_size_A: [this.dimerMeasured.r_oo_vibrationally_averaged_A, 2.85, 2.79, measured],
    De_per_hbond_by_size_kj_mol: [dimer.binding.De_kj_mol, trimer.De_kj_mol / 3, tetramer.De_kj_mol / 4, p.De_kj_mol / 5],
    quantum_De_per_hbond_by_size_kj_mol: [4.99 * kcal, 15.77 * kcal / 3, 27.39 * kcal / 4, quantum / 5],
    same_side_neighbours: samePairs(p.free_h_pattern),
    forces_consistent: p.force_check_max_relative_error < 1e-6 && pairs.length === 10 &&
      Math.abs(pairs.reduce((a, b) => a + b, 0) - p.interaction_kj_mol) < 1e-9,
    minimum_converged: p.residual_force_kj_mol_A < 1e-6 && iso.every((i) =>
      i.rigid_body_max_abs_cm1 < 5 && i.harmonic_cm1.length === 39 &&
      i.harmonic_cm1.every((w) => Number.isFinite(w) && w > 0)),
    cyclic_hydrogen_bonds: p.links.length === 5 && p.links.every((l) =>
      l.hbond_angle_deg > 135 && l.r_h_o_A < 2.2 && l.donated_oh_A > l.free_oh_A),
    // One frustrated neighbour pair, and no other arrangement of the free H relaxes lower.
    one_frustrated_pair: samePairs(p.free_h_pattern) === 1 && p.De_kj_mol >= lowest - 1e-6,
    bound_against_fragmentation: iso.every((i) => i.D0_to_monomers_harmonic_cm1 > 0 &&
      i.D0_to_tetramer_harmonic_cm1 > 0 && i.D0_to_trimer_and_dimer_harmonic_cm1 > 0),
    ring_survives: iso.every((i) => i.trajectory.max_r_oo_A < 3.5 &&
      i.trajectory.max_r_h_o_A < 2.5 && i.trajectory.min_hbond_angle_deg > 120),
    energy_conserved: iso.every((i) => i.trajectory.energy_drift_fraction < 0.02)
  };
},
// Water hexamer: four shapes. Independent references:
// - electronic well depths and their two-body parts, CCSD(T)/CBS in kcal/mol: Bates & Tschumper,
//   J. Phys. Chem. A 113, 3555 (2009), tabulated with the many-body split by Yu et al., J. Phys.
//   Chem. Lett. 13, 5068 (2022), Table S1 (the book is their Book 1, the lower of two);
// - measured rotational constants of the cage, 2.164, 1.131 and 1.069 GHz (Saykally and co-workers,
//   1996-97), and MP2 mean O...O distances, both from Losada & Leutwyler, J. Chem. Phys. 117, 2003
//   (2002), Table V and text;
// - the cage is the measured lowest isomer (Perez et al., Science 336, 897, 2012).
// The order of the isomers and every gap to a reference are reported, not gated: they grade the
// TIP4P comparison surface, which has no three-body forces.
"hexamer0": function(h) {
  const kcal = 4.184, names = ["prism", "cage", "book", "ring"], bonds = { prism: 9, cage: 8, book: 7, ring: 6 };
  const quantum = { prism: 45.92, cage: 45.67, book: 45.20, ring: 44.12 };
  const quantumPairs = { prism: 38.94, cage: 38.47, book: 36.02, ring: 32.71 };
  const mp2 = { prism: 2.84, cage: 2.81, book: 2.77, ring: 2.72 }, measuredCage = [2.164, 1.131, 1.069];
  const present = names.every((n) => h.isomers[n]), all = names.map((n) => h.isomers[n]).filter(Boolean);
  const each = (f) => Object.fromEntries(names.filter((n) => h.isomers[n]).map((n) => [n, f(h.isomers[n], n)]));
  const iso = all.flatMap((i) => [i.isotopologues.H2O, i.isotopologues.D2O]);
  const order = (value) => Object.keys(value).sort((a, b) => value[b] - value[a]);
  const above = (value) => { const top = Math.max(...Object.values(value));
    return Object.fromEntries(Object.entries(value).map(([n, e]) => [n, top - e])); };
  const De = each((i) => i.De_kj_mol / kcal), D0 = {};
  for (const w of ["H2O", "D2O"]) D0[w] = each((i) => i.isotopologues[w].D0_to_monomers_harmonic_cm1 * 0.0119626566 / kcal);
  const cage = h.isomers.cage && h.isomers.cage.isotopologues.H2O.rotational_constants_ghz;
  return {
    De_kcal_mol: De, quantum_De_kcal_mol: quantum, relative_gap_De_to_quantum: each((i, n) => De[n] / quantum[n] - 1),
    order_by_De: order(De), quantum_order_by_De: order(quantum),
    above_lowest_kcal_mol: above(De), quantum_above_lowest_kcal_mol: above(quantum),
    order_with_zero_point: { H2O: order(D0.H2O), D2O: order(D0.D2O) }, measured_lowest_isomer: "cage",
    above_lowest_with_zero_point_kcal_mol: { H2O: above(D0.H2O), D2O: above(D0.D2O) },
    // The model's interaction is a sum over pairs. Real water adds terms beyond pairs, less the cost of
    // deforming the molecules, and they favour the ring.
    pair_sum_kcal_mol: each((i) => -i.interaction_kj_mol / kcal), quantum_pair_sum_kcal_mol: quantumPairs,
    quantum_beyond_pairs_kcal_mol: each((_, n) => quantum[n] - quantumPairs[n]),
    mp2_mean_r_oo_A: mp2, mean_r_oo_gap_to_mp2_A: each((i, n) => i.mean_r_oo_A - mp2[n]),
    measured_cage_rotational_constants_ghz: measuredCage,
    cage_rotational_constants_relative_gap: cage && cage.map((c, k) => c / measuredCage[k] - 1),
    four_shapes: present && names.every((n) => h.isomers[n].frame === n && h.isomers[n].hydrogen_bonds.length === bonds[n]),
    forces_consistent: present && all.every((i) => i.force_check_max_relative_error < 1e-6 && i.pair_interactions_kj_mol.length === 15 &&
      Math.abs(i.pair_interactions_kj_mol.reduce((a, b) => a + b, 0) - i.interaction_kj_mol) < 1e-9),
    minima_converged: present && all.every((i) => i.residual_force_kj_mol_A < 1e-6) && iso.every((i) =>
      i.rigid_body_max_abs_cm1 < 5 && i.harmonic_cm1.length === 48 && i.harmonic_cm1.every((w) => Number.isFinite(w) && w > 0)),
    // No arrangement that relaxed into a shape lies below the one reported for it.
    lowest_of_each_shape: present && names.every((n) => h.isomers[n].De_kj_mol >= h.relaxed_De_kj_mol[n][0] - 1e-5),
    bound_against_fragmentation: iso.length === 8 && iso.every((i) => i.D0_to_pentamer_harmonic_cm1 > 0 &&
      i.D0_to_tetramer_and_dimer_harmonic_cm1 > 0 && i.D0_to_two_trimers_harmonic_cm1 > 0 && i.D0_to_monomers_harmonic_cm1 > 0),
    shapes_survive: present && all.every((i) => i.trajectory.max_r_h_o_A < 2.6 && i.trajectory.min_hbond_angle_deg > 110),
    energy_conserved: present && all.every((i) => i.trajectory.energy_drift_fraction < 0.02)
  };
},
// Measured gas-phase water dimer. D0, the energy to separate the dimer from its ground state into two
// ground-state molecules, from velocity-map imaging of state-selected predissociation: (H2O)2
// 1105 +/- 10 cm^-1 (Rocher-Casterline, Ch'ng, Mollner & Reisler, J. Chem. Phys. 134, 211101, 2011),
// (D2O)2 1244 +/- 10 cm^-1 (Ch'ng, Samanta, Czako, Bowman & Reisler, J. Am. Chem. Soc. 134, 15430,
// 2012). The vibrationally averaged O...O distance 2.976 A from molecular-beam electric resonance
// (Dyke, Mack & Muenter, J. Chem. Phys. 66, 498, 1977). The donor's hydrogen-bonded O-H stretch
// fundamental, 3601 cm^-1 in jet-cooled infrared spectra (Huang & Miller, J. Chem. Phys. 91, 6613,
// 1989); measured H2O nu1 is 3657.05, so the hydrogen bond shifts it by -56 cm^-1.
"dimerMeasured": {
  D0_cm1: { H2O: 1105, D2O: 1244 }, D0_uncertainty_cm1: 10,
  r_oo_vibrationally_averaged_A: 2.976,
  donor_bonded_oh_fundamental_cm1: 3601
},
// An independent quantum comparison, not a measurement: the CCSD(T) basis-set-limit minimum
// (Klopper, van Duijneveldt-van de Rijdt & van Duijneveldt, Phys. Chem. Chem. Phys. 2, 2227, 2000).
"dimerQuantum": { De_kj_mol: 21.0, r_oo_equilibrium_A: 2.912 },
// The published TIP4P dimer minimum with rigid monomers (Jorgensen et al., J. Chem. Phys. 79, 926,
// 1983): checks this scenario's intermolecular terms against an independent calculation.
"dimerTip4pRigid": { De_kj_mol: 26.1, r_oo_A: 2.75 },
// Validation only: grades the dimer's minimum and its zero-point-corrected binding. None feeds back.
"dimer0": function(d) {
  const self = TRECH_CHECKS["h2o_molecule_stability"];
  const ref = self.dimerMeasured, quantum = self.dimerQuantum, rigid = self.dimerTip4pRigid;
  const iso = d.isotopologues, min = d.minimum;
  const gapD0 = {}, rigidModes = [];
  for (const name of ["H2O", "D2O"]) {
    gapD0[name] = (iso[name].D0_harmonic_cm1 - ref.D0_cm1[name]) / ref.D0_cm1[name];
    rigidModes.push(iso[name].rigid_body_max_abs_cm1);
  }
  const softest = Math.min(...["H2O", "D2O"].map((n) => iso[n].harmonic_intermolecular_cm1[0]));
  return {
    measured_D0_cm1: ref.D0_cm1,
    measured_r_oo_vibrationally_averaged_A: ref.r_oo_vibrationally_averaged_A,
    quantum_comparison: quantum,
    published_tip4p_rigid: rigid,
    relative_gap_D0_to_measured: gapD0,
    D0_isotope_difference_cm1: iso.D2O.D0_harmonic_cm1 - iso.H2O.D0_harmonic_cm1,
    measured_D0_isotope_difference_cm1: ref.D0_cm1.D2O - ref.D0_cm1.H2O,
    r_oo_gap_to_measured_A: min.r_oo_A - ref.r_oo_vibrationally_averaged_A,
    r_oo_gap_to_quantum_equilibrium_A: min.r_oo_A - quantum.r_oo_equilibrium_A,
    relative_gap_De_to_quantum: (d.binding.De_kj_mol - quantum.De_kj_mol) / quantum.De_kj_mol,
    relative_gap_De_to_published_tip4p: (d.binding.De_kj_mol - rigid.De_kj_mol) / rigid.De_kj_mol,
    r_oo_gap_to_published_tip4p_A: min.r_oo_A - rigid.r_oo_A,
    // The analytic forces are the energy's gradient (central difference, relative 1e-6).
    forces_consistent: d.force_check_max_relative_error < 1e-6,
    // A converged minimum: the six rigid-body modes stay below 5 cm^-1 and all 12 vibrations are real.
    minimum_converged: Math.max(...rigidModes) < 5 && softest > 0,
    // The scenario's intermolecular terms reproduce the published TIP4P dimer: De within 5 % and
    // R(O...O) within 0.03 A. Flexible monomers relax a little in the bond, so this is not exact.
    matches_published_tip4p: Math.abs(d.binding.De_kj_mol - rigid.De_kj_mol) / rigid.De_kj_mol <= 0.05 &&
                             Math.abs(min.r_oo_A - rigid.r_oo_A) <= 0.03,
    // A hydrogen bond formed: near-linear O-H...O, H...O well inside van der Waals contact (2.7 A),
    // and the donated O-H bond stretched beyond the donor's free one.
    hydrogen_bond_formed: min.hbond_angle_deg > 160 && min.r_h_o_A < 2.2 &&
                          min.donor_bonded_oh_A > min.donor_free_oh_A,
    // Heavy water binds more strongly (it loses less zero-point energy on binding), as measured.
    isotope_order_as_measured: iso.D2O.D0_harmonic_cm1 > iso.H2O.D0_harmonic_cm1
  };
},
// Validation only: grades the dimer's quasi-classical intramolecular fundamentals. None feeds back.
"dimerFundamentals0": function(qc) {
  const self = TRECH_CHECKS["h2o_molecule_stability"];
  const run = qc.isotopologues.H2O, f = run.fundamentals_cm1, mono = qc.monomer_fundamentals_cm1;
  const measuredBonded = self.dimerMeasured.donor_bonded_oh_fundamental_cm1;
  const measuredShift = measuredBonded - self.measured.H2O.fundamental.symmetric_stretch;
  const shift = f.donor_bonded_oh - mono.symmetric_stretch;
  return {
    measured_donor_bonded_oh_cm1: measuredBonded,
    relative_gap_donor_bonded_oh_to_measured: (f.donor_bonded_oh - measuredBonded) / measuredBonded,
    donor_bonded_shift_from_monomer_nu1_cm1: shift,
    measured_donor_bonded_shift_cm1: measuredShift,
    // The hydrogen bond lowers the donated O-H stretch below the monomer's nu1 and below the
    // donor's free O-H, as measured.
    donor_oh_red_shifted: shift < 0 && f.donor_bonded_oh < f.donor_free_oh,
    // The dimer stays bound in every trajectory: R(O...O) never beyond 3.5 A.
    stays_bound: run.r_oo_range_A[1] < 3.5,
    replicas_energy_conserved: run.worst_energy_drift_fraction < 0.02
  };
}
});
