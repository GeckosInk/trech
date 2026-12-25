// Sputnik north-star item: simulate a single H2O molecule and show that its
// bonds are STABLE OVER TIME -- it oscillates around its equilibrium geometry
// without "exploding" (atoms flying apart).
//
// Honest framing: Geant4 transports elementary particles but does NOT form or
// evolve molecular bonds (a bound H2O molecule is a quantum/classical-MD
// object, not a particle-transport one). So the molecule here is evolved by a
// classical molecular-dynamics integrator in the deterministic hook layer (the
// same one-tick-per-Geant4-event pattern as testscenario_pascal/osmotic), with
// the three nuclei (O, H, H) as point masses bound by a flexible-water force
// field. The classical force field is the "physics for comparison"; the test is
// whether the integrated trajectory stays bound and energy-conserving.
//
// Model (anharmonic valence force field, since 2026-12-09):
//   - O-H bonds: Morse V = De (1 - exp(-a (r - r0)))^2, r0 = 0.9572 A. De = 5.447 eV is the
//     HO-H bond dissociation energy (D0 = 41146 cm^-1, Boyarkin et al. 2013, plus the zero-point
//     difference of H2O and OH), a thermochemical measurement independent of the spectra graded
//     below; a = sqrt(f_rr / 2 De) keeps the literature curvature f_rr.
//   - H-O-H angle: V = 1/2 f_tt (theta - theta0)^2, theta0 = 104.52 deg
//   - couplings: f_rr' (r1 - r0)(r2 - r0) + f_rt ((r1 - r0) + (r2 - r0)) (theta - theta0)
//   - quadratic constants f_rr, f_rr', f_rt, f_tt: the harmonic valence force field of Hoy,
//     Mills and Strey (Mol. Phys. 24, 1265, 1972)
//   - velocity-Verlet integration (NVE: total energy conserved)
//   - isotopic masses 16O = 15.994915, 1H = 1.007825, 2H = 2.014102 amu (spectroscopy refers to
//     H2(16)O and D2(16)O); length A, time fs, energy amu*A^2/fs^2
// Until 2026-12-09 the bonds and angle were uncoupled harmonic springs, whose spectrum sat 1.3 %,
// 9.5 % and 2.6 % below measured water (docs/scenarios/water_molecule_spectrum.md).
// Since 2026-12-19 a comparison stage puts two molecules on this surface, bound by TIP4P intermolecular
// terms, and measures the hydrogen-bonded dimer: its minimum, binding energy, normal modes and
// quasi-classical fundamentals (`dimer_structure`, `dimer_fundamentals`).
// The same comparison now includes a cyclic trimer, the local stretches of HDO, the S4 tetramer, the
// cyclic pentamer (2026-12-23) and the hexamer's prism, cage, book and ring (2026-12-26).
// Run:
//   trech run examples/scenarios/h2o_molecule_stability/h2o_molecule_stability.js \
//        --events 2000 --output build/dev/out_h2o_molecule
// Inspect: trech_hook_emits.jsonl carries per-window `molecule_snapshot` and a
// final `molecule_summary` with bond/angle/energy stability metrics.

TRECH_INCLUDE("../../../js/trech_helpers.js");
const helpers = globalThis.TRECH_HELPERS;
if (!helpers) {
  throw new Error("TRECH_HELPERS not available; include trech_helpers.js");
}
const units = helpers.units;
const geometry = helpers.geometry;

// ---- physical constants (real water, classical anharmonic valence force field) ----
const DEG = Math.PI / 180.0;
const AJ = 0.0602214076;        // attojoule -> amu*A^2/fs^2
const EV = 0.0096485332;        // electronvolt -> amu*A^2/fs^2
const R0 = 0.9572;              // O-H equilibrium length (A)
const THETA0 = 104.52 * DEG;    // H-O-H equilibrium angle (rad)
// Hoy, Mills & Strey (1972) harmonic valence force field of H2O (aJ, A, rad).
const FRR = 8.4537 * AJ;        // O-H stretch (amu/fs^2)
const FRR2 = -0.1013 * AJ;      // stretch-stretch coupling (amu/fs^2)
const FRT = 0.2588 * AJ;        // stretch-bend coupling (amu*A/fs^2 /rad)
const FTT = 0.6972 * AJ;        // bend (amu*A^2/fs^2 /rad^2)
const DE = 5.447 * EV;          // HO-H Morse well depth from the measured dissociation energy
const MORSE_A = Math.sqrt(FRR / (2 * DE));  // Morse range (1/A); curvature at r0 is FRR
const ISOTOPE = { O: 15.994915, H: 1.007825, D: 2.014102 };
const MASS = { O: ISOTOPE.O, H: ISOTOPE.H };
// Per-nucleus masses of an isotopologue (same Born-Oppenheimer surface, different nuclei).
const isotopologue = (h1, h2) => ({ O: ISOTOPE.O, H1: ISOTOPE[h1], H2: ISOTOPE[h2] });
const H2O = isotopologue("H", "H");
const D2O = isotopologue("D", "D");
const DT = 0.2;                 // integration timestep (fs)
const TOTAL_TICKS = 2000;
const WINDOW = 100;             // emit a snapshot every WINDOW ticks
const FRAME_EVERY = 2;          // emit a 3D material_frame every FRAME_EVERY ticks
const observer = helpers.observer;

// ---- tiny 3-vector helpers ----
const v = (x, y, z) => ({ x, y, z });
const add = (a, b) => v(a.x + b.x, a.y + b.y, a.z + b.z);
const sub = (a, b) => v(a.x - b.x, a.y - b.y, a.z - b.z);
const scale = (a, s) => v(a.x * s, a.y * s, a.z * s);
const dot = (a, b) => a.x * b.x + a.y * b.y + a.z * b.z;
const norm = (a) => Math.sqrt(dot(a, a));
const unit = (a) => { const n = norm(a); return n > 0 ? scale(a, 1 / n) : v(0, 0, 0); };

// Equilibrium geometry: O at origin, H1/H2 symmetric in the xy-plane.
function equilibriumPositions() {
  const half = THETA0 / 2;
  return {
    O: v(0, 0, 0),
    H1: v(R0 * Math.cos(half), R0 * Math.sin(half), 0),
    H2: v(R0 * Math.cos(half), -R0 * Math.sin(half), 0)
  };
}

// Forces + potential energy + geometry observables for a configuration.
function computeForces(pos) {
  TRECH_TRACE.authored("h2o_molecule_stability.computeForces");  // residual authored law (migration ledger)
  const d1 = sub(pos.H1, pos.O), d2 = sub(pos.H2, pos.O);
  const r1 = norm(d1), r2 = norm(d2);
  const u1 = scale(d1, 1 / r1), u2 = scale(d2, 1 / r2);
  let cosT = Math.max(-1, Math.min(1, dot(u1, u2)));
  const theta = Math.acos(cosT);
  const sinT = Math.max(1e-8, Math.sqrt(1 - cosT * cosT));
  const s1 = r1 - R0, s2 = r2 - R0, dt = theta - THETA0;

  // Morse stretches, stretch-stretch and stretch-bend couplings, harmonic bend.
  const e1 = Math.exp(-MORSE_A * s1), e2 = Math.exp(-MORSE_A * s2);
  const pe = DE * ((1 - e1) * (1 - e1) + (1 - e2) * (1 - e2)) +
             FRR2 * s1 * s2 + FRT * (s1 + s2) * dt + 0.5 * FTT * dt * dt;
  const dVdr1 = 2 * DE * MORSE_A * e1 * (1 - e1) + FRR2 * s2 + FRT * dt;
  const dVdr2 = 2 * DE * MORSE_A * e2 * (1 - e2) + FRR2 * s1 + FRT * dt;
  const dVdt = FRT * (s1 + s2) + FTT * dt;

  // Radial forces (-dV/dr along each bond) and the standard angle force (-dV/dtheta).
  let fH1 = scale(u1, -dVdr1), fH2 = scale(u2, -dVdr2);
  const fa = scale(sub(u2, scale(u1, cosT)), dVdt / (sinT * r1));
  const fb = scale(sub(u1, scale(u2, cosT)), dVdt / (sinT * r2));
  fH1 = add(fH1, fa);
  fH2 = add(fH2, fb);
  const fO = scale(add(fH1, fH2), -1);
  return { fO, fH1, fH2, pe, bond1: r1, bond2: r2, angle: theta };
}

function kineticEnergy(vel, m = H2O) {
  return 0.5 * (m.O * dot(vel.O, vel.O) +
                m.H1 * dot(vel.H1, vel.H1) +
                m.H2 * dot(vel.H2, vel.H2));
}

// Velocity-Verlet step (NVE). Mutates pos/vel in state, returns observables.
function verletStep(state) {
  const { pos, vel } = state;
  const m = state.mass || H2O;
  const f0 = state.force;
  const accel = (f, m) => scale(f, 1 / m);
  // r(t+dt) = r + v dt + 1/2 a dt^2
  const aO = accel(f0.fO, m.O), aH1 = accel(f0.fH1, m.H1), aH2 = accel(f0.fH2, m.H2);
  pos.O = add(pos.O, add(scale(vel.O, DT), scale(aO, 0.5 * DT * DT)));
  pos.H1 = add(pos.H1, add(scale(vel.H1, DT), scale(aH1, 0.5 * DT * DT)));
  pos.H2 = add(pos.H2, add(scale(vel.H2, DT), scale(aH2, 0.5 * DT * DT)));
  const f1 = computeForces(pos);
  // v(t+dt) = v + 1/2 (a(t) + a(t+dt)) dt
  const aO1 = accel(f1.fO, m.O), aH11 = accel(f1.fH1, m.H1), aH21 = accel(f1.fH2, m.H2);
  vel.O = add(vel.O, scale(add(aO, aO1), 0.5 * DT));
  vel.H1 = add(vel.H1, scale(add(aH1, aH11), 0.5 * DT));
  vel.H2 = add(vel.H2, scale(add(aH2, aH21), 0.5 * DT));
  state.force = f1;
  const ke = kineticEnergy(vel, m);
  return { bond1: f1.bond1, bond2: f1.bond2, angle: f1.angle, pe: f1.pe, ke, etot: f1.pe + ke };
}

