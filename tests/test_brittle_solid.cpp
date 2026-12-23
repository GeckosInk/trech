// Brittle-solid method (trech/core/BrittleSolid.hpp), against exact and analytic results:
//  1. a uniform temperature change expands a free body by alpha dT and stresses nothing;
//  2. film heating: the heat each surface reports equals the change of heat content, and a slab
//     heated on both faces follows the Fourier series of one-dimensional conduction;
//  3. a free plate with a temperature profile across its thickness carries the in-plane stress
//     E alpha / (1 - nu) (mean T - T);
//  4. a plate cooled evenly from above its transition keeps compression at its surfaces and tension
//     inside, near the -2:1 of a parabolic profile, and Bartenev's magnitude; the same plate cooled
//     slowly keeps almost none, and an elastic one (no viscosity) keeps none;
//  5. a flawed vertex fails at K_IC / (1.12 sqrt(pi a));
//  6. a stressed body with no flaw stays at rest in the dynamic stage;
//  7. a stressed plate broken at one flaw: no mass, momentum or energy appears, motion, strain and new
//     surface never exceed the energy the plate stored, the crack front is no faster than the terminal
//     speed; a tempered plate ends as many small pieces, an annealed one as one or two large ones
//     when a weak edge fails and as several when a stronger one does;
//  8. the same run twice gives the same bytes, and invalid declarations are refused.
#include "trech/core/BrittleSolid.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace trech::solid;

namespace {
int failures = 0;
void check(bool ok, const std::string& message) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message.c_str()); ++failures; }
}
void near(double got, double want, double tolerance, const std::string& what) {
  char text[256];
  std::snprintf(text, sizeof text, "%s: %.6g, expected %.6g +- %.3g", what.c_str(), got, want, tolerance);
  check(std::abs(got - want) <= tolerance, text);
}
constexpr double kPi = 3.14159265358979323846;

// A box of nx * ny * nz cells, each cut into six tetrahedra along the same diagonal.
BrittleSolidSpec box(int nx, int ny, int nz, double lx, double ly, double lz) {
  BrittleSolidSpec s;
  auto id = [&](int i, int j, int k) { return i + (nx + 1) * (j + (ny + 1) * k); };
  for (int k = 0; k <= nz; ++k)
    for (int j = 0; j <= ny; ++j)
      for (int i = 0; i <= nx; ++i) s.vertices.push_back({lx * i / nx, ly * j / ny, lz * k / nz});
  const int order[6][3] = {{0, 1, 2}, {1, 2, 0}, {2, 0, 1}, {1, 0, 2}, {0, 2, 1}, {2, 1, 0}};
  for (int k = 0; k < nz; ++k)
    for (int j = 0; j < ny; ++j)
      for (int i = 0; i < nx; ++i)
        for (int p = 0; p < 6; ++p) {
          int at[3] = {i, j, k};
          std::array<int, 4> t{id(i, j, k), 0, 0, 0};
          for (int q = 0; q < 3; ++q) {
            ++at[order[p][q]];
            t[q + 1] = id(at[0], at[1], at[2]);
          }
          if (p >= 3) std::swap(t[2], t[3]);
          s.tetrahedra.push_back(t);
        }
  SolidSurface low{"low", {}}, high{"high", {}};
  for (int j = 0; j < ny; ++j)
    for (int i = 0; i < nx; ++i) {
      low.faces.push_back({id(i, j, 0), id(i + 1, j + 1, 0), id(i + 1, j, 0)});
      low.faces.push_back({id(i, j, 0), id(i, j + 1, 0), id(i + 1, j + 1, 0)});
      high.faces.push_back({id(i, j, nz), id(i + 1, j, nz), id(i + 1, j + 1, nz)});
      high.faces.push_back({id(i, j, nz), id(i + 1, j + 1, nz), id(i, j + 1, nz)});
    }
  s.surfaces = {low, high};
  s.youngModulusPa = 70e9;
  s.poissonRatio = 0.22;
  s.densityKgM3 = 2500;
  s.expansionPerK = 9e-6;
  s.conductivityWMK = {{}, {1.0}};
  s.heatCapacityJKgK = {{}, {800.0}};
  s.toughnessPaSqrtM = 0.75e6;
  s.flawDepthM.assign(s.vertices.size(), 0.0);
  s.temperatureK.assign(s.vertices.size(), 300.0);
  return s;
}

