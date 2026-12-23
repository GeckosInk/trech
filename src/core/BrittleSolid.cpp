#include "trech/core/BrittleSolid.hpp"

#include "VectorMath.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>

namespace trech::solid {

using namespace trech::vec;

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int kFace[4][3] = {{1, 2, 3}, {0, 3, 2}, {0, 1, 3}, {0, 2, 1}};  // outward, opposite vertex f

[[noreturn]] void refuse(const std::string& what) { throw std::invalid_argument("brittle solid: " + what); }

void requireTable(const PropertyTable& t, const char* name, bool positive) {
  if (t.value.size() != t.temperatureK.size() && !(t.value.size() == 1 && t.temperatureK.empty()))
    refuse(std::string(name) + " needs one value per temperature");
  for (std::size_t i = 0; i < t.value.size(); ++i) {
    if (!std::isfinite(t.value[i]) || (positive && !(t.value[i] > 0))) refuse(std::string(name) + " has an invalid value");
    if (i > 0 && !(t.temperatureK[i] > t.temperatureK[i - 1])) refuse(std::string(name) + " temperatures must increase");
  }
}

double trace(const Sym3& s) { return s[0] + s[1] + s[2]; }

double normalComponent(const Sym3& s, const V& n) {
  return s[0] * n[0] * n[0] + s[1] * n[1] * n[1] + s[2] * n[2] * n[2] +
         2.0 * (s[3] * n[0] * n[1] + s[4] * n[1] * n[2] + s[5] * n[2] * n[0]);
}

V traction(const Sym3& s, const V& g) {
  return {s[0] * g[0] + s[3] * g[1] + s[5] * g[2], s[3] * g[0] + s[1] * g[1] + s[4] * g[2],
          s[5] * g[0] + s[4] * g[1] + s[2] * g[2]};
}

// Gradients of the four linear shape functions and the signed volume.
double shapeGradients(const V& a, const V& b, const V& c, const V& d, std::array<Vec3, 4>& g) {
  const V e1 = sub(b, a), e2 = sub(c, a), e3 = sub(d, a);
  const double six = dot(e1, cross(e2, e3));
  g[1] = scale(cross(e2, e3), 1.0 / six);
  g[2] = scale(cross(e3, e1), 1.0 / six);
  g[3] = scale(cross(e1, e2), 1.0 / six);
  g[0] = scale(add(add(g[1], g[2]), g[3]), -1.0);
  return six / 6.0;
}

std::array<int, 3> sorted(std::array<int, 3> f) {
  std::sort(f.begin(), f.end());
  return f;
}

// Inverse of a positive definite 3x3 block in rows; false when it has none.
bool invert(const std::array<double, 9>& m, std::array<double, 9>& out) {
  const double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
  if (!(det > 0)) return false;
  out = {(m[4] * m[8] - m[5] * m[7]) / det, (m[2] * m[7] - m[1] * m[8]) / det, (m[1] * m[5] - m[2] * m[4]) / det,
         (m[5] * m[6] - m[3] * m[8]) / det, (m[0] * m[8] - m[2] * m[6]) / det, (m[2] * m[3] - m[0] * m[5]) / det,
         (m[3] * m[7] - m[4] * m[6]) / det, (m[1] * m[6] - m[0] * m[7]) / det, (m[0] * m[4] - m[1] * m[3]) / det};
  return true;
}

V times(const std::array<double, 9>& m, const V& v) {
  return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}
}  // namespace

double PropertyTable::at(double t) const {
  if (value.size() == 1 || t <= temperatureK.front()) return value.front();
  if (t >= temperatureK.back()) return value.back();
  const auto hi = std::upper_bound(temperatureK.begin(), temperatureK.end(), t) - temperatureK.begin();
  const double f = (t - temperatureK[hi - 1]) / (temperatureK[hi] - temperatureK[hi - 1]);
  return value[hi - 1] + f * (value[hi] - value[hi - 1]);
}

