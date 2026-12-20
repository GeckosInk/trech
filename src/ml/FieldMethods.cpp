#include "trech/ml/FieldMethods.hpp"

#include "trech/core/LatticeContinuum.hpp"
#include "trech/core/ShallowWater.hpp"
#include "trech/ml/ComputeBudget.hpp"
#include "trech/ml/DomainLearner.hpp"
#include "trech/ml/FieldEvolution.hpp"
#include "trech/ml/GenericSurrogate.hpp"
#include "trech/ml/LeastSquaresStatistics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <mutex>
#include <stdexcept>

namespace trech::ml {
namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kPi = 3.14159265358979323846;
const std::vector<std::string> kLatticeDescriptors = {"cell_peclet", "cell_reynolds", "mach", "scalar_step",
                                                      "velocity_curvature", "wall_distance"};

double overlap1(double a0, double a1, double b0, double b1) { return std::max(0.0, std::min(a1, b1) - std::max(a0, b0)); }

double nanMean(const std::vector<double>& v) {
  double s = 0; std::size_t n = 0;
  for (double x : v) if (std::isfinite(x)) { s += x; ++n; }
  return n ? s / static_cast<double>(n) : kNaN;
}

// One lattice Boltzmann realisation of the declared region (the method's state).
struct LatticeRun {
  bool available = false, failed = false;
  std::string reason;
  std::unique_ptr<lattice::Lattice> lattice;
  double dxM = 0.0, dt = 0.0, time = 0.0, velocityScale = 0.0, freeFall = 0.0;
  // Per lattice cell: (field cell, volume fraction of the lattice cell inside that field cell).
  std::vector<std::vector<std::pair<int, double>>> toField;
  std::vector<double> fieldVolume;  // per field cell: fluid lattice volume inside it (cell units)
  std::vector<double> lastField;
  nlohmann::json info;
};

// Lattice geometry of the declared region at cell size dxMm.
void geometry(const FieldRegion& region, double dxMm, std::array<int, 3>& shape,
              std::function<bool(int, int, int)>& solid, std::array<double, 3>& origin) {
  if (region.shape == "cylinder") {
    const int nxy = std::max(2, static_cast<int>(std::ceil(2 * region.radiusMm / dxMm)));
    const int nz = std::max(4, static_cast<int>(std::lround(region.lengthMm / dxMm)));
    shape = {nxy, nxy, nz};
    origin = {-region.radiusMm, -region.radiusMm, 0.0};
    const double R = region.radiusMm;
    solid = [=](int x, int y, int) { return std::hypot((x + 0.5) * dxMm - R, (y + 0.5) * dxMm - R) > R; };
  } else {
    shape = {std::max(1, static_cast<int>(std::lround(region.sizeMm[0] / dxMm))),
             std::max(1, static_cast<int>(std::lround(region.sizeMm[1] / dxMm))),
             std::max(1, static_cast<int>(std::lround(region.sizeMm[2] / dxMm)))};
    origin = {0, 0, 0};
    solid = nullptr;
  }
}

int gravityAxis(const FieldProperties& p, double& magnitude) {
  int axis = -1; magnitude = 0;
  for (int a = 0; a < 3; ++a) {
    const double g = p.bodyAccelerationM2S[static_cast<std::size_t>(a)];
    if (g == 0.0) continue;
    if (axis >= 0) return -2;  // not axis-aligned
    axis = a; magnitude = g;
  }
  return axis;
}

// Trech.Methods.Projection: each declared cell's scalar is the overlap-weighted mean.
std::vector<double> fieldOf(const FieldSystem& sys, LatticeRun& m) {
  const auto& T = m.lattice->scalarValues();
  std::vector<double> sum(sys.cells(), 0.0);
  for (std::size_t i = 0; i < m.toField.size(); ++i)
    for (const auto& [c, w] : m.toField[i]) sum[static_cast<std::size_t>(c)] += w * T[i];
  std::vector<double> out(sys.cells(), kNaN);
  for (std::size_t c = 0; c < sys.cells(); ++c) if (m.fieldVolume[c] > 0) out[c] = sys.offset + sum[c] / m.fieldVolume[c];
  return out;
}

// The Dirichlet value of a scalar link from wall cell (wx,wy,wz) of a lattice of `shape`, from
// the region's declared walls; false for an undeclared face (that link stays zero-flux).
bool wallValue(const FieldSystem& sys, const std::array<int, 3>& shape, int wx, int wy, int wz, double& value) {
  std::string face;
  if (wz < 0) face = "z-";
  else if (wz >= shape[2]) face = "z+";
  else if (sys.region.shape == "cylinder") face = "side";
  else if (wx < 0) face = "x-";
  else if (wx >= shape[0]) face = "x+";
  else if (wy < 0) face = "y-";
  else if (wy >= shape[1]) face = "y+";
  else return false;
  for (const auto& w : sys.region.walls)
    if (w.face == face) { value = w.value - sys.offset; return true; }
  return false;
}

// Build one lattice. `flow` selects convective (D3Q19 + D3Q7, Boussinesq) vs conductive numerics;
// `dirichlet` holds the region's declared walls at their boundary values (anti-bounce-back).
void buildLattice(const FieldSystem& sys, LatticeRun& m, double dxMm, bool flow, bool dirichlet = false) {
  const auto& props = sys.properties;
  const auto& opt = sys.options;
  m.dxM = dxMm * 1e-3;
  std::array<int, 3> shape{}; std::function<bool(int, int, int)> solid; std::array<double, 3> origin{};
  geometry(sys.region, dxMm, shape, solid, origin);
  const double nu = props.kinematicViscosityM2S, kappa = props.diffusivityM2S;
  if (!(kappa > 0)) { m.reason = "no positive scalar diffusivity declared"; return; }
  lattice::LatticeSpec s;
  s.shape = shape; s.solid = solid;
  if (dirichlet) {
    if (sys.region.walls.empty()) { m.reason = "no Dirichlet walls declared"; return; }
    s.dirichlet = [&sys, shape](int wx, int wy, int wz, int, int, int, double& value) {
      return wallValue(sys, shape, wx, wy, wz, value);
    };
  }
  double g = 0;
  const int axis = gravityAxis(props, g);
  if (flow) {
    if (!(nu > 0)) { m.reason = "no positive kinematic viscosity declared"; return; }
    if (axis == -2) { m.reason = "body acceleration is not axis-aligned"; return; }
    const double extent = axis >= 0 ? shape[static_cast<std::size_t>(axis)] * m.dxM : 0.0;
    m.freeFall = axis >= 0 ? std::sqrt(std::abs(g * props.expansionPerUnit) * sys.span * extent) : 0.0;
    // Trech.Methods.Timestep (formal/Trech/Methods/Timestep.lean): the viscous bound alone gives
    // tau = 2 (flow_tau_viscous) and any smaller dt keeps 1/2 < tau <= 2 (flow_tau_range); the Mach
    // bound keeps U dt/dx <= machTarget cs (mach_bound); D / ((tau - 1/2)/3) = kappa/nu whatever dt
    // (prandtl_kept). The 3 and 1/3 are D3Q19's 1/cs2 and cs2 (Trech.Methods.VelocitySets.d3q19).
    double dt = 0.5 * m.dxM * m.dxM / nu;  // tau <= 2
    if (m.freeFall > 0) dt = std::min(dt, opt.machTarget * std::sqrt(1.0 / 3.0) * m.dxM / m.freeFall);
    // Held walls: keep the D3Q7 scalar at tau- <= 1 (kappa dt/dx^2 <= 1/8; 1/4 is D3Q7's cs2).
    // The default scalar magic then gives Lambda = (tau- - 1/2)/2 <= 1/4, which keeps the
    // anti-bounce-back wall on the half-way plane, as in lattice_dirichlet; at the viscous bound
    // alone (tau- = 2.5 for Pr = 1) Lambda = 1 moves it. A smaller dt keeps every bound above.
    if (dirichlet) dt = std::min(dt, 0.125 * m.dxM * m.dxM / kappa);
    s.tau = 0.5 + 3.0 * nu * dt / (m.dxM * m.dxM);
    if (!(s.tau - 0.5 > 1e-6)) { m.reason = "lattice cannot represent this viscosity at this cell"; return; }
    s.diffusivity = kappa * dt / (m.dxM * m.dxM);
    if (axis >= 0) {
      s.buoyancyAxis = axis;
      s.buoyancyCoefficient = -props.expansionPerUnit * g * dt * dt / m.dxM;
      s.meanReference = true;  // a uniformly warming closed region carries no net body force
    }
    m.dt = dt;
  } else {
    s.flow = false;
    // Trech.Methods.Timestep.conductive_tau: 0.25 is D3Q7's cs2, so the lattice relaxes at
    // tau- = conductiveTau exactly; dt then returns kappa dt/dx^2 = D (conductive_roundtrip).
    s.diffusivity = 0.25 * (opt.conductiveTau - 0.5);
    m.dt = s.diffusivity * m.dxM * m.dxM / kappa;
  }
  if (!(s.diffusivity > 0)) { m.reason = "lattice cannot represent this diffusivity at this cell"; return; }
  // Seed-derived horizontal tilt (1e-5 of the span) breaks the lattice's mirror symmetry the
  // way any real perturbation would; deterministic per run seed.
  const double angle = 2 * kPi * static_cast<double>(opt.seed % 3600) / 3600.0;
  // Initial lattice values: volume-weighted field values of the overlapping field cells.
  lattice::Domain probe(shape, solid);
  std::vector<double> init(probe.count(), 0.0);
  m.toField.assign(probe.count(), {});
  m.fieldVolume.assign(sys.cells(), 0.0);
  for (std::size_t i = 0; i < probe.count(); ++i) {
    const double x0 = origin[0] + probe.x[i] * dxMm, y0 = origin[1] + probe.y[i] * dxMm, z0 = origin[2] + probe.z[i] * dxMm;
    double wsum = 0, vsum = 0;
    for (std::size_t c = 0; c < sys.cells(); ++c) {
      const double v = overlap1(x0, x0 + dxMm, sys.cellMin[c][0], sys.cellMax[c][0]) *
                       overlap1(y0, y0 + dxMm, sys.cellMin[c][1], sys.cellMax[c][1]) *
                       overlap1(z0, z0 + dxMm, sys.cellMin[c][2], sys.cellMax[c][2]) / (dxMm * dxMm * dxMm);
      if (v <= 0) continue;
      m.toField[i].push_back({static_cast<int>(c), v});
      m.fieldVolume[c] += v;
      wsum += v; vsum += v * (sys.initial[c] - sys.offset);
    }
    init[i] = wsum > 0 ? vsum / wsum : 0.0;
    const int horizontal[2] = {axis == 0 ? 1 : 0, axis == 2 || axis < 0 ? 1 : 2};
    const double h0 = (horizontal[0] == 0 ? probe.x[i] : probe.y[i]) + 0.5 - 0.5 * shape[static_cast<std::size_t>(horizontal[0])];
    const double h1 = (horizontal[1] == 1 ? probe.y[i] : probe.z[i]) + 0.5 - 0.5 * shape[static_cast<std::size_t>(horizontal[1])];
    init[i] += 1e-5 * sys.span * (std::cos(angle) * h0 + std::sin(angle) * h1) / std::max(1, shape[0]);
  }
  s.initialScalar = [&](int x, int y, int z) { return init[static_cast<std::size_t>(probe.at(x, y, z))]; };
  try {
    m.lattice = std::make_unique<lattice::Lattice>(s);
  } catch (const std::exception& e) {
    m.reason = std::string("lattice construction failed: ") + e.what();
    return;
  }
  m.available = true;
  m.velocityScale = m.dxM / m.dt;
  m.lastField = fieldOf(sys, m);
  m.info = {{"cell_mm", dxMm}, {"shape", shape}, {"fluid_cells", m.lattice->domain().count()}, {"dt_s", m.dt},
            {"tau", flow ? s.tau : kNaN}, {"scalar_diffusivity_lattice", s.diffusivity},
            {"free_fall_velocity_m_s", m.freeFall}, {"field_span", sys.span}};
  if (dirichlet) {
    nlohmann::json walls = nlohmann::json::object();
    for (const auto& w : sys.region.walls) walls[w.face] = w.value;
    m.info["dirichlet_walls"] = walls;
  }
}

void advanceLattice(const FieldSystem& sys, LatticeRun& m, const FieldEvolutionInput& in) {
  if (!m.available || m.failed) return;
  const auto steps = static_cast<std::uint64_t>(std::max(0.0, std::floor((in.timeS - m.time) / m.dt + 1e-9)));
  auto& rate = m.lattice->rate(); auto& target = m.lattice->target(); auto& constant = m.lattice->constant();
  for (std::size_t i = 0; i < m.toField.size(); ++i) {
    double r = 0, rt = 0, k = 0;
    for (const auto& [c, w] : m.toField[i]) {
      const auto cc = static_cast<std::size_t>(c);
      if (cc < in.rate.size() && in.rate[cc] > 0) {
        r += w * in.rate[cc] * m.dt;
        rt += w * in.rate[cc] * m.dt * ((cc < in.target.size() ? in.target[cc] : sys.offset) - sys.offset);
      }
      if (cc < in.loadPerS.size()) k += w * in.loadPerS[cc] * m.dt;
    }
    rate[i] = r; target[i] = r > 0 ? rt / r : 0.0; constant[i] = k;
  }
  // Trech.Methods.Relax: the explicit source rate * (target - value) moves a cell toward its
  // target without passing it only while the per-step fraction r = rate * dt is at most 1
  // (relaxStep_between); above 2 it diverges (relaxStep_diverges). Refuse rather than overshoot.
  for (std::size_t i = 0; i < rate.size(); ++i)
    if (!(rate[i] <= 1.0)) {
      m.failed = true;
      m.reason = "relaxation fraction rate * dt = " + std::to_string(rate[i]) +
                 " exceeds 1 (outside Trech.Methods.Relax)";
      return;
    }
  if (!steps) return;
  const std::uint64_t before = m.lattice->steps();
  if (!m.lattice->advance(steps)) {
    // Trech.Methods.Stop: the lattice holds the state after `done` completed steps and its next
    // step fails, so report when it failed rather than when this block started.
    const std::uint64_t done = m.lattice->steps() - before;
    m.failed = true;
    m.reason = "lattice diverged (nonphysical state) in step " + std::to_string(done + 1) + " of " +
               std::to_string(steps) + ", after t = " + std::to_string(m.time + static_cast<double>(done) * m.dt) + " s";
    return;
  }
  m.time += static_cast<double>(steps) * m.dt;
  m.lastField = fieldOf(sys, m);
}

// Trech.Methods.Projection: nudge by the overlap-weighted residual. Aligned cells reach the
// reference mean; a lattice cell shared across field cells can blend different residuals.
void synchronise(const FieldSystem& sys, LatticeRun& m, const std::vector<double>& reference) {
  if (!m.available || m.failed) return;
  // lastField is refreshed at build, after an advance and after any scalar correction.
  std::vector<double> residual(sys.cells(), kNaN);
  for (std::size_t c = 0; c < sys.cells(); ++c)
    if (std::isfinite(reference[c]) && std::isfinite(m.lastField[c]))
      residual[c] = reference[c] - m.lastField[c];
  std::vector<double> delta(m.toField.size(), 0.0);
  bool changed = false;
  for (std::size_t i = 0; i < m.toField.size(); ++i) {
    double w = 0, d = 0;
    for (const auto& [c, v] : m.toField[i]) {
      const double r = residual[static_cast<std::size_t>(c)];
      if (std::isnan(r)) continue;
      w += v; d += v * r;
    }
    if (w > 0) delta[i] = d / w;
    changed |= delta[i] != 0.0;
  }
  if (!changed) return;
  m.lattice->addScalar(delta);
  m.lastField = fieldOf(sys, m);
}

// Lattice Boltzmann method: convective (with a coarser twin for self-consistency evidence and
// lattice-local descriptors; both hold the region's declared walls when any are declared) or
// conductive (scalar only), the latter zero-flux (lattice_conductive) or with the region's
// declared Dirichlet walls (lattice_dirichlet).
class LatticeFieldMethod final : public FieldMethod {
 public:
  LatticeFieldMethod(std::string name, bool flow, bool dirichlet = false)
      : FieldMethod(std::move(name)), flow_(flow), dirichlet_(dirichlet) {}