// ---- thermal ensemble and vibrational spectrum -------------------------------------------------
// After the stability run, the same force field is sampled as a thermal ensemble: REPLICAS copies
// start at the equilibrium geometry with Maxwell-Boltzmann velocities at ENSEMBLE_T (ctx.rng), lose
// their centre-of-mass and rigid-rotation parts, and are scaled to the canonical mean vibrational
// energy 3 kT (three near-harmonic modes at 300 K, potential energy zero at equilibrium), so equipartition gives a
// kinetic temperature of ENSEMBLE_T. Each replica runs SPECTRUM_STEPS velocity-Verlet steps; the
// power spectra of the symmetric-stretch, antisymmetric-stretch and bend coordinates, summed over
// replicas, locate the molecule's vibrational frequencies. These are this classical force field's
// frequencies (the physics for comparison); the validation companion grades them.
const KB_AMU = 8.31446262e-7;      // Boltzmann constant in amu*A^2/fs^2 per K
const C_CM_PER_FS = 2.99792458e-5; // speed of light, cm/fs (frequency in fs^-1 -> cm^-1)
const ENSEMBLE_T = 300.0;
const REPLICAS = 8;
const SPECTRUM_STEPS = 8192;       // per replica: 1.64 ps at 0.2 fs, 20.4 cm^-1 bins
const BANDS_CM1 = { bend: [1000, 2400], symmetric_stretch: [2800, 4800], antisymmetric_stretch: [2800, 4800] };

const cross = (a, b) => v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);

// Remove centre-of-mass velocity and rigid rotation (omega = I^-1 L about the centre of mass).
function removeRigidMotion(pos, vel, mass = H2O) {
  const atoms = [["O", mass.O], ["H1", mass.H1], ["H2", mass.H2]];
  const total = mass.O + mass.H1 + mass.H2;
  let com = v(0, 0, 0), p = v(0, 0, 0);
  for (const [k, m] of atoms) { com = add(com, scale(pos[k], m / total)); p = add(p, scale(vel[k], m)); }
  for (const [k] of atoms) vel[k] = sub(vel[k], scale(p, 1 / total));
  let L = v(0, 0, 0);
  const I = [[0, 0, 0], [0, 0, 0], [0, 0, 0]];
  for (const [k, m] of atoms) {
    const r = sub(pos[k], com);
    L = add(L, scale(cross(r, vel[k]), m));
    const rr = dot(r, r), c = [r.x, r.y, r.z];
    for (let i = 0; i < 3; i += 1) {
      for (let j = 0; j < 3; j += 1) I[i][j] += m * ((i === j ? rr : 0) - c[i] * c[j]);
    }
  }
  const det = I[0][0] * (I[1][1] * I[2][2] - I[1][2] * I[2][1]) -
              I[0][1] * (I[1][0] * I[2][2] - I[1][2] * I[2][0]) +
              I[0][2] * (I[1][0] * I[2][1] - I[1][1] * I[2][0]);
  const solve = (col) => {  // Cramer: replace column `col` of I with L
    const M = I.map((row) => row.slice());
    const l = [L.x, L.y, L.z];
    for (let i = 0; i < 3; i += 1) M[i][col] = l[i];
    return (M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) -
            M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
            M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0])) / det;
  };
  const omega = v(solve(0), solve(1), solve(2));
  for (const [k] of atoms) vel[k] = sub(vel[k], cross(omega, sub(pos[k], com)));
}

// In-place iterative radix-2 FFT (n a power of two).
function fft(re, im) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i += 1) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) { let t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = -2 * Math.PI / len, wr = Math.cos(ang), wi = Math.sin(ang);
    for (let i = 0; i < n; i += len) {
      let cr = 1, ci = 0;
      for (let k = 0; k < len / 2; k += 1) {
        const a = i + k, b = a + len / 2;
        const xr = re[b] * cr - im[b] * ci, xi = re[b] * ci + im[b] * cr;
        re[b] = re[a] - xr; im[b] = im[a] - xi; re[a] += xr; im[a] += xi;
        const nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
      }
    }
  }
}

// Adds the Hann-windowed power spectrum of `series` (mean removed) into `power`.
function accumulatePower(series, power) {
  const n = series.length;
  let mean = 0;
  for (let i = 0; i < n; i += 1) mean += series[i] / n;
  const re = new Float64Array(n), im = new Float64Array(n);
  for (let i = 0; i < n; i += 1) re[i] = (series[i] - mean) * 0.5 * (1 - Math.cos(2 * Math.PI * i / (n - 1)));
  fft(re, im);
  for (let k = 0; k <= n / 2; k += 1) power[k] += re[k] * re[k] + im[k] * im[k];
}

// Strongest bin inside a band, refined by a parabola through the log power of its neighbours.
function peakCm1(power, band, binCm1) {
  let best = -1;
  for (let k = Math.ceil(band[0] / binCm1); k <= Math.floor(band[1] / binCm1) && k < power.length - 1; k += 1) {
    if (best < 0 || power[k] > power[best]) best = k;
  }
  const l = Math.log(power[best - 1]), c = Math.log(power[best]), r = Math.log(power[best + 1]);
  const delta = (l - 2 * c + r) !== 0 ? 0.5 * (l - r) / (l - 2 * c + r) : 0;
  return (best + delta) * binCm1;
}

function thermalSpectrum(rng) {
  const powers = { symmetric_stretch: new Float64Array(SPECTRUM_STEPS / 2 + 1),
                   antisymmetric_stretch: new Float64Array(SPECTRUM_STEPS / 2 + 1),
                   bend: new Float64Array(SPECTRUM_STEPS / 2 + 1) };
  let keSum = 0, keCount = 0, worstDrift = 0;
  for (let rep = 0; rep < REPLICAS; rep += 1) {
    const pos = equilibriumPositions();
    const draw = (m) => { const s = Math.sqrt(KB_AMU * ENSEMBLE_T / m); return v(rng.normal(0, s), rng.normal(0, s), rng.normal(0, s)); };
    const vel = { O: draw(H2O.O), H1: draw(H2O.H1), H2: draw(H2O.H2) };
    removeRigidMotion(pos, vel);
    const f = Math.sqrt(3 * KB_AMU * ENSEMBLE_T / kineticEnergy(vel));
    for (const k of ["O", "H1", "H2"]) vel[k] = scale(vel[k], f);
    const replica = { pos, vel, force: computeForces(pos) };
    const e0 = kineticEnergy(vel);
    const sym = new Float64Array(SPECTRUM_STEPS), asym = new Float64Array(SPECTRUM_STEPS);
    const bend = new Float64Array(SPECTRUM_STEPS);
    let eMin = Infinity, eMax = -Infinity;
    for (let i = 0; i < SPECTRUM_STEPS; i += 1) {
      const obs = verletStep(replica);
      sym[i] = 0.5 * (obs.bond1 + obs.bond2);
      asym[i] = 0.5 * (obs.bond1 - obs.bond2);
      bend[i] = obs.angle;
      keSum += obs.ke; keCount += 1;
      eMin = Math.min(eMin, obs.etot); eMax = Math.max(eMax, obs.etot);
    }
    worstDrift = Math.max(worstDrift, (eMax - eMin) / e0);
    accumulatePower(sym, powers.symmetric_stretch);
    accumulatePower(asym, powers.antisymmetric_stretch);
    accumulatePower(bend, powers.bend);
  }
  const binCm1 = 1 / (SPECTRUM_STEPS * DT * C_CM_PER_FS);
  const peaks = {};
  for (const mode of Object.keys(BANDS_CM1)) peaks[mode] = peakCm1(powers[mode], BANDS_CM1[mode], binCm1);
  return {
    temperature_target_k: ENSEMBLE_T,
    // Three vibrational degrees of freedom after removing translation and rotation.
    temperature_kinetic_k: 2 * (keSum / keCount) / (3 * KB_AMU),
    replicas: REPLICAS, steps_per_replica: SPECTRUM_STEPS, dt_fs: DT,
    duration_ps_per_replica: SPECTRUM_STEPS * DT / 1000,
    bin_cm1: binCm1,
    worst_energy_drift_fraction: worstDrift,
    peaks_cm1: peaks,
    method: "Hann-windowed FFT power of internal coordinates, summed over replicas; parabolic peak refinement"
  };
}

// ---- quasi-classical fundamentals ------------------------------------------------------------
// A classical trajectory at 300 K vibrates near the bottom of the well, so its frequencies are the
// surface's harmonic frequencies. A measured fundamental is the quantum v=0 -> 1 transition. By the
// correspondence principle that transition frequency equals the classical frequency of a trajectory
// with the mode's action halfway between the two levels: one quantum (J = hbar) in the excited mode
// and the zero-point half quantum in each other mode. For a Dunham-type energy expansion this is
// exact to second order: dE/dJ_k at J_k = 1, J_j = 1/2 gives omega_k + 2 x_kk + 1/2 sum_j x_kj, the
// fundamental. Each mode's actions are set in the harmonic normal coordinates of this surface (a
// numerical Hessian), with phases from ctx.rng, and the excited coordinate's spectrum is measured as
// above. The same surface with deuterium masses predicts D2O: the Born-Oppenheimer surface does not
// depend on the isotopes, so this tests the surface, not the masses it was built with.
const HBAR = 6.35077993e-3;         // reduced Planck constant in amu*A^2/fs
const QC_REPLICAS = 4;              // random phase sets per excited mode
const NUCLEI = ["O", "H1", "H2"];
const flatten = (p) => NUCLEI.flatMap((k) => [p[k].x, p[k].y, p[k].z]);
const unflatten = (x) => ({ O: v(x[0], x[1], x[2]), H1: v(x[3], x[4], x[5]), H2: v(x[6], x[7], x[8]) });

// Eigen-decomposition of a symmetric matrix by cyclic Jacobi rotations (deterministic order).
function jacobiEigen(A) {
  const n = A.length, a = A.map((row) => row.slice());
  const V = a.map((row, i) => row.map((_, j) => (i === j ? 1 : 0)));
  for (let sweep = 0; sweep < 100; sweep += 1) {
    let off = 0;
    for (let i = 0; i < n; i += 1) for (let j = i + 1; j < n; j += 1) off += a[i][j] * a[i][j];
    if (off < 1e-30) break;
    for (let p = 0; p < n; p += 1) {
      for (let q = p + 1; q < n; q += 1) {
        if (Math.abs(a[p][q]) < 1e-300) continue;
        const tau = (a[q][q] - a[p][p]) / (2 * a[p][q]);
        const t = Math.sign(tau || 1) / (Math.abs(tau) + Math.sqrt(1 + tau * tau));
        const c = 1 / Math.sqrt(1 + t * t), sn = t * c;
        for (let k = 0; k < n; k += 1) {
          const akp = a[k][p], akq = a[k][q];
          a[k][p] = c * akp - sn * akq; a[k][q] = sn * akp + c * akq;
        }
        for (let k = 0; k < n; k += 1) {
          const apk = a[p][k], aqk = a[q][k];
          a[p][k] = c * apk - sn * aqk; a[q][k] = sn * apk + c * aqk;
        }
        for (let k = 0; k < n; k += 1) {
          const vkp = V[k][p], vkq = V[k][q];
          V[k][p] = c * vkp - sn * vkq; V[k][q] = sn * vkp + c * vkq;
        }
      }
    }
  }
  return { values: a.map((row, i) => row[i]), vectors: V };
}