int nearest(const BrittleSolidSpec& s, double x, double y, double z) {
  int best = 0;
  double d2 = 1e300;
  for (std::size_t i = 0; i < s.vertices.size(); ++i) {
    const auto& v = s.vertices[i];
    const double d = (v[0] - x) * (v[0] - x) + (v[1] - y) * (v[1] - y) + (v[2] - z) * (v[2] - z);
    if (d < d2) { d2 = d; best = static_cast<int>(i); }
  }
  return best;
}

// A log10 viscosity line through 10^12 Pa s at 830 K, falling a decade every 25 K (a soda-lime-like
// transition without naming one).
PropertyTable viscosity() {
  PropertyTable t;
  for (double k = 600; k <= 1100; k += 10) {
    t.temperatureK.push_back(k);
    t.value.push_back(12.0 - (k - 830.0) / 25.0);
  }
  return t;
}

BrittleSolid cooled(double film, double seconds, double dt, bool viscous, int cells = 10, int layers = 6, double flaw = 0.0) {
  auto s = box(cells, cells, layers, 0.05, 0.05, 0.004);
  s.temperatureK.assign(s.vertices.size(), 1080.0);
  if (viscous) s.log10ViscosityPaS = viscosity();
  if (flaw > 0) s.flawDepthM[nearest(s, 0.0, 0.025, 0.002)] = flaw;
  BrittleSolid b(s);
  for (double t = 0; t < seconds; t += dt) {
    b.heat(dt, {{"low", {film}, {300.0}}, {"high", {film}, {300.0}}});
    check(b.equilibrate().converged, "the static solve converges while cooling");
    b.relax(dt);
  }
  // Remove what is left of the temperature difference.
  for (int i = 0; i < 40; ++i) b.heat(100.0, {{"low", {500.0}, {300.0}}, {"high", {500.0}, {300.0}}});
  check(b.equilibrate(1e-8).converged, "the static solve converges when cold");
  return b;
}

// Mass fractions of the pieces, largest first.
std::vector<double> pieces(const BrittleSolid& b) {
  int count = 0;
  const auto ids = b.fragmentOfTetrahedron(&count);
  const auto lumps = b.lumps();
  std::vector<double> mass(count, 0.0);
  for (std::size_t i = 0; i < ids.size(); ++i) mass[ids[i]] += lumps[i].massKg / b.massKg();
  std::sort(mass.rbegin(), mass.rend());
  return mass;
}