void principal(const Sym3& s, Vec3& values, Vec3& first) {
  // Cyclic Jacobi rotations: robust for repeated eigenvalues, which biaxial stress produces.
  double a[3][3] = {{s[0], s[3], s[5]}, {s[3], s[1], s[4]}, {s[5], s[4], s[2]}};
  double q[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  const double size = std::abs(s[0]) + std::abs(s[1]) + std::abs(s[2]) + std::abs(s[3]) + std::abs(s[4]) + std::abs(s[5]);
  for (int sweep = 0; sweep < 12; ++sweep) {
    if (std::abs(a[0][1]) + std::abs(a[0][2]) + std::abs(a[1][2]) <= 1e-14 * size) break;
    for (int p = 0; p < 2; ++p)
      for (int r = p + 1; r < 3; ++r) {
        if (std::abs(a[p][r]) <= 1e-300) continue;
        const double theta = (a[r][r] - a[p][p]) / (2.0 * a[p][r]);
        const double t = (theta >= 0 ? 1.0 : -1.0) / (std::abs(theta) + std::sqrt(theta * theta + 1.0));
        const double c = 1.0 / std::sqrt(t * t + 1.0), sn = t * c;
        for (int k = 0; k < 3; ++k) {
          const double x = a[k][p], y = a[k][r];
          a[k][p] = c * x - sn * y;
          a[k][r] = sn * x + c * y;
        }
        for (int k = 0; k < 3; ++k) {
          const double x = a[p][k], y = a[r][k];
          a[p][k] = c * x - sn * y;
          a[r][k] = sn * x + c * y;
        }
        for (int k = 0; k < 3; ++k) {
          const double x = q[k][p], y = q[k][r];
          q[k][p] = c * x - sn * y;
          q[k][r] = sn * x + c * y;
        }
      }
  }
  int order[3] = {0, 1, 2};
  std::stable_sort(order, order + 3, [&](int i, int j) { return a[i][i] > a[j][j]; });
  values = {a[order[0]][order[0]], a[order[1]][order[1]], a[order[2]][order[2]]};
  first = {q[0][order[0]], q[1][order[0]], q[2][order[0]]};
}

BrittleSolid::BrittleSolid(BrittleSolidSpec spec) : spec_(std::move(spec)) {
  const std::size_t n = spec_.vertices.size();
  if (n < 4 || spec_.tetrahedra.empty()) refuse("needs vertices and tetrahedra");
  if (n > 400000 || spec_.tetrahedra.size() > 2000000) refuse("mesh is too large");
  if (!(spec_.youngModulusPa > 0) || !(spec_.poissonRatio > -1.0 && spec_.poissonRatio < 0.49) ||
      !(spec_.densityKgM3 > 0) || !std::isfinite(spec_.expansionPerK) || !(spec_.toughnessPaSqrtM > 0))
    refuse("Young's modulus, density and toughness must be positive and Poisson's ratio in (-1, 0.49)");
  if (!(spec_.branchingRatio >= 1)) refuse("the branching ratio must be at least 1");
  if (!(spec_.crackSpeedFraction > 0 && spec_.crackSpeedFraction <= 1)) refuse("crack speed fraction must be in (0, 1]");
  requireTable(spec_.conductivityWMK, "conductivity", true);
  requireTable(spec_.heatCapacityJKgK, "heat capacity", true);
  requireTable(spec_.log10ViscosityPaS, "viscosity", false);
  if (spec_.conductivityWMK.empty() || spec_.heatCapacityJKgK.empty()) refuse("needs a conductivity and a heat capacity");
  if (spec_.temperatureK.size() != n) refuse("needs one start temperature per vertex");
  if (spec_.flawDepthM.empty()) spec_.flawDepthM.assign(n, 0.0);
  if (spec_.flawDepthM.size() != n) refuse("needs one flaw depth per vertex");
  for (std::size_t i = 0; i < n; ++i) {
    for (double x : spec_.vertices[i])
      if (!std::isfinite(x)) refuse("a vertex is not finite");
    if (!(spec_.temperatureK[i] > 0) || !std::isfinite(spec_.temperatureK[i])) refuse("temperatures must be positive (kelvin)");
    if (!(spec_.flawDepthM[i] >= 0) || !std::isfinite(spec_.flawDepthM[i])) refuse("flaw depths must not be negative");
  }

  const double e = spec_.youngModulusPa, nu = spec_.poissonRatio;
  lambda_ = e * nu / ((1.0 + nu) * (1.0 - 2.0 * nu));
  mu_ = e / (2.0 * (1.0 + nu));
  rayleigh_ = std::sqrt(mu_ / spec_.densityKgM3) * (0.862 + 1.14 * nu) / (1.0 + nu);

  tets_ = spec_.tetrahedra;
  elements_.resize(tets_.size());
  incident_.assign(n, {});
  vertexVolume_.assign(n, 0.0);
  std::map<std::array<int, 3>, std::array<int, 3>> open;
  std::map<std::array<int, 3>, std::array<int, 2>> behind;  // the element and which of its faces
  for (std::size_t t = 0; t < tets_.size(); ++t) {
    for (int v : tets_[t])
      if (v < 0 || static_cast<std::size_t>(v) >= n) refuse("a tetrahedron names an unknown vertex");
    auto& el = elements_[t];
    el.volume = shapeGradients(spec_.vertices[tets_[t][0]], spec_.vertices[tets_[t][1]], spec_.vertices[tets_[t][2]],
                               spec_.vertices[tets_[t][3]], el.gradient);
    if (!(el.volume > 0) || !std::isfinite(el.volume)) refuse("tetrahedron " + std::to_string(t) + " has no positive volume");
    volume_ += el.volume;
    for (int v : tets_[t]) {
      incident_[v].push_back(static_cast<int>(t));
      vertexVolume_[v] += 0.25 * el.volume;
    }
    for (int f = 0; f < 4; ++f) {
      const std::array<int, 3> face{tets_[t][kFace[f][0]], tets_[t][kFace[f][1]], tets_[t][kFace[f][2]]};
      const auto key = sorted(face);
      const auto found = open.find(key);
      if (found == open.end()) open.emplace(key, face);
      else open.erase(found);
      behind[key] = {static_cast<int>(t), f};
    }
  }
  for (std::size_t i = 0; i < n; ++i)
    if (incident_[i].empty()) refuse("vertex " + std::to_string(i) + " belongs to no tetrahedron");
  std::vector<std::uint8_t> onBoundary(n, 0);
  for (const auto& [key, face] : open) {
    declaredBoundary_.push_back(key);
    for (int v : face) onBoundary[v] = 1;
  }

  std::set<std::string> names;
  for (const auto& s : spec_.surfaces) {
    if (s.name.empty() || !names.insert(s.name).second) refuse("surfaces need distinct names");
    std::vector<double> area(n, 0.0);
    std::vector<std::array<int, 2>> faces;
    for (const auto& f : s.faces) {
      if (!open.count(sorted(f))) refuse("surface '" + s.name + "' names a face that is not on the boundary");
      faces.push_back(behind.at(sorted(f)));
      const V& a = spec_.vertices[f[0]];
      const double third = norm(cross(sub(spec_.vertices[f[1]], a), sub(spec_.vertices[f[2]], a))) / 6.0;
      for (int v : f) area[v] += third;
    }
    surfaceArea_.push_back(std::move(area));
    surfaceFaces_.push_back(std::move(faces));
  }
  pressure_.resize(spec_.surfaces.size());

  std::vector<int> shell;
  normal_.assign(n, Vec3{0, 0, 0});
  for (const auto& [key, face] : open) {
    const V& a = spec_.vertices[face[0]];
    const V area = cross(sub(spec_.vertices[face[1]], a), sub(spec_.vertices[face[2]], a));
    for (int v : face) axpy(normal_[v], 1.0, area);
  }
  for (std::size_t i = 0; i < n; ++i)
    if (onBoundary[i]) {
      normal_[i] = unit(normal_[i]);
      shell.push_back(static_cast<int>(i));
    }
  for (std::size_t i = 0; i < n; ++i) {
    if (onBoundary[i]) continue;
    double best = std::numeric_limits<double>::infinity();
    for (int b : shell) {
      const V d = sub(spec_.vertices[i], spec_.vertices[b]);
      if (dot(d, d) < best) {
        best = dot(d, d);
        normal_[i] = normal_[b];
      }
    }
  }

  temperature_ = spec_.temperatureK;
  displacement_.assign(n, Vec3{0, 0, 0});
  relaxed_.assign(n, Sym3{0, 0, 0, 0, 0, 0});

  // Assemble the constant static stiffness.
  std::vector<std::vector<int>> neighbours(n);
  for (std::size_t i = 0; i < n; ++i) {
    auto& row = neighbours[i];
    for (int t : incident_[i])
      for (int v : tets_[t]) row.push_back(v);
    std::sort(row.begin(), row.end());
    row.erase(std::unique(row.begin(), row.end()), row.end());
  }
  rowStart_.assign(n + 1, 0);
  for (std::size_t i = 0; i < n; ++i) rowStart_[i + 1] = rowStart_[i] + static_cast<int>(neighbours[i].size());
  column_.reserve(rowStart_[n]);
  for (const auto& row : neighbours) column_.insert(column_.end(), row.begin(), row.end());
  block_.assign(column_.size(), std::array<double, 9>{});
  for (std::size_t t = 0; t < tets_.size(); ++t) {
    const auto& el = elements_[t];
    for (int p = 0; p < 4; ++p)
      for (int q = 0; q < 4; ++q) {
        const int i = tets_[t][p], j = tets_[t][q];
        const auto at = std::lower_bound(column_.begin() + rowStart_[i], column_.begin() + rowStart_[i + 1], j) - column_.begin();
        const V &gi = el.gradient[p], &gj = el.gradient[q];
        const double shear = mu_ * dot(gi, gj);
        for (int r = 0; r < 3; ++r)
          for (int c = 0; c < 3; ++c)
            block_[at][3 * r + c] += el.volume * (lambda_ * gi[r] * gj[c] + mu_ * gi[c] * gj[r] + (r == c ? shear : 0.0));
      }
  }
  inverseDiagonal_.resize(n);
  for (std::size_t i = 0; i < n; ++i) {
    const auto at = std::lower_bound(column_.begin() + rowStart_[i], column_.begin() + rowStart_[i + 1], static_cast<int>(i)) - column_.begin();
    if (!invert(block_[at], inverseDiagonal_[i])) refuse("the stiffness is singular at vertex " + std::to_string(i));
  }
}

void BrittleSolid::setFlaws(std::vector<double> depthM) {
  if (fracturing_) refuse("setFlaws() after fracture began");
  if (depthM.size() != spec_.vertices.size()) refuse("needs one flaw depth per vertex");
  for (double a : depthM)
    if (!(a >= 0) || !std::isfinite(a)) refuse("flaw depths must not be negative");
  spec_.flawDepthM = std::move(depthM);
}

void BrittleSolid::setPressure(const std::vector<SurfacePressure>& loads) {
  const std::size_t n = spec_.vertices.size();
  std::vector<std::vector<double>> next(spec_.surfaces.size());
  for (const auto& l : loads) {
    std::size_t s = 0;
    while (s < spec_.surfaces.size() && spec_.surfaces[s].name != l.surface) ++s;
    if (s == spec_.surfaces.size()) refuse("unknown surface '" + l.surface + "'");
    if (!next[s].empty()) refuse("surface '" + l.surface + "' has two pressures");
    if (l.pressurePa.size() != 1 && l.pressurePa.size() != n) refuse("pressure needs one value or one per vertex");
    for (double p : l.pressurePa)
      if (!std::isfinite(p)) refuse("pressure must be finite");
    next[s] = l.pressurePa;
  }
  pressure_ = std::move(next);
  loaded_.clear();
  for (std::size_t s = 0; s < pressure_.size(); ++s)
    if (!pressure_[s].empty())
      for (const auto& [tet, face] : surfaceFaces_[s]) loaded_.push_back({tet, face, s, {0, 0, 0}});
  if (loaded_.empty()) return;
  push_.assign(vertexCount(), Vec3{0, 0, 0});
  addPressure(push_);  // a cut made before the next step needs the areas
}

std::array<int, 3> BrittleSolid::corners(const LoadedFace& l) const {
  const auto& t = tets_[l.tet];
  return {t[kFace[l.face][0]], t[kFace[l.face][1]], t[kFace[l.face][2]]};
}

std::array<Vec3, 3> BrittleSolid::push(const LoadedFace& l) const {
  const auto& pressure = pressure_[l.surface];
  const auto at = corners(l);
  double p[3];
  for (int k = 0; k < 3; ++k) p[k] = pressure.size() == 1 ? pressure[0] : pressure[fracturing_ ? origin_[at[k]] : at[k]];
  std::array<Vec3, 3> out;
  for (int k = 0; k < 3; ++k) out[k] = scale(l.area, -(p[0] + p[1] + p[2] + p[k]) / 12.0);
  return out;
}

void BrittleSolid::addPressure(std::vector<Vec3>& force) {
  const auto& where = fracturing_ ? position_ : spec_.vertices;
  for (auto& l : loaded_) {
    const auto at = corners(l);
    l.area = scale(cross(sub(where[at[1]], where[at[0]]), sub(where[at[2]], where[at[0]])), 0.5);
    const auto f = push(l);
    for (int k = 0; k < 3; ++k) axpy(force[at[k]], 1.0, f[k]);
  }
}

// Takes from each vertex the force that accelerates its mass as the body's rigid motion under `force`
// does: what is left stretches the body and moves it nowhere.
void BrittleSolid::balanceByInertia(std::vector<Vec3>& force) const {
  V total{0, 0, 0}, moment{0, 0, 0}, centre{0, 0, 0};
  for (std::size_t i = 0; i < force.size(); ++i) {
    axpy(total, 1.0, force[i]);
    axpy(centre, vertexVolume_[i] / volume_, spec_.vertices[i]);
  }
  std::array<double, 9> inertia{}, inverse{};  // over the density, which cancels
  for (std::size_t i = 0; i < force.size(); ++i) {
    const V r = sub(spec_.vertices[i], centre);
    axpy(moment, 1.0, cross(r, force[i]));
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b < 3; ++b) inertia[3 * a + b] += vertexVolume_[i] * ((a == b ? dot(r, r) : 0.0) - r[a] * r[b]);
  }
  if (!invert(inertia, inverse)) refuse("the body has no moment of inertia");
  const V spin = times(inverse, moment);
  for (std::size_t i = 0; i < force.size(); ++i) {
    const V acceleration = add(scale(total, 1.0 / volume_), cross(spin, sub(spec_.vertices[i], centre)));
    axpy(force[i], -vertexVolume_[i], acceleration);
  }
}