// Harmonic normal modes of the surface at equilibrium for one isotopologue: a central-difference
// Hessian of computeForces, mass-weighted and diagonalised. Returns the three vibrations (the six
// translations and rotations have zero eigenvalues), each named by its internal-coordinate motion.
function normalModes(mass) {
  const x0 = flatten(equilibriumPositions());
  const m9 = NUCLEI.flatMap((k) => [mass[k], mass[k], mass[k]]);
  const h = 1e-4;
  const H = x0.map(() => new Array(9).fill(0));
  for (let j = 0; j < 9; j += 1) {
    const xp = x0.slice(), xm = x0.slice();
    xp[j] += h; xm[j] -= h;
    const fp = computeForces(unflatten(xp)), fm = computeForces(unflatten(xm));
    const gp = flatten({ O: fp.fO, H1: fp.fH1, H2: fp.fH2 }), gm = flatten({ O: fm.fO, H1: fm.fH1, H2: fm.fH2 });
    for (let i = 0; i < 9; i += 1) H[i][j] = -(gp[i] - gm[i]) / (2 * h);
  }
  const W = H.map((row, i) => row.map((_, j) => 0.5 * (H[i][j] + H[j][i]) / Math.sqrt(m9[i] * m9[j])));
  const eig = jacobiEigen(W);
  const order = eig.values.map((val, i) => i).sort((i, j) => eig.values[j] - eig.values[i]).slice(0, 3);
  const eq = equilibriumPositions();
  const u1 = unit(eq.H1), u2 = unit(eq.H2);
  const modes = order.map((col) => {
    const vector = eig.vectors.map((row) => row[col]);
    const d = unflatten(vector.map((e, i) => e / Math.sqrt(m9[i])));
    const dr1 = dot(sub(d.H1, d.O), u1), dr2 = dot(sub(d.H2, d.O), u2);
    return { omega: Math.sqrt(eig.values[col]), vector, dr1, dr2 };
  });
  modes.sort((p, q) => p.omega - q.omega);
  modes[0].name = "bend";
  for (const mode of modes.slice(1)) {
    if (mass.H1 === mass.H2) {
      mode.name = mode.dr1 * mode.dr2 > 0 ? "symmetric_stretch" : "antisymmetric_stretch";
    } else {
      // HDO breaks exchange symmetry. Identify the moving bond by its extension.
      const movingMass = Math.abs(mode.dr1) > Math.abs(mode.dr2) ? mass.H1 : mass.H2;
      mode.name = movingMass === ISOTOPE.H ? "oh_stretch" : "od_stretch";
    }
  }
  return { modes, x0, m9 };
}

const COORDINATE = {
  symmetric_stretch: (obs) => 0.5 * (obs.bond1 + obs.bond2),
  antisymmetric_stretch: (obs) => 0.5 * (obs.bond1 - obs.bond2),
  bend: (obs) => obs.angle,
  oh_stretch: (obs, mass) => mass.H1 === ISOTOPE.H ? obs.bond1 : obs.bond2,
  od_stretch: (obs, mass) => mass.H1 === ISOTOPE.D ? obs.bond1 : obs.bond2
};

function quasiClassicalFundamentals(rng, mass) {
  const { modes, x0, m9 } = normalModes(mass);
  const harmonic = {}, fundamentals = {};
  let worstDrift = 0;
  const toCm1 = (omega) => omega / (2 * Math.PI * C_CM_PER_FS);
  for (const target of modes) {
    harmonic[target.name] = toCm1(target.omega);
    const power = new Float64Array(SPECTRUM_STEPS / 2 + 1);
    for (let rep = 0; rep < QC_REPLICAS; rep += 1) {
      const x = x0.slice(), xv = new Array(9).fill(0);
      let evib = 0;
      for (const mode of modes) {
        const energy = HBAR * mode.omega * (mode === target ? 1.0 : 0.5);
        const phase = 2 * Math.PI * rng.uniform();
        const amp = Math.sqrt(2 * energy) / mode.omega;
        for (let i = 0; i < 9; i += 1) {
          const e = mode.vector[i] / Math.sqrt(m9[i]);
          x[i] += amp * Math.cos(phase) * e;
          xv[i] -= amp * mode.omega * Math.sin(phase) * e;
        }
        evib += energy;
      }
      const pos = unflatten(x), vel = unflatten(xv);
      removeRigidMotion(pos, vel, mass);
      const replica = { pos, vel, mass, force: computeForces(pos) };
      const series = new Float64Array(SPECTRUM_STEPS);
      let eMin = Infinity, eMax = -Infinity;
      for (let i = 0; i < SPECTRUM_STEPS; i += 1) {
        const obs = verletStep(replica);
        series[i] = COORDINATE[target.name](obs, mass);
        eMin = Math.min(eMin, obs.etot); eMax = Math.max(eMax, obs.etot);
      }
      worstDrift = Math.max(worstDrift, (eMax - eMin) / evib);
      accumulatePower(series, power);
    }
    const binCm1 = 1 / (SPECTRUM_STEPS * DT * C_CM_PER_FS);
    // Anharmonic shifts are a few percent; this band excludes the overtone 2 nu2 below nu1.
    fundamentals[target.name] = peakCm1(power, [0.9 * harmonic[target.name], 1.05 * harmonic[target.name]], binCm1);
  }
  return { harmonic_cm1: harmonic, fundamentals_cm1: fundamentals, worst_energy_drift_fraction: worstDrift };
}

// ---- hydrogen-bonded dimer (since 2026-12-19) ------------------------------------------------
// Two molecules, each on the valence surface above, held together by the TIP4P intermolecular
// potential (Jorgensen, Chandrasekhar, Madura, Impey & Klein, J. Chem. Phys. 79, 926, 1983):
// +0.52 e on each H, -1.04 e on a massless site M 0.15 A from O along the H-O-H bisector, and a
// Lennard-Jones O-O term A/r^12 - C/r^6 (A = 600e3 kcal A^12/mol, C = 610 kcal A^6/mol). TIP4P
// uses the measured monomer geometry (0.9572 A, 104.52 deg) this surface already has, and its
// constants were fitted to liquid water at 298 K (density, enthalpy of vaporization), not to the
// gas-phase dimer the validation companion grades. On a flexible molecule M is the fixed linear
// combination O + gM ((H1 - O) + (H2 - O)), gM = 0.15 / (2 r0 cos(theta0 / 2)): 0.15 A along
// the bisector at equilibrium, and its force is shared out with the same weights. Charges inside
// one molecule do not interact: there the valence surface is the whole interaction.
const KCAL = 4.184e-4;                   // kcal/mol -> amu*A^2/fs^2
const COULOMB = 14.3996454784 * EV;      // e^2 / (4 pi eps0) in amu*A^3/fs^2
const TIP4P = { qH: 0.52, qM: -1.04, rOM: 0.15, A: 600e3 * KCAL, C: 610 * KCAL };
const GAMMA_M = TIP4P.rOM / (2 * R0 * Math.cos(THETA0 / 2));
const CM1 = 2 * Math.PI * HBAR * C_CM_PER_FS;  // one wavenumber as an energy (amu*A^2/fs^2)
const KJ_PER_MOL = 1e4;                  // amu*A^2/fs^2 -> kJ/mol
// Flat layout: molecule A (the donor) is atoms 0-2 (O, H1, H2), molecule B (the acceptor) 3-5.
// A's H1 is the donated hydrogen.
const DIMER_COORDS = 18;
const atomAt = (x, i) => v(x[3 * i], x[3 * i + 1], x[3 * i + 2]);
const monomerOf = (x, k) => ({ O: atomAt(x, 3 * k), H1: atomAt(x, 3 * k + 1), H2: atomAt(x, 3 * k + 2) });
const clusterMasses = (x, mass) => x.map((_, i) => mass[NUCLEI[Math.floor(i / 3) % 3]]);

function addForce(f, atom, F) {
  f[3 * atom] += F.x; f[3 * atom + 1] += F.y; f[3 * atom + 2] += F.z;
}

// Forces (flat, -dV/dx), the total potential and its intra-/intermolecular parts. Each molecule's
// valence terms come from computeForces; the intermolecular sum runs on flat scalars (it is the
// inner loop of the dimer's trajectories).
const SITE_CHARGE = [TIP4P.qH, TIP4P.qH, TIP4P.qM];
function clusterForces(x) {
  const count = x.length / 9;
  const f = new Array(x.length).fill(0);
  let peIntra = 0;
  for (let k = 0; k < count; k += 1) {
    const m = computeForces(monomerOf(x, k));
    peIntra += m.pe;
    addForce(f, 3 * k, m.fO); addForce(f, 3 * k + 1, m.fH1); addForce(f, 3 * k + 2, m.fH2);
  }
  // Charge sites per molecule: H1, H2, M (M = O + gM ((H1 - O) + (H2 - O))).
  const site = [], sf = [];
  for (let k = 0; k < count; k += 1) {
    site.push(new Float64Array(9)); sf.push(new Float64Array(9));
    const b = 9 * k;
    for (let c = 0; c < 3; c += 1) {
      const o = x[b + c], h1 = x[b + 3 + c], h2 = x[b + 6 + c];
      site[k][c] = h1; site[k][3 + c] = h2;
      site[k][6 + c] = o + GAMMA_M * ((h1 - o) + (h2 - o));
    }
  }
  let peInter = 0;
  for (let a = 0; a < count; a += 1) for (let b = a + 1; b < count; b += 1) {
    for (let i = 0; i < 3; i += 1) {
      for (let j = 0; j < 3; j += 1) {
        const dx = site[a][3 * i] - site[b][3 * j], dy = site[a][3 * i + 1] - site[b][3 * j + 1];
        const dz = site[a][3 * i + 2] - site[b][3 * j + 2];
        const r2 = dx * dx + dy * dy + dz * dz, r = Math.sqrt(r2);
        const e = COULOMB * SITE_CHARGE[i] * SITE_CHARGE[j] / r;
        peInter += e;
        const s = e / r2;                            // force on i: k qi qj d / r^3
        sf[a][3 * i] += s * dx; sf[a][3 * i + 1] += s * dy; sf[a][3 * i + 2] += s * dz;
        sf[b][3 * j] -= s * dx; sf[b][3 * j + 1] -= s * dy; sf[b][3 * j + 2] -= s * dz;
      }
    }
  }
  // The massless M site's force goes to O, H1 and H2 with the weights that place it.
  for (let k = 0; k < count; k += 1) {
    const b = 9 * k;
    for (let c = 0; c < 3; c += 1) {
      const fm = sf[k][6 + c];
      f[b + c] += (1 - 2 * GAMMA_M) * fm;
      f[b + 3 + c] += sf[k][c] + GAMMA_M * fm;
      f[b + 6 + c] += sf[k][3 + c] + GAMMA_M * fm;
    }
  }
  for (let a = 0; a < count; a += 1) for (let b = a + 1; b < count; b += 1) {
    const dx = x[9 * a] - x[9 * b], dy = x[9 * a + 1] - x[9 * b + 1], dz = x[9 * a + 2] - x[9 * b + 2];
    const r2 = dx * dx + dy * dy + dz * dz, ir6 = 1 / (r2 * r2 * r2);
    peInter += TIP4P.A * ir6 * ir6 - TIP4P.C * ir6;
    const s = (12 * TIP4P.A * ir6 * ir6 - 6 * TIP4P.C * ir6) / r2;
    f[9 * a] += s * dx; f[9 * a + 1] += s * dy; f[9 * a + 2] += s * dz;
    f[9 * b] -= s * dx; f[9 * b + 1] -= s * dy; f[9 * b + 2] -= s * dz;
  }
  return { f, pe: peIntra + peInter, peIntra, peInter };
}

