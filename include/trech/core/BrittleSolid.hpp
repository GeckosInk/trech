#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace trech::solid {

using Vec3 = std::array<double, 3>;
using Sym3 = std::array<double, 6>;  // symmetric 3x3: xx, yy, zz, xy, yz, zx (tensor components)

// A property as a function of temperature: piecewise linear between the given points and held
// constant outside them. One point is a constant. Empty means "not declared".
struct PropertyTable {
  std::vector<double> temperatureK;
  std::vector<double> value;
  bool empty() const { return value.empty(); }
  double at(double temperatureK) const;
};

// A named part of the body's boundary (outside, inside, rim ...), as triangles of it. Their winding is
// not used: outward is away from the tetrahedron behind each one.
struct SolidSurface {
  std::string name;
  std::vector<std::array<int, 3>> faces;
};

// The declared body. Units are SI. Nothing here names a material, an object or a scenario: the
// caller declares the shape, the properties (in TRECH, the values its learned models lift from the
// Geant4 material base) and the surface flaws; the method below is general-purpose mechanics.
struct BrittleSolidSpec {
  std::vector<Vec3> vertices;                 // m
  std::vector<std::array<int, 4>> tetrahedra;  // positive volume, sharing whole faces
  std::vector<SolidSurface> surfaces;
  double youngModulusPa = 0.0;
  double poissonRatio = 0.0;
  double densityKgM3 = 0.0;
  double expansionPerK = 0.0;                 // linear, constant
  PropertyTable conductivityWMK;
  PropertyTable heatCapacityJKgK;
  PropertyTable log10ViscosityPaS;            // optional: empty means elastic at every temperature
  double toughnessPaSqrtM = 0.0;              // K_IC
  std::vector<double> flawDepthM;             // per vertex, 0 = no flaw: only flawed vertices start a crack
  std::vector<double> temperatureK;           // per vertex, the stress-free start
  // Terminal crack speed as a fraction of the Rayleigh wave speed of the declared solid. Brittle
  // cracks branch instead of approaching the Rayleigh speed; measured terminal speeds are near half.
  double crackSpeedFraction = 0.5;
  // Stress intensity, over the toughness, from which a running crack may branch: beyond it the
  // vertices beside the crack's path, not only those in its plane, can be cut. Soda-lime glass was
  // measured to bifurcate at about twice its initiation value.
  double branchingRatio = 2.0;
};

// Heat exchange of one named surface with its surroundings: film * area * (ambient - T) per vertex.
struct SurfaceExchange {
  std::string surface;
  std::vector<double> filmWM2K;   // one value, or one per vertex of the body
  std::vector<double> ambientK;   // same
};

// Pressure on one named surface: the difference between its two sides, pushing into the body (a
// negative value pulls). It follows the surface as the body moves and stays on the pieces after a cut.
struct SurfacePressure {
  std::string surface;
  std::vector<double> pressurePa;  // one value, or one per vertex of the body (linear over each face)
};

// A thermoelastic, viscously relaxing, brittle solid on a tetrahedral mesh.
//
//  * heat():        implicit (backward Euler) conduction with film exchange. The heat each surface
//                   takes in equals the change of the body's heat content (to solver tolerance).
//  * relax():       Maxwell relaxation of the deviatoric stress at rate G / viscosity(T). Above the
//                   glass transition a stress vanishes in seconds, below it never does, so a body cooled
//                   unevenly through the transition keeps a residual stress. Nothing prescribes it.
//  * equilibrate(): static linear elasticity (preconditioned conjugate gradients) under the thermal
//                   and relaxed strains and the surface pressures; the body is free (no supports, no
//                   weight). What a pressure leaves unbalanced accelerates a free body, so its own
//                   inertia carries that part and the stress is the one of the accelerating body.
//  * beginFracture() / fracture(): explicit dynamics from the static state. A flawed vertex starts a
//                   crack when its largest principal stress reaches K_IC / (1.12 sqrt(pi a)). A vertex
//                   ahead of a crack is cut when that stress reaches K_IC / sqrt(2 pi R), the mean
//                   opening stress a K_IC crack tip produces over the vertex's patch of radius R, or
//                   when the stress intensity read from the crack's opening d at the distance r behind
//                   it, E' d sqrt(2 pi / r) / 8, reaches K_IC. The second one sees a crack drive through
//                   a compressed skin thinner than the mesh resolves, as in tempered glass.
//                   Cuts run along element faces, no faster than the terminal speed. A crack keeps its
//                   plane while the stress across it is within 10 % of the largest principal stress
//                   (in equal biaxial tension every direction is principal) and turns perpendicular to
//                   that stress otherwise. Above `branchingRatio` times K_IC it may branch. A cut keeps the force it carried and loses it linearly as it
//                   opens (a cohesive zone), taking exactly G_c times its area out of the motion: a
//                   crack grows only where the released elastic energy can pay for it. The cut at a
//                   flaw is open from the start: the flaw is a crack already.
//                   Surface pressures keep pushing on the moving pieces, and their work is booked.
//
// Limits, stated: linear tetrahedra; one expansion coefficient (the liquid's larger one is ignored);
// deviatoric relaxation only (no structural relaxation of volume); cracks follow the mesh, so fragment
// sizes below the element size are not resolved; a pressure does not enter the cracks it opens.
class BrittleSolid {
 public:
  // Throws std::invalid_argument on an invalid mesh, property or size.
  explicit BrittleSolid(BrittleSolidSpec spec);