double BrittleSolid::strengthPa(double flawDepthM) const {
  if (!(flawDepthM > 0)) return std::numeric_limits<double>::infinity();
  return spec_.toughnessPaSqrtM / (1.12 * std::sqrt(kPi * flawDepthM));
}

Sym3 BrittleSolid::stressFromStrain(const Sym3& s) const {
  const double p = lambda_ * trace(s);
  return {p + 2 * mu_ * s[0], p + 2 * mu_ * s[1], p + 2 * mu_ * s[2], 2 * mu_ * s[3], 2 * mu_ * s[4], 2 * mu_ * s[5]};
}

BrittleSolid::HeatReport BrittleSolid::heat(double dt, const std::vector<SurfaceExchange>& exchanges) {
  if (fracturing_) refuse("heat() after fracture began");
  if (!(dt > 0) || !std::isfinite(dt)) refuse("heat() needs a positive time step");
  const std::size_t n = temperature_.size();
  std::vector<double> capacity(n), diagonal(n), rhs(n);
  for (std::size_t i = 0; i < n; ++i) {
    capacity[i] = spec_.densityKgM3 * vertexVolume_[i] * spec_.heatCapacityJKgK.at(temperature_[i]) / dt;
    diagonal[i] = capacity[i];
    rhs[i] = capacity[i] * temperature_[i];
  }
  struct Bound {
    std::size_t surface;
    std::vector<double> conductance, ambient;
  };
  std::vector<Bound> bounds;
  for (const auto& x : exchanges) {
    std::size_t s = 0;
    while (s < spec_.surfaces.size() && spec_.surfaces[s].name != x.surface) ++s;
    if (s == spec_.surfaces.size()) refuse("unknown surface '" + x.surface + "'");
    auto value = [&](const std::vector<double>& v, std::size_t i, const char* what) {
      if (v.size() != 1 && v.size() != n) refuse(std::string(what) + " needs one value or one per vertex");
      const double r = v.size() == 1 ? v[0] : v[i];
      if (!std::isfinite(r) || r < 0) refuse(std::string(what) + " must be finite and not negative");
      return r;
    };
    Bound b{s, std::vector<double>(n, 0.0), std::vector<double>(n, 0.0)};
    for (std::size_t i = 0; i < n; ++i) {
      if (surfaceArea_[s][i] <= 0) continue;
      b.conductance[i] = value(x.filmWM2K, i, "film coefficient") * surfaceArea_[s][i];
      b.ambient[i] = value(x.ambientK, i, "ambient temperature");
      diagonal[i] += b.conductance[i];
      rhs[i] += b.conductance[i] * b.ambient[i];
    }
    bounds.push_back(std::move(b));
  }
  std::vector<double> conductivity(tets_.size());
  for (std::size_t t = 0; t < tets_.size(); ++t) {
    double mean = 0;
    for (int v : tets_[t]) mean += 0.25 * temperature_[v];
    conductivity[t] = spec_.conductivityWMK.at(mean) * elements_[t].volume;
  }
  std::vector<double> precondition = diagonal;
  for (std::size_t t = 0; t < tets_.size(); ++t)
    for (int p = 0; p < 4; ++p) precondition[tets_[t][p]] += conductivity[t] * dot(elements_[t].gradient[p], elements_[t].gradient[p]);
  auto multiply = [&](const std::vector<double>& x, std::vector<double>& y) {
    for (std::size_t i = 0; i < n; ++i) y[i] = diagonal[i] * x[i];
    for (std::size_t t = 0; t < tets_.size(); ++t) {
      V g{0, 0, 0};
      for (int p = 0; p < 4; ++p) axpy(g, x[tets_[t][p]], elements_[t].gradient[p]);
      for (int p = 0; p < 4; ++p) y[tets_[t][p]] += conductivity[t] * dot(g, elements_[t].gradient[p]);
    }
  };
  std::vector<double> x = temperature_, r(n), z(n), p(n), ap(n);
  multiply(x, ap);
  double scaleOf = 0, rz = 0;
  for (std::size_t i = 0; i < n; ++i) {
    r[i] = rhs[i] - ap[i];
    scaleOf += rhs[i] * rhs[i];
    z[i] = r[i] / precondition[i];
    p[i] = z[i];
    rz += r[i] * z[i];
  }
  HeatReport report;
  for (; report.iterations < 2000; ++report.iterations) {
    double rr = 0;
    for (double v : r) rr += v * v;
    if (rr <= 1e-24 * scaleOf || rz == 0) break;
    multiply(p, ap);
    double pap = 0;
    for (std::size_t i = 0; i < n; ++i) pap += p[i] * ap[i];
    const double a = rz / pap;
    double next = 0;
    for (std::size_t i = 0; i < n; ++i) {
      x[i] += a * p[i];
      r[i] -= a * ap[i];
      z[i] = r[i] / precondition[i];
      next += r[i] * z[i];
    }
    for (std::size_t i = 0; i < n; ++i) p[i] = z[i] + next / rz * p[i];
    rz = next;
  }
  for (const auto& b : bounds) {
    double q = 0;
    for (std::size_t i = 0; i < n; ++i) q += b.conductance[i] * (b.ambient[i] - x[i]);
    report.heatInJ.push_back(q * dt);
  }
  for (std::size_t i = 0; i < n; ++i) report.storedJ += capacity[i] * dt * (x[i] - temperature_[i]);
  temperature_ = std::move(x);
  return report;
}

