// Debris method (trech/core/DebrisDynamics.hpp), against exact mechanics:
//  1. a free piece falls by g t^2 / 2 and keeps its spin;
//  2. two pieces that collide in free space keep their momentum, and no kinetic energy appears;
//  3. a brick dropped on a floor comes to rest on it, whole; pieces that start in contact stay put;
//  4. a block on a slope below its friction angle stays, above it slides;
//  5. a column of liquid in a box of supports stays within the stated tenth of its height and density;
//  6. a released column spreads, and nothing passes through the floor or a ring;
//  7. the same run twice gives the same bytes, and invalid declarations are refused.
#include "trech/core/DebrisDynamics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>

using namespace trech::solid;
using Vec = std::array<double, 3>;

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

void brick(DebrisSpec& s, int body, Vec corner, int nx, int ny, int nz, double d, double mass, Vec velocity = {0, 0, 0}, Vec spin = {0, 0, 0}) {
  const Vec centre{corner[0] + 0.5 * d * (nx - 1), corner[1] + 0.5 * d * (ny - 1), corner[2] + 0.5 * d * (nz - 1)};
  for (int k = 0; k < nz; ++k)
    for (int j = 0; j < ny; ++j)
      for (int i = 0; i < nx; ++i) {
        const Vec x{corner[0] + d * i, corner[1] + d * j, corner[2] + d * k};
        const Vec r{x[0] - centre[0], x[1] - centre[1], x[2] - centre[2]};
        s.position.push_back(x);
        s.velocity.push_back({velocity[0] + spin[1] * r[2] - spin[2] * r[1], velocity[1] + spin[2] * r[0] - spin[0] * r[2], velocity[2] + spin[0] * r[1] - spin[1] * r[0]});
        s.massKg.push_back(mass);
        s.radiusM.push_back(0.5 * d);
        s.body.push_back(body);
      }
}
Vec momentum(const DebrisDynamics& d, const DebrisSpec& s) {
  Vec p{0, 0, 0};
  for (std::size_t i = 0; i < s.massKg.size(); ++i)
    for (int k = 0; k < 3; ++k) p[k] += s.massKg[i] * d.velocities()[i][k];
  return p;
}
DebrisSupport floorAt(double z) { return {DebrisSupport::Shape::HalfSpace, {0, 0, z}, {0, 0, 1}, 0, 0, 0}; }
double lowest(const DebrisDynamics& d) {
  double z = 1e300;
  for (const auto& x : d.positions()) z = std::min(z, x[2]);
  return z;
}
}  // namespace