const angleAt = (a, o, b) => Math.acos(Math.max(-1, Math.min(1, dot(unit(sub(a, o)), unit(sub(b, o))))));

// Internal coordinates of the dimer: the donor's bonded and free O-H, both angles, the acceptor's
// bonds, the O...O distance, the O-H...O angle at the donated H and the acceptor's flap (its
// bisector against the O...O axis).
function dimerGeometry(x) {
  const A = monomerOf(x, 0), B = monomerOf(x, 1);
  const bisector = unit(add(unit(sub(B.H1, B.O)), unit(sub(B.H2, B.O))));
  return {
    r_oo: norm(sub(B.O, A.O)),
    r_h_o: norm(sub(B.O, A.H1)),
    donor_bonded_oh: norm(sub(A.H1, A.O)),
    donor_free_oh: norm(sub(A.H2, A.O)),
    donor_angle: angleAt(A.H1, A.O, A.H2),
    acceptor_oh1: norm(sub(B.H1, B.O)),
    acceptor_oh2: norm(sub(B.H2, B.O)),
    acceptor_angle: angleAt(B.H1, B.O, B.H2),
    hbond_angle: angleAt(A.O, A.H1, B.O),
    acceptor_flap: Math.acos(Math.max(-1, Math.min(1, dot(bisector, unit(sub(B.O, A.O))))))
  };
}

// Start: the donor in the xy plane with H1 along +x towards the acceptor's O at 2.9 A, the
// acceptor's hydrogens symmetric about that plane, its bisector tilted 50 deg away from the
// donor's free H (the trans, Cs arrangement). The minimiser decides the rest.
function dimerStart() {
  const x = new Array(DIMER_COORDS).fill(0);
  const put = (i, p) => { x[3 * i] = p.x; x[3 * i + 1] = p.y; x[3 * i + 2] = p.z; };
  put(0, v(0, 0, 0));
  put(1, v(R0, 0, 0));
  put(2, v(R0 * Math.cos(THETA0), R0 * Math.sin(THETA0), 0));
  const oB = v(2.9, 0, 0), tilt = 50 * DEG;
  const bis = v(Math.cos(tilt), -Math.sin(tilt), 0), up = v(0, 0, 1);
  put(3, oB);
  put(4, add(oB, scale(add(scale(bis, Math.cos(THETA0 / 2)), scale(up, Math.sin(THETA0 / 2))), R0)));
  put(5, add(oB, scale(sub(scale(bis, Math.cos(THETA0 / 2)), scale(up, Math.sin(THETA0 / 2))), R0)));
  return x;
}

// Central-difference Hessian (d2V/dx dx) of any flat force function.
function numericalHessian(forceOf, x0, h = 1e-4) {
  const n = x0.length;
  const H = x0.map(() => new Array(n).fill(0));
  for (let j = 0; j < n; j += 1) {
    const xp = x0.slice(), xm = x0.slice();
    xp[j] += h; xm[j] -= h;
    const fp = forceOf(xp), fm = forceOf(xm);
    for (let i = 0; i < n; i += 1) H[i][j] = -(fp[i] - fm[i]) / (2 * h);
  }
  return H.map((row, i) => row.map((_, j) => 0.5 * (H[i][j] + H[j][i])));
}

const maxAbs = (a) => a.reduce((m, e) => Math.max(m, Math.abs(e)), 0);

// FIRE descent (Bitzek et al., Phys. Rev. Lett. 97, 170201, 2006) with unit masses, in place, until
// no force component exceeds `tolerance`.
function descend(x, tolerance) {
  const vel = new Array(x.length).fill(0);
  let f = clusterForces(x).f, dt = 0.05, alpha = 0.1, uphill = 0, steps = 0;
  for (; steps < 40000 && maxAbs(f) > tolerance; steps += 1) {
    let power = 0, vv = 0, ff = 0;
    for (let i = 0; i < x.length; i += 1) { power += f[i] * vel[i]; vv += vel[i] * vel[i]; ff += f[i] * f[i]; }
    if (power > 0) {
      const mix = alpha * Math.sqrt(vv / ff);
      for (let i = 0; i < x.length; i += 1) vel[i] = (1 - alpha) * vel[i] + mix * f[i];
      uphill += 1;
      if (uphill > 5) { dt = Math.min(1.1 * dt, 0.5); alpha *= 0.99; }
    } else {
      vel.fill(0); dt *= 0.5; alpha = 0.1; uphill = 0;
    }
    for (let i = 0; i < x.length; i += 1) { vel[i] += dt * f[i]; x[i] += dt * vel[i]; }
    f = clusterForces(x).f;
  }
  return { f, steps };
}

// Minimum-energy cluster: the descent, then Newton steps on the numerical Hessian, skipping its six
// rigid-body directions.
function minimizeCluster(x) {
  let { f, steps } = descend(x, 1e-8);
  for (let it = 0; it < 4; it += 1) {
    const eig = jacobiEigen(numericalHessian((y) => clusterForces(y).f, x));
    const step = new Array(x.length).fill(0);
    eig.values.forEach((lambda, k) => {
      if (lambda < 1e-6) return;                   // rigid-body directions (eigenvalue ~ 0)
      let proj = 0;
      for (let i = 0; i < x.length; i += 1) proj += eig.vectors[i][k] * f[i];
      for (let i = 0; i < x.length; i += 1) step[i] += proj / lambda * eig.vectors[i][k];
    });
    for (let i = 0; i < x.length; i += 1) x[i] += step[i];
    f = clusterForces(x).f;
  }
  return { x, fireSteps: steps, residualForce: maxAbs(f) };
}

// The largest relative gap between the analytic forces and a central difference of the energy,
// at the minimum displaced by a fixed, asymmetric pattern (so every term is off its rest value).
function clusterForceCheck(x0) {
  const x = x0.map((e, i) => e + 0.03 * Math.sin(1.7 * i + 0.4));
  const f = clusterForces(x).f, h = 1e-5;
  let worst = 0;
  for (let i = 0; i < x.length; i += 1) {
    const xp = x.slice(), xm = x.slice();
    xp[i] += h; xm[i] -= h;
    const numeric = -(clusterForces(xp).pe - clusterForces(xm).pe) / (2 * h);
    worst = Math.max(worst, Math.abs(numeric - f[i]));
  }
  return worst / maxAbs(f);
}

// A nonlinear cluster has six rigid motions. Keep signed wavenumbers to expose unstable modes.
function clusterModes(x0, mass) {
  const m = clusterMasses(x0, mass);
  const H = numericalHessian((y) => clusterForces(y).f, x0);
  const eig = jacobiEigen(H.map((row, i) => row.map((e, j) => e / Math.sqrt(m[i] * m[j]))));
  const order = eig.values.map((_, k) => k).sort((p, q) => eig.values[q] - eig.values[p]);
  const toCm1 = (lambda) => Math.sign(lambda) * Math.sqrt(Math.abs(lambda)) / (2 * Math.PI * C_CM_PER_FS);
  const vibrations = order.slice(0, -6).map((k) => ({
    omega: Math.sqrt(eig.values[k]), cm1: toCm1(eig.values[k]), vector: eig.vectors.map((row) => row[k])
  }));
  const rigid = order.slice(-6).map((k) => Math.abs(toCm1(eig.values[k])));
  return { vibrations, rigidMaxCm1: Math.max(...rigid), m };
}

// Normal modes of the dimer for one isotopologue: the 12 vibrations (and the largest |frequency|
// among the six rigid-body modes, which a converged minimum leaves near zero). Each intramolecular
// mode is named by the internal coordinate it moves most; the six soft ones are intermolecular.
const INTRA_NAMES = ["donor_bonded_oh", "donor_free_oh", "acceptor_symmetric", "acceptor_antisymmetric"];
function dimerModes(x0, mass) {
  const { vibrations, rigidMaxCm1, m } = clusterModes(x0, mass);
  const modes = vibrations.map((mode) => {
    const disp = mode.vector.map((e, i) => e / Math.sqrt(m[i]));
    const eps = 1e-4;
    const gp = dimerGeometry(x0.map((e, i) => e + eps * disp[i]));
    const gm = dimerGeometry(x0.map((e, i) => e - eps * disp[i]));
    const rate = (key) => (gp[key] - gm[key]) / (2 * eps);
    return {
      ...mode,
      moves: {
        donor_bonded_oh: Math.abs(rate("donor_bonded_oh")),
        donor_free_oh: Math.abs(rate("donor_free_oh")),
        acceptor_symmetric: Math.abs(rate("acceptor_oh1") + rate("acceptor_oh2")) / Math.SQRT2,
        acceptor_antisymmetric: Math.abs(rate("acceptor_oh1") - rate("acceptor_oh2")) / Math.SQRT2,
        donor_bend: Math.abs(rate("donor_angle")) * R0,
        acceptor_bend: Math.abs(rate("acceptor_angle")) * R0
      }
    };
  });
  const stretches = modes.slice(0, 4), bends = modes.slice(4, 6), inter = modes.slice(6);
  // Greedy assignment: the strongest (mode, coordinate) pair first.
  const pairs = [];
  for (const mode of stretches) for (const name of INTRA_NAMES) pairs.push([mode.moves[name], mode, name]);
  pairs.sort((p, q) => q[0] - p[0]);
  const named = {};
  for (const [, mode, name] of pairs) {
    if (mode.name || named[name]) continue;
    mode.name = name; named[name] = mode;
  }
  const donorShare = (mode) => mode.moves.donor_bend / (mode.moves.donor_bend + mode.moves.acceptor_bend);
  const [db, ab] = donorShare(bends[0]) >= donorShare(bends[1]) ? [bends[0], bends[1]] : [bends[1], bends[0]];
  db.name = "donor_bend"; ab.name = "acceptor_bend";
  named.donor_bend = db; named.acceptor_bend = ab;
  return { named, intermolecular: inter, rigidMaxCm1, m };
}