Sym3 BrittleSolid::staticStrain(std::size_t e) const {
  double g[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
  for (int p = 0; p < 4; ++p) {
    const V& u = displacement_[spec_.tetrahedra[e][p]];
    const V& d = elements_[e].gradient[p];
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c) g[r][c] += u[r] * d[c];
  }
  return {g[0][0], g[1][1], g[2][2], 0.5 * (g[0][1] + g[1][0]), 0.5 * (g[1][2] + g[2][1]), 0.5 * (g[2][0] + g[0][2])};
}

void BrittleSolid::eigenStrain(std::vector<Sym3>& out) const {
  out = relaxed_;
  for (std::size_t i = 0; i < out.size(); ++i) {
    const double thermal = spec_.expansionPerK * (temperature_[i] - spec_.temperatureK[i]);
    for (int k = 0; k < 3; ++k) out[i][k] += thermal;
  }
}

// Stress at the vertices: the average over the vertex's elements, corrected for the difference
// between the vertex's own stress-free strain and the elements' average of it. Across a wall the
// tangential strain is continuous while the normal one follows the stress-free strain, so the
// correction is a plane stress in the plane of the nearest boundary. It resolves a gradient over a
// few element layers at the surface itself, and leaves a free surface free of normal stress.
void BrittleSolid::nodalStaticStress(std::vector<Sym3>& out) const {
  const std::size_t n = temperature_.size();
  std::vector<Sym3> eigen, mean(n, Sym3{0, 0, 0, 0, 0, 0});
  eigenStrain(eigen);
  out.assign(n, Sym3{0, 0, 0, 0, 0, 0});
  for (std::size_t e = 0; e < spec_.tetrahedra.size(); ++e) {
    Sym3 s = staticStrain(e), own{0, 0, 0, 0, 0, 0};
    for (int v : spec_.tetrahedra[e])
      for (int k = 0; k < 6; ++k) own[k] += 0.25 * eigen[v][k];
    for (int k = 0; k < 6; ++k) s[k] -= own[k];
    s = stressFromStrain(s);
    for (int v : spec_.tetrahedra[e])
      for (int k = 0; k < 6; ++k) {
        out[v][k] += 0.25 * elements_[e].volume * s[k];
        mean[v][k] += 0.25 * elements_[e].volume * own[k];
      }
  }
  const double planeLambda = 2.0 * mu_ * lambda_ / (lambda_ + 2.0 * mu_);
  for (std::size_t i = 0; i < n; ++i) {
    Sym3 d;
    for (int k = 0; k < 6; ++k) {
      out[i][k] /= vertexVolume_[i];
      d[k] = eigen[i][k] - mean[i][k] / vertexVolume_[i];
    }
    // Tangential part P d P with P = I - n n.
    const V& m = normal_[i];
    const V dn = traction(d, m);
    const double nn = dot(dn, m);
    const int row[6] = {0, 1, 2, 0, 1, 2}, col[6] = {0, 1, 2, 1, 2, 0};
    Sym3 t;
    for (int k = 0; k < 6; ++k) t[k] = d[k] - m[row[k]] * dn[col[k]] - dn[row[k]] * m[col[k]] + nn * m[row[k]] * m[col[k]];
    const double tr = trace(t);
    for (int k = 0; k < 6; ++k)
      out[i][k] -= 2.0 * mu_ * t[k] + planeLambda * tr * ((k < 3 ? 1.0 : 0.0) - m[row[k]] * m[col[k]]);
  }
}

double BrittleSolid::relax(double dt) {
  if (fracturing_) refuse("relax() after fracture began");
  if (!(dt > 0) || !std::isfinite(dt)) refuse("relax() needs a positive time step");
  if (spec_.log10ViscosityPaS.empty()) return 0.0;
  std::vector<Sym3> stress;
  nodalStaticStress(stress);
  double most = 0;
  for (std::size_t i = 0; i < stress.size(); ++i) {
    const double rate = mu_ / std::pow(10.0, spec_.log10ViscosityPaS.at(temperature_[i]));
    // Stress is recovered at the vertices, so removing all of it at once overshoots when the body next
    // balances and nearly liquid glass would ring from step to step. Four fifths per step still empties
    // it within a few steps, and the residual stress of a quench converges to the same value.
    const double fraction = std::min(0.8, -std::expm1(-rate * dt));
    if (fraction <= 0) continue;
    most = std::max(most, fraction);
    const double mean = trace(stress[i]) / 3.0;
    for (int k = 0; k < 6; ++k) relaxed_[i][k] += fraction * (stress[i][k] - (k < 3 ? mean : 0.0)) / (2.0 * mu_);
  }
  return most;
}

BrittleSolid::SolveReport BrittleSolid::equilibrate(double tolerance, int maxIterations) {
  if (fracturing_) refuse("equilibrate() after fracture began");
  const std::size_t n = temperature_.size();
  std::vector<Vec3> rhs(n, Vec3{0, 0, 0});
  std::vector<Sym3> own;
  eigenStrain(own);
  for (std::size_t e = 0; e < tets_.size(); ++e) {
    Sym3 eigen{0, 0, 0, 0, 0, 0};
    for (int v : tets_[e])
      for (int k = 0; k < 6; ++k) eigen[k] += 0.25 * own[v][k];
    const Sym3 s = stressFromStrain(eigen);
    for (int p = 0; p < 4; ++p) axpy(rhs[tets_[e][p]], elements_[e].volume, traction(s, elements_[e].gradient[p]));
  }
  if (!loaded_.empty()) {
    std::vector<Vec3> force(n, Vec3{0, 0, 0});
    addPressure(force);
    balanceByInertia(force);
    for (std::size_t i = 0; i < n; ++i) axpy(rhs[i], 1.0, force[i]);
  }
  auto multiply = [&](const std::vector<Vec3>& x, std::vector<Vec3>& y) {
    for (std::size_t i = 0; i < n; ++i) {
      double a = 0, b = 0, c = 0;
      for (int k = rowStart_[i]; k < rowStart_[i + 1]; ++k) {
        const auto& m = block_[k];
        const V& v = x[column_[k]];
        a += m[0] * v[0] + m[1] * v[1] + m[2] * v[2];
        b += m[3] * v[0] + m[4] * v[1] + m[5] * v[2];
        c += m[6] * v[0] + m[7] * v[1] + m[8] * v[2];
      }
      y[i] = {a, b, c};
    }
  };
  auto precondition = [&](const std::vector<Vec3>& x, std::vector<Vec3>& y) {
    for (std::size_t i = 0; i < n; ++i) y[i] = times(inverseDiagonal_[i], x[i]);
  };
  std::vector<Vec3> r(n), z(n), p(n), ap(n);
  multiply(displacement_, ap);
  double load = 0;
  for (std::size_t i = 0; i < n; ++i) {
    r[i] = sub(rhs[i], ap[i]);
    load += dot(rhs[i], rhs[i]);
  }
  SolveReport report;
  if (load == 0) {
    displacement_.assign(n, Vec3{0, 0, 0});
    report.converged = true;
    return report;
  }
  precondition(r, z);
  p = z;
  double rz = 0;
  for (std::size_t i = 0; i < n; ++i) rz += dot(r[i], z[i]);
  for (;; ++report.iterations) {
    double rr = 0;
    for (const auto& v : r) rr += dot(v, v);
    report.residual = std::sqrt(rr / load);
    if (report.residual <= tolerance) {
      report.converged = true;
      break;
    }
    if (report.iterations >= maxIterations || !(rz > 0)) break;
    multiply(p, ap);
    double pap = 0;
    for (std::size_t i = 0; i < n; ++i) pap += dot(p[i], ap[i]);
    if (!(pap > 0)) break;
    const double a = rz / pap;
    for (std::size_t i = 0; i < n; ++i) {
      axpy(displacement_[i], a, p[i]);
      axpy(r[i], -a, ap[i]);
    }
    precondition(r, z);
    double next = 0;
    for (std::size_t i = 0; i < n; ++i) next += dot(r[i], z[i]);
    for (std::size_t i = 0; i < n; ++i) p[i] = add(z[i], scale(p[i], next / rz));
    rz = next;
  }
  return report;
}

