#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace trech::solid {

// A fixed support: a half space, or a ring (a disc when inner = 0) of finite height along `axis`.
struct DebrisSupport {
  enum class Shape { HalfSpace, Ring } shape = Shape::HalfSpace;
  std::array<double, 3> point{0, 0, 0};  // on the surface; for a ring, the centre of its top face
  std::array<double, 3> axis{0, 0, 1};   // outward normal of the surface / ring axis
  double innerM = 0.0, outerM = 0.0, heightM = 0.0;
};

struct DebrisSpec {
  std::vector<std::array<double, 3>> position, velocity;  // m, m/s
  std::vector<double> massKg, radiusM;
  std::vector<int> body;          // >= 0: a point of that rigid piece; -1: a parcel of liquid
  double parcelSpacingM = 0.0;    // liquid parcels stand for cubes of this side at rest
  double liquidMixing = 0.02;     // share of the neighbours' velocity a parcel takes per step (viscosity)
  double friction = 0.4;          // Coulomb coefficient for pieces and supports
  std::array<double, 3> gravity{0, 0, -9.80665};
  std::vector<DebrisSupport> supports;
};

// Rigid pieces and an incompressible free-surface liquid that push on each other, on supports and on
// nothing else. Position-based dynamics: each step moves every point freely, then corrects positions
// until contacts do not overlap, the liquid is nowhere denser than at rest (Macklin and Mueller 2013),
// and each piece has its own shape again (shape matching, Mueller 2005). Every correction is mass
// weighted, so contacts and shape matching conserve momentum. Points that start closer than their
// radii keep that distance as their contact distance, so a body cut into touching pieces does not
// fly apart by construction. Solid counts in the liquid's density (a point as a cube of twice its
// radius, a half space as rows of parcels), so liquid stands at rest density against a wall.
//
// Limits, stated: contacts are perfectly inelastic; no surface tension, air, boiling or heat; the
// liquid's viscosity is a numerical one; the first-order step damps a spin of w rad per step by about
// w^2 / 2 per step; a ring support does not count in the liquid's density; a settled
// liquid stands up to a tenth lower than its true volume, because loose parcels pack closer than the
// rows that define the rest density. Pieces are clouds of points: detail below the point radius is lost.
class DebrisDynamics {
 public:
  explicit DebrisDynamics(DebrisSpec spec);  // throws std::invalid_argument
  void step(double dtS, int steps = 1);

  const std::vector<std::array<double, 3>>& positions() const { return spec_.position; }
  const std::vector<std::array<double, 3>>& velocities() const { return spec_.velocity; }
  // Rigid motion of a piece since the start: x = centre + rotation * (X - centre at the start).
  struct Pose {
    std::array<double, 3> restCentre, centre;
    std::array<double, 4> rotation;  // unit quaternion w, x, y, z
  };
  const std::vector<Pose>& poses() const { return poses_; }
  double timeS() const { return timeS_; }
  double kineticJ() const;
  // Mean liquid density over the rest density, over parcels with a full neighbourhood of parcels.
  double liquidCompression() const;

 private:
  void findPairs();
  void matchShapes();
  double kernel(double r) const;

  DebrisSpec spec_;
  std::vector<Pose> poses_;
  std::vector<std::vector<int>> points_;                      // per piece
  std::vector<std::array<double, 3>> offset_, start_;         // from the piece's rest centre
  std::vector<double> inverseMass_;
  std::map<std::pair<int, int>, double> closeStart_;          // pairs that begin nearer than their radii
  struct Pair {
    int a, b;
    double distance;
  };
  struct Neighbours {
    int a, b;
    double toA, toB;                                          // share of the other in each one's density
  };
  std::vector<Pair> contacts_;
  std::vector<Neighbours> liquid_;
  std::vector<double> wall_;                                  // density a half space adds, by distance
  double reach_ = 0.0, restSum_ = 0.0, parcelMass_ = 0.0, timeS_ = 0.0;
};

}  // namespace trech::solid