// Remove the centre-of-mass velocity and rigid rotation of any flat set of atoms.
function removeRigidMotionFlat(x, xv, m3) {
  const n = x.length / 3;
  let total = 0, com = v(0, 0, 0), p = v(0, 0, 0);
  for (let a = 0; a < n; a += 1) total += m3[3 * a];
  for (let a = 0; a < n; a += 1) {
    com = add(com, scale(atomAt(x, a), m3[3 * a] / total));
    p = add(p, scale(atomAt(xv, a), m3[3 * a]));
  }
  for (let a = 0; a < n; a += 1) {
    for (const [c, key] of [[0, "x"], [1, "y"], [2, "z"]]) xv[3 * a + c] -= p[key] / total;
  }
  let L = v(0, 0, 0);
  const I = [[0, 0, 0], [0, 0, 0], [0, 0, 0]];
  for (let a = 0; a < n; a += 1) {
    const r = sub(atomAt(x, a), com), ma = m3[3 * a];
    L = add(L, scale(cross(r, atomAt(xv, a)), ma));
    const rr = dot(r, r), c = [r.x, r.y, r.z];
    for (let i = 0; i < 3; i += 1) for (let j = 0; j < 3; j += 1) I[i][j] += ma * ((i === j ? rr : 0) - c[i] * c[j]);
  }
  const det3 = (M) => M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) -
                      M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
                      M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
  const det = det3(I), l = [L.x, L.y, L.z];
  const solve = (col) => det3(I.map((row, i) => row.map((e, j) => (j === col ? l[i] : e)))) / det;
  const omega = v(solve(0), solve(1), solve(2));
  for (let a = 0; a < n; a += 1) {
    const w = cross(omega, sub(atomAt(x, a), com));
    xv[3 * a] -= w.x; xv[3 * a + 1] -= w.y; xv[3 * a + 2] -= w.z;
  }
}

// Distances and angles straight from the flat coordinates (atoms: 0-2 donor O, H1, H2; 3-5 acceptor).
function bondLength(x, a, b) {
  const dx = x[3 * b] - x[3 * a], dy = x[3 * b + 1] - x[3 * a + 1], dz = x[3 * b + 2] - x[3 * a + 2];
  return Math.sqrt(dx * dx + dy * dy + dz * dz);
}
function bondAngle(x, a, o, b) {
  const ax = x[3 * a] - x[3 * o], ay = x[3 * a + 1] - x[3 * o + 1], az = x[3 * a + 2] - x[3 * o + 2];
  const bx = x[3 * b] - x[3 * o], by = x[3 * b + 1] - x[3 * o + 1], bz = x[3 * b + 2] - x[3 * o + 2];
  const c = (ax * bx + ay * by + az * bz) / Math.sqrt((ax * ax + ay * ay + az * az) * (bx * bx + by * by + bz * bz));
  return Math.acos(Math.max(-1, Math.min(1, c)));
}

// The internal coordinate whose spectrum gives each intramolecular fundamental.
const DIMER_COORDINATE = {
  donor_bonded_oh: (x) => bondLength(x, 0, 1),
  donor_free_oh: (x) => bondLength(x, 0, 2),
  acceptor_symmetric: (x) => 0.5 * (bondLength(x, 3, 4) + bondLength(x, 3, 5)),
  acceptor_antisymmetric: (x) => 0.5 * (bondLength(x, 3, 4) - bondLength(x, 3, 5)),
  donor_bend: (x) => bondAngle(x, 1, 0, 2),
  acceptor_bend: (x) => bondAngle(x, 4, 3, 5)
};

function clusterStep(x, xv, m, force) {
  for (let i = 0; i < x.length; i += 1) x[i] += DT * xv[i] + 0.5 * DT * DT * force.f[i] / m[i];
  const next = clusterForces(x);
  let ke = 0;
  for (let i = 0; i < x.length; i += 1) {
    xv[i] += 0.5 * DT * (force.f[i] + next.f[i]) / m[i];
    ke += 0.5 * m[i] * xv[i] * xv[i];
  }
  next.etot = next.pe + ke;
  return next;
}

// Quasi-classical intramolecular fundamentals of the dimer, as for the monomer: one quantum of
// action in the excited intramolecular mode and the zero-point half quantum in the five others.
// The six intermolecular modes start at rest: a classical zero-point energy there (about half
// the well depth) would leak into the dissociation coordinate, the known failure of classical
// zero-point energy in weakly bound complexes. Velocity Verlet on the flat dimer, same step.
function dimerFundamentals(rng, x0, mass, modes) {
  const m = modes.m;
  const intra = Object.keys(DIMER_COORDINATE).map((name) => modes.named[name]);
  const fundamentals = {}, harmonic = {};
  let worstDrift = 0, rooMin = Infinity, rooMax = -Infinity, hbondMin = Infinity;
  for (const target of intra) {
    harmonic[target.name] = target.cm1;
    const coordinate = DIMER_COORDINATE[target.name];
    const power = new Float64Array(SPECTRUM_STEPS / 2 + 1);
    for (let rep = 0; rep < QC_REPLICAS; rep += 1) {
      const x = x0.slice(), xv = new Array(DIMER_COORDS).fill(0);
      let evib = 0;
      for (const mode of intra) {
        const energy = HBAR * mode.omega * (mode === target ? 1.0 : 0.5);
        const phase = 2 * Math.PI * rng.uniform();
        const amp = Math.sqrt(2 * energy) / mode.omega;
        for (let i = 0; i < DIMER_COORDS; i += 1) {
          const e = mode.vector[i] / Math.sqrt(m[i]);
          x[i] += amp * Math.cos(phase) * e;
          xv[i] -= amp * mode.omega * Math.sin(phase) * e;
        }
        evib += energy;
      }
      removeRigidMotionFlat(x, xv, m);
      let force = clusterForces(x);
      const series = new Float64Array(SPECTRUM_STEPS);
      let eMin = Infinity, eMax = -Infinity;
      for (let s = 0; s < SPECTRUM_STEPS; s += 1) {
        force = clusterStep(x, xv, m, force);
        series[s] = coordinate(x);
        const roo = bondLength(x, 0, 3);
        rooMin = Math.min(rooMin, roo); rooMax = Math.max(rooMax, roo);
        hbondMin = Math.min(hbondMin, bondAngle(x, 0, 1, 3));
        eMin = Math.min(eMin, force.etot); eMax = Math.max(eMax, force.etot);
      }
      worstDrift = Math.max(worstDrift, (eMax - eMin) / evib);
      accumulatePower(series, power);
    }
    const binCm1 = 1 / (SPECTRUM_STEPS * DT * C_CM_PER_FS);
    fundamentals[target.name] = peakCm1(power, [0.9 * target.cm1, 1.05 * target.cm1], binCm1);
  }
  return { harmonic_cm1: harmonic, fundamentals_cm1: fundamentals, worst_energy_drift_fraction: worstDrift,
           r_oo_range_A: [rooMin, rooMax], hbond_angle_min_deg: hbondMin / DEG };
}

// The dimer stage: the minimum, its binding energy, harmonic modes and zero-point-corrected
// dissociation energy for (H2O)2 and (D2O)2, and the quasi-classical fundamentals of (H2O)2.
function waterDimer(rng) {
  const min = minimizeCluster(dimerStart());
  const x0 = min.x;
  const energy = clusterForces(x0);
  const geo = dimerGeometry(x0);
  const out = {
    model: "anharmonic valence surface per molecule + TIP4P intermolecular charges and O-O Lennard-Jones",
    intermolecular: { q_h_e: TIP4P.qH, q_m_e: TIP4P.qM, r_om_A: TIP4P.rOM, m_site_weight: GAMMA_M,
                      lj_a_kcal_A12_per_mol: TIP4P.A / KCAL, lj_c_kcal_A6_per_mol: TIP4P.C / KCAL,
                      source: "Jorgensen et al., J. Chem. Phys. 79, 926 (1983); fitted to liquid water at 298 K" },
    minimizer: { fire_steps: min.fireSteps, newton_steps: 4, residual_force_kj_mol_A: min.residualForce * KJ_PER_MOL },
    minimum: {
      r_oo_A: geo.r_oo, r_h_o_A: geo.r_h_o, hbond_angle_deg: geo.hbond_angle / DEG,
      acceptor_flap_deg: geo.acceptor_flap / DEG,
      donor_bonded_oh_A: geo.donor_bonded_oh, donor_free_oh_A: geo.donor_free_oh,
      acceptor_oh_A: 0.5 * (geo.acceptor_oh1 + geo.acceptor_oh2),
      donor_angle_deg: geo.donor_angle / DEG, acceptor_angle_deg: geo.acceptor_angle / DEG
    },
    // The monomer minimum is the valence surface's zero, so De is minus the dimer's energy.
    binding: {
      De_kj_mol: -energy.pe * KJ_PER_MOL, De_cm1: -energy.pe / CM1,
      interaction_kj_mol: energy.peInter * KJ_PER_MOL, deformation_kj_mol: energy.peIntra * KJ_PER_MOL
    },
    force_check_max_relative_error: clusterForceCheck(x0),
    isotopologues: {}
  };
  let h2oModes = null;
  for (const [name, mass] of [["H2O", H2O], ["D2O", D2O]]) {
    const modes = dimerModes(x0, mass);
    if (name === "H2O") h2oModes = modes;
    const monomerZpe = normalModes(mass).modes.reduce((s, mode) => s + 0.5 * mode.omega, 0) / (2 * Math.PI * C_CM_PER_FS);
    const intramolecular = {};
    for (const key of Object.keys(DIMER_COORDINATE)) intramolecular[key] = modes.named[key].cm1;
    const intermolecular = modes.intermolecular.map((mode) => mode.cm1).sort((p, q) => p - q);
    const zpe = 0.5 * (Object.values(intramolecular).reduce((s, e) => s + e, 0) +
                       intermolecular.reduce((s, e) => s + e, 0));
    out.isotopologues[name] = {
      harmonic_intramolecular_cm1: intramolecular,
      harmonic_intermolecular_cm1: intermolecular,
      rigid_body_max_abs_cm1: modes.rigidMaxCm1,
      zero_point_dimer_cm1: zpe, zero_point_monomer_cm1: monomerZpe,
      zero_point_change_cm1: zpe - 2 * monomerZpe,
      D0_harmonic_cm1: out.binding.De_cm1 - (zpe - 2 * monomerZpe)
    };
  }
  const fundamentals = dimerFundamentals(rng, x0, H2O, h2oModes);
  return { structure: out, fundamentals };
}

// Reference only. Seed a ring with two free H above and one below the oxygen plane.
// No restraints survive initialisation. Every pair interacts, just as in the dimer.
function trimerStart() {
  const oxygen = [v(0, 0, 0), v(2.9, 0, 0), v(1.45, 1.45 * Math.sqrt(3), 0)];
  return oxygen.flatMap((O, k) => {
    const along = unit(sub(oxygen[(k + 1) % 3], O));
    const outward = v(along.y, -along.x, 0);
    const side = add(scale(outward, 0.6), v(0, 0, k === 1 ? -0.8 : 0.8));
    const free = add(scale(along, Math.cos(THETA0)), scale(side, Math.sin(THETA0)));
    return flatten({ O, H1: add(O, scale(along, R0)), H2: add(O, scale(free, R0)) });
  });
}