  std::string build(const FieldSystem& sys, const FieldEvolutionInput& first) override {
    sys_ = &sys;
    // The declared initial state is at the first observation, even on a shifted clock.
    main_.time = twin_.time = first.timeS;
    // The convective lattice and its twin hold the region's declared walls whenever there are
    // any (a heated floor drives convection); without walls every face stays zero-flux.
    const bool walls = dirichlet_ || (flow_ && !sys.region.walls.empty());
    buildLattice(sys, main_, sys.options.cellMm, flow_, walls);
    if (!main_.available) return main_.reason;
    if (flow_) buildLattice(sys, twin_, sys.options.cellMm * sys.options.twinRatio, true, walls);
    descriptors_.assign(sys.cells() * descriptorNames().size(), 0.0);
    return {};
  }

  void advance(const FieldCall& call) override {
    advanceLattice(*sys_, main_, call.input);
    advanceLattice(*sys_, twin_, call.input);
    if (main_.failed && !failed()) fail(main_.reason);
    if (flow_ && !main_.failed) {
      computeDescriptors();
      consistency_ = selfConsistency();
    } else {
      consistency_ = nullptr;
    }
  }

  std::vector<double> prediction() const override { return main_.lastField; }

  void observe(const FieldCall&, const std::vector<double>& reference) override {
    synchronise(*sys_, main_, reference);
    synchronise(*sys_, twin_, reference);
  }

  std::vector<std::string> descriptorNames() const override { return flow_ ? kLatticeDescriptors : std::vector<std::string>{}; }
  std::vector<double> descriptors() const override { return descriptors_; }

  nlohmann::json report() const override {
    nlohmann::json m = {{"family", "lattice"}, {"failed", main_.failed}, {"reason", main_.reason}, {"time_s", main_.time},
                        {"steps", main_.lattice->steps()}, {"max_mach", main_.lattice->maxMach()}};
    if (!main_.failed && main_.lattice->hasFlow()) {
      const auto& L = *main_.lattice;
      double e = 0;
      for (std::size_t i = 0; i < L.domain().count(); ++i) e += L.ux()[i] * L.ux()[i] + L.uy()[i] * L.uy()[i] + L.uz()[i] * L.uz()[i];
      m["rms_speed_m_s"] = std::sqrt(e / static_cast<double>(L.domain().count())) * main_.velocityScale;
      m["staggered_fraction"] = lattice::staggeredFraction(L.domain(), L.ux(), L.uy(), L.uz());
    }
    if (flow_) m["self_consistency"] = consistency_;
    return m;
  }

  nlohmann::json summary() const override {
    nlohmann::json m = {{"family", "lattice"}, {"failed", main_.failed}, {"reason", main_.reason}, {"lattice", main_.info},
                        {"steps", main_.lattice->steps()},
                        {"cell_steps", static_cast<double>(main_.lattice->steps()) * static_cast<double>(main_.lattice->domain().count())}};
    if (flow_) {
      m["twin"] = {{"available", twin_.available}, {"failed", twin_.failed}, {"reason", twin_.reason}, {"lattice", twin_.info}};
      m["self_consistency_series"] = series_;
    }
    return m;
  }

 private:
  void computeDescriptors() {
    const auto d = lattice::localDescriptors(*main_.lattice, std::max(1e-300, sys_->span));
    const std::vector<double>* cols[6] = {&d.cellPeclet, &d.cellReynolds, &d.mach, &d.scalarStep, &d.velocityCurvature, &d.wallDistance};
    const std::size_t F = kLatticeDescriptors.size(), C = sys_->cells();
    std::vector<double> out(C * F, 0.0), wsum(C, 0.0);
    for (std::size_t i = 0; i < main_.toField.size(); ++i)
      for (const auto& [c, w] : main_.toField[i]) {
        const auto cc = static_cast<std::size_t>(c);
        wsum[cc] += w;
        for (std::size_t f = 0; f < F; ++f) out[cc * F + f] += w * (*cols[f])[i];
      }
    for (std::size_t c = 0; c < C; ++c)
      for (std::size_t f = 0; f < F; ++f) out[c * F + f] = wsum[c] > 0 ? out[c * F + f] / wsum[c] : 0.0;
    descriptors_ = std::move(out);  // a failed lattice keeps its last valid descriptors
  }