BrittleSolid::Failure BrittleSolid::failure() const {
  std::vector<Sym3> stress;
  if (fracturing_) dynamicNodalStress(stress);
  else nodalStaticStress(stress);
  Failure worst;
  for (std::size_t i = 0; i < stress.size(); ++i) {
    const double flaw = spec_.flawDepthM[fracturing_ ? origin_[i] : static_cast<int>(i)];
    if (!(flaw > 0)) continue;
    Vec3 values, direction;
    principal(stress[i], values, direction);
    const double strength = strengthPa(flaw), index = values[0] / strength;
    if (worst.vertex < 0 || index > worst.index) worst = {index, static_cast<int>(i), values[0], strength};
  }
  return worst;
}

std::vector<double> BrittleSolid::principalStress(bool smallest) const {
  std::vector<Sym3> stress;
  if (fracturing_) dynamicNodalStress(stress);
  else nodalStaticStress(stress);
  std::vector<double> out(stress.size());
  Vec3 values, direction;
  for (std::size_t i = 0; i < stress.size(); ++i) {
    principal(stress[i], values, direction);
    out[i] = values[smallest ? 2 : 0];
  }
  return out;
}

double BrittleSolid::stressIn(int vertex, const Vec3& direction) const {
  std::vector<Sym3> stress;
  if (fracturing_) dynamicNodalStress(stress);
  else nodalStaticStress(stress);
  if (vertex < 0 || static_cast<std::size_t>(vertex) >= stress.size()) refuse("unknown vertex");
  return normalComponent(stress[vertex], unit(direction));
}

std::vector<Vec3> BrittleSolid::positions() const {
  if (fracturing_) return position_;
  std::vector<Vec3> out(displacement_.size());
  for (std::size_t i = 0; i < out.size(); ++i) out[i] = add(spec_.vertices[i], displacement_[i]);
  return out;
}

std::vector<double> BrittleSolid::temperatures() const {
  if (!fracturing_) return temperature_;
  std::vector<double> out(origin_.size());
  for (std::size_t i = 0; i < out.size(); ++i) out[i] = temperature_[origin_[i]];
  return out;
}

// ---- fracture -------------------------------------------------------------------------------------

void BrittleSolid::beginFracture() {
  if (fracturing_) return;
  std::vector<Sym3> nodal, own;
  nodalStaticStress(nodal);
  eigenStrain(own);
  const std::size_t n = temperature_.size();
  std::vector<Sym3> staticStress(tets_.size());
  for (std::size_t e = 0; e < tets_.size(); ++e) {
    Sym3 s = staticStrain(e);
    for (int v : tets_[e])
      for (int k = 0; k < 6; ++k) s[k] -= 0.25 * own[v][k];
    staticStress[e] = stressFromStrain(s);
  }
  rest_ = positions();
  position_ = rest_;
  velocity_.assign(n, Vec3{0, 0, 0});
  force_.assign(n, Vec3{0, 0, 0});
  mass_.assign(n, 0.0);
  patchRadius_.assign(n, 0.0);
  live_.resize(tets_.size());
  initialStress_ = std::move(staticStress);
  stress_ = initialStress_;
  strain_.assign(tets_.size(), Sym3{0, 0, 0, 0, 0, 0});
  double smallest = std::numeric_limits<double>::infinity();
  for (std::size_t e = 0; e < tets_.size(); ++e) {
    const auto& t = tets_[e];
    live_[e].volume = shapeGradients(rest_[t[0]], rest_[t[1]], rest_[t[2]], rest_[t[3]], live_[e].gradient);
    for (int p = 0; p < 4; ++p) {
      mass_[t[p]] += 0.25 * spec_.densityKgM3 * elements_[e].volume;
      patchRadius_[t[p]] += live_[e].volume;
      smallest = std::min(smallest, 1.0 / norm(live_[e].gradient[p]));  // altitude over face p
    }
  }
  for (double& r : patchRadius_) r = std::cbrt(3.0 * r / (4.0 * kPi));
  const double pressureSpeed = std::sqrt((lambda_ + 2 * mu_) / spec_.densityKgM3);
  step_ = 0.25 * smallest / pressureSpeed;
  viscous_ = 0.1 * smallest / pressureSpeed;  // stiffness-proportional damping time: only mesh-scale ringing
  origin_.resize(n);
  std::iota(origin_.begin(), origin_.end(), 0);
  fronts_.assign(n, {});
  cutOnce_.assign(n, 0);
  cornerForce_.assign(tets_.size(), {});
  bonds_.clear();
  fracturing_ = true;
  nodalOffset_.assign(n, Sym3{0, 0, 0, 0, 0, 0});
  std::vector<Sym3> averaged;
  dynamicNodalStress(averaged);
  for (std::size_t i = 0; i < n; ++i)
    for (int k = 0; k < 6; ++k) nodalOffset_[i][k] = nodal[i][k] - averaged[i][k];
  timeS_ = lastCutS_ = 0;
  steps_ = 0;
  cuts_ = nucleations_ = 0;
  initialElastic_ = -1;
  pressureJ_ = 0;
  swept_.assign(spec_.surfaces.size(), 0.0);
}

void BrittleSolid::dynamicNodalStress(std::vector<Sym3>& out) const {
  const std::size_t n = position_.size();
  out.assign(n, Sym3{0, 0, 0, 0, 0, 0});
  std::vector<double> weight(n, 0.0);
  for (std::size_t e = 0; e < tets_.size(); ++e)
    for (int v : tets_[e]) {
      weight[v] += live_[e].volume;
      for (int k = 0; k < 6; ++k) out[v][k] += live_[e].volume * stress_[e][k];
    }
  for (std::size_t i = 0; i < n; ++i)
    for (int k = 0; k < 6; ++k) out[i][k] = out[i][k] / weight[i] + nodalOffset_[i][k];
}