// Observe every directed link of a ring (three in the trimer, five in the pentamer). The donated
// and free bond labels refer to the seed.
function ringLinks(x) {
  const atoms = x.length / 3;
  return Array.from({ length: atoms / 3 }, (_, k) => 3 * k).map((o) => {
    const next = (o + 3) % atoms;
    return {
      r_oo_A: bondLength(x, o, next), r_h_o_A: bondLength(x, o + 1, next),
      hbond_angle_deg: bondAngle(x, o, o + 1, next) / DEG,
      donated_oh_A: bondLength(x, o, o + 1), free_oh_A: bondLength(x, o, o + 2)
    };
  });
}

// Perturb every nucleus and follow the unconstrained ring at fixed energy for 1 ps.
// Scale the energy range by the excitation above the minimum, independent of the well depth.
function ringTrajectory(x0, m, minimumEnergy) {
  const x = x0.map((e, i) => e + 0.02 * Math.sin(i + 1));
  const xv = new Array(x.length).fill(0);
  let force = clusterForces(x);
  const initial = force.pe;
  let low = initial, high = initial, maxOO = 0, maxHO = 0, minAngle = 180;
  const steps = 5000;
  for (let i = 0; i < steps; i += 1) {
    force = clusterStep(x, xv, m, force);
    low = Math.min(low, force.etot); high = Math.max(high, force.etot);
    for (const link of ringLinks(x)) {
      maxOO = Math.max(maxOO, link.r_oo_A);
      maxHO = Math.max(maxHO, link.r_h_o_A);
      minAngle = Math.min(minAngle, link.hbond_angle_deg);
    }
  }
  return { steps, dt_fs: DT, max_r_oo_A: maxOO, max_r_h_o_A: maxHO, min_hbond_angle_deg: minAngle,
           energy_drift_fraction: (high - low) / (initial - minimumEnergy) };
}

function waterTrimer(dimer) {
  const min = minimizeCluster(trimerStart());
  const energy = clusterForces(min.x);
  const links = ringLinks(min.x);
  // Cross-check the all-pairs loop with the three isolated pairs at the same geometry.
  const molecules = [0, 1, 2].map((k) => min.x.slice(9 * k, 9 * (k + 1)));
  const pairEnergies = molecules.map((x, i) =>
    clusterForces(x.concat(molecules[(i + 1) % 3])).peInter * KJ_PER_MOL);
  const out = {
    model: dimer.model, links, pair_interactions_kj_mol: pairEnergies,
    mean_r_oo_A: links.reduce((sum, link) => sum + link.r_oo_A, 0) / links.length,
    De_kj_mol: -energy.pe * KJ_PER_MOL,
    deformation_kj_mol: energy.peIntra * KJ_PER_MOL,
    interaction_kj_mol: energy.peInter * KJ_PER_MOL,
    residual_force_kj_mol_A: min.residualForce * KJ_PER_MOL,
    force_check_max_relative_error: clusterForceCheck(min.x),
    isotopologues: {}
  };
  for (const [name, mass] of [["H2O", H2O], ["D2O", D2O]]) {
    const { vibrations, rigidMaxCm1, m } = clusterModes(min.x, mass);
    const frequencies = vibrations.map((mode) => mode.cm1).reverse();
    const zpe = frequencies.reduce((sum, w) => sum + 0.5 * w, 0);
    const mono = dimer.isotopologues[name].zero_point_monomer_cm1;
    const dissociation = -energy.pe / CM1 - (zpe - 3 * mono);
    out.isotopologues[name] = {
      harmonic_cm1: frequencies, rigid_body_max_abs_cm1: rigidMaxCm1,
      zero_point_trimer_cm1: zpe, D0_to_monomers_harmonic_cm1: dissociation,
      D0_to_dimer_harmonic_cm1: dissociation - dimer.isotopologues[name].D0_harmonic_cm1,
      trajectory: ringTrajectory(min.x, m, energy.pe)
    };
  }
  return out;
}

// Reference only. Seed a planar regular ring of the given edge whose free H point to the sides
// named by `pattern` (u: above the oxygen plane, d: below), one letter per molecule. No restraints
// survive initialisation, and the diagonal pairs interact like the adjacent ones.
function ringSeed(oxygen, pattern) {
  return oxygen.flatMap((O, k) => {
    const along = unit(sub(oxygen[(k + 1) % oxygen.length], O));
    const outward = v(along.y, -along.x, 0);
    const side = add(scale(outward, 0.6), v(0, 0, pattern[k] === "d" ? -0.8 : 0.8));
    const free = add(scale(along, Math.cos(THETA0)), scale(side, Math.sin(THETA0)));
    return flatten({ O, H1: add(O, scale(along, R0)), H2: add(O, scale(free, R0)) });
  });
}

// The square of the tetramer, and the regular pentagon of the pentamer.
function squareOxygens(edge) {
  return [v(0, 0, 0), v(edge, 0, 0), v(edge, edge, 0), v(0, edge, 0)];
}
function pentagonOxygens(edge) {
  const radius = edge / (2 * Math.sin(Math.PI / 5));
  return [0, 1, 2, 3, 4].map((k) => v(radius * Math.cos(2 * Math.PI * k / 5), radius * Math.sin(2 * Math.PI * k / 5), 0));
}

// Which side of the oxygens' mean plane each free H lies on ("u" or "d", in ring order), and how
// far the oxygens lie from that plane. The normal is the ring's vector area: for four oxygens the
// cross product of the diagonals, for any other ring the sum over its triangles.
function ringFreeSides(x) {
  const n = x.length / 9;
  const oxygens = Array.from({ length: n }, (_, k) => atomAt(x, 3 * k));
  const centre = scale(oxygens.reduce((sum, O) => add(sum, O), v(0, 0, 0)), 1 / n);
  let area = cross(sub(oxygens[2], oxygens[0]), sub(oxygens[3], oxygens[1]));
  if (n !== 4) {
    area = v(0, 0, 0);
    for (let k = 1; k + 1 < n; k += 1)
      area = add(area, cross(sub(oxygens[k], oxygens[0]), sub(oxygens[k + 1], oxygens[0])));
  }
  const normal = unit(area);
  const height = (p) => { const d = sub(p, centre); return d.x * normal.x + d.y * normal.y + d.z * normal.z; };
  return {
    pattern: Array.from({ length: n }, (_, k) => (height(atomAt(x, 3 * k + 2)) > 0 ? "u" : "d")).join(""),
    oxygen_max_out_of_plane_A: Math.max(...oxygens.map((O) => Math.abs(height(O))))
  };
}

// A hydrogen-bonded ring of four or more molecules: its minimum, every pair's share of the
// interaction, the zero-point-corrected dissociation of both isotopologues and a free trajectory.
// It draws no random numbers. `ring.channels(name, D0)` gives the energies of the fragmentation
// channels beyond separate monomers, from the smaller clusters' own dissociation.
function waterRing(dimer, seed, ring) {
  const min = minimizeCluster(seed);
  const energy = clusterForces(min.x);
  const links = ringLinks(min.x);
  const n = links.length;
  const molecules = links.map((_, k) => min.x.slice(9 * k, 9 * (k + 1)));
  const pair = (i, j) => clusterForces(molecules[i].concat(molecules[j])).peInter * KJ_PER_MOL;
  const sides = ringFreeSides(min.x);
  const diagonals = [];
  for (let i = 0; i < n; i += 1)
    for (let j = i + 2; j < n; j += 1) if (i !== 0 || j !== n - 1) diagonals.push([i, j]);
  const out = {
    model: dimer.model, links,
    pair_interactions_kj_mol: links.map((_, i) => pair(i, (i + 1) % n)),
    diagonal_pair_interactions_kj_mol: diagonals.map(([i, j]) => pair(i, j)),
    diagonal_r_oo_A: diagonals.map(([i, j]) => bondLength(min.x, 3 * i, 3 * j)),
    free_h_pattern: sides.pattern, oxygen_max_out_of_plane_A: sides.oxygen_max_out_of_plane_A,
    mean_r_oo_A: links.reduce((sum, link) => sum + link.r_oo_A, 0) / links.length,
    De_kj_mol: -energy.pe * KJ_PER_MOL,
    deformation_kj_mol: energy.peIntra * KJ_PER_MOL,
    interaction_kj_mol: energy.peInter * KJ_PER_MOL,
    residual_force_kj_mol_A: min.residualForce * KJ_PER_MOL,
    force_check_max_relative_error: clusterForceCheck(min.x),
    isotopologues: {}
  };
  for (const [name, mass] of [["H2O", H2O], ["D2O", D2O]]) {
    const { vibrations, rigidMaxCm1, m } = clusterModes(min.x, mass);
    const frequencies = vibrations.map((mode) => mode.cm1).reverse();
    const zpe = frequencies.reduce((sum, w) => sum + 0.5 * w, 0);
    const mono = dimer.isotopologues[name].zero_point_monomer_cm1;
    const dissociation = -energy.pe / CM1 - (zpe - n * mono);
    out.isotopologues[name] = Object.assign({
      harmonic_cm1: frequencies, rigid_body_max_abs_cm1: rigidMaxCm1,
      ["zero_point_" + ring.name + "_cm1"]: zpe, D0_to_monomers_harmonic_cm1: dissociation
    }, ring.channels(name, dissociation), { trajectory: ringTrajectory(min.x, m, energy.pe) });
  }
  return out;
}

// The cyclic tetramer, appended after every earlier stage. Its free H alternate (up, down, up,
// down: the S4 pattern of the measured and ab initio minimum). Its dissociation is graded against
// four monomers, a trimer plus a monomer, and two dimers.
function waterTetramer(dimer, trimer) {
  return waterRing(dimer, ringSeed(squareOxygens(2.8), "udud"), {
    name: "tetramer",
    channels: (name, D0) => ({
      D0_to_trimer_harmonic_cm1: D0 - trimer.isotopologues[name].D0_to_monomers_harmonic_cm1,
      D0_to_two_dimers_harmonic_cm1: D0 - 2 * dimer.isotopologues[name].D0_harmonic_cm1
    })
  });
}

// The cyclic pentamer, appended after the tetramer. Five free H cannot alternate around a ring, so
// one neighbouring pair must share a side. `free_h_arrangements` relaxes one ring of each of the
// four arrangements that differ by more than a rotation, a reflection or a flip, so the reported
// one is the lowest of them and not only the one that was seeded.
function waterPentamer(dimer, trimer, tetramer) {
  const seed = (pattern) => ringSeed(pentagonOxygens(2.75), pattern);
  const out = waterRing(dimer, seed("ududu"), {
    name: "pentamer",
    channels: (name, D0) => ({
      D0_to_tetramer_harmonic_cm1: D0 - tetramer.isotopologues[name].D0_to_monomers_harmonic_cm1,
      D0_to_trimer_and_dimer_harmonic_cm1: D0 - trimer.isotopologues[name].D0_to_monomers_harmonic_cm1 -
        dimer.isotopologues[name].D0_harmonic_cm1
    })
  });
  out.free_h_arrangements = ["ududu", "uuudd", "uuuud", "uuuuu"].map((pattern) => {
    const min = minimizeCluster(seed(pattern));
    return { seeded: pattern, relaxed: ringFreeSides(min.x).pattern, De_kj_mol: -clusterForces(min.x).pe * KJ_PER_MOL,
             residual_force_kj_mol_A: min.residualForce * KJ_PER_MOL };
  });
  return out;
}

