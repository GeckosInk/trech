#include "trech/core/DebrisDynamics.hpp"

#include "VectorMath.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <tuple>

namespace trech::solid {

using namespace trech::vec;

namespace {
constexpr int kIterations = 5;
constexpr int kWallTable = 64;

[[noreturn]] void refuse(const std::string& what) { throw std::invalid_argument("debris: " + what); }

V rotate(const std::array<double, 4>& q, const V& v) {
  const V u{q[1], q[2], q[3]};
  const V t = scale(cross(u, v), 2.0);
  return add(add(v, scale(t, q[0])), cross(u, t));
}

// Pairs of points of different pieces whose centres are within `range`, each once, in a fixed order.
// With `onlyLiquid`, only pairs with at least one liquid parcel (body < 0), which act further.
template <class Visit>
void nearby(const std::vector<V>& x, const std::vector<int>& body, double range, bool onlyLiquid, Visit&& visit) {
  struct Entry {
    std::int64_t i, j, k;
    int id;
    int body;
  };
  std::vector<Entry> sortedPoints(x.size());
  for (std::size_t p = 0; p < x.size(); ++p)
    sortedPoints[p] = {static_cast<std::int64_t>(std::floor(x[p][0] / range)), static_cast<std::int64_t>(std::floor(x[p][1] / range)),
                       static_cast<std::int64_t>(std::floor(x[p][2] / range)), static_cast<int>(p), body[p]};
  // Liquid first within a cell.
  auto key = [](const Entry& e) { return std::make_tuple(e.i, e.j, e.k, e.body >= 0, e.id); };
  std::sort(sortedPoints.begin(), sortedPoints.end(), [&](const Entry& a, const Entry& b) { return key(a) < key(b); });
  auto cell = [&](std::int64_t i, std::int64_t j, std::int64_t k) {
    return std::lower_bound(sortedPoints.begin(), sortedPoints.end(), Entry{i, j, k, -1, -1}, [&](const Entry& a, const Entry& b) { return key(a) < key(b); });
  };
  static constexpr int kHalf[13][3] = {{1, -1, -1}, {1, -1, 0}, {1, -1, 1}, {1, 0, -1}, {1, 0, 0}, {1, 0, 1}, {1, 1, -1},
                                       {1, 1, 0},   {1, 1, 1},  {0, 1, -1}, {0, 1, 0},  {0, 1, 1}, {0, 0, 1}};
  const double range2 = range * range;
  auto test = [&](const Entry& p, const Entry& q) {
    if (p.body >= 0 && p.body == q.body) return;
    const int a = p.id, b = q.id;
    const V d = sub(x[a], x[b]);
    const double d2 = dot(d, d);
    if (d2 < range2) visit(std::min(a, b), std::max(a, b), d2);
  };
  for (std::size_t s = 0; s < sortedPoints.size();) {
    std::size_t e = s;
    const Entry& c = sortedPoints[s];
    while (e < sortedPoints.size() && sortedPoints[e].i == c.i && sortedPoints[e].j == c.j && sortedPoints[e].k == c.k) ++e;
    std::size_t wet = s;  // end of this cell's liquid
    while (wet < e && sortedPoints[wet].body < 0) ++wet;
    for (std::size_t a = s; a < (onlyLiquid ? wet : e); ++a)
      for (std::size_t b = a + 1; b < e; ++b) test(sortedPoints[a], sortedPoints[b]);
    for (const auto& h : kHalf) {
      const std::int64_t i = c.i + h[0], j = c.j + h[1], k = c.k + h[2];
      for (auto it = cell(i, j, k); it != sortedPoints.end() && it->i == i && it->j == j && it->k == k; ++it)
        for (std::size_t a = s; a < (onlyLiquid && it->body >= 0 ? wet : e); ++a) test(sortedPoints[a], *it);
    }
    s = e;
  }
}
}  // namespace

double DebrisDynamics::kernel(double r) const {
  const double q = 1.0 - r * r / (reach_ * reach_);
  return q > 0 ? q * q * q : 0.0;
}

DebrisDynamics::DebrisDynamics(DebrisSpec spec) : spec_(std::move(spec)) {
  const std::size_t n = spec_.position.size();
  if (n == 0 || n > 500000) refuse("needs between 1 and 500000 points");
  if (spec_.velocity.size() != n || spec_.massKg.size() != n || spec_.radiusM.size() != n || spec_.body.size() != n)
    refuse("needs one velocity, mass, radius and body per point");
  if (!(spec_.friction >= 0) || !(spec_.liquidMixing >= 0 && spec_.liquidMixing <= 1)) refuse("invalid friction or mixing");
  int pieces = 0;
  bool wet = false;
  inverseMass_.resize(n);
  for (std::size_t i = 0; i < n; ++i) {
    for (int k = 0; k < 3; ++k)
      if (!std::isfinite(spec_.position[i][k]) || !std::isfinite(spec_.velocity[i][k])) refuse("a point is not finite");
    if (!(spec_.massKg[i] > 0) || !(spec_.radiusM[i] > 0) || !std::isfinite(spec_.massKg[i]) || !std::isfinite(spec_.radiusM[i])) refuse("masses and radii must be positive");
    if (spec_.body[i] < -1) refuse("a body is a piece number or -1 for liquid");
    pieces = std::max(pieces, spec_.body[i] + 1);
    wet = wet || spec_.body[i] < 0;
    if (spec_.body[i] < 0) parcelMass_ = std::max(parcelMass_, spec_.massKg[i]);
    inverseMass_[i] = 1.0 / spec_.massKg[i];
  }
  if (wet && !(spec_.parcelSpacingM > 0)) refuse("liquid needs a parcel spacing");
  if (static_cast<std::size_t>(pieces) > n) refuse("piece numbers must be dense");
  for (auto& s : spec_.supports) {
    if (!(norm(s.axis) > 0)) refuse("a support needs an axis");
    s.axis = unit(s.axis);
    if (s.shape == DebrisSupport::Shape::Ring && !(s.outerM > s.innerM && s.innerM >= 0 && s.heightM > 0)) refuse("a ring needs outer > inner >= 0 and a height");
  }
  points_.resize(pieces);
  poses_.assign(pieces, Pose{{0, 0, 0}, {0, 0, 0}, {1, 0, 0, 0}});
  offset_.assign(n, V{0, 0, 0});
  for (std::size_t i = 0; i < n; ++i)
    if (spec_.body[i] >= 0) points_[spec_.body[i]].push_back(static_cast<int>(i));
  for (int b = 0; b < pieces; ++b) {
    double mass = 0;
    V centre{0, 0, 0};
    for (int i : points_[b]) {
      mass += spec_.massKg[i];
      axpy(centre, spec_.massKg[i], spec_.position[i]);
    }
    if (points_[b].empty()) refuse("piece " + std::to_string(b) + " has no points");
    poses_[b].restCentre = poses_[b].centre = scale(centre, 1.0 / mass);
    for (int i : points_[b]) offset_[i] = sub(spec_.position[i], poses_[b].restCentre);
  }
  if (wet) {
    reach_ = 2.0 * spec_.parcelSpacingM;
    for (int i = -2; i <= 2; ++i)
      for (int j = -2; j <= 2; ++j)
        for (int k = -2; k <= 2; ++k) restSum_ += kernel(spec_.parcelSpacingM * std::sqrt(static_cast<double>(i * i + j * j + k * k)));
  }
  for (int e = 0; wet && e <= kWallTable + 1; ++e) {
    // Rows of parcels filling the half space behind a wall, seen from this distance.
    double sum = 0;
    for (int k = 0; k <= 2; ++k)
      for (int i = -2; i <= 2; ++i)
        for (int j = -2; j <= 2; ++j) {
          const double z = reach_ * e / kWallTable + (k + 0.5) * spec_.parcelSpacingM;
          sum += kernel(std::sqrt((i * i + j * j) * spec_.parcelSpacingM * spec_.parcelSpacingM + z * z));
        }
    wall_.push_back(sum);
  }
  double widest = 0;
  for (double r : spec_.radiusM) widest = std::max(widest, r);
  nearby(spec_.position, spec_.body, 2.0 * widest, false, [&](int a, int b, double d2) {
    if (spec_.body[a] == spec_.body[b]) return;
    const double wanted = spec_.radiusM[a] + spec_.radiusM[b];
    if (d2 < wanted * wanted) closeStart_[{a, b}] = std::sqrt(d2);
  });
}

void DebrisDynamics::findPairs() {
  contacts_.clear();
  liquid_.clear();
  double widest = 0;
  for (double r : spec_.radiusM) widest = std::max(widest, r);
  auto touch = [&](int a, int b, double d2) {
    double distance = spec_.radiusM[a] + spec_.radiusM[b];
    if (d2 > 1.21 * distance * distance) return;
    const auto close = closeStart_.find({a, b});
    if (close != closeStart_.end()) distance = close->second;
    contacts_.push_back({a, b, distance});
  };
  nearby(spec_.position, spec_.body, 2.2 * widest, false, [&](int a, int b, double d2) {
    if (spec_.body[a] >= 0 || spec_.body[b] >= 0) touch(a, b, d2);
  });
  if (!(reach_ > 0)) return;
  auto size = [&](int i) { return spec_.body[i] < 0 ? 1.0 : std::pow(2.0 * spec_.radiusM[i] / spec_.parcelSpacingM, 3); };
  nearby(spec_.position, spec_.body, reach_, true, [&](int a, int b, double) {
    liquid_.push_back({a, b, spec_.body[a] < 0 ? size(b) : 0.0, spec_.body[b] < 0 ? size(a) : 0.0});
  });
}

void DebrisDynamics::matchShapes() {
  for (std::size_t b = 0; b < points_.size(); ++b) {
    const auto& points = points_[b];
    double mass = 0, inertia = 0;
    V centre{0, 0, 0};
    for (int i : points) {
      mass += spec_.massKg[i];
      axpy(centre, spec_.massKg[i], spec_.position[i]);
    }
    centre = scale(centre, 1.0 / mass);
    poses_[b].centre = centre;
    if (points.size() == 1) continue;
    auto& q = poses_[b].rotation;
    // Rotation nearest to the moved points: a few steps of the torque iteration (Mueller 2016), from
    // the previous rotation, so a piece that is flat or a line keeps a defined orientation.
    for (int i : points) inertia += spec_.massKg[i] * dot(offset_[i], offset_[i]);
    for (int pass = 0; pass < 12; ++pass) {
      V torque{0, 0, 0};
      double align = 0;
      for (int i : points) {
        const V r = rotate(q, offset_[i]), d = sub(spec_.position[i], centre);
        axpy(torque, spec_.massKg[i], cross(r, d));
        align += spec_.massKg[i] * dot(r, d);
      }
      const V w = scale(torque, 1.0 / (std::abs(align) + 1e-9 * inertia));
      const double angle = norm(w);
      if (angle < 1e-10) break;
      const double half = 0.5 * std::min(angle, 1.0);
      const V axis = scale(w, std::sin(half) / angle);
      const double c = std::cos(half);
      const std::array<double, 4> old = q;
      q = {c * old[0] - axis[0] * old[1] - axis[1] * old[2] - axis[2] * old[3],
           c * old[1] + axis[0] * old[0] + axis[1] * old[3] - axis[2] * old[2],
           c * old[2] - axis[0] * old[3] + axis[1] * old[0] + axis[2] * old[1],
           c * old[3] + axis[0] * old[2] - axis[1] * old[1] + axis[2] * old[0]};
      const double length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
      for (double& c4 : q) c4 /= length;
    }
    for (int i : points) spec_.position[i] = add(centre, rotate(q, offset_[i]));
  }
}

void DebrisDynamics::step(double dt, int steps) {
  if (!(dt > 0) || !std::isfinite(dt) || steps < 1) refuse("step() needs a positive time step and count");
  const std::size_t n = spec_.position.size();
  auto& x = spec_.position;
  auto& v = spec_.velocity;
  std::vector<double> density(n), lambda(n);
  std::vector<V> gradient(n), shift(n);
  std::vector<double> squares(n);
  auto rub = [&](int i, const V& normal, double depth, const V& other, double share) {
    // Coulomb friction on positions: the tangential slip of this step, up to mu times the depth.
    const V slip = sub(sub(x[i], start_[i]), other);
    const V along = sub(slip, scale(normal, dot(slip, normal)));
    const double length = norm(along);
    if (length <= 0) return V{0, 0, 0};
    return scale(along, -share * std::min(1.0, spec_.friction * depth / length));
  };
  for (int s = 0; s < steps; ++s) {
    start_ = x;
    for (std::size_t i = 0; i < n; ++i) {
      axpy(v[i], dt, spec_.gravity);
      axpy(x[i], dt, v[i]);
    }
    findPairs();
    for (int pass = 0; pass < kIterations; ++pass) {
      if (reach_ > 0) {
        // Incompressible liquid: density above rest is pushed out along its gradient.
        const double h2 = reach_ * reach_;
        std::fill(gradient.begin(), gradient.end(), V{0, 0, 0});
        std::fill(shift.begin(), shift.end(), V{0, 0, 0});
        std::fill(squares.begin(), squares.end(), 0.0);
        std::fill(density.begin(), density.end(), kernel(0.0));
        auto slope = [&](const V& d) {  // gradient of the kernel with respect to the first point
          const double q = 1.0 - dot(d, d) / h2;
          return q > 0 ? scale(d, -6.0 * q * q / h2 / restSum_) : V{0, 0, 0};
        };
        // Mobility relative to a parcel: a correction moves heavy points less.
        auto mobility = [&](int i) { return inverseMass_[i] * parcelMass_; };
        for (const auto& p : liquid_) {
          const V d = sub(x[p.a], x[p.b]);
          const double w = kernel(norm(d));
          density[p.a] += p.toA * w;
          density[p.b] += p.toB * w;
          const V g = slope(d);
          axpy(gradient[p.a], p.toA, g);
          axpy(gradient[p.b], -p.toB, g);
          squares[p.a] += mobility(p.b) * p.toA * p.toA * dot(g, g);
          squares[p.b] += mobility(p.a) * p.toB * p.toB * dot(g, g);
        }
        for (const auto& support : spec_.supports) {
          if (support.shape != DebrisSupport::Shape::HalfSpace) continue;
          for (std::size_t i = 0; i < n; ++i) {
            if (spec_.body[i] >= 0) continue;
            const double at = std::max(0.0, dot(sub(x[i], support.point), support.axis)) / reach_ * kWallTable;
            if (at >= kWallTable) continue;
            const int e = static_cast<int>(at);
            const double rise = wall_[e + 1] - wall_[e];
            density[i] += wall_[e] + (at - e) * rise;
            axpy(gradient[i], rise * kWallTable / reach_ / restSum_, support.axis);
          }
        }
        const double soft = 0.05 / (spec_.parcelSpacingM * spec_.parcelSpacingM);
        for (std::size_t i = 0; i < n; ++i) {
          const double excess = spec_.body[i] < 0 ? density[i] / restSum_ - 1.0 : 0.0;
          lambda[i] = excess > 0 ? -excess / (squares[i] + mobility(static_cast<int>(i)) * dot(gradient[i], gradient[i]) + soft) : 0.0;
          if (lambda[i] != 0) shift[i] = scale(gradient[i], lambda[i] * mobility(static_cast<int>(i)));
        }
        for (const auto& p : liquid_) {
          // What each parcel's own correction asks of its neighbour, opposite to its gradient.
          if (lambda[p.a] == 0 && lambda[p.b] == 0) continue;
          const V g = slope(sub(x[p.a], x[p.b]));
          axpy(shift[p.b], -lambda[p.a] * p.toA * mobility(p.b), g);
          axpy(shift[p.a], lambda[p.b] * p.toB * mobility(p.a), g);
        }
        for (std::size_t i = 0; i < n; ++i) axpy(x[i], 1.0, shift[i]);
      }
      for (const auto& c : contacts_) {
        const V d = sub(x[c.b], x[c.a]);
        const double length = norm(d), depth = c.distance - length;
        if (depth <= 0) continue;
        const V normal = unit(d);
        const double total = inverseMass_[c.a] + inverseMass_[c.b];
        const double sa = inverseMass_[c.a] / total, sb = inverseMass_[c.b] / total;
        axpy(x[c.a], -depth * sa, normal);
        axpy(x[c.b], depth * sb, normal);
        if (spec_.friction > 0 && spec_.body[c.a] >= 0 && spec_.body[c.b] >= 0) {
          const V f = rub(c.b, normal, depth, sub(x[c.a], start_[c.a]), 1.0);
          axpy(x[c.b], sb, f);
          axpy(x[c.a], -sa, f);
        }
      }
      matchShapes();
      for (const auto& support : spec_.supports)
        for (std::size_t i = 0; i < n; ++i) {
          const V d = sub(x[i], support.point);
          const double height = dot(d, support.axis), radius = spec_.radiusM[i];
          V normal = support.axis;
          double depth = radius - height;
          if (depth <= 0) continue;
          if (support.shape == DebrisSupport::Shape::Ring) {
            if (height < -support.heightM - radius) continue;
            const V out = sub(d, scale(support.axis, height));
            const double r = norm(out);
            const double beyond = support.outerM + radius - r, within = support.innerM > 0 ? r - support.innerM + radius : 1e300;
            if (beyond <= 0 || within <= 0) continue;
            const double below = height + support.heightM + radius;
            // Leave through the nearest face.
            if (beyond < depth && beyond <= within && beyond <= below) {
              depth = beyond;
              normal = unit(out, {1, 0, 0});
            } else if (within < depth && within <= below) {
              depth = within;
              normal = scale(unit(out, {1, 0, 0}), -1.0);
            } else if (below < depth) {
              depth = below;
              normal = scale(support.axis, -1.0);
            }
          }
          axpy(x[i], depth, normal);
          if (spec_.body[i] >= 0 && spec_.friction > 0) axpy(x[i], 1.0, rub(static_cast<int>(i), normal, depth, {0, 0, 0}, 1.0));
        }
    }
    matchShapes();
    for (std::size_t i = 0; i < n; ++i) v[i] = scale(sub(x[i], start_[i]), 1.0 / dt);
    if (reach_ > 0 && spec_.liquidMixing > 0) {
      std::fill(shift.begin(), shift.end(), V{0, 0, 0});
      for (const auto& p : liquid_) {
        if (spec_.body[p.a] >= 0 || spec_.body[p.b] >= 0) continue;
        const double w = kernel(norm(sub(x[p.a], x[p.b]))) / restSum_;
        const V d = sub(v[p.b], v[p.a]);
        axpy(shift[p.a], w, d);
        axpy(shift[p.b], -w, d);
      }
      for (std::size_t i = 0; i < n; ++i) axpy(v[i], spec_.liquidMixing, shift[i]);
    }
    timeS_ += dt;
  }
}

double DebrisDynamics::kineticJ() const {
  double sum = 0;
  for (std::size_t i = 0; i < spec_.velocity.size(); ++i) sum += 0.5 * spec_.massKg[i] * dot(spec_.velocity[i], spec_.velocity[i]);
  return sum;
}

double DebrisDynamics::liquidCompression() const {
  if (reach_ <= 0) return 0.0;
  std::vector<double> density(spec_.position.size(), kernel(0.0));
  std::vector<int> count(spec_.position.size(), 0);
  nearby(spec_.position, spec_.body, reach_, true, [&](int a, int b, double d2) {
    if (spec_.body[a] >= 0 || spec_.body[b] >= 0) return;
    const double w = kernel(std::sqrt(d2));
    density[a] += w;
    density[b] += w;
    ++count[a];
    ++count[b];
  });
  double sum = 0;
  int full = 0;
  for (std::size_t i = 0; i < density.size(); ++i)
    if (spec_.body[i] < 0 && count[i] >= 26) {
      sum += density[i] / restSum_;
      ++full;
    }
  return full ? sum / full : 0.0;
}

}  // namespace trech::solid