void BrittleSolid::computeForces() {
  std::fill(force_.begin(), force_.end(), Vec3{0, 0, 0});
  drag_.assign(position_.size(), Vec3{0, 0, 0});  // the damping part of force_, for the energy balance
  for (std::size_t e = 0; e < tets_.size(); ++e) {
    const auto& t = tets_[e];
    const auto& g = live_[e].gradient;
    // Deformation gradient of the linear tetrahedron from its edge vectors (no rigid translation).
    double f[3][3];
    const V &x0 = position_[t[0]];
    const V e1 = sub(position_[t[1]], x0), e2 = sub(position_[t[2]], x0), e3 = sub(position_[t[3]], x0);
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c) f[r][c] = e1[r] * g[1][c] + e2[r] * g[2][c] + e3[r] * g[3][c];
    // Green strain: zero under any rotation, so tumbling fragments carry no false stress.
    const Sym3 strain{0.5 * (f[0][0] * f[0][0] + f[1][0] * f[1][0] + f[2][0] * f[2][0] - 1.0),
                      0.5 * (f[0][1] * f[0][1] + f[1][1] * f[1][1] + f[2][1] * f[2][1] - 1.0),
                      0.5 * (f[0][2] * f[0][2] + f[1][2] * f[1][2] + f[2][2] * f[2][2] - 1.0),
                      0.5 * (f[0][0] * f[0][1] + f[1][0] * f[1][1] + f[2][0] * f[2][1]),
                      0.5 * (f[0][1] * f[0][2] + f[1][1] * f[1][2] + f[2][1] * f[2][2]),
                      0.5 * (f[0][2] * f[0][0] + f[1][2] * f[1][0] + f[2][2] * f[2][0])};
    Sym3 stress = stressFromStrain(strain);
    Sym3 rate;
    for (int k = 0; k < 6; ++k) rate[k] = (strain[k] - strain_[e][k]) / step_;
    const Sym3 damping = stressFromStrain(rate);
    strain_[e] = strain;
    Sym3 total;
    for (int k = 0; k < 6; ++k) {
      stress[k] += initialStress_[e][k];
      total[k] = stress[k] + viscous_ * damping[k];
    }
    stress_[e] = stress;
    V sum{0, 0, 0}, dragSum{0, 0, 0};
    for (int p = 1; p < 4; ++p) {
      const V s = traction(total, g[p]), d = traction(damping, g[p]);
      V force, drag;
      for (int r = 0; r < 3; ++r) drag[r] = -viscous_ * live_[e].volume * (f[r][0] * d[0] + f[r][1] * d[1] + f[r][2] * d[2]);
      axpy(drag_[t[p]], 1.0, drag);
      axpy(dragSum, 1.0, drag);
      for (int r = 0; r < 3; ++r) force[r] = -live_[e].volume * (f[r][0] * s[0] + f[r][1] * s[1] + f[r][2] * s[2]);
      axpy(force_[t[p]], 1.0, force);
      axpy(sum, 1.0, force);
      cornerForce_[e][p] = force;
    }
    axpy(force_[t[0]], -1.0, sum);
    axpy(drag_[t[0]], -1.0, dragSum);
    cornerForce_[e][0] = scale(sum, -1.0);
  }
}

// Give the elements in `leaving` their own copy of vertex v, bonded to v over the faces they shared.
int BrittleSolid::split(int v, const std::vector<int>& leaving, int driver) {
  const int copy = static_cast<int>(position_.size());
  position_.push_back(position_[v]);
  rest_.push_back(rest_[v]);
  velocity_.push_back(velocity_[v]);
  force_.push_back(Vec3{0, 0, 0});
  patchRadius_.push_back(patchRadius_[v]);
  nodalOffset_.push_back(nodalOffset_[v]);
  origin_.push_back(origin_[v]);
  fronts_.push_back({});
  cutOnce_.push_back(1);
  cutOnce_[v] = 1;

  const std::set<int> gone(leaving.begin(), leaving.end());
  std::vector<int> staying;
  V total{0, 0, 0}, pulled{0, 0, 0};
  double mass = 0, massGone = 0;
  std::map<std::pair<int, int>, V> stayingFace;  // by the declared ids of the other two vertices
  auto faces = [&](int t, auto&& visit) {
    int at = 0;
    while (tets_[t][at] != v) ++at;
    for (int f = 0; f < 4; ++f) {
      if (f == at) continue;
      std::array<int, 3> face{tets_[t][kFace[f][0]], tets_[t][kFace[f][1]], tets_[t][kFace[f][2]]};
      const V area = scale(cross(sub(rest_[face[1]], rest_[face[0]]), sub(rest_[face[2]], rest_[face[0]])), 0.5);
      int other[2], k = 0;
      for (int w : face)
        if (w != v) other[k++] = origin_[w];
      const auto key = std::minmax(other[0], other[1]);
      visit(std::pair<int, int>(key.first, key.second), area);
    }
  };
  for (int t : incident_[v]) {
    int at = 0;
    while (tets_[t][at] != v) ++at;
    const double m = 0.25 * spec_.densityKgM3 * elements_[t].volume;
    mass += m;
    axpy(total, 1.0, cornerForce_[t][at]);
    if (gone.count(t)) {
      massGone += m;
      axpy(pulled, 1.0, cornerForce_[t][at]);
    } else {
      staying.push_back(t);
      faces(t, [&](const std::pair<int, int>& key, const V& area) { stayingFace[key] = area; });
    }
  }
  for (const auto& l : loaded_) {  // a pressure pulls the two sides apart too, or holds them together
    const auto at = corners(l);
    const auto k = std::find(at.begin(), at.end(), v) - at.begin();
    if (k == 3) continue;
    const V force = push(l)[k];
    axpy(total, 1.0, force);
    if (gone.count(l.tet)) axpy(pulled, 1.0, force);
  }
  // The outward area of the staying side over the faces both sides share: the zigzag of the element
  // faces cancels, so a flat crack costs its flat area.
  V shared{0, 0, 0};
  for (int t : leaving)
    faces(t, [&](const std::pair<int, int>& key, const V&) {
      const auto found = stayingFace.find(key);
      if (found != stayingFace.end()) axpy(shared, 1.0 / 3.0, found->second);
    });
  for (int t : leaving)
    for (int& w : tets_[t])
      if (w == v) w = copy;
  incident_.push_back(leaving);
  incident_[v] = std::move(staying);
  mass_[v] = mass - massGone;
  mass_.push_back(massGone);

  const double area = norm(shared);
  if (area > 1e-6 * patchRadius_[v] * patchRadius_[v]) {
    Bond bond{v, copy, unit(shared), {0, 0, 0}, area, 0.0, 0.0};
    // The force that keeps both copies moving together, as the uncut vertex did.
    bond.pull = sub(scale(total, massGone / mass), pulled);
    const double reference = area * spec_.toughnessPaSqrtM / std::sqrt(2.0 * kPi * patchRadius_[v]);
    const double release = spec_.toughnessPaSqrtM * spec_.toughnessPaSqrtM * (1.0 - spec_.poissonRatio * spec_.poissonRatio) / spec_.youngModulusPa;
    if (-dot(bond.pull, bond.normal) < 0.5 * reference) {
      if (driver >= 0) {
        // The vertex is held in compression, so its own faces will not open: the crack behind it
        // opens further instead, and that work pays for this surface.
        Bond payer = bonds_[driver];
        payer.from = std::max(0.0, dot(sub(position_[payer.b], position_[payer.a]), payer.normal));
        payer.opened = 0.0;
        payer.paidBy = -1;
        payer.areaM2 = 0.0;
        payer.reach = std::max(0.25 * payer.from, 1e-12);
        payer.pull = scale(payer.normal, -2.0 * release * area / payer.reach);
        bond.paidBy = static_cast<int>(bonds_.size());
        bonds_.push_back(payer);
      }
      bond.pull = scale(bond.normal, -reference);
    }
    bond.reach = 2.0 * release * area / norm(bond.pull);
    bonds_.push_back(bond);
  }
  return copy;
}

// Elements that meet at a vertex without sharing a face around it hang together at a point: give
// each such group its own copy.
void BrittleSolid::separateLoosePatches(int v) {
  const std::vector<int> all = incident_[v];
  if (all.size() < 2) return;
  std::vector<int> group(all.size());
  std::iota(group.begin(), group.end(), 0);
  auto root = [&](int i) {
    while (group[i] != i) i = group[i] = group[group[i]];
    return i;
  };
  std::map<std::pair<int, int>, int> seen;  // the two other vertices of a face through v
  for (std::size_t i = 0; i < all.size(); ++i) {
    int other[3], k = 0;
    for (int w : tets_[all[i]])
      if (w != v) other[k++] = w;
    for (int a = 0; a < 2; ++a)
      for (int b = a + 1; b < 3; ++b) {
        const auto key = std::minmax(other[a], other[b]);
        const auto [found, fresh] = seen.emplace(std::pair<int, int>(key.first, key.second), static_cast<int>(i));
        if (!fresh) {
          const int x = root(found->second), y = root(static_cast<int>(i));
          group[std::max(x, y)] = std::min(x, y);
        }
      }
  }
  std::map<int, std::vector<int>> loose;
  for (std::size_t i = 0; i < all.size(); ++i)
    if (const int g = root(static_cast<int>(i)); g != 0) loose[g].push_back(all[i]);
  for (const auto& [g, elements] : loose) split(v, elements);
}

