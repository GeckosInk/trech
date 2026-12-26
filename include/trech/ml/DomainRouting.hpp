#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "trech/ml/GenericSurrogate.hpp"
#include "trech/ml/RivalCandidates.hpp"
#include "trech/ml/ScaleCascade.hpp"

namespace trech::ml {

// Domain routing: dynamic, unnamed grouping of elements by the trained domains
// of the models that compete to describe them, decided band by band up the
// scale ladder.
//
// A batched operator (StateEvolution, DiscreteTransition) normally runs every
// selected stage on every element of its kind, and kinds are labels a scenario
// author writes. In routing mode the population is not labelled. Stages that
// sit at the SAME scale band and produce at least one SAME output are rivals:
// alternative descriptions of that quantity. For each element, a rival stage
// runs only when its measured training domain covers the element's current
// context -- the element's own state and aux facts plus the intermediates the
// lower bands just produced for it -- so the decision at the meso band depends
// on what the nano band inferred for that element. Rivals that were trained on
// the same regime both cover and both contribute, as cooperating stages always
// did; alternative laws with separate domains split the population; an element
// no rival covers is left untouched by that quantity and counted, never pushed
// through a law trained elsewhere. Stages without a rival run as before.
//
// An element's group is the ordered list of rival stages that covered it: its
// path through the ladder. Groups carry no name -- only a content-derived id
// ("d" + 8 hex digits of FNV-1a over the path) that is stable across calls,
// ticks and runs, and the path itself for anyone who wants to read it.
//
// Coverage is the model's own check (GenericSurrogate::coverageVector): inside
// the per-input domain radius (the measured training hull when the model
// carries `input_domain`, the documented default otherwise), not jointly
// starved when the model carries a joint reference, and -- when the model
// carries a `routing_domain` -- every routing feature (a per-element fact the
// law does not read, such as the phase fraction that separated its training
// population) inside its measured range. Nothing here is physics.
//
// Measured ranges come from finite samples, so neighbouring regimes leave thin
// gaps at their boundary. An element no rival covers but that lies inside the
// rivals' combined envelope (per feature, the union of their measured ranges)
// is in such a gap: the single nearest rival runs on it and it is counted as
// `elementsNearest`; the stage trace still reports it as an out-of-domain
// inference. An element outside the envelope, or with a fact that is not a
// finite number, belongs to no trained regime and is left untouched.
//
// Nearest compares rivals, so all of them are measured in ONE unit per fact:
// the width of the envelope along it (2026-12-26). Each law's own spread, used
// before, made the choice depend on how widely a law had been sampled: a law
// trained at one value has a spread of zero, and no element, however close,
// could be nearest to it. With a shared unit two laws divide the gap between
// them at its midpoint, so an element is given the wrong one only while it is
// within half a gap of the true boundary, and measuring more shrinks the gap
// (Trech.Methods.DomainRoute, formal/Trech/Methods/DomainRoute.lean).

struct DomainRouterStage {
  std::string name;
  const GenericSurrogate* model = nullptr;
  DimensionScale scale = DimensionScale::kUnscaled;
  std::vector<std::string> outputs;
  bool routable = true;  // false: kind-bound or unplanned, never a rival
};

struct DomainRivalSet {
  DimensionScale scale = DimensionScale::kUnscaled;
  std::vector<std::string> models;              // members, execution order
  std::vector<bool> domainMeasured;             // per member
  std::vector<std::size_t> elementsCovered;     // per member
  std::size_t elementsUncovered = 0;            // outside every member and the envelope
  std::size_t elementsNearest = 0;              // in a gap: nearest member ran
  std::size_t elementsOverlapping = 0;          // >= 2 members covered
  std::size_t elementsUnscorable = 0;           // no member had its inputs
};

struct DomainGroup {
  std::string id;
  std::vector<std::string> path;  // covering rival stages, execution order
  std::size_t elements = 0;
};

struct DomainRouting {
  bool active = false;                    // at least one rival set exists
  std::vector<DomainRivalSet> sets;
  std::vector<DomainGroup> groups;        // sorted by id
  std::vector<std::size_t> elementGroup;  // index into groups, per element
};

// Stable id of a path ("d" + FNV-1a-32 hex of the joined names).
std::string domainGroupId(const std::vector<std::string>& path);

class DomainRouter {
 public:
  static constexpr std::size_t kNoSet = std::numeric_limits<std::size_t>::max();

  // Plan once per call, over the stages in EXECUTION order.
  void plan(const std::vector<DomainRouterStage>& stages, std::size_t elementCount);
  bool active() const { return !sets_.empty(); }
  std::size_t setOf(std::size_t stage) const {
    return stage < setOf_.size() ? setOf_[stage] : kNoSet;
  }