  // Self-consistency against the coarser twin (rows = main lattice cells), learned prequentially.
  nlohmann::json selfConsistency() {
    if (!twin_.available || twin_.failed) return nullptr;
    auto& main = *main_.lattice;
    auto& tw = *twin_.lattice;
    const auto& T = main.scalarValues();
    const std::vector<double> Tw = tw.scalarValues();
    const auto& dom = main.domain();
    const std::size_t F = dom.count();
    double rms = 0;
    for (std::size_t i = 0; i < F; ++i) rms += main.ux()[i] * main.ux()[i] + main.uy()[i] * main.uy()[i] + main.uz()[i] * main.uz()[i];
    rms = std::sqrt(rms / static_cast<double>(F)) * main_.velocityScale;
    const double ratio = twin_.dxM / main_.dxM;
    const auto d = lattice::localDescriptors(main, std::max(1e-300, sys_->span));
    const std::vector<double>* cols[6] = {&d.cellPeclet, &d.cellReynolds, &d.mach, &d.scalarStep, &d.velocityCurvature, &d.wallDistance};
    DomainLearnerBatch batch;
    batch.time = main_.time;
    std::vector<double> observedT, observedU;
    for (std::size_t i = 0; i < F; ++i) {
      const double x = (dom.x[i] + 0.5) / ratio - 0.5, y = (dom.y[i] + 0.5) / ratio - 0.5, z = (dom.z[i] + 0.5) / ratio - 0.5;
      double tt = 0, ux = 0, uy = 0, uz = 0;
      if (!lattice::sample(tw.domain(), Tw, x, y, z, tt)) continue;
      lattice::sample(tw.domain(), tw.ux(), x, y, z, ux);
      lattice::sample(tw.domain(), tw.uy(), x, y, z, uy);
      lattice::sample(tw.domain(), tw.uz(), x, y, z, uz);
      const double eT = std::abs(T[i] - tt) / sys_->span;
      const double eU = std::hypot(main.ux()[i] * main_.velocityScale - ux * twin_.velocityScale,
                                   main.uy()[i] * main_.velocityScale - uy * twin_.velocityScale,
                                   main.uz()[i] * main_.velocityScale - uz * twin_.velocityScale) / (rms + 1e-12);
      for (const auto* col : cols) batch.features.push_back((*col)[i]);
      batch.targets.push_back(eT); batch.targets.push_back(eU);
      observedT.push_back(eT); observedU.push_back(eU);
    }
    batch.count = observedT.size();
    if (!batch.count) return nullptr;
    if (!learner_) {
      DomainLearnerOptions o;
      o.features = kLatticeDescriptors; o.targets = {"twin_scalar_error", "twin_velocity_error"};
      o.seed = sys_->options.seed; o.minElements = 64;
      o.budget = hostComputeBudget(); o.capacity = learnerCapacity(o.budget, kLatticeDescriptors.size(), 2);
      learner_ = std::make_unique<DomainLearner>(o);
    }
    const auto r = learner_->update(batch);
    std::vector<double> pT, pU;
    for (std::size_t i = 0; i < batch.count; ++i) { pT.push_back(r.predictions[2 * i]); pU.push_back(r.predictions[2 * i + 1]); }
    nlohmann::json out = {{"call", r.call}, {"rows", batch.count}, {"domains", r.domains.size()},
                          {"predicted_mean", {{"twin_scalar_error", nanMean(pT)}, {"twin_velocity_error", nanMean(pU)}}},
                          {"observed_mean", {{"twin_scalar_error", nanMean(observedT)}, {"twin_velocity_error", nanMean(observedU)}}},
                          {"routed_rmse", r.routedRmse}, {"pooled_rmse", r.pooledRmse}};
    series_.push_back({{"time_s", main_.time}, {"predicted_mean", out["predicted_mean"]}, {"observed_mean", out["observed_mean"]}});
    return out;
  }

  bool flow_, dirichlet_;
  const FieldSystem* sys_ = nullptr;
  LatticeRun main_, twin_;
  std::vector<double> descriptors_;
  std::unique_ptr<DomainLearner> learner_;
  nlohmann::json consistency_ = nullptr;
  nlohmann::json series_ = nlohmann::json::array();
};

// Shallow-water lattice Boltzmann for a declared free-surface height (properties.quantity
// "free_surface_height"): a D2Q9 lattice over the region's horizontal extent
// (trech/core/ShallowWater.hpp) carries each column's depth and depth-averaged velocity under the
// declared gravity (body acceleration z), horizontal acceleration (x, y) and kinematic viscosity.
// The velocity is the method's own state: it is never observed, starts at rest and is kept when
// the depth is nudged to a reference, so the method can carry a wave between calls where a
// first-order operator over the observed heights cannot. Box faces are free-slip walls
// (specular); a cylinder's side is a no-slip staircase (bounce-back). The bed is flat (the region's
// z- face). Dispersion is absent (long-wave limit, valid for k h << 1) and a column that runs dry
// fails the method (no wetting and drying).
constexpr double kShallowTauFloor = 0.501;  // BGK floor near the tau -> 1/2 limit (water at mm cells)
const std::vector<std::string> kShallowDescriptors = {"froude", "surface_slope"};

class ShallowWaterFieldMethod final : public FieldMethod {
 public:
  ShallowWaterFieldMethod() : FieldMethod("lattice_shallow_water") {}

  std::string build(const FieldSystem& sys, const FieldEvolutionInput& first) override {
    sys_ = &sys;
    const auto& p = sys.properties;
    if (p.quantity != "free_surface_height")
      return "the field is not declared as a free-surface height (properties.quantity is '" + p.quantity + "')";
    if (!sys.region.walls.empty()) return "declared boundary values (boundary.walls) are not represented on a free surface";
    const double g = -p.bodyAccelerationM2S[2];
    if (!(g > 0)) return "no downward body acceleration declared (body_acceleration_m_s2 z < 0)";
    if (!(p.kinematicViscosityM2S >= 0)) return "a negative kinematic viscosity was declared";
    const std::size_t C = sys.cells();
    for (std::size_t i = 0; i < C; ++i) {
      if (!(sys.initial[i] > 0)) return "a free-surface height must be positive (a dry column is not represented)";
      for (std::size_t j = i + 1; j < C; ++j) {
        const double a = overlap1(sys.cellMin[i][0], sys.cellMax[i][0], sys.cellMin[j][0], sys.cellMax[j][0]) *
                         overlap1(sys.cellMin[i][1], sys.cellMax[i][1], sys.cellMin[j][1], sys.cellMax[j][1]);
        if (a > 1e-9 * (sys.cellMax[i][0] - sys.cellMin[i][0]) * (sys.cellMax[i][1] - sys.cellMin[i][1]))
          return "declared cells " + std::to_string(i) + " and " + std::to_string(j) +
                 " share a column: a free-surface height needs one cell per column";
      }
    }
    dxMm_ = sys.options.cellMm;
    lattice::ShallowWaterSpec s;
    std::array<double, 2> origin{0, 0};
    if (sys.region.shape == "cylinder") {
      const double R = sys.region.radiusMm, dx = dxMm_;
      s.nx = s.ny = std::max(2, static_cast<int>(std::ceil(2 * R / dx)));
      origin = {-R, -R};
      s.solid = [=](int x, int y) { return std::hypot((x + 0.5) * dx - R, (y + 0.5) * dx - R) > R; };
      walls_ = "no_slip_staircase";
    } else {
      s.nx = std::max(1, static_cast<int>(std::lround(sys.region.sizeMm[0] / dxMm_)));
      s.ny = std::max(1, static_cast<int>(std::lround(sys.region.sizeMm[1] / dxMm_)));
      s.freeSlipBox = true;
      walls_ = "free_slip";
    }
    // Time step from the fastest long wave: sqrt(g h) dt / dx = waveCourant at the highest declared
    // level (initial heights and exchange targets). In lattice units g h is waveCourant^2, so the
    // option bound waveCourant <= 1 keeps every resting population non-negative there
    // (Trech.Methods.ShallowWater.rest_nonneg needs g h <= 6/5).
    double hMax = 0;
    for (std::size_t c = 0; c < C; ++c) {
      hMax = std::max(hMax, sys.initial[c]);
      if (c < first.rate.size() && first.rate[c] > 0 && c < first.target.size()) hMax = std::max(hMax, first.target[c]);
    }
    const double dxM = dxMm_ * 1e-3;
    dtMax_ = sys.options.waveCourant * dxM / std::sqrt(g * hMax * 1e-3);
    dt_ = dtMax_;
    setStep(s, dt_);
    const double tauDeclared = 0.5 + 3.0 * p.kinematicViscosityM2S * dt_ / (dxM * dxM);
    // Node -> (field cell, horizontal overlap fraction of the node).
    lattice::ShallowWaterSpec probe = s;
    probe.initialDepth = [](int, int) { return 1.0; };
    lattice::ShallowWater shape(probe);
    toField_.assign(shape.count(), {});
    fieldArea_.assign(C, 0.0);
    std::vector<double> depth(shape.count(), 0.0);
    std::size_t uncovered = 0;
    for (std::size_t n = 0; n < shape.count(); ++n) {
      const double x0 = origin[0] + shape.x()[n] * dxMm_, y0 = origin[1] + shape.y()[n] * dxMm_;
      double w = 0, v = 0;
      for (std::size_t c = 0; c < C; ++c) {
        const double a = overlap1(x0, x0 + dxMm_, sys.cellMin[c][0], sys.cellMax[c][0]) *
                         overlap1(y0, y0 + dxMm_, sys.cellMin[c][1], sys.cellMax[c][1]) / (dxMm_ * dxMm_);
        if (a <= 0) continue;
        toField_[n].push_back({static_cast<int>(c), a});
        fieldArea_[c] += a;
        w += a; v += a * sys.initial[c];
      }
      // A node no declared cell covers starts at the mean declared height and is never graded.
      if (w > 0) depth[n] = v / w;
      else { depth[n] = sys.offset; ++uncovered; }
    }
    s.initialDepth = [&](int x, int y) { return depth[static_cast<std::size_t>(shape.at(x, y))] / dxMm_; };
    try {
      lattice_ = std::make_unique<lattice::ShallowWater>(s);
    } catch (const std::exception& e) {
      return std::string("shallow-water lattice construction failed: ") + e.what();
    }
    volume0_ = lattice_->volume();
    time_ = first.timeS;  // the declared heights are the state at the first call's time
    lastField_ = fieldOf();
    descriptors_.assign(C * kShallowDescriptors.size(), 0.0);
    computeDescriptors();
    const double nuLattice = (s.tau - 0.5) * dxM * dxM / (3.0 * dt_);
    info_ = {{"cell_mm", dxMm_}, {"shape", {s.nx, s.ny}}, {"wet_nodes", lattice_->count()},
             {"uncovered_nodes", uncovered}, {"dt_max_s", dtMax_}, {"tau", s.tau}, {"tau_floor", kShallowTauFloor},
             {"tau_floor_applied", tauDeclared < kShallowTauFloor},
             {"lattice_viscosity_m2_s", nuLattice}, {"declared_viscosity_m2_s", p.kinematicViscosityM2S},
             {"gravity_m_s2", g}, {"horizontal_acceleration_m_s2", {p.bodyAccelerationM2S[0], p.bodyAccelerationM2S[1]}},
             {"wave_celerity_m_s", std::sqrt(g * hMax * 1e-3)}, {"wave_courant", sys.options.waveCourant},
             {"side_walls", walls_}, {"bed", "flat (region z-)"},
             // Chapman-Enskog of this equilibrium: a compressive wave of depth h sees a longitudinal
             // viscosity 3 (1 - g h dt^2/dx^2) times the shear viscosity (test_shallow_water case 4).
             {"longitudinal_viscosity_factor", 3.0 * (1.0 - sys.options.waveCourant * sys.options.waveCourant)}};
    return {};
  }