// ---- the water hexamer: four shapes, every allowed arrangement of their hydrogen bonds ----
// A frame is a set of oxygen positions and the pairs of neighbours that share a hydrogen bond.
const HEXAMER_EDGE = 2.8;
function hexamerFrames() {
  const a = HEXAMER_EDGE, ring = (n, radius, z) => Array.from({ length: n }, (_, k) =>
    v(radius * Math.cos(2 * Math.PI * k / n), radius * Math.sin(2 * Math.PI * k / n), z));
  const c = a * Math.cos(60 * DEG), s = a * Math.sin(60 * DEG);
  // Cage: a puckered four-ring (0-3) whose opposite corners are bridged from above (4) and below (5).
  const q = 1.9, h = 0.35, top = h + Math.sqrt(a * a - q * q);
  return {
    prism: { oxygen: ring(3, a / Math.sqrt(3), 0).concat(ring(3, a / Math.sqrt(3), a)),
             bonds: [[0, 1], [1, 2], [2, 0], [3, 4], [4, 5], [5, 3], [0, 3], [1, 4], [2, 5]] },
    cage: { oxygen: [v(q, 0, h), v(0, q, -h), v(-q, 0, h), v(0, -q, -h), v(0, 0, top), v(0, 0, -top)],
            bonds: [[0, 1], [1, 2], [2, 3], [3, 0], [0, 4], [4, 2], [1, 5], [5, 3]] },
    // Book: two four-rings that share an edge (0-1), opened to 120 degrees.
    book: { oxygen: [v(0, 0, 0), v(0, a, 0), v(c, a, s), v(c, 0, s), v(c, a, -s), v(c, 0, -s)],
            bonds: [[0, 1], [1, 2], [2, 3], [3, 0], [1, 4], [4, 5], [5, 0]] },
    ring: { oxygen: ring(6, a, 0), bonds: [[0, 1], [1, 2], [2, 3], [3, 4], [4, 5], [5, 0]] }
  };
}

// Every way to direct a frame's hydrogen bonds so that each molecule donates one or two hydrogens
// and accepts at least one bond, with a free hydrogen on either side of a molecule that has two
// neighbours (one with three has only one open side). Arrangements that differ by a symmetry of the
// frame have the same energy before relaxation, so each is kept once.
function hydrogenArrangements(frame) {
  const { oxygen, bonds } = frame, seeds = [], energies = [];
  for (let mask = 0; mask < (1 << bonds.length); mask += 1) {
    const donates = oxygen.map(() => []), accepts = oxygen.map(() => []);
    bonds.forEach(([i, j], k) => {
      const [from, to] = (mask >> k) & 1 ? [j, i] : [i, j];
      donates[from].push(to); accepts[to].push(from);
    });
    if (donates.some((d, i) => d.length < 1 || d.length > 2 || accepts[i].length < 1)) continue;
    const twoSided = oxygen.map((_, i) => i).filter((i) => donates[i].length === 1 && accepts[i].length === 1);
    for (let sides = 0; sides < (1 << twoSided.length); sides += 1) {
      const x = oxygen.flatMap((O, i) => {
        const to = (j) => unit(sub(oxygen[j], O)), along = to(donates[i][0]);
        let second = donates[i].length === 2 ? to(donates[i][1]) : null;
        if (!second) {
          const away = scale(accepts[i].reduce((sum, j) => add(sum, to(j)), along), -1);
          let side = sub(away, scale(along, dot(away, along)));
          if (accepts[i].length === 1) {
            const normal = unit(cross(along, to(accepts[i][0])));
            const sign = (sides >> twoSided.indexOf(i)) & 1 ? -0.8 : 0.8;
            side = add(scale(unit(side), 0.6), scale(normal, sign));
          }
          second = add(scale(along, Math.cos(THETA0)), scale(unit(side), Math.sin(THETA0)));
        }
        return flatten({ O, H1: add(O, scale(along, R0)), H2: add(O, scale(second, R0)) });
      });
      const energy = clusterForces(x).pe;
      if (energies.some((e) => Math.abs(e - energy) < 1e-9 * Math.abs(energy))) continue;
      energies.push(energy); seeds.push(x);
    }
  }
  return seeds;
}

// The hydrogen bonds a structure has: each hydrogen with another molecule's oxygen within 2.4 A and
// more than 120 degrees at the hydrogen.
function hydrogenBonds(x) {
  const n = x.length / 9, bonds = [];
  for (let i = 0; i < n; i += 1) for (let h = 1; h <= 2; h += 1) for (let j = 0; j < n; j += 1) {
    if (j === i) continue;
    const r = bondLength(x, 3 * i + h, 3 * j), angle = bondAngle(x, 3 * i, 3 * i + h, 3 * j) / DEG;
    if (r < 2.4 && angle > 120)
      bonds.push({ donor: i, hydrogen: 3 * i + h, acceptor: j, r_oo_A: bondLength(x, 3 * i, 3 * j), r_h_o_A: r, hbond_angle_deg: angle });
  }
  return bonds;
}

// Which frame a relaxed structure belongs to: its number of hydrogen bonds and the numbers of rings
// of three and four molecules they close.
const HEXAMER_SIGNATURE = { "9/2/3": "prism", "8/0/5": "cage", "7/0/2": "book", "6/0/0": "ring" };
function frameOf(x) {
  const n = x.length / 9, linked = Array.from({ length: n }, () => new Array(n).fill(false));
  for (const { donor, acceptor } of hydrogenBonds(x)) linked[donor][acceptor] = linked[acceptor][donor] = true;
  let bonds = 0, three = 0, four = 0;
  for (let i = 0; i < n; i += 1) for (let j = i + 1; j < n; j += 1) {
    if (linked[i][j]) bonds += 1;
    let common = 0;
    for (let k = 0; k < n; k += 1) if (linked[i][k] && linked[k][j]) common += 1;
    if (linked[i][j]) three += common;             // each triangle is met from its three sides
    four += common * (common - 1) / 2;             // each four-ring from its two diagonals
  }
  const signature = [bonds, three / 3, four / 2].join("/");
  return HEXAMER_SIGNATURE[signature] || signature;
}

// Rotational constants (GHz, largest first): h / (8 pi^2 I) for the principal moments of inertia.
const ROTATION_GHZ_AMU_A2 = 505.379005;
function rotationalConstants(x, mass) {
  const masses = Array.from({ length: x.length / 3 }, (_, i) => mass[NUCLEI[i % 3]]);
  const total = masses.reduce((a, b) => a + b, 0), centre = [0, 1, 2].map((c) =>
    masses.reduce((sum, w, i) => sum + w * x[3 * i + c], 0) / total);
  const inertia = [[0, 0, 0], [0, 0, 0], [0, 0, 0]];
  masses.forEach((w, i) => {
    const d = [0, 1, 2].map((c) => x[3 * i + c] - centre[c]), r2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    for (let p = 0; p < 3; p += 1) for (let q = 0; q < 3; q += 1) inertia[p][q] += w * ((p === q ? r2 : 0) - d[p] * d[q]);
  });
  return jacobiEigen(inertia).values.map((I) => ROTATION_GHZ_AMU_A2 / I).sort((a, b) => b - a);
}

// Follow a hexamer at fixed energy for 1 ps after a small displacement of every nucleus, and watch
// the hydrogen bonds it started with.
function hexamerTrajectory(x0, bonds, minimumEnergy) {
  const x = x0.map((e, i) => e + 0.02 * Math.sin(i + 1)), xv = new Array(x.length).fill(0), m = clusterMasses(x, H2O);
  let force = clusterForces(x);
  const initial = force.pe, steps = 5000;
  let low = initial, high = initial, maxHO = 0, minAngle = 180;
  for (let i = 0; i < steps; i += 1) {
    force = clusterStep(x, xv, m, force);
    low = Math.min(low, force.etot); high = Math.max(high, force.etot);
    for (const { donor, hydrogen, acceptor } of bonds) {
      maxHO = Math.max(maxHO, bondLength(x, hydrogen, 3 * acceptor));
      minAngle = Math.min(minAngle, bondAngle(x, 3 * donor, hydrogen, 3 * acceptor) / DEG);
    }
  }
  return { steps, dt_fs: DT, max_r_h_o_A: maxHO, min_hbond_angle_deg: minAngle,
           energy_drift_fraction: (high - low) / (initial - minimumEnergy) };
}

function hexamerIsomer(start, smaller) {
  const min = minimizeCluster(start), energy = clusterForces(min.x), bonds = hydrogenBonds(min.x);
  const molecules = Array.from({ length: 6 }, (_, k) => min.x.slice(9 * k, 9 * (k + 1))), pairs = [];
  for (let i = 0; i < 6; i += 1) for (let j = i + 1; j < 6; j += 1)
    pairs.push(clusterForces(molecules[i].concat(molecules[j])).peInter * KJ_PER_MOL);
  const out = {
    frame: frameOf(min.x), hydrogen_bonds: bonds,
    mean_r_oo_A: bonds.reduce((sum, b) => sum + b.r_oo_A, 0) / bonds.length,
    De_kj_mol: -energy.pe * KJ_PER_MOL, deformation_kj_mol: energy.peIntra * KJ_PER_MOL,
    interaction_kj_mol: energy.peInter * KJ_PER_MOL, pair_interactions_kj_mol: pairs,
    residual_force_kj_mol_A: min.residualForce * KJ_PER_MOL, force_check_max_relative_error: clusterForceCheck(min.x),
    isotopologues: {}, trajectory: hexamerTrajectory(min.x, bonds, energy.pe), positions_A: min.x
  };
  for (const [name, mass] of [["H2O", H2O], ["D2O", D2O]]) {
    const { vibrations, rigidMaxCm1 } = clusterModes(min.x, mass);
    const frequencies = vibrations.map((mode) => mode.cm1).reverse();
    const zpe = frequencies.reduce((sum, w) => sum + 0.5 * w, 0);
    const D0 = -energy.pe / CM1 - (zpe - 6 * smaller.dimer.isotopologues[name].zero_point_monomer_cm1);
    const free = (cluster) => cluster.isotopologues[name].D0_to_monomers_harmonic_cm1;
    out.isotopologues[name] = {
      harmonic_cm1: frequencies, rigid_body_max_abs_cm1: rigidMaxCm1, zero_point_hexamer_cm1: zpe,
      D0_to_monomers_harmonic_cm1: D0, D0_to_pentamer_harmonic_cm1: D0 - free(smaller.pentamer),
      D0_to_tetramer_and_dimer_harmonic_cm1: D0 - free(smaller.tetramer) - smaller.dimer.isotopologues[name].D0_harmonic_cm1,
      D0_to_two_trimers_harmonic_cm1: D0 - 2 * free(smaller.trimer),
      rotational_constants_ghz: rotationalConstants(min.x, mass)
    };
  }
  return out;
}