  struct HeatReport {
    std::vector<double> heatInJ;  // per exchange, in call order
    double storedJ = 0.0;         // change of the body's heat content
    int iterations = 0;
  };
  HeatReport heat(double dtS, const std::vector<SurfaceExchange>& exchanges);
  // The pressures from now on, in equilibrate() and fracture(). A surface that is not named has none.
  void setPressure(const std::vector<SurfacePressure>& loads);
  // Returns the largest fraction of deviatoric stress relaxed at any vertex this step.
  double relax(double dtS);
  struct SolveReport {
    int iterations = 0;
    double residual = 0.0;  // relative to the load
    bool converged = false;
  };
  SolveReport equilibrate(double tolerance = 1e-6, int maxIterations = 4000);

  struct Failure {
    double index = 0.0;     // largest (principal stress / strength) over the flawed vertices
    int vertex = -1;
    double stressPa = 0.0;
    double strengthPa = 0.0;
  };
  Failure failure() const;
  void setFlaws(std::vector<double> depthM);  // the surface has been handled: new flaws, one per vertex

  void beginFracture();
  struct FractureReport {
    double timeS = 0.0;
    std::uint64_t steps = 0;
    int cuts = 0;               // vertices cut so far (open or still held by cohesion)
    int newCuts = 0;            // during this call
    int nucleations = 0;        // cracks started at flaws
    int fragments = 0;
    double elasticJ = 0.0, kineticJ = 0.0, initialElasticJ = 0.0;
    double crackAreaM2 = 0.0;     // fully open cracks, one side
    // Where the energy went: initialElastic + pressure = elastic + kinetic + cohesion + contact + damping.
    double pressureJ = 0.0;       // work the surface pressures did on the body since the break
    std::vector<double> sweptM3;  // per named surface: the volume it left behind while under pressure
    double surfaceEnergyJ = 0.0;  // what the toughness asks for the opened area (G_c * area), for comparison
    double cohesionJ = 0.0;       // net work the cohesion of opening cracks really took
    double contactJ = 0.0;        // lost where crack faces close on each other: they do not rebound
    double dampingJ = 0.0;        // lost to the damping of mesh-scale ringing
    double maxSpeedMS = 0.0;
    double sinceLastCutS = 0.0;
    double timeStepS = 0.0;
  };
  FractureReport fracture(double durationS);
  bool fracturing() const { return fracturing_; }

  // Current state. Vertices are the declared ones until a cut duplicates one; copies are appended.
  std::size_t vertexCount() const { return fracturing_ ? position_.size() : spec_.vertices.size(); }
  std::vector<Vec3> positions() const;
  std::vector<double> temperatures() const;
  // Largest principal stress per vertex, or the smallest (Pa, tension > 0).
  std::vector<double> principalStress(bool smallest = false) const;
  const std::vector<std::array<int, 4>>& tetrahedra() const { return tets_; }
  double stressIn(int vertex, const Vec3& direction) const;  // normal stress along a unit direction
  struct Boundary {
    std::vector<std::array<int, 3>> faces;  // outward
    std::vector<std::uint8_t> crack;        // 1 where the face was opened by a cut
  };
  Boundary boundary() const;
  std::vector<int> fragmentOfTetrahedron(int* count = nullptr) const;  // ids by first tetrahedron
  // Per tetrahedron: centre, mass and velocity, for handing fragments to a rigid-body stage.
  struct Lump {
    Vec3 centre, velocity;
    double massKg = 0.0;
  };
  std::vector<Lump> lumps() const;

  double volumeM3() const { return volume_; }
  double massKg() const { return volume_ * spec_.densityKgM3; }
  double rayleighSpeedMS() const { return rayleigh_; }
  double strengthPa(double flawDepthM) const;
  const BrittleSolidSpec& spec() const { return spec_; }