void statics() {
  {  // 1
    auto s = box(4, 4, 4, 0.02, 0.02, 0.02);
    s.temperatureK.assign(s.vertices.size(), 300.0);
    BrittleSolid b(s);
    for (int i = 0; i < 400; ++i) b.heat(1000.0, {{"low", {1e4}, {400.0}}, {"high", {1e4}, {400.0}}});
    b.equilibrate(1e-10);
    double most = 0;
    for (double p : b.principalStress()) most = std::max(most, std::abs(p));
    check(most < 1e3, "uniform heating stresses nothing");
    const auto x = b.positions();
    near(x[nearest(s, 0.02, 0, 0)][0] - x[0][0], 0.02 * (1 + 9e-6 * 100), 1e-10, "free expansion");
    near(b.massKg(), 2500 * 8e-6, 1e-12, "mass");
  }
  {  // 2 and 3
    const double L = 0.004;
    auto s = box(12, 12, 10, 0.04, 0.04, L);
    BrittleSolid b(s);
    const double h = 1000, diffusivity = 1.0 / (2500 * 800), dt = 0.02;
    double in = 0, stored = 0;
    int n = 0;
    for (; n * dt < 2.0 - 1e-9; ++n) {
      const auto r = b.heat(dt, {{"low", {h}, {400.0}}, {"high", {h}, {400.0}}});
      in += r.heatInJ[0] + r.heatInJ[1];
      stored += r.storedJ;
      near(r.heatInJ[0], r.heatInJ[1], 1e-3 * r.heatInJ[1], "equal faces take equal heat");
    }
    near(in, stored, 1e-6 * stored, "heat in equals heat stored");
    // Fourier series for a slab of half thickness a with a film on both faces.
    const double a = L / 2, biot = h * a / 1.0;
    auto exact = [&](double z, double t) {
      double sum = 0;
      for (int m = 0; m < 12; ++m) {
        double lo = m * kPi, hi = m * kPi + kPi / 2;
        for (int i = 0; i < 80; ++i) {
          const double mid = 0.5 * (lo + hi);
          (mid * std::sin(mid) - biot * std::cos(mid) > 0) == (std::cos(m * kPi) > 0) ? hi = mid : lo = mid;
        }
        sum += 4 * std::sin(lo) / (2 * lo + std::sin(2 * lo)) * std::cos(lo * z / a) * std::exp(-lo * lo * diffusivity * t / (a * a));
      }
      return 400.0 - 100.0 * sum;
    };
    const auto T = b.temperatures();
    near(T[nearest(s, 0.02, 0.02, 0)], exact(a, 2.0), 0.7, "surface temperature of a slab");
    near(T[nearest(s, 0.02, 0.02, a)], exact(0, 2.0), 0.7, "mid temperature of a slab");
    check(b.equilibrate(1e-8).converged, "the static solve converges");
    double mean = 0;
    std::vector<double> profile;
    for (int k = 0; k <= 10; ++k) profile.push_back(T[nearest(s, 0.02, 0.02, k * L / 10)]);
    for (int k = 0; k < 10; ++k) mean += 0.05 * (profile[k] + profile[k + 1]);
    const double modulus = 70e9 * 9e-6 / (1 - 0.22), swing = modulus * (profile[0] - profile[5]);
    for (int k = 0; k <= 10; ++k)
      near(b.stressIn(nearest(s, 0.02, 0.02, k * L / 10), {1, 0, 0}), modulus * (mean - profile[k]), 0.06 * swing,
           "in-plane stress of a heated plate, layer " + std::to_string(k));
  }
  {  // 4
    const double L = 0.004, film = 300;
    const auto fast = cooled(film, 60, 0.25, true);
    const auto& s = fast.spec();
    const double surface = fast.stressIn(nearest(s, 0.025, 0.025, 0), {1, 0, 0});
    const double middle = fast.stressIn(nearest(s, 0.025, 0.025, L / 2), {1, 0, 0});
    std::printf("tempered plate: surface %.1f MPa, middle %.1f MPa\n", surface / 1e6, middle / 1e6);
    check(surface < 0 && middle > 0, "tempering leaves the surface in compression and the middle in tension");
    near(surface / middle, -2.0, 0.45, "surface to middle stress of a tempered plate");
    // Bartenev: the temperature difference between middle and mean at the transition freezes in.
    // Quasi-steady parabola: middle - mean = q L / (12 k), q = film (T - ambient). At 40 K/s the
    // relaxation time overtakes the cooling near 880 K (viscosity 10^10 Pa s).
    const double bartenev = 70e9 * 9e-6 / (1 - 0.22) * film * (880.0 - 300.0) * L / 12.0;
    near(middle, bartenev, 0.4 * bartenev, "middle tension against Bartenev's estimate");
    const auto slow = cooled(3.0, 4000, 20.0, true);
    const double kept = slow.stressIn(nearest(s, 0.025, 0.025, 0), {1, 0, 0});
    check(std::abs(kept) < 0.03 * std::abs(surface), "slow cooling leaves little residual stress");
    const auto elastic = cooled(film, 20, 0.5, false);
    check(std::abs(elastic.stressIn(nearest(s, 0.025, 0.025, 0), {1, 0, 0})) < 1e4, "an elastic plate keeps no residual stress");
  }
  {  // 5
    auto s = box(2, 2, 2, 0.01, 0.01, 0.01);
    BrittleSolid b(s);
    near(b.strengthPa(70e-6), 0.75e6 / (1.12 * std::sqrt(kPi * 70e-6)), 1.0, "strength of a 70 um flaw");
    check(std::isinf(b.strengthPa(0)), "no flaw, no failure");
    check(b.failure().vertex == -1, "a body without flaws reports no failure site");
  }
}