int main() {
  {  // 1
    DebrisSpec s;
    brick(s, 0, {0, 0, 1}, 4, 3, 2, 0.002, 1e-5, {0.5, 0, 0}, {0, 0, 40});
    DebrisDynamics d(s);
    d.step(5e-4, 200);
    near(d.poses()[0].centre[2] - d.poses()[0].restCentre[2], -0.5 * 9.80665 * 0.01, 3e-4, "free fall");
    near(d.poses()[0].centre[0] - d.poses()[0].restCentre[0], 0.05, 1e-9, "free drift");
    const auto& q = d.poses()[0].rotation;
    near(2 * std::atan2(q[3], q[0]), 40 * 0.1, 0.05 * 40 * 0.1, "free spin (first-order damping included)");
    const auto& x = d.positions();
    near(std::hypot(x[3][0] - x[0][0], x[3][1] - x[0][1], x[3][2] - x[0][2]), 0.006, 1e-9, "a piece keeps its shape");
  }
  {  // 2
    DebrisSpec s;
    s.gravity = {0, 0, 0};
    brick(s, 0, {0, 0, 0}, 3, 3, 3, 0.002, 1e-5, {1, 0, 0});
    brick(s, 1, {0.012, 0.001, 0.0005}, 3, 3, 3, 0.002, 2e-5, {-1, 0.2, 0});
    DebrisDynamics d(s);
    const Vec before = momentum(d, s);
    double energy = d.kineticJ();
    for (int i = 0; i < 40; ++i) {
      d.step(5e-4);
      check(d.kineticJ() <= energy * (1 + 1e-6), "a collision creates no kinetic energy");
      energy = d.kineticJ();
    }
    const Vec after = momentum(d, s);
    for (int k = 0; k < 3; ++k) near(after[k], before[k], 1e-9, "momentum through a collision");
    check(d.velocities()[0][0] < 0.5, "the pieces did collide");
  }
  {  // 3
    DebrisSpec s;
    s.supports = {floorAt(0)};
    brick(s, 0, {0, 0, 0.02}, 5, 5, 3, 0.002, 1e-5);
    DebrisDynamics d(s);
    d.step(5e-4, 800);
    near(lowest(d), 0.001, 1e-5, "a dropped brick rests on the floor");
    check(d.kineticJ() < 1e-9, "a dropped brick comes to rest");
    DebrisSpec touching;
    touching.gravity = {0, 0, 0};
    brick(touching, 0, {0, 0, 0}, 3, 3, 3, 0.002, 1e-5);
    brick(touching, 1, {0.005, 0, 0}, 3, 3, 3, 0.002, 1e-5);
    brick(touching, 2, {0.0005, 0.005, 0.0005}, 3, 3, 3, 0.002, 1e-5);
    DebrisDynamics still(touching);
    still.step(5e-4, 50);
    check(still.kineticJ() < 1e-18, "pieces cut from one body do not push each other apart");
  }
  {  // 4
    auto slide = [](double angle) {
      DebrisSpec s;
      s.friction = 0.4;
      s.gravity = {9.80665 * std::sin(angle), 0, -9.80665 * std::cos(angle)};
      s.supports = {floorAt(0)};
      brick(s, 0, {0, 0, 0.001}, 8, 8, 2, 0.002, 1e-5);
      DebrisDynamics d(s);
      d.step(5e-4, 400);
      return d.poses()[0].centre[0] - d.poses()[0].restCentre[0];
    };
    const double held = slide(0.25), loose = slide(0.7);
    std::printf("slope: held %.3g m, loose %.3g m (sliding with mu 0.4: %.3g m)\n", held, loose, 0.5 * 9.80665 * (std::sin(0.7) - 0.4 * std::cos(0.7)) * 0.04);
    check(std::abs(held) < 1e-4, "friction holds a block on a gentle slope");
    near(loose, 0.5 * 9.80665 * (std::sin(0.7) - 0.4 * std::cos(0.7)) * 0.04, 0.02, "a block slides on a steep slope");
  }
  auto column = [](bool walls) {
    DebrisSpec s;
    const double d = 0.004;
    s.parcelSpacingM = d;
    brick(s, -1, {0.5 * d, 0.5 * d, 0.5 * d}, 8, 8, 16, d, 1000 * d * d * d);
    s.supports = {floorAt(0)};
    if (walls) {
      s.supports.push_back({DebrisSupport::Shape::HalfSpace, {0, 0, 0}, {1, 0, 0}, 0, 0, 0});
      s.supports.push_back({DebrisSupport::Shape::HalfSpace, {8 * d, 0, 0}, {-1, 0, 0}, 0, 0, 0});
      s.supports.push_back({DebrisSupport::Shape::HalfSpace, {0, 0, 0}, {0, 1, 0}, 0, 0, 0});
      s.supports.push_back({DebrisSupport::Shape::HalfSpace, {0, 8 * d, 0}, {0, -1, 0}, 0, 0, 0});
    }
    return s;
  };
  {  // 5
    DebrisDynamics d(column(true));
    d.step(1e-3, 300);
    double top = 0, mean = 0;
    for (const auto& x : d.positions()) { top = std::max(top, x[2]); mean += x[2] / d.positions().size(); }
    std::printf("column: mean height %.4g m, top %.4g m, density %.4g\n", mean, top, d.liquidCompression());
    near(mean, 0.032, 0.0032, "a held column of liquid keeps its height within a tenth");
    near(d.liquidCompression(), 1.0, 0.1, "a held column of liquid keeps its density within a tenth");
  }
  {  // 6
    auto s = column(false);
    s.supports.push_back({DebrisSupport::Shape::Ring, {0.016, 0.016, 0.01}, {0, 0, 1}, 0.03, 0.04, 0.01});
    DebrisDynamics d(s);
    d.step(1e-3, 250);
    double far = 0;
    int inside = 0;
    for (const auto& x : d.positions()) {
      const double r = std::hypot(x[0] - 0.016, x[1] - 0.016);
      far = std::max(far, r);
      if (r > 0.031 && r < 0.039 && x[2] < 0.0095) ++inside;
    }
    check(far > 0.04, "a released column spreads past the ring");
    check(lowest(d) > 0.0019, "no liquid passes the floor");
    check(inside == 0, "no liquid is inside the ring");
  }
  {  // 7
    auto run = [&] { DebrisDynamics d(column(false)); d.step(1e-3, 60); return d.positions(); };
    check(run() == run(), "a repeated run gives the same positions");
    auto refused = [](const std::function<void(DebrisSpec&)>& spoil) {
      DebrisSpec s;
      brick(s, 0, {0, 0, 0}, 2, 2, 2, 1, 1);
      spoil(s);
      try { DebrisDynamics d(s); } catch (const std::invalid_argument&) { return true; }
      return false;
    };
    check(refused([](auto& s) { s.massKg[0] = 0; }), "a massless point is refused");
    check(refused([](auto& s) { s.body[0] = 2; }), "an empty piece is refused");
    check(refused([](auto& s) { s.body[0] = -1; }), "liquid without a spacing is refused");
    check(refused([](auto& s) { s.velocity.pop_back(); }), "a missing velocity is refused");
  }
  if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
  else std::puts("debris dynamics: all checks passed");
  return failures ? 1 : 0;
}
