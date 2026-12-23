#include "trech/ml/FieldEvolution.hpp"

#include "trech/ml/ComputeBudget.hpp"
#include "trech/ml/ErrorReading.hpp"
#include "trech/ml/MethodArbiter.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace trech::ml {
namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
// Method-independent context of a cell over the coming interval, in field-span units:
//   diffusive_drive   kappa * sum_j G_ij (v_j - v_i) / V_i * interval  (face conductance G)
//   exchange_drive    (1 - exp(-rate * interval)) * (target - v)
//   load_drive        load * interval
//   recent_change     v - (v at the previous call)
//   field_level       v - mean initial value
//   exposed_fraction  share of the cell's faces not shared with another declared cell
const std::vector<std::string> kContext = {"diffusive_drive", "exchange_drive", "load_drive",
                                           "recent_change", "field_level", "exposed_fraction"};

double overlap1(double a0, double a1, double b0, double b1) { return std::max(0.0, std::min(a1, b1) - std::max(a0, b0)); }

// Face adjacency of axis-aligned cells (touching along one axis, overlapping in the other two).
void buildAdjacency(FieldSystem& sys) {
  const std::size_t C = sys.cells();
  sys.links.assign(C, {});
  sys.volumeMm3.assign(C, 0.0);
  sys.exposedFraction.assign(C, 1.0);
  std::vector<double> faceArea(C, 0.0), shared(C, 0.0);
  for (std::size_t i = 0; i < C; ++i) {
    const auto &a0 = sys.cellMin[i], &a1 = sys.cellMax[i];
    const double ex = a1[0] - a0[0], ey = a1[1] - a0[1], ez = a1[2] - a0[2];
    sys.volumeMm3[i] = ex * ey * ez;
    faceArea[i] = 2 * (ex * ey + ey * ez + ex * ez);
  }
  for (std::size_t i = 0; i < C; ++i) {
    const auto &a0 = sys.cellMin[i], &a1 = sys.cellMax[i];
    for (std::size_t j = i + 1; j < C; ++j) {
      const auto &b0 = sys.cellMin[j], &b1 = sys.cellMax[j];
      for (int axis = 0; axis < 3; ++axis) {
        const auto ax = static_cast<std::size_t>(axis);
        const double tol = 1e-9 * std::max(1.0, std::abs(a1[ax]) + std::abs(b1[ax]));
        if (std::abs(a1[ax] - b0[ax]) > tol && std::abs(b1[ax] - a0[ax]) > tol) continue;
        const auto u = static_cast<std::size_t>((axis + 1) % 3), w = static_cast<std::size_t>((axis + 2) % 3);
        const double area = overlap1(a0[u], a1[u], b0[u], b1[u]) * overlap1(a0[w], a1[w], b0[w], b1[w]);
        if (area <= 0) continue;
        double d2 = 0;
        for (std::size_t k = 0; k < 3; ++k) {
          const double dc = 0.5 * (a0[k] + a1[k]) - 0.5 * (b0[k] + b1[k]);
          d2 += dc * dc;
        }
        const double g = area / std::sqrt(d2);
        sys.links[i].push_back({j, g});
        sys.links[j].push_back({i, g});
        shared[i] += area; shared[j] += area;
        break;
      }
    }
  }
  for (std::size_t i = 0; i < C; ++i) sys.exposedFraction[i] = std::clamp(1.0 - shared[i] / faceArea[i], 0.0, 1.0);
}

}  // namespace

struct FieldEvolution::Impl {
  FieldSystem sys;
  bool built = false;
  struct Candidate {
    std::string name, family;
    std::unique_ptr<FieldMethod> method;
  };
  std::vector<Candidate> candidates;
  nlohmann::json excluded = nlohmann::json::object();  // registered but not applicable: reason
  std::vector<std::string> features;
  std::unique_ptr<MethodArbiter> arbiter;
  std::vector<double> state, previousState;
  // Each method's own realized errors at each cell, as the arbiter reads them before a call.
  std::unique_ptr<ErrorReading> ownErrors;
  double previousTime = kNaN;
  long calls = 0;
  nlohmann::json pending;  // a restored state, applied when the system is built
  bool frozen = false;