  void advance(const FieldCall& call) override {
    if (failed()) return;
    const auto& in = call.input;
    // Land exactly on the call time: the fewest steps of at most dtMax that span the interval, the
    // lattice rescaled when that step differs from the current one (uniform calls rescale once).
    const double interval = in.timeS - time_;
    if (!(interval > 0)) return;
    const auto steps = static_cast<std::uint64_t>(std::max(1.0, std::ceil(interval / dtMax_ - 1e-9)));
    const double dt = interval / static_cast<double>(steps);
    if (std::abs(dt - dt_) > 1e-12 * dt_) {
      lattice::ShallowWaterSpec next = lattice_->spec();
      setStep(next, dt);
      lattice_->rescaleTime(dt / dt_, next.gravity, next.tau, next.acceleration);
      dt_ = dt;
      ++rescales_;
    }
    auto& rate = lattice_->rate(); auto& target = lattice_->target(); auto& constant = lattice_->constant();
    for (std::size_t n = 0; n < toField_.size(); ++n) {
      double r = 0, rt = 0, k = 0;
      for (const auto& [c, w] : toField_[n]) {
        const auto cc = static_cast<std::size_t>(c);
        if (cc < in.rate.size() && in.rate[cc] > 0) {
          r += w * in.rate[cc] * dt_;
          rt += w * in.rate[cc] * dt_ * (cc < in.target.size() ? in.target[cc] : sys_->offset) / dxMm_;
        }
        if (cc < in.loadPerS.size()) k += w * in.loadPerS[cc] * dt_ / dxMm_;
      }
      // Trech.Methods.Relax: refuse a per-step fraction above 1 rather than overshoot.
      if (!(r <= 1.0)) {
        fail("relaxation fraction rate * dt = " + std::to_string(r) + " exceeds 1 (outside Trech.Methods.Relax)");
        return;
      }
      rate[n] = r; target[n] = r > 0 ? rt / r : 0.0; constant[n] = k;
    }
    const std::uint64_t before = lattice_->steps();
    if (!lattice_->advance(steps)) {
      const std::uint64_t done = lattice_->steps() - before;
      fail("a column ran dry or the lattice diverged in step " + std::to_string(done + 1) + " of " +
           std::to_string(steps) + ", after t = " + std::to_string(time_ + static_cast<double>(done) * dt_) +
           " s (wetting and drying are not represented)");
      return;
    }
    time_ = in.timeS;
    lastField_ = fieldOf();
    computeDescriptors();
  }

  std::vector<double> prediction() const override { return lastField_; }

  // Nudge each column's depth by the overlap-weighted residual, keeping its velocity.
  void observe(const FieldCall&, const std::vector<double>& reference) override {
    if (failed()) return;
    std::vector<double> delta(toField_.size(), 0.0);
    bool changed = false;
    for (std::size_t n = 0; n < toField_.size(); ++n) {
      double w = 0, d = 0;
      for (const auto& [c, a] : toField_[n]) {
        const auto cc = static_cast<std::size_t>(c);
        if (!std::isfinite(reference[cc]) || !std::isfinite(lastField_[cc])) continue;
        w += a; d += a * (reference[cc] - lastField_[cc]);
      }
      if (w > 0) delta[n] = d / w / dxMm_;
      changed |= delta[n] != 0.0;
    }
    if (!changed) return;
    // A nudge that would empty a column is a reference the method cannot follow (no drying).
    for (std::size_t n = 0; n < delta.size(); ++n)
      if (!(lattice_->depth()[n] + delta[n] > 0)) { fail("a reference dried a column (wetting and drying are not represented)"); return; }
    lattice_->nudgeDepth(delta);
    lastField_ = fieldOf();
    computeDescriptors();
  }

  std::vector<std::string> descriptorNames() const override { return kShallowDescriptors; }
  std::vector<double> descriptors() const override { return descriptors_; }

  nlohmann::json report() const override {
    const double scale = dxMm_ * 1e-3 / dt_;
    double e = 0;
    for (std::size_t n = 0; n < lattice_->count(); ++n)
      e += lattice_->ux()[n] * lattice_->ux()[n] + lattice_->uy()[n] * lattice_->uy()[n];
    return {{"family", "lattice"}, {"failed", failed()}, {"reason", failure()}, {"time_s", time_},
            {"steps", lattice_->steps()}, {"dt_s", dt_}, {"max_froude", maxFroude_},
            {"rms_speed_m_s", std::sqrt(e / static_cast<double>(lattice_->count())) * scale},
            {"volume_change", lattice_->volume() / volume0_ - 1.0}};
  }

  nlohmann::json summary() const override {
    return {{"family", "lattice"}, {"failed", failed()}, {"reason", failure()}, {"lattice", info_},
            {"steps", lattice_->steps()},
            {"cell_steps", static_cast<double>(lattice_->steps()) * static_cast<double>(lattice_->count())},
            {"time_step_rescales", rescales_}, {"max_froude", maxFroude_}};
  }

 private:
  // The lattice parameters of time step dt: gravity and acceleration in lattice units, tau from
  // the declared viscosity with the BGK floor.
  void setStep(lattice::ShallowWaterSpec& s, double dt) const {
    const auto& p = sys_->properties;
    const double dxM = dxMm_ * 1e-3;
    s.gravity = -p.bodyAccelerationM2S[2] * dt * dt / dxM;
    s.acceleration = {p.bodyAccelerationM2S[0] * dt * dt / dxM, p.bodyAccelerationM2S[1] * dt * dt / dxM};
    s.tau = std::max(0.5 + 3.0 * p.kinematicViscosityM2S * dt / (dxM * dxM), kShallowTauFloor);
  }

  // Trech.Methods.Projection: each declared cell's height is the overlap-weighted mean (mm).
  std::vector<double> fieldOf() const {
    const auto& h = lattice_->depth();
    std::vector<double> sum(sys_->cells(), 0.0);
    for (std::size_t n = 0; n < toField_.size(); ++n)
      for (const auto& [c, a] : toField_[n]) sum[static_cast<std::size_t>(c)] += a * h[n];
    std::vector<double> out(sys_->cells(), kNaN);
    for (std::size_t c = 0; c < sys_->cells(); ++c)
      if (fieldArea_[c] > 0) out[c] = sum[c] / fieldArea_[c] * dxMm_;
    return out;
  }

  // Per cell: Froude number |u| / sqrt(g h) and surface slope |grad h| (overlap-weighted).
  void computeDescriptors() {
    const auto& L = *lattice_;
    const double g = L.spec().gravity;
    const std::size_t C = sys_->cells(), F = kShallowDescriptors.size();
    std::vector<double> out(C * F, 0.0), wsum(C, 0.0);
    double maxFr = 0;
    for (std::size_t n = 0; n < L.count(); ++n) {
      const double h = L.depth()[n];
      const double fr = std::hypot(L.ux()[n], L.uy()[n]) / std::sqrt(g * std::max(h, 1e-300));
      maxFr = std::max(maxFr, fr);
      double grad[2] = {0, 0};
      for (int axis = 0; axis < 2; ++axis) {
        const int x = L.x()[n], y = L.y()[n];
        const int lo = axis ? L.at(x, y - 1) : L.at(x - 1, y), hi = axis ? L.at(x, y + 1) : L.at(x + 1, y);
        if (lo >= 0 && hi >= 0) grad[axis] = 0.5 * (L.depth()[static_cast<std::size_t>(hi)] - L.depth()[static_cast<std::size_t>(lo)]);
        else if (hi >= 0) grad[axis] = L.depth()[static_cast<std::size_t>(hi)] - h;
        else if (lo >= 0) grad[axis] = h - L.depth()[static_cast<std::size_t>(lo)];
      }
      const double slope = std::hypot(grad[0], grad[1]);
      for (const auto& [c, a] : toField_[n]) {
        const auto cc = static_cast<std::size_t>(c);
        wsum[cc] += a;
        out[cc * F] += a * fr;
        out[cc * F + 1] += a * slope;
      }
    }
    for (std::size_t c = 0; c < C; ++c)
      for (std::size_t f = 0; f < F; ++f) out[c * F + f] = wsum[c] > 0 ? out[c * F + f] / wsum[c] : 0.0;
    descriptors_ = std::move(out);
    maxFroude_ = std::max(maxFroude_, maxFr);
  }

  const FieldSystem* sys_ = nullptr;
  std::unique_ptr<lattice::ShallowWater> lattice_;
  double dxMm_ = 0, dt_ = 0, dtMax_ = 0, time_ = 0, volume0_ = 1, maxFroude_ = 0;
  std::uint64_t rescales_ = 0;
  std::string walls_;
  std::vector<std::vector<std::pair<int, double>>> toField_;
  std::vector<double> fieldArea_, lastField_, descriptors_;
  nlohmann::json info_;
};

// The last observed state (the reference after a graded call): the baseline every method must beat.
class PersistenceMethod final : public FieldMethod {
 public:
  PersistenceMethod() : FieldMethod("persistence") {}
  std::string build(const FieldSystem&, const FieldEvolutionInput&) override { return {}; }
  void advance(const FieldCall& call) override { field_ = call.state; }
  std::vector<double> prediction() const override { return field_; }
  nlohmann::json report() const override { return {{"family", "baseline"}}; }
  nlohmann::json summary() const override { return {{"family", "baseline"}}; }