 private:
  // Cuts a vertex lies ahead of: the crack reaches it from `fromS` on.
  struct Front {
    int bond;                                 // -1: the cut left nothing to hold
    double fromS;
    Vec3 plane;                               // normal of the cut; zero beside its path (a branch)
  };
  struct Element {
    std::array<Vec3, 4> gradient;
    double volume = 0.0;
  };
  struct LoadedFace {
    int tet, face;                            // the element behind it and which of its faces
    std::size_t surface;
    Vec3 area;                                // outward, where the face stood when it last pushed
  };
  // Adds the pressure force at the corners of each loaded face, as the faces stand now (the declared
  // shape until the break).
  void addPressure(std::vector<Vec3>& force);
  std::array<int, 3> corners(const LoadedFace& face) const;
  std::array<Vec3, 3> push(const LoadedFace& face) const;  // on its corners, from its area
  void balanceByInertia(std::vector<Vec3>& force) const;
  Sym3 stressFromStrain(const Sym3& strain) const;
  Sym3 staticStrain(std::size_t e) const;
  void eigenStrain(std::vector<Sym3>& out) const;
  void nodalStaticStress(std::vector<Sym3>& out) const;
  void dynamicNodalStress(std::vector<Sym3>& out) const;
  bool cut(int vertex, const Vec3& normal, bool atFlaw, int driver, bool branches);
  void separateLoosePatches(int vertex);
  int split(int vertex, const std::vector<int>& leaving, int driver = -1);
  // Strongest stress intensity any open cut brings to the vertex, over K_IC (< 0: no cut leads here).
  double drive(int vertex, const Front*& front) const;
  std::vector<int> bondedVertex() const;
  void computeForces();

  BrittleSolidSpec spec_;
  double lambda_ = 0.0, mu_ = 0.0, volume_ = 0.0, rayleigh_ = 0.0;
  std::vector<Element> elements_;             // declared geometry
  std::vector<std::array<int, 4>> tets_;      // current connectivity
  std::vector<std::vector<int>> incident_;    // tetrahedra per vertex (current)
  std::vector<double> vertexVolume_;
  std::vector<double> temperature_;
  std::vector<Vec3> displacement_;
  std::vector<Sym3> relaxed_;                 // relaxed (stress-free) strain per vertex
  // Static stiffness, 3x3 blocks in compressed rows.
  std::vector<int> rowStart_, column_;
  std::vector<std::array<double, 9>> block_;
  std::vector<std::array<double, 9>> inverseDiagonal_;
  std::vector<std::vector<double>> surfaceArea_;  // per surface, lumped per vertex
  std::vector<std::vector<std::array<int, 2>>> surfaceFaces_;  // per surface: element, face of it
  std::vector<std::vector<double>> pressure_;     // per surface: one value or one per declared vertex
  std::vector<LoadedFace> loaded_;                // the faces under pressure; empty without a load
  std::vector<Vec3> normal_;                      // of the nearest boundary point
  std::vector<std::array<int, 3>> declaredBoundary_;  // sorted vertex triples

  // Fracture stage.
  bool fracturing_ = false;
  std::vector<Element> live_;                 // gradients of the static shape
  std::vector<Sym3> initialStress_, stress_, strain_;
  std::vector<Sym3> nodalOffset_;
  std::vector<Vec3> rest_, position_, velocity_, force_;
  std::vector<double> mass_, patchRadius_;
  std::vector<int> origin_;                   // declared vertex of each current vertex
  std::vector<std::vector<Front>> fronts_;
  std::vector<std::uint8_t> cutOnce_;
  std::vector<std::array<Vec3, 4>> cornerForce_;
  // Two copies of a cut vertex: they hold together until opened by `reach`, and never interpenetrate.
  struct Bond {
    int a, b;
    Vec3 normal;                              // from a to b
    Vec3 pull;                                // force on b when the cut was made
    double areaM2, reach, opened;             // reach: opening at which the force is gone
    double from = 0.0;                        // opening at which this bond starts to resist
    int paidBy = -1;                          // the bond whose opening pays for this one's surface
  };
  bool holds(const Bond& bond) const {
    const Bond& b = bond.paidBy < 0 ? bond : bonds_[bond.paidBy];
    return b.opened < b.reach;
  }
  double opening(const Bond& bond) const;     // along the bond's pull
  std::vector<Bond> bonds_;
  std::vector<Vec3> drag_, grip_, push_;     // damping, cohesion and pressure parts of the nodal force
  std::vector<double> swept_;                 // per named surface, m3
  double step_ = 0.0, viscous_ = 0.0, timeS_ = 0.0, lastCutS_ = 0.0, initialElastic_ = 0.0, contactJ_ = 0.0, cohesionJ_ = 0.0, dampingJ_ = 0.0, pressureJ_ = 0.0;
  std::uint64_t steps_ = 0;
  int cuts_ = 0, nucleations_ = 0;
};

// Eigenvalues (descending) and the unit eigenvector of the largest, of a symmetric 3x3 tensor.
void principal(const Sym3& s, Vec3& values, Vec3& first);

}  // namespace trech::solid