  std::vector<double> context(const FieldEvolutionInput& in, double interval) const {
    const std::size_t C = sys.cells(), F = kContext.size();
    std::vector<double> out(C * F, 0.0);
    const double kappaMm2 = sys.properties.diffusivityM2S * 1e6, inv = 1.0 / sys.span;
    for (std::size_t c = 0; c < C; ++c) {
      double flux = 0;
      for (const auto& l : sys.links[c]) flux += l.conductanceMm * (state[l.other] - state[c]);
      const double rate = c < in.rate.size() ? in.rate[c] : 0.0;
      const double target = c < in.target.size() ? in.target[c] : sys.offset;
      double* row = &out[c * F];
      row[0] = kappaMm2 * flux / sys.volumeMm3[c] * interval * inv;
      row[1] = rate > 0 ? -std::expm1(-rate * interval) * (target - state[c]) * inv : 0.0;
      row[2] = (c < in.loadPerS.size() ? in.loadPerS[c] : 0.0) * interval * inv;
      row[3] = (state[c] - previousState[c]) * inv;
      row[4] = (state[c] - sys.offset) * inv;
      row[5] = sys.exposedFraction[c];
    }
    return out;
  }

  void build(const FieldEvolutionInput& in) {
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    for (std::size_t c = 0; c < sys.cells(); ++c) {
      lo = std::min(lo, sys.initial[c]); hi = std::max(hi, sys.initial[c]);
      if (c < in.rate.size() && in.rate[c] > 0 && c < in.target.size()) { lo = std::min(lo, in.target[c]); hi = std::max(hi, in.target[c]); }
    }
    for (const auto& w : sys.region.walls) { lo = std::min(lo, w.value); hi = std::max(hi, w.value); }
    sys.span = hi > lo ? hi - lo : 1.0;
    sys.contextNames = kContext;
    buildAdjacency(sys);
    features = kContext;
    // Offline-trained field surrogates the engine was given (TRECH_FIELD_MODELS) join the registry
    // before the candidates are built; a scenario never names one.
    discoverFieldSurrogatesFromEnvironment();
    for (const auto& entry : fieldMethodRegistry()) {
      auto method = entry.make();
      const std::string reason = method->build(sys, in);
      if (!reason.empty()) { excluded[entry.name] = {{"family", entry.family}, {"reason", reason}}; continue; }
      for (const auto& d : method->descriptorNames()) features.push_back(entry.name + "." + d);
      candidates.push_back({entry.name, entry.family, std::move(method)});
    }
    if (candidates.empty()) throw std::runtime_error("no field method can represent the declared system");
    MethodArbiterOptions o;
    for (const auto& c : candidates) o.methods.push_back(c.name);
    o.features = features;
    o.fallback = std::find(o.methods.begin(), o.methods.end(), "persistence") != o.methods.end() ? "persistence" : "";
    o.minElements = sys.options.minElements;
    o.seed = sys.options.seed;
    arbiter = std::make_unique<MethodArbiter>(o);
    if (!pending.is_null()) {
      try {
        applyRestore();
      } catch (...) {
        candidates.clear(); excluded = nlohmann::json::object(); features.clear(); arbiter.reset();
        throw;
      }
    }
    built = true;
  }

  void applyRestore() {
    const auto& st = pending;
    if (st.at("cells").get<std::size_t>() != sys.cells())
      throw std::invalid_argument("restored field state: it was learned on " + st.at("cells").dump() +
                                  " cells, this system declares " + std::to_string(sys.cells()));
    std::vector<std::string> names;
    for (const auto& c : candidates) names.push_back(c.name);
    if (st.at("methods").get<std::vector<std::string>>() != names)
      throw std::invalid_argument("restored field state: its candidate methods " + st.at("methods").dump() +
                                  " differ from this system's " + nlohmann::json(names).dump());
    if (st.at("context_features").get<std::vector<std::string>>() != features)
      throw std::invalid_argument("restored field state: its context features differ from this system's");
    auto restored = std::make_unique<MethodArbiter>(MethodArbiter::fromState(st.at("arbiter"), frozen));
    const auto& methodStates = st.at("method_states");
    for (auto& c : candidates)
      if (methodStates.contains(c.name) && !methodStates.at(c.name).is_null())
        c.method->restoreState(methodStates.at(c.name), frozen);
    arbiter = std::move(restored);
  }
};

std::vector<std::string> FieldEvolution::methodNames() {
  std::vector<std::string> out;
  for (const auto& e : fieldMethodRegistry()) out.push_back(e.name);
  return out;
}
const std::vector<std::string>& FieldEvolution::contextNames() { return kContext; }

