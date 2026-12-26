// Classic side of the optional Lean law pairs (formal/laws.json, docs/engine/formal_laws.md).
//
// Lean is not needed here: every check runs the classic C++/JS implementation against the
// statement of its Lean pair, checks the hypotheses the Lean theorem assumes, and checks that
// the C++ and JavaScript classic implementations agree.
#include "recorded_arbitration.hpp"

#include "TemporaryDirectory.hpp"

#include "trech/core/FormalLaws.hpp"
#include "trech/core/LatticeContinuum.hpp"
#include "trech/core/PrecisionTarget.hpp"
#include "trech/core/Provenance.hpp"
#include "trech/core/LatticeKinetic.hpp"
#include "trech/core/ShallowWater.hpp"
#include "trech/js/JsRuntime.hpp"
#include "trech/ml/BoundedStep.hpp"
#include "trech/ml/DecayedScore.hpp"
#include "trech/ml/DiscreteTransition.hpp"
#include "trech/ml/DomainLearner.hpp"
#include "trech/ml/ErrorReading.hpp"
#include "trech/ml/FieldEvolution.hpp"
#include "trech/ml/FieldMethods.hpp"
#include "trech/ml/GenericSurrogate.hpp"
#include "trech/ml/GroupHierarchy.hpp"
#include "trech/ml/LeastSquaresStatistics.hpp"
#include "trech/ml/MethodArbiter.hpp"
#include "trech/ml/OnlineEventStats.hpp"
#include "trech/ml/PairInteraction.hpp"
#include "trech/ml/ScaleCascade.hpp"
#include "trech/ml/StateEvolution.hpp"
#include "trech/sim/AttenuationLaw.hpp"
#include "trech/sim/EnergyBalance.hpp"
#include "trech/sim/KleinNishina.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <sstream>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace formal = trech::formal;
namespace kn = trech::sim::klein_nishina;

namespace {

int failures = 0;

void expect(const formal::LawCheck& check, bool shouldPass = true) {
  std::printf("%-40s %-44s samples %-5zu max_err %.3e %s\n", check.law.c_str(),
              check.leanDeclaration.c_str(), check.samples, check.maxAbsError,
              check.passed ? "pass" : "FAIL");
  if (check.passed != shouldPass) {
    std::fprintf(stderr, "unexpected verdict for %s: %s\n", check.law.c_str(), check.detail.c_str());
    ++failures;
  }
}

const std::vector<double> kEps = {1e-4, 0.01, 0.1, 0.5, 1.0, 1.295, 2.0, 5.0, 20.0, 200.0};

std::vector<double> cosGrid() {
  std::vector<double> c;
  for (int i = 0; i <= 40; ++i) c.push_back(-1.0 + 0.05 * i);
  return c;
}

void comptonPairs() {
  // Trech.Laws.Compton.transferFraction_le_edge / transferFraction_nonneg on the classic
  // KleinNishina.hpp functions, and transferFraction_backscatter (equality at cos = -1).
  std::vector<double> values, lower, upper, back, edges;
  for (double eps : kEps) {
    const double edge = kn::comptonEdgeFraction(eps);
    for (double c : cosGrid()) {
      values.push_back(1.0 - kn::scatteredEnergyRatio(eps, c));
      lower.push_back(0.0);
      upper.push_back(edge);
    }
    back.push_back(1.0 - kn::scatteredEnergyRatio(eps, -1.0));
    edges.push_back(edge);
  }
  expect(formal::checkWithinBounds("compton.transfer_within_edge",
                                   "Trech.Laws.Compton.transferFraction_le_edge", values, lower, upper,
                                   1e-15));
  expect(formal::checkAgreement("compton.edge_at_backscatter",
                                "Trech.Laws.Compton.transferFraction_backscatter", back, edges, 1e-15,
                                1e-15));
  // The check must catch a violation: an edge 1% too low.
  std::vector<double> tight = upper;
  for (double& u : tight) u *= 0.99;
  expect(formal::checkWithinBounds("compton.negative_control", "", values, lower, tight, 1e-15), false);
}

void energyBalancePairs() {
  // Trech.Laws.EnergyBalance on the classic energy_balance::relativeResidual. Steps are formed
  // the way Geant4's free-electron Compton model forms them: E' = ratio * E, the electron gets
  // E - E' unless that is below the 100 eV secondary threshold (then it is deposited), and a
  // photon left below the threshold is killed with its energy deposited.
  namespace eb = trech::sim::energy_balance;
  const double me = 0.51099895;     // MeV
  const double threshold = 100e-6;  // MeV
  std::vector<double> residuals, zeros, tolerances, posts, pres;
  for (double eps : kEps) {
    const double e = eps * me;
    for (double c : cosGrid()) {
      double post = kn::scatteredEnergyRatio(eps, c) * e;
      std::vector<double> secondaries;
      double deposit = 0.0;
      const double electron = e - post;
      if (electron > threshold) secondaries.push_back(electron); else deposit += electron;
      if (post <= threshold) { deposit += post; post = 0.0; }
      residuals.push_back(eb::relativeResidual(e, 0.0, post, secondaries, deposit));
      zeros.push_back(0.0);
      tolerances.push_back(eb::kRelativeTolerance);
      posts.push_back(post);
      pres.push_back(e);
    }
  }
  expect(formal::checkWithinBounds("energy.step_balance", "Trech.Laws.EnergyBalance.residual_eq_zero_iff",
                                   residuals, zeros, tolerances, 0.0));
  // post_le_pre: with Q = 0 the scattered photon never gains energy.
  expect(formal::checkWithinBounds("energy.post_le_pre", "Trech.Laws.EnergyBalance.post_le_pre", posts,
                                   zeros, pres, 0.0));
  // A gamma conversion releases Q = -2 m_e c^2: 10 MeV -> e- 6 MeV + e+ (10 - 2 me - 6) MeV.
  const double conversion = eb::relativeResidual(10.0, -2.0 * me, 0.0, {6.0, 10.0 - 2.0 * me - 6.0}, 0.0);
  expect(formal::checkWithinBounds("energy.conversion_balance", "Trech.Laws.EnergyBalance.residual_eq_zero_iff",
                                   {conversion}, {0.0}, {eb::kRelativeTolerance}, 0.0));
  // track_released_sum: what balanced steps hand on adds up to the kinetic-energy drop.
  std::vector<double> before = {pres.back()}, after;
  double k = pres.back();
  for (double c : cosGrid()) {
    const double next = kn::scatteredEnergyRatio(k / me, c) * k;
    after.push_back(k - next);  // released by this step
    k = next;
  }
  after.push_back(k);
  expect(formal::checkConservedTotal("energy.track_released_sum", "Trech.Laws.EnergyBalance.track_released_sum",
                                     before, after, 1e-13));
  // The check must catch a step that loses its electron, and refuse non-finite input.
  const double lost = eb::relativeResidual(1.0, 0.0, 0.6, {}, 0.0);
  expect(formal::checkWithinBounds("energy.lost_secondary_negative_control", "", {lost}, {0.0},
                                   {eb::kRelativeTolerance}, 0.0),
         false);
  if (!std::isnan(eb::relativeResidual(1.0, 0.0, std::nan(""), {}, 0.0)) ||
      eb::relativeResidual(0.0, 0.0, 0.0, {}, 0.0) != 0.0) {
    std::fprintf(stderr, "relativeResidual mishandles non-finite or empty steps\n");
    ++failures;
  }
}

void stepAccountPairs() {
  // energy_balance::stepAccount (analytic.stepEnergyBalance): the rest-mass term Q of any step
  // from lepton, baryon and charge bookkeeping, then the same residual as relativeResidual.
  namespace eb = trech::sim::energy_balance;
  const double me = 0.51099895, mp = 938.272, mn = 939.565;
  const auto mass = [&](int a, int z) {
    if (a == 1) return z == 1 ? mp : mn;
    return a == 2 && z == 1 ? 1875.613 : 0.0;  // deuteron; others unknown here
  };
  const eb::Body gamma{0.0, 10.0, 0, 0, 0};
  const auto electron = [&](double t) { return eb::Body{me, t, 1, 0, -1}; };
  const auto positron = [&](double t) { return eb::Body{me, t, -1, 0, 1}; };
  int bad = 0;
  // Conversion: Q = -2 m_e, no atomic electron.
  auto conv = eb::stepAccount(gamma, false, 0.0, {electron(6.0), positron(10.0 - 2 * me - 6.0)}, 0, 0, 0.0, me, mass);
  bad += !(conv.accountable && conv.atomicElectrons == 0 && std::abs(conv.restMassReleased + 2 * me) < 1e-15 &&
           conv.relativeResidual <= eb::kRelativeTolerance);
  // Annihilation at rest: the positron and one atomic electron become two photons, Q = +2 m_e.
  auto annihil = eb::stepAccount(positron(0.0), false, 0.0, {{0.0, me, 0, 0, 0}, {0.0, me, 0, 0, 0}}, 0, 0, 0.0, me, mass);
  bad += !(annihil.accountable && annihil.atomicElectrons == 1 && std::abs(annihil.restMassReleased - 2 * me) < 1e-15 &&
           annihil.relativeResidual <= eb::kRelativeTolerance);
  // Ionisation: a delta electron comes from an atom, Q = 0.
  auto ioni = eb::stepAccount(electron(5.0), true, 4.0, {electron(0.7)}, 0, 0, 0.3, me, mass);
  bad += !(ioni.accountable && ioni.atomicElectrons == 1 && ioni.restMassReleased == 0.0 &&
           ioni.relativeResidual <= eb::kRelativeTolerance);
  // An electron slowed to rest and removed stays in the medium.
  auto stopped = eb::stepAccount(electron(0.01), false, 0.0, {}, 0, 0, 0.01, me, mass);
  bad += !(stopped.accountable && stopped.stoppedInMedium && stopped.relativeResidual == 0.0);
  // A neutron killer removes kinetic energy: reported, not graded.
  const eb::Body neutron{mn, 2.0, 0, 1, 0};
  bad += eb::stepAccount(neutron, false, 2.0, {}, 0, 0, 0.0, me, mass).reason != "removed_with_kinetic_energy";
  // Elastic scatter on hydrogen with the recoil below threshold: the residual nucleus is the
  // target, Q = 0, its energy is in the deposit.
  auto elastic = eb::stepAccount(neutron, true, 1.5, {}, 1, 1, 0.5, me, mass);
  bad += !(elastic.accountable && elastic.residualA == 1 && elastic.residualZ == 1 &&
           std::abs(elastic.restMassReleased) < 1e-12 && elastic.absoluteResidual < 1e-12);
  // Radiative capture n + p -> d + gamma releases the deuteron binding energy.
  const double binding = mn + mp - 1875.613;
  auto capture = eb::stepAccount({mn, 0.0, 0, 1, 0}, false, 0.0, {{1875.613, 0.0, 0, 2, 1}, {0.0, binding, 0, 0, 0}},
                                 1, 1, 0.0, me, mass);
  bad += !(capture.accountable && std::abs(capture.restMassReleased - binding) < 1e-9 && capture.absoluteResidual < 1e-9);
  // Negative controls: an unknown residual nucleus and more baryons out than in are not graded;
  // a step that loses energy is graded and fails.
  bad += eb::stepAccount(neutron, true, 1.5, {}, 7, 3, 0.5, me, mass).reason != "unknown_target_nucleus";
  bad += eb::stepAccount(gamma, false, 0.0, {neutron}, 0, 0, 0.0, me, mass).reason != "baryon_or_charge";
  auto lossy = eb::stepAccount(electron(5.0), true, 4.0, {}, 0, 0, 0.5, me, mass);
  bad += !(lossy.accountable && lossy.relativeResidual > eb::kRelativeTolerance);
  // Geant4's hadronic rule: outside only when beyond BOTH the absolute and relative levels.
  bad += !eb::withinHadronicLevels(0.5, 10.0, 0.02, 1.0) + eb::withinHadronicLevels(2.0, 10.0, 0.02, 1.0) +
         !eb::withinHadronicLevels(2.0, 200.0, 0.02, 1.0);
  if (bad) {
    std::fprintf(stderr, "stepAccount: %d case(s) failed\n", bad);
    failures += bad;
  }
}

void twoBodyPairs() {
  // Trech.Laws.TwoBody.compton_relation: the classic scatteredEnergyRatio must give kinematics
  // that conserve three-momentum when the electron is built the way Geant4's free-electron model
  // builds it: direction (E k - E' k').unit(), magnitude sqrt(T (T + 2 m)) with T = E - E'.
  namespace eb = trech::sim::energy_balance;
  const double me = 0.51099895;
  std::vector<double> residuals, wrong, zeros, tolerances;
  auto residualFor = [&](double eps, double c, double ratioScale) {
    const double e = eps * me;
    const double post = kn::scatteredEnergyRatio(eps, c) * e * ratioScale;
    const double s = std::sqrt(std::max(0.0, 1.0 - c * c));
    const eb::Momentum k = {0.0, 0.0, e}, kp = {post * s, 0.0, post * c};
    const double t = e - post;
    double dx = k[0] - kp[0], dy = k[1] - kp[1], dz = k[2] - kp[2];
    const double norm = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double pe = std::sqrt(std::max(0.0, t * (t + 2.0 * me)));
    if (norm > 0.0) { dx *= pe / norm; dy *= pe / norm; dz *= pe / norm; }
    return eb::relativeMomentumResidual(k, kp, {{dx, dy, dz}});
  };
  std::vector<double> flat;
  for (double eps : kEps)
    for (double c : cosGrid()) {
      residuals.push_back(residualFor(eps, c, 1.0));
      wrong.push_back(residualFor(eps, c, 1.01));
      zeros.push_back(0.0);
      const double e = eps * me;
      tolerances.push_back(eb::momentumRoundingBound(e - kn::scatteredEnergyRatio(eps, c) * e, me));
      flat.push_back(eb::kRelativeTolerance);
    }
  expect(formal::checkWithinBounds("compton.momentum_balance", "Trech.Laws.TwoBody.compton_relation",
                                   residuals, zeros, tolerances, 0.0));
  // The rounding model is needed: a flat 1e-12 misses at eps = 1e-4 (2.7e-12 measured), where
  // the electron's energy is a tiny difference of two photon energies.
  expect(formal::checkWithinBounds("compton.momentum_flat_tolerance_negative_control", "", residuals, zeros,
                                   flat, 0.0),
         false);
  // A scattered energy 1% off the relation leaves momentum unbalanced.
  expect(formal::checkWithinBounds("compton.momentum_negative_control", "", wrong, zeros, tolerances, 0.0),
         false);
}

void attenuationPairs() {
  // Trech.Laws.Attenuation.survival_add on the classic std::exp(-mu x) of the beer_lambert check.
  const double mu = 0.0707;  // 1/mm, any positive coefficient
  std::vector<double> joint, split;
  for (double x : {0.0, 0.5, 3.0, 12.5, 40.0})
    for (double y : {0.0, 1.0, 7.0, 25.0}) {
      joint.push_back(std::exp(-(mu * (x + y))));
      split.push_back(std::exp(-(mu * x)) * std::exp(-(mu * y)));
    }
  // Over the reals the two sides are equal; in doubles each exp rounds (libm is not correctly
  // rounded) and so does the product, so they differ by a few ulp (2.3e-16 relative is seen on
  // macOS arm64). The tolerance states that float gap explicitly.
  expect(formal::checkAgreement("attenuation.memoryless", "Trech.Laws.Attenuation.survival_add", joint,
                                split, 0.0, 2e-15));
  expect(formal::checkAgreement("attenuation.memoryless_exact_negative_control", "", joint, split, 0.0, 0.0),
         false);
  // The run-end engine check at a coefficient near water's at 100 keV and the analytic scenario's
  // 50 mm path, plus a strongly attenuating one; a wrong split (exp(-mu x) + exp(-mu y)) fails.
  expect(trech::sim::attenuation_law::memorylessAtCoefficients({{0.0171, 50.0}, {2.5, 3.0}}));
  {
    std::vector<double> joint, wrong;
    for (int k = 1; k <= 9; ++k) {
      const double x = 5.0 * k, y = 50.0 - x;
      joint.push_back(std::exp(-0.0171 * (x + y)));
      wrong.push_back(std::exp(-0.0171 * x) + std::exp(-0.0171 * y));
    }
    expect(formal::checkAgreement("attenuation.split_sum_negative_control", "", joint, wrong, 0.0,
                                  trech::sim::attenuation_law::kRelativeTolerance),
           false);
  }
}

// D2Q9 on a periodic nx * ny box, population-major as LatticeKinetic.hpp expects.
struct D2Q9 {
  static constexpr std::size_t q = 9;
  double cx[q] = {0, 1, 0, -1, 0, 1, -1, -1, 1};
  double cy[q] = {0, 0, 1, 0, -1, 1, 1, -1, -1};
  double cz[q] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
  double w[q] = {4.0 / 9, 1.0 / 9, 1.0 / 9, 1.0 / 9, 1.0 / 9, 1.0 / 36, 1.0 / 36, 1.0 / 36, 1.0 / 36};
  int32_t opp[q] = {0, 3, 4, 1, 2, 7, 8, 5, 6};
};

void latticePairs() {
  const D2Q9 set;
  const int nx = 7, ny = 5;
  const std::size_t cells = static_cast<std::size_t>(nx * ny), total = set.q * cells;

  // Hypotheses of Trech.Methods.Lattice.relaxTRT_sum_eq (opp is an involution, the moments give
  // sum feq = rho and a zero-sum Guo forcing) and of stream_sum_eq (src is a bijection).
  expect(formal::checkVelocityMoments("lattice.velocity_moments", "Trech.Methods.Lattice.relaxTRT_sum_eq",
                                      set.q, set.cx, set.cy, set.cz, set.w, 1.0 / 3.0, 2, 1e-15));
  expect(formal::checkInvolution("lattice.opposite_involution", "Trech.Methods.Lattice.relaxTRT_sum_eq",
                                 set.opp, set.q));

  std::vector<int32_t> src(total);
  for (std::size_t k = 0; k < set.q; ++k)
    for (int y = 0; y < ny; ++y)
      for (int x = 0; x < nx; ++x) {
        // Pull streaming: slot (k, cell) receives the post-collision value from upstream.
        const int ux = ((x - static_cast<int>(set.cx[k])) % nx + nx) % nx;
        const int uy = ((y - static_cast<int>(set.cy[k])) % ny + ny) % ny;
        src[k * cells + static_cast<std::size_t>(y * nx + x)] =
            static_cast<int32_t>(k * cells + static_cast<std::size_t>(uy * nx + ux));
      }
  expect(formal::checkPermutation("lattice.streaming_bijection", "Trech.Methods.Lattice.stream_sum_eq",
                                  src.data(), total));
  std::vector<int32_t> broken = src;
  broken[3] = broken[4];
  expect(formal::checkPermutation("lattice.negative_control", "", broken.data(), total), false);

  // Conformance: the classic kernel conserves the total over many steps, with a body force.
  std::vector<double> f(total), post(total), rho(cells), ux(cells), uy(cells), uz(cells);
  std::uint64_t state = 0x9e3779b97f4a7c15ULL;
  for (std::size_t k = 0; k < set.q; ++k)
    for (std::size_t i = 0; i < cells; ++i) {
      state = state * 6364136223846793005ULL + 1442695040888963407ULL;
      const double jitter = static_cast<double>(state >> 11) / 9007199254740992.0;  // [0, 1)
      f[k * cells + i] = set.w[k] * (1.0 + 0.2 * (jitter - 0.5));
    }
  const std::vector<double> before = f;
  trech::LatticeFlowView view;
  view.set = {set.q, set.cx, set.cy, set.cz, set.w, set.opp, 1.0 / 3.0};
  view.cells = cells;
  view.omegaPlus = 1.0 / 0.8;
  view.omegaMinus = 1.0 / (0.5 + 0.1875 / (0.8 - 0.5));  // magic parameter 3/16
  view.f = f.data();
  view.post = post.data();
  view.src = src.data();
  view.rho = rho.data();
  view.ux = ux.data();
  view.uy = uy.data();
  view.uz = uz.data();
  trech::LatticeCoupling coupling;
  coupling.base[0] = 1e-5;
  coupling.base[1] = -2e-5;
  const auto result = trech::advanceLattice(view, nullptr, coupling, 300);
  if (result.nonphysical || result.steps != 300) {
    std::fprintf(stderr, "lattice advance stopped early\n");
    ++failures;
  }
  expect(formal::checkConservedTotal("lattice.collision_conserves_mass",
                                     "Trech.Methods.Lattice.relaxTRT_sum_eq", before, f, 1e-13));
}

void forcePairs() {
  // Trech.Methods.Force on the classic flowStep: Guo forcing with the half-step velocity adds
  // exactly the body force's momentum and no mass per cell step, on D2Q9 and D3Q19.
  struct Case {
    const char *name, *odd, *moments, *mass, *gain, *half, *negative;
  };
  const Case cases[] = {
      {"D2Q9", "force.D2Q9.odd_moments", "force.D2Q9.velocity_moments", "force.D2Q9.mass_kept",
       "force.D2Q9.momentum_gain", "force.D2Q9.half_step_velocity", "force.D2Q9.no_half_step_negative_control"},
      {"D3Q19", "force.D3Q19.odd_moments", "force.D3Q19.velocity_moments", "force.D3Q19.mass_kept",
       "force.D3Q19.momentum_gain", "force.D3Q19.half_step_velocity", "force.D3Q19.no_half_step_negative_control"},
  };
  for (const Case& c : cases) {
    const char* name = c.name;
    const trech::lattice::VelocitySet& set = trech::lattice::velocitySet(name);
    const std::size_t Q = set.q(), F = 64, total = Q * F;
    expect(formal::checkOddMoments(c.odd, "Trech.Methods.Force.guo_step", Q, set.cx.data(),
                                   set.cy.data(), set.cz.data(), set.w.data(), set.opp.data(), 1e-15));
    expect(formal::checkVelocityMoments(c.moments, "Trech.Methods.Force.guo_sum", Q, set.cx.data(),
                                        set.cy.data(), set.cz.data(), set.w.data(), set.cs2, set.dimensions,
                                        1e-15));
    std::mt19937_64 rng(name[1] == '2' ? 0x51ED2701u : 0x51ED3D19u);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<double> f(total), post(total), rho(F), ux(F), uy(F), uz(F), gx(F), gy(F), gz(F, 0.0);
    std::vector<int32_t> src(total);
    std::iota(src.begin(), src.end(), 0);  // no streaming: f after the step is the collision output
    for (std::size_t i = 0; i < F; ++i) {
      const double density = 0.7 + 0.6 * unit(rng);
      for (std::size_t q = 0; q < Q; ++q) f[q * F + i] = set.w[q] * density * (1.0 + 0.4 * (unit(rng) - 0.5));
      gx[i] = 2e-3 * (unit(rng) - 0.5);
      gy[i] = 2e-3 * (unit(rng) - 0.5);
      if (set.dimensions == 3) gz[i] = 2e-3 * (unit(rng) - 0.5);
    }
    const double* axes[3] = {set.cx.data(), set.cy.data(), set.cz.data()};
    const double* force[3] = {gx.data(), gy.data(), gz.data()};
    auto moments = [&](const std::vector<double>& pop, std::vector<double>& mass, std::vector<double>& mom) {
      mass.assign(F, 0.0);
      mom.assign(3 * F, 0.0);
      std::vector<double> terms(Q);
      for (std::size_t i = 0; i < F; ++i) {
        for (std::size_t q = 0; q < Q; ++q) terms[q] = pop[q * F + i];
        mass[i] = formal::compensatedSum(terms.data(), Q);
        for (int a = 0; a < 3; ++a) {
          for (std::size_t q = 0; q < Q; ++q) terms[q] = axes[a][q] * pop[q * F + i];
          mom[a * F + i] = formal::compensatedSum(terms.data(), Q);
        }
      }
    };
    std::vector<double> mass0, mom0, mass1, mom1;
    moments(f, mass0, mom0);
    trech::LatticeFlowView view;
    view.set = {Q, set.cx.data(), set.cy.data(), set.cz.data(), set.w.data(), set.opp.data(), set.cs2};
    view.cells = F;
    view.omegaPlus = 1.0 / 0.62;
    view.omegaMinus = 1.0 / (0.5 + 0.1875 / (0.62 - 0.5));
    view.f = f.data();
    view.post = post.data();
    view.src = src.data();
    view.rho = rho.data();
    view.ux = ux.data();
    view.uy = uy.data();
    view.uz = uz.data();
    trech::LatticeCoupling coupling;
    coupling.forceX = gx.data();
    coupling.forceY = gy.data();
    coupling.forceZ = gz.data();
    if (trech::advanceLattice(view, nullptr, coupling, 1).steps != 1) {
      std::fprintf(stderr, "%s forced step stopped\n", name);
      ++failures;
    }
    moments(f, mass1, mom1);
    expect(formal::checkAgreement(c.mass, "Trech.Methods.Force.forcedTRT_sum", mass1, mass0, 1e-15, 1e-14));
    std::vector<double> gained(3 * F), uncorrected(3 * F), velocity(3 * F), halfStep(3 * F);
    const double* recorded[3] = {ux.data(), uy.data(), uz.data()};
    for (int a = 0; a < 3; ++a)
      for (std::size_t i = 0; i < F; ++i) {
        gained[a * F + i] = mom0[a * F + i] + force[a][i];
        uncorrected[a * F + i] = mom0[a * F + i] + (1.0 - 0.5 * view.omegaMinus) * force[a][i];
        velocity[a * F + i] = recorded[a][i];
        halfStep[a * F + i] = (mom0[a * F + i] + 0.5 * force[a][i]) / mass0[i];
      }
    expect(formal::checkAgreement(c.gain, "Trech.Methods.Force.guo_step", mom1, gained, 1e-16, 1e-13));
    expect(formal::checkAgreement(c.half, "Trech.Methods.Force.forcedTRT_gain", velocity, halfStep,
                                  1e-16, 1e-13));
    // Negative control (no_halfStep_gain): the gain of a scheme without the half-step velocity,
    // (1 - omegaMinus/2) g, is not what the kernel adds.
    expect(formal::checkAgreement(c.negative, "Trech.Methods.Force.no_halfStep_gain", mom1,
                                  uncorrected, 1e-16, 1e-13), false);
  }

  // The convective coupling over many steps: D2Q9 flow and D2Q5 scalar on a periodic box with a
  // buoyancy force about the instantaneous mean scalar (lattice_convective's coupling) plus a
  // base force. Streaming is a permutation that keeps each direction's total, so the box's
  // momentum grows by the summed force of every step: steps * cells * base (the buoyancy part
  // sums to zero about the mean).
  const trech::lattice::VelocitySet& flowSet = trech::lattice::velocitySet("D2Q9");
  const trech::lattice::VelocitySet& scalarSet = trech::lattice::velocitySet("D2Q5");
  const int nx = 8, ny = 6;
  const std::size_t F = static_cast<std::size_t>(nx * ny);
  auto periodic = [&](const trech::lattice::VelocitySet& s) {
    std::vector<int32_t> src(s.q() * F);
    for (std::size_t k = 0; k < s.q(); ++k)
      for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
          const int px = ((x - static_cast<int>(s.cx[k])) % nx + nx) % nx;
          const int py = ((y - static_cast<int>(s.cy[k])) % ny + ny) % ny;
          src[k * F + static_cast<std::size_t>(y * nx + x)] =
              static_cast<int32_t>(k * F + static_cast<std::size_t>(py * nx + px));
        }
    return src;
  };
  const std::vector<int32_t> fSrc = periodic(flowSet), gSrc = periodic(scalarSet);
  std::vector<double> f(flowSet.q() * F), post(f.size()), rho(F), ux(F), uy(F), uz(F);
  std::vector<double> g(scalarSet.q() * F), gPost(g.size()), value(F);
  std::mt19937_64 rng(0xC0DE2DF0u);
  std::uniform_real_distribution<double> unit(0.0, 1.0);
  for (std::size_t i = 0; i < F; ++i) {
    for (std::size_t q = 0; q < flowSet.q(); ++q) f[q * F + i] = flowSet.w[q] * (1.0 + 0.1 * (unit(rng) - 0.5));
    const double temperature = 1.0 + (i % static_cast<std::size_t>(nx) < 4 ? 0.5 : -0.5) + 0.05 * unit(rng);
    for (std::size_t q = 0; q < scalarSet.q(); ++q) g[q * F + i] = scalarSet.w[q] * temperature;
  }
  auto boxMomentum = [&](int axis) {
    const double* c = axis == 0 ? flowSet.cx.data() : flowSet.cy.data();
    std::vector<double> terms(f.size());
    for (std::size_t q = 0; q < flowSet.q(); ++q)
      for (std::size_t i = 0; i < F; ++i) terms[q * F + i] = c[q] * f[q * F + i];
    return formal::compensatedSum(terms.data(), terms.size());
  };
  const double before[2] = {boxMomentum(0), boxMomentum(1)};
  trech::LatticeFlowView flow;
  flow.set = {flowSet.q(), flowSet.cx.data(), flowSet.cy.data(), flowSet.cz.data(), flowSet.w.data(),
              flowSet.opp.data(), flowSet.cs2};
  flow.cells = F;
  flow.omegaPlus = 1.0 / 0.7;
  flow.omegaMinus = 1.0 / (0.5 + 0.1875 / 0.2);
  flow.f = f.data();
  flow.post = post.data();
  flow.src = fSrc.data();
  flow.rho = rho.data();
  flow.ux = ux.data();
  flow.uy = uy.data();
  flow.uz = uz.data();
  trech::LatticeScalarView scalar;
  scalar.set = {scalarSet.q(), scalarSet.cx.data(), scalarSet.cy.data(), scalarSet.cz.data(), scalarSet.w.data(),
                scalarSet.opp.data(), scalarSet.cs2};
  scalar.cells = F;
  scalar.omegaPlus = 1.0 / 0.8;
  scalar.omegaMinus = 1.0 / (0.5 + 0.25 / 0.3);
  scalar.g = g.data();
  scalar.post = gPost.data();
  scalar.src = gSrc.data();
  scalar.value = value.data();
  trech::LatticeCoupling coupling;
  coupling.base[0] = 3e-6;
  coupling.base[1] = -1e-5;
  coupling.axis = 1;
  coupling.coefficient = 2e-4;
  coupling.meanReference = true;
  const std::uint64_t steps = 400;
  const auto result = trech::advanceLattice(flow, &scalar, coupling, steps);
  if (result.nonphysical || result.steps != steps) {
    std::fprintf(stderr, "convective box stopped early\n");
    ++failures;
  }
  const double n = static_cast<double>(steps) * static_cast<double>(F);
  expect(formal::checkAgreement("force.convective_box_momentum", "Trech.Methods.Force.guo_step",
                                {boxMomentum(0), boxMomentum(1)},
                                {before[0] + n * coupling.base[0], before[1] + n * coupling.base[1]}, 1e-13, 1e-12));
}

void buoyancyPairs() {
  // Trech.Methods.Buoyancy on the classic advanceLattice: a periodic 8 x 6 D2Q9 flow coupled to a
  // D2Q5 scalar heated uniformly (constant source k per cell step). Periodic streaming keeps the
  // box's momentum, and guo_step adds each cell's force exactly, so the box gains the summed force.
  const trech::lattice::VelocitySet& flowSet = trech::lattice::velocitySet("D2Q9");
  const trech::lattice::VelocitySet& scalarSet = trech::lattice::velocitySet("D2Q5");
  const int nx = 8, ny = 6;
  const std::size_t F = static_cast<std::size_t>(nx * ny);
  auto periodic = [&](const trech::lattice::VelocitySet& s) {
    std::vector<int32_t> src(s.q() * F);
    for (std::size_t k = 0; k < s.q(); ++k)
      for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
          const int px = ((x - static_cast<int>(s.cx[k])) % nx + nx) % nx;
          const int py = ((y - static_cast<int>(s.cy[k])) % ny + ny) % ny;
          src[k * F + static_cast<std::size_t>(y * nx + x)] =
              static_cast<int32_t>(k * F + static_cast<std::size_t>(py * nx + px));
        }
    return src;
  };
  const std::vector<int32_t> fSrc = periodic(flowSet), gSrc = periodic(scalarSet);
  struct Box {
    std::vector<double> f, post, rho, ux, uy, uz, g, gPost, value, heat;
  };
  const double heat = 1e-3;
  auto makeBox = [&](double offset) {
    Box b;
    b.f.resize(flowSet.q() * F);
    b.post.resize(b.f.size());
    b.rho.resize(F); b.ux.resize(F); b.uy.resize(F); b.uz.resize(F);
    b.g.resize(scalarSet.q() * F);
    b.gPost.resize(b.g.size());
    b.value.resize(F);
    b.heat.assign(F, heat);
    std::mt19937_64 rng(0xB0A7A9C1u);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (std::size_t i = 0; i < F; ++i) {
      for (std::size_t q = 0; q < flowSet.q(); ++q)
        b.f[q * F + i] = flowSet.w[q] * (1.0 + 0.1 * (unit(rng) - 0.5));
      const double v = offset + 1.0 + (i % static_cast<std::size_t>(nx) < 4 ? 0.5 : -0.5) + 0.05 * unit(rng);
      for (std::size_t q = 0; q < scalarSet.q(); ++q) b.g[q * F + i] = scalarSet.w[q] * v;
    }
    return b;
  };
  auto advance = [&](Box& b, const trech::LatticeCoupling& coupling, std::uint64_t steps) {
    trech::LatticeFlowView flow;
    flow.set = {flowSet.q(), flowSet.cx.data(), flowSet.cy.data(), flowSet.cz.data(), flowSet.w.data(),
                flowSet.opp.data(), flowSet.cs2};
    flow.cells = F;
    flow.omegaPlus = 1.0 / 0.7;
    flow.omegaMinus = 1.0 / (0.5 + 0.1875 / 0.2);
    flow.f = b.f.data(); flow.post = b.post.data(); flow.src = fSrc.data();
    flow.rho = b.rho.data(); flow.ux = b.ux.data(); flow.uy = b.uy.data(); flow.uz = b.uz.data();
    trech::LatticeScalarView scalar;
    scalar.set = {scalarSet.q(), scalarSet.cx.data(), scalarSet.cy.data(), scalarSet.cz.data(),
                  scalarSet.w.data(), scalarSet.opp.data(), scalarSet.cs2};
    scalar.cells = F;
    scalar.omegaPlus = 1.0 / 0.8;
    scalar.omegaMinus = 1.0 / (0.5 + 0.25 / 0.3);
    scalar.g = b.g.data(); scalar.post = b.gPost.data(); scalar.src = gSrc.data();
    scalar.value = b.value.data(); scalar.constant = b.heat.data();
    const auto result = trech::advanceLattice(flow, &scalar, coupling, steps);
    if (result.nonphysical || result.steps != steps) {
      std::fprintf(stderr, "buoyancy box stopped early\n");
      ++failures;
    }
  };
  auto momentum = [&](const Box& b) {
    std::vector<double> out;
    for (const double* c : {flowSet.cx.data(), flowSet.cy.data()}) {
      std::vector<double> terms(b.f.size());
      for (std::size_t q = 0; q < flowSet.q(); ++q)
        for (std::size_t i = 0; i < F; ++i) terms[q * F + i] = c[q] * b.f[q * F + i];
      out.push_back(formal::compensatedSum(terms.data(), terms.size()));
    }
    return out;
  };
  auto scalarTotal = [&](const Box& b) { return formal::compensatedSum(b.g.data(), b.g.size()); };
  trech::LatticeCoupling coupling;
  coupling.base[0] = 3e-6;
  coupling.base[1] = -1e-5;
  coupling.axis = 1;
  coupling.coefficient = 2e-4;
  coupling.meanReference = true;
  const std::uint64_t steps = 400;
  const double n = static_cast<double>(steps), cells = static_cast<double>(F);

  // steps_total_force: about the mean, the uniformly heated box gains steps * N * base only.
  Box mean = makeBox(0.0);
  const std::vector<double> start = momentum(mean);
  const double scalarStart = scalarTotal(mean);
  advance(mean, coupling, steps);
  const std::vector<double> baseOnly = {start[0] + n * cells * coupling.base[0], start[1] + n * cells * coupling.base[1]};
  expect(formal::checkAgreement("buoyancy.mean_box_momentum", "Trech.Methods.Buoyancy.steps_total_force",
                                momentum(mean), baseOnly, 1e-13, 1e-12));

  // mean_buoyancy_shift: one step from the same flow with every cell's scalar shifted by 0.75
  // gives the same flow (the forces differ only by rounding of the mean).
  Box low = makeBox(0.0), high = makeBox(0.75);
  advance(low, coupling, 1);
  advance(high, coupling, 1);
  expect(formal::checkAgreement("buoyancy.shift_invariant", "Trech.Methods.Buoyancy.mean_buoyancy_shift", high.f,
                                low.f, 1e-15, 1e-13));

  // fixed_buoyancy_shift: with a fixed reference the box gains beta (S_s - N r) on every step s,
  // where the heated scalar total S_s = S_0 + s N k (periodic streaming keeps it; the source adds
  // exactly k per cell, scalarSource_sum).
  trech::LatticeCoupling fixed = coupling;
  fixed.meanReference = false;
  fixed.reference = scalarStart / cells;
  Box held = makeBox(0.0);
  advance(held, fixed, steps);
  double buoyant = 0;
  for (std::uint64_t s = 0; s < steps; ++s)
    buoyant += fixed.coefficient * (scalarStart + static_cast<double>(s) * cells * heat - cells * fixed.reference);
  std::vector<double> gained = baseOnly;
  gained[1] += buoyant;
  expect(formal::checkAgreement("buoyancy.fixed_reference_gain", "Trech.Methods.Buoyancy.fixed_buoyancy_shift",
                                momentum(held), gained, 1e-13, 1e-12));
  // Negative control (fixed_reference_gains_example): the fixed reference does not keep the box
  // at the base-only momentum the mean reference keeps.
  expect(formal::checkAgreement("buoyancy.fixed_reference_negative_control",
                                "Trech.Methods.Buoyancy.fixed_reference_gains_example", momentum(held), baseOnly,
                                1e-13, 1e-12),
         false);
}

void splittingPairs() {
  // Trech.Methods.Splitting on the classic advanceLattice: one coupled step equals a flow-only step
  // with the start-of-step forces followed by a scalar-only step with the velocity that flow step
  // recorded (the simultaneous update), bit for bit. The flow streams periodically on 8 x 6 D2Q9;
  // the D2Q5 scalar does not stream (src = identity) so its flux is the collision's output.
  const trech::lattice::VelocitySet& flowSet = trech::lattice::velocitySet("D2Q9");
  const trech::lattice::VelocitySet& scalarSet = trech::lattice::velocitySet("D2Q5");
  const int nx = 8, ny = 6;
  const std::size_t F = static_cast<std::size_t>(nx * ny), QF = flowSet.q(), QS = scalarSet.q();
  std::vector<int32_t> fSrc(QF * F), gSrc(QS * F);
  for (std::size_t k = 0; k < QF; ++k)
    for (int y = 0; y < ny; ++y)
      for (int x = 0; x < nx; ++x) {
        const int px = ((x - static_cast<int>(flowSet.cx[k])) % nx + nx) % nx;
        const int py = ((y - static_cast<int>(flowSet.cy[k])) % ny + ny) % ny;
        fSrc[k * F + static_cast<std::size_t>(y * nx + x)] =
            static_cast<int32_t>(k * F + static_cast<std::size_t>(py * nx + px));
      }
  std::iota(gSrc.begin(), gSrc.end(), 0);
  std::mt19937_64 rng(0x5B117AB1u);
  std::uniform_real_distribution<double> unit(0.0, 1.0);
  std::vector<double> f0(QF * F), g0(QS * F), rate(F), target(F), constant(F);
  for (std::size_t i = 0; i < F; ++i) {
    for (std::size_t q = 0; q < QF; ++q) f0[q * F + i] = flowSet.w[q] * (1.0 + 0.2 * (unit(rng) - 0.5));
    const double v = 0.5 + unit(rng);
    for (std::size_t q = 0; q < QS; ++q) g0[q * F + i] = scalarSet.w[q] * v * (1.0 + 0.3 * (unit(rng) - 0.5));
    rate[i] = 0.05 * unit(rng);
    target[i] = 0.5 + unit(rng);
    constant[i] = 1e-3 * (unit(rng) - 0.5);
  }
  trech::LatticeCoupling coupling;
  coupling.base[0] = 2e-6;
  coupling.base[1] = -4e-6;
  coupling.axis = 1;
  coupling.coefficient = 3e-4;
  coupling.meanReference = true;
  struct Pair {
    std::vector<double> f, post, rho, ux, uy, uz, g, gPost, value;
    trech::LatticeFlowView flow;
    trech::LatticeScalarView scalar;
  };
  auto makePair = [&](Pair& p) {
    p.f = f0; p.post.resize(f0.size()); p.rho.resize(F); p.ux.resize(F); p.uy.resize(F); p.uz.resize(F);
    p.g = g0; p.gPost.resize(g0.size()); p.value.resize(F);
    p.flow.set = {QF, flowSet.cx.data(), flowSet.cy.data(), flowSet.cz.data(), flowSet.w.data(),
                  flowSet.opp.data(), flowSet.cs2};
    p.flow.cells = F;
    p.flow.omegaPlus = 1.0 / 0.7;
    p.flow.omegaMinus = 1.0 / (0.5 + 0.1875 / 0.2);
    p.flow.f = p.f.data(); p.flow.post = p.post.data(); p.flow.src = fSrc.data();
    p.flow.rho = p.rho.data(); p.flow.ux = p.ux.data(); p.flow.uy = p.uy.data(); p.flow.uz = p.uz.data();
    p.scalar.set = {QS, scalarSet.cx.data(), scalarSet.cy.data(), scalarSet.cz.data(), scalarSet.w.data(),
                    scalarSet.opp.data(), scalarSet.cs2};
    p.scalar.cells = F;
    p.scalar.omegaPlus = 1.0 / 0.8;
    p.scalar.omegaMinus = 1.0 / (0.5 + 0.25 / 0.3);
    p.scalar.g = p.g.data(); p.scalar.post = p.gPost.data(); p.scalar.src = gSrc.data();
    p.scalar.value = p.value.data();
    p.scalar.rate = rate.data(); p.scalar.target = target.data(); p.scalar.constant = constant.data();
  };
  Pair coupled, flowFirst, gauss;
  makePair(coupled);
  makePair(flowFirst);
  makePair(gauss);
  trech::advanceLattice(coupled.flow, &coupled.scalar, coupling, 1);

  // The start-of-step forces, built as the kernel builds them (cell-order mean).
  std::vector<double> start(F), fx(F), fy(F), fz(F);
  double sum = 0;
  for (std::size_t i = 0; i < F; ++i) {
    double v = 0;
    for (std::size_t q = 0; q < QS; ++q) v += g0[q * F + i];
    start[i] = v;
    sum += v;
  }
  const double reference = sum / static_cast<double>(F);
  for (std::size_t i = 0; i < F; ++i) {
    fx[i] = coupling.base[0];
    fy[i] = coupling.base[1];
    fz[i] = coupling.base[2];
    fy[i] += coupling.coefficient * (start[i] - reference);
  }
  trech::LatticeCoupling flowOnly;
  flowOnly.forceX = fx.data();
  flowOnly.forceY = fy.data();
  flowOnly.forceZ = fz.data();
  for (Pair* p : {&flowFirst, &gauss}) trech::advanceLattice(p->flow, nullptr, flowOnly, 1);
  trech::advanceScalarLattice(flowFirst.scalar, flowFirst.ux.data(), flowFirst.uy.data(), flowFirst.uz.data(), 1);
  std::vector<double> both = coupled.f, rebuilt = flowFirst.f;
  both.insert(both.end(), coupled.g.begin(), coupled.g.end());
  rebuilt.insert(rebuilt.end(), flowFirst.g.begin(), flowFirst.g.end());
  expect(formal::checkAgreement("splitting.simultaneous_update", "Trech.Methods.Splitting.flowFirst_eq", both,
                                rebuilt, 0.0, 0.0));

  // Gauss-Seidel: the scalar step reads the advanced flow's velocity m'/rho'. It is a different
  // step (negative control), and each cell's flux differs by omegaMinus v (u' - u).
  std::vector<double> ax(F), ay(F), az(F, 0.0);
  for (std::size_t i = 0; i < F; ++i) {
    double r = 0, mx = 0, my = 0;
    for (std::size_t q = 0; q < QF; ++q) {
      r += gauss.f[q * F + i];
      mx += flowSet.cx[q] * gauss.f[q * F + i];
      my += flowSet.cy[q] * gauss.f[q * F + i];
    }
    ax[i] = mx / r;
    ay[i] = my / r;
  }
  trech::advanceScalarLattice(gauss.scalar, ax.data(), ay.data(), az.data(), 1);
  std::vector<double> gs = gauss.f;
  gs.insert(gs.end(), gauss.g.begin(), gauss.g.end());
  expect(formal::checkAgreement("splitting.gauss_seidel_negative_control",
                                "Trech.Methods.Splitting.gaussSeidel_differs_example", gs, both, 1e-15, 1e-13),
         false);
  std::vector<double> shift, predicted;
  const double* advanced[2] = {ax.data(), ay.data()};
  const double* recorded[2] = {coupled.ux.data(), coupled.uy.data()};
  const double* axes[2] = {scalarSet.cx.data(), scalarSet.cy.data()};
  for (std::size_t i = 0; i < F; ++i)
    for (int a = 0; a < 2; ++a) {
      double Jg = 0, Jc = 0;
      for (std::size_t q = 0; q < QS; ++q) {
        Jg += axes[a][q] * gauss.g[q * F + i];
        Jc += axes[a][q] * coupled.g[q * F + i];
      }
      shift.push_back(Jg - Jc);
      predicted.push_back(coupled.scalar.omegaMinus * start[i] * (advanced[a][i] - recorded[a][i]));
    }
  expect(formal::checkAgreement("splitting.flux_velocity_sensitivity",
                                "Trech.Methods.Splitting.flux_velocity_sensitivity", shift, predicted, 1e-16, 1e-10));
}

// Numbers of the first ![...] literal after `-- table <set> <field>` in a Lean file, flattened.
// Accepts integers, negatives and fractions a/b (evaluated as double(a) / double(b)).
std::vector<double> leanTable(const std::string& text, const std::string& set, const std::string& field) {
  const std::string marker = "-- table " + set + " " + field + "\n";
  const std::size_t at = text.find(marker);
  if (at == std::string::npos) return {};
  std::size_t open = text.find("![", at + marker.size());
  if (open == std::string::npos) return {};
  int depth = 0;
  std::size_t end = open;
  for (std::size_t i = open; i < text.size(); ++i) {
    if (text[i] == '[') ++depth;
    if (text[i] == ']' && --depth == 0) { end = i; break; }
  }
  std::vector<double> out;
  std::string token;
  auto flush = [&] {
    if (token.empty()) return;
    const std::size_t slash = token.find('/');
    out.push_back(slash == std::string::npos ? std::stod(token)
                                             : std::stod(token.substr(0, slash)) / std::stod(token.substr(slash + 1)));
    token.clear();
  };
  for (std::size_t i = open; i <= end; ++i) {
    const char ch = text[i];
    if (std::isdigit(static_cast<unsigned char>(ch)) || ch == '-' || ch == '/' || ch == '.') token += ch;
    else flush();
  }
  return out;
}

void velocitySetPairs() {
  // Trech.Methods.VelocitySets: the engine's tables (src/core/LatticeContinuum.cpp) must equal the
  // tables proved to have the lattice moments, read from the Lean file itself, so the moment
  // hypotheses of the lattice laws are theorems about the tables the kernel runs.
  std::ifstream in(std::string(TRECH_SOURCE_DIR) + "/formal/Trech/Methods/VelocitySets.lean");
  std::stringstream buffer;
  buffer << in.rdbuf();
  const std::string text = buffer.str();
  struct Case { const char* name; const char* theorem; int d; const char* check; };
  const Case cases[] = {{"D2Q9", "d2q9", 2, "velocity_sets.D2Q9.table"},
                        {"D3Q19", "d3q19", 3, "velocity_sets.D3Q19.table"},
                        {"D2Q5", "d2q5", 2, "velocity_sets.D2Q5.table"},
                        {"D3Q7", "d3q7", 3, "velocity_sets.D3Q7.table"}};
  for (const auto& c : cases) {
    const auto& set = trech::lattice::velocitySet(c.name);
    const std::vector<double> lc = leanTable(text, c.name, "c"), lw = leanTable(text, c.name, "w"),
                              lo = leanTable(text, c.name, "opp");
    const std::size_t q = set.q();
    // The sound speed is the third argument of `theorem <name> : LatticeSet w c (cs2) ...`.
    double cs2 = std::numeric_limits<double>::quiet_NaN();
    const std::string head = std::string("theorem ") + c.theorem + " : LatticeSet ";
    const std::size_t at = text.find(head);
    if (at != std::string::npos) {
      const std::size_t open = text.find('(', at), close = text.find(')', open);
      cs2 = leanTable("-- table x y\n![" + text.substr(open + 1, close - open - 1) + "]", "x", "y").at(0);
    }
    std::vector<double> diff;
    const bool shaped = lc.size() == q * static_cast<std::size_t>(c.d) && lw.size() == q && lo.size() == q;
    diff.push_back(shaped && set.dimensions == c.d ? 0.0 : 1.0);
    diff.push_back(cs2 == set.cs2 ? 0.0 : 1.0);
    if (shaped)
      for (std::size_t k = 0; k < q; ++k) {
        const double axis[3] = {set.cx[k], set.cy[k], set.cz[k]};
        for (int a = 0; a < 3; ++a) {
          const double lean = a < c.d ? lc[k * static_cast<std::size_t>(c.d) + static_cast<std::size_t>(a)] : 0.0;
          diff.push_back(axis[a] == lean ? 0.0 : 1.0);
        }
        diff.push_back(set.w[k] == lw[k] ? 0.0 : 1.0);
        diff.push_back(static_cast<double>(set.opp[k]) == lo[k] ? 0.0 : 1.0);
      }
    expect(formal::checkAgreement(c.check,
                                  std::string("Trech.Methods.VelocitySets.") + c.theorem, diff,
                                  std::vector<double>(diff.size(), 0.0), 0.0, 0.0));
  }
  // d3q7_not_third: the engine's own moment check rejects D3Q7 at the flow sets' cs2 = 1/3.
  const auto& d3q7 = trech::lattice::velocitySet("D3Q7");
  expect(formal::checkVelocityMoments("velocity_sets.D3Q7.wrong_cs2_negative_control",
                                      "Trech.Methods.VelocitySets.d3q7_not_third", d3q7.q(), d3q7.cx.data(),
                                      d3q7.cy.data(), d3q7.cz.data(), d3q7.w.data(), 1.0 / 3, 3, 1e-15),
         false);
}

void ratePairs() {
  // Trech.Methods.Rates on the classic Lattice constructor: every TRT rate it builds lies in
  // (0, 2), the flow pair keeps its magic product, the default scalar magic gives omega+ = 1, and
  // the diffusivity is recovered as cs2 (1/omega- - 1/2). Where doubles break the real-valued
  // statement (D/cs2 below ~5.5e-17, or an overflowing Lambda / (tau - 1/2)) the constructor refuses.
  auto build = [](double tau, double flowMagic, double D, double scalarMagic) {
    trech::lattice::LatticeSpec spec;
    spec.shape = {4, 4, 1};
    spec.periodic = {true, true, true};
    spec.flowLattice = "D2Q9";
    spec.scalarLattice = "D2Q5";
    spec.tau = tau;
    spec.flowMagic = flowMagic;
    spec.diffusivity = D;
    spec.scalarMagic = scalarMagic;
    return trech::lattice::Lattice(spec);
  };
  const double cs2 = trech::lattice::velocitySet("D2Q5").cs2;
  const double taus[] = {0.5 + 1e-6, 0.51, 0.6, 1.0, 2.0, 5.0};
  const double magics[] = {1e-4, 3.0 / 16, 0.25, 10.0};
  const double Ds[] = {1e-12, 1e-3, 0.1, 1.0, 10.0};
  const double scalarMagics[] = {-1.0, 0.25, 2.0};
  std::vector<double> outside, product, lambda, plusDefault, recovered, declared;
  double smallDrift = 0;
  std::size_t built = 0;
  for (double tau : taus)
    for (double magic : magics)
      for (double D : Ds)
        for (double sm : scalarMagics) {
          const auto r = build(tau, magic, D, sm).relaxationRates();
          ++built;
          for (double w : {r.flowPlus, r.flowMinus, r.scalarPlus, r.scalarMinus}) outside.push_back(w > 0 && w < 2 ? 0.0 : 1.0);
          product.push_back((1.0 / r.flowPlus - 0.5) * (1.0 / r.flowMinus - 0.5));
          lambda.push_back(magic);
          if (sm < 0) plusDefault.push_back(r.scalarPlus);
          const double back = cs2 * (1.0 / r.scalarMinus - 0.5);
          if (D >= 1e-3) { recovered.push_back(back); declared.push_back(D); }
          else smallDrift = std::max(smallDrift, std::abs(back - D) / D);
        }
  std::printf("rates: %zu lattices built\n", built);
  expect(formal::checkAgreement("rates.within_zero_two", "Trech.Methods.Rates.scalar_rates", outside,
                                std::vector<double>(outside.size(), 0.0), 0.0, 0.0));
  expect(formal::checkAgreement("rates.magic_product", "Trech.Methods.Rates.magic_product", product, lambda, 0.0,
                                1e-9));
  expect(formal::checkAgreement("rates.default_scalar_plus", "Trech.Methods.Rates.default_scalar_plus", plusDefault,
                                std::vector<double>(plusDefault.size(), 1.0), 0.0, 0.0));
  expect(formal::checkAgreement("rates.diffusivity_roundtrip", "Trech.Methods.Rates.diffusivity_roundtrip", recovered,
                                declared, 0.0, 1e-13));
  std::printf("rates: D = 1e-12 recovered within %.2e relative (doubles near tau- = 1/2)\n", smallDrift);

  // Refusals where doubles leave (0, 2): D/cs2 below the spacing of doubles at 1/2, and a magic so
  // large that Lambda / (tau - 1/2) overflows. Unguarded, the default scalar magic is 0/0.
  std::vector<double> refused;
  for (const auto& args : std::vector<std::array<double, 4>>{{1.0, 3.0 / 16, 1e-18, -1.0}, {0.5 + 1e-6, 1e308, 0.1, -1.0}}) {
    bool threw = false;
    try {
      build(args[0], args[1], args[2], args[3]);
    } catch (const std::invalid_argument&) {
      threw = true;
    }
    refused.push_back(threw ? 0.0 : 1.0);
  }
  expect(formal::checkAgreement("rates.refuses_outside", "Trech.Methods.Rates.rate_of_tau", refused,
                                std::vector<double>(refused.size(), 0.0), 0.0, 0.0));
  const double tauMinus = 0.5 + 1e-18 / cs2;
  const double unguarded = 1.0 / (0.5 + (0.5 * (tauMinus - 0.5)) / (tauMinus - 0.5));
  expect(formal::checkAgreement("rates.rounded_tau_negative_control", "Trech.Methods.Rates.default_scalar_plus",
                                {unguarded}, {1.0}, 0.0, 0.0),
         false);
}

void timestepPairs() {
  // Trech.Methods.Timestep on the registered lattice field methods: build lattice_convective and
  // lattice_conductive on a 48 x 48 x 96 mm box over a grid of viscosity, diffusivity, gravity
  // and conductive tau, and check the dt_s, tau and lattice diffusivity their summaries report.
  auto entry = [](const std::string& name) -> const trech::ml::FieldMethodEntry& {
    for (const auto& e : trech::ml::fieldMethodRegistry())
      if (e.name == name) return e;
    throw std::runtime_error("no field method " + name);
  };
  auto system = [](double nu, double kappa, double g, double conductiveTau) {
    trech::ml::FieldSystem sys;
    sys.region.shape = "box";
    sys.region.sizeMm = {48, 48, 96};
    sys.cellMin = {{0, 0, 0}};
    sys.cellMax = {{48, 48, 96}};
    sys.properties.kinematicViscosityM2S = nu;
    sys.properties.diffusivityM2S = kappa;
    sys.properties.expansionPerUnit = 2e-4;
    sys.properties.bodyAccelerationM2S = {0, 0, g};
    sys.initial = {0.0};
    sys.options.cellMm = 6.0;
    sys.options.conductiveTau = conductiveTau;
    sys.span = 1.0;
    sys.links.resize(1);
    sys.volumeMm3 = {48.0 * 48 * 96};
    sys.exposedFraction = {1.0};
    return sys;
  };
  const trech::ml::FieldEvolutionInput first;
  const double dx = 6e-3, M = 0.15, cs = std::sqrt(1.0 / 3.0);
  std::vector<double> range, mach, prandtl, ratio, viscousTau, assumedTwo, constantTwo;
  std::size_t viscous = 0, machLimited = 0;
  for (double nu : {1e-7, 1e-6, 1e-4})
    for (double kappa : {1e-7, 1.4e-7, 1e-5})
      for (double g : {0.0, -9.81}) {
        const auto sys = system(nu, kappa, g, 1.0);
        auto method = entry("lattice_convective").make();
        const std::string reason = method->build(sys, first);
        if (!reason.empty()) {
          std::fprintf(stderr, "timestepPairs: lattice_convective refused: %s\n", reason.c_str());
          ++failures;
          continue;
        }
        const auto info = method->summary()["lattice"];
        const double dt = info["dt_s"], tau = info["tau"], D = info["scalar_diffusivity_lattice"],
                     U = info["free_fall_velocity_m_s"];
        range.push_back(tau > 0.5 && tau <= 2.0 + 1e-15 ? 0.0 : 1.0);
        mach.push_back(U * dt / dx <= M * cs * (1 + 1e-14) ? 0.0 : 1.0);
        prandtl.push_back(D / ((tau - 0.5) / 3.0));
        ratio.push_back(kappa / nu);
        if (U > 0 && dt < 0.5 * dx * dx / nu) ++machLimited;
        else { ++viscous; viscousTau.push_back(tau); }
        assumedTwo.push_back(tau);
        constantTwo.push_back(2.0);
      }
  std::printf("timestep: %zu viscous-limited and %zu Mach-limited convective lattices\n", viscous, machLimited);
  expect(formal::checkAgreement("timestep.flow_tau_range", "Trech.Methods.Timestep.flow_tau_range", range,
                                std::vector<double>(range.size(), 0.0), 0.0, 0.0));
  expect(formal::checkAgreement("timestep.flow_tau_viscous", "Trech.Methods.Timestep.flow_tau_viscous", viscousTau,
                                std::vector<double>(viscousTau.size(), 2.0), 0.0, 1e-15));
  expect(formal::checkAgreement("timestep.mach_bound", "Trech.Methods.Timestep.mach_bound", mach,
                                std::vector<double>(mach.size(), 0.0), 0.0, 0.0));
  expect(formal::checkAgreement("timestep.prandtl_kept", "Trech.Methods.Timestep.prandtl_kept", prandtl, ratio, 0.0,
                                1e-12));
  // Negative control: tau = 2 holds only where the viscous bound chose dt.
  expect(formal::checkAgreement("timestep.always_two_negative_control", "Trech.Methods.Timestep.flow_tau_viscous",
                                assumedTwo, constantTwo, 0.0, 1e-15),
         false);

  std::vector<double> tauBack, tauDeclared, dBack, dLattice;
  for (double tc : {0.51, 1.0, 3.0})
    for (double kappa : {1e-7, 1.4e-7, 1e-5}) {
      const auto sys = system(1e-6, kappa, -9.81, tc);
      auto method = entry("lattice_conductive").make();
      const std::string reason = method->build(sys, first);
      if (!reason.empty()) {
        std::fprintf(stderr, "timestepPairs: lattice_conductive refused: %s\n", reason.c_str());
        ++failures;
        continue;
      }
      const auto info = method->summary()["lattice"];
      const double dt = info["dt_s"], D = info["scalar_diffusivity_lattice"];
      tauBack.push_back(0.5 + D / trech::lattice::velocitySet("D3Q7").cs2);
      tauDeclared.push_back(tc);
      dBack.push_back(kappa * dt / (dx * dx));
      dLattice.push_back(D);
    }
  expect(formal::checkAgreement("timestep.conductive_tau", "Trech.Methods.Timestep.conductive_tau", tauBack,
                                tauDeclared, 0.0, 1e-15));
  expect(formal::checkAgreement("timestep.conductive_roundtrip", "Trech.Methods.Timestep.conductive_roundtrip", dBack,
                                dLattice, 0.0, 1e-14));
}

void projectionPairs() {
  using namespace trech::ml;
  const auto& registry = fieldMethodRegistry();
  const auto entry = std::find_if(registry.begin(), registry.end(), [](const auto& candidate) {
    return candidate.name == "lattice_conductive";
  });
  if (entry == registry.end()) throw std::runtime_error("no lattice_conductive field method");

  for (const double split : {1.0, 1.5}) {
    FieldSystem system;
    system.region.sizeMm = {3, 1, 1};
    system.cellMin = {{0, 0, 0}, {split, 0, 0}};
    system.cellMax = {{split, 1, 1}, {3, 1, 1}};
    system.initial = {12, 12};
    system.offset = 12;
    system.options.cellMm = 1.0;
    system.properties.diffusivityM2S = 1e-6;
    const FieldEvolutionInput input;
    const std::vector<double> context;
    const FieldCall call{input, 0, system.initial, context};
    auto method = entry->make();
    const auto reason = method->build(system, input);
    if (!reason.empty()) throw std::runtime_error(reason);
    const auto initial = method->prediction();
    method->observe(call, initial);
    expect(formal::checkAgreement("projection.matched_noop", "Trech.Methods.Projection.correction_zero",
                                  method->prediction(), initial, 0.0, 0.0));

    const std::vector<double> reference{initial[0] + 2.0, initial[1]};
    method->observe(call, reference);
    if (split == 1.0) {
      expect(formal::checkAgreement("projection.aligned_exact", "Trech.Methods.Projection.nudgedMean_eq_reference",
                                    method->prediction(), reference, 4e-15, 0.0));
    } else {
      // The three lattice cells receive corrections 2, 1, 0. The output weights on
      // each shared half cell are 1/3, so both field cells retain a residual of 1/3.
      expect(formal::checkAgreement("projection.overlap_blend", "Trech.Methods.Projection.project_add",
                                    method->prediction(), {initial[0] + 5.0 / 3.0, initial[1] + 1.0 / 3.0},
                                    4e-15, 0.0));
      expect(formal::checkAgreement("projection.overlap_negative_control", "Trech.Methods.Projection.overlap_can_miss",
                                    method->prediction(), reference, 4e-15, 0.0), false);
      const auto blended = method->prediction();
      const double missing = std::numeric_limits<double>::quiet_NaN();
      method->observe(call, {blended[0] + 2.0, missing});
      expect(formal::checkAgreement("projection.missing_reference", "Trech.Methods.Projection.project_add",
                                    method->prediction(), {blended[0] + 2.0, blended[1] + 2.0 / 3.0},
                                    4e-15, 0.0));
    }
  }
}

// Trech.Methods.ShallowWater on the shallow-water kernel (src/core/ShallowWater.cpp): its table is
// the Lean D2Q9 table, its equilibrium has the proved moments on random states, and one step of a
// uniform state adds a force's momentum and a source's depth exactly; a nudge keeps the velocity
// and a time rescale the depth; the rest populations are non-negative at the wave-Courant bound.
void shallowWaterPairs() {
  namespace sw = trech::lattice;
  std::ifstream in(std::string(TRECH_SOURCE_DIR) + "/formal/Trech/Methods/VelocitySets.lean");
  std::stringstream buffer;
  buffer << in.rdbuf();
  const std::vector<double> lc = leanTable(buffer.str(), "D2Q9", "c"), lw = leanTable(buffer.str(), "D2Q9", "w");
  std::vector<double> diff;
  diff.push_back(lc.size() == 18 && lw.size() == 9 ? 0.0 : 1.0);
  if (lc.size() == 18 && lw.size() == 9)
    for (std::size_t k = 0; k < 9; ++k) {
      diff.push_back(sw::kShallowCx[k] == lc[2 * k] && sw::kShallowCy[k] == lc[2 * k + 1] ? 0.0 : 1.0);
      diff.push_back(sw::kShallowWeight[k] == lw[k] ? 0.0 : 1.0);
    }
  expect(formal::checkAgreement("shallow_water.table", "Trech.Methods.ShallowWater.feq_depth", diff,
                                std::vector<double>(diff.size(), 0.0), 0.0, 0.0));

  // Moments of the engine's equilibrium against the closed forms of the Lean theorems.
  std::mt19937_64 rng(20261205);
  std::uniform_real_distribution<double> depth(0.1, 20.0), speed(-0.2, 0.2), gravity(0.0, 0.05);
  std::vector<double> got, want;
  for (int s = 0; s < 200; ++s) {
    const double h = depth(rng), ux = speed(rng), uy = speed(rng), g = gravity(rng);
    double f[9];
    sw::shallowWaterEquilibrium(h, ux, uy, g, f);
    double m[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (int k = 0; k < 9; ++k) {
      const double cx = sw::kShallowCx[k], cy = sw::kShallowCy[k];
      m[0] += f[k]; m[1] += cx * f[k]; m[2] += cy * f[k];
      m[3] += cx * cx * f[k]; m[4] += cy * cy * f[k]; m[5] += cx * cy * f[k];
      m[6] += cx * cx * cx * f[k]; m[7] += cx * cx * cy * f[k];
    }
    const double exact[8] = {h, h * ux, h * uy, g * h * h / 2 + h * ux * ux, g * h * h / 2 + h * uy * uy,
                             h * ux * uy, h * ux, h * uy / 3};
    got.insert(got.end(), m, m + 8);
    want.insert(want.end(), exact, exact + 8);
  }
  expect(formal::checkAgreement("shallow_water.equilibrium_moments", "Trech.Methods.ShallowWater.feq_third_xxx", got, want,
                                1e-13, 1e-13));

  // One step of a uniform resting state in a free-slip box: the centre node's momentum gains the
  // force density h a (force_moment_x) and its depth the constant source (source_depth), with no
  // source momentum (source_momentum_x).
  const double H = 6.0, ax = 3e-4, ay = -1e-4, k = 2e-3;
  sw::ShallowWaterSpec spec;
  spec.nx = spec.ny = 9; spec.freeSlipBox = true; spec.gravity = 0.02; spec.tau = 0.8;
  spec.initialDepth = [H](int, int) { return H; };
  {
    auto forced = spec;
    forced.acceleration = {ax, ay};
    sw::ShallowWater w(forced);
    w.advance(1);
    const int c = w.at(4, 4);
    const double h = w.depth()[static_cast<std::size_t>(c)];
    expect(formal::checkAgreement("shallow_water.force_step", "Trech.Methods.ShallowWater.force_moment_x",
                                  {h, h * w.ux()[static_cast<std::size_t>(c)], h * w.uy()[static_cast<std::size_t>(c)]},
                                  {H, H * ax, H * ay}, 1e-15, 1e-13));
  }
  {
    sw::ShallowWater w(spec);
    for (auto& v : w.constant()) v = k;
    w.advance(1);
    std::vector<double> state;
    for (std::size_t n = 0; n < w.count(); ++n) { state.push_back(w.depth()[n] - H); state.push_back(w.ux()[n]); state.push_back(w.uy()[n]); }
    std::vector<double> exact;
    for (std::size_t n = 0; n < w.count(); ++n) { exact.push_back(k); exact.push_back(0.0); exact.push_back(0.0); }
    expect(formal::checkAgreement("shallow_water.source_step", "Trech.Methods.ShallowWater.source_momentum_x", state, exact,
                                  1e-15, 1e-12));
  }
  // A moving state: a nudge adds its depth and keeps each velocity (nudge_depth, nudge_momentum_x);
  // velocities are recomputed as sum(e f) / h, which cancels populations of order g h^2 against a
  // momentum 10^3 times smaller, hence the absolute floor;
  // a rescale keeps each depth and scales the lattice velocity by r (rescale_depth,
  // rescale_momentum_x).
  {
    auto moving = spec;
    moving.initialDepth = [H](int x, int y) { return H + 0.3 * std::sin(0.7 * x) * std::cos(0.4 * y); };
    sw::ShallowWater w(moving);
    w.advance(5);
    const auto h0 = w.depth(), ux0 = w.ux(), uy0 = w.uy();
    std::vector<double> delta(w.count());
    for (std::size_t n = 0; n < delta.size(); ++n) delta[n] = 0.01 * std::cos(static_cast<double>(n));
    w.nudgeDepth(delta);
    std::vector<double> a, b;
    for (std::size_t n = 0; n < w.count(); ++n) {
      a.push_back(w.depth()[n] - h0[n]); b.push_back(delta[n]);
      a.push_back(w.ux()[n]); b.push_back(ux0[n]);
      a.push_back(w.uy()[n]); b.push_back(uy0[n]);
    }
    expect(formal::checkAgreement("shallow_water.nudge", "Trech.Methods.ShallowWater.nudge_momentum_x", a, b, 1e-13, 1e-12));
    const double r = 0.7;
    const auto h1 = w.depth(), ux1 = w.ux(), uy1 = w.uy();
    w.rescaleTime(r, spec.gravity * r * r, 0.5 + (spec.tau - 0.5) * r, {0.0, 0.0});
    a.clear(); b.clear();
    for (std::size_t n = 0; n < w.count(); ++n) {
      a.push_back(w.depth()[n]); b.push_back(h1[n]);
      a.push_back(w.ux()[n]); b.push_back(r * ux1[n]);
      a.push_back(w.uy()[n]); b.push_back(r * uy1[n]);
    }
    expect(formal::checkAgreement("shallow_water.rescale", "Trech.Methods.ShallowWater.rescale_momentum_x", a, b, 1e-13, 1e-12));
  }
  // rest_nonneg at g h = 1 (wave_courant 1, the option's bound) and the negative control at 1.3.
  for (const auto& [gh, check, pass] : std::vector<std::tuple<double, const char*, bool>>{
           {1.0, "shallow_water.rest_nonneg", true}, {1.3, "shallow_water.rest_negative_control", false}}) {
    double f[9];
    sw::shallowWaterEquilibrium(4.0, 0.0, 0.0, gh / 4.0, f);
    expect(formal::checkWithinBounds(check, pass ? "Trech.Methods.ShallowWater.rest_nonneg" : "",
                                     std::vector<double>(f, f + 9), std::vector<double>(9, 0.0),
                                     std::vector<double>(9, 1e300), 0.0),
           pass);
  }
}


// Trech.Methods.NeighbourSet on the registered neighbour_set_operator, driven directly with a
// restored law that uses all four pair functions (weights 5, 3, -2, 1; drives 0). On an
// irregular four-cell network with symmetric conductances the volume-weighted increments of a
// closed field cancel; swapping two equal cells' values negates the increment; a relaxing cell
// (phi < 1 on its own pooled terms) breaks the total.
void neighbourSetPairs() {
  using namespace trech::ml;
  const auto& registry = fieldMethodRegistry();
  const auto entry = std::find_if(registry.begin(), registry.end(), [](const auto& candidate) {
    return candidate.name == "neighbour_set_operator";
  });
  if (entry == registry.end()) throw std::runtime_error("no neighbour_set_operator field method");
  const std::size_t P = 6;
  std::vector<double> gram(P * P, 0.0), moment(P, 0.0);
  for (std::size_t k = 0; k < P; ++k) gram[k * P + k] = 1.0;
  const double w[4] = {5.0, 3.0, -2.0, 1.0};
  double sq = 1e-6;
  for (std::size_t k = 0; k < 4; ++k) { moment[k] = w[k]; sq += w[k] * w[k]; }
  nlohmann::json lo = nlohmann::json::array(), hi = nlohmann::json::array();
  for (std::size_t k = 0; k < P; ++k) { lo.push_back(-1e9); hi.push_back(1e9); }
  const nlohmann::json law = {{"format", "trech_neighbour_set_operator_v1"},
                              {"features", {"difference", "difference_x_level", "difference_x_level_sq",
                                            "difference_x_abs_difference", "exchange_drive", "load_drive"}},
                              {"gram", gram}, {"moment", moment}, {"target_sq", sq}, {"rows", 100},
                              {"lo", lo}, {"hi", hi}};
  // Increments (field units) of one call over 1 s; `rate` relaxes cells toward their own value.
  auto increments = [&](const std::vector<std::vector<FieldSystem::Link>>& links, const std::vector<double>& volume,
                        const std::vector<double>& state, const std::vector<double>& rate) {
    FieldSystem sys;
    sys.region.sizeMm = {10, 10, 10};
    for (std::size_t c = 0; c < state.size(); ++c) { sys.cellMin.push_back({0, 0, 0}); sys.cellMax.push_back({1, 1, 1}); }
    sys.initial = state;
    sys.options.minElements = 16;
    sys.offset = 0.25; sys.span = 2.0;
    sys.links = links;
    sys.volumeMm3 = volume;
    sys.exposedFraction.assign(state.size(), 0.5);
    sys.contextNames = FieldEvolution::contextNames();
    auto method = entry->make();
    const FieldEvolutionInput first;
    if (!method->build(sys, first).empty()) throw std::runtime_error("neighbour_set_operator refused a network");
    method->restoreState(law, true);
    FieldEvolutionInput in;
    in.timeS = 1.0;
    in.rate = rate;
    in.target = state;  // relaxing toward its own value: no exchange drive, only the phi damping
    const std::vector<double> context(state.size() * sys.contextNames.size(), 0.0);
    method->advance(FieldCall{in, 0.0, state, context});
    auto field = method->prediction();
    if (method->report().at("bounded_share").get<double>() != 0.0) throw std::runtime_error("neighbour set: bound acted");
    for (std::size_t c = 0; c < field.size(); ++c) field[c] -= state[c];
    return field;
  };
  const std::vector<std::vector<FieldSystem::Link>> network = {
      {{1, 7.0}, {2, 1.25}}, {{0, 7.0}, {2, 3.5}}, {{1, 3.5}, {0, 1.25}, {3, 9.0}}, {{2, 9.0}}};
  const std::vector<double> volume = {800, 1200, 500, 2000}, state = {0.9, -0.3, 0.55, 0.1};
  auto relativeTotal = [&](const std::vector<double>& delta) {
    double total = 0, moved = 0;
    for (std::size_t c = 0; c < delta.size(); ++c) { total += volume[c] * delta[c]; moved += volume[c] * std::abs(delta[c]); }
    return total / moved;
  };
  const auto closed = increments(network, volume, state, {});
  expect(formal::checkAgreement("neighbour_set.closed_total", "Trech.Methods.NeighbourSet.pooled_flux_total_zero",
                                {relativeTotal(closed)}, {0.0}, 1e-14, 0.0));
  const std::vector<std::vector<FieldSystem::Link>> pair = {{{1, 4.0}}, {{0, 4.0}}};
  const auto forward = increments(pair, {1000, 1000}, {0.8, -0.4}, {});
  const auto swapped = increments(pair, {1000, 1000}, {-0.4, 0.8}, {});
  expect(formal::checkAgreement("neighbour_set.swap_antisymmetric", "Trech.Methods.NeighbourSet.basis_antisymm",
                                {forward[0], forward[1]}, {-swapped[0], -swapped[1]}, 1e-15, 1e-14));
  const auto relaxing = increments(network, volume, state, {0.7, 0.0, 0.0, 0.0});
  expect(formal::checkAgreement("neighbour_set.relaxing_negative_control",
                                "Trech.Methods.NeighbourSet.scaled_can_change_total", {relativeTotal(relaxing)}, {0.0},
                                1e-14, 0.0),
         false);
}

void stopPairs() {
  // Trech.Methods.Stop on the classic advanceLattice: a coupled box driven unstable (strong
  // buoyancy, flow tau 0.51) stops at a nonphysical cell. The stop keeps the populations of the
  // last completed step, counts exactly the completed steps, and a resumed or split advance
  // reproduces it bit for bit. Both lattices stream periodically on 8 x 6.
  const trech::lattice::VelocitySet& flowSet = trech::lattice::velocitySet("D2Q9");
  const trech::lattice::VelocitySet& scalarSet = trech::lattice::velocitySet("D2Q5");
  const int nx = 8, ny = 6;
  const std::size_t F = static_cast<std::size_t>(nx * ny), QF = flowSet.q(), QS = scalarSet.q();
  auto periodic = [&](const trech::lattice::VelocitySet& set) {
    std::vector<int32_t> src(set.q() * F);
    for (std::size_t k = 0; k < set.q(); ++k)
      for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
          const int px = ((x - static_cast<int>(set.cx[k])) % nx + nx) % nx;
          const int py = ((y - static_cast<int>(set.cy[k])) % ny + ny) % ny;
          src[k * F + static_cast<std::size_t>(y * nx + x)] =
              static_cast<int32_t>(k * F + static_cast<std::size_t>(py * nx + px));
        }
    return src;
  };
  const std::vector<int32_t> fSrc = periodic(flowSet), gSrc = periodic(scalarSet);
  std::mt19937_64 rng(0x570F5709u);
  std::uniform_real_distribution<double> unit(0.0, 1.0);
  std::vector<double> f0(QF * F), g0(QS * F);
  for (std::size_t i = 0; i < F; ++i) {
    for (std::size_t q = 0; q < QF; ++q) f0[q * F + i] = flowSet.w[q] * (1.0 + 0.2 * (unit(rng) - 0.5));
    const double v = 0.5 + unit(rng);
    for (std::size_t q = 0; q < QS; ++q) g0[q * F + i] = scalarSet.w[q] * v;
  }
  trech::LatticeCoupling coupling;
  coupling.axis = 1;
  coupling.coefficient = 0.05;
  coupling.meanReference = true;
  struct Box {
    std::vector<double> f, post, rho, ux, uy, uz, g, gPost, value;
    trech::LatticeFlowView flow;
    trech::LatticeScalarView scalar;
  };
  auto make = [&](Box& b) {
    b.f = f0; b.post.resize(f0.size()); b.rho.resize(F); b.ux.resize(F); b.uy.resize(F); b.uz.resize(F);
    b.g = g0; b.gPost.resize(g0.size()); b.value.resize(F);
    b.flow.set = {QF, flowSet.cx.data(), flowSet.cy.data(), flowSet.cz.data(), flowSet.w.data(),
                  flowSet.opp.data(), flowSet.cs2};
    b.flow.cells = F;
    b.flow.omegaPlus = 1.0 / 0.51;
    b.flow.omegaMinus = 1.0 / (0.5 + 0.1875 / 0.01);
    b.flow.f = b.f.data(); b.flow.post = b.post.data(); b.flow.src = fSrc.data();
    b.flow.rho = b.rho.data(); b.flow.ux = b.ux.data(); b.flow.uy = b.uy.data(); b.flow.uz = b.uz.data();
    b.scalar.set = {QS, scalarSet.cx.data(), scalarSet.cy.data(), scalarSet.cz.data(), scalarSet.w.data(),
                    scalarSet.opp.data(), scalarSet.cs2};
    b.scalar.cells = F;
    b.scalar.omegaPlus = 1.0 / 0.8;
    b.scalar.omegaMinus = 1.0 / (0.5 + 0.25 / 0.3);
    b.scalar.g = b.g.data(); b.scalar.post = b.gPost.data(); b.scalar.src = gSrc.data();
    b.scalar.value = b.value.data();
  };
  auto advance = [&](Box& b, std::uint64_t n) { return trech::advanceLattice(b.flow, &b.scalar, coupling, n); };
  // 1 where two arrays differ bit for bit (NaN and infinity included), else 0.
  auto bitDiff = [](const std::vector<double>& a, const std::vector<double>& b) {
    std::vector<double> d(a.size(), 1.0);
    if (a.size() != b.size()) return d;
    for (std::size_t i = 0; i < a.size(); ++i) d[i] = std::memcmp(&a[i], &b[i], sizeof(double)) == 0 ? 0.0 : 1.0;
    return d;
  };
  auto state = [](const Box& b) {
    std::vector<double> s = b.f;
    s.insert(s.end(), b.g.begin(), b.g.end());
    return s;
  };
  auto scratch = [](const Box& b) {
    std::vector<double> s = b.rho;
    s.insert(s.end(), b.ux.begin(), b.ux.end());
    s.insert(s.end(), b.uy.begin(), b.uy.end());
    return s;
  };

  const std::uint64_t budget = 5000;
  Box stopped, replay, split;
  make(stopped); make(replay); make(split);
  const auto rs = advance(stopped, budget);
  const std::uint64_t k = rs.steps;
  if (!rs.nonphysical || k == 0 || k >= budget) {
    std::fprintf(stderr, "stopPairs: expected a stop inside the budget, got %llu steps (nonphysical %d)\n",
                 static_cast<unsigned long long>(k), rs.nonphysical ? 1 : 0);
    ++failures;
    return;
  }
  std::printf("stop: nonphysical after %llu completed steps of %llu\n", static_cast<unsigned long long>(k),
              static_cast<unsigned long long>(budget));

  // advance_state: a fresh box advanced exactly k steps completes them and holds the stopped
  // box's populations, bit for bit; the peak Mach number covers the same completed steps.
  const auto rr = advance(replay, k);
  std::vector<double> diff = bitDiff(state(stopped), state(replay));
  diff.push_back(rr.steps == k && !rr.nonphysical ? 0.0 : 1.0);
  diff.push_back(rr.maxMach == rs.maxMach ? 0.0 : 1.0);
  const std::vector<double> zero(diff.size(), 0.0);
  expect(formal::checkAgreement("stop.last_completed_state", "Trech.Methods.Stop.advance_state", diff, zero,
                                0.0, 0.0));
  const std::vector<double> replayScratch = scratch(replay), replayState = state(replay);

  // advance_stopped: step k + 1 fails from that state and leaves the populations untouched.
  const auto rn = advance(replay, 1);
  diff = bitDiff(state(replay), replayState);
  diff.push_back(rn.steps == 0 && rn.nonphysical ? 0.0 : 1.0);
  expect(formal::checkAgreement("stop.next_step_fails", "Trech.Methods.Stop.advance_stopped", diff,
                                std::vector<double>(diff.size(), 0.0), 0.0, 0.0));

  // advance_resume_stopped: resuming the stopped box completes nothing and changes nothing.
  const std::vector<double> stoppedState = state(stopped);
  const auto ru = advance(stopped, 7);
  diff = bitDiff(state(stopped), stoppedState);
  diff.push_back(ru.steps == 0 && ru.nonphysical ? 0.0 : 1.0);
  expect(formal::checkAgreement("stop.resume_stopped", "Trech.Methods.Stop.advance_resume_stopped", diff,
                                std::vector<double>(diff.size(), 0.0), 0.0, 0.0));

  // advance_add: k/2 completed steps, then the rest of the budget, is one advance of k steps.
  const auto r1 = advance(split, k / 2);
  const auto r2 = advance(split, budget);
  diff = bitDiff(state(split), stoppedState);
  diff.push_back(r1.steps == k / 2 && !r1.nonphysical ? 0.0 : 1.0);
  diff.push_back(r1.steps + r2.steps == k && r2.nonphysical ? 0.0 : 1.0);
  expect(formal::checkAgreement("stop.split_advance", "Trech.Methods.Stop.advance_add", diff,
                                std::vector<double>(diff.size(), 0.0), 0.0, 0.0));

  // Not part of the law: the failing step overwrites rho/ux/uy of the cells it checked before the
  // bad one, so after a stop those scratch arrays are not the last completed step's (they hold
  // part of the failing collision). Reading them as the last state fails on purpose.
  diff = bitDiff(scratch(stopped), replayScratch);
  std::size_t overwritten = 0;
  for (double d : diff) overwritten += d > 0 ? 1 : 0;
  std::printf("stop: %zu of %zu scratch values overwritten by the failing step\n", overwritten, diff.size());
  expect(formal::checkAgreement("stop.scratch_negative_control", "Trech.Methods.Stop.advance_state", diff,
                                std::vector<double>(diff.size(), 0.0), 0.0, 0.0),
         false);
}

void relaxPairs() {
  // Trech.Methods.Relax on the classic scalar kernel: the per-step source
  // rate * (target - value) + constant, computed from the value at the start of the step.
  const trech::lattice::VelocitySet& set = trech::lattice::velocitySet("D2Q5");
  const std::size_t Q = set.q(), F = 96, total = Q * F;
  std::mt19937_64 rng(0x7E1A5EEDu);
  std::uniform_real_distribution<double> unit(0.0, 1.0);
  struct Cells {
    std::vector<int32_t> src;
    std::vector<double> g, post, value, rate, target, constant;
    trech::LatticeScalarView view;
  };
  auto build = [&](std::vector<int32_t> src, bool withConstant, double rateScale) {
    auto c = std::make_unique<Cells>();
    c->src = std::move(src);
    c->g.resize(total);
    c->post.resize(total);
    c->value.resize(F);
    c->rate.resize(F);
    c->target.resize(F);
    c->constant.assign(F, 0.0);
    for (std::size_t i = 0; i < F; ++i) {
      const double v = 2.0 * unit(rng) - 1.0;
      for (std::size_t q = 0; q < Q; ++q) c->g[q * F + i] = set.w[q] * v * (1.0 + 0.3 * (unit(rng) - 0.5));
      c->rate[i] = rateScale * unit(rng);
      c->target[i] = 4.0 * unit(rng) - 2.0;
      if (withConstant) c->constant[i] = 0.1 * (unit(rng) - 0.5);
    }
    auto& v = c->view;
    v.set = {Q, set.cx.data(), set.cy.data(), set.cz.data(), set.w.data(), set.opp.data(), set.cs2};
    v.cells = F;
    v.omegaPlus = 1.0 / 0.9;
    v.omegaMinus = 1.0 / (0.5 + 0.25 / 0.4);
    v.g = c->g.data();
    v.post = c->post.data();
    v.src = c->src.data();
    v.value = c->value.data();
    v.rate = c->rate.data();
    v.target = c->target.data();
    v.constant = withConstant ? c->constant.data() : nullptr;
    return c;
  };
  auto totals = [&](const Cells& c) {
    std::vector<double> out(F), terms(Q);
    for (std::size_t i = 0; i < F; ++i) {
      for (std::size_t q = 0; q < Q; ++q) terms[q] = c.g[q * F + i];
      out[i] = formal::compensatedSum(terms.data(), Q);
    }
    return out;
  };
  std::vector<int32_t> identity(total);
  std::iota(identity.begin(), identity.end(), 0);  // no streaming: each cell keeps its collision output

  // One step with a constant: the cell's total becomes relaxStep(rate, target, constant, value).
  {
    auto c = build(identity, true, 1.0);
    const std::vector<double> v0 = totals(*c);
    trech::advanceScalarLattice(c->view, nullptr, nullptr, nullptr, 1);
    std::vector<double> expected(F);
    for (std::size_t i = 0; i < F; ++i)
      expected[i] = v0[i] + c->rate[i] * (c->target[i] - v0[i]) + c->constant[i];
    expect(formal::checkAgreement("relax.step", "Trech.Methods.Relax.scalarSource_sum", totals(*c), expected, 1e-15,
                                  1e-14));
  }
  // Many steps without a constant, 0 <= rate <= 1: the closed form (1 - rate)^n, every step
  // between the previous value and the target.
  {
    auto c = build(identity, false, 1.0);
    const std::vector<double> v0 = totals(*c);
    std::vector<double> previous = v0, values, lower, upper, closed, expected;
    for (int n = 1; n <= 60; ++n) {
      trech::advanceScalarLattice(c->view, nullptr, nullptr, nullptr, 1);
      const std::vector<double> now = totals(*c);
      for (std::size_t i = 0; i < F; ++i) {
        values.push_back(now[i]);
        lower.push_back(std::min(previous[i], c->target[i]));
        upper.push_back(std::max(previous[i], c->target[i]));
        closed.push_back(now[i] - c->target[i]);
        expected.push_back(std::pow(1.0 - c->rate[i], n) * (v0[i] - c->target[i]));
      }
      previous = now;
    }
    expect(formal::checkWithinBounds("relax.between", "Trech.Methods.Relax.relaxStep_between", values, lower, upper,
                                     1e-14));
    expect(formal::checkAgreement("relax.iterate", "Trech.Methods.Relax.relaxStep_iterate", closed, expected, 1e-14,
                                  1e-12));
  }
  // Negative control (relaxStep_overshoot_example): rates in (1, 2) pass the target.
  {
    auto c = build(identity, false, 2.0);
    std::vector<double> before = totals(*c);
    trech::advanceScalarLattice(c->view, nullptr, nullptr, nullptr, 1);
    std::vector<double> lower(F), upper(F);
    for (std::size_t i = 0; i < F; ++i) {
      lower[i] = std::min(before[i], c->target[i]);
      upper[i] = std::max(before[i], c->target[i]);
    }
    expect(formal::checkWithinBounds("relax.overshoot_negative_control", "Trech.Methods.Relax.relaxStep_overshoot_example",
                                     totals(*c), lower, upper, 1e-14),
           false);
  }
  // A periodic 12 x 8 box with streaming: each step's total changes by the summed source
  // (sum_relaxStep with stream_sum_eq).
  {
    const int nx = 12, ny = 8;
    std::vector<int32_t> src(total);
    for (std::size_t k = 0; k < Q; ++k)
      for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
          const int px = ((x - static_cast<int>(set.cx[k])) % nx + nx) % nx;
          const int py = ((y - static_cast<int>(set.cy[k])) % ny + ny) % ny;
          src[k * F + static_cast<std::size_t>(y * nx + x)] =
              static_cast<int32_t>(k * F + static_cast<std::size_t>(py * nx + px));
        }
    auto c = build(src, true, 1.0);
    std::vector<double> after, expected;
    for (int n = 0; n < 50; ++n) {
      const std::vector<double> v = totals(*c);
      std::vector<double> terms(F);
      for (std::size_t i = 0; i < F; ++i) terms[i] = v[i] + c->rate[i] * (c->target[i] - v[i]) + c->constant[i];
      expected.push_back(formal::compensatedSum(terms.data(), F));
      trech::advanceScalarLattice(c->view, nullptr, nullptr, nullptr, 1);
      const std::vector<double> now = totals(*c);
      after.push_back(formal::compensatedSum(now.data(), F));
    }
    expect(formal::checkAgreement("relax.box_total", "Trech.Methods.Relax.sum_relaxStep", after, expected, 1e-13,
                                  1e-13));
  }
}

void movingWallPairs() {
  // Trech.Methods.MovingWall on the engine's Lattice (D2Q9, walls built by LatticeContinuum):
  // a wall link returns the cell's opposite population plus rho * 2 w (c . u_w) / cs2.
  const trech::lattice::VelocitySet& set = trech::lattice::velocitySet("D2Q9");
  const int nx = 8, ny = 8;
  auto spec = [&](std::array<bool, 3> periodic, std::function<bool(int, int, int, std::array<double, 3>&)> wall) {
    trech::lattice::LatticeSpec s;
    s.shape = {nx, ny, 1};
    s.periodic = periodic;
    s.flowLattice = "D2Q9";
    s.scalar = false;
    s.tau = 0.8;
    s.wallVelocity = std::move(wall);
    return s;
  };
  expect(formal::checkOddMoments("moving_wall.odd_moments", "Trech.Methods.MovingWall.feq_odd_part", set.q(),
                                 set.cx.data(), set.cy.data(), set.cz.data(), set.w.data(), set.opp.data(), 1e-15));

  // Mass balance per step with a lid moving tangentially and into the fluid: the change of the
  // total is the wall terms summed over the wall links (streamWall_sum), each times its cell's
  // density at the start of the step.
  auto balance = [&](const char* law, const char* negative, double un) {
    auto lid = [un](int, int y, int, std::array<double, 3>& u) {
      if (y != ny) return false;
      u = {0.05, un, 0.0};
      return true;
    };
    trech::lattice::Lattice lattice(spec({false, false, false}, lid));
    const auto& d = lattice.domain();
    std::vector<double> after, expected, unwalled, rho, ux, uy, uz;
    for (int n = 0; n < 200; ++n) {
      lattice.flowMoments(rho, ux, uy, uz);
      const double before = lattice.mass();
      std::vector<double> terms;
      for (std::size_t i = 0; i < d.count(); ++i)
        for (std::size_t q = 0; q < set.q(); ++q) {
          const int wx = d.x[i] - static_cast<int>(set.cx[q]), wy = d.y[i] - static_cast<int>(set.cy[q]);
          std::array<double, 3> u{0, 0, 0};
          if (d.at(wx, wy, 0) >= 0 || !lid(wx, wy, 0, u)) continue;
          terms.push_back(2 * set.w[q] * (set.cx[q] * u[0] + set.cy[q] * u[1]) / set.cs2 * rho[i]);
        }
      if (!lattice.advance(1)) {
        std::fprintf(stderr, "moving-wall box stopped\n");
        ++failures;
        break;
      }
      after.push_back(lattice.mass());
      expected.push_back(before + formal::compensatedSum(terms.data(), terms.size()));
      unwalled.push_back(before);
    }
    if (un == 0.0)
      expect(formal::checkAgreement(law, "Trech.Methods.MovingWall.tangential_wall_no_mass", after, unwalled, 1e-13,
                                    1e-13));
    else
      expect(formal::checkAgreement(law, "Trech.Methods.MovingWall.streamWall_sum", after, expected, 1e-13, 1e-13));
    if (negative)
      expect(formal::checkAgreement(negative, "Trech.Methods.MovingWall.moving_wall_exchanges_example", after,
                                    unwalled, 1e-13, 1e-13),
             false);
  };
  balance("moving_wall.balance", "moving_wall.exchange_negative_control", -0.01);
  // A tangential lid (u_w along the wall): each cell's wall terms cancel, so the box keeps its
  // mass (tangential_wall_no_mass) while the lid drives the flow.
  balance("moving_wall.tangential_no_mass", nullptr, 0.0);

  // Fixed point (wall_fixed): a channel, periodic in x, with both walls moving at U and the fluid
  // at the equilibrium of U stays there.
  const double U = 0.04;
  auto both = [U](int, int y, int, std::array<double, 3>& u) {
    if (y != -1 && y != ny) return false;
    u = {U, 0.0, 0.0};
    return true;
  };
  {
    auto s = spec({true, false, false}, both);
    s.initialFlow = [U](int, int, int) { return std::array<double, 4>{1.0, U, 0.0, 0.0}; };
    trech::lattice::Lattice lattice(s);
    lattice.advance(500);
    std::vector<double> rho, ux, uy, uz;
    lattice.flowMoments(rho, ux, uy, uz);
    std::vector<double> got, want;
    for (std::size_t i = 0; i < rho.size(); ++i) {
      got.insert(got.end(), {rho[i], ux[i], uy[i]});
      want.insert(want.end(), {1.0, U, 0.0});
    }
    expect(formal::checkAgreement("moving_wall.fixed_point", "Trech.Methods.MovingWall.wall_fixed", got, want, 1e-14,
                                  1e-14));
  }
  // Validation (not part of the law): Couette flow, bottom at rest and top at U, settles on the
  // linear profile U (y + 1/2) / ny, the walls sitting half way between nodes.
  {
    auto top = [U](int, int y, int, std::array<double, 3>& u) {
      if (y != ny) return false;
      u = {U, 0.0, 0.0};
      return true;
    };
    trech::lattice::Lattice lattice(spec({true, false, false}, top));
    lattice.advance(20000);
    std::vector<double> rho, ux, uy, uz, want;
    lattice.flowMoments(rho, ux, uy, uz);
    for (std::size_t i = 0; i < ux.size(); ++i) want.push_back(U * (lattice.domain().y[i] + 0.5) / ny);
    expect(formal::checkAgreement("moving_wall.couette_profile", "", ux, want, 1e-12, 1e-10));
  }
}

void advectPairs() {
  // Trech.Methods.Advect on the classic scalarStep: the advected equilibrium carries the flux
  // v u, and the collision relaxes each cell's flux toward it at omegaMinus.
  struct Case {
    const char *name, *moments, *flux, *negative, *rateOne;
  };
  const Case cases[] = {
      {"D2Q5", "advect.D2Q5.velocity_moments", "advect.D2Q5.flux", "advect.D2Q5.no_relaxation_negative_control",
       "advect.D2Q5.rate_one"},
      {"D3Q7", "advect.D3Q7.velocity_moments", "advect.D3Q7.flux", "advect.D3Q7.no_relaxation_negative_control",
       "advect.D3Q7.rate_one"},
  };
  for (const Case& c : cases) {
    const trech::lattice::VelocitySet& set = trech::lattice::velocitySet(c.name);
    const std::size_t Q = set.q(), F = 64, total = Q * F;
    expect(formal::checkVelocityMoments(c.moments, "Trech.Methods.Advect.advEq_moment", Q, set.cx.data(), set.cy.data(),
                                        set.cz.data(), set.w.data(), set.cs2, set.dimensions, 1e-15));
    const double* axes[3] = {set.cx.data(), set.cy.data(), set.cz.data()};
    for (double omegaMinus : {1.0 / (0.5 + 0.25 / 0.35), 1.0}) {
      std::mt19937_64 rng(omegaMinus == 1.0 ? 0xADC0FFEEu : 0xADBEEF01u);
      std::uniform_real_distribution<double> unit(0.0, 1.0);
      std::vector<double> g(total), post(total), value(F), u[3], constant(F);
      for (auto& axis : u) axis.assign(F, 0.0);
      std::vector<int32_t> src(total);
      std::iota(src.begin(), src.end(), 0);
      for (std::size_t i = 0; i < F; ++i) {
        const double v = 0.5 + unit(rng);
        for (std::size_t q = 0; q < Q; ++q) g[q * F + i] = set.w[q] * v * (1.0 + 0.4 * (unit(rng) - 0.5));
        for (int a = 0; a < set.dimensions; ++a) u[a][i] = 0.2 * (unit(rng) - 0.5);
        constant[i] = 0.05 * (unit(rng) - 0.5);  // a source adds no flux (sum w c = 0)
      }
      std::vector<double> J0(3 * F), v0(F);
      for (std::size_t i = 0; i < F; ++i)
        for (std::size_t q = 0; q < Q; ++q) {
          v0[i] += g[q * F + i];
          for (int a = 0; a < 3; ++a) J0[a * F + i] += axes[a][q] * g[q * F + i];
        }
      trech::LatticeScalarView view;
      view.set = {Q, set.cx.data(), set.cy.data(), set.cz.data(), set.w.data(), set.opp.data(), set.cs2};
      view.cells = F;
      view.omegaPlus = 1.0 / 0.9;
      view.omegaMinus = omegaMinus;
      view.g = g.data();
      view.post = post.data();
      view.src = src.data();
      view.value = value.data();
      view.constant = constant.data();
      trech::advanceScalarLattice(view, u[0].data(), u[1].data(), u[2].data(), 1);
      std::vector<double> flux, relaxed, carried;
      for (std::size_t i = 0; i < F; ++i)
        for (int a = 0; a < 3; ++a) {
          double J = 0;
          for (std::size_t q = 0; q < Q; ++q) J += axes[a][q] * g[q * F + i];
          flux.push_back(J);
          relaxed.push_back(J0[a * F + i] - omegaMinus * (J0[a * F + i] - v0[i] * u[a][i]));
          carried.push_back(v0[i] * u[a][i]);
        }
      if (omegaMinus == 1.0) {
        expect(formal::checkAgreement(c.rateOne, "Trech.Methods.Advect.flux_rate_one", flux, carried, 1e-15, 1e-13));
      } else {
        expect(formal::checkAgreement(c.flux, "Trech.Methods.Advect.scalarTRT_flux", flux, relaxed, 1e-15, 1e-13));
        // Negative control: the flux does not jump to v u when omegaMinus != 1 (flux_deviation).
        expect(formal::checkAgreement(c.negative, "Trech.Methods.Advect.flux_deviation", flux, carried, 1e-15, 1e-13),
               false);
      }
    }
  }

  // Galilean drift (flux_total): a periodic 16 x 12 D2Q5 box started at the advected equilibrium
  // of a blob, advected at a uniform velocity for 300 steps, keeps its total flux at u times its
  // total value, so its centre moves exactly u per step.
  const trech::lattice::VelocitySet& set = trech::lattice::velocitySet("D2Q5");
  const int nx = 16, ny = 12;
  const std::size_t Q = set.q(), F = static_cast<std::size_t>(nx * ny), total = Q * F;
  const double U[2] = {0.07, -0.03};
  std::vector<int32_t> src(total);
  for (std::size_t k = 0; k < Q; ++k)
    for (int y = 0; y < ny; ++y)
      for (int x = 0; x < nx; ++x) {
        const int px = ((x - static_cast<int>(set.cx[k])) % nx + nx) % nx;
        const int py = ((y - static_cast<int>(set.cy[k])) % ny + ny) % ny;
        src[k * F + static_cast<std::size_t>(y * nx + x)] = static_cast<int32_t>(k * F + static_cast<std::size_t>(py * nx + px));
      }
  std::vector<double> g(total), post(total), value(F), ux(F, U[0]), uy(F, U[1]), uz(F, 0.0);
  for (int y = 0; y < ny; ++y)
    for (int x = 0; x < nx; ++x) {
      const double dx = x - 7.5, dy = y - 5.5, v = 1.0 + std::exp(-(dx * dx + dy * dy) / 8.0);
      const std::size_t i = static_cast<std::size_t>(y * nx + x);
      for (std::size_t q = 0; q < Q; ++q)
        g[q * F + i] = set.w[q] * v * (1.0 + (set.cx[q] * U[0] + set.cy[q] * U[1]) / set.cs2);
    }
  trech::LatticeScalarView view;
  view.set = {Q, set.cx.data(), set.cy.data(), set.cz.data(), set.w.data(), set.opp.data(), set.cs2};
  view.cells = F;
  view.omegaPlus = 1.0 / 0.8;
  view.omegaMinus = 1.0 / (0.5 + 0.25 / 0.3);
  view.g = g.data();
  view.post = post.data();
  view.src = src.data();
  view.value = value.data();
  auto moment = [&](const double* c) {
    std::vector<double> terms(total);
    for (std::size_t k = 0; k < total; ++k) terms[k] = (c ? c[k / F] : 1.0) * g[k];
    return formal::compensatedSum(terms.data(), total);
  };
  const double mass = moment(nullptr);
  std::vector<double> flux, drift;
  for (int n = 0; n < 300; ++n) {
    trech::advanceScalarLattice(view, ux.data(), uy.data(), uz.data(), 1);
    flux.insert(flux.end(), {moment(set.cx.data()), moment(set.cy.data())});
    drift.insert(drift.end(), {U[0] * mass, U[1] * mass});
  }
  expect(formal::checkAgreement("advect.galilean_drift", "Trech.Methods.Advect.flux_total", flux, drift, 1e-13, 1e-12));
}

void addScalarPairs() {
  // Trech.Methods.AddScalar on the classic Lattice::addScalar: a scalar lattice advected at a
  // non-uniform prescribed velocity for a few steps (so its populations carry a non-equilibrium
  // part), then nudged by random per-cell increments. Its scalar rises by exactly the increment,
  // its flux is kept, its total moves by the summed increments, and two nudges compose.
  struct Case {
    const char *name, *moments, *value, *flux, *total, *negative, *compose;
    std::array<int, 3> shape;
  };
  const Case cases[] = {
      {"D2Q5", "addscalar.D2Q5.velocity_moments", "addscalar.D2Q5.value", "addscalar.D2Q5.flux", "addscalar.D2Q5.total",
       "addscalar.D2Q5.equilibrium_rebuild_negative_control", "addscalar.D2Q5.compose", {12, 10, 1}},
      {"D3Q7", "addscalar.D3Q7.velocity_moments", "addscalar.D3Q7.value", "addscalar.D3Q7.flux", "addscalar.D3Q7.total",
       "addscalar.D3Q7.equilibrium_rebuild_negative_control", "addscalar.D3Q7.compose", {6, 5, 4}},
  };
  for (const Case& c : cases) {
    const trech::lattice::VelocitySet& set = trech::lattice::velocitySet(c.name);
    expect(formal::checkVelocityMoments(c.moments, "Trech.Methods.AddScalar.addScalar_flux", set.q(), set.cx.data(),
                                        set.cy.data(), set.cz.data(), set.w.data(), set.cs2, set.dimensions, 1e-15));
    auto build = [&] {
      trech::lattice::LatticeSpec spec;
      spec.shape = c.shape;
      spec.periodic = {true, true, true};
      spec.flow = false;
      spec.scalarLattice = c.name;
      spec.diffusivity = 0.04;
      spec.initialScalar = [](int x, int y, int z) { return 1.0 + 0.3 * std::sin(0.7 * x + 0.2 * z) + 0.1 * y; };
      trech::lattice::Lattice lattice(spec);
      const auto& d = lattice.domain();
      const std::size_t F = d.count();
      lattice.advectionX().assign(F, 0.0);
      lattice.advectionY().assign(F, 0.0);
      lattice.advectionZ().assign(F, 0.0);
      for (std::size_t i = 0; i < F; ++i) {
        lattice.advectionX()[i] = 0.06 * std::cos(0.5 * static_cast<double>(i));
        lattice.advectionY()[i] = -0.04 + 0.01 * static_cast<double>(i % 3);
        if (set.dimensions == 3) lattice.advectionZ()[i] = 0.03 * std::sin(0.3 * static_cast<double>(i));
      }
      if (!lattice.advance(7)) throw std::runtime_error("addScalarPairs: the lattice stopped");
      return lattice;
    };
    auto lattice = build();
    const std::size_t F = lattice.domain().count();
    const std::vector<double> v0 = lattice.scalarValues();
    const double total0 = lattice.scalarTotal();
    std::vector<double> jx0, jy0, jz0;
    lattice.scalarFlux(jx0, jy0, jz0);
    std::mt19937_64 rng(0xADD5CA1Au);
    std::uniform_real_distribution<double> unit(-0.5, 0.5);
    std::vector<double> d1(F), d2(F), both(F), shifted(F);
    double sum = 0;
    for (std::size_t i = 0; i < F; ++i) {
      d1[i] = 0.2 * unit(rng); d2[i] = 0.1 * unit(rng); both[i] = d1[i] + d2[i];
      shifted[i] = v0[i] + d1[i];
      sum += d1[i];
    }
    lattice.addScalar(d1);
    const std::vector<double> v1 = lattice.scalarValues();
    std::vector<double> jx1, jy1, jz1;
    lattice.scalarFlux(jx1, jy1, jz1);
    expect(formal::checkAgreement(c.value, "Trech.Methods.AddScalar.addScalar_value", v1, shifted, 1e-15, 1e-13));
    std::vector<double> flux0, flux1, rebuilt;
    for (std::size_t i = 0; i < F; ++i) {
      flux0.insert(flux0.end(), {jx0[i], jy0[i], jz0[i]});
      flux1.insert(flux1.end(), {jx1[i], jy1[i], jz1[i]});
      // What rebuilding the populations as the advected equilibrium of the new value would give.
      rebuilt.insert(rebuilt.end(), {shifted[i] * lattice.advectionX()[i], shifted[i] * lattice.advectionY()[i],
                                     shifted[i] * lattice.advectionZ()[i]});
    }
    expect(formal::checkAgreement(c.flux, "Trech.Methods.AddScalar.addScalar_flux", flux1, flux0, 1e-15, 1e-13));
    // Negative control (addScalar_flux_lag): the kept flux is not the shifted equilibrium flux.
    expect(formal::checkAgreement(c.negative, "Trech.Methods.AddScalar.addScalar_flux_lag", flux1, rebuilt, 1e-15, 1e-13),
           false);
    expect(formal::checkAgreement(c.total, "Trech.Methods.AddScalar.addScalar_total", {lattice.scalarTotal()},
                                  {total0 + sum}, 1e-15, 1e-13));
    // Two nudges equal one nudge by their sum (addScalar_compose), up to rounding.
    lattice.addScalar(d2);
    auto once = build();
    once.addScalar(both);
    expect(formal::checkAgreement(c.compose, "Trech.Methods.AddScalar.addScalar_compose", lattice.scalarValues(),
                                  once.scalarValues(), 1e-15, 1e-13));
  }
}

void scalarLatticePairs() {
  // Trech.Methods.Lattice.advectedEquilibrium_sum + relaxTRT_sum_eq + stream_sum_eq on the engine's
  // scalar lattice: zero-flux walls, an interior solid block, a prescribed advection velocity and
  // no source conserve the total. The engine's own build-time hypothesis checks must all pass.
  trech::lattice::LatticeSpec spec;
  spec.shape = {11, 8, 1};
  spec.flow = false;
  spec.scalarLattice = "D2Q5";
  spec.diffusivity = 0.05;
  spec.solid = [](int x, int y, int) { return x >= 4 && x <= 5 && y >= 3 && y <= 4; };
  spec.initialScalar = [](int x, int y, int) { return 1.0 + 0.1 * x - 0.03 * y * y; };
  trech::lattice::Lattice lattice(spec);
  const std::size_t F = lattice.domain().count();
  lattice.advectionX().assign(F, 0.04);
  lattice.advectionY().assign(F, -0.02);
  lattice.advectionZ().assign(F, 0.0);
  for (const auto& check : lattice.lawChecks()) expect(check);
  if (lattice.lawChecks().size() != 3) {
    std::fprintf(stderr, "scalar lattice recorded %zu law checks, expected 3\n", lattice.lawChecks().size());
    ++failures;
  }
  const std::vector<double> before = lattice.scalarValues();
  lattice.advance(400);
  const std::vector<double> after = lattice.scalarValues();
  expect(formal::checkConservedTotal("lattice.scalar_conserves_total",
                                     "Trech.Methods.Lattice.advectedEquilibrium_sum", before, after, 1e-13));
  // A Dirichlet wall exchanges scalar by design: the bijection still holds, and the check says why
  // conservation does not apply, while the total moves.
  spec.dirichlet = [](int, int, int, int, int, int, double& value) { value = 3.0; return true; };
  trech::lattice::Lattice open(spec);
  const auto& stream = open.lawChecks().back();
  if (!stream.passed || stream.detail.find("by design") == std::string::npos) {
    std::fprintf(stderr, "Dirichlet lattice should note that it is not conservative by design\n");
    ++failures;
  }
  const std::vector<double> openBefore = open.scalarValues();
  open.advance(50);
  expect(formal::checkConservedTotal("lattice.scalar_dirichlet_negative_control", "", openBefore, open.scalarValues(),
                                     1e-13),
         false);
  // A walled D3Q19 flow lattice: the engine's flow hypotheses hold.
  trech::lattice::LatticeSpec flow;
  flow.shape = {6, 5, 4};
  flow.scalar = false;
  trech::lattice::Lattice walled(flow);
  for (const auto& check : walled.lawChecks()) expect(check);
}

void transitionPairs() {
  // Trech.Methods.Transition on the engine's own two-stage draw (selectTransitionChannel): sweep the
  // uniform draw over a grid of [0, 1) and compare each outcome's share with h * s_c / S.
  const std::size_t N = 1u << 20;
  struct Case { double hazard; std::vector<double> scores; };
  std::vector<Case> cases = {
      {0.3, {0.2, 0.5, 0.3}},           // weighted mode: event hazard and channel weights
      {0.12, {0.07, 0.0, 0.05}},        // direct mode below 1: h = sum, a zero channel never fires
      {1.0, {0.6, 0.9, 0.25, 0.4}},     // direct mode renormalised: sum > 1, h = 1
      {0.999, {1e-3, 1.0}},             // a rare channel
  };
  std::vector<double> measured, expected, withoutHazard;
  for (const auto& k : cases) {
    double S = 0.0;
    for (double s : k.scores) S += s;
    std::vector<double> hits(k.scores.size() + 1, 0.0);  // channels, then "no transition"
    for (std::size_t i = 0; i < N; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(N);
      const long c = trech::ml::selectTransitionChannel(u, k.hazard, k.scores.data(), S, k.scores.size());
      hits[c < 0 ? k.scores.size() : static_cast<std::size_t>(c)] += 1.0 / static_cast<double>(N);
    }
    expect(formal::checkProbabilityVector("transition.outcomes_probability_vector",
                                          "Trech.Methods.Transition.noEvent_nonneg", hits, 1e-12));
    for (std::size_t c = 0; c < k.scores.size(); ++c) {
      measured.push_back(hits[c]);
      expected.push_back(k.hazard * k.scores[c] / S);
      withoutHazard.push_back(k.scores[c] / S);
    }
    measured.push_back(hits.back());
    expected.push_back(1.0 - k.hazard);
    withoutHazard.push_back(0.0);
  }
  // Each interval edge can land between two grid points: at most 2/N per outcome.
  expect(formal::checkAgreement("transition.channel_probability", "Trech.Methods.Transition.sum_stepProbability",
                                measured, expected, 2.0 / static_cast<double>(N), 0.0));
  expect(formal::checkAgreement("transition.negative_control", "", measured, withoutHazard,
                                2.0 / static_cast<double>(N), 0.0),
         false);
}

void loadConformanceModel(trech::ml::GenericSurrogate& model, const std::string& path,
                          std::vector<std::string> outputs, std::vector<double> bias) {
  const nlohmann::json layer = {{"weights", std::vector<std::vector<double>>(bias.size(), {0.0})},
                                {"bias", bias}, {"activation", "none"}};
  const nlohmann::json spec = {{"model", "generic_surrogate_v1"}, {"input_features", {"dt"}},
                               {"output_features", outputs}, {"layers", {layer}}};
  std::ofstream(path) << spec;
  if (!model.load(path)) throw std::runtime_error("Could not load conformance model: " + path);
}

void transitionConservation() {
  const trech::test::TemporaryDirectory fixture;
  trech::ml::GenericSurrogate model;
  loadConformanceModel(model, (fixture.path() / "transition.json").string(), {"hazard_split"}, {1.0});
  trech::ml::DiscreteTransition transition;
  transition.addStage("split", trech::ml::DimensionScale::kMicro, &model);
  const auto limit = std::numeric_limits<std::int64_t>::max();
  trech::ml::DiscreteTransitionRequest request;
  request.speciesNames = {"whole", "half"};
  request.elementCount = 4;
  request.dt = 1.0;
  request.state = {5, 1, 0, 4, 1, limit - 1, 1, limit - 2};
  request.channels = {{"split", {-1, 2}}};
  request.conservation = {{"units", {2, 1}}};
  const auto run = transition.react(request);
  if (run.transitionsAccepted != 2 || run.rejectedAvailability != 2 ||
      run.state != std::vector<std::int64_t>{4, 3, 0, 4, 1, limit - 1, 0, limit}) {
    throw std::runtime_error("Transition failed to apply or reject each full channel atomically");
  }
  std::vector<double> before, after;
  for (std::size_t i = 0; i < 4; i += 2) {
    before.push_back(static_cast<double>(2 * request.state[i] + request.state[i + 1]));
    after.push_back(static_cast<double>(2 * run.state[i] + run.state[i + 1]));
  }
  expect(formal::checkAgreement("transition.declared_conservation",
                                "Trech.Methods.Transition.applyChannel_conserves",
                                before, after, 0.0, 0.0));
  const bool allInRange = std::all_of(run.state.begin(), run.state.end(),
                                     [](std::int64_t count) { return count >= 0; });
  expect(formal::checkAgreement("transition.nonnegative_counts",
                                "Trech.Methods.Transition.applyChannel_nonnegative",
                                {static_cast<double>(allInRange)}, {1.0}, 0.0, 0.0));

  request.channels[0].delta = {-1, 1};
  const auto unbalanced = transition.react(request);
  if (unbalanced.transitionSchemaValid || unbalanced.drawCount != 0 || unbalanced.state != request.state ||
      unbalanced.channelTrace.at(0).violatedConservation != std::vector<std::string>{"units"}) {
    throw std::runtime_error("Unbalanced transition must be reported before drawing or applying");
  }
  request.conservation.clear();
  request.channels[0].delta = {std::numeric_limits<std::int64_t>::min(), 1};
  const auto insufficient = transition.react(request);
  if (insufficient.rejectedAvailability != request.elementCount || insufficient.state != request.state) {
    throw std::runtime_error("Most negative signed delta must be rejected atomically");
  }
}

// Trech.Methods.DetailedBalance on the engine's balanced ctx.react step. A level ladder with
// irregular stationary weights pi; each element's channels "up"/"down" carry the log ratio of
// the level they lead to (log_balance), one learned event hazard is split evenly (uniform mode).
namespace balance {
const std::vector<double> kLogPi = {0.0, -0.7, -0.9, -2.1, -2.4, -3.6};  // ln pi, unnormalised

double logPi(std::int64_t level) {
  return level >= 0 && level < static_cast<std::int64_t>(kLogPi.size())
             ? kLogPi[static_cast<std::size_t>(level)]
             : -std::numeric_limits<double>::infinity();
}

// aux = {ln_up, ln_down} from each element's level; the move off the top has log ratio -inf
// (acceptance 0) and the move below 0 is refused by availability, so the chain lives on the ladder.
void fillAux(trech::ml::DiscreteTransitionRequest& request, const std::vector<double>& logPiOf) {
  const auto at = [&](std::int64_t level) {
    return level >= 0 && level < static_cast<std::int64_t>(logPiOf.size())
               ? logPiOf[static_cast<std::size_t>(level)]
               : -std::numeric_limits<double>::infinity();
  };
  for (std::size_t e = 0; e < request.elementCount; ++e) {
    const std::int64_t k = request.state[e];
    request.aux[2 * e] = at(k + 1) - at(k);
    request.aux[2 * e + 1] = k > 0 ? at(k - 1) - at(k) : 0.0;
  }
}

trech::ml::DiscreteTransitionRequest ladder(std::size_t elements) {
  trech::ml::DiscreteTransitionRequest request;
  request.speciesNames = {"level"};
  request.auxNames = {"ln_up", "ln_down"};
  request.elementCount = elements;
  request.state.assign(elements, 0);
  request.aux.assign(2 * elements, 0.0);
  request.dt = 1.0;
  request.channels = {{"up", {1}}, {"down", {-1}}};
  request.channels[0].balanceAux = 0;
  request.channels[1].balanceAux = 1;
  return request;
}

std::vector<double> normalised(const std::vector<double>& logPi) {
  std::vector<double> pi;
  double total = 0.0;
  for (double l : logPi) total += std::exp(l);
  for (double l : logPi) pi.push_back(std::exp(l) / total);
  return pi;
}
}  // namespace balance

// Trech.Methods.Welford: the running moments of PrecisionTarget and OnlineEventStats against the
// two-pass mean and sum of squared deviations, their order independence, the no-spread stop and
// the latch. Values are exact in float (OnlineEventStats takes floats).
void welfordPairs() {
  std::mt19937_64 rng(20261221);
  std::uniform_int_distribution<int> draw(-4000, 4000);
  std::vector<double> means, twoPassMeans, m2s, twoPassM2s, shuffledMeans, shuffledM2s, stderrGap;
  for (int trial = 0; trial < 40; ++trial) {
    std::vector<double> xs(2 + trial * 7);
    for (auto& x : xs) x = 0.125 * draw(rng) + 1000.0;   // offset: a naive sum of squares loses digits
    const double n = static_cast<double>(xs.size());
    const double mean = std::accumulate(xs.begin(), xs.end(), 0.0) / n;
    double m2 = 0.0;
    for (double x : xs) m2 += (x - mean) * (x - mean);
    trech::ml::OnlineEventStats online(std::vector<std::string>{"x"});
    for (double x : xs) online.update(std::vector<float>{static_cast<float>(x)});
    const auto moments = online.moments().at(0);
    means.push_back(moments.mean);
    twoPassMeans.push_back(mean);
    m2s.push_back(moments.variance * (n - 1.0));
    twoPassM2s.push_back(m2);
    // run_perm: the same tallies in another order.
    std::shuffle(xs.begin(), xs.end(), rng);
    trech::ml::OnlineEventStats shuffled(std::vector<std::string>{"x"});
    for (double x : xs) shuffled.update(std::vector<float>{static_cast<float>(x)});
    shuffledMeans.push_back(shuffled.moments().at(0).mean);
    shuffledM2s.push_back(shuffled.moments().at(0).variance * (n - 1.0));
    // PrecisionTarget's relative error is sqrt(M2 / (n (n - 1))) / |mean| (stderrSq).
    trech::PrecisionTarget target(0.5, 2);
    target.begin();
    for (double x : xs) target.observe(x);
    stderrGap.push_back(std::fabs(target.relativeStderr() -
                              std::sqrt(m2 / (n * (n - 1.0))) / std::fabs(mean)) / target.relativeStderr());
  }
  expect(formal::checkAgreement("welford.mean", "Trech.Methods.Welford.run_mean_mul", means, twoPassMeans,
                                0.0, 1e-14));
  expect(formal::checkAgreement("welford.m2", "Trech.Methods.Welford.run_m2_centered", m2s, twoPassM2s,
                                0.0, 1e-9));
  expect(formal::checkAgreement("welford.permutation", "Trech.Methods.Welford.run_perm",
                                means, shuffledMeans, 0.0, 1e-14));
  expect(formal::checkAgreement("welford.permutation_m2", "Trech.Methods.Welford.run_perm",
                                m2s, shuffledM2s, 0.0, 1e-9));
  expect(formal::checkAgreement("welford.stderr", "Trech.Methods.Welford.meets_iff_relStderr",
                                stderrGap, std::vector<double>(stderrGap.size(), 0.0), 1e-9, 0.0));

  // constant_never_meets: 200 equal tallies never stop the run (the old rule stopped at minEvents
  // with an error of exactly 0, oldRule_meets_constant); a single different tally gives spread.
  trech::PrecisionTarget constant(0.5, 2);
  constant.begin();
  bool everReached = false;
  for (int i = 0; i < 200; ++i) everReached = constant.observe(1.0) || everReached;
  const double constantError = constant.relativeStderr();
  const bool spread = constant.observe(0.0);
  expect(formal::checkAgreement("welford.constant_never_meets", "Trech.Methods.Welford.constant_never_meets",
                                {everReached ? 1.0 : 0.0, constantError, spread ? 1.0 : 0.0},
                                {0.0, 0.0, 1.0}, 0.0, 0.0));

  // latch_needed: [1, 3] meets 3/5 (relative error 1/2); after 30 the error is above 4/5, but
  // the run stays stopped.
  trech::PrecisionTarget latched(0.6, 2);
  latched.begin();
  latched.observe(1.0);
  const bool afterTwo = latched.observe(3.0);
  const double errorTwo = latched.relativeStderr();
  const bool afterThree = latched.observe(30.0);
  const double errorThree = latched.relativeStderr();
  expect(formal::checkAgreement("welford.latch_needed", "Trech.Methods.Welford.latch_needed",
                                {afterTwo ? 1.0 : 0.0, errorTwo, afterThree ? 1.0 : 0.0,
                                 errorThree * errorThree},
                                {1.0, 0.5, 1.0, (1574.0 / 18.0) / ((34.0 / 3.0) * (34.0 / 3.0))}, 0.0, 1e-14));

  // The case behind the fix: a 0/1 tally with probability 0.95, minEvents 30, 4000 seeded runs.
  // Under the old rule about 0.95^30 = 21% of runs stopped at event 30 with an error of 0; now
  // no run stops without spread, and every stop has a positive error.
  std::bernoulli_distribution hit(0.95);
  int stoppedWithoutSpread = 0, stoppedAt30 = 0, constantPrefixes = 0;
  for (int runIndex = 0; runIndex < 4000; ++runIndex) {
    trech::PrecisionTarget bernoulli(0.05, 30);
    bernoulli.begin();
    bool allHit = true;
    for (int event = 1; event <= 2000; ++event) {
      const bool h = hit(rng);
      allHit = allHit && h;
      if (event == 30 && allHit) ++constantPrefixes;
      if (bernoulli.observe(h ? 1.0 : 0.0)) {
        if (event == 30) ++stoppedAt30;
        if (!(bernoulli.relativeStderr() > 0.0)) ++stoppedWithoutSpread;
        break;
      }
    }
  }
  std::printf("welford: %d of 4000 Bernoulli(0.95) runs had 30 equal first tallies (old rule: stop at 30, "
              "error 0); now %d stop at 30 and %d without spread\n", constantPrefixes, stoppedAt30,
              stoppedWithoutSpread);
  expect(formal::checkAgreement("welford.bernoulli_no_spread_stop", "Trech.Methods.Welford.meets",
                                {static_cast<double>(stoppedWithoutSpread), constantPrefixes > 500 ? 1.0 : 0.0},
                                {0.0, 1.0}, 0.0, 0.0));
}

void detailedBalancePairs() {
  using trech::ml::detailedBalanceAcceptance;
  // acceptance_reverse: acceptance(L) = e^L acceptance(-L), on the classic function.
  std::vector<double> forward, reverse, bounded, one;
  for (int i = -400; i <= 400; ++i) {
    const double L = 0.125 * i;
    forward.push_back(detailedBalanceAcceptance(L));
    reverse.push_back(std::exp(L) * detailedBalanceAcceptance(-L));
    bounded.push_back(detailedBalanceAcceptance(L) > 0.0 && detailedBalanceAcceptance(L) <= 1.0 ? 1.0 : 0.0);
    one.push_back(1.0);
  }
  expect(formal::checkAgreement("detailed_balance.acceptance_reverse",
                                "Trech.Methods.DetailedBalance.acceptance_reverse",
                                forward, reverse, 0.0, 2.3e-16));
  expect(formal::checkAgreement("detailed_balance.acceptance_bounds",
                                "Trech.Methods.DetailedBalance.acceptance_le_one", bounded, one, 0.0, 0.0));
  // Outside the reals: NaN and -inf accept nothing, +inf accepts (Lean has neither).
  expect(formal::checkAgreement("detailed_balance.non_finite", "",
                                {detailedBalanceAcceptance(std::nan("")),
                                 detailedBalanceAcceptance(-std::numeric_limits<double>::infinity()),
                                 detailedBalanceAcceptance(std::numeric_limits<double>::infinity())},
                                {0.0, 0.0, 1.0}, 0.0, 0.0));

  const trech::test::TemporaryDirectory fixture;
  trech::ml::GenericSurrogate event, direct;
  loadConformanceModel(event, (fixture.path() / "event.json").string(), {"hazard"}, {0.8});
  loadConformanceModel(direct, (fixture.path() / "direct.json").string(), {"hazard_up", "hazard_down"},
                       {0.5, 0.3});
  trech::ml::DiscreteTransition uniform, unequal;
  uniform.addStage("event", trech::ml::DimensionScale::kAtomic, &event);
  unequal.addStage("direct", trech::ml::DimensionScale::kAtomic, &direct);

  // One element per level: the odds react reports are the step's off-diagonal moves.
  const std::size_t K = balance::kLogPi.size();
  auto request = balance::ladder(K);
  for (std::size_t k = 0; k < K; ++k) request.state[k] = static_cast<std::int64_t>(k);
  balance::fillAux(request, balance::kLogPi);
  request.seed = 7;
  const auto odds = uniform.react(request);
  const auto skewed = unequal.react(request);
  if (!odds.hazardSchemaValid || odds.hazardMode != "uniform" || !skewed.hazardSchemaValid) {
    throw std::runtime_error("detailed balance fixture did not run in the expected hazard modes");
  }
  // pair_balance: pi(k) P(k -> k+1) = pi(k+1) P(k+1 -> k) for every rung.
  std::vector<double> flowUp, flowDown, skewUp, skewDown;
  for (std::size_t k = 0; k + 1 < K; ++k) {
    const double pk = std::exp(balance::kLogPi[k]), pk1 = std::exp(balance::kLogPi[k + 1]);
    flowUp.push_back(pk * odds.channelProbabilities[2 * k]);
    flowDown.push_back(pk1 * odds.channelProbabilities[2 * (k + 1) + 1]);
    skewUp.push_back(pk * skewed.channelProbabilities[2 * k]);
    skewDown.push_back(pk1 * skewed.channelProbabilities[2 * (k + 1) + 1]);
  }
  expect(formal::checkAgreement("detailed_balance.pair_balance", "Trech.Methods.DetailedBalance.pair_balance",
                                flowUp, flowDown, 0.0, 4.5e-16));
  // unequal_attempts_break: learned direct hazards 0.5 up / 0.3 down attempt the pair unequally.
  expect(formal::checkAgreement("detailed_balance.unequal_attempts", "", skewUp, skewDown, 0.0, 1e-6), false);

  // fired_eq_accepted / accepted_sum_le_one: each reported odd is exactly (h / n) * acceptance(L)
  // and no row needs renormalisation.
  std::vector<double> reported, accepted, rowOk, ones;
  for (std::size_t k = 0; k < K; ++k) {
    double row = 0.0;
    for (std::size_t c = 0; c < 2; ++c) {
      reported.push_back(odds.channelProbabilities[2 * k + c]);
      accepted.push_back(0.4 * detailedBalanceAcceptance(request.aux[2 * k + c]));
      row += odds.channelProbabilities[2 * k + c];
    }
    rowOk.push_back(row <= 1.0 ? 1.0 : 0.0);
    ones.push_back(1.0);
  }
  expect(formal::checkAgreement("detailed_balance.fired_eq_accepted",
                                "Trech.Methods.DetailedBalance.fired_eq_accepted", reported, accepted, 0.0, 2.3e-16));
  expect(formal::checkAgreement("detailed_balance.accepted_sum_le_one",
                                "Trech.Methods.DetailedBalance.accepted_sum_le_one", rowOk, ones, 0.0, 0.0));

  // stationary: build the one-step kernel from the reported odds (a refused move below level 0
  // stays) and push pi through it exactly.
  const auto pi = balance::normalised(balance::kLogPi);
  std::vector<double> pushed(K, 0.0);
  for (std::size_t x = 0; x < K; ++x) {
    const double up = x + 1 < K ? odds.channelProbabilities[2 * x] : 0.0;
    const double down = x > 0 ? odds.channelProbabilities[2 * x + 1] : 0.0;
    pushed[x] += pi[x] * (1.0 - up - down);
    if (x + 1 < K) pushed[x + 1] += pi[x] * up;
    if (x > 0) pushed[x - 1] += pi[x] * down;
  }
  expect(formal::checkAgreement("detailed_balance.stationary", "Trech.Methods.DetailedBalance.stationary",
                                pushed, pi, 1e-16, 0.0));

  // The engine path: a fixed-temperature run of 5000 elements, all started on level 0, through
  // react's own seeded draws. After 150 steps the occupancy matches pi within 5 sigma per level.
  // Negative control: declared log ratios of 0 on the ladder (a wrong pi) relax to a flat occupancy.
  const std::size_t kElements = 5000;
  const auto occupancy = [&](const std::vector<double>& declared) {
    auto run = balance::ladder(kElements);
    std::vector<double> share(K, 0.0);
    for (int step = 0; step < 150; ++step) {
      balance::fillAux(run, declared);
      run.seed = 1000 + static_cast<std::uint64_t>(step);
      const auto next = uniform.react(run);
      if (!next.hazardSchemaValid) throw std::runtime_error("balanced ladder step was refused");
      run.state = next.state;
    }
    for (std::int64_t level : run.state) share[static_cast<std::size_t>(level)] += 1.0 / static_cast<double>(kElements);
    return share;
  };
  const auto measured = occupancy(balance::kLogPi);
  double worstSigma = 0.0;
  for (std::size_t k = 0; k < K; ++k)
    worstSigma = std::max(worstSigma, std::sqrt(pi[k] * (1.0 - pi[k]) / static_cast<double>(kElements)));
  expect(formal::checkAgreement("detailed_balance.engine_occupancy",
                                "Trech.Methods.DetailedBalance.metropolis_stationary", measured, pi,
                                5.0 * worstSigma, 0.0));
  const auto flat = occupancy(std::vector<double>(K, 0.0));
  expect(formal::checkAgreement("detailed_balance.engine_occupancy_negative_control", "", flat, pi,
                                5.0 * worstSigma, 0.0),
         false);
  std::printf("detailed balance occupancy:");
  for (std::size_t k = 0; k < K; ++k) std::printf(" %.4f/%.4f", measured[k], pi[k]);
  std::printf(" (5 sigma %.4f)\n", 5.0 * worstSigma);
}

void pairConservation() {
  const trech::test::TemporaryDirectory fixture;
  trech::ml::GenericSurrogate model;
  loadConformanceModel(model, (fixture.path() / "pair.json").string(), {"d_heat_dt", "add_heat"}, {1.3, 0.2});
  trech::ml::PairInteraction interaction;
  interaction.addStage("exchange", trech::ml::DimensionScale::kMicro, &model);
  trech::ml::PairInteractionRequest request;
  request.elementCount = 3;
  request.fields = {{"heat"}};
  request.links = {{0, 1}, {1, 2}};
  request.state = {4.0, 3.0, 2.0};
  request.dt = 0.3;
  const auto run = interaction.interact(request);
  if (run.inferenceCount != 2 || run.state == request.state) {
    throw std::runtime_error("Both pair links must contribute to the exchange");
  }
  const char* declaration = "Trech.Methods.PairInteraction.exchange_preserves_sum";
  expect(formal::checkAgreement("pair.antisymmetric_exchange", declaration,
                                run.state, {4.59, 3.0, 1.41}, 2e-15, 0.0));
  expect(formal::checkConservedTotal("pair.exchange_conserves_total", declaration, request.state, run.state, 1e-15));
  // Capacity-weighted exchange (2026-12-16): each member divides its net receipt (0.59 per link)
  // by its own capacity. Element 1 receives +0.59 and -0.59 and keeps its value.
  {
    auto weighted = request;
    weighted.fields[0].capacity = "capacity";
    weighted.auxNames = {"capacity"};
    weighted.aux = {2.0, 5.0, 0.5};
    const auto carried = interaction.interact(weighted);
    const char* capacityLaw = "Trech.Methods.PairInteraction.capacity_receipts_preserve_weighted_sum";
    expect(formal::checkAgreement("pair.capacity_weighted_exchange", capacityLaw,
                                  carried.state, {4.295, 3.0, 0.82}, 2e-15, 0.0));
    auto weightedTotal = [&](const std::vector<double>& state) {
      std::vector<double> amounts(state.size());
      for (std::size_t e = 0; e < state.size(); ++e) amounts[e] = weighted.aux[e] * state[e];
      return amounts;
    };
    expect(formal::checkConservedTotal("pair.capacity_conserves_weighted_total", capacityLaw,
                                       weightedTotal(request.state), weightedTotal(carried.state), 1e-15));
    // Negative control: the same capacities with the field itself exchanged change the weighted total.
    auto plainWeighted = weighted;
    plainWeighted.fields[0].capacity.clear();
    expect(formal::checkConservedTotal("pair.capacity_unweighted_negative_control", "", weightedTotal(request.state),
                                       weightedTotal(interaction.interact(plainWeighted).state), 1e-15),
           false);
  }
  request.fields[0].maxValue = 4.0;
  const auto clipped = interaction.interact(request);
  expect(formal::checkConservedTotal("pair.clipped_exchange_negative_control", "", request.state, clipped.state, 1e-15),
         false);
  // Limited exchange (2026-12-16): the same bound with `limit` scales the exchange instead. Element 0
  // sits at its upper bound, so it has no room to gain: link (0,1) is scaled to 0 and link (1,2)
  // moves its full 0.59. The total is kept and every member stays within its bound.
  {
    auto bounded = request;
    bounded.fields[0].limit = true;
    const auto limited = interaction.interact(bounded);
    expect(formal::checkAgreement("pair.limited_exchange_keeps_bounds",
                                  "Trech.Methods.PairInteraction.limited_gain_within_room",
                                  limited.state, {4.0, 3.59, 1.41}, 2e-15, 0.0));
    expect(formal::checkConservedTotal("pair.limited_exchange_conserves_total",
                                       "Trech.Methods.PairInteraction.limited_receipts_sum_zero",
                                       request.state, limited.state, 1e-15));
    if (limited.limitedExchanges != 1 || limited.minLimitFactor != 0.0) {
      throw std::runtime_error("The limiter must report the one exchange it stopped");
    }
  }
  // A rate whose increment overflows (1e308 x dt 10) is counted where it lands and goes to the
  // bound it points to. The middle element receives +1e308 and -1e308, which cancel exactly
  // before dt multiplies them, so its step is finite and it keeps its value. Finite calls count none.
  trech::ml::GenericSurrogate huge;
  loadConformanceModel(huge, (fixture.path() / "pair_huge.json").string(), {"d_heat_dt"}, {1e308});
  trech::ml::PairInteraction overflow;
  overflow.addStage("exchange", trech::ml::DimensionScale::kMicro, &huge);
  auto wild = request;
  wild.fields[0].maxValue = std::numeric_limits<double>::infinity();
  wild.fields[0].minValue = 0.0;
  wild.dt = 10.0;
  const auto counted = overflow.interact(wild);
  formal::LawCheck nonFinite;
  nonFinite.law = "pair.non_finite_steps_counted";
  nonFinite.leanDeclaration = "Trech.Methods.Evolve.boundedStep_mem";
  nonFinite.kind = "hypothesis";
  nonFinite.samples = 3;
  const double inf = std::numeric_limits<double>::infinity();
  nonFinite.passed = counted.nonFiniteSteps == 2 && run.nonFiniteSteps == 0 && clipped.nonFiniteSteps == 0 &&
                     counted.state == std::vector<double>{inf, 3.0, 0.0};
  if (!nonFinite.passed) {
    nonFinite.violations = 1;
    nonFinite.detail = "counted " + std::to_string(counted.nonFiniteSteps) + ", state " +
                       std::to_string(counted.state[0]) + " " + std::to_string(counted.state[1]) + " " +
                       std::to_string(counted.state[2]);
  }
  expect(nonFinite);
}

// A one-layer model with named inputs and outputs; `weights` is output-major.
void loadLinearModel(trech::ml::GenericSurrogate& model, const std::filesystem::path& path,
                     const std::vector<std::string>& inputs, const std::vector<std::string>& outputs,
                     const std::vector<std::vector<double>>& weights, const std::vector<double>& bias,
                     const nlohmann::json& routingDomain = nullptr) {
  nlohmann::json file = {{"model", "generic_surrogate_v1"}, {"input_features", inputs}, {"output_features", outputs},
                         {"input_domain", {{"standardized_radius", std::vector<double>(inputs.size(), 1e6)}}},
                         {"layers", {{{"weights", weights}, {"bias", bias}, {"activation", "none"}}}}};
  if (!routingDomain.is_null()) file["routing_domain"] = routingDomain;
  std::ofstream(path) << file.dump();
  if (!model.load(path.string())) throw std::runtime_error("model rejected: " + model.note());
}

// Trech.Methods.MessagePassing: ctx.interact stages that send, sum and read messages.
void messagePassing() {
  namespace ml = trech::ml;
  const trech::test::TemporaryDirectory fixture;
  const std::size_t n = 10;
  std::vector<double> start(n);
  for (std::size_t i = 0; i < n; ++i) start[i] = 300.0 + 41.0 * std::sin(1.0 + 2.3 * static_cast<double>(i));

  // `depth` message sums on a chain, then an antisymmetric exchange that reads the last one.
  const auto chain = [&](std::size_t depth) {
    std::vector<std::unique_ptr<ml::GenericSurrogate>> models;
    for (std::size_t k = 0; k <= depth; ++k) {
      models.push_back(std::make_unique<ml::GenericSurrogate>());
      const bool last = k == depth;
      const std::string read = k == 0 ? "x" : "s" + std::to_string(k), sent = "s" + std::to_string(k + 1);
      const std::vector<std::string> inputs = {"a_" + read, "b_" + read};
      const auto file = fixture.path() / ("chain_" + std::to_string(depth) + "_" + std::to_string(k) + ".json");
      if (last) loadLinearModel(*models.back(), file, inputs, {"d_x_dt"}, {{-0.07, 0.07}}, {0.0});
      else loadLinearModel(*models.back(), file, inputs, {"to_a_" + sent, "to_b_" + sent}, {{0.3, 0.41}, {0.41, 0.3}}, {0.1, 0.1});
    }
    return models;
  };
  const auto run = [&](std::size_t depth, const std::vector<double>& x, const std::vector<std::size_t>& place) {
    const auto models = chain(depth);
    ml::PairInteraction interaction;
    // Added in reverse: the order of the passes must come from the messages.
    for (std::size_t k = models.size(); k-- > 0;) interaction.addStage("stage" + std::to_string(k), ml::DimensionScale::kMicro, models[k].get());
    ml::PairInteractionRequest request;
    request.elementCount = n;
    request.fields = {{"x"}};
    for (std::size_t i = 0; i + 1 < n; ++i) request.links.push_back({place[i], place[i + 1]});
    request.state = x;
    request.dt = 0.2;
    return interaction.interact(request);
  };
  std::vector<std::size_t> inOrder(n);
  std::iota(inOrder.begin(), inOrder.end(), 0);

  // Reach: after `depth` sums, an element's receipt depends on elements at most depth + 1 pairs
  // away (its partners are one pair away). Moving element 0 changes exactly elements 0..depth+1.
  // (The law is an upper bound; these weights leave no response that cancels to zero inside it.)
  std::vector<double> changed, within;
  for (std::size_t depth = 0; depth <= 3; ++depth) {
    auto moved = start;
    moved[0] += 25.0;
    const auto before = run(depth, start, inOrder), after = run(depth, moved, inOrder);
    if (before.passes != depth + 1) throw std::runtime_error("each message sum must add one pass");
    for (std::size_t i = 1; i < n; ++i) {
      changed.push_back(before.state[i] != after.state[i] ? 1.0 : 0.0);
      within.push_back(i <= depth + 1 ? 1.0 : 0.0);
    }
  }
  expect(formal::checkAgreement("messages.reach", "Trech.Methods.MessagePassing.exchange_eq_of_agree", changed, within, 0.0, 0.0));
  // Negative control: a claimed reach of one pair (what a pair law alone has) is wrong with sums.
  std::vector<double> pairOnly;
  for (std::size_t depth = 0; depth <= 3; ++depth)
    for (std::size_t i = 1; i < n; ++i) pairOnly.push_back(i <= 1 ? 1.0 : 0.0);
  expect(formal::checkAgreement("messages.reach_negative_control", "", changed, pairOnly, 0.0, 0.0), false);

  const auto exchanged = run(3, start, inOrder);
  expect(formal::checkConservedTotal("messages.exchange_conserves_total", "Trech.Methods.MessagePassing.receipts_sum_zero",
                                     start, exchanged.state, 1e-15));

  // Renumbering: the same chain with its elements numbered differently.
  std::vector<std::size_t> place = inOrder;
  std::mt19937 shuffle(20261226);
  std::shuffle(place.begin(), place.end(), shuffle);
  std::vector<double> scattered(n), gathered(n);
  for (std::size_t i = 0; i < n; ++i) scattered[place[i]] = start[i];
  const auto renumbered = run(3, scattered, place);
  for (std::size_t i = 0; i < n; ++i) gathered[i] = renumbered.state[place[i]];
  expect(formal::checkAgreement("messages.renumbering", "Trech.Methods.MessagePassing.run_relabel", gathered, exchanged.state, 0.0, 1e-14));
  if (place == inOrder || renumbered.state == exchanged.state) throw std::runtime_error("the renumbering must move elements");

  // Passes: random stages that each send one sum and read a random subset of the sums of the
  // stages before them in a hidden order. Every pass must equal the longest chain of messages
  // that leads to the stage: valid, and in no valid order lower.
  std::vector<double> passes, longest, listed;
  std::mt19937 random(7);
  for (int trial = 0; trial < 25; ++trial) {
    const std::size_t stages = 2 + random() % 6;
    std::vector<std::size_t> depth(stages, 0), name(stages);
    std::iota(name.begin(), name.end(), 0);
    std::shuffle(name.begin(), name.end(), random);
    std::vector<std::unique_ptr<ml::GenericSurrogate>> models(stages);
    for (std::size_t s = 0; s < stages; ++s) {
      std::vector<std::string> inputs = {"a_x"};
      std::vector<double> weights = {1.0};
      for (std::size_t p = 0; p < s; ++p) {
        if (random() % 3 != 0) continue;
        inputs.push_back((random() % 2 ? "a_m" : "b_m") + std::to_string(p));
        weights.push_back(0.5);
        depth[s] = std::max(depth[s], depth[p] + 1);
      }
      const std::string m = "m" + std::to_string(s);
      models[name[s]] = std::make_unique<ml::GenericSurrogate>();
      loadLinearModel(*models[name[s]], fixture.path() / ("random_" + std::to_string(trial) + "_" + m + ".json"), inputs,
                      {"to_a_" + m, "to_b_" + m}, {weights, weights}, {0.0, 0.0});
    }
    ml::PairInteraction interaction;
    for (std::size_t k = 0; k < stages; ++k) interaction.addStage("n" + std::to_string(k), ml::DimensionScale::kMicro, models[k].get());
    ml::PairInteractionRequest request;
    request.elementCount = 3;
    request.fields = {{"x"}};
    request.links = {{0, 1}, {1, 2}};
    request.state = {1.0, 2.0, 3.0};
    request.dt = 1.0;
    const auto result = interaction.interact(request);
    std::vector<std::size_t> hidden(stages);
    for (std::size_t s = 0; s < stages; ++s) hidden[name[s]] = s;
    for (const auto& trace : result.stages) {
      const std::size_t k = std::stoul(trace.model.substr(1));
      passes.push_back(static_cast<double>(trace.pass));
      longest.push_back(static_cast<double>(depth[hidden[k]]));
      listed.push_back(static_cast<double>(k));
      if (trace.pairsMatched != 2) throw std::runtime_error("every stage of a valid order must run on every pair");
    }
  }
  expect(formal::checkAgreement("messages.fewest_passes", "Trech.Methods.MessagePassing.sweeps_le", passes, longest, 0.0, 0.0));
  expect(formal::checkAgreement("messages.listed_order_negative_control", "", passes, listed, 0.0, 0.0), false);
}

// Trech.Methods.DomainRoute: which rival law serves an element (DomainRouter).
void domainRoute() {
  namespace ml = trech::ml;
  const trech::test::TemporaryDirectory fixture;
  struct Law { std::vector<double> lo, hi, scale; };
  int files = 0;
  // Route every row of facts through rivals that differ only in their measured ranges; the answer
  // is the index of the one law that ran, -1 when none did.
  const auto route = [&](const std::vector<Law>& laws, const std::vector<std::vector<double>>& facts) {
    const std::size_t width = laws[0].lo.size();
    std::vector<std::string> names;
    for (std::size_t f = 0; f < width; ++f) names.push_back("fact" + std::to_string(f));
    std::vector<std::unique_ptr<ml::GenericSurrogate>> models;
    ml::StateEvolution evolution;
    for (std::size_t k = 0; k < laws.size(); ++k) {
      models.push_back(std::make_unique<ml::GenericSurrogate>());
      loadLinearModel(*models.back(), fixture.path() / ("law_" + std::to_string(files++) + ".json"), {"t"}, {"d_y_dt"}, {{0.0}},
                      {std::pow(10.0, static_cast<double>(k))},
                      {{"features", names}, {"min", laws[k].lo}, {"max", laws[k].hi}, {"scale", laws[k].scale}});
      evolution.addStage("law" + std::to_string(k), ml::DimensionScale::kMeso, models.back().get());
    }
    ml::EvolutionRequest request;
    request.fields = {{"y"}};
    request.auxNames = {"t"};
    for (const auto& name : names) request.auxNames.push_back(name);
    request.elementCount = facts.size();
    request.state.assign(facts.size(), 0.0);
    for (const auto& row : facts) {
      request.aux.push_back(0.0);
      request.aux.insert(request.aux.end(), row.begin(), row.end());
    }
    request.dt = 1.0;
    request.routeByDomain = true;
    const auto result = evolution.evolve(request);
    std::vector<double> chosen;
    for (double y : result.state) chosen.push_back(y == 0.0 ? -1.0 : std::log10(y));
    return chosen;
  };
  const char* midpoint = "Trech.Methods.DomainRoute.nearest_iff_midpoint";

  // One fact. The upper law met the fact at 0.9 only, so its own spread is the 1e-9 floor.
  std::vector<Law> laws = {{{0.0}, {0.8}, {0.25}}, {{0.9}, {0.9}, {1e-9}}};
  std::vector<std::vector<double>> facts;
  std::vector<double> expected, ownUnits;
  for (int i = 0; i <= 100; ++i) {
    const double x = -0.01 + 0.0098 * i;
    facts.push_back({x});
    const bool inside = x >= 0.0 && x <= 0.9;
    expected.push_back(!inside ? -1.0 : (x < 0.85 ? 0.0 : 1.0));
    ownUnits.push_back(!inside ? -1.0 : (x < 0.9 ? 0.0 : 1.0));
  }
  const auto chosen = route(laws, facts);
  expect(formal::checkAgreement("domain_route.midpoint", midpoint, chosen, expected, 0.0, 0.0));
  // Negative control: the rule used before 2026-12-26, each law measured in its own spread.
  expect(formal::checkAgreement("domain_route.own_unit_negative_control", "", chosen, ownUnits, 0.0, 0.0), false);

  // The same elements with the fact in another unit (scale 37, offset -5) are routed the same.
  auto converted = laws;
  for (auto& law : converted) {
    law.lo[0] = 37.0 * law.lo[0] - 5.0;
    law.hi[0] = 37.0 * law.hi[0] - 5.0;
  }
  auto convertedFacts = facts;
  for (auto& row : convertedFacts) row[0] = 37.0 * row[0] - 5.0;
  expect(formal::checkAgreement("domain_route.unit_free", "Trech.Methods.DomainRoute.distance_rescale",
                                route(converted, convertedFacts), chosen, 0.0, 0.0));

  // Three laws over two facts: separate boxes, random elements. The engine's choice is the law the
  // stated distance picks; a covered element gets the law that covers it.
  laws = {{{0.0, 0.0}, {0.4, 0.45}, {0.1, 1e-9}}, {{0.55, 0.05}, {1.0, 0.5}, {0.02, 0.3}}, {{0.2, 0.6}, {0.8, 1.0}, {5.0, 0.01}}};
  facts.clear();
  expected.clear();
  std::vector<double> served, serving;
  std::mt19937 random(11);
  std::uniform_real_distribution<double> anywhere(-0.05, 1.05);
  for (int i = 0; i < 400; ++i) {
    const std::vector<double> x = {anywhere(random), anywhere(random)};
    facts.push_back(x);
    double best = std::numeric_limits<double>::infinity(), which = -1.0;
    for (std::size_t k = 0; k < laws.size(); ++k) {
      double distance = 0.0;  // both combined ranges are [0, 1], so the shared units are 1
      for (std::size_t f = 0; f < 2; ++f) distance += std::max(0.0, std::max(laws[k].lo[f] - x[f], x[f] - laws[k].hi[f]));
      if (distance < best) { best = distance; which = static_cast<double>(k); }
    }
    const bool inside = x[0] >= 0.0 && x[0] <= 1.0 && x[1] >= 0.0 && x[1] <= 1.0;
    expected.push_back(inside ? which : -1.0);
    if (best == 0.0) serving.push_back(which);
  }
  const auto placed = route(laws, facts);
  for (std::size_t i = 0; i < facts.size(); ++i) {
    for (std::size_t k = 0; k < laws.size(); ++k) {
      if (facts[i][0] >= laws[k].lo[0] && facts[i][0] <= laws[k].hi[0] && facts[i][1] >= laws[k].lo[1] && facts[i][1] <= laws[k].hi[1])
        served.push_back(placed[i]);
    }
  }
  if (serving.size() < 50 || serving.size() > 350) throw std::runtime_error("the elements must fall both inside and between the laws");
  expect(formal::checkAgreement("domain_route.shared_unit_nearest", "Trech.Methods.DomainRoute.nearest_serves", placed, expected, 0.0, 0.0));
  expect(formal::checkAgreement("domain_route.covered_is_served", "Trech.Methods.DomainRoute.nearest_serves", served, serving, 0.0, 0.0));

  // More rows never take an element away, and an element outside the combined range gets no law.
  auto widened = laws;
  widened[0].hi[0] = 0.45;
  const auto after = route(widened, facts);
  std::vector<double> kept, had;
  for (std::size_t i = 0; i < facts.size(); ++i) {
    if (facts[i][0] >= 0.0 && facts[i][0] <= 0.4 && facts[i][1] >= 0.0 && facts[i][1] <= 0.45) {
      kept.push_back(after[i]);
      had.push_back(placed[i]);
    }
  }
  expect(formal::checkAgreement("domain_route.widening_keeps", "Trech.Methods.DomainRoute.widen_covers", kept, had, 0.0, 0.0));
  const double nan = std::numeric_limits<double>::quiet_NaN();
  expect(formal::checkAgreement("domain_route.outside_gets_none", "Trech.Methods.DomainRoute.outside_combined_range",
                                route(laws, {{1.2, 0.5}, {0.3, -0.1}, {nan, 0.2}, {0.3, 0.2}}), {-1.0, -1.0, -1.0, 0.0}, 0.0, 0.0));
}

void evolvePairs() {
  // Trech.Methods.Evolve on the engine's StateEvolution::evolve: one constant-rate stage drives
  // bounded fields across both bounds and an unbounded field; the classic step must stay within
  // ordered bounds, leave an unclipped step exact, and scale its increment with dt.
  const trech::test::TemporaryDirectory fixture;
  trech::ml::GenericSurrogate model;
  const double rateA = 0.75, rateB = -1.5;
  loadConformanceModel(model, (fixture.path() / "evolve.json").string(), {"d_a_dt", "d_b_dt"}, {rateA, rateB});
  trech::ml::StateEvolution evolution;
  evolution.addStage("drive", trech::ml::DimensionScale::kMicro, &model);
  trech::ml::EvolutionRequest request;
  request.fields = {{"a", 0.0, 1.0}, {"b"}};
  request.fields[1].minValue = -2.0;  // one-sided: no upper bound
  const std::size_t n = 41;
  request.elementCount = n;
  for (std::size_t e = 0; e < n; ++e) {
    const double x = -0.5 + 2.0 * static_cast<double>(e) / static_cast<double>(n - 1);  // [-0.5, 1.5]
    request.state.push_back(x);
    request.state.push_back(x);
  }
  request.dt = 0.4;
  const auto run = evolution.evolve(request);
  if (run.state.size() != request.state.size() || run.inferenceCount != n) {
    throw std::runtime_error("Evolution conformance stage must run on every element");
  }
  std::vector<double> stepped, expected, inside, insideExpected;
  std::vector<double> a, b;
  for (std::size_t e = 0; e < n; ++e) {
    const double x = request.state[2 * e];
    a.push_back(run.state[2 * e]);
    b.push_back(run.state[2 * e + 1]);
    for (int f = 0; f < 2; ++f) {
      const double rate = f == 0 ? rateA : rateB;
      const double unclamped = x + rate * request.dt;
      const auto& field = request.fields[static_cast<std::size_t>(f)];
      stepped.push_back(run.state[2 * e + static_cast<std::size_t>(f)]);
      expected.push_back(std::min(field.maxValue, std::max(field.minValue, unclamped)));  // Lean clampBounds
      if (unclamped >= field.minValue && unclamped <= field.maxValue) {
        inside.push_back(run.state[2 * e + static_cast<std::size_t>(f)]);
        insideExpected.push_back(unclamped);
      }
    }
  }
  const char* mem = "Trech.Methods.Evolve.boundedStep_mem";
  expect(formal::checkWithinBounds("evolve.bounded_step_within_bounds", mem, a, std::vector<double>(n, 0.0),
                                   std::vector<double>(n, 1.0), 0.0));
  expect(formal::checkWithinBounds("evolve.bounded_step_within_bounds", mem, b, std::vector<double>(n, -2.0),
                                   std::vector<double>(n, std::numeric_limits<double>::infinity()), 0.0));
  expect(formal::checkAgreement("evolve.bounded_step_within_bounds", "Trech.Methods.Evolve.clampBounds_eq_projIcc",
                                stepped, expected, 0.0, 1e-15));
  if (inside.size() < n / 2 || inside.size() == stepped.size()) {
    throw std::runtime_error("Evolution conformance grid must hold clipped and unclipped steps");
  }
  expect(formal::checkAgreement("evolve.unclipped_step_exact", "Trech.Methods.Evolve.boundedStep_of_mem", inside,
                                insideExpected, 0.0, 1e-15));

  // Linear in dt: with bounds wide enough to stay unclipped, k * dt gives k times the increment,
  // and two steps of dt equal one of 2 dt (eulerStep_add_dt), within a few ulp.
  request.fields = {{"a"}, {"b"}};
  const auto one = evolution.evolve(request);
  std::vector<double> scaled, scaledExpected;
  for (double k : {0.25, 2.0, 3.0}) {
    auto longer = request;
    longer.dt = k * request.dt;
    const auto r = evolution.evolve(longer);
    for (std::size_t i = 0; i < request.state.size(); ++i) {
      scaled.push_back(r.state[i] - request.state[i]);
      scaledExpected.push_back(k * (one.state[i] - request.state[i]));
    }
  }
  auto twice = request;
  twice.state = one.state;
  const auto second = evolution.evolve(twice);
  auto doubled = request;
  doubled.dt = 2.0 * request.dt;
  const auto once = evolution.evolve(doubled);
  expect(formal::checkAgreement("evolve.rate_linear_in_dt", "Trech.Methods.Evolve.eulerStep_smul_dt", scaled,
                                scaledExpected, 1e-15, 1e-14));
  expect(formal::checkAgreement("evolve.rate_linear_in_dt", "Trech.Methods.Evolve.eulerStep_add_dt", second.state,
                                once.state, 1e-15, 1e-15));

  // The hypothesis lo <= hi: the JS boundary rejects what boundsOrdered refuses (tests/test_js_runtime.cpp).
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  std::vector<double> ordered;
  for (const auto& [lo, hi] : std::vector<std::pair<double, double>>{
           {0.0, 1.0}, {-inf, inf}, {2.0, 2.0}, {1.0, 0.0}, {nan, 1.0}, {0.0, nan}}) {
    ordered.push_back(trech::ml::boundsOrdered(lo, hi) ? 1.0 : 0.0);
  }
  expect(formal::checkAgreement("evolve.ordered_bounds_rejected", "Trech.Methods.Evolve.boundedStep_mem", ordered,
                                {1, 1, 1, 0, 0, 0}, 0.0, 0.0));
  // Negative control: unordered bounds (what the boundary rejects) break the lower bound.
  expect(formal::checkWithinBounds("evolve.unordered_bounds_negative_control", "",
                                   {trech::ml::boundedEulerStep(0.5, 0.0, 1.0, 1.0, 0.0)}, {1.0}, {0.0}, 0.0),
         false);

  // Outside the theorems: an increment that overflows (rate 1e308, dt 10) lands on the bound it
  // points to, an infinite state meeting the opposite infinite increment gives NaN. Neither is
  // rejected or repaired; every such step is counted (nonFiniteSteps), and finite calls count 0.
  trech::ml::GenericSurrogate huge;
  loadConformanceModel(huge, (fixture.path() / "huge.json").string(), {"d_a_dt", "d_b_dt"}, {1e308, -1e308});
  trech::ml::StateEvolution overflow;
  overflow.addStage("drive", trech::ml::DimensionScale::kMicro, &huge);
  trech::ml::EvolutionRequest wild;
  wild.fields = {{"a", 0.0, 1.0}, {"b"}};
  wild.elementCount = 2;
  wild.state = {0.5, 0.5, 0.5, inf};
  wild.dt = 10.0;
  const auto counted = overflow.evolve(wild);
  formal::LawCheck nonFinite;
  nonFinite.law = "evolve.non_finite_steps_counted";
  nonFinite.leanDeclaration = "Trech.Methods.Evolve.boundedStep_mem";
  nonFinite.kind = "hypothesis";
  nonFinite.samples = 4;
  nonFinite.passed = counted.nonFiniteSteps == 4 && one.nonFiniteSteps == 0 && counted.state[0] == 1.0 &&
                     counted.state[2] == 1.0 && counted.state[1] == -inf && std::isnan(counted.state[3]);
  if (!nonFinite.passed) {
    nonFinite.violations = 1;
    nonFinite.detail = "counted " + std::to_string(counted.nonFiniteSteps) + ", finite call " +
                       std::to_string(one.nonFiniteSteps);
  }
  expect(nonFinite);
}

void bandPairs() {
  // Trech.Methods.Band on StateEvolution::evolve: one scale band, the same stages registered in
  // two orders. Rates accumulate, assignments overwrite the working vector later stages read.
  const trech::test::TemporaryDirectory fixture;
  auto linear = [&](const std::string& name, std::vector<std::string> inputs, std::vector<std::string> outputs,
                    std::vector<std::vector<double>> weights, std::vector<double> bias) {
    const nlohmann::json layer = {{"weights", weights}, {"bias", bias}, {"activation", "none"}};
    const nlohmann::json spec = {{"model", "generic_surrogate_v1"}, {"input_features", inputs},
                                 {"output_features", outputs}, {"layers", {layer}}};
    const auto path = (fixture.path() / (name + ".json")).string();
    std::ofstream(path) << spec;
    auto model = std::make_unique<trech::ml::GenericSurrogate>();
    if (!model->load(path)) throw std::runtime_error("Could not load band model: " + name);
    return model;
  };
  const auto r1 = linear("r1", {"a"}, {"d_c_dt"}, {{0.3}}, {0.1});
  const auto r2 = linear("r2", {"b"}, {"d_c_dt"}, {{0.7}}, {-0.2});
  const auto r3 = linear("r3", {"a", "b"}, {"d_c_dt"}, {{0.11, 0.13}}, {1e-3});
  const auto s1 = linear("s1", {"b"}, {"set_a"}, {{2.0}}, {0.0});   // writes a, reads b
  const auto s2 = linear("s2", {"c"}, {"set_c"}, {{0.5}}, {1.0});   // writes c, reads c
  trech::ml::EvolutionRequest request;
  request.fields = {{"a"}, {"b"}, {"c"}};
  const std::size_t n = 33;
  request.elementCount = n;
  for (std::size_t e = 0; e < n; ++e) {
    const double x = 0.1 + 0.37 * static_cast<double>(e);
    request.state.insert(request.state.end(), {std::sin(x), 0.3 + std::cos(1.7 * x), x / 3.0});
  }
  request.dt = 0.25;
  auto run = [&](std::vector<const trech::ml::GenericSurrogate*> stages) {
    trech::ml::StateEvolution evolution;
    for (std::size_t i = 0; i < stages.size(); ++i)
      evolution.addStage("stage" + std::to_string(i), trech::ml::DimensionScale::kMicro, stages[i]);
    const auto result = evolution.evolve(request);
    if (result.inferenceCount != n * stages.size()) throw std::runtime_error("Band stages must all run");
    return result.state;
  };
  const char* perm = "Trech.Methods.Band.rateOnly_perm";
  expect(formal::checkAgreement("band.two_rates_commute", "Trech.Methods.Band.rateOnly_comm",
                                run({r1.get(), r2.get()}), run({r2.get(), r1.get()}), 0.0, 0.0));
  std::vector<double> forward, others;
  for (const auto& order : std::vector<std::vector<const trech::ml::GenericSurrogate*>>{
           {r2.get(), r1.get(), r3.get()}, {r3.get(), r2.get(), r1.get()}, {r1.get(), r3.get(), r2.get()}}) {
    const auto base = run({r1.get(), r2.get(), r3.get()});
    const auto other = run(order);
    forward.insert(forward.end(), base.begin(), base.end());
    others.insert(others.end(), other.begin(), other.end());
  }
  // Three or more rates sum in registration order: equal over the reals, within rounding here.
  expect(formal::checkAgreement("band.rate_band_reorders", perm, forward, others, 1e-15, 1e-15));
  expect(formal::checkAgreement("band.disjoint_assigners_commute", "Trech.Methods.Band.apply_comm",
                                run({s1.get(), s2.get(), r2.get()}), run({s2.get(), s1.get(), r2.get()}), 0.0, 0.0));
  // Counterexample (order_matters): r1 reads a, which s1 assigns.
  expect(formal::checkAgreement("band.assignment_read_order_negative_control", "",
                                run({s1.get(), r1.get()}), run({r1.get(), s1.get()}), 1e-12, 0.0),
         false);
}

void wallPairs() {
  // Trech.Methods.Wall on the classic scalarStep: a D2Q5 channel, periodic in y, between two
  // declared walls (x = -1 at 1.0, x = nx at 3.0) built as the engine builds them (a wall link
  // pulls the cell's own opposite slot and is marked anti with d = 2 w v).
  const int nx = 10, ny = 3;
  const std::size_t Q = 5, F = static_cast<std::size_t>(nx * ny), total = Q * F;
  const double cx[Q] = {0, 1, 0, -1, 0}, cy[Q] = {0, 0, 1, 0, -1}, cz[Q] = {0, 0, 0, 0, 0};
  const double w[Q] = {1.0 / 3, 1.0 / 6, 1.0 / 6, 1.0 / 6, 1.0 / 6};
  const int32_t opp[Q] = {0, 3, 4, 1, 2};
  struct Channel {
    std::vector<int32_t> src;
    std::vector<uint8_t> anti;
    std::vector<double> d, g, post, value;
    trech::LatticeScalarView view;
  };
  auto build = [&](double left, double right, auto initial) {
    auto c = std::make_unique<Channel>();
    c->src.resize(total);
    c->anti.assign(total, 0);
    c->d.assign(total, 0.0);
    c->g.resize(total);
    c->post.resize(total);
    c->value.resize(F);
    for (std::size_t q = 0; q < Q; ++q)
      for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
          const std::size_t i = static_cast<std::size_t>(y * nx + x), k = q * F + i;
          const int ux = x - static_cast<int>(cx[q]), uy = ((y - static_cast<int>(cy[q])) % ny + ny) % ny;
          if (ux < 0 || ux >= nx) {
            c->src[k] = static_cast<int32_t>(static_cast<std::size_t>(opp[q]) * F + i);
            c->anti[k] = 1;
            c->d[k] = 2 * w[q] * (ux < 0 ? left : right);
          } else {
            c->src[k] = static_cast<int32_t>(q * F + static_cast<std::size_t>(uy * nx + ux));
          }
          c->g[k] = w[q] * initial(x, y);
        }
    auto& v = c->view;
    v.set = {Q, cx, cy, cz, w, opp, 1.0 / 3.0};
    v.cells = F;
    v.omegaMinus = 1.0 / 0.8;                       // diffusivity 0.1
    v.omegaPlus = 1.0 / (0.5 + 0.25 / (0.8 - 0.5));  // magic parameter 1/4
    v.g = c->g.data();
    v.post = c->post.data();
    v.src = c->src.data();
    v.anti = c->anti.data();
    v.dirichlet = c->d.data();
    v.value = c->value.data();
    return c;
  };
  expect(formal::checkPermutation("wall.streaming_bijection", "Trech.Methods.Wall.streamAnti_sum",
                                  build(1.0, 3.0, [](int, int) { return 0.0; })->src.data(), total));

  auto channel = build(1.0, 3.0, [](int x, int y) { return 2.0 + 0.3 * std::sin(x + 2.0 * y); });
  std::vector<double> balanceExpected, balanceObserved, postTotals, oldTotals, midExpected, midObserved;
  std::vector<double> plainObserved;
  for (int step = 0; step < 4000; ++step) {
    const std::vector<double> old = channel->g;
    trech::advanceScalarLattice(channel->view, nullptr, nullptr, nullptr, 1);
    if (step >= 200 && step % 50 != 0) continue;  // every early step, then a sample
    double exchange = 0.0;
    for (std::size_t k = 0; k < total; ++k) {
      if (!channel->anti[k]) continue;
      const double out = channel->post[static_cast<std::size_t>(channel->src[k])];
      exchange += channel->d[k] - 2 * out;
      midExpected.push_back(channel->d[k] / 2);
      midObserved.push_back((out + channel->g[k]) / 2);
    }
    const double postTotal = formal::compensatedSum(channel->post.data(), total);
    const double newTotal = formal::compensatedSum(channel->g.data(), total);
    balanceExpected.push_back(postTotal + exchange);
    balanceObserved.push_back(newTotal);
    plainObserved.push_back(postTotal);
    postTotals.push_back(postTotal);
    oldTotals.push_back(formal::compensatedSum(old.data(), total));
  }
  expect(formal::checkAgreement("wall.balance", "Trech.Methods.Wall.streamAnti_sum", balanceExpected,
                                balanceObserved, 1e-12, 0.0));
  expect(formal::checkAgreement("wall.collision_conserves", "Trech.Methods.Lattice.relaxTRT_sum_eq", oldTotals,
                                postTotals, 1e-12, 0.0));
  expect(formal::checkAgreement("wall.midpoint", "Trech.Methods.Wall.antiBounce_midpoint", midExpected, midObserved,
                                1e-15, 0.0));
  // Negative control (wall_exchanges_example): ignoring the wall term misses the exchange.
  expect(formal::checkAgreement("wall.exchange_negative_control", "", balanceObserved, plainObserved, 1e-12, 0.0),
         false);
  // Steady state: a linear profile from 1 at x = -1/2 to 3 at x = nx - 1/2.
  std::vector<double> linear, steady;
  for (int y = 0; y < ny; ++y)
    for (int x = 0; x < nx; ++x) {
      double v = 0.0;
      for (std::size_t q = 0; q < Q; ++q) v += channel->g[q * F + static_cast<std::size_t>(y * nx + x)];
      linear.push_back(1.0 + 2.0 * (x + 0.5) / nx);
      steady.push_back(v);
    }
  expect(formal::checkAgreement("wall.linear_steady_state", "", linear, steady,
                                1e-10, 0.0));
  // Fixed point (antiBounce_fixed): a field equal to both walls, at rest, stays put.
  auto still = build(2.0, 2.0, [](int, int) { return 2.0; });
  trech::advanceScalarLattice(still->view, nullptr, nullptr, nullptr, 300);
  std::vector<double> two(F, 2.0), held(F);
  for (std::size_t i = 0; i < F; ++i) {
    double v = 0.0;
    for (std::size_t q = 0; q < Q; ++q) v += still->g[q * F + i];
    held[i] = v;
  }
  expect(formal::checkAgreement("wall.fixed_point", "Trech.Methods.Wall.antiBounce_fixed", two, held, 1e-14, 0.0));
}

void cascadePairs() {
  // Trech.Methods.Cascade on ScaleCascade::run: nine stages over three bands, with in-band and
  // cross-band dependencies, registered in many orders. Every stage evaluates the same model on
  // the same inputs in every order, so the contexts must agree bit for bit.
  using trech::ml::DimensionScale;
  const trech::test::TemporaryDirectory fixture;
  std::vector<std::unique_ptr<trech::ml::GenericSurrogate>> models;
  struct Declared {
    std::string name;
    DimensionScale scale;
    std::vector<std::string> inputs, outputs;
    const trech::ml::GenericSurrogate* model;
  };
  auto declare = [&](const std::string& name, DimensionScale scale, std::vector<std::string> inputs,
                     std::string output, double slope) {
    std::vector<double> row;
    for (std::size_t i = 0; i < inputs.size(); ++i) row.push_back(slope / (1.0 + static_cast<double>(i)));
    const nlohmann::json hidden = {{"weights", std::vector<std::vector<double>>{row}}, {"bias", {0.1 * slope}},
                                   {"activation", "tanh"}};
    const nlohmann::json out = {{"weights", {{1.7}}}, {"bias", {-0.3}}, {"activation", "none"}};
    const nlohmann::json spec = {{"model", "generic_surrogate_v1"}, {"input_features", inputs},
                                 {"output_features", {output}}, {"layers", {hidden, out}}};
    const auto path = (fixture.path() / (name + ".json")).string();
    std::ofstream(path) << spec;
    models.push_back(std::make_unique<trech::ml::GenericSurrogate>());
    if (!models.back()->load(path)) throw std::runtime_error("Could not load cascade model: " + name);
    return Declared{name, scale, std::move(inputs), {std::move(output)}, models.back().get()};
  };
  const auto nano = DimensionScale::kNano, micro = DimensionScale::kMicro, meso = DimensionScale::kMeso;
  const std::vector<Declared> stages = {
      declare("a", nano, {"x0"}, "n1", 0.9),         declare("b", nano, {"n1", "y0"}, "n2", -1.3),
      declare("c", nano, {"n2"}, "n3", 0.7),         declare("d", nano, {"y0"}, "n4", 1.1),
      declare("e", micro, {"n3", "n4"}, "m1", 0.5),  declare("f", micro, {"m1"}, "m2", -0.8),
      declare("g", micro, {"n1"}, "m3", 1.4),        declare("h", meso, {"m2", "m3"}, "o1", 0.6),
      declare("i", meso, {"o1", "x0"}, "o2", -1.2)};
  const std::unordered_map<std::string, double> seed = {{"x0", 0.37}, {"y0", -0.61}};
  std::map<std::string, const Declared*> producer;
  for (const auto& s : stages) producer[s.outputs[0]] = &s;

  struct Outcome {
    std::vector<std::string> keys;
    std::vector<double> values;
    trech::ml::CascadeResult result;
  };
  auto run = [&](const std::vector<const Declared*>& order, const std::unordered_map<std::string, double>& facts) {
    trech::ml::ScaleCascade cascade;
    for (const Declared* s : order) cascade.addStage(s->name, s->scale, s->model);
    Outcome outcome;
    outcome.result = cascade.run(facts);
    const std::map<std::string, double> sorted(outcome.result.context.begin(), outcome.result.context.end());
    for (const auto& [key, value] : sorted) {
      outcome.keys.push_back(key);
      outcome.values.push_back(value);
    }
    return outcome;
  };

  std::vector<const Declared*> order;
  for (const auto& s : stages) order.push_back(&s);
  const Outcome base = run(order, seed);
  if (base.result.stagesRun != static_cast<int>(stages.size())) throw std::runtime_error("Cascade stages must all run");
  std::mt19937 shuffle(20261125u);
  std::vector<double> expected, observed;
  std::size_t orders = 0, producerChecks = 0, producerViolations = 0;
  std::string producerDetail;
  for (int trial = 0; trial < 240; ++trial) {
    if (trial == 0) std::reverse(order.begin(), order.end());
    else std::shuffle(order.begin(), order.end(), shuffle);
    const Outcome other = run(order, seed);
    if (other.keys != base.keys) throw std::runtime_error("Cascade orders must produce the same facts");
    expected.insert(expected.end(), base.values.begin(), base.values.end());
    observed.insert(observed.end(), other.values.begin(), other.values.end());
    ++orders;
    // cascade.producers_first: every stage that ran ran after the stage producing each input.
    std::map<std::string, std::size_t> position;
    for (std::size_t k = 0; k < other.result.stages.size(); ++k)
      if (other.result.stages[k].ran) position[other.result.stages[k].model] = k;
    for (const auto& s : stages) {
      for (const auto& input : s.inputs) {
        const auto p = producer.find(input);
        if (p == producer.end()) continue;  // a seed
        ++producerChecks;
        if (!position.count(s.name) || !position.count(p->second->name) ||
            position[p->second->name] >= position[s.name]) {
          ++producerViolations;
          if (producerDetail.empty()) producerDetail = s.name + " before its producer " + p->second->name;
        }
      }
    }
  }
  expect(formal::checkAgreement("cascade.registration_order", "Trech.Methods.Cascade.cascade_perm", expected,
                                observed, 0.0, 0.0));
  formal::LawCheck first;
  first.law = "cascade.producers_first";
  first.leanDeclaration = "Trech.Methods.Cascade.runAll_perm";
  first.kind = "hypothesis";
  first.samples = producerChecks;
  first.violations = producerViolations;
  first.passed = producerViolations == 0 && orders == 240;
  first.detail = producerDetail;
  expect(first);

  // stale_read_order_matters: n1 already present at band start (a seed). Registered before its
  // in-band producer a, b would read the seed. Readiness waits for every unrun in-band producer
  // of an input (2026-11-29), so b runs after a in both registrations and reads a's value.
  auto facts = seed;
  facts["n1"] = 2.5;
  const auto late = run({&stages[1], &stages[0], &stages[2], &stages[3]}, facts);
  const auto fresh = run({&stages[0], &stages[1], &stages[2], &stages[3]}, facts);
  if (late.keys != fresh.keys) throw std::runtime_error("Stale-read check must produce the same facts");
  if (late.result.stages.size() < 2 || late.result.stages[0].model != "a" || late.result.stages[1].model != "b")
    throw std::runtime_error("A seeded fact's consumer must run after its in-band producer");
  expect(formal::checkAgreement("cascade.stale_read_waits", "Trech.Methods.Cascade.runAll_perm", fresh.values,
                                late.values, 0.0, 0.0));
  // What waiting cannot order: two in-place updaters of one fact (each reads and writes n1) wait
  // for each other, so the registered one runs first and the result depends on registration.
  const Declared update1 = declare("u1", nano, {"n1"}, "n1", 0.8);
  const Declared update2 = declare("u2", nano, {"n1"}, "n1", -0.6);
  const auto u12 = run({&update1, &update2}, facts);
  const auto u21 = run({&update2, &update1}, facts);
  expect(formal::checkAgreement("cascade.in_place_updaters_negative_control", "", u12.values, u21.values, 1e-12,
                                0.0),
         false);
  // rivals_order_matters: two nano stages writing n1; with no arbiter the last writer's value stays.
  const Declared rival = declare("a_rival", nano, {"x0"}, "n1", -0.4);
  const auto first_rival = run({&stages[0], &rival, &stages[1]}, seed);
  const auto last_rival = run({&rival, &stages[0], &stages[1]}, seed);
  expect(formal::checkAgreement("cascade.rivals_negative_control", "", first_rival.values, last_rival.values, 1e-12,
                                0.0),
         false);
}

void coveragePairs() {
  // Trech.Methods.Coverage on GenericSurrogate::coverageVector: the joint check prunes each
  // centre's distance sum and stops at the first covering centre. Against a full scan of every
  // centre: same verdict, and the starved distance is the exact minimum.
  const trech::test::TemporaryDirectory fixture;
  const std::size_t dims = 3, count = 48;
  std::vector<std::vector<double>> centers;
  for (std::size_t c = 0; c < count; ++c) {
    const double u = static_cast<double>(c);
    centers.push_back({1.6 * std::sin(0.7 * u), 1.3 * std::cos(1.1 * u), 0.9 * std::sin(0.37 * u + 0.5)});
  }
  const double radius = 0.35;
  const nlohmann::json spec = {
      {"model", "generic_surrogate_v1"},
      {"input_features", {"x", "y", "z"}},
      {"output_features", {"o"}},
      {"input_mean", {0.0, 0.0, 0.0}},
      {"input_std", {1.0, 1.0, 1.0}},
      {"input_domain", {{"standardized_radius", {9.0, 9.0, 9.0}}, {"joint", {{"centers", centers}, {"radius", radius}}}}},
      {"layers", {{{"weights", {{1.0, 1.0, 1.0}}}, {"bias", {0.0}}, {"activation", "none"}}}}};
  const auto path = (fixture.path() / "coverage.json").string();
  std::ofstream(path) << spec;
  trech::ml::GenericSurrogate model;
  if (!model.load(path)) throw std::runtime_error("Could not load coverage model");
  const double accept = radius * (1.0 + 1e-9) + 1e-12;
  std::size_t samples = 0, verdictErrors = 0, covered = 0, starved = 0;
  std::vector<double> starvedEngine, starvedFull, coveredEngine, coveredFull;
  std::string detail;
  for (int i = -6; i <= 6; ++i)
    for (int j = -6; j <= 6; ++j)
      for (int k = -3; k <= 3; ++k) {
        const std::vector<double> x = {0.29 * i, 0.23 * j, 0.31 * k};
        const auto cov = model.coverageVector(x);
        double best = std::numeric_limits<double>::infinity();
        for (const auto& center : centers) {
          double sum = 0.0;
          for (std::size_t d = 0; d < dims; ++d) sum += (x[d] - center[d]) * (x[d] - center[d]);
          best = std::min(best, sum);
        }
        const bool fullCovered = best <= accept * accept;
        ++samples;
        if (!cov.jointMeasured || cov.jointStarved == fullCovered) {
          ++verdictErrors;
          if (detail.empty()) detail = "verdict differs at sample " + std::to_string(samples);
        }
        if (fullCovered) {
          ++covered;
          coveredEngine.push_back(cov.jointDistance);
          coveredFull.push_back(std::sqrt(best));
        } else {
          ++starved;
          starvedEngine.push_back(cov.jointDistance);
          starvedFull.push_back(std::sqrt(best));
        }
      }
  formal::LawCheck verdict;
  verdict.law = "coverage.joint_verdict";
  verdict.leanDeclaration = "Trech.Methods.Coverage.scanAll_covered";
  verdict.kind = "invariant";
  verdict.samples = samples;
  verdict.violations = verdictErrors;
  verdict.passed = verdictErrors == 0 && covered > 50 && starved > 50;
  verdict.detail = detail.empty() ? std::to_string(covered) + " covered, " + std::to_string(starved) + " starved"
                                  : detail;
  expect(verdict);
  std::printf("coverage.events                          %zu covered, %zu starved\n", covered, starved);
  expect(formal::checkAgreement("coverage.starved_distance_exact", "Trech.Methods.Coverage.scanAll_min", starvedFull,
                                starvedEngine, 0.0, 0.0));
  // scanAll_min: since 2026-11-30 the scan no longer stops at its first covering centre, so a
  // covered distance is the nearest too (covered_distance_not_min was the reason).
  expect(formal::checkAgreement("coverage.covered_distance_exact", "Trech.Methods.Coverage.scanAll_min", coveredFull,
                                coveredEngine, 0.0, 0.0));
  // Negative control: the nearest distance is not the first covering centre's.
  std::vector<double> firstCovering;
  for (int i = -6; i <= 6; ++i)
    for (int j = -6; j <= 6; ++j)
      for (int k = -3; k <= 3; ++k) {
        const std::vector<double> x = {0.29 * i, 0.23 * j, 0.31 * k};
        double best = std::numeric_limits<double>::infinity();
        for (const auto& center : centers) {
          double sum = 0.0;
          for (std::size_t d = 0; d < dims; ++d) sum += (x[d] - center[d]) * (x[d] - center[d]);
          best = std::min(best, sum);
          if (sum <= accept * accept) break;
        }
        if (best <= accept * accept) firstCovering.push_back(std::sqrt(best));
      }
  expect(formal::checkAgreement("coverage.first_covering_negative_control", "", coveredEngine, firstCovering, 1e-12,
                                0.0),
         false);
}

void domainPairs() {
  // Trech.Methods.Domain on GenericSurrogate: the per-feature out-of-domain verdict and the
  // occupancy bin. Edges are numpy's linspace edges k * ((hi - lo) / n) + lo, last edge hi;
  // tests/test_occupancy_bins.py checks the engine's bins against numpy.histogram itself.
  const trech::test::TemporaryDirectory fixture;
  std::uint64_t state = 20261126;
  auto uniform = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(state >> 11) * 0x1.0p-53;
  };

  // Out-of-domain verdict: four inputs, measured radii, inputs spread across the edges.
  const std::vector<std::string> names = {"a", "b", "c", "d"};
  const std::vector<double> radii = {0.5, 1.0, 2.0, 3.5};
  const nlohmann::json verdictSpec = {
      {"model", "generic_surrogate_v1"},
      {"input_features", names},
      {"output_features", {"o"}},
      {"input_mean", {0.0, 0.0, 0.0, 0.0}},
      {"input_std", {1.0, 1.0, 1.0, 1.0}},
      {"input_domain", {{"standardized_radius", radii}}},
      {"layers", {{{"weights", {{1.0, 1.0, 1.0, 1.0}}}, {"bias", {0.0}}, {"activation", "none"}}}}};
  const auto verdictPath = (fixture.path() / "verdict.json").string();
  std::ofstream(verdictPath) << verdictSpec;
  trech::ml::GenericSurrogate verdictModel;
  if (!verdictModel.load(verdictPath)) throw std::runtime_error("Could not load domain verdict model");
  const double tol = 1e-9;
  std::size_t samples = 0, verdictErrors = 0, inside = 0, outside = 0, monoErrors = 0;
  std::vector<double> engineExtrap, fullExtrap;
  for (int trial = 0; trial < 4000; ++trial) {
    std::vector<double> x(names.size());
    for (std::size_t i = 0; i < x.size(); ++i) x[i] = (uniform() * 2.0 - 1.0) * radii[i] * 1.3;
    if (trial % 7 == 0) x[trial % 4] = (trial % 2 ? 1.0 : -1.0) * radii[trial % 4];  // on the edge
    const auto cov = verdictModel.coverageVector(x);
    double best = 0.0;
    std::vector<std::string> named;
    for (std::size_t i = 0; i < x.size(); ++i) {
      const double over = std::abs(x[i]) - radii[i];
      if (over > tol) {
        named.push_back(names[i]);
        best = std::max(best, over);
      }
    }
    ++samples;
    if (cov.inDomain != named.empty() || cov.outOfDomainInputs != named || (cov.extrapolation == 0.0) != cov.inDomain)
      ++verdictErrors;
    (cov.inDomain ? inside : outside) += 1;
    engineExtrap.push_back(cov.extrapolation);
    fullExtrap.push_back(best);
    // extrap_mono: scaling every input farther out never lowers extrapolation.
    std::vector<double> farther = x;
    for (double& v : farther) v *= 1.25;
    if (verdictModel.coverageVector(farther).extrapolation < cov.extrapolation) ++monoErrors;
  }
  formal::LawCheck verdict;
  verdict.law = "domain.verdict";
  verdict.leanDeclaration = "Trech.Methods.Domain.extrap_eq_zero_iff";
  verdict.kind = "invariant";
  verdict.samples = samples;
  verdict.violations = verdictErrors + monoErrors;
  verdict.passed = verdict.violations == 0 && inside > 200 && outside > 200;
  verdict.detail = std::to_string(inside) + " in domain, " + std::to_string(outside) + " out, " +
                   std::to_string(verdictErrors) + " verdict and " + std::to_string(monoErrors) +
                   " monotonicity violations";
  expect(verdict);
  expect(formal::checkAgreement("domain.extrapolation_exact", "Trech.Methods.Domain.le_extrap", fullExtrap,
                                engineExtrap, 0.0, 0.0));

  // nonfinite_out_of_domain: NaN or an infinity in any slot names that input, and only it,
  // with infinite extrapolation.
  std::size_t nonfiniteSamples = 0, nonfiniteErrors = 0;
  for (double bad : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                     -std::numeric_limits<double>::infinity()})
    for (std::size_t slot = 0; slot < names.size(); ++slot) {
      std::vector<double> x(names.size(), 0.0);
      x[slot] = bad;
      const auto cov = verdictModel.coverageVector(x);
      ++nonfiniteSamples;
      if (cov.inDomain || cov.outOfDomainInputs != std::vector<std::string>{names[slot]} ||
          !std::isinf(cov.extrapolation) || cov.extrapolation < 0.0)
        ++nonfiniteErrors;
    }
  formal::LawCheck nonfinite;
  nonfinite.law = "domain.nonfinite";
  nonfinite.leanDeclaration = "Trech.Methods.Domain.nonfinite_out_of_domain";
  nonfinite.kind = "invariant";
  nonfinite.samples = nonfiniteSamples;
  nonfinite.violations = nonfiniteErrors;
  nonfinite.passed = nonfiniteErrors == 0;
  nonfinite.detail = std::to_string(nonfiniteErrors) + " non-finite inputs not named out of domain";
  expect(nonfinite);

  // Occupancy bin: the engine's bin contains x for values at, just below and just above every
  // edge, and for interior values; the uncorrected scaled index does not.
  auto edge = [](int k, double lo, double hi, int n) {
    return k >= n ? hi : static_cast<double>(k) * ((hi - lo) / n) + lo;
  };
  auto contains = [&](int b, double x, double lo, double hi, int n) {
    return b >= 0 && b < n && edge(b, lo, hi, n) <= x && (b + 1 == n || x < edge(b + 1, lo, hi, n));
  };
  std::size_t binSamples = 0, binErrors = 0, guessFar = 0, rawErrors = 0;
  std::string binDetail;
  for (int trial = 0; trial < 3000; ++trial) {
    const double lo = (uniform() * 2.0 - 1.0) * std::pow(10.0, 3.0 * uniform() - 1.0);
    const double hi = lo + std::pow(10.0, 4.0 * uniform() - 2.0);
    const int n = 2 + static_cast<int>(uniform() * 20.0);
    std::vector<double> xs;
    for (int k = 0; k <= n; ++k) {
      const double e = edge(k, lo, hi, n);
      xs.insert(xs.end(), {e, std::nextafter(e, -INFINITY), std::nextafter(e, INFINITY)});
    }
    for (int k = 0; k < 8; ++k) xs.push_back(lo + (hi - lo) * uniform());
    for (double x : xs) {
      if (x < lo || x > hi) continue;
      ++binSamples;
      const int b = trech::ml::GenericSurrogate::occupancyBin(x, lo, hi, n);
      if (!contains(b, x, lo, hi, n)) {
        ++binErrors;
        if (binDetail.empty()) binDetail = "bin does not contain x at sample " + std::to_string(binSamples);
      }
      const int raw = std::clamp(static_cast<int>((x - lo) / (hi - lo) * n), 0, n - 1);
      if (std::abs(raw - b) > 1) ++guessFar;  // correct_spec's hypothesis: guess at most one off
      if (!contains(raw, x, lo, hi, n)) ++rawErrors;
    }
  }
  formal::LawCheck bins;
  bins.law = "domain.bin_contains";
  bins.leanDeclaration = "Trech.Methods.Domain.correct_spec";
  bins.kind = "invariant";
  bins.samples = binSamples;
  bins.violations = binErrors + guessFar;
  bins.passed = bins.violations == 0;
  bins.detail = binDetail.empty() ? std::to_string(rawErrors) + " uncorrected indices off by one" : binDetail;
  expect(bins);
  std::printf("domain.raw_index_events                  %zu of %zu uncorrected indices off by one\n", rawErrors,
              binSamples);
  formal::LawCheck raw;
  raw.law = "domain.raw_index_negative_control";
  raw.kind = "invariant";
  raw.samples = binSamples;
  raw.violations = rawErrors;
  raw.passed = rawErrors == 0;
  raw.detail = std::to_string(rawErrors) + " uncorrected indices outside their bin";
  expect(raw, false);

  // training_value_not_starved, through the engine's starved flag: training values sit on and
  // around the edges of a few bins; counts are built by containment alone (no index formula).
  const double lo = 0.1, hi = 0.7;
  const int n = 8;
  std::vector<double> train;
  for (int k : {2, 5}) {  // bins 3 and 6 stay empty
    const double e = edge(k, lo, hi, n);
    train.insert(train.end(), {e, std::nextafter(e, -INFINITY), std::nextafter(e, INFINITY)});
  }
  train.insert(train.end(), {lo, hi});
  std::vector<int> counts(n, 0);
  for (double t : train)
    for (int b = 0; b < n; ++b)
      if (contains(b, t, lo, hi, n)) ++counts[b];
  const nlohmann::json binSpec = {
      {"model", "generic_surrogate_v1"},
      {"input_features", {"x"}},
      {"output_features", {"o"}},
      {"input_mean", {0.4}},
      {"input_std", {0.2}},
      {"input_domain",
       {{"standardized_radius", {1.5}},
        {"input_min", {lo}},
        {"input_max", {hi}},
        {"occupancy", {{"bins", n}, {"counts", nlohmann::json::array({counts})}}}}},
      {"layers", {{{"weights", {{1.0}}}, {"bias", {0.0}}, {"activation", "none"}}}}};
  const auto binPath = (fixture.path() / "bins.json").string();
  std::ofstream(binPath) << binSpec;
  trech::ml::GenericSurrogate binModel;
  if (!binModel.load(binPath) || !binModel.hasOccupancy()) throw std::runtime_error("Could not load bin model");
  std::size_t starvedTrain = 0, emptyBins = 0, starvedProbes = 0;
  for (double t : train) starvedTrain += !binModel.coverageVector({t}).starvedInputs.empty();
  for (int b = 0; b < n; ++b) {
    if (counts[b] != 0) continue;
    ++emptyBins;
    const double mid = 0.5 * (edge(b, lo, hi, n) + edge(b + 1, lo, hi, n));
    starvedProbes += !binModel.coverageVector({mid}).starvedInputs.empty();
  }
  formal::LawCheck notStarved;
  notStarved.law = "domain.training_not_starved";
  notStarved.leanDeclaration = "Trech.Methods.Domain.training_value_not_starved";
  notStarved.kind = "invariant";
  notStarved.samples = train.size();
  notStarved.violations = starvedTrain + (emptyBins - starvedProbes);
  notStarved.passed = notStarved.violations == 0 && emptyBins > 0;
  notStarved.detail = std::to_string(starvedTrain) + " training values starved; " + std::to_string(starvedProbes) +
                      " of " + std::to_string(emptyBins) + " empty bins flagged";
  expect(notStarved);
}

int occupancyBinsMode(const char* path) {
  // For tests/test_occupancy_bins.py: each line "x lo hi n" -> the engine's bin.
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    char* end = nullptr;
    const double x = std::strtod(line.c_str(), &end);
    const double lo = std::strtod(end, &end);
    const double hi = std::strtod(end, &end);
    const int n = static_cast<int>(std::strtol(end, &end, 10));
    std::printf("%d\n", trech::ml::GenericSurrogate::occupancyBin(x, lo, hi, n));
  }
  return 0;
}

int recordedArbitrationMode(const char* emitsPath, const char* statePath, const char* reportPath) {
  // For scripts/validate_field_transfer.py: the calls a frozen field deployment recorded
  // (`arbitration_record` in its field_evolution emits, --param record_field_arbitration=true)
  // against the state it was restored from (tests/recorded_arbitration.hpp).
  std::ifstream stateIn(statePath);
  if (!stateIn) throw std::runtime_error(std::string("cannot read ") + statePath);
  auto state = nlohmann::json::parse(stateIn);
  if (state.value("format", "") == "trech_field_evolution_v1") state = state.at("arbiter");
  std::ifstream in(emitsPath);
  if (!in) throw std::runtime_error(std::string("cannot read ") + emitsPath);
  std::vector<trech::ml::ArbitrationRecord> records;
  std::string line;
  while (std::getline(in, line)) {
    // Skip the other tags unparsed: a scenario's own frames are most of the file.
    if (line.find("trech_arbitration_record_v1") == std::string::npos) continue;
    records.push_back(trech::ml::arbitrationRecordFromJson(nlohmann::json::parse(line).at("payload").at("arbitration_record")));
  }
  if (records.empty()) throw std::runtime_error(std::string("no arbitration record in ") + emitsPath);
  const auto outcome = recorded_arbitration::check(records, state);
  std::printf("recorded arbitration: %zu calls, %zu elements, %zu unseen, %zu learned, %zu abstentions; policy %s, leader %s; "
              "decided by own errors %zu (mean reading in use on %zu calls), by near laws %zu, by a trusted leader %zu, by the prior %zu; a learning restore "
              "would choose differently on %zu elements\n",
              outcome.calls, outcome.elements, outcome.unseen, outcome.learned, outcome.abstentions, outcome.policy.c_str(),
              outcome.leader.c_str(), outcome.byLastError, outcome.meanCalls, outcome.byNearLaw, outcome.byTrusted, outcome.prior, outcome.learningDiverges);
  nlohmann::json checks = nlohmann::json::array();
  for (const auto& c : outcome.checks) { expect(c); checks.push_back(c.toJson()); }
  if (reportPath) {
    std::ofstream report(reportPath);
    report << nlohmann::json{{"format", "trech_recorded_arbitration_v1"}, {"passed", failures == 0}, {"calls", outcome.calls},
                             {"elements", outcome.elements}, {"unseen", outcome.unseen}, {"learned", outcome.learned},
                             {"abstentions", outcome.abstentions}, {"by_last_error", outcome.byLastError},
                             {"mean_reading_calls", outcome.meanCalls}, {"by_near_law", outcome.byNearLaw}, {"by_trusted", outcome.byTrusted}, {"by_prior", outcome.prior}, {"policy", outcome.policy}, {"leader", outcome.leader},
                             {"learning_restore_differs", outcome.learningDiverges}, {"checks", checks}}.dump(2) << "\n";
    if (!report) throw std::runtime_error(std::string("cannot write ") + reportPath);
  }
  return failures ? 1 : 0;
}

// Every rival-set report with a record inside one emitted payload, wherever the scenario put it.
void collectRivalRecords(const nlohmann::json& j, std::map<std::string, std::vector<trech::ml::ArbitrationRecord>>& sets) {
  if (j.is_object() && j.contains("arbitration_record") && j.contains("set")) {
    sets[j.at("set").get<std::string>()].push_back(trech::ml::arbitrationRecordFromJson(j.at("arbitration_record")));
    return;
  }
  if (j.is_object() || j.is_array())
    for (const auto& child : j) if (child.is_structured()) collectRivalRecords(child, sets);
}

int recordedRivalsMode(const char* emitsPath, const char* statePath, const char* reportPath) {
  // The rival-operator choices a run recorded (`record_arbitration: true` of ctx.evolve, ctx.react,
  // ctx.cascade or ctx.interact, emitted by the scenario) against the arbiter's laws, one rival set
  // at a time. With a state (trech_rival_arbitration_pools_v1) the run deployed it frozen
  // (recorded_arbitration::check); with "-" the run learned from its first call (checkLearning).
  const bool learning = std::string(statePath) == "-";
  nlohmann::json state;
  if (!learning) {
    std::ifstream in(statePath);
    if (!in) throw std::runtime_error(std::string("cannot read ") + statePath);
    state = nlohmann::json::parse(in);
    if (state.value("format", "") != "trech_rival_arbitration_pools_v1")
      throw std::runtime_error("expected a trech_rival_arbitration_pools_v1 state");
  }
  std::ifstream in(emitsPath);
  if (!in) throw std::runtime_error(std::string("cannot read ") + emitsPath);
  std::map<std::string, std::vector<trech::ml::ArbitrationRecord>> sets;
  std::string line;
  while (std::getline(in, line)) {
    if (line.find("trech_arbitration_record_v1") == std::string::npos) continue;
    collectRivalRecords(nlohmann::json::parse(line).at("payload"), sets);
  }
  if (sets.empty()) throw std::runtime_error(std::string("no rival arbitration record in ") + emitsPath);
  nlohmann::json out = nlohmann::json::object();
  for (const auto& [key, records] : sets) {
    nlohmann::json checks = nlohmann::json::array(), entry;
    const auto keep = [&](const std::vector<formal::LawCheck>& all) {
      for (const auto& c : all) { expect(c); checks.push_back(c.toJson()); }
    };
    if (learning) {
      const auto o = recorded_arbitration::checkLearning(records);
      std::printf("recorded rivals %s: learned over %zu calls (%zu graded, %zu separate the rivals), %zu elements; "
                  "prior on %zu calls, learned policy on %zu; last leader %s\n",
                  key.c_str(), o.calls, o.graded, o.separating, o.elements, o.priorCalls, o.learnedCalls, o.leader.c_str());
      keep(o.checks);
      entry = {{"calls", o.calls}, {"elements", o.elements}, {"graded_calls", o.graded}, {"separating_calls", o.separating},
               {"prior_calls", o.priorCalls}, {"learned_policy_calls", o.learnedCalls}, {"leader", o.leader}};
    } else {
      const nlohmann::json* arbiter = nullptr;
      for (const auto& pool : state.at("pools"))
        if (pool.at("sets").contains(key)) {
          if (arbiter) throw std::runtime_error("two pools hold the rival set " + key);
          arbiter = &pool.at("sets").at(key).at("arbiter");
        }
      if (!arbiter) throw std::runtime_error("the state does not hold the rival set " + key);
      const auto o = recorded_arbitration::check(records, *arbiter);
      std::printf("recorded rivals %s: deployed frozen over %zu calls, %zu elements, %zu unseen (a trusted method on %zu, the prior on %zu), %zu learned; policy %s, leader %s; "
                  "a learning restore would choose differently on %zu elements\n",
                  key.c_str(), o.calls, o.elements, o.unseen, o.byTrusted, o.prior, o.learned, o.policy.c_str(), o.leader.c_str(), o.learningDiverges);
      keep(o.checks);
      entry = {{"calls", o.calls}, {"elements", o.elements}, {"unseen", o.unseen}, {"learned", o.learned},
               {"abstentions", o.abstentions}, {"by_near_law", o.byNearLaw}, {"by_trusted", o.byTrusted}, {"by_prior", o.prior},
               {"policy", o.policy}, {"leader", o.leader}, {"learning_restore_differs", o.learningDiverges}};
    }
    entry["checks"] = checks;
    out[key] = entry;
  }
  if (reportPath) {
    std::ofstream report(reportPath);
    report << nlohmann::json{{"format", "trech_recorded_rivals_v1"}, {"passed", failures == 0},
                             {"mode", learning ? "learning" : "frozen"}, {"sets", out}}.dump(2) << "\n";
    if (!report) throw std::runtime_error(std::string("cannot write ") + reportPath);
  }
  return failures ? 1 : 0;
}

void routePairs() {
  // Trech.Methods.Route on DomainLearner: three affine regimes (splits), then one shared law
  // (merges). Per call: every routed row is in a current domain, the domains' element counts add
  // up to the batch (card_routed), rows whose pre-refinement domain survived keep it
  // (route_replace), and walking the exported tree as Route.route gives every row's domain.
  trech::ml::DomainLearnerOptions o;
  o.features = {"a", "b"};
  o.targets = {"y"};
  o.seed = 7;
  o.capacity.maxDomains = 12;
  o.capacity.bufferRows = 2048;
  o.capacity.splitCandidates = 32;
  o.capacity.basisDegree = 1;
  o.minElements = 24;
  o.mergeCooldown = 3;
  trech::ml::DomainLearner learner(o);
  std::uint64_t state = 21;
  auto uniform = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(state >> 11) * 0x1.0p-53;
  };
  std::size_t rows = 0, kept = 0, rerouted = 0, splits = 0, merges = 0;
  std::size_t memberViolations = 0, countViolations = 0, localityViolations = 0, treeViolations = 0;
  for (int call = 0; call < 80; ++call) {
    trech::ml::DomainLearnerBatch batch;
    batch.time = call;
    batch.count = 400;
    for (std::size_t i = 0; i < batch.count; ++i) {
      const double a = uniform(), b = uniform();
      const int regime = call >= 25 ? 0 : a < 0.4 ? 0 : b < 0.5 ? 1 : 2;
      batch.features.insert(batch.features.end(), {a, b});
      batch.targets.push_back(regime == 0 ? 1.0 + 2.0 * a - b : regime == 1 ? -3.0 + 0.5 * a + 4.0 * b : 2.0 - 1.5 * a + 0.2 * b);
    }
    const auto r = learner.update(batch);
    for (const auto& e : r.events) { splits += e.type == "split"; merges += e.type == "merge"; }
    std::set<int> current;
    std::size_t counted = 0;
    for (const auto& d : r.domains) { current.insert(d.id); counted += d.elements; }
    if (counted != batch.count) ++countViolations;
    const auto tree = learner.exportState(false).at("nodes");
    for (std::size_t i = 0; i < batch.count; ++i) {
      ++rows;
      const int before = r.predictionDomains[i], after = r.elementDomains[i];
      if (!current.count(after)) ++memberViolations;
      if (current.count(before)) { ++kept; if (after != before) ++localityViolations; }
      else ++rerouted;
      std::size_t n = 0;  // Route.route over the exported tree
      while (!tree[n].contains("leaf")) {
        double s = 0.0;
        const auto direction = tree[n].at("direction").get<std::vector<double>>();
        for (std::size_t f = 0; f < 2; ++f) s += direction[f] * batch.features[i * 2 + f];
        n = tree[n].at(s <= tree[n].at("threshold").get<double>() ? "left" : "right").get<std::size_t>();
      }
      if (tree[n].at("leaf").get<int>() != after) ++treeViolations;
    }
  }
  if (splits < 2 || merges < 1 || rerouted == 0) {
    throw std::runtime_error("Route conformance needs splits and merges (splits " + std::to_string(splits) +
                             ", merges " + std::to_string(merges) + ")");
  }
  auto verdict = [&](const char* law, const char* lean, const char* kind, std::size_t samples, std::size_t violations) {
    formal::LawCheck c;
    c.law = law;
    c.leanDeclaration = lean;
    c.kind = kind;
    c.samples = samples;
    c.violations = violations;
    c.passed = violations == 0;
    if (!c.passed) c.detail = std::to_string(violations) + " violations";
    expect(c);
  };
  verdict("route.row_in_current_domain", "Trech.Methods.Route.Tree.route_mem_ids", "invariant", rows, memberViolations);
  verdict("route.counts_add_up", "Trech.Methods.Route.Tree.card_routed", "invariant", 80, countViolations);
  verdict("route.refinement_keeps_other_rows", "Trech.Methods.Route.Tree.route_replace", "invariant", kept, localityViolations);
  verdict("route.exported_tree_routes", "Trech.Methods.Route.Tree.mem_region_iff", "agreement", rows, treeViolations);
  // Negative control: the rows of split or merged domains do move, so demanding that every row keep
  // its pre-refinement domain fails.
  formal::LawCheck everyRow;
  everyRow.law = "route.every_row_kept_negative_control";
  everyRow.kind = "invariant";
  everyRow.samples = rows;
  everyRow.violations = rerouted;
  everyRow.passed = rerouted == 0;
  expect(everyRow, false);
  std::printf("%-40s %zu splits, %zu merges, %zu rows kept, %zu rerouted\n", "route.events", splits, merges, kept, rerouted);
}

void setPoolPairs() {
  // Trech.Methods.SetPool on GenericSurrogate::predictSet: the committed set-network fixtures
  // (DeepSets with a max pool, message passing with a sum aggregate and a mean pool) and their
  // sum/mean/max and aggregate variants, evaluated under all 24 orders of their four element
  // blocks. Max pools are exact; sums round in a different order, so a tolerance is stated.
  const std::string dir = std::string(TRECH_SOURCE_DIR) + "/tests/fixtures/ml_set_networks/";
  const auto rows = nlohmann::json::parse(std::ifstream(dir + "expected.json")).at("rows")
                        .get<std::vector<std::vector<double>>>();
  const trech::test::TemporaryDirectory fixture;
  struct Variant { std::string kind, pool, aggregate; };
  const std::vector<Variant> variants = {{"deepsets", "max", ""}, {"deepsets", "sum", ""}, {"deepsets", "mean", ""},
                                         {"mpnn", "mean", "sum"}, {"mpnn", "max", "mean"}, {"mpnn", "sum", "sum"}};
  for (const auto& v : variants) {
    auto spec = nlohmann::json::parse(std::ifstream(dir + v.kind + ".json"));
    spec["network"]["pool"] = v.pool;
    if (!v.aggregate.empty()) spec["network"]["aggregate"] = v.aggregate;
    const std::string label = v.kind + "/" + v.pool + (v.aggregate.empty() ? "" : "/" + v.aggregate);
    const auto path = (fixture.path() / (v.kind + "_" + v.pool + "_" + v.aggregate + ".json")).string();
    std::ofstream(path) << spec;
    trech::ml::GenericSurrogate model;
    if (!model.load(path)) throw std::runtime_error("Set-network variant failed to load: " + label);
    const std::size_t E = spec["network"]["elements"], F = spec["network"]["element_features"];
    const std::size_t mask = spec["network"]["mask_feature"];
    trech::ml::GenericSurrogate::Workspace workspace;
    std::vector<double> original, permuted;
    std::vector<std::size_t> order(E);
    for (const auto& row : rows) {
      double reference = 0.0;
      if (!model.predictInto(row.data(), row.size(), &reference, 1, workspace)) {
        throw std::runtime_error("Set-network variant failed to predict: " + label);
      }
      std::iota(order.begin(), order.end(), 0);
      do {
        auto shuffled = row;
        for (std::size_t e = 0; e < E; ++e)
          std::copy(row.begin() + static_cast<long>(order[e] * F), row.begin() + static_cast<long>((order[e] + 1) * F),
                    shuffled.begin() + static_cast<long>(e * F));
        double out = 0.0;
        model.predictInto(shuffled.data(), shuffled.size(), &out, 1, workspace);
        original.push_back(reference);
        permuted.push_back(out);
      } while (std::next_permutation(order.begin(), order.end()));
    }
    const bool exact = v.pool == "max" && (v.kind == "deepsets");
    expect(formal::checkAgreement("set.permutation_invariance",
                                  v.kind == "mpnn" ? "Trech.Methods.SetPool.mpnnRound_perm"
                                                   : "Trech.Methods.SetPool.deepSets_perm",
                                  original, permuted, 0.0, exact ? 0.0 : 1e-12));
    // An absent element (raw mask <= 0.5) takes no part: its other features may change freely.
    std::vector<double> kept, changed;
    for (const auto& row : rows) {
      for (std::size_t e = 0; e < E; ++e) {
        if (row[e * F + mask] > 0.5) continue;
        auto moved = row;
        for (std::size_t f = 0; f < F; ++f)
          if (f != mask) moved[e * F + f] = 37.0 * static_cast<double>(f + 1) - 11.0;
        double a = 0.0, b = 0.0;
        model.predictInto(row.data(), row.size(), &a, 1, workspace);
        model.predictInto(moved.data(), moved.size(), &b, 1, workspace);
        kept.push_back(a);
        changed.push_back(b);
      }
    }
    if (kept.empty()) throw std::runtime_error("Set-network fixtures need an absent element: " + label);
    expect(formal::checkAgreement("set.absent_element_ignored", "Trech.Methods.SetPool.sumPool_update_absent", kept,
                                  changed, 0.0, 0.0));
  }
  // The hypothesis: element slots share input standardisation. A model whose slot 2 differs is
  // refused at load, because permuting its blocks would change the standardised inputs.
  auto untied = nlohmann::json::parse(std::ifstream(dir + "deepsets.json"));
  const std::size_t F = untied["network"]["element_features"];
  untied["input_mean"][2 * F] = untied["input_mean"][2 * F].get<double>() + 0.25;
  const auto untiedPath = (fixture.path() / "untied.json").string();
  std::ofstream(untiedPath) << untied;
  trech::ml::GenericSurrogate refused;
  const bool loaded = refused.load(untiedPath);
  const bool noted = refused.note().find("share input_mean/input_std") != std::string::npos;
  expect(formal::checkAgreement("set.shared_slot_standardisation", "Trech.Methods.SetPool.deepSets_perm",
                                {loaded ? 1.0 : 0.0, noted ? 1.0 : 0.0}, {0.0, 1.0}, 0.0, 0.0));
}

void outputLinkPairs() {
  // Trech.Methods.OutputLink on GenericSurrogate::predictInto: a v2 model whose two outputs are
  // the input itself (unit weights, mean 0, std 1) through exp and sigmoid, swept over encoded
  // values. Strict bounds are checked where doubles can hold them: exp is normal above -708
  // and the sigmoid stays inside (0, 1) for |v| <= 36. The round trips use the trainer's own
  // encodings (log y; log p - log1p(-p)).
  const trech::test::TemporaryDirectory fixture;
  const auto path = (fixture.path() / "links.json").string();
  std::ofstream(path) << nlohmann::json{
      {"model", "generic_surrogate_v2"}, {"input_features", {"v"}}, {"output_features", {"positive", "fraction"}},
      {"output_mean", {0.0, 0.0}}, {"output_std", {1.0, 1.0}}, {"output_transforms", {"exp", "sigmoid"}},
      {"network", {{"layers", {{{"weights", {{1.0}, {1.0}}}, {"bias", {0.0, 0.0}}, {"activation", "none"}}}}}}};
  trech::ml::GenericSurrogate model;
  if (!model.load(path)) throw std::runtime_error("Output-link model failed to load: " + model.note());
  std::vector<double> positive, logistic, reference, inside, rises, y;
  double previous = -1.0;
  std::size_t saturated = 0, underflowed = 0, refused = 0;
  for (int k = -8000; k <= 8000; ++k) {
    const double v = k * 0.1;  // -800 .. 800
    if (!model.predictVector({v}, &y)) {
      // exp overflows above ~709.78: the engine refuses the whole prediction, never publishes inf.
      if (v > 709.7) { ++refused; continue; }
      throw std::runtime_error("Output-link prediction failed at " + std::to_string(v));
    }
    if (v >= -708.0) positive.push_back(y[0] > 0.0 ? 1.0 : 0.0);
    else if (y[0] == 0.0) ++underflowed;
    if (std::abs(v) <= 700.0) {
      logistic.push_back(y[1]);
      reference.push_back(1.0 / (1.0 + std::exp(-v)));
    }
    if (std::abs(v) <= 36.0) inside.push_back(y[1] > 0.0 && y[1] < 1.0 ? 1.0 : 0.0);
    else if (y[1] == 0.0 || y[1] == 1.0) ++saturated;
    rises.push_back(y[1] >= previous ? 1.0 : 0.0);
    previous = y[1];
  }
  expect(formal::checkAgreement("model.exp_output_positive", "Trech.Methods.OutputLink.exp_output_pos", positive,
                                std::vector<double>(positive.size(), 1.0), 0.0, 0.0));
  expect(formal::checkAgreement("model.sigmoid_logistic", "Trech.Methods.OutputLink.stableSigmoid_eq", logistic,
                                reference, 1e-300, 4e-16));
  expect(formal::checkAgreement("model.sigmoid_open_interval", "Trech.Methods.OutputLink.stableSigmoid_mem", inside,
                                std::vector<double>(inside.size(), 1.0), 0.0, 0.0));
  expect(formal::checkAgreement("model.sigmoid_monotone", "Trech.Methods.OutputLink.stableSigmoid_strictMono", rises,
                                std::vector<double>(rises.size(), 1.0), 0.0, 0.0));
  // Round trips through the trainer's encodings.
  std::vector<double> decoded, labels;
  for (int k = 1; k < 2000; ++k) {
    const double p = std::pow(10.0, -12.0 + 12.0 * k / 2000.0) * (k % 2 ? 1.0 : 0.5);
    for (double label : {p, 1.0 - p}) {
      if (!(label > 0.0 && label < 1.0)) continue;
      if (!model.predictVector({std::log(label) - std::log1p(-label)}, &y)) throw std::runtime_error("logit decode failed");
      decoded.push_back(y[1]); labels.push_back(label);
    }
    const double positiveLabel = std::pow(10.0, -300.0 + 600.0 * k / 2000.0);
    if (!model.predictVector({std::log(positiveLabel)}, &y)) throw std::runtime_error("log decode failed");
    decoded.push_back(y[0]); labels.push_back(positiveLabel);
  }
  expect(formal::checkAgreement("model.link_roundtrip", "Trech.Methods.OutputLink.sigmoid_logit_roundtrip", decoded,
                                labels, 1e-16, 1e-12));
  std::printf("%-40s %zu exp underflows to 0 below -708, %zu overflows refused above 709.7, %zu sigmoid "
              "saturations beyond |v| = 36\n",
              "model.output_link_float_limits", underflowed, refused, saturated);
  if (refused == 0) {
    std::printf("model.exp_overflow_refused FAIL (an overflowing exp output was published)\n");
    ++failures;
  }
}

void absentSlotPairs() {
  // Trech.Methods.AbsentSlot on GenericSurrogate::coverageVector: every slot of the committed
  // lift fixtures filled the way GroupHierarchy::run fills an absent slot (present = 0, every
  // other member feature its input mean, context at its mean). A mean-filled feature is never
  // named out of domain; a slot training saw absent (its trained mask minimum is 0) has neither
  // its mask named nor a starved feature. Where training never saw the slot absent the mask may
  // be named (the radius is symmetric, so it need not be) and a mean fill may be starved.
  const std::string dir = std::string(TRECH_SOURCE_DIR) + "/tests/fixtures/ml_group_hierarchy/";
  std::vector<double> meanFillNamed, seenMaskNamed, seenStarved;
  std::size_t masks = 0, unseenSlots = 0, unseenMaskNamed = 0, unseenStarved = 0;
  for (const std::string name : {"cell", "block", "system"}) {
    const auto spec = nlohmann::json::parse(std::ifstream(dir + name + ".json"));
    trech::ml::GenericSurrogate model;
    if (!model.load(dir + name + ".json")) throw std::runtime_error("Lift fixture failed to load: " + name);
    const std::size_t E = spec["network"]["elements"], F = spec["network"]["element_features"];
    const std::size_t mask = spec["network"]["mask_feature"];
    const auto names = spec["input_features"].get<std::vector<std::string>>();
    const auto mean = spec["input_mean"].get<std::vector<double>>();
    const auto lo = spec["input_domain"]["input_min"].get<std::vector<double>>();
    std::vector<double> row = mean;
    for (std::size_t s = 0; s < E; ++s) row[s * F + mask] = 0.0;
    const auto cov = model.coverageVector(row);
    const std::set<std::string> out(cov.outOfDomainInputs.begin(), cov.outOfDomainInputs.end());
    const std::set<std::string> starved(cov.starvedInputs.begin(), cov.starvedInputs.end());
    for (std::size_t s = 0; s < E; ++s) {
      const bool trainedAbsent = lo[s * F + mask] <= 0.0;
      for (std::size_t f = 0; f < F; ++f) {
        const auto& n = names[s * F + f];
        if (f == mask) {
          ++masks;
          if (trainedAbsent) {
            seenMaskNamed.push_back(out.count(n) ? 1.0 : 0.0);
          } else if (out.count(n)) {
            ++unseenMaskNamed;
          }
        } else {
          meanFillNamed.push_back(out.count(n) ? 1.0 : 0.0);
        }
        if (trainedAbsent) {
          seenStarved.push_back(starved.count(n) ? 1.0 : 0.0);
        } else if (starved.count(n)) {
          ++unseenStarved;
        }
      }
      if (!trainedAbsent) ++unseenSlots;
    }
  }
  expect(formal::checkAgreement("set.absent_fill_in_domain", "Trech.Methods.AbsentSlot.fill_mean_in_domain",
                                meanFillNamed, std::vector<double>(meanFillNamed.size(), 0.0), 0.0, 0.0));
  expect(formal::checkAgreement("set.absent_mask_needs_trained_absence",
                                "Trech.Methods.AbsentSlot.fill_seen_in_domain", seenMaskNamed,
                                std::vector<double>(seenMaskNamed.size(), 0.0), 0.0, 0.0));
  expect(formal::checkAgreement("set.absent_fill_not_starved", "Trech.Methods.AbsentSlot.fill_seen_not_starved",
                                seenStarved, std::vector<double>(seenStarved.size(), 0.0), 0.0, 0.0));
  // The counterexamples must occur on the fixtures, or the checks above prove nothing about them.
  std::printf("%-40s %zu mean-filled features, %zu masks; %zu slots never trained absent: %zu masks "
              "out of domain, %zu features starved\n",
              "set.absent_slot_counts", meanFillNamed.size(), masks, unseenSlots, unseenMaskNamed,
              unseenStarved);
  if (unseenMaskNamed < 1 || unseenStarved < 1) {
    std::printf("set.absent_slot_counterexamples FAIL (expected an untrained mask and a starved mean fill)\n");
    ++failures;
  }
}

void withholdPairs() {
  // Trech.Methods.Withhold on withholdExtrapolated: two learners see the same drifting batches
  // (late calls reach outside the trained envelope); one withholds. Flagged rows publish NaN for
  // every target, other rows match bit for bit, the count is the flagged rows, withholding twice
  // changes nothing, the applied value selects the caller's law exactly on flagged rows, and the
  // learners' exported states stay identical (the gate acts after the update).
  trech::ml::DomainLearnerOptions o;
  o.features = {"a", "b"};
  o.targets = {"y", "z"};
  o.seed = 11;
  o.capacity.maxDomains = 8;
  o.capacity.bufferRows = 1024;
  o.capacity.basisDegree = 1;
  o.minElements = 24;
  trech::ml::DomainLearner plain(o), gated(o);
  std::uint64_t state = 5;
  auto uniform = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(state >> 11) * 0x1.0p-53;
  };
  const std::size_t t = 2;
  auto same = [](double a, double b) { return (std::isnan(a) && std::isnan(b)) || a == b; };
  std::size_t rows = 0, flaggedRows = 0, unflaggedRows = 0, absentRows = 0, deployed = 0;
  std::size_t flaggedViolations = 0, otherViolations = 0, countViolations = 0, idemViolations = 0;
  std::size_t deployViolations = 0, stateViolations = 0;
  for (int call = 0; call < 60; ++call) {
    trech::ml::DomainLearnerBatch batch;
    batch.time = call;
    batch.count = 200;
    for (std::size_t i = 0; i < batch.count; ++i) {
      const bool far = call >= 40 && i % 2 == 1;
      const double a = far ? 1.0 + 0.6 * uniform() : uniform(), b = uniform();
      batch.features.insert(batch.features.end(), {a, b});
      batch.targets.insert(batch.targets.end(), {1.0 + 2.0 * a - b, -0.5 + 0.3 * a * a + b});
    }
    const auto open = plain.update(batch);
    auto r = gated.update(batch);
    const std::size_t returned = trech::ml::withholdExtrapolated(r, t);
    std::size_t flagged = 0;
    for (std::size_t i = 0; i < batch.count; ++i) {
      ++rows;
      const bool f = open.extrapolated[i] != 0;
      flagged += f;
      bool rowAbsent = true;
      for (std::size_t k = 0; k < t; ++k) {
        const double p = r.predictions[i * t + k], sd = r.predictionStd[i * t + k];
        rowAbsent = rowAbsent && std::isnan(p);
        if (f) {
          if (!std::isnan(p) || !std::isnan(sd)) ++flaggedViolations;
        } else if (!same(p, open.predictions[i * t + k]) || !same(sd, open.predictionStd[i * t + k])) {
          ++otherViolations;
        }
        // deploy: published prediction, else the caller's own law (here -1000 - row).
        const double own = -1000.0 - static_cast<double>(i);
        const double applied = std::isnan(p) ? own : p;
        const bool hasModel = !std::isnan(open.predictions[i * t + k]);
        if (f ? applied != own : (hasModel && applied != open.predictions[i * t + k])) ++deployViolations;
        deployed += f || hasModel;
      }
      flaggedRows += f;
      unflaggedRows += !f;
      absentRows += rowAbsent;
    }
    if (returned != flagged || r.withheldCount != flagged) ++countViolations;
    auto again = r;
    trech::ml::withholdExtrapolated(again, t);
    for (std::size_t j = 0; j < r.predictions.size(); ++j)
      if (!same(again.predictions[j], r.predictions[j]) || !same(again.predictionStd[j], r.predictionStd[j]))
        ++idemViolations;
    if (plain.exportState(true).dump() != gated.exportState(true).dump()) ++stateViolations;
  }
  if (flaggedRows == 0 || unflaggedRows == 0 || absentRows == flaggedRows) {
    throw std::runtime_error("Withhold conformance needs flagged, unflagged and model-less rows (flagged " +
                             std::to_string(flaggedRows) + ", absent " + std::to_string(absentRows) + ")");
  }
  auto verdict = [&](const char* law, const char* lean, const char* kind, std::size_t samples, std::size_t violations) {
    formal::LawCheck c;
    c.law = law;
    c.leanDeclaration = lean;
    c.kind = kind;
    c.samples = samples;
    c.violations = violations;
    c.passed = violations == 0;
    if (!c.passed) c.detail = std::to_string(violations) + " violations";
    expect(c);
  };
  verdict("withhold.flagged_rows_absent", "Trech.Methods.Withhold.withhold_flagged", "invariant", flaggedRows * t,
          flaggedViolations);
  verdict("withhold.other_rows_unchanged", "Trech.Methods.Withhold.withhold_unflagged", "agreement",
          unflaggedRows * t, otherViolations);
  verdict("withhold.count_is_flagged", "Trech.Methods.Withhold.withheld", "invariant", 60, countViolations);
  verdict("withhold.idempotent", "Trech.Methods.Withhold.withhold_idem", "agreement", rows * t, idemViolations);
  verdict("withhold.deploy_selects", "Trech.Methods.Withhold.deploy_flagged", "agreement", deployed, deployViolations);
  verdict("withhold.state_untouched", "", "agreement", 60, stateViolations);
  // Negative control (absent_ne_withheld_example): early rows have no model and publish NaN
  // without being flagged, so the NaN rows outnumber the withheld rows.
  formal::LawCheck nanRows;
  nanRows.law = "withhold.absent_is_withheld_negative_control";
  nanRows.kind = "invariant";
  nanRows.samples = rows;
  nanRows.violations = absentRows - flaggedRows;
  nanRows.passed = absentRows == flaggedRows;
  expect(nanRows, false);
  std::printf("%-40s %zu rows, %zu flagged, %zu without a prediction\n", "withhold.rows", rows, flaggedRows,
              absentRows);
}

void groupPairs() {
  // Trech.Methods.Group on GroupHierarchy::run: the committed three-level lift fixtures (cell,
  // block and system models) with unequal member weights, and an explicit first level. At each
  // level every lower element has one parent, the group weights add up to the lower total, and
  // the weighted first moment of the groups (weight times centroid) equals the lower one.
  const std::string dir = std::string(TRECH_SOURCE_DIR) + "/tests/fixtures/ml_group_hierarchy/";
  trech::ml::GenericSurrogate cell, block, system;
  if (!cell.load(dir + "cell.json") || !block.load(dir + "block.json") || !system.load(dir + "system.json")) {
    throw std::runtime_error("Group-lift fixtures failed to load");
  }
  using Spec = trech::ml::GroupLevelSpec;
  std::vector<Spec> levels(3);
  levels[0] = {"cell", trech::ml::DimensionScale::kNano, &cell, Spec::Grouping::kCell, cell.groupLift().cellSize, {}, 0.0};
  levels[1] = {"block", trech::ml::DimensionScale::kMicro, &block, Spec::Grouping::kCell, block.groupLift().cellSize, {}, 0.0};
  levels[2] = {"system", trech::ml::DimensionScale::kMeso, &system, Spec::Grouping::kAll, 0.0, {}, 4.0};
  const auto expected = nlohmann::json::parse(std::ifstream(dir + "expected.json"));
  std::vector<double> parentsOk, lowerWeight, groupWeight, lowerMoment, groupMoment;
  // Recursion (liftWeight_eq, liftPos_eq_centroid): at every depth a group's weight and centroid
  // equal those of the base elements whose composed ancestor it is, grouped once.
  std::vector<double> deepWeight, directWeight, deepPos, directPos, finitePos, unweightedPos;
  std::size_t levelsChecked = 0, deepLevels = 0;
  auto checkRun = [&](const trech::ml::GroupLiftInput& input, const std::vector<Spec>& specs, bool requireAll) {
    const auto run = trech::ml::GroupHierarchy::run(input, specs);
    if (requireAll && run.levelsRun != specs.size()) throw std::runtime_error("Group lift stopped: " + run.stopReason);
    std::vector<double> w = input.weights, p = input.positions;
    std::vector<long long> ancestor(input.count);
    for (std::size_t i = 0; i < input.count; ++i) ancestor[i] = static_cast<long long>(i);
    std::size_t depth = 0;
    for (const auto& lr : run.levels) {
      if (!lr.ran) break;
      ++depth;
      if (lr.parent.size() != w.size()) throw std::runtime_error("Group lift parent size mismatch");
      for (auto& a : ancestor) a = lr.parent[static_cast<std::size_t>(a)];
      std::vector<double> bw(lr.groups, 0.0), bm(lr.groups * 3, 0.0);
      for (std::size_t i = 0; i < input.count; ++i) {
        const auto g = static_cast<std::size_t>(ancestor[i]);
        bw[g] += input.weights[i];
        for (std::size_t a = 0; a < 3; ++a) bm[g * 3 + a] += input.weights[i] * input.positions[i * 3 + a];
      }
      for (std::size_t g = 0; g < lr.groups; ++g) {
        deepWeight.push_back(lr.weights[g]);
        directWeight.push_back(bw[g]);
        for (std::size_t a = 0; a < 3; ++a) {
          const double pos = lr.positions[g * 3 + a];
          finitePos.push_back(std::isfinite(pos) ? 1.0 : 0.0);
          if (depth < 2) continue;
          deepPos.push_back(pos);
          directPos.push_back(bm[g * 3 + a] / bw[g]);
        }
      }
      if (depth >= 2) {
        // Negative control: the unweighted mean of the lower level's centroids, the rule the
        // recursion would break if a level dropped the member weights.
        std::vector<double> sum(lr.groups * 3, 0.0), n(lr.groups, 0.0);
        for (std::size_t m = 0; m < lr.parent.size(); ++m) {
          const auto g = static_cast<std::size_t>(lr.parent[m]);
          n[g] += 1.0;
          for (std::size_t a = 0; a < 3; ++a) sum[g * 3 + a] += p[m * 3 + a];
        }
        for (std::size_t g = 0; g < lr.groups; ++g)
          for (std::size_t a = 0; a < 3; ++a) unweightedPos.push_back(sum[g * 3 + a] / n[g]);
        ++deepLevels;
      }
      std::vector<long long> seen(lr.groups, 0);
      bool ok = lr.parent.size() == w.size();
      for (long long g : lr.parent) {
        ok = ok && g >= 0 && static_cast<std::size_t>(g) < lr.groups;
        if (ok) ++seen[static_cast<std::size_t>(g)];
      }
      for (std::size_t g = 0; ok && g < lr.groups; ++g) ok = seen[g] == lr.memberCount[g] && seen[g] > 0;
      parentsOk.push_back(ok ? 1.0 : 0.0);
      lowerWeight.push_back(formal::compensatedSum(w.data(), w.size()));
      groupWeight.push_back(formal::compensatedSum(lr.weights.data(), lr.weights.size()));
      for (int a = 0; a < 3; ++a) {
        double lower = 0.0, upper = 0.0;
        for (std::size_t i = 0; i < w.size(); ++i) lower += w[i] * p[i * 3 + static_cast<std::size_t>(a)];
        for (std::size_t g = 0; g < lr.groups; ++g) upper += lr.weights[g] * lr.positions[g * 3 + static_cast<std::size_t>(a)];
        lowerMoment.push_back(lower);
        groupMoment.push_back(upper);
      }
      w = lr.weights;
      p = lr.positions;
      ++levelsChecked;
    }
  };
  for (const auto& c : expected.at("cases")) {
    trech::ml::GroupLiftInput input;
    input.featureNames = {"q"};
    input.features = c.at("features").at("q").get<std::vector<double>>();
    input.count = input.features.size();
    input.hasPositions = true;
    const auto x = c.at("positions").at("x").get<std::vector<double>>();
    const auto y = c.at("positions").at("y").get<std::vector<double>>();
    const auto z = c.at("positions").at("z").get<std::vector<double>>();
    for (std::size_t i = 0; i < input.count; ++i) {
      input.positions.insert(input.positions.end(), {x[i], y[i], z[i]});
      input.weights.push_back(0.5 + 0.37 * static_cast<double>(i % 5));
    }
    input.context["g"] = c.at("context").at("g").get<double>();
    checkRun(input, levels, true);
    auto explicitLevels = levels;  // an explicit first level: groups of four by index
    explicitLevels[0].grouping = Spec::Grouping::kExplicit;
    explicitLevels[0].length = 1.0;
    for (std::size_t i = 0; i < input.count; ++i) explicitLevels[0].groupIds.push_back(static_cast<long long>(i / 4));
    checkRun(input, explicitLevels, false);
  }
  if (levelsChecked < 6) throw std::runtime_error("Group-lift conformance checked too few levels");
  expect(formal::checkAgreement("group.member_unique", "Trech.Methods.Group.mem_group_unique", parentsOk,
                                std::vector<double>(parentsOk.size(), 1.0), 0.0, 0.0));
  expect(formal::checkAgreement("group.weight_conserved", "Trech.Methods.Group.sum_groupWeight", lowerWeight,
                                groupWeight, 0.0, 1e-14));
  expect(formal::checkAgreement("group.moment_conserved", "Trech.Methods.Group.sum_weight_centroid", lowerMoment,
                                groupMoment, 1e-13, 1e-13));
  if (deepLevels < 4) throw std::runtime_error("Group-lift recursion checked too few levels");
  expect(formal::checkAgreement("group.lift_weight_direct", "Trech.Methods.Group.liftWeight_eq", deepWeight,
                                directWeight, 0.0, 1e-14));
  expect(formal::checkAgreement("group.lift_centroid_direct", "Trech.Methods.Group.liftPos_eq_centroid", deepPos,
                                directPos, 1e-13, 1e-13));
  expect(formal::checkAgreement("group.lift_positive_weight_finite", "Trech.Methods.Group.liftWeight_pos",
                                finitePos, std::vector<double>(finitePos.size(), 1.0), 0.0, 0.0));
  expect(formal::checkAgreement("group.lift_unweighted_negative_control", "", unweightedPos, directPos, 1e-13, 1e-13),
         false);
}

void liftLineagePairs() {
  // Trech.Methods.Group lineage (liftFlag) on GroupHierarchy::run: the three-level fixtures with
  // an out-of-domain outlier, a cell over capacity (blocked) and both, so flags are raised by the
  // levels themselves. A flagged element (blocked, out of domain or starved) flags its ancestor at
  // every higher level (flag_of_descendant); when the levels above the first raise nothing of
  // their own, a top group is flagged exactly when a first-level group under it is
  // (liftFlag_no_local).
  const std::string dir = std::string(TRECH_SOURCE_DIR) + "/tests/fixtures/ml_group_hierarchy/";
  trech::ml::GenericSurrogate cell, block, system;
  if (!cell.load(dir + "cell.json") || !block.load(dir + "block.json") || !system.load(dir + "system.json")) {
    throw std::runtime_error("Group-lift fixtures failed to load");
  }
  using Spec = trech::ml::GroupLevelSpec;
  std::vector<Spec> levels(3);
  levels[0] = {"cell", trech::ml::DimensionScale::kNano, &cell, Spec::Grouping::kCell, cell.groupLift().cellSize, {}, 0.0};
  levels[1] = {"block", trech::ml::DimensionScale::kMicro, &block, Spec::Grouping::kCell, block.groupLift().cellSize, {}, 0.0};
  levels[2] = {"system", trech::ml::DimensionScale::kMeso, &system, Spec::Grouping::kAll, 0.0, {}, 4.0};
  const std::size_t capacity = cell.setLayout().elements;
  const auto expected = nlohmann::json::parse(std::ifstream(dir + "expected.json"));
  std::size_t pairsChecked = 0, flaggedPairs = 0, missed = 0, exactChecked = 0, exactMismatch = 0;
  std::size_t blockedWithOodMember = 0, oldRuleMissed = 0;
  for (const auto& c : expected.at("cases")) {
    trech::ml::GroupLiftInput base;
    base.featureNames = {"q"};
    base.features = c.at("features").at("q").get<std::vector<double>>();
    base.count = base.features.size();
    base.hasPositions = true;
    const auto x = c.at("positions").at("x").get<std::vector<double>>();
    const auto y = c.at("positions").at("y").get<std::vector<double>>();
    const auto z = c.at("positions").at("z").get<std::vector<double>>();
    for (std::size_t i = 0; i < base.count; ++i) base.positions.insert(base.positions.end(), {x[i], y[i], z[i]});
    base.context["g"] = c.at("context").at("g").get<double>();
    if (base.count < capacity + 2) throw std::runtime_error("Group-lift lineage case too small");
    std::vector<trech::ml::GroupLiftInput> variants;
    for (std::size_t j : {std::size_t{0}, base.count / 2, base.count - 1}) {  // one outlier each
      auto v = base;
      v.features[j] = 1e3;
      variants.push_back(v);
    }
    auto over = base;  // capacity + 1 elements in the cell of element 0
    for (std::size_t i = 1; i <= capacity; ++i)
      for (int a = 0; a < 3; ++a) over.positions[i * 3 + a] = over.positions[a];
    variants.push_back(over);
    // Both: an outlier in a different cell of the same block as the overflowing cell.
    auto both = over;
    for (int a = 0; a < 3; ++a) both.positions[(capacity + 1) * 3 + a] = std::floor(both.positions[a] / 2.0) * 2.0 +
        (std::floor(both.positions[a]) - std::floor(both.positions[a] / 2.0) * 2.0 < 0.5 ? 1.5 : 0.5);
    both.features[capacity + 1] = 1e3;
    variants.push_back(both);
    for (const auto& input : variants) {
      const auto run = trech::ml::GroupHierarchy::run(input, levels);
      std::vector<const trech::ml::GroupLevelResult*> ran;
      for (const auto& lr : run.levels) if (lr.ran) ran.push_back(&lr);
      auto flags = [](const trech::ml::GroupLevelResult& lr, std::size_t g, int which) {
        return which == 0 ? !lr.valid[g] : which == 1 ? !lr.inDomain[g] : lr.groupStarved[g] != 0;
      };
      for (std::size_t lo = 0; lo + 1 < ran.size(); ++lo) {
        for (std::size_t m = 0; m < ran[lo]->groups; ++m) {
          std::size_t anc = m;
          for (std::size_t hi = lo + 1; hi < ran.size(); ++hi) {
            anc = static_cast<std::size_t>(ran[hi]->parent[anc]);
            for (int which = 0; which < 3; ++which) {
              ++pairsChecked;
              if (!flags(*ran[lo], m, which)) continue;
              ++flaggedPairs;
              if (!flags(*ran[hi], anc, which)) ++missed;
            }
          }
        }
      }
      // A blocked level-2 group with an out-of-domain member: before 2026-11-26 the engine
      // reported it in domain (the rule this check rejects).
      if (ran.size() >= 2) {
        const auto& lo = *ran[0];
        const auto& hi = *ran[1];
        for (std::size_t m = 0; m < lo.groups; ++m) {
          const auto g = static_cast<std::size_t>(hi.parent[m]);
          if (!lo.inDomain[m] && !hi.valid[g]) {
            ++blockedWithOodMember;
            if (hi.inDomain[g]) ++oldRuleMissed;
          }
        }
      }
      bool quiet = ran.size() == 3;  // levels above the first raise no flag of their own
      for (std::size_t k = 1; quiet && k < ran.size(); ++k)
        quiet = ran[k]->localOutOfDomain == 0 && ran[k]->localStarved == 0 && ran[k]->overflow == 0 &&
                ran[k]->blocked == ran[k]->blockedByMembers;
      if (!quiet) continue;
      for (int which = 0; which < 3; ++which) {
        bool any = false;
        for (std::size_t m = 0; m < ran[0]->groups; ++m) any = any || flags(*ran[0], m, which);
        ++exactChecked;
        if (any != flags(*ran[2], 0, which)) ++exactMismatch;
      }
    }
  }
  if (flaggedPairs < 10 || exactChecked < 6 || blockedWithOodMember == 0)
    throw std::runtime_error("Group-lift lineage conformance raised too few flags");
  expect(formal::checkAgreement("group.lineage_reaches_ancestor", "Trech.Methods.Group.flag_of_descendant",
                                {static_cast<double>(missed)}, {0.0}, 0.0, 0.0));
  expect(formal::checkAgreement("group.lineage_exact_without_local", "Trech.Methods.Group.liftFlag_no_local",
                                {static_cast<double>(exactMismatch)}, {0.0}, 0.0, 0.0));
  expect(formal::checkAgreement("group.lineage_blocked_inherits", "Trech.Methods.Group.flag_of_descendant",
                                {static_cast<double>(oldRuleMissed)}, {0.0}, 0.0, 0.0));
  std::printf("  lineage: %zu ancestor pairs (%zu flagged), %zu exact top checks, %zu blocked groups with an "
              "out-of-domain member\n", pairsChecked, flaggedPairs, exactChecked, blockedWithOodMember);
  // Negative control: the pre-fix rule (a blocked group reads in domain) misses those groups.
  expect(formal::checkAgreement("group.lineage_old_rule_negative_control", "",
                                {static_cast<double>(blockedWithOodMember)}, {0.0}, 0.0, 0.0),
         false);
  // Weights: a non-positive or non-finite weight is refused, never lifted.
  for (double bad : {0.0, -1.0, std::nan("")}) {
    trech::ml::GroupLiftInput input;
    input.count = 2;
    input.featureNames = {"q"};
    input.features = {1.0, 2.0};
    input.hasPositions = true;
    input.positions = {0.2, 0.2, 0.2, 0.4, 0.4, 0.4};
    input.weights = {1.0, bad};
    input.context["g"] = 0.0;
    const auto refused = trech::ml::GroupHierarchy::run(input, levels);
    const bool ok = refused.stopReason == "invalid_weight" && refused.levelsRun == 0 &&
                    refused.levels.size() == levels.size() && refused.levels[0].skipReason == "invalid_weight";
    expect(formal::checkAgreement("group.invalid_weight_refused", "Trech.Methods.Group.liftWeight_pos",
                                  {ok ? 1.0 : 0.0}, {1.0}, 0.0, 0.0));
  }
}

void leastSquaresPairs() {
  // Trech.Methods.LeastSquares on sseFromStatistics, the domain learner's split score: weighted
  // rows with a quadratic basis and two targets, scored from statistics at 9 cuts (prefix sums
  // for the left side, total minus prefix for the right) and directly from residuals.
  const int64_t n = 240, p = 4, t = 2;
  std::uint64_t state = 0x9e3779b97f4a7c15ULL;
  auto uniform = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(state >> 11) / 9007199254740992.0;
  };
  std::vector<double> phiData, yData, wData;
  for (int64_t i = 0; i < n; ++i) {
    const double x = 4.0 * uniform() - 2.0, z = uniform();
    phiData.insert(phiData.end(), {1.0, x, x * x, z});
    yData.push_back((x < 0.3 ? 1.5 * x : 3.0 - x) + 0.1 * (uniform() - 0.5));
    yData.push_back(2.0 * z * z + 0.05 * (uniform() - 0.5));
    wData.push_back(0.25 + uniform());
  }
  const auto opts = at::TensorOptions().dtype(at::kDouble);
  const auto phi = at::from_blob(phiData.data(), {n, p}, opts).clone();
  const auto y = at::from_blob(yData.data(), {n, t}, opts).clone();
  const auto w = at::from_blob(wData.data(), {n}, opts).clone();
  auto stats = [&](int64_t a, int64_t b) {
    const auto ph = phi.slice(0, a, b), yy = y.slice(0, a, b), wc = w.slice(0, a, b).unsqueeze(1);
    return std::array<at::Tensor, 3>{(ph * wc).t().mm(ph), (ph * wc).t().mm(yy), (yy.square() * wc).sum()};
  };
  auto direct = [&](int64_t a, int64_t b, const at::Tensor& beta) {
    const auto r = y.slice(0, a, b) - phi.slice(0, a, b).mm(beta);
    return (r.square() * w.slice(0, a, b).unsqueeze(1)).sum().item<double>();
  };
  auto ridge = [&](const at::Tensor& a) { return a + 1e-6 * at::eye(p, opts); };
  const auto total = stats(0, n);
  std::vector<double> fromStats, fromRows, scale, sumParts, sumWhole, splitError, parentError;
  for (int64_t cut = 24; cut < n; cut += 24) {
    const auto left = stats(0, cut), right = stats(cut, n);
    for (int s = 0; s < 3; ++s) {  // gram_union, moment_union, yy_union
      const auto parts = (left[static_cast<std::size_t>(s)] + right[static_cast<std::size_t>(s)]).flatten();
      const auto whole = total[static_cast<std::size_t>(s)].flatten();
      for (int64_t k = 0; k < parts.numel(); ++k) {
        sumParts.push_back(parts[k].item<double>());
        sumWhole.push_back(whole[k].item<double>());
      }
    }
    // The learner's form: prefix sums and total minus prefix, batched over [left, right].
    const auto a = at::stack({left[0], total[0] - left[0]});
    const auto b = at::stack({left[1], total[1] - left[1]});
    const auto c = at::stack({left[2], total[2] - left[2]});
    const auto betas = at::linalg_solve(ridge(a), b);
    const auto scores = trech::ml::sseFromStatistics(a, b, c, betas);
    const double rows[2] = {direct(0, cut, betas[0]), direct(cut, n, betas[1])};
    for (int side = 0; side < 2; ++side) {
      fromStats.push_back(scores[side].item<double>());
      fromRows.push_back(rows[side]);
      scale.push_back(c[side].item<double>());
    }
    // split_le_parent at exact least-squares minimisers.
    const auto exact = at::linalg_solve(a, b);
    const auto parentBeta = at::linalg_solve(total[0], total[1]);
    splitError.push_back(direct(0, cut, exact[0]) + direct(cut, n, exact[1]));
    parentError.push_back(direct(0, n, parentBeta));
  }
  // sse_eq_stat within eps-scale cancellation of c: |stat - direct| <= 1e-12 * c.
  double worst = 0.0;
  for (std::size_t i = 0; i < fromStats.size(); ++i)
    worst = std::max(worst, std::abs(fromStats[i] - fromRows[i]) / scale[i]);
  expect(formal::checkAgreement("least_squares.sse_from_statistics", "Trech.Methods.LeastSquares.sse_eq_stat",
                                {worst}, {0.0}, 1e-12, 0.0));
  expect(formal::checkAgreement("least_squares.statistics_add", "Trech.Methods.LeastSquares.gram_union", sumParts,
                                sumWhole, 1e-12, 1e-13));
  std::vector<double> margin;
  for (std::size_t i = 0; i < splitError.size(); ++i) margin.push_back(parentError[i] - splitError[i]);
  expect(formal::checkWithinBounds("least_squares.split_le_parent", "Trech.Methods.LeastSquares.split_le_parent",
                                   margin, std::vector<double>(margin.size(), -1e-12),
                                   std::vector<double>(margin.size(), std::numeric_limits<double>::infinity()), 0.0));
  // split_le_parent_ridge with the learner's per-side scale (mean Gram diagonal * 1e-9 + 1e-12).
  std::vector<double> ridgeMargin;
  auto lambda = [&](const at::Tensor& g) { return g.diagonal().mean().item<double>() * 1e-9 + 1e-12; };
  for (int64_t cut = 24; cut < n; cut += 24) {
    const auto left = stats(0, cut), right = stats(cut, n);
    const double lL = lambda(left[0]), lR = lambda(right[0]), lP = lambda(total[0]);
    const auto bL = at::linalg_solve(left[0] + lL * at::eye(p, opts), left[1]);
    const auto bR = at::linalg_solve(right[0] + lR * at::eye(p, opts), right[1]);
    const auto bP = at::linalg_solve(total[0] + lP * at::eye(p, opts), total[1]);
    ridgeMargin.push_back(direct(0, n, bP) + (lL + lR) * bP.square().sum().item<double>() -
                          direct(0, cut, bL) - direct(cut, n, bR));
  }
  expect(formal::checkWithinBounds("least_squares.split_le_parent_ridge",
                                   "Trech.Methods.LeastSquares.split_le_parent_ridge", ridgeMargin,
                                   std::vector<double>(ridgeMargin.size(), -1e-12),
                                   std::vector<double>(ridgeMargin.size(), std::numeric_limits<double>::infinity()),
                                   0.0));
  // bicGate_iff / bicGate_rejects on the learner's gate over a grid of scores and penalties.
  std::vector<double> gate, threshold, rejected;
  for (double neff : {3.0, 40.0, 900.0})
    for (double pen : {0.0, 1.5, 25.0})
      for (double ratio : {0.05, 0.5, 0.9, 0.97, 0.999, 1.0, 1.2}) {
        const double parent = 7.25, score = ratio * parent;
        const bool accepted = trech::ml::bicSplitAccepted(neff, score, parent, pen);
        const double cutoff = parent * std::exp(-pen / neff);
        if (std::abs(score - cutoff) <= 1e-12 * parent) continue;  // rounding at the boundary itself
        gate.push_back(accepted ? 1.0 : 0.0);
        threshold.push_back(score < cutoff ? 1.0 : 0.0);
        if (ratio >= 1.0) rejected.push_back(accepted ? 1.0 : 0.0);
      }
  expect(formal::checkAgreement("least_squares.bic_gate_threshold", "Trech.Methods.LeastSquares.bicGate_iff", gate,
                                threshold, 0.0, 0.0));
  expect(formal::checkAgreement("least_squares.bic_gate_rejects", "Trech.Methods.LeastSquares.bicGate_rejects",
                                rejected, std::vector<double>(rejected.size(), 0.0), 0.0, 0.0));
  // Negative control: the score with a wrong sign on the cross term is not the error.
  const auto a = total[0].unsqueeze(0), b = total[1].unsqueeze(0), c = total[2].unsqueeze(0);
  const auto beta = at::linalg_solve(ridge(a), b);
  const double wrong = (c + 2.0 * (beta * b).sum({1, 2}) + (beta * a.bmm(beta)).sum({1, 2}))[0].item<double>();
  expect(formal::checkAgreement("least_squares.sign_negative_control", "", {wrong}, {direct(0, n, beta[0])}, 1e-9, 0.0),
         false);
}

void priorPairs() {
  // Trech.Methods.Prior on the classic MethodArbiter: a fresh arbiter (no evidence) selects per
  // element the lower median of the candidates' distinct predictions. With random distinct
  // predictions, the selected value's rank among them is (n - 1) / 2; with one more candidate the
  // new selection sits at most one place from the old one in the new order, and the old one
  // stays exactly when the new value lies below it with an even count, or above it with an odd
  // count. Equal predictions are one vote.
  std::mt19937_64 rng(0x9A1D0E5Cu);
  std::uniform_real_distribution<double> unit(-1.0, 1.0);
  const std::size_t n = 200;
  std::vector<double> rankError, nearError, stayAgreement, stayExpected, dupError;
  std::size_t movedUnselected = 0;
  for (std::size_t M = 2; M <= 6; ++M) {
    std::vector<std::vector<double>> predictions(n, std::vector<double>(M + 1));
    for (auto& row : predictions)
      for (double& v : row) v = unit(rng);
    auto selectedValues = [&](std::size_t methods, bool duplicateLast) {
      trech::ml::MethodArbiterOptions o;
      for (std::size_t m = 0; m < methods; ++m) o.methods.push_back("m" + std::to_string(m));
      o.features = {"x"};
      trech::ml::MethodArbiter arbiter(o);
      trech::ml::MethodArbiterBatch b;
      b.count = n;
      for (std::size_t e = 0; e < n; ++e) {
        b.features.push_back(static_cast<double>(e));
        for (std::size_t m = 0; m < methods; ++m)
          b.predictions.push_back(duplicateLast && m + 1 == methods ? predictions[e][0] : predictions[e][m]);
      }
      const auto r = arbiter.step(b);
      if (r.policy != "candidate_median") throw std::runtime_error("priorPairs: a fresh arbiter used " + r.policy);
      std::vector<std::pair<double, int>> out;
      for (std::size_t e = 0; e < n; ++e) out.push_back({r.value[e], r.selection[e]});
      return out;
    };
    auto rankIn = [](const std::vector<double>& values, std::size_t count, double x) {
      double below = 0;
      for (std::size_t k = 0; k < count; ++k) below += values[k] < x ? 1 : 0;
      return below;
    };
    const auto before = selectedValues(M, false), after = selectedValues(M + 1, false), dup = selectedValues(M + 1, true);
    for (std::size_t e = 0; e < n; ++e) {
      const auto& p = predictions[e];
      const double m = before[e].first, m2 = after[e].first, y = p[M];
      rankError.push_back(rankIn(p, M, m) - static_cast<double>((M - 1) / 2));               // lowerMedian rank
      nearError.push_back(std::max(0.0, std::abs(rankIn(p, M + 1, m2) - rankIn(p, M + 1, m)) - 1.0));  // newMedian_rank_near
      stayAgreement.push_back(m2 == m ? 1.0 : 0.0);
      stayExpected.push_back((y < m) == (M % 2 == 0) ? 1.0 : 0.0);                           // median_stays_iff
      if (m2 != m && after[e].second != static_cast<int>(M)) ++movedUnselected;                // moves_without_selection
      dupError.push_back(dup[e].first - m);  // a repeated prediction is one vote: the prior is unchanged
    }
  }
  const std::vector<double> zeros(rankError.size(), 0.0);
  expect(formal::checkAgreement("prior.lower_median_rank", "Trech.Methods.Prior.IsLowerMedian", rankError, zeros, 0.0, 0.0));
  expect(formal::checkAgreement("prior.new_median_near", "Trech.Methods.Prior.newMedian_rank_near", nearError, zeros, 0.0, 0.0));
  expect(formal::checkAgreement("prior.stays_iff", "Trech.Methods.Prior.median_stays_iff", stayAgreement, stayExpected, 0.0, 0.0));
  expect(formal::checkAgreement("prior.duplicate_one_vote", "Trech.Methods.Prior.rank", dupError, zeros, 0.0, 0.0));
  // The prior moved to an old neighbour, the new candidate unselected, on some elements.
  std::printf("prior: moved without selecting the new candidate on %zu of %zu elements\n", movedUnselected, rankError.size());
  expect(formal::checkWithinBounds("prior.moves_without_selection", "Trech.Methods.Prior.moves_without_selection",
                                   {static_cast<double>(movedUnselected)}, {1.0}, {static_cast<double>(rankError.size())}, 0.0));
}

void policyGatePairs() {
  // Trech.Methods.PolicyGate on the classic MethodArbiter. (1) arbiterAppliesLearnedPolicy
  // against `Open` on random inputs (NaNs keep the leader). (2) An arbiter whose methods swap
  // accuracy halfway: on every call the learned policy runs exactly when the gate holds for the
  // state exported before the call; each total advances by lambda D + d; after a call run open,
  // the learned excess is at most the call's own excess (excess_le_last_call) and the log-ratio
  // score at least the call's ratio (score_ge_last_call). The run must open and close the gate.
  const double nan = std::numeric_limits<double>::quiet_NaN();
  std::mt19937_64 rng(0x6A7E5EEDu);
  std::uniform_real_distribution<double> value(-1.0, 1.0), unit(0.0, 1.0);
  std::vector<double> ruleGot, ruleWant;
  for (int i = 0; i < 20000; ++i) {
    const bool informative = unit(rng) < 0.8;
    auto draw = [&]() { return unit(rng) < 0.03 ? nan : unit(rng) < 0.05 ? 0.0 : value(rng); };
    const double score = draw(), leader = draw(), learned = unit(rng) < 0.05 ? leader : draw();
    ruleGot.push_back(trech::ml::arbiterAppliesLearnedPolicy(informative, score, leader, learned) ? 1.0 : 0.0);
    ruleWant.push_back(informative && 0.0 < score && learned <= leader ? 1.0 : 0.0);  // PolicyGate.Open
  }
  expect(formal::checkAgreement("policy_gate.rule", "Trech.Methods.PolicyGate.Open", ruleGot, ruleWant, 0.0, 0.0));

  trech::ml::MethodArbiterOptions o;
  o.methods = {"left", "mid", "right"};
  o.features = {"x"};
  trech::ml::MethodArbiter arbiter(o);
  const double lam = o.policyForgetting;
  std::uint64_t state = 0x2545F4914F6CDD1DULL;
  auto noise = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return 2.0 * (static_cast<double>(state >> 11) / 9007199254740992.0) - 1.0;
  };
  const std::size_t n = 128;
  std::vector<double> gateGot, gateWant, totalGot, totalWant, scoreGot, scoreWant, excess, excessBound, scoreSlack;
  std::vector<double> floorGot, floorWant, tinyShift;
  std::size_t openCalls = 0, closedAfterOpen = 0;
  bool wasOpen = false;
  for (int call = 0; call < 80; ++call) {
    const auto before = arbiter.exportState();
    const bool informative = before.at("informative").get<bool>();
    auto num = [](const nlohmann::json& j) { return j.is_number() ? j.get<double>() : 0.0; };
    const double S = num(before.at("policy_score"));
    const double L = num(before.at("policy_total")[0]), R = num(before.at("policy_total")[1]);
    const bool open = informative && 0.0 < S && R <= L;  // PolicyGate.Open
    trech::ml::MethodArbiterBatch b;
    b.time = call;
    b.count = n;
    // After call 40 the accurate sides swap, so the error laws learned so far point the wrong way.
    const bool swapped = call >= 40;
    for (std::size_t e = 0; e < n; ++e) {
      const double x = (static_cast<double>(e) + 0.5) / static_cast<double>(n);
      const double truth = std::sin(4.0 * x);
      double sl = 0.01 + 0.2 * x, sr = 0.01 + 0.2 * (1.0 - x);
      if (swapped) std::swap(sl, sr);
      b.features.push_back(x);
      b.predictions.insert(b.predictions.end(), {truth + sl * noise(), truth + 0.08 * noise(), truth + sr * noise()});
      b.reference.push_back(truth);
    }
    const auto r = arbiter.step(b);
    gateGot.push_back(r.policy == "learned_domains" ? 1.0 : 0.0);
    gateWant.push_back(open ? 1.0 : 0.0);
    if (open) ++openCalls;
    if (wasOpen && !open && informative) ++closedAfterOpen;
    wasOpen = open;
    if (!r.graded || !r.report.contains("policy_sq")) continue;
    // The call's raw policy sums and the floor term `tiny` (rows x (1e-6 x output scale)^2), as
    // the arbiter computed them (reported since 2026-12-14; before, the check rebuilt the sums
    // from the rounded RMSE and dropped `tiny`, within 1e-9).
    const double leaderSq = r.report["policy_sq"]["recent_leader"].get<double>();
    const double learnedSq = r.report["policy_sq"]["learned_domains"].get<double>();
    const double tiny = r.report["policy_floor"].get<double>();
    const double rows = static_cast<double>(r.gradedElements);
    floorWant.push_back(rows * 1e-6 * 1e-6);
    floorGot.push_back(tiny);
    const auto after = arbiter.exportState();
    const double L2 = num(after.at("policy_total")[0]), R2 = num(after.at("policy_total")[1]), S2 = num(after.at("policy_score"));
    totalGot.insert(totalGot.end(), {L2, R2});
    totalWant.insert(totalWant.end(), {lam * L + leaderSq, lam * R + learnedSq});  // Decay.decayStep
    if (R <= L) {  // excess_le_last_call
      excess.push_back((R2 - L2) - (learnedSq - leaderSq));
      excessBound.push_back(0.0);
    }
    const double ratio = std::log((leaderSq + tiny) / (learnedSq + tiny));  // PolicyGate.logRatio
    tinyShift.push_back(std::fabs(ratio - std::log(leaderSq / learnedSq)));
    scoreGot.push_back(S2);
    scoreWant.push_back(lam * S + ratio);  // Decay.decayStep of PolicyGate.logRatio
    if (0.0 < S) scoreSlack.push_back(S2 - ratio);  // score_ge_last_call: S2 >= the call's ratio
  }
  std::printf("policy gate: %zu of 80 calls open, %zu closings after an open call; largest shift of a call's log ratio by "
              "the floor term %.3g\n",
              openCalls, closedAfterOpen, tinyShift.empty() ? 0.0 : *std::max_element(tinyShift.begin(), tinyShift.end()));
  if (!openCalls || !closedAfterOpen) {
    std::fprintf(stderr, "policyGatePairs: the run must open the gate and close it again\n");
    ++failures;
  }
  expect(formal::checkAgreement("policy_gate.engine_gate", "Trech.Methods.PolicyGate.Open", gateGot, gateWant, 0.0, 0.0));
  expect(formal::checkAgreement("policy_gate.floor", "Trech.Methods.PolicyGate.logRatio", floorGot, floorWant, 0.0, 1e-15));
  // Exact inputs: lambda x total + the call's sum, evaluated as the engine does (no contraction).
  expect(formal::checkAgreement("policy_gate.totals_step", "Trech.Methods.Decay.decayStep", totalGot, totalWant, 0.0, 1e-15));
  expect(formal::checkWithinBounds("policy_gate.excess_le_last_call", "Trech.Methods.PolicyGate.excess_le_last_call", excess,
                                   std::vector<double>(excess.size(), -std::numeric_limits<double>::infinity()), excessBound, 1e-9));
  expect(formal::checkAgreement("policy_gate.score_step", "Trech.Methods.PolicyGate.logRatio", scoreGot, scoreWant, 1e-15, 1e-15));
  expect(formal::checkWithinBounds("policy_gate.score_ge_last_call", "Trech.Methods.PolicyGate.score_ge_last_call", scoreSlack,
                                   std::vector<double>(scoreSlack.size(), 0.0),
                                   std::vector<double>(scoreSlack.size(), std::numeric_limits<double>::infinity()), 1e-8));
}

void frozenArbiterPairs() {
  // Trech.Methods.Frozen on the classic MethodArbiter. An arbiter learns 50 calls where "left" is
  // accurate at small x and "right" at large x, then is restored frozen on a held-out sequence:
  // the accuracies swap, contexts reach x = 1.6 (beyond the learned support) and "mid" abstains on
  // part of every third call. Checked: the exported state never changes (run_frozen); every call
  // chooses what a fresh frozen restore chooses on that call alone (selections_frozen); changed or
  // missing references (reference_free) and the reversed order (perm, history_free) choose the
  // same methods per call; the first call of a learning restore chooses as the frozen one
  // (select_before_reference). Negative control (learning_reference_dependent): two learning
  // restores given different references choose differently later on.
  trech::ml::MethodArbiterOptions o;
  o.methods = {"left", "mid", "right"};
  o.features = {"x"};
  std::uint64_t state = 0x7F4A7C159E3779B9ULL;
  auto noise = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return 2.0 * (static_cast<double>(state >> 11) / 9007199254740992.0) - 1.0;
  };
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const std::size_t n = 96, M = 3;
  auto batchOf = [&](int call, double hi, bool swapped, bool abstain) {
    trech::ml::MethodArbiterBatch b;
    b.time = call;
    b.count = n;
    for (std::size_t e = 0; e < n; ++e) {
      const double x = hi * (static_cast<double>(e) + 0.5) / static_cast<double>(n);
      const double truth = std::sin(4.0 * x);
      double sl = std::max(0.01, 0.01 + 0.2 * x), sr = std::max(0.01, 0.01 + 0.2 * (1.0 - x));
      if (swapped) std::swap(sl, sr);
      const double mid = abstain && x > 0.4 && x < 0.6 ? nan : truth + 0.08 * noise();
      b.features.push_back(x);
      b.predictions.insert(b.predictions.end(), {truth + sl * noise(), mid, truth + sr * noise()});
      b.reference.push_back(truth);
    }
    return b;
  };
  trech::ml::MethodArbiter trainer(o);
  for (int call = 0; call < 50; ++call) trainer.step(batchOf(call, 1.0, false, false));
  const auto restored = trainer.exportState();

  // The held-out sequence, and the same batches with other references: "right" exact on even
  // calls, no reference (ungraded) on odd ones.
  std::vector<trech::ml::MethodArbiterBatch> calls, otherRefs;
  for (int call = 0; call < 24; ++call) {
    calls.push_back(batchOf(50 + call, 1.6, true, call % 3 == 0));
    auto other = calls.back();
    if (call % 2 == 0) {
      for (std::size_t e = 0; e < n; ++e) other.reference[e] = other.predictions[e * M + 2];
    } else {
      other.reference.clear();
    }
    otherRefs.push_back(std::move(other));
  }
  const std::size_t T = calls.size();
  auto flat = [](const trech::ml::MethodArbiterResult& r) {
    std::vector<double> v;
    for (std::size_t e = 0; e < r.selection.size(); ++e)
      v.insert(v.end(), {static_cast<double>(r.selection[e]), static_cast<double>(r.learned[e]), static_cast<double>(r.unseen[e])});
    return v;
  };
  auto append = [](std::vector<double>& to, const std::vector<double>& v) { to.insert(to.end(), v.begin(), v.end()); };

  auto frozen = trech::ml::MethodArbiter::fromState(restored, true);
  std::vector<std::vector<double>> chosen;
  std::vector<double> stateChanged, policyGot, policyWant, leaderGot, leaderWant, aloneGot, aloneWant;
  std::string policy0, leader0;
  std::size_t unseen = 0, abstained = 0, learnedElements = 0, changedAcrossCalls = 0;
  for (std::size_t t = 0; t < T; ++t) {
    const auto r = frozen.step(calls[t]);
    chosen.push_back(flat(r));
    stateChanged.push_back(frozen.exportState() == restored ? 0.0 : 1.0);
    if (t == 0) { policy0 = r.policy; leader0 = r.leader; }
    policyGot.push_back(r.policy == policy0 ? 1.0 : 0.0); policyWant.push_back(1.0);
    leaderGot.push_back(r.leader == leader0 ? 1.0 : 0.0); leaderWant.push_back(1.0);
    for (std::size_t e = 0; e < n; ++e) {
      unseen += r.unseen[e];
      learnedElements += r.learned[e];
      if (!std::isfinite(calls[t].predictions[e * M + 1])) ++abstained;
      if (t > 0 && chosen[t][3 * e] != chosen[t - 1][3 * e]) ++changedAcrossCalls;
    }
    auto alone = trech::ml::MethodArbiter::fromState(restored, true);  // a fresh restore, this call only
    append(aloneGot, flat(alone.step(calls[t])));
    append(aloneWant, chosen[t]);
  }
  std::vector<double> otherGot, otherWant, reversedGot, reversedWant;
  auto withOther = trech::ml::MethodArbiter::fromState(restored, true);
  for (std::size_t t = 0; t < T; ++t) { append(otherGot, flat(withOther.step(otherRefs[t]))); append(otherWant, chosen[t]); }
  auto reversed = trech::ml::MethodArbiter::fromState(restored, true);
  for (std::size_t t = T; t-- > 0;) { append(reversedGot, flat(reversed.step(calls[t]))); append(reversedWant, chosen[t]); }

  // Learning restores: same first call as the frozen one; different references then diverge.
  auto learnTrue = trech::ml::MethodArbiter::fromState(restored, false);
  auto learnOther = trech::ml::MethodArbiter::fromState(restored, false);
  std::vector<double> firstGot, learnTrueSel, learnOtherSel;
  for (std::size_t t = 0; t < T; ++t) {
    const auto a = flat(learnTrue.step(calls[t]));
    const auto b = flat(learnOther.step(otherRefs[t]));
    if (t == 0) { append(firstGot, a); append(firstGot, b); }
    append(learnTrueSel, a);
    append(learnOtherSel, b);
  }
  std::vector<double> firstWant = chosen[0];
  append(firstWant, chosen[0]);
  std::size_t diverged = 0;
  for (std::size_t i = 0; i < learnTrueSel.size(); i += 3) diverged += learnTrueSel[i] != learnOtherSel[i] ? 1 : 0;
  std::printf("frozen arbiter: policy %s, leader %s; %zu of %zu elements unseen, %zu learned, %zu abstentions, "
              "%zu changes of method between calls; learning restores diverge on %zu elements\n",
              policy0.c_str(), leader0.c_str(), unseen, T * n, learnedElements, abstained, changedAcrossCalls, diverged);
  if (policy0 != "learned_domains" || !unseen || !changedAcrossCalls || !diverged) {
    std::fprintf(stderr, "frozenArbiterPairs: the restored arbiter must use its learned policy, meet unseen contexts and "
                         "change methods between calls, and the learning restores must diverge\n");
    ++failures;
  }
  expect(formal::checkAgreement("frozen.state_const", "Trech.Methods.Frozen.run_frozen", stateChanged,
                                std::vector<double>(T, 0.0), 0.0, 0.0));
  expect(formal::checkAgreement("frozen.gate_const", "Trech.Methods.Frozen.frozen_gate", policyGot, policyWant, 0.0, 0.0));
  expect(formal::checkAgreement("frozen.leader_const", "Trech.Methods.Frozen.frozen_invariant", leaderGot, leaderWant, 0.0, 0.0));
  expect(formal::checkAgreement("frozen.call_alone", "Trech.Methods.Frozen.selections_frozen", aloneGot, aloneWant, 0.0, 0.0));
  expect(formal::checkAgreement("frozen.reference_free", "Trech.Methods.Frozen.selections_frozen_reference_free", otherGot,
                                otherWant, 0.0, 0.0));
  expect(formal::checkAgreement("frozen.reversed_order", "Trech.Methods.Frozen.selections_frozen_perm", reversedGot,
                                reversedWant, 0.0, 0.0));
  expect(formal::checkAgreement("frozen.learning_first_call", "Trech.Methods.Frozen.select_before_reference", firstGot,
                                firstWant, 0.0, 0.0));
  expect(formal::checkAgreement("frozen.learning_negative_control", "Trech.Methods.Frozen.learning_reference_dependent",
                                learnOtherSel, learnTrueSel, 0.0, 0.0),
         false);
}

void unseenPriorPairs() {
  // Trech.Methods.Unseen on the classic MethodArbiter. The frozen test's arbiter learns 50 calls
  // on x in [0, 1]; restored, it meets held-out calls reaching x = 1.6 with "mid" abstaining on
  // part of every third call. On every element a restore flags unseen, the choice is the lower
  // median of the finite predictions (computed here independently), never a learned selection,
  // and the same as an arbiter with no evidence on that batch (choice_unseen_fresh), for the
  // frozen and the learning restore alike. The trained arbiter itself (not restored) flags
  // nothing unseen (unseen_needs_restore); on those elements it keeps choosing by its remote
  // laws, so its choices differ from the prior (negative control, rule_changes_choice). The state is
  // stripped of its comparison with the prior, as one saved before 2026-12-24, so no leader is
  // trusted (Trech.Methods.Transfer, transferPairs); elements the learning restore comes to trust
  // its leader on are left out.
  trech::ml::MethodArbiterOptions o;
  o.methods = {"left", "mid", "right"};
  o.features = {"x"};
  std::uint64_t state = 0x7F4A7C159E3779B9ULL;
  auto noise = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return 2.0 * (static_cast<double>(state >> 11) / 9007199254740992.0) - 1.0;
  };
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const std::size_t n = 96, M = 3;
  auto batchOf = [&](int call, double hi, bool swapped, bool abstain) {
    trech::ml::MethodArbiterBatch b;
    b.time = call;
    b.count = n;
    for (std::size_t e = 0; e < n; ++e) {
      const double x = hi * (static_cast<double>(e) + 0.5) / static_cast<double>(n);
      const double truth = std::sin(4.0 * x);
      double sl = std::max(0.01, 0.01 + 0.2 * x), sr = std::max(0.01, 0.01 + 0.2 * (1.0 - x));
      if (swapped) std::swap(sl, sr);
      const double mid = abstain && x > 0.4 && x < 0.6 ? nan : truth + 0.08 * noise();
      b.features.push_back(x);
      b.predictions.insert(b.predictions.end(), {truth + sl * noise(), mid, truth + sr * noise()});
      b.reference.push_back(truth);
    }
    return b;
  };
  trech::ml::MethodArbiter trainer(o);
  for (int call = 0; call < 50; ++call) trainer.step(batchOf(call, 1.0, false, false));
  auto restored = trainer.exportState();
  restored.erase("versus_prior");
  auto frozen = trech::ml::MethodArbiter::fromState(restored, true);
  auto learning = trech::ml::MethodArbiter::fromState(restored, false);
  // The lower median of the distinct finite predictions, the first method among equal values.
  auto lowerMedian = [&](const trech::ml::MethodArbiterBatch& b, std::size_t e) {
    std::vector<std::pair<double, int>> values;
    for (std::size_t m = 0; m < M; ++m)
      if (std::isfinite(b.predictions[e * M + m])) values.push_back({b.predictions[e * M + m], static_cast<int>(m)});
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end(), [](const auto& a, const auto& c) { return a.first == c.first; }),
                 values.end());
    return values.empty() ? -1 : values[(values.size() - 1) / 2].second;
  };
  std::vector<double> medianGot, medianWant, learnedGot, freshGot, freshWant, trainerUnseen, trainerGot, trainerWant;
  std::size_t unseenFrozen = 0, unseenLearning = 0, unseenInSupport = 0, elements = 0;
  std::string policy;
  for (int call = 0; call < 12; ++call) {
    const auto b = batchOf(50 + call, 1.6, true, call % 3 == 0);
    const auto rf = frozen.step(b), rl = learning.step(b), rt = trainer.step(b);
    trech::ml::MethodArbiter fresh(o);  // no evidence: the candidate-median policy
    const auto r0 = fresh.step(b);
    if (call == 0) policy = rf.policy;
    elements += n;
    for (std::size_t e = 0; e < n; ++e) {
      trainerUnseen.push_back(static_cast<double>(rt.unseen[e]));
      for (const auto* r : {&rf, &rl}) {
        if (!r->unseen[e] || r->byTrusted[e]) continue;
        (r == &rf ? unseenFrozen : unseenLearning) += 1;
        if (b.features[e] <= 1.0) ++unseenInSupport;
        medianGot.push_back(static_cast<double>(r->selection[e]));
        medianWant.push_back(static_cast<double>(lowerMedian(b, e)));
        learnedGot.push_back(static_cast<double>(r->learned[e]));
        freshGot.push_back(static_cast<double>(r->selection[e]));
        freshWant.push_back(static_cast<double>(r0.selection[e]));
        if (r == &rf) {
          trainerGot.push_back(static_cast<double>(rt.selection[e]));
          trainerWant.push_back(static_cast<double>(lowerMedian(b, e)));
        }
      }
    }
  }
  std::printf("unseen prior: policy %s; unseen %zu (frozen) and %zu (learning) of %zu elements, %zu inside the "
              "learned support\n", policy.c_str(), unseenFrozen, unseenLearning, elements, unseenInSupport);
  if (policy != "learned_domains" || !unseenFrozen || !unseenLearning) {
    std::fprintf(stderr, "unseenPriorPairs: the restores must use their learned policy and meet unseen contexts\n");
    ++failures;
  }
  // The unseen flag itself (IsUnseen, unseen_iff_counts), recomputed from the exported learners. "left"
  // and "right" are each good on one half; "narrow" is exact but predicts only x < 0.3 while it is
  // learned, and is deployed everywhere, badly wrong beyond. There its law still promises its tiny
  // error and wins, although the other laws hold: one remote law must be enough under the learned policy
  // (one_remote_law_breaks) and not under the leader policy, and what the restored arbiter takes instead must be better than what the
  // same evidence takes without the rule.
  trech::ml::MethodArbiterOptions q;
  q.methods = {"narrow", "left", "right"};
  q.features = {"x"};
  auto mixedOf = [&](int call, bool deployed) {
    trech::ml::MethodArbiterBatch b;
    b.time = call;
    b.count = n;
    for (std::size_t e = 0; e < n; ++e) {
      const double x = (static_cast<double>(e) + 0.5) / static_cast<double>(n), truth = std::sin(4.0 * x);
      const double narrow = x < 0.3 ? truth + 1e-4 * noise() : deployed ? truth + 2.0 + 0.1 * noise() : nan;
      b.features.push_back(x);
      b.predictions.insert(b.predictions.end(), {narrow, truth + (x < 0.5 ? 0.01 : 0.3) * (1.0 + 0.1 * noise()),
                                                 truth + (x < 0.5 ? 0.3 : 0.01) * (1.0 + 0.1 * noise())});
      b.reference.push_back(truth);
    }
    return b;
  };
  trech::ml::MethodArbiter mixedTrainer(q);
  for (int call = 0; call < 50; ++call) mixedTrainer.step(mixedOf(call, false));
  auto mixedState = mixedTrainer.exportState();
  mixedState.erase("versus_prior");  // the rule alone, without a trusted method
  auto mixed = trech::ml::MethodArbiter::fromState(mixedState, true);
  auto leaderState = mixedState;
  leaderState["policy_score"] = -1.0;  // the same evidence, under the leader policy
  auto byLeaderPolicy = trech::ml::MethodArbiter::fromState(leaderState, true);
  std::vector<trech::ml::DomainLearner> learners;
  for (const auto& j : mixedState.at("learners")) learners.push_back(trech::ml::DomainLearner::fromState(j, true));
  std::vector<double> flagGot, flagWant, byRule, byRemoteLaw;
  std::size_t mixedElements = 0;
  for (int call = 0; call < 4; ++call) {
    const auto b = mixedOf(50 + call, true);
    const auto r = mixed.step(b), l = byLeaderPolicy.step(b);
    const double floor = trech::ml::methodErrorFloor(b.scale, 1);
    std::vector<std::vector<double>> law(M), remote(M);
    for (std::size_t m = 0; m < M; ++m) law[m] = learners[m].predict(b.features, n, b.time, &remote[m]);
    for (std::size_t e = 0; e < n; ++e) {
      std::size_t laws = 0, remoteLaws = 0, winner = 0;
      double lowest = std::numeric_limits<double>::infinity();
      for (std::size_t m = 0; m < M; ++m) {
        if (!std::isfinite(law[m][e])) continue;
        ++laws;
        remoteLaws += remote[m][e] > 1.0 ? 1 : 0;
        const double error = std::max(0.0, std::exp(law[m][e]) - floor);
        if (error < lowest) { lowest = error; winner = m; }
      }
      const bool winnerRemote = laws && remote[winner][e] > 1.0;
      flagGot.push_back(static_cast<double>(r.unseen[e]));
      flagWant.push_back(remoteLaws > 0 ? 1.0 : 0.0);
      flagGot.push_back(static_cast<double>(l.unseen[e]));
      flagWant.push_back(laws && remoteLaws == laws ? 1.0 : 0.0);
      if (!winnerRemote || remoteLaws == laws) continue;
      ++mixedElements;
      byRule.push_back(std::pow(b.predictions[e * M + static_cast<std::size_t>(r.selection[e])] - b.reference[e], 2));
      byRemoteLaw.push_back(std::pow(b.predictions[e * M + winner] - b.reference[e], 2));
    }
    if (r.policy != "learned_domains" || l.policy != "recent_leader") {
      std::fprintf(stderr, "unseenPriorPairs: the mixed-law arbiters must use the learned and the leader policy\n");
      ++failures;
    }
  }
  const auto rms = [](const std::vector<double>& v) {
    return v.empty() ? 0.0 : std::sqrt(std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size()));
  };
  std::printf("unseen by one remote law: it wins on %zu elements where other laws hold; rmse %.4f by the rule, %.4f by the remote promise\n",
              mixedElements, rms(byRule), rms(byRemoteLaw));
  if (mixedElements < n / 2 || !(rms(byRule) < 0.25 * rms(byRemoteLaw))) {
    std::fprintf(stderr, "unseenPriorPairs: a remote winner among near laws must occur and the rule must avoid it\n");
    ++failures;
  }
  expect(formal::checkAgreement("unseen.definition", "Trech.Methods.Unseen.unseen_iff_counts", flagGot, flagWant, 0.0, 0.0));
  const std::vector<double> zeros(medianGot.size(), 0.0);
  expect(formal::checkAgreement("unseen.lower_median", "Trech.Methods.Unseen.unseen_selects_lower_median", medianGot,
                                medianWant, 0.0, 0.0));
  expect(formal::checkAgreement("unseen.not_learned", "Trech.Methods.Unseen.choice_unseen", learnedGot, zeros, 0.0, 0.0));
  expect(formal::checkAgreement("unseen.fresh_choice", "Trech.Methods.Unseen.choice_unseen_fresh", freshGot, freshWant,
                                0.0, 0.0));
  expect(formal::checkAgreement("unseen.needs_restore", "Trech.Methods.Unseen.unseen_needs_restore", trainerUnseen,
                                std::vector<double>(trainerUnseen.size(), 0.0), 0.0, 0.0));
  expect(formal::checkAgreement("unseen.rule_negative_control", "Trech.Methods.Unseen.rule_changes_choice", trainerGot,
                                trainerWant, 0.0, 0.0),
         false);
}

void transferPairs() {
  // Trech.Methods.Transfer on the classic MethodArbiter. Three methods on x in [0, 1]: "steady" keeps
  // one small error, "swing" is right on one side of x = 0.5 and wrong on the other, "wide" is always
  // rough; both err downwards, so where both are off their median is off too. Three histories are
  // learned and deployed frozen on x reaching 1.6, where "steady" abstains on part of the calls:
  //  - trusted: steady leads and beat the median over the run, so it decides the unseen elements it predicts;
  //  - recent: "swing" is far off for 40 calls and the best for the last 10. It leads (recent calls
  //    weigh most) but lost to the median over the run. "steady" (error 0.1 here) beat it, so it takes
  //    the unseen elements it predicts;
  //  - none: as recent, but until then all three scatter around the truth, so their median beats each
  //    of them over the run and decides.
  // Checked: the gate against its definition on random inputs with NaNs; the choice on every unseen
  // element, with trust, leader order and pick recomputed here from the exported state; the sums behind
  // that trust against the batches, in the order learned and shuffled (total_perm); on the learned
  // evidence the pick's total never above the prior's; the drift bound on the deployment. Negative
  // control: a state without the comparison keeps the median where the full one takes the leader.
  std::uint64_t state = 0x9E3779B97F4A7C15ULL;
  auto noise = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return 2.0 * (static_cast<double>(state >> 11) / 9007199254740992.0) - 1.0;
  };
  const double nan = std::numeric_limits<double>::quiet_NaN();
  std::vector<double> gateGot, gateWant;
  for (int i = 0; i < 4000; ++i) {
    const double calls = std::floor(4.0 * std::abs(noise())), score = i % 17 == 0 ? nan : noise();
    const double prior = i % 19 == 0 ? nan : std::abs(noise()), leader = i % 23 == 0 ? nan : i % 5 == 0 ? prior : std::abs(noise());
    gateGot.push_back(trech::ml::arbiterTrustsUnseen(calls, 2, score, prior, leader) ? 1.0 : 0.0);
    gateWant.push_back(!std::isnan(score) && !std::isnan(prior) && !std::isnan(leader) && calls >= 2.0 && score > 0.0 && leader <= prior ? 1.0 : 0.0);
  }
  expect(formal::checkAgreement("transfer.rule", "Trech.Methods.Transfer.Trusted", gateGot, gateWant, 0.0, 0.0));

  const std::size_t n = 64, M = 3;
  trech::ml::MethodArbiterOptions o;
  o.methods = {"steady", "swing", "wide"};
  o.features = {"x"};
  std::vector<double> where, whereWant, choice, choiceWant, prior, priorWant, sums, sumsWant, shuffledSums, orderedSums;
  std::vector<double> total, totalBound, excess, bound, oldGot, oldWant;
  std::size_t trustedElements = 0, medianElements = 0;
  std::size_t insteadOfLeader = 0;
  for (const std::string history : {"trusted", "recent", "none"}) {
    const bool recent = history != "trusted";
    const double steady = history == "trusted" ? 0.03 : history == "recent" ? 0.1 : 0.5;
    auto rough = [&](double size) { return history == "none" ? size * noise() : -size * (1.0 + 0.1 * noise()); };
    auto batchOf = [&](int call, double hi, bool abstain) {
      trech::ml::MethodArbiterBatch b;
      b.time = call;
      b.count = n;
      for (std::size_t e = 0; e < n; ++e) {
        const double x = hi * (static_cast<double>(e) + 0.5) / static_cast<double>(n), truth = std::sin(4.0 * x);
        const double swing = recent ? (call < 40 ? 0.6 : 0.002) : (x < 0.5 ? 0.01 : 0.4);
        b.features.push_back(x);
        const double off = rough(swing), wide = rough(history == "none" ? 0.5 : 0.2);
        b.predictions.insert(b.predictions.end(), {abstain && e % 3 == 0 ? nan : truth + steady * noise(), truth + off, truth + wide});
        b.reference.push_back(truth);
      }
      return b;
    };
    std::vector<trech::ml::MethodArbiterBatch> learned;
    trech::ml::MethodArbiter trainer(o);
    for (int call = 0; call < 50; ++call) { learned.push_back(batchOf(call, 1.0, false)); trainer.step(learned.back()); }
    const auto exported = trainer.exportState();
    const auto kept = recorded_arbitration::versusPrior(exported, M), again = recorded_arbitration::versusPrior(learned, M, 1);
    sums.insert(sums.end(), kept.begin(), kept.end());
    sumsWant.insert(sumsWant.end(), again.begin(), again.end());
    trech::ml::MethodArbiter shuffled(o);
    for (std::size_t i = 0; i < learned.size(); ++i) shuffled.step(learned[(i * 17 + 5) % learned.size()]);
    const auto other = recorded_arbitration::versusPrior(shuffled.exportState(), M);
    shuffledSums.insert(shuffledSums.end(), other.begin(), other.end());
    orderedSums.insert(orderedSums.end(), kept.begin(), kept.end());
    auto trusts = [&](std::size_t m) { return recorded_arbitration::trusts(again, m, 2); };
    for (std::size_t m = 0; m < M; ++m) { total.push_back(trusts(m) ? again[5 * m + 4] : again[5 * m + 3]); totalBound.push_back(again[5 * m + 3]); }
    std::vector<std::size_t> order{0, 1, 2};
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
      return exported.at("ew_log")[a].get<double>() / exported.at("ew_calls")[a].get<double>() <
             exported.at("ew_log")[b].get<double>() / exported.at("ew_calls")[b].get<double>();
    });
    if (order.front() != (recent ? 1u : 0u) || trusts(0) != (history != "none") || trusts(1) || trusts(2)) {
      std::fprintf(stderr, "transferPairs: the %s history must have the intended leader and trust\n", history.c_str());
      ++failures;
    }
    auto withoutSums = exported;
    withoutSums.erase("versus_prior");
    auto frozen = trech::ml::MethodArbiter::fromState(exported, true), old = trech::ml::MethodArbiter::fromState(withoutSums, true);
    std::vector<double> rows(M, 0.0), mine(M, 0.0), priors(M, 0.0);
    for (int call = 0; call < 8; ++call) {
      const auto b = batchOf(60 + call, 1.6, call % 2 == 1);
      const auto r = frozen.step(b), before = old.step(b);
      for (std::size_t e = 0; e < n; ++e) {
        if (!r.unseen[e]) { where.push_back(r.byTrusted[e]); whereWant.push_back(0.0); continue; }
        std::size_t first = order[0];
        for (std::size_t m : order) if (std::isfinite(b.predictions[e * M + m])) { first = m; break; }
        std::vector<bool> here(M);
        for (std::size_t m = 0; m < M; ++m) here[m] = std::isfinite(b.predictions[e * M + m]);
        const int pick = recorded_arbitration::trustedPick(again, 2, static_cast<int>(first), here);
        const int median = recorded_arbitration::lowerMedian(b, e, M, 1);
        where.push_back(r.byTrusted[e]);
        whereWant.push_back(pick >= 0 ? 1.0 : 0.0);
        oldGot.push_back(before.selection[e]);
        oldWant.push_back(pick >= 0 ? pick : median);
        if (pick < 0) { ++medianElements; prior.push_back(r.selection[e]); priorWant.push_back(median); continue; }
        const auto p = static_cast<std::size_t>(pick);
        ++trustedElements;
        insteadOfLeader += p != first ? 1 : 0;
        choice.push_back(r.selection[e]);
        choiceWant.push_back(pick);
        rows[p] += 1.0;
        mine[p] += std::pow(b.predictions[e * M + p] - b.reference[e], 2);
        priors[p] += std::pow(b.predictions[e * M + static_cast<std::size_t>(median)] - b.reference[e], 2);
      }
    }
    for (std::size_t m = 0; m < M; ++m) {
      if (rows[m] == 0.0) continue;
      const double l = mine[m] / rows[m], p = priors[m] / rows[m], L = again[5 * m + 4] / again[5 * m + 1], P = again[5 * m + 3] / again[5 * m + 1];
      excess.push_back(l - p);
      bound.push_back(2.0 * std::max(std::abs(l - L), std::abs(p - P)));
    }
  }
  std::printf("transfer: a trusted method decided %zu unseen elements (%zu of them another one than the leader), the median %zu\n",
              trustedElements, insteadOfLeader, medianElements);
  if (!insteadOfLeader || insteadOfLeader == trustedElements || !medianElements) {
    std::fprintf(stderr, "transferPairs: leader, other trusted method and median must all occur\n"); ++failures;
  }
  expect(formal::checkAgreement("transfer.where", "Trech.Methods.Transfer.choice", where, whereWant, 0.0, 0.0));
  expect(formal::checkAgreement("transfer.trusted_choice", "Trech.Methods.Transfer.choice_unseen_pick", choice, choiceWant, 0.0, 0.0));
  expect(formal::checkAgreement("transfer.untrusted_choice", "Trech.Methods.Transfer.choice_unseen_untrusted", prior, priorWant, 0.0, 0.0));
  expect(formal::checkAgreement("transfer.sums", "Trech.Methods.Transfer.Trusted", sums, sumsWant, 1e-10, 1e-10));
  expect(formal::checkAgreement("transfer.order_free", "Trech.Methods.Transfer.total_perm", shuffledSums, orderedSums, 1e-10, 1e-10));
  expect(formal::checkWithinBounds("transfer.total_le_prior", "Trech.Methods.Transfer.chosen_total_le_prior", total,
                                   std::vector<double>(total.size(), 0.0), totalBound, 0.0));
  expect(formal::checkWithinBounds("transfer.drift_bound", "Trech.Methods.Transfer.trusted_le_prior_of_drift", excess,
                                   std::vector<double>(excess.size(), -1e300), bound, 1e-12));
  expect(formal::checkAgreement("transfer.rule_negative_control", "Trech.Methods.Transfer.rule_changes_choice", oldGot, oldWant, 0.0, 0.0),
         false);
}

void lastErrorPairs() {
  // Trech.Methods.LastError on the classic MethodArbiter. Elements keep their identity between calls.
  // "scout" is the best method but abstains on every third element; the others' errors there follow
  // the element's own slowly varying state, which no context feature shows: "low" is right on one half
  // of those elements and "high" on the other, and the halves swap midway. Checked, where the leader
  // abstains and a last error is known: the choice is the lowest last error (choice_own), its error
  // is within twice the largest change of an error there (lowest_le_of_drift), and it does not
  // depend on the arbiter's evidence (a fresh informative arbiter without error laws, and the same
  // run restored frozen, choose alike). Where the leader predicts, last errors change nothing
  // (choice_leader_predicts). Without them the leader order cannot follow the swap (negative control).
  trech::ml::MethodArbiterOptions o;
  o.methods = {"scout", "low", "high"};
  o.features = {"x"};
  std::uint64_t state = 0x7F4A7C159E3779B9ULL;
  auto noise = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return 2.0 * (static_cast<double>(state >> 11) / 9007199254740992.0) - 1.0;
  };
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const std::size_t n = 96, M = 3, T = 40;
  trech::ml::MethodArbiter with(o), without(o);
  std::vector<double> last(n * M, nan), ownGot, ownWant, excess, bound, elsewhereGot, elsewhereWant, frozenGot, frozenWant;
  double sqWith = 0.0, sqWithout = 0.0;
  std::size_t left = 0, controlDiffers = 0;
  for (std::size_t t = 0; t < T; ++t) {
    trech::ml::MethodArbiterBatch b;
    b.time = static_cast<double>(t);
    b.count = n;
    for (std::size_t e = 0; e < n; ++e) {
      const double x = (static_cast<double>(e) + 0.5) / static_cast<double>(n), truth = std::sin(4.0 * x + 0.1 * static_cast<double>(t));
      const bool lowIsRight = (e % 2 == 0) == (t < T / 2);
      b.features.push_back(x);
      b.predictions.insert(b.predictions.end(), {e % 3 == 0 ? nan : truth + 0.001 * noise(),
                                                 truth - (lowIsRight ? 0.05 : 0.4) * (1.0 + 0.1 * noise()),
                                                 truth + (lowIsRight ? 0.4 : 0.05) * (1.0 + 0.1 * noise())});
      b.reference.push_back(truth);
    }
    const auto plain = without.step(b);
    b.lastError = last;
    const auto restored = trech::ml::MethodArbiter::fromState(with.exportState(), true).step(b);
    const auto r = with.step(b);
    for (std::size_t e = 0; e < n; ++e) {
      auto now = [&](std::size_t m) { return std::abs(b.predictions[e * M + m] - b.reference[e]); };
      const bool leaderHere = e % 3 != 0;
      if (r.policy != "candidate_median" && r.leader == "scout") {
        if (leaderHere) {
          elsewhereGot.push_back(r.byLastError[e]);
          elsewhereWant.push_back(0.0);
        } else {
          const std::size_t best = last[e * M + 1] <= last[e * M + 2] ? 1 : 2;
          ++left;
          ownGot.push_back(r.selection[e]);
          ownWant.push_back(static_cast<double>(best));
          frozenGot.push_back(restored.selection[e]);
          frozenWant.push_back(static_cast<double>(best));
          excess.push_back(now(static_cast<std::size_t>(r.selection[e])) - std::min(now(1), now(2)));
          bound.push_back(2.0 * std::max(std::abs(now(1) - last[e * M + 1]), std::abs(now(2) - last[e * M + 2])));
          sqWith += now(static_cast<std::size_t>(r.selection[e])) * now(static_cast<std::size_t>(r.selection[e]));
          sqWithout += now(static_cast<std::size_t>(plain.selection[e])) * now(static_cast<std::size_t>(plain.selection[e]));
          controlDiffers += plain.selection[e] != static_cast<int>(best) ? 1 : 0;
        }
      }
      for (std::size_t m = 0; m < M; ++m) last[e * M + m] = now(m);
    }
  }
  const double rmseWith = std::sqrt(sqWith / static_cast<double>(left)), rmseWithout = std::sqrt(sqWithout / static_cast<double>(left));
  std::printf("last errors: %zu elements the leader leaves, rmse %.4f with last errors, %.4f without; the control differs on %zu\n",
              left, rmseWith, rmseWithout, controlDiffers);
  if (left < 1000 || !(rmseWith < 0.5 * rmseWithout) || !controlDiffers) {
    std::fprintf(stderr, "lastErrorPairs: the leader must abstain often and last errors must halve the error there\n");
    ++failures;
  }
  expect(formal::checkAgreement("last_error.choice", "Trech.Methods.LastError.choice_own", ownGot, ownWant, 0.0, 0.0));
  expect(formal::checkAgreement("last_error.frozen_choice", "Trech.Methods.LastError.choice_own", frozenGot, frozenWant, 0.0, 0.0));
  expect(formal::checkAgreement("last_error.leader_predicts", "Trech.Methods.LastError.choice_leader_predicts", elsewhereGot,
                                elsewhereWant, 0.0, 0.0));
  expect(formal::checkWithinBounds("last_error.drift_bound", "Trech.Methods.LastError.lowest_le_of_drift", excess,
                                   std::vector<double>(excess.size(), 0.0), bound, 1e-12));

  // Near laws: "a" and "b" learn on x in [0, 1], "lead" everywhere. Restored where only "a" is near and
  // "b" (accurate in training) is remote, with "lead" abstaining and no last error, the engine takes a
  // law that is not remote; an unseen element without last errors keeps the prior.
  trech::ml::MethodArbiterOptions p;
  p.methods = {"lead", "a", "b"};
  p.features = {"x"};
  trech::ml::MethodArbiter trainer(p);
  auto batchOf = [&](double lo, double hi, bool leadAbstains, bool bNarrow) {
    trech::ml::MethodArbiterBatch b;
    b.count = n;
    for (std::size_t e = 0; e < n; ++e) {
      const double x = lo + (hi - lo) * (static_cast<double>(e) + 0.5) / static_cast<double>(n), truth = std::sin(4.0 * x);
      b.features.push_back(x);
      b.predictions.insert(b.predictions.end(), {leadAbstains ? nan : truth + 1e-4 * noise(), truth + 0.2 * noise(),
                                                 bNarrow && x > 0.5 ? nan : truth + 0.01 * noise()});
      b.reference.push_back(truth);
    }
    return b;
  };
  for (int call = 0; call < 40; ++call) { auto b = batchOf(0.0, 1.0, false, true); b.time = call; trainer.step(b); }
  auto leaderPolicy = trainer.exportState();
  leaderPolicy["policy_score"] = -1.0;  // the leader policy, which needs only one law that holds
  auto deployed = trech::ml::MethodArbiter::fromState(leaderPolicy, true);
  auto far = batchOf(0.7, 1.0, true, false);  // inside "a"'s support, beyond "b"'s
  far.time = 40;
  const auto rn = deployed.step(far);
  std::vector<double> nearGot, nearWant, nearFlag;
  for (std::size_t e = 0; e < n; ++e) {
    if (rn.unseen[e]) continue;
    nearGot.push_back(rn.selection[e]); nearWant.push_back(1.0); nearFlag.push_back(rn.byNearLaw[e]);
  }
  std::printf("near laws: %zu of %zu elements seen; policy %s\n", nearGot.size(), n, rn.policy.c_str());
  if (nearGot.size() < n / 2) { std::fprintf(stderr, "lastErrorPairs: too few elements near a restored law\n"); ++failures; }
  expect(formal::checkAgreement("last_error.near_law", "Trech.Methods.LastError.near_not_remote", nearGot, nearWant, 0.0, 0.0));
  expect(formal::checkAgreement("last_error.near_law_used", "Trech.Methods.LastError.near_nonempty", nearFlag,
                                std::vector<double>(nearFlag.size(), 1.0), 0.0, 0.0));
}

void errorReadingPairs() {
  // Trech.Methods.ErrorReading on trech::ml::ErrorReading, alone. Two methods at 64 elements. In the
  // first 40 calls the better method changes every 8 calls and holds in between (last_beats_mean);
  // in the last 60 "steady" holds an error and "noisy" is usually far worse but sometimes tiny
  // (mean_beats_last). Checked against closed forms computed here: the mean reading (decayed
  // geometric mean, meanReading_within, meanReading_one), the score (decayed sum of the scored calls'
  // log ratios of the two readings' picks) and which reading is in use (score_pos_iff), and that
  // the pick of the reading in use is within twice that reading's own miss of the best (now_inUse_le).
  // Each fixed reading must lose one of the two halves to the other: that is what the switch is for.
  const std::size_t n = 64, M = 2, T = 100, half = 40;
  const double lam = 0.8, floor = 1e-6, nan = std::numeric_limits<double>::quiet_NaN();
  std::uint64_t state = 0x3C6EF372FE94F82BULL;
  auto uniform = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(state >> 11) / 9007199254740992.0;
  };
  trech::ml::ErrorReading reading(M, lam, floor);
  std::vector<std::vector<double>> past;  // errors of every graded call
  std::vector<double> meanGot, meanWant, low, high, oneGot, oneWant, scoreGot, scoreWant, useGot, useWant, excess, bound;
  std::vector<std::pair<double, double>> logs;  // scored calls: log squared error of either reading's picks
  std::array<std::array<double, 3>, 2> sq{};    // [half][last, mean, in use]
  for (std::size_t t = 0; t < T; ++t) {
    trech::ml::MethodArbiterBatch b;
    reading.fill(b);
    std::vector<double> now(n * M);
    std::vector<std::uint8_t> decided(n, 0);
    for (std::size_t e = 0; e < n; ++e) {
      decided[e] = e % 4 != 0 ? 1 : 0;
      const bool firstBetter = (t / 8 + e) % 2 == 0;
      now[e * M] = t < half ? (firstBetter ? 0.1 : 1.0) * (1.0 + 0.05 * uniform()) : 0.3 * (1.0 + 0.05 * uniform());
      now[e * M + 1] = t < half ? (firstBetter ? 1.0 : 0.1) * (1.0 + 0.05 * uniform()) : (uniform() < 0.15 ? 0.05 : 2.0);
      if (e % 16 == 5 && t % 5 == 3) now[e * M + 1] = nan;  // an abstention: unknown there
    }
    if (t) {
      double lastSq = 0.0, meanSq = 0.0, rows = 0.0;
      for (std::size_t e = 0; e < n; ++e) {
        std::array<int, 2> pick{-1, -1};
        std::array<double, 2> miss{0.0, 0.0};
        double best = std::numeric_limits<double>::infinity();
        for (std::size_t m = 0; m < M; ++m) {
          const std::size_t i = e * M + m;
          double weight = 0.0, sum = 0.0, lo = std::numeric_limits<double>::infinity(), hi = 0.0;
          for (std::size_t u = 0; u < t; ++u) {
            const double v = past[u][i];
            if (!std::isfinite(v)) continue;
            const double w = std::pow(lam, static_cast<double>(t - 1 - u));
            weight += w; sum += w * std::log(v + floor); lo = std::min(lo, v); hi = std::max(hi, v);
          }
          meanGot.push_back(b.meanError[i]); meanWant.push_back(std::exp(sum / weight) - floor);
          low.push_back(lo); high.push_back(hi);
          if (t == 1) { oneGot.push_back(b.meanError[i]); oneWant.push_back(past[0][i]); }
          if (!std::isfinite(now[i])) continue;
          best = std::min(best, now[i]);
          const std::array<double, 2> value{past[t - 1][i], b.meanError[i]};
          for (std::size_t k = 0; k < 2; ++k) {
            if (!std::isfinite(value[k])) continue;
            miss[k] = std::max(miss[k], std::abs(now[i] - value[k]));
            if (pick[k] < 0 || value[k] < (k ? b.meanError : past[t - 1])[e * M + static_cast<std::size_t>(pick[k])]) pick[k] = static_cast<int>(m);
          }
        }
        if (pick[0] < 0 || pick[1] < 0) continue;
        const double el = now[e * M + static_cast<std::size_t>(pick[0])], em = now[e * M + static_cast<std::size_t>(pick[1])];
        const double used = b.useMeanError ? em : el;
        if (std::isfinite(past[t - 1][e * M]) && std::isfinite(past[t - 1][e * M + 1])) {
          excess.push_back(used - best);
          bound.push_back(2.0 * miss[b.useMeanError ? 1 : 0]);
        }
        if (!decided[e]) continue;
        lastSq += el * el; meanSq += em * em; rows += 1.0;
        auto& h = sq[t < half ? 0 : 1];
        h[0] += el * el; h[1] += em * em; h[2] += used * used;
      }
      double a = 0.0, m = 0.0;  // decayed log errors of the two readings before this call
      for (std::size_t k = 0; k < logs.size(); ++k) {
        const double w = std::pow(lam, static_cast<double>(logs.size() - 1 - k));
        a += w * logs[k].first; m += w * logs[k].second;
      }
      scoreGot.push_back(reading.score()); scoreWant.push_back(a - m);
      useGot.push_back(b.useMeanError ? 1.0 : 0.0); useWant.push_back(m < a - 1e-12 ? 1.0 : 0.0);
      const double tiny = rows * floor * floor;
      logs.push_back({std::log(lastSq + tiny), std::log(meanSq + tiny)});
    }
    reading.grade(now, decided);
    past.push_back(now);
  }
  const auto rms = [&](std::size_t h, std::size_t k) { return std::sqrt(sq[h][k] / (static_cast<double>((h ? T - half : half - 1) * 48))); };
  std::printf("error readings: rmse last / mean / in use: changing %.4f / %.4f / %.4f, noisy %.4f / %.4f / %.4f\n", rms(0, 0), rms(0, 1),
              rms(0, 2), rms(1, 0), rms(1, 1), rms(1, 2));
  if (!(rms(0, 0) < 0.8 * rms(0, 1) && rms(1, 1) < 0.8 * rms(1, 0) && rms(0, 2) < 0.9 * rms(0, 1) && rms(1, 2) < 0.8 * rms(1, 0)) ||
      !reading.usesMean()) {
    std::fprintf(stderr, "errorReadingPairs: each fixed reading must lose one half, and the switch must follow both\n");
    ++failures;
  }
  expect(formal::checkAgreement("error_reading.mean", "Trech.Methods.ErrorReading.meanReading", meanGot, meanWant, 1e-15, 1e-12));
  expect(formal::checkWithinBounds("error_reading.mean_within", "Trech.Methods.ErrorReading.meanReading_within", meanGot, low, high, 1e-12));
  expect(formal::checkAgreement("error_reading.first_interval", "Trech.Methods.ErrorReading.meanReading_one", oneGot, oneWant, 1e-15, 1e-12));
  expect(formal::checkAgreement("error_reading.score", "Trech.Methods.ErrorReading.score_pos_iff", scoreGot, scoreWant, 1e-11, 1e-11));
  expect(formal::checkAgreement("error_reading.in_use", "Trech.Methods.ErrorReading.score_pos_iff", useGot, useWant, 0.0, 0.0));
  expect(formal::checkWithinBounds("error_reading.choice_bound", "Trech.Methods.ErrorReading.now_inUse_le", excess,
                                   std::vector<double>(excess.size(), 0.0), bound, 1e-12));
  reading.clear();  // an ungraded interval: nothing is known of any method's miss there
  trech::ml::MethodArbiterBatch b;
  reading.fill(b);
  if (!b.lastError.empty() || !b.meanError.empty() || b.useMeanError) {
    std::fprintf(stderr, "errorReadingPairs: an ungraded interval must leave no reading\n");
    ++failures;
  }
}

void evidenceStartPairs() {
  // Trech.Methods.EvidenceStart on the classic MethodArbiter: 60 random sequences of graded calls of
  // three kinds (methods separated, methods tied within the floor, a call that ranks nothing) for
  // evidence_calls 1 to 4. Before every call the policy must be the prior exactly when fewer than N
  // earlier calls counted (started_iff), whatever their order and size; until then every element
  // takes the lower median (choice_before_start). A run of ties never starts (run_none).
  std::uint64_t state = 0xA54FF53A5F1D36F1ULL;
  auto uniform = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(state >> 11) / 9007199254740992.0;
  };
  std::vector<double> startedGot, startedWant, priorGot, priorWant, tieGot;
  for (std::size_t trial = 0; trial < 60; ++trial) {
    trech::ml::MethodArbiterOptions o;
    o.methods = {"a", "b", "c"};
    o.features = {"x"};
    o.evidenceCalls = 1 + trial % 4;
    const bool onlyTies = trial % 10 == 9;
    trech::ml::MethodArbiter arbiter(o);
    std::size_t counted = 0;
    for (std::size_t t = 0; t < 12; ++t) {
      const double kind = uniform(), size = std::pow(10.0, -4.0 + 4.0 * uniform());
      const bool ranks = kind >= 0.3, separated = !onlyTies && kind >= 0.6;
      trech::ml::MethodArbiterBatch b;
      b.time = static_cast<double>(t);
      b.count = 8;
      b.ranks = ranks;
      for (std::size_t e = 0; e < b.count; ++e) {
        const double truth = uniform();
        b.features.push_back(static_cast<double>(e) / 8.0);
        // "b" is the median. Tied calls: errors 1e-7 apart, below the 1e-6 floor.
        b.predictions.insert(b.predictions.end(), {truth - (separated ? 3.0 * size : 2e-7), truth + (separated ? 0.1 * size : 1e-7),
                                                   truth + (separated ? 2.0 * size : 3e-7)});
        b.reference.push_back(truth);
      }
      const auto r = arbiter.step(b);
      const bool started = r.policy != "candidate_median";
      startedGot.push_back(started ? 1.0 : 0.0);
      startedWant.push_back(counted >= o.evidenceCalls ? 1.0 : 0.0);
      if (onlyTies) tieGot.push_back(started ? 1.0 : 0.0);
      if (counted < o.evidenceCalls)
        for (int k : r.selection) { priorGot.push_back(k); priorWant.push_back(1.0); }
      counted += ranks && separated ? 1 : 0;
    }
  }
  const double starts = std::accumulate(startedWant.begin(), startedWant.end(), 0.0);
  std::printf("evidence start: %zu calls, %g with evidence, %zu elements on the prior\n", startedWant.size(), starts, priorGot.size());
  if (starts < 100 || priorGot.size() < 1000 || tieGot.empty()) {
    std::fprintf(stderr, "evidenceStartPairs: both sides of the start must be common\n");
    ++failures;
  }
  expect(formal::checkAgreement("evidence_start.started", "Trech.Methods.EvidenceStart.started_iff", startedGot, startedWant, 0.0, 0.0));
  expect(formal::checkAgreement("evidence_start.prior", "Trech.Methods.EvidenceStart.choice_before_start", priorGot, priorWant, 0.0, 0.0));
  expect(formal::checkAgreement("evidence_start.ties", "Trech.Methods.EvidenceStart.run_none", tieGot,
                                std::vector<double>(tieGot.size(), 0.0), 0.0, 0.0));
}

void hysteresisPairs() {
  // Trech.Methods.Hysteresis on the classic MethodArbiter. (1) arbiterLeavesLeader against
  // `select` on random inputs: it leaves exactly when best + sqrt(vb + vl) < leader, keeps the
  // leader for an infinite variance (no evidence) or a NaN; a zero margin is the lowest predicted
  // error; a kept leader exceeds the best by at most the margin; a larger margin never leaves
  // where a smaller one stays. (2) An arbiter whose methods win in different domains (errors
  // crossing smoothly, so some cells sit inside the margin): on every
  // element of every learned-policy call the selection equals `select` recomputed from the
  // reported predicted errors and variances, is never predicted worse than the leader, and leaves
  // the leader only with an advantage above the margin.
  const double inf = std::numeric_limits<double>::infinity(), nan = std::numeric_limits<double>::quiet_NaN();
  std::mt19937_64 rng(0x4E57E2E5u);
  std::uniform_real_distribution<double> logs(-6.0, 2.0), var(0.0, 2.0), unit(0.0, 1.0);
  auto variance = [&]() {
    const double u = unit(rng);
    return u < 0.15 ? 0.0 : u < 0.25 ? inf : u < 0.3 ? nan : var(rng);
  };
  std::vector<double> ruleGot, ruleWant, zeroGot, zeroWant, regret, regretBound, antitoneViolations;
  for (int i = 0; i < 20000; ++i) {
    double best = logs(rng), leader = logs(rng);
    if (best > leader) std::swap(best, leader);  // IsBest: the best is no worse than the leader
    if (unit(rng) < 0.02) best = nan;
    const double vb = variance(), vl = variance();
    const bool leaves = trech::ml::arbiterLeavesLeader(best, leader, vb, vl);
    const bool spec = std::isfinite(best) && !std::isnan(vb) && !std::isnan(vl) && std::isfinite(vb) && std::isfinite(vl) &&
                      best + std::sqrt(vb + vl) < leader;  // Hysteresis.select
    ruleGot.push_back(leaves ? 1.0 : 0.0); ruleWant.push_back(spec ? 1.0 : 0.0);
    if (!std::isfinite(best)) continue;
    const bool zero = trech::ml::arbiterLeavesLeader(best, leader, 0.0, 0.0);
    zeroGot.push_back(zero ? best : leader); zeroWant.push_back(std::min(best, leader));  // select_zero_margin
    if (std::isfinite(vb) && std::isfinite(vl)) {
      const double margin = std::sqrt(vb + vl);
      regret.push_back((leaves ? best : leader) - best); regretBound.push_back(margin);  // regret_le_margin
      const double wider = vb + var(rng);
      if (trech::ml::arbiterLeavesLeader(best, leader, wider, vl) && !leaves) antitoneViolations.push_back(1.0);  // leaves_antitone
    }
  }
  expect(formal::checkAgreement("hysteresis.rule", "Trech.Methods.Hysteresis.select", ruleGot, ruleWant, 0.0, 0.0));
  expect(formal::checkAgreement("hysteresis.zero_margin", "Trech.Methods.Hysteresis.select_zero_margin", zeroGot, zeroWant, 0.0, 0.0));
  expect(formal::checkWithinBounds("hysteresis.regret_le_margin", "Trech.Methods.Hysteresis.regret_le_margin", regret,
                                   std::vector<double>(regret.size(), 0.0), regretBound, 1e-12));
  expect(formal::checkAgreement("hysteresis.antitone", "Trech.Methods.Hysteresis.leaves_antitone",
                                {static_cast<double>(antitoneViolations.size())}, {0.0}, 0.0, 0.0));

  // (2) The engine: "left" is accurate at small x, "right" at large x, "mid" moderate everywhere.
  trech::ml::MethodArbiterOptions o;
  o.methods = {"left", "mid", "right"};
  o.features = {"x"};
  trech::ml::MethodArbiter arbiter(o);
  std::uint64_t state = 0x9E3779B97F4A7C15ULL;
  auto noise = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return 2.0 * (static_cast<double>(state >> 11) / 9007199254740992.0) - 1.0;
  };
  const std::size_t n = 128, M = 3;
  const double floor = 1e-6;  // the arbiter's error floor for unit scale
  auto toLog = [&](double err) { return std::log(err + floor); };
  std::vector<double> engineGot, engineWant, noMarginGot, worseThanLeader, advantage, marginOf;
  std::size_t learnedCalls = 0, keptWorse = 0, left = 0;
  double engineSq = 0.0, noMarginSq = 0.0, leaderSq = 0.0;  // realized, on the checked elements
  for (int call = 0; call < 60; ++call) {
    trech::ml::MethodArbiterBatch b;
    b.time = call;
    b.count = n;
    for (std::size_t e = 0; e < n; ++e) {
      const double x = (static_cast<double>(e) + 0.5) / static_cast<double>(n);
      const double truth = std::sin(4.0 * x);
      // Errors cross the moderate method's near x = 0.35 and 0.65: there the advantage is small.
      const double sl = 0.01 + 0.2 * x, sr = 0.01 + 0.2 * (1.0 - x);
      b.features.push_back(x);
      b.predictions.insert(b.predictions.end(), {truth + sl * noise(), truth + 0.08 * noise(), truth + sr * noise()});
      b.reference.push_back(truth);
    }
    const auto r = arbiter.step(b);
    if (r.policy != "learned_domains") continue;
    ++learnedCalls;
    const auto l = static_cast<std::size_t>(std::find(o.methods.begin(), o.methods.end(), r.leader) - o.methods.begin());
    for (std::size_t e = 0; e < n; ++e) {
      int a = -1;
      double bestErr = inf;
      for (std::size_t m = 0; m < M; ++m)
        if (std::isfinite(r.predictedError[e * M + m]) && r.predictedError[e * M + m] < bestErr) { bestErr = r.predictedError[e * M + m]; a = static_cast<int>(m); }
      const double pl = r.predictedError[e * M + l];
      if (a < 0 || !std::isfinite(pl)) continue;  // no law (or none for the leader): no hysteresis
      const auto ai = static_cast<std::size_t>(a);
      const double bestLog = toLog(bestErr), leaderLog = toLog(pl);
      const double margin = std::sqrt(r.errorVariance[e * M + ai] + r.errorVariance[e * M + l]);
      const bool leaves = ai != l && bestLog + margin < leaderLog;  // Hysteresis.select
      const int want = leaves ? a : static_cast<int>(l);
      engineGot.push_back(r.selection[e]); engineWant.push_back(want);
      noMarginGot.push_back(ai != l && bestLog < leaderLog ? a : static_cast<int>(l));
      const auto sel = static_cast<std::size_t>(r.selection[e]);
      worseThanLeader.push_back(std::max(0.0, toLog(r.predictedError[e * M + sel]) - leaderLog));  // select_le_leader
      if (sel != l) { ++left; advantage.push_back(leaderLog - toLog(r.predictedError[e * M + sel])); marginOf.push_back(margin); }
      if (sel == l && ai != l && bestLog < leaderLog) ++keptWorse;  // keeps_worse, in the engine
      auto sq = [&](std::size_t m) { const double d = b.predictions[e * M + m] - b.reference[e]; return d * d; };
      engineSq += sq(sel); noMarginSq += sq(ai != l && bestLog < leaderLog ? ai : l); leaderSq += sq(l);
    }
  }
  const double checked = static_cast<double>(engineGot.size());
  std::printf("hysteresis: %zu learned-policy calls, %zu elements left the leader, %zu kept a leader predicted worse; "
              "realized RMSE %.5f (no margin %.5f, leader only %.5f)\n",
              learnedCalls, left, keptWorse, std::sqrt(engineSq / checked), std::sqrt(noMarginSq / checked), std::sqrt(leaderSq / checked));
  if (!learnedCalls || !left || !keptWorse) {
    std::fprintf(stderr, "hysteresisPairs: the run must use the learned policy, leave the leader and keep a worse one\n");
    ++failures;
  }
  expect(formal::checkAgreement("hysteresis.engine_select", "Trech.Methods.Hysteresis.select", engineGot, engineWant, 0.0, 0.0));
  expect(formal::checkAgreement("hysteresis.select_le_leader", "Trech.Methods.Hysteresis.select_le_leader", worseThanLeader,
                                std::vector<double>(worseThanLeader.size(), 0.0), 0.0, 0.0));
  // advantage_of_leave: margin < advantage on every element that left (strict: upper bound of margin is the advantage).
  std::vector<double> gap;
  for (std::size_t i = 0; i < advantage.size(); ++i) gap.push_back(advantage[i] - marginOf[i]);
  expect(formal::checkWithinBounds("hysteresis.advantage_of_leave", "Trech.Methods.Hysteresis.advantage_of_leave", gap,
                                   std::vector<double>(gap.size(), std::numeric_limits<double>::min()),
                                   std::vector<double>(gap.size(), inf), 0.0));
  // The margin is the standard error of the two predicted means (2026-12-05): it must keep the
  // learned gain. Realized RMSE no worse than 2% above the no-margin rule (measured 0.0349 vs
  // 0.0349; the earlier per-row margin gave 0.0451, the leader alone 0.0462).
  expect(formal::checkWithinBounds("hysteresis.margin_keeps_gain", "", {std::sqrt(engineSq / checked)}, {0.0},
                                   {1.02 * std::sqrt(noMarginSq / checked)}, 0.0));
  // keeps_worse: the margin matters. Without it the engine's selections differ.
  expect(formal::checkAgreement("hysteresis.no_margin_negative_control", "", noMarginGot, engineGot, 0.0, 0.0), false);
}

void arbiterPairs() {
  // Trech.Methods.Arbiter.squaredScore_mean_lt on the engine's MethodArbiter: with noisy references,
  // the method that predicts the conditional mean scores lowest and leads; biased methods lose.
  trech::ml::MethodArbiterOptions o;
  o.methods = {"low", "mean", "high"};
  o.features = {"x"};
  o.fallback = "low";  // the prior favours a biased method; evidence must overturn it
  trech::ml::MethodArbiter arbiter(o);
  std::uint64_t state = 0x2545f4914f6cdd1dULL;
  auto noise = [&]() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return 2.0 * (static_cast<double>(state >> 11) / 9007199254740992.0) - 1.0;  // [-1, 1)
  };
  const std::size_t n = 64;
  const double sigma = 0.2;
  std::string leader;
  for (int call = 0; call < 40; ++call) {
    trech::ml::MethodArbiterBatch b;
    b.time = call;
    b.count = n;
    for (std::size_t e = 0; e < n; ++e) {
      const double x = static_cast<double>(e) / static_cast<double>(n);
      const double mean = std::sin(3.0 * x) + 0.5 * x;
      b.features.push_back(x);
      b.predictions.insert(b.predictions.end(), {mean - 0.5 * sigma, mean, mean + 0.3 * sigma});
      b.reference.push_back(mean + sigma * noise());
    }
    leader = arbiter.step(b).leader;
  }
  const auto summary = arbiter.summary();
  std::vector<double> meanScore, otherScores;
  for (const char* m : {"low", "high"}) {
    meanScore.push_back(summary.at("methods").at("mean").at("rmse_common").get<double>());
    otherScores.push_back(summary.at("methods").at(m).at("rmse_common").get<double>());
  }
  // Bounds check: mean score <= each biased score (upper bound), from 0.
  expect(formal::checkWithinBounds("arbiter.mean_scores_lowest", "Trech.Methods.Arbiter.squaredScore_mean_lt",
                                   meanScore, {0.0, 0.0}, otherScores, 0.0));
  formal::LawCheck leads;
  leads.law = "arbiter.mean_leads";
  leads.leanDeclaration = "Trech.Methods.Arbiter.logError_lt_iff";
  leads.kind = "invariant";
  leads.samples = 1;
  leads.passed = leader == "mean" && summary.at("best_single_method") == "mean";
  if (!leads.passed) {
    leads.violations = 1;
    leads.detail = "leader " + leader + ", best single " + summary.at("best_single_method").get<std::string>();
  }
  expect(leads);
}

void decayPairs() {
  // Trech.Methods.Decay.decayed_eq_sum on decayedUpdate: the fold equals sum lam^age x.
  {
    std::vector<double> folded, closed;
    for (double lam : {1.0, 0.97, 0.8, 0.5}) {
      double score = 0.0;
      std::vector<double> x;
      for (int t = 0; t < 120; ++t) {
        x.push_back(std::sin(0.37 * t) * (1.0 + 0.1 * t) - 0.2);
        score = trech::ml::decayedUpdate(lam, score, x.back());
        double sum = 0.0;
        for (int u = 0; u <= t; ++u) sum += std::pow(lam, t - u) * x[static_cast<std::size_t>(u)];
        folded.push_back(score);
        closed.push_back(sum);
      }
    }
    expect(formal::checkAgreement("decay.closed_form", "Trech.Methods.Decay.decayed_eq_sum", folded, closed, 1e-12, 1e-13));
  }
  // The arbiter's leader ranking. Two methods, references y = x, the fallback biased: "good"
  // errs by 0.01, "bad" by 0.05 (+ 0.02 on every fifth call). good is no worse on every call it
  // shares with bad, so it ranks first (decayedMean_lt); the exported ew_log / ew_calls equal
  // the closed forms of the recorded call RMSEs (floor 1e-6, no output scale).
  auto run = [](bool goodAbstainsOnEasyCalls, std::vector<double>& logs, std::vector<double>& closed) {
    trech::ml::MethodArbiterOptions o;
    o.methods = {"good", "bad"};
    o.features = {"x"};
    o.fallback = "bad";
    trech::ml::MethodArbiter arbiter(o);
    const double lam = o.policyForgetting;
    const std::size_t n = 32;
    std::array<double, 2> ewLog{0.0, 0.0}, ewCalls{0.0, 0.0};
    std::string leader;
    for (int call = 0; call < 30; ++call) {
      // Easy calls (even): bad errs by 1e-4; good abstains in the counterexample run.
      const bool easy = call % 2 == 0;
      const double goodErr = 0.01, badErr = easy && goodAbstainsOnEasyCalls ? 1e-4 : 0.05 + (call % 5 == 0 ? 0.02 : 0.0);
      trech::ml::MethodArbiterBatch b;
      b.time = call;
      b.count = n;
      for (std::size_t e = 0; e < n; ++e) {
        const double x = static_cast<double>(e) / static_cast<double>(n);
        b.features.push_back(x);
        const double good = easy && goodAbstainsOnEasyCalls ? std::numeric_limits<double>::quiet_NaN() : x + goodErr;
        b.predictions.insert(b.predictions.end(), {good, x - badErr});
        b.reference.push_back(x);
      }
      const auto r = arbiter.step(b);
      leader = r.leader;
      for (std::size_t m = 0; m < 2; ++m) {
        const bool predicted = std::isfinite(r.callRmse[m]);
        ewLog[m] = lam * ewLog[m] + (predicted ? std::log(r.callRmse[m] + 1e-6) : 0.0);
        ewCalls[m] = lam * ewCalls[m] + (predicted ? 1.0 : 0.0);
      }
    }
    const auto state = arbiter.exportState(false);
    for (std::size_t m = 0; m < 2; ++m) {
      logs.push_back(state.at("ew_log")[m].get<double>());
      logs.push_back(state.at("ew_calls")[m].get<double>());
      closed.push_back(ewLog[m]);
      closed.push_back(ewCalls[m]);
    }
    return leader;
  };
  std::vector<double> logs, closed;
  const std::string shared = run(false, logs, closed);
  const std::string abstaining = run(true, logs, closed);
  expect(formal::checkAgreement("decay.arbiter_scores", "Trech.Methods.Decay.decayed_eq_sum", logs, closed, 1e-12, 1e-12));
  formal::LawCheck leads;
  leads.law = "decay.dominant_leads";
  leads.leanDeclaration = "Trech.Methods.Decay.decayedMean_lt";
  leads.kind = "invariant";
  leads.samples = 1;
  leads.passed = shared == "good";
  if (!leads.passed) { leads.violations = 1; leads.detail = "leader " + shared; }
  expect(leads);
  // decayedMean_needs_common_calls on the engine: good is better on every call both predicted,
  // but abstains on the easy ones, so the ranking (correctly, per its definition) leads with bad.
  formal::LawCheck common;
  common.law = "decay.needs_common_calls";
  common.leanDeclaration = "Trech.Methods.Decay.decayedMean_needs_common_calls";
  common.kind = "invariant";
  common.samples = 1;
  common.passed = abstaining == "bad";
  if (!common.passed) { common.violations = 1; common.detail = "leader " + abstaining; }
  expect(common);
  // Negative control: a fold without the decay is not the decayed closed form.
  {
    double score = 0.0, sum = 0.0;
    for (int t = 0; t < 20; ++t) score = trech::ml::decayedUpdate(1.0, score, 1.0);
    for (int u = 0; u < 20; ++u) sum += std::pow(0.8, 19 - u);
    expect(formal::checkAgreement("decay.negative_control", "", {score}, {sum}, 1e-12, 1e-13), false);
  }
}

void javascriptPairs() {
  // The JS classic implementations: their own checks, then agreement with the C++ ones.
  const auto root = std::filesystem::path(TRECH_SOURCE_DIR);
  const trech::test::TemporaryDirectory fixture;
  const auto path = fixture.path() / "formal.js";
  nlohmann::json eps = kEps, cosines = cosGrid();
  {
    std::ofstream script(path);
    script << "TRECH_INCLUDE(" << nlohmann::json((root / "js/trech_formal_laws.js").string()).dump() << ");\n"
           << "const L = TRECH_FORMAL_LAWS, eps = " << eps.dump() << ", cosines = " << cosines.dump() << ";\n"
           << R"JS(
const ratios = [], edges = [];
for (const e of eps) { edges.push(L.compton.edgeFraction(e)); for (const c of cosines) ratios.push(L.compton.scatteredEnergyRatio(e, c)); }
globalThis.TRECH_CONFIG = {formal: {
  checks: L.checkComptonBounds(eps, cosines, 1e-15).concat([
    L.checkAttenuationMemoryless(0.0707, [[0.5, 1], [3, 7], [12.5, 25], [40, 25]], 2e-15),
    L.checkConservedTotal('negative_control', '', [1, 2, 3], [1, 2, 3.5], 1e-12)]),
  ratios, edges}};
)JS";
  }
  trech::JsRuntime runtime;
  const auto config = nlohmann::json::parse(runtime.evalExperimentAndGetConfigJson(path.string()));
  const auto& out = config.at("formal");
  for (const auto& check : out.at("checks")) {
    formal::LawCheck c;
    c.law = "js:" + check.at("law").get<std::string>();
    c.leanDeclaration = check.at("lean_declaration").get<std::string>();
    c.samples = check.at("samples").get<std::size_t>();
    c.maxAbsError = check.at("max_abs_error").get<double>();
    c.passed = check.at("passed").get<bool>();
    c.detail = check.at("detail").get<std::string>();
    if (check.at("lean_status") != "not_checked_by_this_check" || check.at("role") != "validation") {
      std::fprintf(stderr, "JS law record overclaims its Lean status or role\n");
      ++failures;
    }
    expect(c, c.law != "js:negative_control");
  }
  std::vector<double> cppRatios, cppEdges, jsRatios = out.at("ratios"), jsEdges = out.at("edges");
  for (double e : kEps) {
    cppEdges.push_back(kn::comptonEdgeFraction(e));
    for (double c : cosGrid()) cppRatios.push_back(kn::scatteredEnergyRatio(e, c));
  }
  expect(formal::checkAgreement("compton.cpp_js_ratio", "Trech.Laws.Compton.scatteredEnergyRatio", cppRatios,
                                jsRatios, 0.0, 0.0));
  expect(formal::checkAgreement("compton.cpp_js_edge", "Trech.Laws.Compton.edgeFraction", cppEdges, jsEdges,
                                0.0, 0.0));
}

void runRecordContract() {
  // The run record behind `law_checks` and the provenance `formal` object.
  (void)formal::takeRunChecks();  // drop what the earlier sections recorded
  if (!formal::takeRunChecks().empty()) {
    std::fprintf(stderr, "takeRunChecks did not clear the run record\n");
    ++failures;
  }
  // No checks: the provenance record keeps its shape (no "formal" key).
  const trech::test::TemporaryDirectory dir;
  {
    trech::ProvenanceWriter writer((dir.path() / "plain.jsonl").string());
    trech::ProvenanceRecord record;
    record.phase = "run_end";
    writer.write(record);
    std::ifstream in(dir.path() / "plain.jsonl");
    if (nlohmann::json::parse(in).contains("formal")) {
      std::fprintf(stderr, "a run without law checks wrote a formal block\n");
      ++failures;
    }
  }
  // Two identical engine lattices merge into one record per check with count 2; a failing
  // validation record keeps its first detail whatever the arrival order.
  trech::lattice::LatticeSpec spec;
  spec.shape = {5, 4, 1};
  spec.flow = false;
  spec.scalarLattice = "D2Q5";
  trech::lattice::Lattice a(spec), b(spec);
  formal::LawCheck bad = formal::checkProbabilityVector("probability.run_record", "Trech.Methods.Transition.noEvent_nonneg",
                                                        {0.7, 0.7}, 1e-15);
  formal::LawCheck worse = bad;
  worse.detail = "a first detail";
  formal::recordRunCheck(bad, "validation");
  formal::recordRunCheck(worse, "validation");
  const auto checks = formal::takeRunChecks();
  bool merged = checks.size() == 4;
  for (const auto& c : checks) {
    if (c.at("origin") == "engine") merged = merged && c.at("count") == 2 && c.at("passed") == true;
    if (c.at("origin") == "validation")
      merged = merged && c.at("count") == 2 && c.at("passed") == false && c.at("detail") == "a first detail";
  }
  if (!merged || checks.front().at("origin") != "engine") {
    std::fprintf(stderr, "run record did not merge as specified: %s\n", checks.dump().c_str());
    ++failures;
  }
  // relative_tolerance: written for agreement checks with a relative bound (merged by max), and
  // absent from every other record so they keep their bytes.
  {
    formal::recordRunCheck(formal::checkAgreement("relative.run_record", "", {1.0}, {1.0}, 0.0, 1e-15), "engine");
    formal::recordRunCheck(formal::checkAgreement("relative.run_record", "", {1.0}, {1.0}, 0.0, 3e-15), "engine");
    formal::recordRunCheck(formal::checkWithinBounds("relative.bounds_record", "", {0.5}, {0.0}, {1.0}, 0.0), "engine");
    const auto records = formal::takeRunChecks();
    bool ok = records.size() == 2;
    for (const auto& r : records) {
      if (r.at("law") == "relative.run_record") ok = ok && r.value("relative_tolerance", 0.0) == 3e-15;
      if (r.at("law") == "relative.bounds_record") ok = ok && !r.contains("relative_tolerance");
    }
    if (!ok) {
      std::fprintf(stderr, "relative_tolerance not recorded as specified: %s\n", records.dump().c_str());
      ++failures;
    }
  }
  // The embedded law-source hash equals the one recomputed from the files (the same algorithm as
  // scripts/check_lean_laws.py sources_sha256), so the build is not stale.
  {
    const auto root = std::filesystem::path(TRECH_SOURCE_DIR);
    std::vector<std::string> files = {"formal/laws.json", "formal/Trech.lean"};
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root / "formal/Trech"))
      if (entry.path().extension() == ".lean")
        files.push_back(std::filesystem::relative(entry.path(), root).generic_string());
    std::sort(files.begin(), files.end());
    std::string digest;
    for (const auto& file : files) {
      std::ifstream in(root / file, std::ios::binary);
      const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      digest += file + "\n" + trech::sha256Hex(bytes) + "\n";
    }
    if (trech::sha256Hex(digest) != formal::sourcesSha256()) {
      std::fprintf(stderr, "embedded formal sources hash is stale; reconfigure the build\n");
      ++failures;
    }
  }
  // Provenance: no audit, an unreadable one, a mismatched one, a matching one.
  auto status = [&](const std::string& audit) { return formal::provenanceBlock(checks, audit).at("lean_status").get<std::string>(); };
  const auto block = formal::provenanceBlock(checks, "");
  if (formal::manifestSha256().size() != 64 || formal::sourcesSha256().size() != 64 ||
      block.at("failed_checks") != 1 || block.at("declarations").size() != 3 || status("") != "not_checked_by_this_run" ||
      status((dir.path() / "missing.json").string()) != "audit_unreadable") {
    std::fprintf(stderr, "provenance block without a valid audit is wrong: %s\n", block.dump().c_str());
    ++failures;
  }
  auto writeAudit = [&](const std::string& name, const std::string& sources, bool withAll) {
    nlohmann::json declarations = nlohmann::json::array();
    for (const auto& d : block.at("declarations"))
      if (withAll || d != "Trech.Methods.Transition.noEvent_nonneg")
        declarations.push_back({{"name", d}, {"standard_only", true}});
    const nlohmann::json audit = {{"schema", "trech_lean_audit_v1"}, {"passed", true},
                                  {"manifest", {{"sha256", formal::manifestSha256()}}},
                                  {"sources_sha256", sources}, {"declarations", declarations}};
    std::ofstream(dir.path() / name) << audit.dump();
    return (dir.path() / name).string();
  };
  const std::string matching = writeAudit("audit.json", formal::sourcesSha256(), true);
  if (status(writeAudit("stale.json", std::string(64, '0'), true)) != "audit_mismatch" ||
      status(writeAudit("partial.json", formal::sourcesSha256(), false)) != "audit_incomplete" ||
      status(matching) != "audited") {
    std::fprintf(stderr, "provenance block does not grade the audit as specified\n");
    ++failures;
  }
  // The JS side: TRECH_FORMAL_LAWS.record reaches the same record, and rejects foreign records.
  const auto root = std::filesystem::path(TRECH_SOURCE_DIR);
  const auto path = dir.path() / "record.js";
  std::ofstream(path) << "TRECH_INCLUDE(" << nlohmann::json((root / "js/trech_formal_laws.js").string()).dump() << ");\n"
                      << R"JS(
const L = TRECH_FORMAL_LAWS;
let rejected = false;
try { L.record({law: "forged", role: "scenario"}); } catch (e) { rejected = true; }
globalThis.TRECH_CONFIG = {formal: {
  recorded: L.record(L.checkComptonBounds([0.5, 1.3], [-1, 0, 1], 1e-15)),
  probability: L.record(L.checkProbabilityVector("transition.js_probability", "Trech.Methods.Transition.noEvent_nonneg", [0.25, 0.75], 1e-15)),
  rejected}};
)JS";
  trech::JsRuntime runtime;
  const auto out = nlohmann::json::parse(runtime.evalExperimentAndGetConfigJson(path.string())).at("formal");
  const auto jsChecks = formal::takeRunChecks();
  bool js = out.at("recorded") == 2 && out.at("probability") == 1 && out.at("rejected") == true && jsChecks.size() == 3;
  for (const auto& c : jsChecks) js = js && c.at("origin") == "validation" && c.at("passed") == true;
  // The JS agreement record carries its relative bound into the run record; others do not.
  for (const auto& c : jsChecks) {
    if (c.at("law") == "compton.edge_at_backscatter") js = js && c.value("relative_tolerance", 0.0) == 1e-15;
    else js = js && !c.contains("relative_tolerance");
  }
  if (!js) {
    std::fprintf(stderr, "JS law-check recording failed: %s %s\n", out.dump().c_str(), jsChecks.dump().c_str());
    ++failures;
  }
  std::printf("%-40s run record, provenance block and JS recording %s\n", "formal.run_record",
              merged && js ? "pass" : "FAIL");
}

void reactionEnergyPairs() {
  // js/trech_process_operators.js books reaction enthalpy per fired channel and lets a thermal
  // binding balance against it (Trech.Methods.ReactionEnergy). A planned fake engine fires one
  // channel (or none) per element, including a second channel with the same delta and enthalpy.
  const auto root = std::filesystem::path(TRECH_SOURCE_DIR);
  const trech::test::TemporaryDirectory fixture;
  const auto path = fixture.path() / "reaction.js";
  constexpr int kCells = 64;
  std::vector<int> plan(kCells);
  std::vector<double> split(kCells), burn(kCells), heatCapacity(kCells);
  for (int i = 0; i < kCells; ++i) {
    plan[i] = (i * 7 + 3) % 4;  // 0 none, 1 split, 2 burn, 3 burn_again
    split[i] = 480.0 + 0.37 * i;
    burn[i] = -(470.0 + 0.11 * i);
    heatCapacity[i] = 40.0 + 0.5 * i;
  }
  {
    std::ofstream script(path);
    script << "TRECH_INCLUDE(" << nlohmann::json((root / "js/trech_process_operators.js").string()).dump() << ");\n"
           << "const plan = " << nlohmann::json(plan).dump() << ", split = " << nlohmann::json(split).dump()
           << ", burn = " << nlohmann::json(burn).dump() << ", heat = " << nlohmann::json(heatCapacity).dump() << ";\n"
           << R"JS(
const P = TRECH_PROCESS_OPERATORS, names = [null, 'split', 'burn', 'burn_again'];
const cells = P.bind({id:'cells', operation:'react', operator_role:'r', element_kind:'cell',
  species:[{name:'water', unit:'molecule'}, {name:'hydrogen', unit:'molecule'}, {name:'oxygen', unit:'molecule'}],
  aux:[{name:'h_split', unit:'J'}, {name:'h_burn', unit:'J'}],
  channels:[{name:'split', delta:{water:-2, hydrogen:2, oxygen:1}}, {name:'burn', delta:{water:2, hydrogen:-2, oxygen:-1}},
            {name:'burn_again', delta:{water:2, hydrogen:-2, oxygen:-1}}],
  conservation:[{name:'H', coefficients:{water:2, hydrogen:2}}, {name:'O', coefficients:{water:1, oxygen:2}}],
  provenance:{basis:'conformance'}, energy_balance:{unit:'J', channels:[{channel:'split', enthalpy:'h_split'},
    {channel:'burn', enthalpy:'h_burn'}, {channel:'burn_again', enthalpy:'h_burn'}]}});
const engine = {runtime:{mode:'predictive'}, react(spec) {
  plan.forEach((k, i) => { const c = spec.channels.find(x => x.name === names[k]);
    if (c) for (const [s, d] of Object.entries(c.delta)) spec.state[s][i] += d; });
  return {ran:true}; }};
const n = plan.length, dt = 0.25;
const step = cells.advance(engine, {water:Array(n).fill(10), hydrogen:Array(n).fill(4), oxygen:Array(n).fill(2),
  h_split:split, h_burn:burn}, dt, {});
const absorbed = step.energy.absorbed;
const thermal = P.bind({id:'heat', operation:'evolve', operator_role:'t', element_kind:'cell',
  fields:[{name:'temperature_k', unit:'K'}], aux:[{name:'heat_capacity', unit:'J/K'}, {name:'reaction_power_w', unit:'W'}],
  provenance:{basis:'conformance'}, energy_balance:{unit:'J', source:'reaction_power_w', relative_tolerance:1e-12,
    terms:[{field:'temperature_k', per_unit:'heat_capacity'}]}});
const warm = {runtime:{mode:'predictive'}, evolve(spec) {
  spec.state.temperature_k = spec.state.temperature_k.map((t, i) => t - absorbed[i] / heat[i]); return {ran:true}; }};
const state = {temperature_k:Array(n).fill(300), heat_capacity:heat, reaction_power_w:absorbed.map(a => -a / dt)};
const coupled = thermal.advance(warm, state, dt, {});
globalThis.TRECH_CONFIG = {reaction: {accepted: step.accepted && coupled.accepted, absorbed,
  net: step.energy.net_absorbed, uptake: step.energy.uptake, released: step.energy.released,
  thermal: state.temperature_k.map((t, i) => (t - 300) * heat[i])}};
)JS";
  }
  trech::JsRuntime runtime;
  const auto out = nlohmann::json::parse(runtime.evalExperimentAndGetConfigJson(path.string())).at("reaction");
  if (!out.at("accepted").get<bool>()) {
    std::fprintf(stderr, "reaction energy conformance steps were not accepted: %s\n", out.dump().c_str());
    ++failures;
    return;
  }
  const std::vector<double> absorbed = out.at("absorbed"), thermal = out.at("thermal");
  std::vector<double> expectedFired, bookedFired, bookedUnchanged;
  for (int i = 0; i < kCells; ++i) {
    if (plan[i] == 0) { bookedUnchanged.push_back(absorbed[i]); continue; }
    expectedFired.push_back(plan[i] == 1 ? split[i] : burn[i]);
    bookedFired.push_back(absorbed[i]);
  }
  expect(formal::checkAgreement("process.reaction_identified_enthalpy",
                                "Trech.Methods.ReactionEnergy.identify_enthalpy", expectedFired, bookedFired, 0.0, 0.0));
  expect(formal::checkAgreement("process.reaction_unchanged_zero", "Trech.Methods.ReactionEnergy.identify_none",
                                std::vector<double>(bookedUnchanged.size(), 0.0), bookedUnchanged, 0.0, 0.0));
  // Coupled total: chemical plus thermal energy is conserved within the summed tolerances
  // (the thermal binding's 1e-12 relative tolerance of each element's exchange).
  double gross = 0.0;
  std::vector<double> total(kCells);
  for (int i = 0; i < kCells; ++i) { total[i] = absorbed[i] + thermal[i]; gross += std::abs(absorbed[i]); }
  expect(formal::checkWithinBounds("process.reaction_coupled_total", "Trech.Methods.ReactionEnergy.coupled_total",
                                   {formal::compensatedSum(total.data(), total.size())}, {-1e-12 * gross},
                                   {1e-12 * gross}, 0.0));
  // Negative control: dropping one element's thermal response breaks the coupled total.
  auto dropped = total;
  dropped[1] = absorbed[1];
  expect(formal::checkWithinBounds("process.reaction_coupled_total_control", "",
                                   {formal::compensatedSum(dropped.data(), dropped.size())}, {-1e-12 * gross},
                                   {1e-12 * gross}, 0.0), false);
  const double net = out.at("net"), uptake = out.at("uptake"), released = out.at("released");
  expect(formal::checkAgreement("process.reaction_net_split",
                                "Trech.Methods.ReactionEnergy.net_eq_uptake_sub_released", {net},
                                {uptake - released}, 0.0, 1e-12));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string(argv[1]) == "--occupancy-bins") return occupancyBinsMode(argv[2]);
  if ((argc == 4 || argc == 5) && std::string(argv[1]) == "--recorded-arbitration") {
    try {
      return recordedArbitrationMode(argv[2], argv[3], argc == 5 ? argv[4] : nullptr);
    } catch (const std::exception& error) {
      std::fprintf(stderr, "%s\n", error.what());
      return 1;
    }
  }
  if ((argc == 4 || argc == 5) && std::string(argv[1]) == "--recorded-rivals") {
    try {
      return recordedRivalsMode(argv[2], argv[3], argc == 5 ? argv[4] : nullptr);
    } catch (const std::exception& error) {
      std::fprintf(stderr, "%s\n", error.what());
      return 1;
    }
  }
  try {
    comptonPairs();
    energyBalancePairs();
    stepAccountPairs();
    twoBodyPairs();
    attenuationPairs();
    latticePairs();
    scalarLatticePairs();
    forcePairs();
    relaxPairs();
    movingWallPairs();
    advectPairs();
    addScalarPairs();
    buoyancyPairs();
    splittingPairs();
    stopPairs();
    velocitySetPairs();
    ratePairs();
    timestepPairs();
    projectionPairs();
    neighbourSetPairs();
    shallowWaterPairs();
    wallPairs();
    transitionPairs();
    transitionConservation();
    detailedBalancePairs();
    welfordPairs();
    pairConservation();
  messagePassing();
  domainRoute();
    evolvePairs();
    bandPairs();
    cascadePairs();
    coveragePairs();
    domainPairs();
    setPoolPairs();
    absentSlotPairs();
    withholdPairs();
    outputLinkPairs();
    groupPairs();
    liftLineagePairs();
    leastSquaresPairs();
    routePairs();
    arbiterPairs();
    priorPairs();
    hysteresisPairs();
    policyGatePairs();
    frozenArbiterPairs();
    unseenPriorPairs();
    transferPairs();
    lastErrorPairs();
    errorReadingPairs();
    evidenceStartPairs();
    decayPairs();
    javascriptPairs();
    reactionEnergyPairs();
    runRecordContract();
    const auto sample = formal::checkProbabilityVector("probability.example", "", {0.25, 0.25, 0.5}, 1e-15);
    expect(sample);
    if (sample.toJson().at("lean_status") != "not_checked_by_this_check") ++failures;
    expect(formal::checkProbabilityVector("probability.negative_control", "", {0.6, 0.6, -0.2}, 1e-15), false);
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
  return failures ? 1 : 0;
}