 private:
  std::vector<double> field_;
};

// A learned local operator: a DomainLearner over the method-independent call context
// (diffusive, exchange and load drives, recent change, level, exposure) learns the per-interval
// increment of each cell from the observed transitions, online and prequentially. Before it
// has a law for a cell it predicts persistence there (reported as `law_share`); far outside the
// support of its law (remoteness > 1) it abstains for that cell (`abstained_share`). It also
// abstains where the row's leverage under its domain's own fit exceeds 1
// (`leverage_abstained_share`): the law would extrapolate along a direction no training row
// pins down, which the box and support tests cannot see (a drive one heating-front row carried).
// It learns from the call's reference, so on a teacher reference it distils the teacher.
class LearnedOperatorMethod final : public FieldMethod {
 public:
  LearnedOperatorMethod() : FieldMethod("learned_operator") {}

  std::string build(const FieldSystem& sys, const FieldEvolutionInput&) override {
    sys_ = &sys;
    DomainLearnerOptions o;
    o.features = sys.contextNames; o.targets = {"increment"};
    // A local operator law is a function of the context, not of time: no time-trend bias shift.
    o.tendencyPredictor = false;
    o.seed = sys.options.seed; o.minElements = sys.options.minElements;
    o.budget = hostComputeBudget(); o.capacity = learnerCapacity(o.budget, o.features.size(), 1);
    // The drives are increments over the interval: an affine law per domain represents linear
    // transport and exchange exactly, and nonlinearity enters through domain splits. A full
    // quadratic basis extrapolates wildly where the joint support is sparse.
    o.capacity.basisDegree = 1;
    learner_ = std::make_unique<DomainLearner>(o);
    remoteness_.assign(sys.cells(), 10.0);
    return {};
  }

  // Its own remoteness from the learned support (capped at 10) is context for the arbitration.
  std::vector<std::string> descriptorNames() const override { return {"remoteness"}; }
  std::vector<double> descriptors() const override { return remoteness_; }

  void advance(const FieldCall& call) override {
    const std::size_t C = sys_->cells();
    start_ = call.state;
    context_ = call.context;
    std::vector<double> remoteness, leverage;
    const auto increment = learner_->predict(context_, C, call.input.timeS, &remoteness, nullptr, &leverage);
    field_.assign(C, kNaN);
    lawCells_ = abstained_ = leverageAbstained_ = 0;
    calls_ += 1;
    for (std::size_t c = 0; c < C; ++c) {
      const bool law = std::isfinite(increment[c]);
      lawCells_ += law ? 1 : 0;
      // A leverage above 1 is as remote as a row half a span past the box.
      const double lev = std::isfinite(leverage[c]) ? leverage[c] : 0.0;
      const double remote = std::isfinite(remoteness[c]) ? std::max(remoteness[c], lev) : remoteness[c];
      remoteness_[c] = std::isfinite(remote) ? std::min(remote, 10.0) : 10.0;
      // Far outside the support of its law the operator does not predict: it abstains there
      // and is no candidate for that cell. Before any law it predicts persistence.
      if (law && remote > 1.0) {
        ++abstained_;
        if (!(remoteness[c] > 1.0)) ++leverageAbstained_;
        continue;
      }
      field_[c] = start_[c] + (law ? sys_->span * increment[c] : 0.0);
    }
    abstainedTotal_ += abstained_;
    leverageAbstainedTotal_ += leverageAbstained_;
    time_ = call.input.timeS;
  }

  std::vector<double> prediction() const override { return field_; }

  nlohmann::json exportState(bool includeRows) const override {
    return {{"format", "trech_learned_operator_v1"}, {"learner", learner_->exportState(includeRows, /*includeLeverage=*/true)}};
  }

  void restoreState(const nlohmann::json& state, bool frozen) override {
    if (!state.is_object() || state.value("format", "") != "trech_learned_operator_v1")
      throw std::invalid_argument("learned_operator state: expected format trech_learned_operator_v1");
    auto learner = std::make_unique<DomainLearner>(DomainLearner::fromState(state.at("learner"), frozen));
    if (learner->options().features != sys_->contextNames)
      throw std::invalid_argument("learned_operator state: its context features differ from this system's");
    learner_ = std::move(learner);
    frozen_ = frozen;
  }

  void observe(const FieldCall&, const std::vector<double>& reference) override {
    if (frozen_) return;  // deployed: predicts from what it learned, learns nothing
    DomainLearnerBatch batch;
    batch.time = time_;
    const std::size_t C = sys_->cells(), F = sys_->contextNames.size();
    for (std::size_t c = 0; c < C; ++c) {
      if (!std::isfinite(reference[c]) || !std::isfinite(start_[c])) continue;
      batch.features.insert(batch.features.end(), context_.begin() + static_cast<std::ptrdiff_t>(c * F),
                            context_.begin() + static_cast<std::ptrdiff_t>((c + 1) * F));
      batch.targets.push_back((reference[c] - start_[c]) / sys_->span);
      ++batch.count;
    }
    if (!batch.count) return;
    const auto r = learner_->update(batch);
    domains_ = r.domains.size();
    lastRmse_ = r.routedRmse.empty() ? kNaN : r.routedRmse[0] * sys_->span;
  }

  nlohmann::json report() const override {
    const double C = static_cast<double>(sys_->cells());
    return {{"family", "learned"}, {"law_share", C > 0 ? static_cast<double>(lawCells_) / C : 0.0},
            {"abstained_share", C > 0 ? static_cast<double>(abstained_) / C : 0.0},
            {"leverage_abstained_share", C > 0 ? static_cast<double>(leverageAbstained_) / C : 0.0},
            {"domains", domains_}, {"increment_rmse", lastRmse_}};
  }
  nlohmann::json summary() const override {
    const double cellCalls = static_cast<double>(sys_->cells()) * static_cast<double>(calls_);
    nlohmann::json out = {{"family", "learned"}, {"learner_calls", learner_->calls()}, {"domains", domains_},
            {"abstained_share", cellCalls > 0 ? static_cast<double>(abstainedTotal_) / cellCalls : 0.0},
            {"leverage_abstained_share", cellCalls > 0 ? static_cast<double>(leverageAbstainedTotal_) / cellCalls : 0.0},
            {"features", sys_->contextNames}, {"target", "increment over the call interval / field span"}};
    if (frozen_) out["frozen"] = true;
    return out;
  }

 private:
  const FieldSystem* sys_ = nullptr;
  std::unique_ptr<DomainLearner> learner_;
  std::vector<double> start_, context_, field_, remoteness_;
  double time_ = 0.0, lastRmse_ = kNaN;
  std::size_t lawCells_ = 0, domains_ = 0, abstained_ = 0, abstainedTotal_ = 0, calls_ = 0;
  std::size_t leverageAbstained_ = 0, leverageAbstainedTotal_ = 0;
  bool frozen_ = false;
};

// Order-free (set) operator over each cell's face neighbours, learned from observed transitions.
// Encoder: a fixed basis of pair functions a_k(u_i, u_j) of two values in span units, each
// antisymmetric (a_k(u_i, u_j) = -a_k(u_j, u_i)), sum-pooled over the cell's neighbour set with
// the face conductances G_ij and scaled by interval / V_i. A declared wall the cell touches is a
// member of its set too, at the wall's value, with conductance face area / half the cell's
// thickness. On a cell with a declared exchange rate r the pooled terms are scaled by
// phi(r * interval) = (1 - e^(-r interval)) / (r interval), the exact one-step response of a
// relaxing cell to a constant transport (an exponential integrator), so the exchange damps the
// transport it competes with. Readout: one linear law over the pooled terms and the call's
// exchange and load drives, shared by every cell and fitted online by ridge regression on
// cumulative (unforgotten) sufficient statistics. The linear terms (difference, exchange, load)
// are always in the law; each nonlinear pair term enters only while the BIC gate of the domain
// learner accepts it (Trech.Methods.LeastSquares.bicGate_iff), so a law fitted on a nearly
// uniform field stays linear. Learning the drive weights lets the operator correct a declared
// exchange that does not describe the observed field. Because the readout is shared, the flux
// a cell receives from a neighbour is exactly the flux that neighbour loses (where neither
// relaxes; phi scales each side otherwise), so the pair part keeps the volume-weighted total
// (Trech.Methods.NeighbourSet.pooled_flux_total_zero) and only walls, exchanges and loads change
// it. A prediction never leaves the range of the field, its exchange targets and its walls
// before the load is added: the maximum principle of transport with relaxation sources, which a
// one-step law over a long interval can otherwise break on a steep front (`bounded_share`).
// Its first weight is an effective diffusivity in mm^2/s and the next two its dependence on the
// pair's mean level: the operator infers transport from the observed field rather than from the
// declared property. It learns from the call's reference, so on a teacher reference it distils
// the teacher. Before a law exists, or far outside the range of the rows it was fitted on
// (remoteness > 1), it abstains for the cell.
const std::vector<std::string> kPairBasis = {"difference", "difference_x_level", "difference_x_level_sq",
                                             "difference_x_abs_difference"};
const std::vector<std::string> kSetDrives = {"exchange_drive", "load_drive"};

class NeighbourSetMethod final : public FieldMethod {
 public:
  NeighbourSetMethod() : FieldMethod("neighbour_set_operator") {}

  static std::vector<std::string> featureNames() {
    auto out = kPairBasis;
    out.insert(out.end(), kSetDrives.begin(), kSetDrives.end());
    return out;
  }

  std::string build(const FieldSystem& sys, const FieldEvolutionInput&) override {
    sys_ = &sys;
    std::size_t links = 0;
    for (const auto& l : sys.links) links += l.size();
    for (const auto& name : kSetDrives) {
      const auto it = std::find(sys.contextNames.begin(), sys.contextNames.end(), name);
      if (it == sys.contextNames.end()) return "the call context has no " + name;
      driveColumn_.push_back(static_cast<std::size_t>(it - sys.contextNames.begin()));
    }
    buildWalls();
    std::size_t wallLinks = 0;
    for (const auto& w : walls_) wallLinks += w.size();
    if (!links && !wallLinks)
      return "no two declared cells share a face and none touches a declared wall (an empty neighbour set everywhere)";
    const std::size_t P = featureNames().size();
    gram_.assign(P * P, 0.0); moment_.assign(P, 0.0); weights_.assign(P, 0.0); active_.assign(P, false);
    lo_.assign(P, std::numeric_limits<double>::infinity()); hi_.assign(P, -std::numeric_limits<double>::infinity());
    remoteness_.assign(sys.cells(), 10.0); contrast_.assign(sys.cells(), 0.0);
    return {};
  }