FieldEvolution::FieldEvolution(FieldRegion region, std::vector<std::array<double, 3>> cellMin,
                               std::vector<std::array<double, 3>> cellMax, FieldProperties properties,
                               std::vector<double> initialValues, FieldEvolutionOptions options)
    : impl_(std::make_unique<Impl>()) {
  auto& s = *impl_;
  if (region.shape != "box" && region.shape != "cylinder") throw std::invalid_argument("region.shape must be box or cylinder");
  if (region.shape == "cylinder" && !(region.radiusMm > 0 && region.lengthMm > 0)) throw std::invalid_argument("cylinder needs radius and length");
  if (region.shape == "box" && !(region.sizeMm[0] > 0 && region.sizeMm[1] > 0 && region.sizeMm[2] > 0)) throw std::invalid_argument("box needs a positive size");
  if (cellMin.empty() || cellMin.size() != cellMax.size() || initialValues.size() != cellMin.size())
    throw std::invalid_argument("field cells and initial values must have equal, nonzero length");
  for (std::size_t c = 0; c < cellMin.size(); ++c)
    for (std::size_t a = 0; a < 3; ++a)
      if (!(cellMax[c][a] > cellMin[c][a])) throw std::invalid_argument("every field cell needs max > min");
  for (double v : initialValues) if (!std::isfinite(v)) throw std::invalid_argument("initial values must be finite");
  for (std::size_t i = 0; i < region.walls.size(); ++i) {
    const auto& w = region.walls[i];
    if (!fieldRegionHasFace(region.shape, w.face))
      throw std::invalid_argument("boundary wall face '" + w.face + "' is not a face of a " + region.shape);
    if (!std::isfinite(w.value)) throw std::invalid_argument("boundary wall '" + w.face + "' needs a finite value");
    for (std::size_t j = 0; j < i; ++j)
      if (region.walls[j].face == w.face) throw std::invalid_argument("boundary wall '" + w.face + "' declared twice");
  }
  if (!(options.cellMm > 0) || !(options.machTarget > 0) || !(options.twinRatio > 1) || !(options.conductiveTau > 0.5) ||
      !(options.waveCourant > 0 && options.waveCourant <= 1))
    throw std::invalid_argument("invalid field-evolution options");
  if (!fieldQuantityKnown(properties.quantity))
    throw std::invalid_argument("properties.quantity '" + properties.quantity + "' is not one of scalar, free_surface_height");
  if (!fieldReferenceKindKnown(options.referenceKind))
    throw std::invalid_argument("reference_kind '" + options.referenceKind +
                                "' is not one of teacher, analytic, measured, geant4, unlabelled");
  s.sys.region = region; s.sys.cellMin = std::move(cellMin); s.sys.cellMax = std::move(cellMax);
  s.sys.properties = properties; s.sys.initial = std::move(initialValues); s.sys.options = options;
  double sum = 0;
  for (double v : s.sys.initial) sum += v;
  s.sys.offset = sum / static_cast<double>(s.sys.initial.size());
  s.state = s.previousState = s.sys.initial;
}

FieldEvolution::~FieldEvolution() = default;
FieldEvolution::FieldEvolution(FieldEvolution&&) noexcept = default;
FieldEvolution& FieldEvolution::operator=(FieldEvolution&&) noexcept = default;