  void beginElement();
  // Whether `stage` may run for the current element. The first time a rival
  // set is reached for an element, every member is checked: `fill(member, x)`
  // writes that member's input vector and returns false when an input is not
  // available yet. `workspace` is the caller's scratch (only read/written
  // during the check).
  //  `value(name, v)` writes a per-element fact (state, aux or shared) and
  // returns false when the element has none; it serves routing features.
  template <class Fill, class Value>
  bool admits(std::size_t stage, Fill&& fill, Value&& value,
              GenericSurrogate::Workspace& workspace);
  void endElement(std::size_t element);
  // An element decided over several visits (message passing runs every pair once
  // per pass): suspend() hands over the decisions made so far, resume() takes
  // them up again in place of beginElement().
  struct ElementState {
    std::vector<unsigned char> decided;
    std::vector<unsigned char> admitted;
    std::vector<std::string> path;
  };
  ElementState suspend() const { return {decided_, admitted_, path_}; }
  void resume(const ElementState& state) {
    decided_ = state.decided;
    admitted_ = state.admitted;
    path_ = state.path;
  }
  DomainRouting finish();

 private:
  struct Verdict {
    bool scorable = false;
    bool covered = false;
    double distance = 0.0;  // overflow beyond the member's own ranges, shared units
  };
  struct EnvelopeFeature {
    std::string name;
    double lo = 0.0;
    double hi = 0.0;
  };
  // How far `v` lies beyond [lo, hi], in units of the envelope's width along
  // `name`; infinite when `v` is not a finite number.
  double overflow(std::size_t set, const std::string& name, double v, double lo, double hi) const;
  void decide(std::size_t set, const std::vector<Verdict>& verdicts, bool inEnvelope);
  void noteValue(const std::string& name, double v);

  std::vector<std::vector<EnvelopeFeature>> envelope_;  // per set
  std::vector<std::pair<std::string, double>> values_;  // current element, current set

  std::vector<DomainRouterStage> stages_;
  std::vector<std::size_t> setOf_;
  std::vector<std::vector<std::size_t>> members_;  // stage indices per set
  std::vector<DomainRivalSet> sets_;
  // Per element: 0 = not decided, 1 = decided. And per stage: admitted?
  std::vector<unsigned char> decided_;
  std::vector<unsigned char> admitted_;
  std::vector<std::string> path_;
  std::vector<std::vector<std::string>> groupPaths_;
  std::vector<std::size_t> groupCounts_;
  std::vector<std::size_t> elementGroup_;
  std::vector<double> x_;
};

template <class Fill, class Value>
bool DomainRouter::admits(std::size_t stage, Fill&& fill, Value&& value,
                          GenericSurrogate::Workspace& workspace) {
  const std::size_t set = setOf(stage);
  if (set == kNoSet) return true;
  if (!decided_[set]) {
    const std::vector<std::size_t>& members = members_[set];
    std::vector<Verdict> verdicts(members.size());
    values_.clear();
    for (std::size_t m = 0; m < members.size(); ++m) {
      const GenericSurrogate& model = *stages_[members[m]].model;
      x_.assign(model.inputNames().size(), 0.0);
      if (!fill(members[m], x_)) continue;
      const GenericSurrogate::RoutingDomain& routing = model.routingDomain();
      double routingOverflow = 0.0;
      bool routable = true;
      for (std::size_t f = 0; f < routing.features.size(); ++f) {
        double v = 0.0;
        if (!value(routing.features[f], v)) {
          routable = false;
          break;
        }
        noteValue(routing.features[f], v);
        routingOverflow += overflow(set, routing.features[f], v, routing.min[f], routing.max[f]);
      }
      if (!routable) continue;
      for (std::size_t i = 0; i < x_.size(); ++i) noteValue(model.inputNames()[i], x_[i]);
      const GenericSurrogate::Coverage cov = model.coverageVector(x_, workspace);
      const bool jointStarved = cov.jointMeasured && cov.jointStarved;
      Verdict& verdict = verdicts[m];
      verdict.scorable = true;
      verdict.covered = cov.inDomain && !jointStarved && routingOverflow == 0.0;
      verdict.distance = routingOverflow;
      for (std::size_t i = 0; i < x_.size() && !cov.inDomain; ++i) {
        const std::string& input = model.inputNames()[i];
        if (std::find(cov.outOfDomainInputs.begin(), cov.outOfDomainInputs.end(), input) == cov.outOfDomainInputs.end()) continue;
        double lo = 0.0, hi = 0.0;
        verdict.distance += model.inputRange(i, &lo, &hi) ? overflow(set, input, x_[i], lo, hi) : cov.extrapolation;
      }
      if (jointStarved && cov.jointRadius > 0.0) {
        verdict.distance += (cov.jointDistance - cov.jointRadius) / cov.jointRadius;
      }
    }
    bool inEnvelope = true;
    for (const EnvelopeFeature& feature : envelope_[set]) {
      for (const auto& [name, v] : values_) {
        if (name == feature.name && !(v >= feature.lo && v <= feature.hi)) inEnvelope = false;
      }
    }
    decide(set, verdicts, inEnvelope);
  }
  return admitted_[stage] != 0;
}

}  // namespace trech::ml