bool BrittleSolid::cut(int v, const Vec3& normal, bool atFlaw, int driver, bool branches) {
  std::vector<int> above, below;
  for (int t : incident_[v]) {
    V centre{0, 0, 0};
    for (int w : tets_[t]) axpy(centre, 0.25, rest_[w]);
    (dot(sub(centre, rest_[v]), normal) > 0 ? above : below).push_back(t);
  }
  if (above.empty() || below.empty()) return false;
  std::set<int> up, down;
  for (int t : above)
    for (int w : tets_[t]) up.insert(w);
  for (int t : below)
    for (int w : tets_[t]) down.insert(w);
  std::vector<int> ahead, beside;  // still joined across the plane; to either side of it, ahead of the crack
  for (int w : up)
    if (w != v && down.count(w)) ahead.push_back(w);
  if (branches && driver >= 0) {
    const V along = sub(rest_[v], rest_[bonds_[driver].a]);
    for (const auto* side : {&up, &down})
      for (int w : *side)
        if (w != v && !(up.count(w) && down.count(w)) && dot(sub(rest_[w], rest_[v]), along) > 0) beside.push_back(w);
  }
  const std::size_t bondsBefore = bonds_.size();
  const int copy = split(v, above, driver);
  const int bond = bonds_.size() > bondsBefore ? static_cast<int>(bonds_.size()) - 1 : -1;
  if (atFlaw && bond >= 0) bonds_[bond].opened = bonds_[bond].reach;
  fronts_[v].clear();
  const double speed = spec_.crackSpeedFraction * rayleigh_;
  for (int w : ahead) fronts_[w].push_back({bond, timeS_ + norm(sub(rest_[w], rest_[v])) / speed, normal});
  for (int w : beside) fronts_[w].push_back({bond, timeS_ + norm(sub(rest_[w], rest_[v])) / speed, V{0, 0, 0}});
  separateLoosePatches(v);
  separateLoosePatches(copy);
  for (int w : ahead) separateLoosePatches(w);
  return true;
}

double BrittleSolid::opening(const Bond& bond) const {
  return -dot(sub(position_[bond.b], position_[bond.a]), bond.pull) / norm(bond.pull) - bond.from;
}

double BrittleSolid::drive(int v, const Front*& driver) const {
  const double planeModulus = spec_.youngModulusPa / (1.0 - spec_.poissonRatio * spec_.poissonRatio);
  double most = -1.0;
  driver = nullptr;
  for (const auto& f : fronts_[v]) {
    if (f.fromS > timeS_) continue;
    if (f.bond < 0) {
      if (most < 0.0) {
        most = 0.0;
        driver = &f;
      }
      continue;
    }
    const Bond& bond = bonds_[f.bond];
    const Bond& payer = bond.paidBy < 0 ? bond : bonds_[bond.paidBy];
    // A branch leaves only a cut that has opened; along its plane the cohesive zone runs ahead of that.
    if (dot(f.plane, f.plane) == 0 && payer.opened < 0.5 * payer.reach) continue;
    const double open = std::max(0.0, dot(sub(position_[bond.b], position_[bond.a]), bond.normal));
    const double index = planeModulus * open * std::sqrt(2.0 * kPi / norm(sub(rest_[bond.a], rest_[v]))) / 8.0 / spec_.toughnessPaSqrtM;
    if (index > most) {
      most = index;
      driver = &f;
    }
  }
  return most;
}

// For each vertex, the lowest copy it still holds to.
std::vector<int> BrittleSolid::bondedVertex() const {
  std::vector<int> parent(fracturing_ ? position_.size() : spec_.vertices.size());
  std::iota(parent.begin(), parent.end(), 0);
  auto root = [&](int i) {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
  };
  for (const auto& bond : bonds_)
    if (holds(bond)) {
      const int a = root(bond.a), b = root(bond.b);
      parent[std::max(a, b)] = std::min(a, b);
    }
  for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = root(static_cast<int>(i));
  return parent;
}