nlohmann::json FieldEvolution::step(const FieldEvolutionInput& in) {
  auto& s = *impl_;
  const std::size_t C = s.sys.cells();
  for (const auto* v : {&in.rate, &in.target, &in.loadPerS, &in.reference})
    if (!v->empty() && v->size() != C) throw std::invalid_argument("per-cell arrays must match the field cells");
  if (!s.built) s.build(in);
  if (!std::isfinite(s.previousTime)) s.previousTime = in.timeS;
  const double interval = std::max(0.0, in.timeS - s.previousTime);
  const auto context = s.context(in, interval);
  const FieldCall call{in, s.previousTime, s.state, context};
  ++s.calls;
  for (auto& c : s.candidates) c.method->advance(call);
  // Arbitration batch: context + candidate descriptors per cell; one prediction per candidate.
  const std::size_t M = s.candidates.size(), F = s.features.size(), F0 = kContext.size();
  MethodArbiterBatch batch;
  batch.time = in.timeS; batch.count = C;
  batch.features.assign(C * F, 0.0);
  batch.predictions.assign(C * M, kNaN);
  std::vector<std::vector<double>> pred(M);
  std::size_t column = F0;
  for (std::size_t m = 0; m < M; ++m) {
    pred[m] = s.candidates[m].method->prediction();
    for (std::size_t c = 0; c < C; ++c) batch.predictions[c * M + m] = pred[m][c];
    const auto names = s.candidates[m].method->descriptorNames();
    if (names.empty()) continue;
    const auto d = s.candidates[m].method->descriptors();
    for (std::size_t c = 0; c < C; ++c)
      for (std::size_t f = 0; f < names.size(); ++f) batch.features[c * F + column + f] = d[c * names.size() + f];
    column += names.size();
  }
  for (std::size_t c = 0; c < C; ++c)
    for (std::size_t f = 0; f < F0; ++f) batch.features[c * F + f] = context[c * F0 + f];
  const bool graded = !in.reference.empty();
  if (graded) batch.reference = in.reference;
  // A call with no elapsed interval tests no prediction: every method answers the observed
  // state up to its mapping round-off. Its rows teach the error laws their zero-drive limit, but
  // that round-off ranks nothing.
  batch.ranks = interval > 0;
  // Training rows of an offline field surrogate (FieldMethods.hpp): the call context each method
  // predicted from, the interval, and the observed change in span units. Only graded cells of a
  // call with a positive interval; the step output carries them only when asked.
  nlohmann::json transitions;
  if (s.sys.options.recordTransitions) {
    transitions = nlohmann::json::array();
    if (graded && interval > 0)
      for (std::size_t c = 0; c < C; ++c) {
        if (!std::isfinite(in.reference[c]) || !std::isfinite(s.state[c])) continue;
        nlohmann::json row = nlohmann::json::object();
        for (std::size_t f = 0; f < F0; ++f) row[kContext[f]] = context[c * F0 + f];
        row["interval_s"] = interval;
        row["d_field_span"] = (in.reference[c] - s.state[c]) / s.sys.span;
        row["cell"] = c;
        transitions.push_back(std::move(row));
      }
  }
  batch.scale = {s.sys.span};
  if (!s.ownErrors) {
    const auto& o = s.arbiter->options();
    s.ownErrors = std::make_unique<ErrorReading>(M, o.policyForgetting, methodErrorFloor(batch.scale, o.outputs));
  }
  s.ownErrors->fill(batch);  // nothing before the first graded interval
  const auto r = s.arbiter->step(batch);
  // Report.
  nlohmann::json methods = nlohmann::json::object();
  for (std::size_t m = 0; m < M; ++m) {
    auto rep = s.candidates[m].method->report();
    rep["available"] = true;
    rep["field"] = pred[m];
    rep["rmse"] = r.callRmse[m];
    methods[s.candidates[m].name] = rep;
  }
  for (const auto& [name, why] : s.excluded.items())
    methods[name] = {{"available", false}, {"family", why.at("family")}, {"reason", why.at("reason")}};
  std::vector<std::string> selection;
  for (int k : r.selection) selection.push_back(k >= 0 ? s.candidates[static_cast<std::size_t>(k)].name : std::string());
  // One-step-ahead competition: every method predicts the next interval from the same observed
  // state, so after grading each method observes the reference (lattices are nudged to its cell
  // means, learned methods learn the transition). Without a reference the engine's own
  // arbitrated field becomes the state.
  s.previousState = s.state;
  if (graded) {
    for (auto& c : s.candidates) c.method->observe(call, in.reference);
    for (std::size_t c = 0; c < C; ++c) s.state[c] = std::isfinite(in.reference[c]) ? in.reference[c] : r.value[c];
  } else {
    for (std::size_t c = 0; c < C; ++c) if (std::isfinite(r.value[c])) s.state[c] = r.value[c];
  }
  // Every method predicted this interval from the same observed state, so its miss here is known
  // before it predicts the next one. An ungraded interval leaves the own errors unknown; a call
  // with no elapsed interval tested nothing and keeps them.
  if (interval > 0) {
    if (graded) {
      std::vector<double> errors(C * M, kNaN);
      for (std::size_t c = 0; c < C; ++c)
        for (std::size_t m = 0; m < M; ++m) errors[c * M + m] = std::abs(pred[m][c] - in.reference[c]);
      s.ownErrors->grade(errors, r.byLastError);
    } else {
      s.ownErrors->clear();
    }
  }
  s.previousTime = in.timeS;
  nlohmann::json out = {{"time_s", in.timeS}, {"call", s.calls}, {"graded", graded},
                        {"reference_kind", graded ? nlohmann::json(s.sys.options.referenceKind) : nlohmann::json(nullptr)},
                        {"field", r.value},
                        {"selection", selection}, {"arbitrated_rmse", r.arbitratedRmse}, {"oracle_rmse", r.oracleRmse},
                        {"methods", methods}, {"arbitration", graded ? r.report : nlohmann::json(nullptr)}};
  if (s.sys.options.recordTransitions) {
    out["transitions"] = std::move(transitions);
    out["field_span"] = s.sys.span;
  }
  if (s.sys.options.recordArbitration)
    out["arbitration_record"] = arbitrationRecordToJson(s.arbiter->options(), batch, r);
  // Kept for readers of the earlier emit: the convective lattice's twin evidence.
  if (methods.contains("lattice_convective") && methods["lattice_convective"].contains("self_consistency"))
    out["self_consistency"] = methods["lattice_convective"]["self_consistency"];
  return out;
}