void tempered() {  // 6 and 7
  auto quiet = cooled(500, 40, 0.25, true, 16, 4);
  quiet.beginFracture();
  const auto rest = quiet.fracture(10e-6);
  check(rest.cuts == 0 && rest.fragments == 1, "no flaw, no crack");
  check(rest.kineticJ < 1e-4 * rest.elasticJ, "a balanced residual stress sets nothing in motion");

  // One deep flaw in the middle of an edge, at mid thickness, where the residual stress is tension.
  auto b = cooled(500, 40, 0.25, true, 16, 4, 4e-3);
  check(b.failure().index > 1, "the flaw fails under the residual stress alone");
  b.beginFracture();
  double energy = 0, front = -1, open = 0;
  BrittleSolid::FractureReport r;
  for (int i = 0; i < 60; ++i) {
    r = b.fracture(1e-6);
    if (i == 0) energy = r.initialElasticJ;
    const double sum = r.elasticJ + r.kineticJ + r.cohesionJ + r.contactJ + r.dampingJ;
    open = std::max(open, std::abs(sum / r.initialElasticJ - 1.0));
    check(r.elasticJ + r.kineticJ <= energy * 1.002, "fracture creates no energy at " + std::to_string(i) + " us");
    energy = r.elasticJ + r.kineticJ;
    if (front < 0) {
      const auto x = b.positions();
      const auto skin = b.boundary();
      for (std::size_t f = 0; f < skin.faces.size(); ++f)
        if (skin.crack[f] && x[skin.faces[f][0]][0] > 0.045) front = r.timeS;
    }
  }
  const auto mass = pieces(b);
  std::printf("tempered: %d cuts, %d pieces, largest %.3f; J: stored %.4g, left %.4g, moving %.3g, surface %.3g (%.3g cm2), closing %.3g; front crossed in %.3g us\n", r.cuts,
              r.fragments, mass[0], r.initialElasticJ, r.elasticJ, r.kineticJ, r.surfaceEnergyJ, r.crackAreaM2 * 1e4, r.contactJ, front * 1e6);
  std::printf("tempered: cohesion took %.4g J, damping %.4g J; the balance is open by at most %.2g of the stored energy\n", r.cohesionJ, r.dampingJ, open);
  // Speeds are known half a step apart from the strain, so the balance breathes a little on the way.
  check(open < 3e-3, "strain, motion, cohesion, contact and damping add up to the stored energy");
  check(r.cohesionJ > 0 && r.contactJ > 0 && r.dampingJ > 0, "every sink takes energy, none returns it");
  check(r.nucleations == 1, "one flaw starts one crack");
  check(mass[0] < 0.08, "a tempered plate shatters into small pieces");
  check(front > 0.045 / (0.5 * b.rayleighSpeedMS()) * 0.95, "the crack front is no faster than the terminal speed");
  double total = 0, speed = 0;
  Vec3 momentum{0, 0, 0};
  for (const auto& l : b.lumps()) {
    total += l.massKg;
    for (int k = 0; k < 3; ++k) {
      momentum[k] += l.massKg * l.velocity[k];
      speed += l.massKg * std::abs(l.velocity[k]);
    }
  }
  near(total, b.massKg(), 1e-12, "mass through fracture");
  check(std::abs(momentum[0]) + std::abs(momentum[1]) + std::abs(momentum[2]) < 1e-3 * speed, "momentum through fracture");
}