// The hexamer, appended after the pentamer: the smallest cluster whose most stable shapes are not
// rings. Every hydrogen arrangement of the four frames is relaxed, and each frame reports the lowest
// structure that ended in it. No random numbers are drawn.
function waterHexamer(dimer, trimer, tetramer, pentamer) {
  const search = {}, lowest = {}, energies = {};
  for (const [name, frame] of Object.entries(hexamerFrames())) {
    const seeds = hydrogenArrangements(frame), relaxed = {};
    for (const x of seeds) {
      descend(x, 1e-6);
      const found = frameOf(x), De = -clusterForces(x).pe * KJ_PER_MOL;
      relaxed[found] = (relaxed[found] || 0) + 1;
      (energies[found] = energies[found] || []).push(De);
      if (!lowest[found] || De > lowest[found].De + 1e-6) lowest[found] = { De, x };
    }
    search[name] = { arrangements: seeds.length, relaxed_into: relaxed };
  }
  for (const found of Object.keys(energies)) energies[found].sort((a, b) => b - a);
  const smaller = { dimer, trimer, tetramer, pentamer }, isomers = {};
  for (const name of Object.keys(search)) if (lowest[name]) isomers[name] = hexamerIsomer(lowest[name].x, smaller);
  return { model: dimer.model, search, relaxed_De_kj_mol: energies, isomers };
}

function initState() {
  const pos = equilibriumPositions();
  // Deliberate kick: stretch the H1 bond +0.20 A and bend H2 by +6 deg so both
  // the stretch and bend modes are excited (a clean, reproducible perturbation;
  // no RNG, so the run is exactly reproducible).
  pos.H1 = scale(unit(pos.H1), R0 + 0.20);
  const bendBy = 6.0 * DEG;
  const half = THETA0 / 2 + bendBy;
  pos.H2 = v(R0 * Math.cos(-half), R0 * Math.sin(-half), 0);
  const vel = { O: v(0, 0, 0), H1: v(0, 0, 0), H2: v(0, 0, 0) };
  const force = computeForces(pos);
  return {
    pos, vel, force, tick: 0, initialized: true,
    e0: force.pe,                 // initial (all-potential) total energy
    maxBond: Math.max(force.bond1, force.bond2),
    minBond: Math.min(force.bond1, force.bond2),
    sumBond: 0, sumAngle: 0, nAcc: 0,
    etotMin: Infinity, etotMax: -Infinity
  };
}

function ensureState(ctx) {
  if (!ctx.state || typeof ctx.state !== "object") {
    throw new Error("hook ctx.state unavailable");
  }
  if (!ctx.state.initialized) {
    Object.assign(ctx.state, initState());
  }
  return ctx.state;
}

globalThis.TRECH_HOOKS = {
  onInit(ctx) {
    ctx.emit("scenario", {
      kind: "h2o_molecule_stability",
      model: "anharmonic valence water: Morse stretches, coupled harmonic bend (classical MD in hook layer)",
      r0_A: R0, theta0_deg: THETA0 / DEG, dt_fs: DT, ticks: TOTAL_TICKS
    });
  },

  onEventStart(ctx) {
    const state = ensureState(ctx);
    if (!ctx.event) return;
    state.tick += 1;
    const obs = verletStep(state);

    state.maxBond = Math.max(state.maxBond, obs.bond1, obs.bond2);
    state.minBond = Math.min(state.minBond, obs.bond1, obs.bond2);
    state.sumBond += 0.5 * (obs.bond1 + obs.bond2);
    state.sumAngle += obs.angle;
    state.nAcc += 1;
    state.etotMin = Math.min(state.etotMin, obs.etot);
    state.etotMax = Math.max(state.etotMax, obs.etot);

    // The integrated nuclei themselves, for the classic 3D viewer / Studio. Every 2 ticks
    // (0.4 fs) resolves the ~9 fs O-H stretch; positions are the Verlet state, unmodified.
    if (state.tick % FRAME_EVERY === 0) {
      const at = (el, p) => ({ el, pos: [p.x, p.y, p.z] });
      const molecule = observer.atoms([{
        atoms: [at("O", state.pos.O), at("H", state.pos.H1), at("H", state.pos.H2)],
        bonds: [[0, 1], [0, 2]]
      }]);
      ctx.emit("material_frame", TRECH_VIEWS["h2o_molecule_stability"]["frame0"](DEG, DT, FRAME_EVERY, R0, THETA0, TOTAL_TICKS, molecule, obs, observer, state));
    }

    if (state.tick % WINDOW === 0) {
      ctx.emit("molecule_snapshot", {
        tick: state.tick, time_fs: state.tick * DT,
        bond1_A: obs.bond1, bond2_A: obs.bond2, angle_deg: obs.angle / DEG,
        pe: obs.pe, ke: obs.ke, etot: obs.etot
      });
    }

    if (state.tick === TOTAL_TICKS) {
      const meanBond = state.sumBond / state.nAcc;
      const meanAngle = state.sumAngle / state.nAcc / DEG;
      // Energy drift relative to the initial energy (NVE => should be ~0).
      const energyDrift = Math.abs(state.etotMax - state.etotMin) / Math.abs(state.e0);
      // "Exploded" if any bond ever exceeded 1.6x its equilibrium length.
      const exploded = state.maxBond > 1.6 * R0;
      const bondsStable = !exploded &&
                          Math.abs(meanBond - R0) < 0.15 &&
                          Math.abs(meanAngle - THETA0 / DEG) < 8.0;
      const energyConserved = energyDrift < 0.02;   // <2% over the whole run
      ctx.emit("molecule_summary", {
        ticks: state.tick, time_fs: state.tick * DT,
        mean_bond_A: meanBond, max_bond_A: state.maxBond, min_bond_A: state.minBond,
        mean_angle_deg: meanAngle,
        energy_drift_fraction: energyDrift,
        validation: TRECH_CHECKS["h2o_molecule_stability"]["checks0"](bondsStable, energyConserved, exploded)
      });
      const forceField = { frr: FRR, frr2: FRR2, frt: FRT, ftt: FTT, r0: R0, theta0: THETA0,
                           isotope: ISOTOPE, cCmPerFs: C_CM_PER_FS };
      const spectrum = thermalSpectrum(ctx.rng);
      spectrum.validation = TRECH_CHECKS["h2o_molecule_stability"]["spectrum0"](spectrum, forceField);
      ctx.emit("molecule_spectrum", spectrum);
      const fundamentals = {
        method: "quasi-classical correspondence: one quantum of action in the excited normal mode, " +
                "zero-point half quanta in the others, random phases; Hann-windowed FFT peak of the excited coordinate",
        action_quanta: { excited: 1.0, other_modes: 0.5 },
        replicas_per_mode: QC_REPLICAS, steps_per_replica: SPECTRUM_STEPS, dt_fs: DT,
        isotopologues: { H2O: quasiClassicalFundamentals(ctx.rng, H2O),
                         D2O: quasiClassicalFundamentals(ctx.rng, D2O) }
      };
      fundamentals.validation = TRECH_CHECKS["h2o_molecule_stability"]["fundamentals0"](fundamentals, forceField);
      ctx.emit("molecule_fundamentals", fundamentals);
      // The hydrogen-bonded dimer draws from ctx.rng after the monomer stages.
      const dimer = waterDimer(ctx.rng);
      dimer.structure.validation = TRECH_CHECKS["h2o_molecule_stability"]["dimer0"](dimer.structure);
      ctx.emit("dimer_structure", dimer.structure);
      const dimerFundamentals = {
        method: "quasi-classical correspondence on the dimer: one quantum of action in the excited " +
                "intramolecular mode, zero-point half quanta in the other five, intermolecular modes at rest",
        action_quanta: { excited: 1.0, other_intramolecular: 0.5, intermolecular: 0.0 },
        replicas_per_mode: QC_REPLICAS, steps_per_replica: SPECTRUM_STEPS, dt_fs: DT,
        isotopologues: { H2O: dimer.fundamentals },
        monomer_fundamentals_cm1: fundamentals.isotopologues.H2O.fundamentals_cm1
      };
      dimerFundamentals.validation = TRECH_CHECKS["h2o_molecule_stability"]["dimerFundamentals0"](dimerFundamentals);
      ctx.emit("dimer_fundamentals", dimerFundamentals);

      // Append comparison stages after every earlier draw so those trajectories replay exactly.
      const checks = TRECH_CHECKS["h2o_molecule_stability"];
      const trimer = waterTrimer(dimer.structure);
      trimer.validation = checks.trimer0(trimer, dimer.structure);
      ctx.emit("trimer_structure", trimer);

      const hdo = quasiClassicalFundamentals(ctx.rng, isotopologue("H", "D"));
      const swapped = normalModes(isotopologue("D", "H")).modes;
      hdo.validation = checks.hdo0(hdo, swapped, forceField);
      ctx.emit("hdo_fundamentals", hdo);

      const tetramer = waterTetramer(dimer.structure, trimer);
      tetramer.validation = checks.tetramer0(tetramer, trimer);
      ctx.emit("tetramer_structure", tetramer);

      const pentamer = waterPentamer(dimer.structure, trimer, tetramer);
      pentamer.validation = checks.pentamer0(pentamer, tetramer, trimer, dimer.structure);
      ctx.emit("pentamer_structure", pentamer);

      const hexamer = waterHexamer(dimer.structure, trimer, tetramer, pentamer);
      hexamer.validation = checks.hexamer0(hexamer);
      ctx.emit("hexamer_structure", hexamer);
    }
  }
};

// The Geant4 side is just a deterministic per-event clock (geantino, no
// transport). threads:1 keeps the one-tick-per-event MD reproducible.
globalThis.TRECH_CONFIG = {
  environment: { worldSizeMm: units.nm(2.0), worldMaterial: "G4_Galactic" },
  beam: { particle: "geantino", energyMeV: 0.0, direction: [0, 0, 1] },
  run: { nEvents: TOTAL_TICKS, seed: 18181818, threads: 1 },
  determinism: { mode: "predictive" },
  system: { enable: true, mode: "steady_state", frame: "point_agnostic",
            ensemble: "h2o_molecule_stability" },
  geometry: {
    volumes: [
      geometry.boxVolume({
        name: "molecule_cell",
        material: "G4_Galactic",
        sizeMm: [units.nm(1.0), units.nm(1.0), units.nm(1.0)],
        positionMm: [0, 0, 0],
        tags: ["molecule", "h2o", "md"]
      })
    ]
  }
};