nlohmann::json FieldEvolution::exportState(bool includeRows) const {
  const auto& s = *impl_;
  if (!s.built) throw std::logic_error("field evolution state is available after the first step");
  std::vector<std::string> names;
  nlohmann::json methodStates = nlohmann::json::object();
  for (const auto& c : s.candidates) {
    names.push_back(c.name);
    methodStates[c.name] = c.method->exportState(includeRows);
  }
  return {{"format", "trech_field_evolution_v1"}, {"cells", s.sys.cells()}, {"methods", names},
          {"context_features", s.features}, {"arbiter", s.arbiter->exportState(includeRows)},
          {"method_states", methodStates}};
}

void FieldEvolution::restore(nlohmann::json state, bool frozen) {
  auto& s = *impl_;
  if (s.built) throw std::logic_error("a field evolution state can be restored only before the first step");
  if (!state.is_object() || state.value("format", "") != "trech_field_evolution_v1")
    throw std::invalid_argument("field evolution state: expected format trech_field_evolution_v1");
  for (const char* key : {"cells", "methods", "context_features", "arbiter", "method_states"})
    if (!state.contains(key)) throw std::invalid_argument(std::string("field evolution state: missing ") + key);
  s.pending = std::move(state);
  s.frozen = frozen;
}

nlohmann::json FieldEvolution::summary() const {
  const auto& s = *impl_;
  if (!s.built) return {{"calls", s.calls}};
  auto out = s.arbiter->summary();
  out["context_features"] = s.features;
  if (s.ownErrors) out["own_error_reading"] = s.ownErrors->summary();
  for (const auto& c : s.candidates) {
    auto m = c.method->summary();
    m["available"] = true;
    m.update(out["methods"][c.name]);
    out["methods"][c.name] = m;
  }
  for (const auto& [name, why] : s.excluded.items())
    out["methods"][name] = {{"available", false}, {"family", why.at("family")}, {"reason", why.at("reason")}};
  out["registered_methods"] = methodNames();
  // What the values are, when not the default transported scalar (scalar summaries are unchanged).
  if (s.sys.properties.quantity != "scalar") out["quantity"] = s.sys.properties.quantity;
  // Which offline field surrogates the engine loaded, by content, and which files it skipped.
  if (const auto& found = discoverFieldSurrogatesFromEnvironment(); !found.is_null()) out["field_surrogates"] = found;
  if (s.frozen) out["restored"] = "frozen";
  else if (!s.pending.is_null()) out["restored"] = "continued";
  // Learner capacities derive from it; a run is reproducible only under the same budget.
  out["compute_budget"] = hostComputeBudget().toJson();
  out["graded_cells"] = out["graded_elements"];
  // Every rmse above is against this reference. A teacher-graded run measures how well each
  // method reproduces the scenario's own authored output, not physical accuracy.
  const auto& kind = s.sys.options.referenceKind;
  out["reference_kind"] = kind;
  out["independent_anchor"] = fieldReferenceKindIndependent(kind);
  if (kind == "teacher")
    out["grading_note"] = "graded against the scenario's own authored output: errors measure distillation of that "
                          "teacher, not physical accuracy";
  if (out["methods"].contains("lattice_convective")) {
    const auto& lc = out["methods"]["lattice_convective"];
    if (lc.contains("twin")) out["twin"] = lc["twin"];
    if (lc.contains("self_consistency_series")) out["self_consistency_series"] = lc["self_consistency_series"];
  }
  return out;
}

}  // namespace trech::ml