// A hot spot stretches the cold rim of a stress-free plate until its one flaw, there, fails.
std::vector<double> thermalBreak(double flaw) {
  auto s = box(16, 16, 4, 0.05, 0.05, 0.004);
  s.flawDepthM[nearest(s, 0.0, 0.025, 0.004)] = flaw;
  BrittleSolid b(s);
  std::vector<double> film(s.vertices.size(), 0.0);
  for (std::size_t i = 0; i < film.size(); ++i)
    if (std::hypot(s.vertices[i][0] - 0.025, s.vertices[i][1] - 0.025) < 0.012) film[i] = 100.0;
  double t = 0;
  for (; t < 100 && b.failure().index < 1; t += 0.5) {
    b.heat(0.5, {{"low", film, {1500.0}}, {"high", film, {1500.0}}});
    b.equilibrate();
  }
  const auto f = b.failure();
  check(f.index >= 1, "a hot spot breaks an annealed plate at its rim");
  b.beginFracture();
  const auto r = b.fracture(60e-6);
  const auto mass = pieces(b);
  std::printf("annealed, %.0f um flaw: fails after %.1f s at %.1f MPa; largest pieces %.3f %.3f %.3f\n", flaw * 1e6, t, f.stressPa / 1e6, mass[0], mass[1], mass[2]);
  check(std::abs(r.elasticJ + r.kineticJ + r.cohesionJ + r.contactJ + r.dampingJ - r.initialElasticJ) < 1e-3 * r.initialElasticJ,
        "the annealed fracture's energy balance closes");
  std::printf("  stored %.3g J: left %.3g, moving %.3g, cohesion %.3g (toughness x area %.3g), contact %.3g, damping %.3g\n", r.initialElasticJ,
              r.elasticJ, r.kineticJ, r.cohesionJ, r.surfaceEnergyJ, r.contactJ, r.dampingJ);
  check(r.cohesionJ > 0, "opening cracks take energy");
  return mass;
}

void annealed() {  // 7
  // Fractography: a crack runs about (2 MPa sqrt(m) / breaking stress)^2 before it branches, so 11 mm
  // at 19 MPa and 3 mm at 39 MPa on this 50 mm plate.
  const auto weak = thermalBreak(400e-6), strong = thermalBreak(100e-6);
  check(weak[0] + weak[1] > 0.85, "an annealed plate with a weak edge ends as one or two large pieces");
  auto large = [](const std::vector<double>& mass) { return std::count_if(mass.begin(), mass.end(), [](double m) { return m > 0.03; }); };
  check(large(strong) >= 4 && large(weak) <= 2, "a stronger edge breaks at a higher stress and branches more");
  check(strong[0] > 0.2, "even then an annealed plate keeps large pieces");
}

void contract() {
  {  // 8
    auto run = [] {
      auto s = box(8, 8, 3, 0.03, 0.03, 0.003);
      s.flawDepthM.assign(s.vertices.size(), 80e-6);
      BrittleSolid b(s);
      std::vector<double> film(s.vertices.size(), 0.0);
      film[nearest(s, 0.015, 0.015, 0)] = 5000;
      for (int i = 0; i < 400 && b.failure().index < 1; ++i) {
        b.heat(0.1, {{"low", film, {1500.0}}});
        b.equilibrate();
      }
      b.beginFracture();
      b.fracture(20e-6);
      return b.positions();
    };
    check(run() == run(), "a repeated run gives the same positions");
    auto refused = [](const std::function<void(BrittleSolidSpec&)>& spoil) {
      auto s = box(2, 2, 2, 1, 1, 1);
      spoil(s);
      try { BrittleSolid b(s); } catch (const std::invalid_argument&) { return true; }
      return false;
    };
    check(refused([](auto& s) { std::swap(s.tetrahedra[0][0], s.tetrahedra[0][1]); }), "an inverted tetrahedron is refused");
    check(refused([](auto& s) { s.tetrahedra[0][0] = 999; }), "an unknown vertex is refused");
    check(refused([](auto& s) { s.youngModulusPa = 0; }), "a missing modulus is refused");
    check(refused([](auto& s) { s.surfaces[0].faces[0] = {0, 1, 13}; }), "an interior face is refused as surface");
    check(refused([](auto& s) { s.temperatureK.pop_back(); }), "a missing temperature is refused");
    check(refused([](auto& s) { s.vertices.push_back({5, 5, 5}); s.temperatureK.push_back(300); s.flawDepthM.push_back(0); }), "an orphan vertex is refused");
  }
}
}  // namespace

int main(int argc, char** argv) {
  const std::string only = argc > 1 ? argv[1] : "";
  const std::pair<const char*, void (*)()> groups[] = {{"statics", statics}, {"tempered", tempered}, {"annealed", annealed}, {"contract", contract}};
  bool known = only.empty();
  for (const auto& [name, run] : groups)
    if (only.empty() || only == name) {
      run();
      known = true;
    }
  check(known, "unknown group " + only);
  if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
  else std::puts("brittle solid: all checks passed");
  return failures ? 1 : 0;
}
