#include "trech/ml/PairInteraction.hpp"

#include "trech/ml/BoundedStep.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>

#include "trech/ml/GenericSurrogate.hpp"

namespace trech::ml {
namespace {

// Where one declared model input reads from, resolved ONCE per interact call
// (the same planning discipline as StateEvolution: the per-pair inner loop must
// be index arithmetic, not a string hash per input per pair).
struct InputSource {
  bool available = true;  // false: no declared fact or earlier producer
  bool constant = true;
  std::size_t slot = 0;
  double value = 0.0;
};

enum class OutputKind {
  kElementRate,       // d_<element field>_dt -> rate on both members
  kElementIncrement,  // add_<element field>  -> direct increment on both
  kPairRate,          // d_<pair field>_dt    -> rate on the pair's own state
  kPairAssign,        // set_<pair field>     -> assignment on the pair's state
  kMessage,           // to_a_<x> / to_b_<x>  -> one member's message sum
  kIntermediate       // anything else        -> per-pair context only
};

struct OutputTarget {
  OutputKind kind = OutputKind::kIntermediate;
  std::size_t index = 0;  // element/pair field index, working slot, or 2 * sum + member
};

struct PlannedStage {
  const PairStage* stage = nullptr;
  std::size_t traceIndex = 0;
  std::vector<InputSource> inputs;
  std::vector<OutputTarget> outputs;
  std::size_t pass = 0;
};

// One per-member message sum: who sends it, and after which pass it is final.
struct MessageSum {
  std::string name;
  std::vector<std::size_t> senders;  // planned indices
  std::size_t lastSenderPass = 0;
};

// One pair to evaluate.  `link` is the index into the caller's declared link
// list (and therefore into its per-pair state block), or kNoLink for a pair the
// neighbour search found.
constexpr std::size_t kNoLink = static_cast<std::size_t>(-1);

struct PairEntry {
  std::size_t a = 0;
  std::size_t b = 0;
  std::size_t link = kNoLink;
};

// Trech.Methods.PairInteraction.exchange_preserves_sum uses equal-and-opposite
// contributions. The two sums here and the later integration still round.
void accumulatePairContribution(double& a, double& b, double value, PairSymmetry symmetry) {
  a += value;
  b += symmetry == PairSymmetry::kSymmetric ? value : -value;
}

// The reserved per-call fact every operator may declare as an input: the
// bounded step it is being integrated over.
constexpr const char* kStepInputName = "dt";

// Reserved per-pair geometry inputs, in working-slot order.  `d*` is the raw
// separation b - a, `u*` its unit vector, `r` its length.  A pair whose members
// share a position reports r = 0 and a zero unit vector rather than a NaN.
constexpr const char* kGeometryInputNames[] = {"r",  "dx", "dy", "dz",
                                               "ux", "uy", "uz"};
constexpr std::size_t kGeometrySlots =
    sizeof(kGeometryInputNames) / sizeof(kGeometryInputNames[0]);

// Cell key for the uniform neighbour grid.  A hash collision merges two cells,
// which can only ADD candidates (every candidate is distance-filtered anyway);
// it can never hide a neighbour, so the pair set stays exact.
std::int64_t cellKey(long long ix, long long iy, long long iz) {
  const std::uint64_t h = static_cast<std::uint64_t>(ix) * 0x9e3779b97f4a7c15ull ^
                          static_cast<std::uint64_t>(iy) * 0xc2b2ae3d27d4eb4full ^
                          static_cast<std::uint64_t>(iz) * 0x165667b19e3779f9ull;
  return static_cast<std::int64_t>(h);
}

long long cellIndex(double coordinate, double size) {
  const double scaled = std::floor(coordinate / size);
  // Clamp absurd/non-finite coordinates into a representable cell rather than
  // invoking undefined conversion behaviour; the distance test still decides.
  if (!std::isfinite(scaled)) {
    return 0;
  }
  const double bounded = std::min(std::max(scaled, -1.0e12), 1.0e12);
  return static_cast<long long>(bounded);
}

}  // namespace

std::string PairInteraction::rateOutputName(const std::string& field) {
  return "d_" + field + "_dt";
}

std::string PairInteraction::incrementOutputName(const std::string& field) {
  return "add_" + field;
}

std::string PairInteraction::assignOutputName(const std::string& field) {
  return "set_" + field;
}

std::string PairInteraction::messageOutputName(int member, const std::string& name) {
  return (member == 0 ? "to_a_" : "to_b_") + name;
}

std::string PairInteraction::boundInputName(bool upper, const std::string& name) {
  return (upper ? "hi_" : "lo_") + name;
}

std::string PairInteraction::memberInputName(int member,
                                             const std::string& name) {
  return (member == 0 ? "a_" : "b_") + name;
}

std::string PairInteraction::pairKindName(const std::string& a,
                                          const std::string& b) {
  // Canonical (unordered): a pair of materials is the same interaction whichever
  // member the enumeration happened to call `a`.
  return a <= b ? a + "|" + b : b + "|" + a;
}

void PairInteraction::addStage(std::string name, DimensionScale scale,
                               const GenericSurrogate* model,
                               std::size_t pairKindIndex) {
  PairStage stage;
  stage.name = std::move(name);
  stage.scale = scale;
  stage.model = model;
  stage.pairKindIndex = pairKindIndex;
  stages_.push_back(std::move(stage));
}

PairInteractionResult PairInteraction::interact(
    const PairInteractionRequest& request) const {
  PairInteractionResult result;
  result.state = request.state;
  result.pairState = request.pairState;

  const std::size_t fieldCount = request.fields.size();
  const std::size_t auxCount = request.auxNames.size();
  const std::size_t pairFieldCount = request.pairFields.size();
  const std::size_t elementCount = request.elementCount;
  const std::size_t linkCount = request.links.size();
  if (fieldCount == 0 || elementCount == 0 ||
      request.state.size() < fieldCount * elementCount ||
      request.aux.size() < auxCount * elementCount ||
      request.pairState.size() < pairFieldCount * linkCount) {
    return result;  // malformed block: leave every caller array as-is
  }
  // Capacity-weighted fields: resolve each declared capacity to its aux column
  // and require a finite, positive capacity on every element. The exchanged
  // quantity is capacity x field, so a zero or negative capacity has no
  // meaning; refuse the whole request rather than guess.
  std::vector<std::size_t> capacityAux(fieldCount, kNoLink);
  for (std::size_t f = 0; f < fieldCount; ++f) {
    const PairElementField& field = request.fields[f];
    if (field.capacity.empty()) continue;
    const auto it = std::find(request.auxNames.begin(), request.auxNames.end(), field.capacity);
    bool valid = it != request.auxNames.end() && field.symmetry == PairSymmetry::kAntisymmetric;
    if (valid) {
      capacityAux[f] = static_cast<std::size_t>(it - request.auxNames.begin());
      for (std::size_t e = 0; valid && e < elementCount; ++e) {
        const double c = request.aux[e * auxCount + capacityAux[f]];
        valid = std::isfinite(c) && c > 0.0;
      }
    }
    if (!valid) ++result.invalidCapacities;
  }
  if (result.invalidCapacities > 0) return result;
  // Limited fields: an exchange can only be limited where it is antisymmetric.
  std::vector<std::size_t> limitedSlot(fieldCount, kNoLink);
  std::size_t limitedCount = 0;
  for (std::size_t f = 0; f < fieldCount; ++f) {
    if (!request.fields[f].limit) continue;
    if (request.fields[f].symmetry != PairSymmetry::kAntisymmetric) {
      ++result.invalidLimits;
      continue;
    }
    limitedSlot[f] = limitedCount++;
  }
  if (result.invalidLimits > 0) return result;

  // ---- build the canonical pair list --------------------------------------
  // Declared links first: they are topology the caller owns, are always
  // evaluated (a stretched bond is the interesting case, not one to drop), and
  // are the only pairs that carry state.
  std::vector<PairEntry> links;
  links.reserve(linkCount);
  for (std::size_t l = 0; l < linkCount; ++l) {
    std::size_t a = request.links[l].a;
    std::size_t b = request.links[l].b;
    if (a == b || a >= elementCount || b >= elementCount) {
      ++result.invalidLinks;
      continue;
    }
    if (a > b) {
      std::swap(a, b);  // canonical orientation: member `a` is the lower index
    }
    links.push_back({a, b, l});
  }
  std::stable_sort(links.begin(), links.end(),
                   [](const PairEntry& x, const PairEntry& y) {
                     return x.a != y.a ? x.a < y.a : x.b < y.b;
                   });
  {
    std::vector<PairEntry> unique;
    unique.reserve(links.size());
    for (const PairEntry& entry : links) {
      if (!unique.empty() && unique.back().a == entry.a &&
          unique.back().b == entry.b) {
        ++result.duplicateLinks;  // keep the first declaration's pair state
        continue;
      }
      unique.push_back(entry);
    }
    links.swap(unique);
  }

  // Dynamic neighbours: a uniform cell list at the caller's cutoff.  Scanning
  // `a` ascending and sorting each element's candidates makes the emitted list
  // globally sorted by (a, b) BY CONSTRUCTION, so neither the cell size nor the
  // hash-map layout can reorder the floating-point accumulation -- and a cap
  // truncates a canonical prefix rather than an arbitrary subset.
  std::vector<PairEntry> neighbors;
  const bool searchNeighbors =
      request.cutoff > 0.0 && request.positions.size() >= 3 * elementCount;
  if (searchNeighbors) {
    const double cutoff = request.cutoff;
    const double cutoff2 = cutoff * cutoff;
    std::unordered_map<std::int64_t, std::vector<std::size_t>> cells;
    cells.reserve(elementCount * 2);
    for (std::size_t e = 0; e < elementCount; ++e) {
      const double* p = &request.positions[3 * e];
      cells[cellKey(cellIndex(p[0], cutoff), cellIndex(p[1], cutoff),
                    cellIndex(p[2], cutoff))]
          .push_back(e);
    }
    std::vector<std::size_t> candidates;
    for (std::size_t a = 0; a < elementCount; ++a) {
      const double* pa = &request.positions[3 * a];
      const long long ix = cellIndex(pa[0], cutoff);
      const long long iy = cellIndex(pa[1], cutoff);
      const long long iz = cellIndex(pa[2], cutoff);
      candidates.clear();
      for (long long dx = -1; dx <= 1; ++dx) {
        for (long long dy = -1; dy <= 1; ++dy) {
          for (long long dz = -1; dz <= 1; ++dz) {
            const auto cell = cells.find(cellKey(ix + dx, iy + dy, iz + dz));
            if (cell == cells.end()) {
              continue;
            }
            for (const std::size_t b : cell->second) {
              if (b <= a) {
                continue;  // canonical (a < b): each pair enumerated once
              }
              const double* pb = &request.positions[3 * b];
              const double sx = pb[0] - pa[0];
              const double sy = pb[1] - pa[1];
              const double sz = pb[2] - pa[2];
              if (sx * sx + sy * sy + sz * sz <= cutoff2) {
                candidates.push_back(b);
              }
            }
          }
        }
      }
      std::sort(candidates.begin(), candidates.end());
      candidates.erase(std::unique(candidates.begin(), candidates.end()),
                       candidates.end());
      for (const std::size_t b : candidates) {
        if (request.maxNeighborPairs > 0 &&
            neighbors.size() >= request.maxNeighborPairs) {
          ++result.neighborPairsSkipped;  // counted in full, evaluated bounded
          continue;
        }
        neighbors.push_back({a, b, kNoLink});
      }
    }
    result.neighborPairsTruncated = result.neighborPairsSkipped > 0;
  }

  // Merge the two sorted lists, dropping a neighbour pair that is already a
  // declared link (a bond inside the cutoff is one pair, evaluated once).
  std::vector<PairEntry> pairs;
  pairs.reserve(links.size() + neighbors.size());
  {
    std::size_t li = 0;
    std::size_t ni = 0;
    auto before = [](const PairEntry& x, const PairEntry& y) {
      return x.a != y.a ? x.a < y.a : x.b < y.b;
    };
    while (li < links.size() || ni < neighbors.size()) {
      if (ni >= neighbors.size()) {
        pairs.push_back(links[li++]);
      } else if (li >= links.size()) {
        pairs.push_back(neighbors[ni++]);
      } else if (before(links[li], neighbors[ni])) {
        pairs.push_back(links[li++]);
      } else if (before(neighbors[ni], links[li])) {
        pairs.push_back(neighbors[ni++]);
      } else {
        pairs.push_back(links[li++]);  // same pair: the link wins (it has state)
        ++ni;
      }
    }
  }
  result.linkPairCount = links.size();
  result.neighborPairCount = pairs.size() - links.size();
  result.pairCount = pairs.size();
  if (pairs.empty()) {
    result.noPairs = true;
    return result;
  }

  // ---- order stages by scale band (registration order breaks ties) --------
  std::vector<const PairStage*> ordered;
  ordered.reserve(stages_.size());
  for (const PairStage& s : stages_) {
    ordered.push_back(&s);
  }
  std::stable_sort(ordered.begin(), ordered.end(),
                   [](const PairStage* x, const PairStage* y) {
                     return static_cast<int>(x->scale) < static_cast<int>(y->scale);
                   });

  // ---- working-vector layout ----------------------------------------------
  // pair state | geometry | a fields | b fields | a aux | b aux |
  // lo fields | hi fields | lo aux | hi aux | intermediates
  // Precedence when a name appears twice is pair state > member facts >
  // geometry > ordered member facts: the pair's own state is the most specific
  // meaning of a name. `lo_`/`hi_` are the smaller and larger of the two
  // members' values: facts of an UNORDERED pair, independent of which member
  // the canonical order calls `a`.
  const std::size_t geometryBase = pairFieldCount;
  const std::size_t memberFieldBase = geometryBase + kGeometrySlots;
  const std::size_t memberAuxBase = memberFieldBase + 2 * fieldCount;
  const std::size_t boundBase = memberAuxBase + 2 * auxCount;
  const std::size_t factEnd = boundBase + 2 * (fieldCount + auxCount);
  std::size_t workingSize = factEnd;

  std::unordered_map<std::string, std::size_t> slotOf;
  slotOf.reserve(pairFieldCount + kGeometrySlots + 2 * (fieldCount + auxCount) + 8);
  for (std::size_t p = 0; p < pairFieldCount; ++p) {
    slotOf.emplace(request.pairFields[p].name, p);
  }
  for (std::size_t f = 0; f < fieldCount; ++f) {
    slotOf.emplace(memberInputName(0, request.fields[f].name),
                   memberFieldBase + f);
    slotOf.emplace(memberInputName(1, request.fields[f].name),
                   memberFieldBase + fieldCount + f);
  }
  for (std::size_t a = 0; a < auxCount; ++a) {
    slotOf.emplace(memberInputName(0, request.auxNames[a]), memberAuxBase + a);
    slotOf.emplace(memberInputName(1, request.auxNames[a]),
                   memberAuxBase + auxCount + a);
  }
  for (std::size_t g = 0; g < kGeometrySlots; ++g) {
    slotOf.emplace(kGeometryInputNames[g], geometryBase + g);
  }
  for (std::size_t f = 0; f < fieldCount; ++f) {
    slotOf.emplace(boundInputName(false, request.fields[f].name), boundBase + f);
    slotOf.emplace(boundInputName(true, request.fields[f].name), boundBase + fieldCount + f);
  }
  for (std::size_t a = 0; a < auxCount; ++a) {
    slotOf.emplace(boundInputName(false, request.auxNames[a]), boundBase + 2 * fieldCount + a);
    slotOf.emplace(boundInputName(true, request.auxNames[a]), boundBase + 2 * fieldCount + auxCount + a);
  }

  // Per-member message sums: `to_a_x` with `to_b_x` from one model, read back as
  // `a_x`/`b_x`. Two slots each, never seeded by shared context: a sum is only
  // what this call's pairs sent. A name that is already a member fact is refused
  // (the outputs then stay unapplied intermediates).
  std::vector<MessageSum> sums;
  std::unordered_map<std::string, std::size_t> sumOf;
  for (const PairStage* stage : ordered) {
    if (!stage->model || !stage->model->loaded()) continue;
    const std::vector<std::string>& outputs = stage->model->outputNames();
    for (const std::string& out : outputs) {
      if (out.rfind("to_a_", 0) != 0 || out.size() == 5) continue;
      const std::string name = out.substr(5);
      if (std::find(outputs.begin(), outputs.end(), messageOutputName(1, name)) == outputs.end()) continue;
      if (sumOf.count(name)) continue;
      if (slotOf.count(memberInputName(0, name)) || slotOf.count(memberInputName(1, name))) continue;
      slotOf.emplace(memberInputName(0, name), workingSize++);
      slotOf.emplace(memberInputName(1, name), workingSize++);
      sumOf.emplace(name, sums.size());
      sums.push_back({name, {}, 0});
    }
  }
  const std::size_t sumBase = factEnd;
  const std::size_t sumEnd = workingSize;

  // ---- plan every stage, registering intermediates as they appear ---------
  std::vector<PlannedStage> planned;
  planned.reserve(ordered.size());
  result.stages.reserve(ordered.size());

  for (const PairStage* stage : ordered) {
    PairStageTrace trace;
    trace.model = stage->name;
    trace.scale = stage->scale;

    if (!stage->model || !stage->model->loaded() ||
        stage->model->inputNames().empty() ||
        stage->model->outputNames().empty()) {
      result.stages.push_back(std::move(trace));
      continue;  // graceful degradation, matching ScaleCascade/StateEvolution
    }

    PlannedStage plan;
    plan.stage = stage;
    plan.traceIndex = result.stages.size();

    const std::vector<std::string>& inputNames = stage->model->inputNames();
    plan.inputs.reserve(inputNames.size());
    for (const std::string& in : inputNames) {
      InputSource source;
      const auto slot = slotOf.find(in);
      if (slot != slotOf.end()) {
        source.constant = false;
        source.slot = slot->second;
      } else if (in == kStepInputName) {
        source.value = request.dt;
      } else {
        const auto shared = request.shared.find(in);
        if (shared != request.shared.end()) {
          source.value = shared->second;
        } else {
          source.available = false;
          trace.missingInputs.push_back(in);
        }
      }
      plan.inputs.push_back(source);
    }

    const std::vector<std::string>& outputNames = stage->model->outputNames();
    plan.outputs.reserve(outputNames.size());
    for (const std::string& out : outputNames) {
      OutputTarget target;
      bool applied = false;
      // Decode against the DECLARED field names rather than by string surgery,
      // so a field whose own name contains an affix cannot be misread.  Pair
      // state wins over element state, matching the input precedence.
      for (std::size_t p = 0; p < pairFieldCount && !applied; ++p) {
        const std::string& name = request.pairFields[p].name;
        if (out == rateOutputName(name)) {
          target.kind = OutputKind::kPairRate;
          target.index = p;
          trace.ratedPairFields.push_back(name);
          applied = true;
        } else if (out == assignOutputName(name)) {
          target.kind = OutputKind::kPairAssign;
          target.index = p;
          trace.assignedPairFields.push_back(name);
          applied = true;
        }
      }
      for (std::size_t f = 0; f < fieldCount && !applied; ++f) {
        const std::string& name = request.fields[f].name;
        if (out == rateOutputName(name)) {
          target.kind = OutputKind::kElementRate;
          target.index = f;
          trace.ratedElementFields.push_back(name);
          applied = true;
        } else if (out == incrementOutputName(name)) {
          target.kind = OutputKind::kElementIncrement;
          target.index = f;
          trace.incrementedElementFields.push_back(name);
          applied = true;
        }
      }
      if (!applied && !sums.empty() && out.size() > 5 &&
          (out.rfind("to_a_", 0) == 0 || out.rfind("to_b_", 0) == 0)) {
        const auto sum = sumOf.find(out.substr(5));
        const std::string partner = messageOutputName(out[3] == 'a' ? 1 : 0, out.substr(5));
        if (sum != sumOf.end() &&
            std::find(outputNames.begin(), outputNames.end(), partner) != outputNames.end()) {
          target.kind = OutputKind::kMessage;
          target.index = 2 * sum->second + (out[3] == 'a' ? 0 : 1);
          if (out[3] == 'a') {
            trace.messageOutputs.push_back(sum->first);
            sums[sum->second].senders.push_back(planned.size());
          }
          applied = true;
        }
      }
      if (!applied) {
        // An intermediate: it gets a working slot under its literal name so
        // higher-scale stages consume it like a cascade stage output.
        auto [it, inserted] = slotOf.emplace(out, workingSize);
        if (inserted) {
          ++workingSize;
        }
        target.kind = OutputKind::kIntermediate;
        target.index = it->second;
        trace.intermediateOutputs.push_back(out);
        // A field-directed name that updates nothing: a rate/increment for an
        // undeclared field, or `set_<element field>` -- many pairs cannot
        // assign one element a single value, so an assignment to a member field
        // is refused rather than being resolved by whichever pair came last.
        bool unapplied = out.rfind("add_", 0) == 0 && out.size() > 4;
        unapplied = unapplied || (out.rfind("d_", 0) == 0 && out.size() > 5 &&
                                  out.compare(out.size() - 3, 3, "_dt") == 0);
        unapplied = unapplied || (out.rfind("set_", 0) == 0 && out.size() > 4);
        unapplied = unapplied || ((out.rfind("to_a_", 0) == 0 || out.rfind("to_b_", 0) == 0) && out.size() > 5);
        if (unapplied) {
          trace.unappliedFieldOutputs.push_back(out);
        }
      }
      plan.outputs.push_back(target);
    }

    trace.domainMeasured = stage->model->domainMeasured();
    if (stage->pairKindIndex != kAnyElementKind &&
        stage->pairKindIndex < request.pairKindNames.size()) {
      trace.pairKind = request.pairKindNames[stage->pairKindIndex];
    }

    const std::vector<std::string>& bands = stage->model->trainedScaleBands();
    for (std::size_t bi = 0; bi < bands.size(); ++bi) {
      trace.trainedScale += (bi ? "," : "") + bands[bi];
    }
    if (!bands.empty() && stage->scale != DimensionScale::kUnscaled &&
        std::find(bands.begin(), bands.end(),
                  dimensionScaleName(stage->scale)) == bands.end()) {
      trace.scaleMismatch = true;
    }
    trace.hasHoldout = stage->model->hasHoldout();
    trace.holdoutR2 = stage->model->holdoutR2Min();
    trace.holdoutSamples = stage->model->holdoutSamples();
    trace.outputAccuracy = collectOutputAccuracy(*stage->model);

    planned.push_back(std::move(plan));
    result.stages.push_back(std::move(trace));
  }

  if (planned.empty()) {
    return result;  // every stage skipped: state untouched, traces recorded
  }

  // Contributions accumulate before application; neighbours never see a
  // half-updated element. Missing dependencies skip only the affected stage.
  std::vector<double> elementRates(elementCount * fieldCount, 0.0);
  std::vector<double> elementIncrements(elementCount * fieldCount, 0.0);
  // Limited fields keep each pair's own exchange (member a's receipt over the
  // step: increment + rate * dt; member b receives its negative) so the limiter
  // can scale it before the members' totals are formed.
  std::vector<double> pairExchange(limitedCount * pairs.size(), 0.0);
  auto recordExchange = [&](std::size_t pairIndex, std::size_t field, OutputKind kind, double value) {
    if (limitedSlot[field] == kNoLink) return;
    pairExchange[limitedSlot[field] * pairs.size() + pairIndex] +=
        kind == OutputKind::kElementRate ? value * request.dt : value;
  };
  std::vector<double> working(workingSize, 0.0);
  std::vector<unsigned char> available(workingSize, 0);
  // Shared context can seed an intermediate if its material-specific producer
  // does not run. Slots are reset per element/pair; another material's output
  // must never become an implicit constant for this one.
  std::vector<double> initialWorking(workingSize, 0.0);
  std::vector<unsigned char> initialAvailable(workingSize, 0);
  std::fill(initialAvailable.begin(),
            initialAvailable.begin() + factEnd, 1);
  for (const auto& [name, slot] : slotOf) {
    if (slot < sumEnd) continue;
    const auto fact = request.shared.find(name);
    if (fact != request.shared.end()) {
      initialWorking[slot] = fact->second;
      initialAvailable[slot] = 1;
    }
  }
  std::vector<double> pairRates(pairFieldCount, 0.0);
  std::vector<double> x;
  std::vector<double> y;
  // Reused across every element/pair inference in this call, so the
  // batched path allocates nothing per evaluation (same arithmetic).
  GenericSurrogate::Workspace workspace;
  std::vector<std::set<std::string>> outOfDomainUnion(planned.size());
  std::vector<std::set<std::string>> starvedUnion(planned.size());
  const bool havePositions = request.positions.size() >= 3 * elementCount;

  // Resolve each pair's material combination ONCE. The engine composes the
  // canonical name from the two members' kinds and looks it up in the caller's
  // declared pair-kind vocabulary, so a stage bound to `sand|melt` sees exactly
  // the grain-melt pairs however the enumeration ordered them.
  std::unordered_map<std::string, std::size_t> pairKindIndexOf;
  for (std::size_t i = 0; i < request.pairKindNames.size(); ++i) {
    pairKindIndexOf.emplace(request.pairKindNames[i], i);
  }
  const bool haveKinds = !request.elementKindIndex.empty() &&
                         !request.elementKindNames.empty() &&
                         !request.pairKindNames.empty();

  // ---- domain routing over canonical pairs --------------------------------
  DomainRouter router;
  if (request.routeByDomain) {
    std::vector<DomainRouterStage> routed;
    routed.reserve(planned.size());
    for (const PlannedStage& plan : planned) {
      DomainRouterStage stage;
      stage.name = plan.stage->name;
      stage.model = plan.stage->model;
      stage.scale = plan.stage->scale;
      stage.outputs = plan.stage->model->outputNames();
      stage.routable = plan.stage->pairKindIndex == kAnyElementKind;
      routed.push_back(std::move(stage));
    }
    router.plan(routed, pairs.size());
  }
  const bool routing = router.active();

  // ---- message passing: which pass each stage runs in ---------------------
  // A stage that reads a sum runs in a later pass than every stage that sends
  // it; stages that share an intermediate or a pair field keep their order; the
  // rivals of one routed set are decided together, so they share a pass. Numbers
  // start at 0 and rise only when a sum is not finished yet, which gives the
  // fewest passes (Trech.Methods.MessagePassing, sweeps_le and fixed_is_schedule).
  std::size_t passCount = 1;
  if (!sums.empty()) {
    const std::size_t n = planned.size();
    std::vector<std::vector<std::size_t>> readsOf(n);  // sums per stage
    std::vector<unsigned char> sends(n * sums.size(), 0);
    for (std::size_t m = 0; m < sums.size(); ++m)
      for (std::size_t p : sums[m].senders) sends[p * sums.size() + m] = 1;
    for (std::size_t p = 0; p < n; ++p) {
      for (const InputSource& src : planned[p].inputs) {
        if (src.constant || src.slot < sumBase || src.slot >= sumEnd) continue;
        const std::size_t m = (src.slot - sumBase) / 2;
        if (std::find(readsOf[p].begin(), readsOf[p].end(), m) == readsOf[p].end()) readsOf[p].push_back(m);
      }
    }
    // Plain order: the later of two stages that touch one per-pair slot (at
    // least one writing it) must not run in an earlier pass.
    std::vector<unsigned char> after(n * n, 0);  // after[p*n+q]: q not before p
    auto touches = [&](std::size_t p, std::size_t slot, bool write) {
      if (write) {
        for (const OutputTarget& out : planned[p].outputs)
          if ((out.kind == OutputKind::kIntermediate || out.kind == OutputKind::kPairAssign) && out.index == slot) return true;
        return false;
      }
      for (const InputSource& src : planned[p].inputs)
        if (!src.constant && src.slot == slot) return true;
      return false;
    };
    for (std::size_t p = 0; p < n; ++p) {
      for (std::size_t q = p + 1; q < n; ++q) {
        bool ordered2 = false;
        for (std::size_t s = 0; s < workingSize && !ordered2; ++s) {
          if (s >= pairFieldCount && s < sumEnd) { s = sumEnd - 1; continue; }
          const bool pw = touches(p, s, true), qw = touches(q, s, true);
          ordered2 = (pw && (qw || touches(q, s, false))) || (qw && touches(p, s, false));
        }
        if (ordered2) after[p * n + q] = 1;
        if (routing && router.setOf(p) != DomainRouter::kNoSet && router.setOf(p) == router.setOf(q))
          after[p * n + q] = after[q * n + p] = 1;
      }
    }
    // What each stage leads to, through order and through sums. A sum whose
    // sender depends on its reader, or sits in a higher band, cannot be read.
    std::vector<unsigned char> leads = after;
    for (std::size_t r = 0; r < n; ++r)
      for (std::size_t m : readsOf[r])
        for (std::size_t p : sums[m].senders) leads[p * n + r] = 1;
    for (std::size_t k = 0; k < n; ++k)
      for (std::size_t i = 0; i < n; ++i)
        if (leads[i * n + k])
          for (std::size_t j = 0; j < n; ++j) leads[i * n + j] |= leads[k * n + j];
    for (std::size_t r = 0; r < n; ++r) {
      std::vector<std::size_t>& reads = readsOf[r];
      for (std::size_t i = 0; i < reads.size();) {
        const MessageSum& sum = sums[reads[i]];
        bool readable = true;
        for (std::size_t p : sum.senders) {
          readable = readable && p != r && !leads[r * n + p] &&
                     static_cast<int>(planned[p].stage->scale) <= static_cast<int>(planned[r].stage->scale);
        }
        if (readable) { ++i; continue; }
        for (InputSource& src : planned[r].inputs) {
          if (!src.constant && src.slot >= sumBase && src.slot < sumEnd && (src.slot - sumBase) / 2 == reads[i])
            src.available = false;
        }
        reads.erase(reads.begin() + static_cast<std::ptrdiff_t>(i));
      }
    }
    // Longest path over the remaining (acyclic) dependencies.
    for (std::size_t round = 0, changed = 1; changed != 0 && round <= n; ++round) {
      changed = 0;
      for (std::size_t r = 0; r < n; ++r) {
        std::size_t pass = planned[r].pass;
        for (std::size_t m : readsOf[r])
          for (std::size_t p : sums[m].senders) pass = std::max(pass, planned[p].pass + 1);
        for (std::size_t p = 0; p < n; ++p)
          if (after[p * n + r]) pass = std::max(pass, planned[p].pass);
        if (pass != planned[r].pass) { planned[r].pass = pass; changed = 1; }
      }
    }
    for (std::size_t p = 0; p < n; ++p) {
      passCount = std::max(passCount, planned[p].pass + 1);
      result.stages[planned[p].traceIndex].pass = planned[p].pass;
    }
    for (MessageSum& sum : sums)
      for (std::size_t p : sum.senders) sum.lastSenderPass = std::max(sum.lastSenderPass, planned[p].pass);
  }
  result.passes = passCount;
  const std::size_t sumCount = sums.size();
  std::vector<double> sumValue(elementCount * sumCount, 0.0);
  std::vector<unsigned char> sumIncomplete(elementCount * sumCount, 0);
  std::vector<unsigned char> sumSent(pairs.size() * sumCount, 0);
  // What a pair carries from one pass to the next: its own state, the
  // intermediates, its rates, and the routing and arbitration bookkeeping.
  // Allocated only when there is a next pass.
  struct PairCarry {
    std::vector<double> values;
    std::vector<unsigned char> available;
    std::vector<double> rates;
    bool touched = false;
    DomainRouter::ElementState routed;
    std::vector<unsigned char> stageRan;
    std::vector<double> stageExtrapolation;
    std::vector<std::vector<double>> stageY;
  };
  std::vector<PairCarry> carry(passCount > 1 ? pairs.size() : 0);
  auto fillInputs = [&](std::size_t q, std::vector<double>& out) {
    const PlannedStage& plan = planned[q];
    out.resize(plan.inputs.size());
    for (std::size_t i = 0; i < plan.inputs.size(); ++i) {
      const InputSource& src = plan.inputs[i];
      if (!src.available || (!src.constant && !available[src.slot])) return false;
      out[i] = src.constant ? src.value : working[src.slot];
    }
    return true;
  };
  // A per-pair fact by name (member facts, geometry, pair state, an
  // intermediate already produced, or shared context): routing features read it.
  auto factOf = [&](const std::string& name, double& out) {
    const auto slot = slotOf.find(name);
    if (slot != slotOf.end()) {
      if (!available[slot->second]) return false;
      out = working[slot->second];
      return true;
    }
    const auto fact = request.shared.find(name);
    if (fact == request.shared.end()) return false;
    out = fact->second;
    return true;
  };

  // ---- rival arbitration bookkeeping (routing only) -----------------------
  // Per set: its planned members, the accumulating outputs >= 2 members
  // produce, and the union of the members' inputs (the arbiter's context).
  const bool arbitrating = routing && static_cast<bool>(request.arbitrateRivals);
  struct ArbitratedOutput {
    std::string name;
    OutputKind kind = OutputKind::kElementRate;
    std::size_t index = 0;
    std::vector<std::pair<std::size_t, std::size_t>> producers;  // (planned, output) over all stages
  };
  std::vector<std::string> rivalNames;
  std::vector<ArbitratedOutput> arbitrated;           // aligned with rivalNames
  std::vector<std::vector<std::size_t>> setMembers;   // planned indices
  std::vector<std::vector<std::size_t>> setOutputs;   // indices into arbitrated
  std::vector<std::vector<std::string>> setFeatures;
  std::vector<RivalCandidates> rivals;
  std::vector<unsigned char> stageRan(planned.size(), 0);
  std::vector<double> stageExtrapolation(planned.size(), 0.0);
  std::vector<std::vector<double>> stageY(planned.size());
  if (arbitrating) {
    for (std::size_t p = 0; p < planned.size(); ++p) {
      const std::size_t set = router.setOf(p);
      if (set == DomainRouter::kNoSet) continue;
      if (set >= setMembers.size()) setMembers.resize(set + 1);
      setMembers[set].push_back(p);
    }
    std::map<std::string, std::size_t> perSetCount;
    std::vector<std::set<std::string>> shared(setMembers.size());
    for (std::size_t sIdx = 0; sIdx < setMembers.size(); ++sIdx) {
      std::map<std::string, std::size_t> count;
      for (std::size_t p : setMembers[sIdx]) {
        const auto& names = planned[p].stage->model->outputNames();
        for (std::size_t o = 0; o < names.size(); ++o) {
          const OutputKind k = planned[p].outputs[o].kind;
          if (k == OutputKind::kElementRate || k == OutputKind::kElementIncrement || k == OutputKind::kPairRate)
            ++count[names[o]];
        }
      }
      for (const auto& [name, n] : count) if (n >= 2) shared[sIdx].insert(name);
    }
    std::set<std::string> all;
    for (const auto& set : shared) all.insert(set.begin(), set.end());
    rivalNames.assign(all.begin(), all.end());
    arbitrated.resize(rivalNames.size());
    for (std::size_t k = 0; k < rivalNames.size(); ++k) {
      arbitrated[k].name = rivalNames[k];
      for (std::size_t p = 0; p < planned.size(); ++p) {
        const auto& names = planned[p].stage->model->outputNames();
        for (std::size_t o = 0; o < names.size(); ++o) {
          if (names[o] != rivalNames[k]) continue;
          arbitrated[k].kind = planned[p].outputs[o].kind;
          arbitrated[k].index = planned[p].outputs[o].index;
          arbitrated[k].producers.emplace_back(p, o);
        }
      }
    }
    rivals.resize(setMembers.size());
    setOutputs.resize(setMembers.size());
    setFeatures.resize(setMembers.size());
    for (std::size_t sIdx = 0; sIdx < setMembers.size(); ++sIdx) {
      RivalCandidates& rc = rivals[sIdx];
      rc.set = sIdx;
      std::set<std::string> inputs;
      for (std::size_t p : setMembers[sIdx]) {
        rc.members.push_back(planned[p].stage->name);
        const auto& in = planned[p].stage->model->inputNames();
        inputs.insert(in.begin(), in.end());
      }
      for (const std::string& name : shared[sIdx]) {
        const std::size_t k = static_cast<std::size_t>(
            std::lower_bound(rivalNames.begin(), rivalNames.end(), name) - rivalNames.begin());
        setOutputs[sIdx].push_back(k);
        rc.fields.push_back(k);
      }
      setFeatures[sIdx].assign(inputs.begin(), inputs.end());
      rc.featureNames = setFeatures[sIdx];
    }
  }
  // A per-pair fact for the arbiter's context (0 when the pair has none).
  auto contextValue = [&](const std::string& name) {
    double v = 0.0;
    if (factOf(name, v)) return v;
    return name == kStepInputName ? request.dt : 0.0;
  };

  // Pair state integrates after arbitration (a chosen rival may change a
  // pair rate); the arithmetic is unchanged.
  std::vector<double> linkBase(request.links.size() * pairFieldCount, 0.0);
  std::vector<double> linkRates(request.links.size() * pairFieldCount, 0.0);
  std::vector<unsigned char> linkTouched(request.links.size(), 0);

  for (std::size_t pass = 0; pass < passCount; ++pass) {
  for (std::size_t pairIndex = 0; pairIndex < pairs.size(); ++pairIndex) {
    const PairEntry& pair = pairs[pairIndex];
    std::size_t pairKind = kAnyElementKind;
    if (haveKinds) {
      const std::size_t ka = pair.a < request.elementKindIndex.size()
                                 ? request.elementKindIndex[pair.a]
                                 : kAnyElementKind;
      const std::size_t kb = pair.b < request.elementKindIndex.size()
                                 ? request.elementKindIndex[pair.b]
                                 : kAnyElementKind;
      if (ka < request.elementKindNames.size() &&
          kb < request.elementKindNames.size()) {
        const auto it = pairKindIndexOf.find(
            pairKindName(request.elementKindNames[ka],
                         request.elementKindNames[kb]));
        if (it != pairKindIndexOf.end()) {
          pairKind = it->second;
        } else {
          pairKind = request.pairKindNames.size();  // declared by nobody
        }
      }
    }
    working = initialWorking;
    available = initialAvailable;
    const std::size_t aBase = pair.a * fieldCount;
    const std::size_t bBase = pair.b * fieldCount;
    for (std::size_t p = 0; p < pairFieldCount; ++p) {
      working[p] = pair.link == kNoLink
                       ? 0.0
                       : request.pairState[pair.link * pairFieldCount + p];
      available[p] = pair.link != kNoLink;
      pairRates[p] = 0.0;
    }
    double sx = 0.0;
    double sy = 0.0;
    double sz = 0.0;
    if (havePositions) {
      const double* pa = &request.positions[3 * pair.a];
      const double* pb = &request.positions[3 * pair.b];
      sx = pb[0] - pa[0];
      sy = pb[1] - pa[1];
      sz = pb[2] - pa[2];
    }
    const double r = std::sqrt(sx * sx + sy * sy + sz * sz);
    const double inv = r > 0.0 ? 1.0 / r : 0.0;
    std::fill(available.begin() + geometryBase,
              available.begin() + geometryBase + kGeometrySlots, havePositions);
    working[geometryBase + 0] = r;
    working[geometryBase + 1] = sx;
    working[geometryBase + 2] = sy;
    working[geometryBase + 3] = sz;
    working[geometryBase + 4] = sx * inv;
    working[geometryBase + 5] = sy * inv;
    working[geometryBase + 6] = sz * inv;
    for (std::size_t f = 0; f < fieldCount; ++f) {
      working[memberFieldBase + f] = request.state[aBase + f];
      working[memberFieldBase + fieldCount + f] = request.state[bBase + f];
    }
    for (std::size_t a = 0; a < auxCount; ++a) {
      working[memberAuxBase + a] = request.aux[pair.a * auxCount + a];
      working[memberAuxBase + auxCount + a] = request.aux[pair.b * auxCount + a];
    }
    for (std::size_t f = 0; f < fieldCount; ++f) {
      const double va = request.state[aBase + f], vb = request.state[bBase + f];
      working[boundBase + f] = std::min(va, vb);
      working[boundBase + fieldCount + f] = std::max(va, vb);
    }
    for (std::size_t a = 0; a < auxCount; ++a) {
      const double va = request.aux[pair.a * auxCount + a], vb = request.aux[pair.b * auxCount + a];
      working[boundBase + 2 * fieldCount + a] = std::min(va, vb);
      working[boundBase + 2 * fieldCount + auxCount + a] = std::max(va, vb);
    }

    bool touched = false;
    if (pass == 0) {
      if (routing) router.beginElement();
      if (arbitrating) std::fill(stageRan.begin(), stageRan.end(), 0);
    } else {
      PairCarry& kept = carry[pairIndex];
      std::copy_n(kept.values.begin(), pairFieldCount, working.begin());
      std::copy_n(kept.available.begin(), pairFieldCount, available.begin());
      std::copy(kept.values.begin() + static_cast<std::ptrdiff_t>(pairFieldCount), kept.values.end(),
                working.begin() + static_cast<std::ptrdiff_t>(sumEnd));
      std::copy(kept.available.begin() + static_cast<std::ptrdiff_t>(pairFieldCount), kept.available.end(),
                available.begin() + static_cast<std::ptrdiff_t>(sumEnd));
      pairRates = kept.rates;
      touched = kept.touched;
      if (routing) router.resume(kept.routed);
      if (arbitrating) {
        stageRan.swap(kept.stageRan);
        stageExtrapolation.swap(kept.stageExtrapolation);
        stageY.swap(kept.stageY);
      }
    }
    for (std::size_t m = 0; m < sumCount; ++m) {
      if (sums[m].lastSenderPass >= pass) continue;  // still being collected
      const std::size_t ia = pair.a * sumCount + m, ib = pair.b * sumCount + m;
      working[sumBase + 2 * m] = sumValue[ia];
      working[sumBase + 2 * m + 1] = sumValue[ib];
      available[sumBase + 2 * m] = sumIncomplete[ia] == 0;
      available[sumBase + 2 * m + 1] = sumIncomplete[ib] == 0;
    }
    for (std::size_t pi = 0; pi < planned.size(); ++pi) {
      const PlannedStage& plan = planned[pi];
      if (plan.pass != pass) continue;
      if (plan.stage->pairKindIndex != kAnyElementKind &&
          plan.stage->pairKindIndex != pairKind) {
        continue;  // another material combination's interaction
      }
      if (routing && !router.admits(pi, fillInputs, factOf, workspace)) {
        continue;  // a rival law whose trained domain does not cover this pair
      }
      auto& trace = result.stages[plan.traceIndex];
      bool ready = true;
      x.resize(plan.inputs.size());
      for (std::size_t i = 0; i < plan.inputs.size(); ++i) {
        const InputSource& src = plan.inputs[i];
        if (!src.available || (!src.constant && !available[src.slot])) {
          const auto& name = plan.stage->model->inputNames()[i];
          if (std::find(trace.missingInputs.begin(), trace.missingInputs.end(), name) ==
              trace.missingInputs.end()) {
            trace.missingInputs.push_back(name);
          }
          ready = false;
        }
        x[i] = src.constant ? src.value : working[src.slot];
      }
      if (!ready) continue;
      y.resize(plan.outputs.size());
      if (!plan.stage->model->predictInto(x.data(), x.size(), y.data(),
                                          y.size(), workspace)) {
        continue;  // a stage that cannot evaluate contributes nothing
      }

      const GenericSurrogate::Coverage cov =
          plan.stage->model->coverageVector(x, workspace);
      if (!cov.inDomain) {
        ++trace.pairsOutOfDomain;
        ++result.outOfDomainInferenceCount;
        for (const std::string& name : cov.outOfDomainInputs) {
          outOfDomainUnion[pi].insert(name);
        }
      }
      if (!cov.starvedInputs.empty() || cov.jointStarved) {
        ++result.starvedInferenceCount;
      }
      if (trace.scaleMismatch) {
        ++result.scaleMismatchedInferenceCount;
      }
      trace.jointMeasured = cov.jointMeasured;
      if (cov.jointStarved) {
        ++trace.pairsJointStarved;
      }
      trace.maxJointDistance =
          std::max(trace.maxJointDistance, cov.jointDistance);
      if (!cov.starvedInputs.empty()) {
        ++trace.pairsStarved;
        for (const std::string& name : cov.starvedInputs) {
          starvedUnion[pi].insert(name);
        }
      }
      trace.maxExtrapolation = std::max(trace.maxExtrapolation, cov.extrapolation);
      trace.maxStandardizedDeviation =
          std::max(trace.maxStandardizedDeviation, cov.maxStandardizedDeviation);

      for (std::size_t o = 0; o < plan.outputs.size(); ++o) {
        const OutputTarget& target = plan.outputs[o];
        const double value = y[o];
        switch (target.kind) {
          case OutputKind::kElementRate:
          case OutputKind::kElementIncrement: {
            std::vector<double>& sink = target.kind == OutputKind::kElementRate
                                            ? elementRates
                                            : elementIncrements;
            accumulatePairContribution(sink[aBase + target.index], sink[bBase + target.index],
                                       value, request.fields[target.index].symmetry);
            recordExchange(pairIndex, target.index, target.kind, value);
            break;
          }
          case OutputKind::kPairRate:
            pairRates[target.index] += value;  // stages accumulate on one field
            break;
          case OutputKind::kPairAssign:
            working[target.index] = value;  // visible to higher-scale stages
            available[target.index] = 1;
            break;
          case OutputKind::kIntermediate:
            working[target.index] = value;
            available[target.index] = 1;
            break;
          case OutputKind::kMessage: {
            const std::size_t m = target.index / 2;
            sumValue[(target.index % 2 == 0 ? pair.a : pair.b) * sumCount + m] += value;
            sumSent[pairIndex * sumCount + m] = 1;
            break;
          }
        }
      }
      if (arbitrating) {
        stageRan[pi] = 1;
        stageExtrapolation[pi] = cov.extrapolation;
        stageY[pi] = y;
      }
      if (!trace.ran) {
        trace.ran = true;
        ++result.stagesRun;
        if (trace.scaleMismatch) ++result.stagesScaleMismatched;
      }
      touched = true;
      ++trace.pairsMatched;
      ++result.inferenceCount;
    }
    if (pass + 1 < passCount) {
      PairCarry& kept = carry[pairIndex];
      kept.values.assign(working.begin(), working.begin() + static_cast<std::ptrdiff_t>(pairFieldCount));
      kept.values.insert(kept.values.end(), working.begin() + static_cast<std::ptrdiff_t>(sumEnd), working.end());
      kept.available.assign(available.begin(), available.begin() + static_cast<std::ptrdiff_t>(pairFieldCount));
      kept.available.insert(kept.available.end(), available.begin() + static_cast<std::ptrdiff_t>(sumEnd), available.end());
      kept.rates = pairRates;
      kept.touched = touched;
      if (routing) kept.routed = router.suspend();
      if (arbitrating) {
        kept.stageRan = stageRan;
        kept.stageExtrapolation = stageExtrapolation;
        kept.stageY = stageY;
      }
      continue;
    }
    if (routing) router.endElement(pairIndex);

    // The pair's own state integrates once, after arbitration (below).
    if (touched && pair.link != kNoLink && pairFieldCount > 0) {
      const std::size_t base = pair.link * pairFieldCount;
      for (std::size_t p = 0; p < pairFieldCount; ++p) {
        linkBase[base + p] = working[p];
        linkRates[base + p] = pairRates[p];
      }
      linkTouched[pair.link] = 1;
    }

    // Sets where two or more rivals ran on this pair: the pair's total on each
    // arbitrated output with every rival alone, then the cooperating sum.
    for (std::size_t sIdx = 0; arbitrating && sIdx < rivals.size(); ++sIdx) {
      std::size_t ran = 0;
      for (std::size_t p : setMembers[sIdx]) ran += stageRan[p];
      if (ran < 2 || setOutputs[sIdx].empty()) continue;
      RivalCandidates& rc = rivals[sIdx];
      const std::size_t M = rc.members.size();
      rc.elements.push_back(pairIndex);
      std::vector<double> total(setOutputs[sIdx].size(), 0.0), setSum(setOutputs[sIdx].size(), 0.0);
      for (std::size_t j = 0; j < setOutputs[sIdx].size(); ++j) {
        for (const auto& [p, o] : arbitrated[setOutputs[sIdx][j]].producers) {
          if (!stageRan[p]) continue;
          total[j] += stageY[p][o];
          if (std::find(setMembers[sIdx].begin(), setMembers[sIdx].end(), p) != setMembers[sIdx].end())
            setSum[j] += stageY[p][o];
        }
      }
      for (std::size_t m = 0; m < M; ++m) {
        const std::size_t p = setMembers[sIdx][m];
        for (std::size_t j = 0; j < setOutputs[sIdx].size(); ++j) {
          if (!stageRan[p]) { rc.totals.push_back(std::numeric_limits<double>::quiet_NaN()); continue; }
          double own = 0.0;
          for (const auto& [q, o] : arbitrated[setOutputs[sIdx][j]].producers)
            if (q == p) own += stageY[p][o];
          rc.totals.push_back(total[j] - setSum[j] + own);
        }
        rc.extrapolation.push_back(stageRan[p] ? stageExtrapolation[p]
                                               : std::numeric_limits<double>::quiet_NaN());
      }
      rc.totals.insert(rc.totals.end(), total.begin(), total.end());
      for (const std::string& name : setFeatures[sIdx]) rc.features.push_back(contextValue(name));
    }
  }
    // A sum is final after its last sender's pass. A pair that sent nothing
    // leaves both of its members' sums incomplete.
    for (std::size_t m = 0; m < sumCount; ++m) {
      if (sums[m].lastSenderPass != pass) continue;
      for (std::size_t p = 0; p < pairs.size(); ++p) {
        if (sumSent[p * sumCount + m]) continue;
        sumIncomplete[pairs[p].a * sumCount + m] = 1;
        sumIncomplete[pairs[p].b * sumCount + m] = 1;
      }
    }
  }  // passes
  for (std::size_t m = 0; m < sumCount; ++m) {
    PairMessageSum sum;
    sum.name = sums[m].name;
    for (std::size_t p : sums[m].senders) sum.senders.push_back(planned[p].stage->name);
    for (std::size_t e = 0; e < elementCount; ++e) sum.elementsIncomplete += sumIncomplete[e * sumCount + m];
    result.messageSums.push_back(std::move(sum));
  }

  // ---- arbitration: a chosen candidate replaces the pair's set total --------
  if (arbitrating) {
    std::vector<RivalCandidates> pending;
    std::vector<std::size_t> pendingSet;
    for (std::size_t sIdx = 0; sIdx < rivals.size(); ++sIdx) {
      if (rivals[sIdx].elements.empty()) continue;
      rivals[sIdx].choice.assign(rivals[sIdx].elements.size(), -1);
      pending.push_back(std::move(rivals[sIdx]));
      pendingSet.push_back(sIdx);
    }
    if (!pending.empty()) {
      std::vector<PairLink> canonical;
      canonical.reserve(pairs.size());
      for (const PairEntry& pair : pairs) canonical.push_back({pair.a, pair.b});
      request.arbitrateRivals(canonical, rivalNames, pending);
      for (std::size_t i = 0; i < pending.size(); ++i) {
        const RivalCandidates& rc = pending[i];
        const std::vector<std::size_t>& outs = setOutputs[pendingSet[i]];
        const std::size_t C = rc.candidates(), K = outs.size(), M = rc.members.size();
        for (std::size_t j = 0; j < rc.elements.size(); ++j) {
          const int c = j < rc.choice.size() ? rc.choice[j] : -1;
          if (c < 0 || static_cast<std::size_t>(c) >= C) continue;
          const PairEntry& pair = pairs[rc.elements[j]];
          for (std::size_t k = 0; k < K; ++k) {
            const double chosen = rc.totals[(j * C + static_cast<std::size_t>(c)) * K + k];
            const double delta = chosen - rc.totals[(j * C + M) * K + k];
            if (!std::isfinite(delta) || delta == 0.0) continue;
            const ArbitratedOutput& out = arbitrated[outs[k]];
            if (out.kind == OutputKind::kPairRate) {
              if (pair.link != kNoLink) linkRates[pair.link * pairFieldCount + out.index] += delta;
              continue;
            }
            std::vector<double>& sink = out.kind == OutputKind::kElementRate ? elementRates : elementIncrements;
            accumulatePairContribution(sink[pair.a * fieldCount + out.index],
                                       sink[pair.b * fieldCount + out.index], delta,
                                       request.fields[out.index].symmetry);
            recordExchange(rc.elements[j], out.index, out.kind, delta);
          }
        }
      }
      result.rivals = std::move(pending);
    }
  }

  // Integrate each touched link's own state once, at the bounded step the
  // caller chose, then apply its declared bounds. Only a declared link persists.
  // Lean pair Trech.Methods.Evolve (include/trech/ml/BoundedStep.hpp).
  for (std::size_t l = 0; l < request.links.size(); ++l) {
    if (!linkTouched[l]) continue;
    const std::size_t base = l * pairFieldCount;
    for (std::size_t p = 0; p < pairFieldCount; ++p) {
      const PairStateField& field = request.pairFields[p];
      result.pairState[base + p] = boundedEulerStep(
          linkBase[base + p], linkRates[base + p], request.dt, field.minValue, field.maxValue);
      if (nonFiniteStep(linkRates[base + p] * request.dt, result.pairState[base + p])) ++result.nonFiniteSteps;
    }
  }

  // ---- limit the exchanges of `limit` fields (Zalesak) ----------------------
  // Lean pair: Trech.Methods.PairInteraction (limited_receipts_sum_zero,
  // limited_gain_within_room, limited_loss_within_room, within_*_bound).
  if (limitedCount > 0) {
    std::vector<double> gain(elementCount), loss(elementCount);
    std::vector<double> allowGain(elementCount), allowLoss(elementCount);
    for (std::size_t f = 0; f < fieldCount; ++f) {
      if (limitedSlot[f] == kNoLink) continue;
      const PairElementField& field = request.fields[f];
      double* exchange = &pairExchange[limitedSlot[f] * pairs.size()];
      std::fill(gain.begin(), gain.end(), 0.0);
      std::fill(loss.begin(), loss.end(), 0.0);
      for (std::size_t p = 0; p < pairs.size(); ++p) {
        const double q = exchange[p];
        if (!std::isfinite(q)) continue;  // counted as non-finite below, never limited
        if (q > 0.0) { gain[pairs[p].a] += q; loss[pairs[p].b] += q; }
        else if (q < 0.0) { loss[pairs[p].a] -= q; gain[pairs[p].b] -= q; }
      }
      for (std::size_t e = 0; e < elementCount; ++e) {
        const double value = request.state[e * fieldCount + f];
        const double capacity = capacityAux[f] != kNoLink ? request.aux[e * auxCount + capacityAux[f]] : 1.0;
        // Room to each bound in the exchanged quantity; a member already past a
        // bound has none in that direction.
        const double up = std::max(0.0, (field.maxValue - value) * capacity);
        const double down = std::max(0.0, (value - field.minValue) * capacity);
        allowGain[e] = gain[e] > up ? up / gain[e] : 1.0;
        allowLoss[e] = loss[e] > down ? down / loss[e] : 1.0;
      }
      for (std::size_t e = 0; e < elementCount; ++e) {
        elementIncrements[e * fieldCount + f] = 0.0;
        elementRates[e * fieldCount + f] = 0.0;
      }
      for (std::size_t p = 0; p < pairs.size(); ++p) {
        const std::size_t a = pairs[p].a, b = pairs[p].b;
        double q = exchange[p];
        if (std::isfinite(q) && q != 0.0) {
          const double k = q > 0.0 ? std::min(allowGain[a], allowLoss[b])
                                   : std::min(allowLoss[a], allowGain[b]);
          if (k < 1.0) {
            ++result.limitedExchanges;
            result.minLimitFactor = std::min(result.minLimitFactor, k);
            q *= k;
          }
        }
        accumulatePairContribution(elementIncrements[a * fieldCount + f],
                                   elementIncrements[b * fieldCount + f], q, field.symmetry);
      }
    }
  }

  // ---- apply the accumulated element contributions ------------------------
  for (std::size_t e = 0; e < elementCount; ++e) {
    const std::size_t base = e * fieldCount;
    for (std::size_t f = 0; f < fieldCount; ++f) {
      double delta =
          elementIncrements[base + f] + elementRates[base + f] * request.dt;
      // A capacity-weighted field accumulated the exchanged quantity; each
      // member converts its own net receipt back into the field with its own
      // capacity. Trech.Methods.PairInteraction.capacity_exchange_preserves_weighted_sum.
      if (capacityAux[f] != kNoLink) delta /= request.aux[e * auxCount + capacityAux[f]];
      if (delta == 0.0) {
        continue;  // an element no pair touched keeps its value bit-for-bit
      }
      const PairElementField& field = request.fields[f];
      result.state[base + f] =
          clampToBounds(request.state[base + f] + delta, field.minValue, field.maxValue);
      if (nonFiniteStep(delta, result.state[base + f])) ++result.nonFiniteSteps;
    }
  }

  for (std::size_t pi = 0; pi < planned.size(); ++pi) {
    PairStageTrace& trace = result.stages[planned[pi].traceIndex];
    trace.outOfDomainInputs.assign(outOfDomainUnion[pi].begin(),
                                   outOfDomainUnion[pi].end());
    trace.starvedInputs.assign(starvedUnion[pi].begin(), starvedUnion[pi].end());
    if (trace.pairsOutOfDomain > 0) {
      ++result.stagesExtrapolating;
    }
    // Both starvation signals mean the same thing -- guessing in a region
    // training never populated -- so they share the run-level count.
    if (trace.pairsStarved > 0 || trace.pairsJointStarved > 0) {
      ++result.stagesStarved;
    }
    std::sort(trace.ratedElementFields.begin(), trace.ratedElementFields.end());
    std::sort(trace.incrementedElementFields.begin(),
              trace.incrementedElementFields.end());
    std::sort(trace.ratedPairFields.begin(), trace.ratedPairFields.end());
    std::sort(trace.assignedPairFields.begin(), trace.assignedPairFields.end());
    std::sort(trace.intermediateOutputs.begin(), trace.intermediateOutputs.end());
    std::sort(trace.messageOutputs.begin(), trace.messageOutputs.end());
    std::sort(trace.unappliedFieldOutputs.begin(),
              trace.unappliedFieldOutputs.end());
    std::sort(trace.missingInputs.begin(), trace.missingInputs.end());
  }

  if (routing) {
    result.routing = router.finish();
    result.pairs.reserve(pairs.size());
    for (const PairEntry& pair : pairs) result.pairs.push_back({pair.a, pair.b});
  }
  result.ran = result.inferenceCount > 0;
  return result;
}

}  // namespace trech::ml