  std::vector<std::string> descriptorNames() const override { return {"remoteness", "neighbour_contrast"}; }
  std::vector<double> descriptors() const override {
    std::vector<double> out;
    out.reserve(2 * remoteness_.size());
    for (std::size_t c = 0; c < remoteness_.size(); ++c) { out.push_back(remoteness_[c]); out.push_back(contrast_[c]); }
    return out;
  }

  void advance(const FieldCall& call) override {
    const std::size_t C = sys_->cells(), P = featureNames().size(), load = P - 1;
    start_ = call.state;
    pooled(call);
    // The range a transport-and-relaxation step cannot leave: field values, exchange targets
    // and wall values (span units).
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    auto include = [&](double v) { if (std::isfinite(v)) { lo = std::min(lo, v); hi = std::max(hi, v); } };
    for (std::size_t c = 0; c < C; ++c) {
      include((call.state[c] - sys_->offset) / sys_->span);
      if (c < call.input.rate.size() && call.input.rate[c] > 0)
        include(((c < call.input.target.size() ? call.input.target[c] : sys_->offset) - sys_->offset) / sys_->span);
    }
    for (const auto& w : sys_->region.walls) include((w.value - sys_->offset) / sys_->span);
    field_.assign(C, kNaN);
    predicted_ = abstained_ = bounded_ = 0;
    ++calls_;
    for (std::size_t c = 0; c < C; ++c) {
      const double* x = &features_[c * P];
      remoteness_[c] = fitted_ ? std::min(remoteness(x), 10.0) : 10.0;
      if (!fitted_ || !std::isfinite(start_[c])) continue;
      if (remoteness_[c] > 1.0) { ++abstained_; continue; }
      const double u = (start_[c] - sys_->offset) / sys_->span;
      double moved = u;
      for (std::size_t k = 0; k < load; ++k) moved += weights_[k] * x[k];
      const double kept = std::clamp(moved, lo, hi);
      if (kept != moved) ++bounded_;
      field_[c] = sys_->offset + sys_->span * (kept + weights_[load] * x[load]);
      ++predicted_;
    }
    predictedTotal_ += predicted_; abstainedTotal_ += abstained_; boundedTotal_ += bounded_;
  }

  std::vector<double> prediction() const override { return field_; }

  void observe(const FieldCall&, const std::vector<double>& reference) override {
    if (frozen_) return;  // deployed: predicts from what it learned, learns nothing
    const std::size_t C = sys_->cells(), P = featureNames().size();
    std::size_t added = 0;
    for (std::size_t c = 0; c < C; ++c) {
      if (!std::isfinite(reference[c]) || !std::isfinite(start_[c])) continue;
      const double* x = &features_[c * P];
      bool finite = true;
      for (std::size_t k = 0; k < P; ++k) finite = finite && std::isfinite(x[k]);
      if (!finite) continue;
      const double y = (reference[c] - start_[c]) / sys_->span;
      for (std::size_t a = 0; a < P; ++a) {
        moment_[a] += x[a] * y;
        for (std::size_t b = 0; b < P; ++b) gram_[a * P + b] += x[a] * x[b];
        lo_[a] = std::min(lo_[a], x[a]); hi_[a] = std::max(hi_[a], x[a]);
      }
      targetSq_ += y * y;
      ++rows_; ++added;
    }
    if (added && rows_ >= minRows()) fit();
  }

  nlohmann::json exportState(bool) const override {
    return {{"format", "trech_neighbour_set_operator_v1"}, {"features", featureNames()}, {"gram", gram_},
            {"moment", moment_}, {"target_sq", targetSq_}, {"rows", rows_}, {"lo", jsonRange(lo_)}, {"hi", jsonRange(hi_)}};
  }

  void restoreState(const nlohmann::json& state, bool frozen) override {
    if (!state.is_object() || state.value("format", "") != "trech_neighbour_set_operator_v1")
      throw std::invalid_argument("neighbour_set_operator state: expected format trech_neighbour_set_operator_v1");
    if (state.at("features").get<std::vector<std::string>>() != featureNames())
      throw std::invalid_argument("neighbour_set_operator state: its pair basis or drives differ from this engine's");
    const std::size_t P = featureNames().size();
    auto gram = state.at("gram").get<std::vector<double>>();
    auto moment = state.at("moment").get<std::vector<double>>();
    auto lo = rangeFromJson(state.at("lo"), std::numeric_limits<double>::infinity());
    auto hi = rangeFromJson(state.at("hi"), -std::numeric_limits<double>::infinity());
    if (gram.size() != P * P || moment.size() != P || lo.size() != P || hi.size() != P)
      throw std::invalid_argument("neighbour_set_operator state: statistics of the wrong size");
    gram_ = std::move(gram); moment_ = std::move(moment); lo_ = std::move(lo); hi_ = std::move(hi);
    targetSq_ = state.at("target_sq").get<double>();
    rows_ = state.at("rows").get<std::size_t>();
    frozen_ = frozen;
    fitted_ = false;
    if (rows_ >= minRows()) fit();
  }

  nlohmann::json report() const override {
    const double C = static_cast<double>(sys_->cells());
    return {{"family", "learned"}, {"law_share", C > 0 ? static_cast<double>(predicted_) / C : 0.0},
            {"abstained_share", C > 0 ? static_cast<double>(abstained_) / C : 0.0},
            {"bounded_share", C > 0 ? static_cast<double>(bounded_) / C : 0.0}, {"rows", rows_},
            {"fit_rmse", fitRmse_ * sys_->span}};
  }

  nlohmann::json summary() const override {
    const double cellCalls = static_cast<double>(sys_->cells()) * static_cast<double>(calls_);
    const auto names = featureNames();
    nlohmann::json weights = nlohmann::json::object();
    for (std::size_t k = 0; k < names.size(); ++k)
      weights[names[k]] = fitted_ && used_[k] ? nlohmann::json(weights_[k]) : nlohmann::json(nullptr);
    std::size_t wallMembers = 0;
    for (const auto& w : walls_) wallMembers += w.size();
    nlohmann::json out = {
        {"family", "learned"},
        {"encoder", "antisymmetric pair basis, conductance-weighted sum over face neighbours and touched declared walls"},
        {"readout", "one ridge-fitted linear law shared by every cell; nonlinear pair terms behind a BIC gate"},
        {"features", names}, {"fitted", fitted_}, {"rows", rows_}, {"weights", weights},
        {"fit_rmse", fitRmse_ * sys_->span}, {"wall_members", wallMembers}, {"walls_not_represented", unrepresented_},
        {"law_share", cellCalls > 0 ? static_cast<double>(predictedTotal_) / cellCalls : 0.0},
        {"abstained_share", cellCalls > 0 ? static_cast<double>(abstainedTotal_) / cellCalls : 0.0},
        {"bounded_share", cellCalls > 0 ? static_cast<double>(boundedTotal_) / cellCalls : 0.0},
        {"target", "increment over the call interval / field span"}};
    // The pair weights read as an effective diffusivity kappa(v) = k0 + k1 (v - offset) + k2 (v - offset)^2
    // (v: the pair's mean value), next to the declared one: inferred from the observed field.
    if (fitted_) {
      const double s = sys_->span;
      out["inferred_transport"] = {
          {"diffusivity_at_offset_m2_s", weights_[0] * 1e-6},
          {"diffusivity_slope_m2_s_per_unit", weights_[1] * 1e-6 / s},
          {"diffusivity_curvature_m2_s_per_unit2", weights_[2] * 1e-6 / (s * s)},
          {"field_offset", sys_->offset},
          {"declared_diffusivity_m2_s", sys_->properties.diffusivityM2S},
          {"exchange_weight", used_[4] ? nlohmann::json(weights_[4]) : nlohmann::json(nullptr)}};
    }
    if (frozen_) out["frozen"] = true;
    return out;
  }

 private:
  struct WallMember { double conductanceMm, value; };

  std::size_t minRows() const { return std::max<std::size_t>(sys_->options.minElements, 4 * featureNames().size()); }

  // The declared walls each cell touches (planar faces only: box faces, cylinder caps).
  void buildWalls() {
    const auto& r = sys_->region;
    walls_.assign(sys_->cells(), {});
    for (const auto& w : r.walls) {
      if (w.face == "side") { unrepresented_.push_back(w.face); continue; }  // curved: not a cell face
      const std::size_t axis = w.face[0] == 'x' ? 0 : w.face[0] == 'y' ? 1 : 2;
      const bool upper = w.face[1] == '+';
      const double plane = !upper ? 0.0 : (r.shape == "cylinder" ? r.lengthMm : r.sizeMm[axis]);
      const double tol = 1e-9 * std::max(1.0, std::abs(plane));
      const double u = (w.value - sys_->offset) / sys_->span;
      for (std::size_t c = 0; c < sys_->cells(); ++c) {
        const double at = upper ? sys_->cellMax[c][axis] : sys_->cellMin[c][axis];
        if (std::abs(at - plane) > tol) continue;
        const std::size_t a = (axis + 1) % 3, b = (axis + 2) % 3;
        const double area = (sys_->cellMax[c][a] - sys_->cellMin[c][a]) * (sys_->cellMax[c][b] - sys_->cellMin[c][b]);
        const double half = 0.5 * (sys_->cellMax[c][axis] - sys_->cellMin[c][axis]);
        walls_[c].push_back({area / half, u});
      }
    }
  }