BrittleSolid::FractureReport BrittleSolid::fracture(double duration) {
  if (!fracturing_) refuse("fracture() before beginFracture()");
  if (!(duration > 0) || !std::isfinite(duration)) refuse("fracture() needs a positive duration");
  constexpr int kInspectEvery = 4;
  auto elastic = [&]() {
    double sum = 0;
    for (std::size_t e = 0; e < tets_.size(); ++e) {
      const auto& s = stress_[e];
      const double tr = trace(s);
      const double square = s[0] * s[0] + s[1] * s[1] + s[2] * s[2] + 2 * (s[3] * s[3] + s[4] * s[4] + s[5] * s[5]);
      sum += live_[e].volume * ((1 + spec_.poissonRatio) * square - spec_.poissonRatio * tr * tr) / (2 * spec_.youngModulusPa);
    }
    return sum;
  };
  if (initialElastic_ < 0) initialElastic_ = elastic();
  const int before = cuts_;
  const auto count = static_cast<std::uint64_t>(std::max(1.0, std::ceil(duration / step_ - 1e-9)));
  std::vector<Sym3> nodal;
  struct Candidate {
    double index;
    int vertex;
    Vec3 normal;
    bool nucleation;
    int driver;
  };
  for (std::uint64_t s = 0; s < count; ++s) {
    if (steps_ % kInspectEvery == 0) {
      if (steps_ == 0) computeForces();
      dynamicNodalStress(nodal);
      std::vector<Candidate> candidates;
      for (std::size_t i = 0; i < nodal.size(); ++i) {
        const Front* driver = nullptr;
        const double behind = fronts_[i].empty() ? -1.0 : drive(static_cast<int>(i), driver);
        const double flaw = cutOnce_[i] ? 0.0 : spec_.flawDepthM[origin_[i]];
        if (behind < 0 && !(flaw > 0)) continue;
        Vec3 values, direction;
        principal(nodal[i], values, direction);
        const bool onPlane = driver && dot(driver->plane, driver->plane) > 0;
        if (onPlane && normalComponent(nodal[i], driver->plane) >= 0.9 * values[0]) direction = driver->plane;
        const int bond = driver ? driver->bond : -1;
        const double tip = behind >= 0 ? values[0] * std::sqrt(2.0 * kPi * patchRadius_[i]) / spec_.toughnessPaSqrtM : 0.0;
        const double start = flaw > 0 ? values[0] / strengthPa(flaw) : 0.0;
        if (tip >= 1.0) candidates.push_back({tip, static_cast<int>(i), direction, false, bond});
        else if (behind >= 1.0 && onPlane) candidates.push_back({behind, static_cast<int>(i), driver->plane, false, bond});
        else if (start >= 1.0) candidates.push_back({start, static_cast<int>(i), direction, true, -1});
      }
      std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.index > b.index; });
      std::set<int> touched;  // a cut changes its neighbours' stress: they wait for the next inspection
      for (const auto& c : candidates) {
        if (touched.count(c.vertex)) continue;
        std::set<int> patch;
        for (int t : incident_[c.vertex])
          for (int w : tets_[t]) patch.insert(w);
        if (!cut(c.vertex, c.normal, c.nucleation, c.driver, c.index >= spec_.branchingRatio)) {
          fronts_[c.vertex].clear();
          continue;
        }
        touched.insert(patch.begin(), patch.end());
        ++cuts_;
        lastCutS_ = timeS_;
        if (c.nucleation) ++nucleations_;
      }
    }
    computeForces();
    grip_.assign(position_.size(), Vec3{0, 0, 0});  // the cohesive part of force_
    for (auto& bond : bonds_) {
      if (bond.paidBy >= 0 || !holds(bond)) continue;
      const double open = opening(bond);
      bond.opened = std::max(bond.opened, open);
      if (!holds(bond)) continue;
      // Softens as it opens and unloads towards the origin, no more stiffly than the time step resolves.
      const double lightest = std::min(mass_[bond.a], mass_[bond.b]);
      const double softest = norm(bond.pull) * step_ * step_ / (0.1 * lightest);
      const double left = (1.0 - bond.opened / bond.reach) * std::clamp(open / std::max(bond.opened, softest), 0.0, 1.0);
      axpy(force_[bond.b], left, bond.pull);
      axpy(force_[bond.a], -left, bond.pull);
      axpy(grip_[bond.b], left, bond.pull);
      axpy(grip_[bond.a], -left, bond.pull);
    }
    if (!loaded_.empty()) {
      push_.assign(position_.size(), Vec3{0, 0, 0});
      addPressure(push_);
      for (std::size_t i = 0; i < position_.size(); ++i) axpy(force_[i], 1.0, push_[i]);
    }
    // The work of a force in this leapfrog scheme: half with the speeds before its kick, half with those
    // the vertices then move at. With the contact loss below, the energy balance closes exactly.
    auto bookHalf = [&]() {
      for (std::size_t i = 0; i < position_.size(); ++i) {
        dampingJ_ -= 0.5 * step_ * dot(drag_[i], velocity_[i]);
        cohesionJ_ -= 0.5 * step_ * dot(grip_[i], velocity_[i]);
      }
      if (loaded_.empty()) return;
      for (std::size_t i = 0; i < position_.size(); ++i) pressureJ_ += 0.5 * step_ * dot(push_[i], velocity_[i]);
      for (const auto& l : loaded_)
        for (int v : corners(l)) swept_[l.surface] -= 0.5 * step_ * dot(l.area, velocity_[v]) / 3.0;
    };
    bookHalf();
    for (std::size_t i = 0; i < position_.size(); ++i) axpy(velocity_[i], step_ / mass_[i], force_[i]);
    // Crack faces may press on each other but never pass through: equal and opposite impulses.
    for (const auto& c : bonds_) {
      if (c.areaM2 == 0) continue;  // a paying bond repeats the pair of another
      const double gap = dot(sub(position_[c.b], position_[c.a]), c.normal);
      if (gap > 0) continue;
      const double closing = dot(sub(velocity_[c.b], velocity_[c.a]), c.normal);
      const double wanted = -0.1 * gap / step_;
      if (closing >= wanted) continue;
      const double impulse = (wanted - closing) / (1.0 / mass_[c.a] + 1.0 / mass_[c.b]);
      // Faces that rest on each other are kicked together and stopped every step without losing
      // anything: only the speed they had beyond half that kick is lost.
      const double kick = step_ * (dot(force_[c.b], c.normal) / mass_[c.b] - dot(force_[c.a], c.normal) / mass_[c.a]);
      contactJ_ += 0.5 * impulse * (kick - closing - wanted);
      axpy(velocity_[c.a], -impulse / mass_[c.a], c.normal);
      axpy(velocity_[c.b], impulse / mass_[c.b], c.normal);
    }
    bookHalf();
    for (std::size_t i = 0; i < position_.size(); ++i) axpy(position_[i], step_, velocity_[i]);
    timeS_ += step_;
    ++steps_;
  }
  FractureReport report;
  report.timeS = timeS_;
  report.steps = steps_;
  report.cuts = cuts_;
  report.newCuts = cuts_ - before;
  report.nucleations = nucleations_;
  fragmentOfTetrahedron(&report.fragments);
  report.elasticJ = elastic();
  report.initialElasticJ = initialElastic_;
  report.contactJ = contactJ_;
  report.cohesionJ = cohesionJ_;
  report.dampingJ = dampingJ_;
  report.pressureJ = pressureJ_;
  report.sweptM3 = swept_;
  for (std::size_t i = 0; i < position_.size(); ++i) {
    const double v2 = dot(velocity_[i], velocity_[i]);
    report.kineticJ += 0.5 * mass_[i] * v2;
    report.maxSpeedMS = std::max(report.maxSpeedMS, std::sqrt(v2));
  }
  for (const auto& bond : bonds_) {
    if (!holds(bond)) report.crackAreaM2 += bond.areaM2;
    if (bond.paidBy >= 0) continue;
    const double part = std::clamp(bond.opened / bond.reach, 0.0, 1.0);
    report.surfaceEnergyJ += 0.5 * norm(bond.pull) * bond.reach * part;
  }
  report.sinceLastCutS = timeS_ - lastCutS_;
  report.timeStepS = step_;
  if (!std::isfinite(report.kineticJ) || !std::isfinite(report.elasticJ))
    throw std::runtime_error("brittle solid: the fracture stage became unstable");
  return report;
}

BrittleSolid::Boundary BrittleSolid::boundary() const {
  const auto held = bondedVertex();  // a cut that has not opened is no surface yet
  std::map<std::array<int, 3>, std::array<int, 3>> open;
  for (const auto& t : tets_)
    for (const auto& f : kFace) {
      const std::array<int, 3> face{t[f[0]], t[f[1]], t[f[2]]};
      const auto key = sorted({held[face[0]], held[face[1]], held[face[2]]});
      const auto found = open.find(key);
      if (found == open.end()) open.emplace(key, face);
      else open.erase(found);
    }
  Boundary out;
  out.faces.reserve(open.size());
  for (const auto& [key, face] : open) {
    out.faces.push_back(face);
    std::uint8_t crack = 0;
    if (fracturing_) {
      const auto original = sorted({origin_[face[0]], origin_[face[1]], origin_[face[2]]});
      crack = std::binary_search(declaredBoundary_.begin(), declaredBoundary_.end(), original) ? 0 : 1;
    }
    out.crack.push_back(crack);
  }
  return out;
}

std::vector<int> BrittleSolid::fragmentOfTetrahedron(int* count) const {
  const auto held = bondedVertex();
  std::vector<int> parent(tets_.size());
  std::iota(parent.begin(), parent.end(), 0);
  auto root = [&](int i) {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
  };
  // Elements belong together when they share a whole face: a shared point or edge has no strength.
  std::map<std::array<int, 3>, int> seen;
  for (std::size_t e = 0; e < tets_.size(); ++e)
    for (const auto& f : kFace) {
      const auto [found, fresh] = seen.emplace(sorted({held[tets_[e][f[0]]], held[tets_[e][f[1]]], held[tets_[e][f[2]]]}), static_cast<int>(e));
      if (fresh) continue;
      const int a = root(found->second), b = root(static_cast<int>(e));
      parent[std::max(a, b)] = std::min(a, b);
    }
  std::map<int, int> ids;
  std::vector<int> out(tets_.size());
  for (std::size_t e = 0; e < tets_.size(); ++e) out[e] = ids.emplace(root(static_cast<int>(e)), static_cast<int>(ids.size())).first->second;
  if (count) *count = static_cast<int>(ids.size());
  return out;
}

std::vector<BrittleSolid::Lump> BrittleSolid::lumps() const {
  const auto where = positions();
  std::vector<Lump> out(tets_.size());
  for (std::size_t e = 0; e < tets_.size(); ++e) {
    out[e].centre = out[e].velocity = {0, 0, 0};
    for (int v : tets_[e]) {
      axpy(out[e].centre, 0.25, where[v]);
      if (fracturing_) axpy(out[e].velocity, 0.25, velocity_[v]);
    }
    out[e].massKg = spec_.densityKgM3 * elements_[e].volume;
  }
  return out;
}

}  // namespace trech::solid