  // Per cell: the pooled pair basis (interval * phi / V_i * sum over the set of G_ij a_k) and
  // the call's exchange and load drives (span units, from the call context).
  void pooled(const FieldCall& call) {
    const std::size_t C = sys_->cells(), P = featureNames().size(), K = kPairBasis.size(), F = sys_->contextNames.size();
    const double interval = std::max(0.0, call.input.timeS - call.previousTimeS), inv = 1.0 / sys_->span;
    features_.assign(C * P, 0.0);
    for (std::size_t c = 0; c < C; ++c) {
      double* row = &features_[c * P];
      const double ui = (call.state[c] - sys_->offset) * inv;
      double g = 0, spread = 0;
      auto member = [&](double conductance, double uj) {
        const double d = uj - ui, m = 0.5 * (ui + uj);
        row[0] += conductance * d; row[1] += conductance * d * m;
        row[2] += conductance * d * m * m; row[3] += conductance * d * std::abs(d);
        g += conductance; spread += conductance * std::abs(d);
      };
      for (const auto& l : sys_->links[c]) member(l.conductanceMm, (call.state[l.other] - sys_->offset) * inv);
      for (const auto& w : walls_[c]) member(w.conductanceMm, w.value);
      // A cell relaxing toward its exchange target at rate r damps whatever transport reaches it
      // during the interval: for a constant transport J, du/dt = J + r (target - u) gives the
      // exchange drive plus J * interval * phi(r * interval), phi(x) = (1 - e^-x) / x (phi(0) = 1).
      const double rate = c < call.input.rate.size() && call.input.rate[c] > 0 ? call.input.rate[c] : 0.0;
      const double x = rate * interval, phi = x > 1e-12 ? -std::expm1(-x) / x : 1.0;
      for (std::size_t k = 0; k < K; ++k) row[k] *= interval * phi / sys_->volumeMm3[c];
      for (std::size_t k = 0; k < kSetDrives.size(); ++k) row[K + k] = call.context[c * F + driveColumn_[k]];
      contrast_[c] = g > 0 ? spread / g : 0.0;
    }
  }

  // How far a row lies outside the per-feature range of the fitted rows, in range widths
  // (features the law uses only).
  double remoteness(const double* x) const {
    double r = 0;
    for (std::size_t k = 0; k < lo_.size(); ++k) {
      if (!used_[k]) continue;
      if (!std::isfinite(x[k])) return 10.0;
      const double width = std::max(hi_[k] - lo_[k], 1e-300);
      r = std::max(r, std::max(x[k] - hi_[k], lo_[k] - x[k]) / width);
    }
    return std::max(0.0, r);
  }

  // Ridge on the standardised Gram matrix of the columns in `set` (unit diagonal plus 1e-6),
  // Cholesky in a fixed order: deterministic. Returns false when the system is singular;
  // `beta` receives the weights (zero outside `set`) and `sse` the in-sample squared error
  // from the statistics (Trech.Methods.LeastSquares.sse_eq_stat).
  bool solve(const std::vector<std::size_t>& set, std::vector<double>& beta, double& sse) const {
    const std::size_t P = featureNames().size(), n = set.size();
    beta.assign(P, 0.0);
    sse = targetSq_;
    if (!n) return true;
    std::vector<double> L(n * n, 0.0), z(n, 0.0), scale(n, 0.0);
    for (std::size_t a = 0; a < n; ++a) scale[a] = std::sqrt(gram_[set[a] * P + set[a]]);
    for (std::size_t a = 0; a < n; ++a)
      for (std::size_t b = 0; b < n; ++b)
        L[a * n + b] = gram_[set[a] * P + set[b]] / (scale[a] * scale[b]) + (a == b ? 1e-6 : 0.0);
    for (std::size_t j = 0; j < n; ++j) {
      double d = L[j * n + j];
      for (std::size_t k = 0; k < j; ++k) d -= L[j * n + k] * L[j * n + k];
      if (!(d > 0)) return false;
      L[j * n + j] = std::sqrt(d);
      for (std::size_t i = j + 1; i < n; ++i) {
        double s = L[i * n + j];
        for (std::size_t k = 0; k < j; ++k) s -= L[i * n + k] * L[j * n + k];
        L[i * n + j] = s / L[j * n + j];
      }
    }
    for (std::size_t i = 0; i < n; ++i) {  // forward: L t = D^-1 b
      double s = moment_[set[i]] / scale[i];
      for (std::size_t k = 0; k < i; ++k) s -= L[i * n + k] * z[k];
      z[i] = s / L[i * n + i];
    }
    for (std::size_t ii = n; ii-- > 0;) {  // back: L^T z = t
      double s = z[ii];
      for (std::size_t k = ii + 1; k < n; ++k) s -= L[k * n + ii] * z[k];
      z[ii] = s / L[ii * n + ii];
    }
    for (std::size_t i = 0; i < n; ++i) beta[set[i]] = z[i] / scale[i];
    for (std::size_t a = 0; a < P; ++a) {
      sse -= 2 * beta[a] * moment_[a];
      for (std::size_t b = 0; b < P; ++b) sse += beta[a] * gram_[a * P + b] * beta[b];
    }
    sse = std::max(sse, 0.0);
    return true;
  }

  // The linear terms (difference, exchange, load) whenever a row excited them; then, greedily,
  // the nonlinear pair term whose addition the BIC gate accepts with the largest error drop.
  void fit() {
    const std::size_t P = featureNames().size();
    for (std::size_t k = 0; k < P; ++k) active_[k] = gram_[k * P + k] > 1e-300;
    std::vector<std::size_t> set;
    for (std::size_t k : {std::size_t{0}, std::size_t{4}, std::size_t{5}}) if (active_[k]) set.push_back(k);
    std::vector<double> beta;
    double sse = 0;
    fitted_ = false;
    if (set.empty() || !solve(set, beta, sse)) return;
    const double n = static_cast<double>(rows_), penalty = std::log(std::max(2.0, n));
    for (;;) {
      std::size_t best = P;
      double bestSse = sse;
      std::vector<double> bestBeta;
      for (std::size_t k = 1; k <= 3; ++k) {
        if (!active_[k] || std::find(set.begin(), set.end(), k) != set.end()) continue;
        auto trial = set;
        trial.push_back(k);
        std::vector<double> b;
        double e = 0;
        if (!solve(trial, b, e)) continue;
        if (sse > 0 && bicSplitAccepted(n, e, sse, penalty) && e < bestSse) { best = k; bestSse = e; bestBeta = b; }
      }
      if (best == P) break;
      set.push_back(best);
      sse = bestSse; beta = bestBeta;
    }
    weights_ = beta;
    used_.assign(P, false);
    for (std::size_t k : set) used_[k] = true;
    fitRmse_ = std::sqrt(sse / std::max(1.0, n));
    fitted_ = true;
  }

  static nlohmann::json jsonRange(const std::vector<double>& v) {
    nlohmann::json out = nlohmann::json::array();
    for (double x : v) out.push_back(std::isfinite(x) ? nlohmann::json(x) : nlohmann::json(nullptr));
    return out;
  }
  static std::vector<double> rangeFromJson(const nlohmann::json& j, double empty) {
    std::vector<double> out;
    for (const auto& x : j) out.push_back(x.is_null() ? empty : x.get<double>());
    return out;
  }

  const FieldSystem* sys_ = nullptr;
  std::vector<std::size_t> driveColumn_;
  std::vector<std::vector<WallMember>> walls_;
  std::vector<std::string> unrepresented_;
  std::vector<double> gram_, moment_, weights_, lo_, hi_;
  std::vector<bool> active_, used_ = std::vector<bool>(6, false);
  double targetSq_ = 0.0, fitRmse_ = kNaN;
  std::size_t rows_ = 0;
  bool fitted_ = false, frozen_ = false;
  std::vector<double> start_, features_, field_, remoteness_, contrast_;
  std::size_t predicted_ = 0, abstained_ = 0, bounded_ = 0, predictedTotal_ = 0, abstainedTotal_ = 0,
              boundedTotal_ = 0, calls_ = 0;
};

// An offline-trained field surrogate (contract in FieldMethods.hpp): a frozen checkpoint over the
// method-independent call context that predicts each cell's change over the interval in span
// units. It learns nothing during a run. Where a cell's inputs leave the model's training domain
// (per-feature radius, or joint starvation when the model carries joint centres) it abstains for
// that cell, so a surrogate trained on one regime is a candidate only where its rows reached.
// Its standardized remoteness (the largest |z| of the cell's inputs, capped at 10) is context for
// the arbitration, so the arbiter can learn where the checkpoint's error grows.
constexpr const char* kSurrogateOutput = "d_field_span";
constexpr const char* kSurrogateInterval = "interval_s";

struct LoadedSurrogate {
  std::string path, name, description;
  std::shared_ptr<const GenericSurrogate> model;
};

class SurrogateFieldMethod final : public FieldMethod {
 public:
  SurrogateFieldMethod(std::string name, std::shared_ptr<const GenericSurrogate> model, std::string path)
      : FieldMethod(std::move(name)), model_(std::move(model)), path_(std::move(path)) {}

  std::string build(const FieldSystem& sys, const FieldEvolutionInput&) override {
    sys_ = &sys;
    slots_.clear();
    for (const auto& input : model_->inputNames()) {
      if (input == kSurrogateInterval) { slots_.push_back(-1); continue; }
      const auto it = std::find(sys.contextNames.begin(), sys.contextNames.end(), input);
      if (it == sys.contextNames.end()) return "input '" + input + "' is not a field-call feature of this system";
      slots_.push_back(static_cast<int>(it - sys.contextNames.begin()));
    }
    remoteness_.assign(sys.cells(), 10.0);
    return {};
  }

  std::vector<std::string> descriptorNames() const override { return {"remoteness"}; }
  std::vector<double> descriptors() const override { return remoteness_; }

  void advance(const FieldCall& call) override {
    const std::size_t C = sys_->cells(), F = sys_->contextNames.size(), I = slots_.size();
    const double interval = std::max(0.0, call.input.timeS - call.previousTimeS);
    field_.assign(C, kNaN);
    inputs_.assign(I, 0.0);
    abstained_ = 0;
    ++calls_;
    double out = 0.0;
    for (std::size_t c = 0; c < C; ++c) {
      for (std::size_t i = 0; i < I; ++i)
        inputs_[i] = slots_[i] < 0 ? interval : call.context[c * F + static_cast<std::size_t>(slots_[i])];
      const auto cov = model_->coverageVector(inputs_, workspace_);
      remoteness_[c] = std::min(cov.maxStandardizedDeviation, 10.0);
      if (!cov.inDomain || (cov.jointMeasured && cov.jointStarved) || !std::isfinite(call.state[c]) ||
          !model_->predictInto(inputs_.data(), I, &out, 1, workspace_) || !std::isfinite(out)) {
        ++abstained_;
        continue;
      }
      field_[c] = call.state[c] + sys_->span * out;
    }
    abstainedTotal_ += abstained_;
  }

  std::vector<double> prediction() const override { return field_; }

  // Nothing is learned; the state names the checkpoint so a restore cannot silently swap it.
  nlohmann::json exportState(bool) const override {
    return {{"format", "trech_field_surrogate_v1"}, {"sha256", model_->contentSha256()}};
  }
  void restoreState(const nlohmann::json& state, bool frozen) override {
    if (!state.is_object() || state.value("format", "") != "trech_field_surrogate_v1")
      throw std::invalid_argument(name() + " state: expected format trech_field_surrogate_v1");
    if (state.value("sha256", "") != model_->contentSha256())
      throw std::invalid_argument(name() + " state: it was exported with checkpoint " + state.value("sha256", "") +
                                  ", this run loaded " + model_->contentSha256());
    frozen_ = frozen;
  }

  nlohmann::json report() const override {
    const double C = static_cast<double>(sys_->cells());
    return {{"family", "surrogate"}, {"abstained_share", C > 0 ? static_cast<double>(abstained_) / C : 0.0}};
  }
  nlohmann::json summary() const override {
    const double cellCalls = static_cast<double>(sys_->cells()) * static_cast<double>(calls_);
    nlohmann::json out = {
        {"family", "surrogate"}, {"model_path", path_}, {"model_id", model_->modelId()},
        {"sha256", model_->contentSha256()}, {"network", model_->networkKind()},
        {"inputs", model_->inputNames()}, {"target", "d_field_span: change over the call interval / field span"},
        {"domain_measured", model_->domainMeasured()},
        {"abstained_share", cellCalls > 0 ? static_cast<double>(abstainedTotal_) / cellCalls : 0.0},
        {"learns", false}};
    if (model_->hasHoldout()) out["holdout"] = {{"r2_min", model_->holdoutR2Min()}, {"samples", model_->holdoutSamples()}};
    if (frozen_) out["frozen"] = true;
    return out;
  }

 private:
  const FieldSystem* sys_ = nullptr;
  std::shared_ptr<const GenericSurrogate> model_;
  std::string path_;
  std::vector<int> slots_;  // per model input: context column, or -1 for interval_s
  mutable GenericSurrogate::Workspace workspace_;
  std::vector<double> inputs_, field_, remoteness_;
  std::size_t abstained_ = 0, abstainedTotal_ = 0, calls_ = 0;
  bool frozen_ = false;
};

// The contract check over a loaded model ("" when it is a field surrogate).
std::string surrogateViolation(const GenericSurrogate& model) {
  if (model.outputNames().size() != 1 || model.outputNames()[0] != kSurrogateOutput)
    return std::string("a field surrogate has exactly one output, '") + kSurrogateOutput + "' (this model outputs " +
           nlohmann::json(model.outputNames()).dump() + ")";
  if (model.inputNames().empty()) return "a field surrogate needs named inputs (a TorchScript module needs its .io.json sidecar)";
  const auto& context = FieldEvolution::contextNames();
  for (const auto& input : model.inputNames())
    if (input != kSurrogateInterval && std::find(context.begin(), context.end(), input) == context.end())
      return "input '" + input + "' is not a field-call feature (" + nlohmann::json(context).dump() + " or interval_s)";
  return {};
}

std::vector<LoadedSurrogate>& surrogates() {
  static std::vector<LoadedSurrogate> loaded;
  return loaded;
}

std::vector<FieldMethodEntry>& registry() {
  static std::vector<FieldMethodEntry> entries = {
      {"lattice_convective", "lattice",
       "thermal lattice Boltzmann: D3Q19 TRT flow + D3Q7 scalar, Boussinesq coupling, coarser twin for "
       "self-consistency; declared walls held at their boundary values (anti-bounce-back) in both lattices",
       [] { return std::make_unique<LatticeFieldMethod>("lattice_convective", true); }},
      {"lattice_conductive", "lattice", "scalar lattice Boltzmann without flow (D3Q7 conduction)",
       [] { return std::make_unique<LatticeFieldMethod>("lattice_conductive", false); }},
      {"lattice_dirichlet", "lattice",
       "scalar lattice Boltzmann without flow, the declared faces held at their boundary values "
       "(anti-bounce-back Dirichlet walls); applicable only when walls are declared",
       [] { return std::make_unique<LatticeFieldMethod>("lattice_dirichlet", false, true); }},
      {"lattice_shallow_water", "lattice",
       "shallow-water lattice Boltzmann (D2Q9, Zhou 2004) for a declared free-surface height: depth-averaged "
       "mass and momentum under the declared gravity, horizontal acceleration and viscosity, the velocity "
       "carried between calls; free-slip box walls, no-slip cylinder staircase; applicable only to "
       "properties.quantity free_surface_height",
       [] { return std::make_unique<ShallowWaterFieldMethod>(); }},
      {"learned_operator", "learned",
       "online domain-learned local operator over the method-independent call context (increment per interval)",
       [] { return std::make_unique<LearnedOperatorMethod>(); }},
      {"neighbour_set_operator", "learned",
       "order-free operator over each cell's face neighbours and touched declared walls: antisymmetric pair "
       "basis sum-pooled with the face conductances, one ridge-fitted readout over it and the exchange and load "
       "drives, shared by every cell (conservative pair exchange; inferred level-dependent diffusivity; "
       "nonlinear terms behind a BIC gate; bounded by the field's range)",
       [] { return std::make_unique<NeighbourSetMethod>(); }},
      {"persistence", "baseline", "the last observed state",
       [] { return std::make_unique<PersistenceMethod>(); }},
  };
  return entries;
}

std::mutex& registryMutex() {
  static std::mutex m;
  return m;
}

}  // namespace

bool fieldReferenceKindKnown(const std::string& kind) {
  return kind == "unlabelled" || kind == "teacher" || kind == "analytic" || kind == "measured" || kind == "geant4";
}

bool fieldQuantityKnown(const std::string& quantity) {
  return quantity == "scalar" || quantity == "free_surface_height";
}

bool fieldReferenceKindIndependent(const std::string& kind) {
  return kind == "analytic" || kind == "measured" || kind == "geant4";
}

bool fieldRegionHasFace(const std::string& shape, const std::string& face) {
  if (face == "z-" || face == "z+") return true;
  if (shape == "cylinder") return face == "side";
  return face == "x-" || face == "x+" || face == "y-" || face == "y+";
}

const std::vector<FieldMethodEntry>& fieldMethodRegistry() {
  std::lock_guard<std::mutex> lock(registryMutex());
  return registry();
}

void registerFieldMethod(FieldMethodEntry entry) {
  std::lock_guard<std::mutex> lock(registryMutex());
  if (entry.name.empty() || !entry.make) throw std::invalid_argument("a field method needs a name and a factory");
  for (const auto& e : registry())
    if (e.name == entry.name) throw std::invalid_argument("field method already registered: " + entry.name);
  registry().push_back(std::move(entry));
}

std::string fieldSurrogateContractViolation(const std::string& path) {
  GenericSurrogate model;
  if (!model.load(path)) return "does not load: " + model.note();
  return surrogateViolation(model);
}

std::string registerFieldSurrogate(const std::string& path) {
  auto model = std::make_shared<GenericSurrogate>();
  if (!model->load(path)) throw std::invalid_argument("field surrogate " + path + " does not load: " + model->note());
  if (const auto why = surrogateViolation(*model); !why.empty())
    throw std::invalid_argument("field surrogate " + path + ": " + why);
  const std::string name = "surrogate:" + std::filesystem::path(path).stem().string();
  std::lock_guard<std::mutex> lock(registryMutex());
  for (const auto& s : surrogates())
    if (s.model->contentSha256() == model->contentSha256()) return s.name;
  for (const auto& e : registry())
    if (e.name == name) throw std::invalid_argument("field method already registered: " + name + " (different content)");
  std::shared_ptr<const GenericSurrogate> shared = model;
  const std::string description = "offline-trained field surrogate " + path + " (" + model->note() + "; sha256 " +
                                  model->contentSha256() + "): change per interval over the call context, frozen, "
                                  "abstains outside its training domain";
  surrogates().push_back({path, name, description, shared});
  registry().push_back({name, "surrogate", description,
                        [name, shared, path] { return std::make_unique<SurrogateFieldMethod>(name, shared, path); }});
  return name;
}

nlohmann::json discoverFieldSurrogates(const std::string& pathList) {
#ifdef _WIN32
  constexpr char kSeparator = ';';
#else
  constexpr char kSeparator = ':';
#endif
  nlohmann::json registered = nlohmann::json::array(), skipped = nlohmann::json::array();
  auto tryFile = [&](const std::filesystem::path& file) {
    try {
      const std::string name = registerFieldSurrogate(file.string());
      std::string sha;
      {
        std::lock_guard<std::mutex> lock(registryMutex());
        for (const auto& s : surrogates()) if (s.name == name) sha = s.model->contentSha256();
      }
      registered.push_back({{"name", name}, {"path", file.string()}, {"sha256", sha}});
    } catch (const std::exception& e) {
      skipped.push_back({{"path", file.string()}, {"reason", e.what()}});
    }
  };
  std::size_t start = 0;
  while (start <= pathList.size()) {
    const std::size_t end = std::min(pathList.find(kSeparator, start), pathList.size());
    const std::string entry = pathList.substr(start, end - start);
    start = end + 1;
    if (entry.empty()) continue;
    std::error_code ec;
    const std::filesystem::path p(entry);
    if (std::filesystem::is_directory(p, ec)) {
      std::vector<std::filesystem::path> files;
      for (const auto& f : std::filesystem::directory_iterator(p, ec)) {
        const std::string fname = f.path().filename().string();
        const auto ext = f.path().extension().string();
        const auto endsWith = [&](const std::string& suffix) {
          return fname.size() >= suffix.size() && fname.compare(fname.size() - suffix.size(), suffix.size(), suffix) == 0;
        };
        if (!f.is_regular_file() || (ext != ".json" && ext != ".pt") || endsWith(".io.json") || endsWith(".manifest.json")) continue;
        files.push_back(f.path());
      }
      std::sort(files.begin(), files.end());  // registration order is the registry order: keep it stable
      for (const auto& f : files) tryFile(f);
    } else if (std::filesystem::is_regular_file(p, ec)) {
      tryFile(p);
    } else {
      skipped.push_back({{"path", entry}, {"reason", "no such file or directory"}});
    }
  }
  return {{"source", pathList}, {"registered", registered}, {"skipped", skipped}};
}

const nlohmann::json& discoverFieldSurrogatesFromEnvironment() {
  static const nlohmann::json report = [] {
    const char* list = std::getenv("TRECH_FIELD_MODELS");
    if (!list || !*list) return nlohmann::json(nullptr);
    auto out = discoverFieldSurrogates(list);
    out["variable"] = "TRECH_FIELD_MODELS";
    return out;
  }();
  return report;
}

}  // namespace trech::ml
