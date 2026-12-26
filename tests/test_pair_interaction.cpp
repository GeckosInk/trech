#include "TemporaryDirectory.hpp"

// Unit test for PairInteraction: the engine-side pair/neighbour inference
// operator that replaces hand-written force/bond/neighbour-sum loops in
// scenario JavaScript.  Covers the deterministic cell list and canonical pair
// ordering, equal-and-opposite vs shared accumulation, the reserved geometry /
// member / dt inputs, persistent per-pair (bond) state, declared bounds,
// missing-input and unapplied-output reporting, aggregated per-pair coverage,
// pair-count-bounded search, invalid/duplicate link reporting, and graceful
// skipping of unloaded stages.  Geant4-free: builds tiny generic surrogates
// from temp JSON files.

#include "trech/ml/PairInteraction.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "trech/ml/GenericSurrogate.hpp"
#include "trech/ml/RivalArbitration.hpp"

namespace {

int failures = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++failures;
  }
}

bool approx(double a, double b, double tol = 1e-9) {
  return std::abs(a - b) <= tol;
}

std::string jsonStringArray(const std::vector<std::string>& items) {
  std::string out = "[";
  for (std::size_t i = 0; i < items.size(); ++i) {
    out += "\"" + items[i] + "\"";
    if (i + 1 < items.size()) out += ",";
  }
  return out + "]";
}

// A one-layer linear generic model with unit scaling:
//   out_o = bias[o] + sum_i weights[o][i] * in_i
// `radius` >= 0 attaches a MEASURED per-input training hull so coverage is
// precisely controllable; a negative radius leaves the model hull-free.
std::unique_ptr<trech::ml::GenericSurrogate> makeLinear(
    const std::string& file, const std::vector<std::string>& in,
    const std::vector<std::string>& out,
    const std::vector<std::vector<double>>& weights,
    const std::vector<double>& bias, double radius = -1.0,
    const std::string& metadata = "") {
  std::string wjson = "[";
  for (std::size_t o = 0; o < weights.size(); ++o) {
    wjson += "[";
    for (std::size_t i = 0; i < weights[o].size(); ++i) {
      wjson += std::to_string(weights[o][i]);
      if (i + 1 < weights[o].size()) wjson += ",";
    }
    wjson += "]";
    if (o + 1 < weights.size()) wjson += ",";
  }
  wjson += "]";
  std::string bjson = "[";
  for (std::size_t o = 0; o < bias.size(); ++o) {
    bjson += std::to_string(bias[o]);
    if (o + 1 < bias.size()) bjson += ",";
  }
  bjson += "]";
  std::string means = "[", stds = "[", radii = "[";
  for (std::size_t i = 0; i < in.size(); ++i) {
    means += "0.0";
    stds += "1.0";
    radii += std::to_string(radius);
    if (i + 1 < in.size()) {
      means += ",";
      stds += ",";
      radii += ",";
    }
  }
  means += "]";
  stds += "]";
  radii += "]";

  static const trech::test::TemporaryDirectory directory;
  const std::string path = (directory.path() / file).string();
  {
    std::ofstream f(path);
    f << "{\"model\":\"generic_surrogate_v1\","
      << "\"input_features\":" << jsonStringArray(in) << ","
      << "\"output_features\":" << jsonStringArray(out) << ","
      << "\"input_mean\":" << means << ",\"input_std\":" << stds << ",";
    if (radius >= 0.0) {
      f << "\"input_domain\":{\"standardized_radius\":" << radii << "},";
    }
    f << metadata << "\"layers\":[{\"weights\":" << wjson << ",\"bias\":" << bjson
      << ",\"activation\":\"none\"}]}";
  }
  auto m = std::make_unique<trech::ml::GenericSurrogate>();
  m->load(path);
  std::remove(path.c_str());
  return m;
}

// Three elements on a line at x = 0, 1, 5 with one field (heat) and one aux
// (mass).  Cutoff 2 therefore sees exactly one pair: (0,1).
trech::ml::PairInteractionRequest lineRequest(double dt) {
  using trech::ml::PairElementField;
  using trech::ml::PairSymmetry;
  trech::ml::PairInteractionRequest req;
  req.elementCount = 3;
  req.fields.push_back({"heat", PairSymmetry::kAntisymmetric, -1e9, 1e9});
  req.auxNames.push_back("mass");
  req.state = {10.0, 4.0, 100.0};
  req.aux = {2.0, 3.0, 5.0};
  req.positions = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 5.0, 0.0, 0.0};
  req.cutoff = 2.0;
  req.dt = dt;
  return req;
}

}  // namespace

int main() {
  using trech::ml::DimensionScale;
  using trech::ml::PairElementField;
  using trech::ml::PairInteraction;
  using trech::ml::PairInteractionRequest;
  using trech::ml::PairInteractionResult;
  using trech::ml::PairStateField;
  using trech::ml::PairSymmetry;

  // The naming convention is engine-owned and exposed, so callers/trainers
  // agree with the engine instead of guessing.
  expect(PairInteraction::rateOutputName("heat") == "d_heat_dt", "rate name");
  expect(PairInteraction::incrementOutputName("rho") == "add_rho", "add name");
  expect(PairInteraction::assignOutputName("rest") == "set_rest", "assign name");
  expect(PairInteraction::memberInputName(0, "mass") == "a_mass", "a_ name");
  expect(PairInteraction::memberInputName(1, "mass") == "b_mass", "b_ name");

  // --- 1. equal-and-opposite exchange over one cutoff pair ------------------
  // A "conduction" stage: rate = 0.5 * (b_heat - a_heat).  Element 0 is hotter
  // than 1, so 0 must LOSE exactly what 1 gains; element 2 is out of range and
  // must stay bit-identical.
  {
    auto model = makeLinear("pi_conduct.json", {"a_heat", "b_heat"},
                            {"d_heat_dt"}, {{-0.5, 0.5}}, {0.0});
    expect(model->loaded(), "conduction model loads");
    PairInteraction op;
    op.addStage("conduct", DimensionScale::kMicro, model.get());
    PairInteractionRequest req = lineRequest(0.1);
    const PairInteractionResult run = op.interact(req);
    expect(run.ran, "conduction ran");
    expect(run.pairCount == 1, "cutoff finds exactly one pair");
    expect(run.neighborPairCount == 1 && run.linkPairCount == 0,
           "the pair is a neighbour, not a link");
    expect(run.stagesRun == 1, "one stage ran");
    expect(run.inferenceCount == 1, "pairs x stages inference count");
    // rate = 0.5*(4-10) = -3 ; dt 0.1 -> a: 10-0.3, b: 4+0.3
    expect(approx(run.state[0], 9.7), "member a lost heat");
    expect(approx(run.state[1], 4.3), "member b gained the same heat");
    expect(approx(run.state[0] + run.state[1], 14.0),
           "antisymmetric pair conserves the field exactly");
    expect(run.state[2] == req.state[2], "untouched element is bit-identical");
    expect(run.stages.size() == 1 && run.stages[0].ratedElementFields.size() == 1 &&
               run.stages[0].ratedElementFields[0] == "heat",
           "trace names the rated element field");
    expect(!run.noPairs, "a call with a pair is not an empty pair set");

    // The same well-formed request with every element out of range: nothing
    // to evaluate is reported as such, distinct from a malformed block.
    PairInteractionRequest apart = lineRequest(0.1);
    apart.positions = {0.0, 0.0, 0.0, 10.0, 0.0, 0.0, 20.0, 0.0, 0.0};
    const PairInteractionResult empty = op.interact(apart);
    expect(!empty.ran && empty.noPairs && empty.pairCount == 0 &&
               empty.inferenceCount == 0 && empty.state == apart.state,
           "empty neighbourhood reports noPairs and leaves state untouched");
    PairInteractionRequest malformed = lineRequest(0.1);
    malformed.state.pop_back();
    const PairInteractionResult bad = op.interact(malformed);
    expect(!bad.ran && !bad.noPairs, "a malformed block is not an empty pair set");
  }

  // --- 2. symmetric (shared) accumulation -----------------------------------
  // A neighbourhood density sum: both members gain the same contribution, and
  // the caller pre-loads the field with its own self term.
  {
    auto model = makeLinear("pi_density.json", {"r"}, {"add_rho"}, {{-0.25}},
                            {1.0});
    PairInteraction op;
    op.addStage("density", DimensionScale::kMicro, model.get());
    PairInteractionRequest req;
    req.elementCount = 3;
    req.fields.push_back({"rho", PairSymmetry::kSymmetric, 0.0, 1e9});
    req.elementCount = 3;
    req.state = {1.0, 1.0, 1.0};  // self term
    req.positions = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 5.0, 0.0, 0.0};
    req.cutoff = 2.0;
    req.dt = 0.5;  // an `add_` output must NOT be scaled by dt
    const PairInteractionResult run = op.interact(req);
    expect(run.ran, "density ran");
    // contribution = 1 - 0.25*1 = 0.75, shared by both members, no dt.
    expect(approx(run.state[0], 1.75) && approx(run.state[1], 1.75),
           "symmetric contribution adds to both members without dt");
    expect(approx(run.state[2], 1.0), "isolated element keeps its self term");
    expect(run.stages[0].incrementedElementFields.size() == 1,
           "trace names the incremented field");
  }

  // --- 3. persistent bonds: pair state, out-of-cutoff evaluation, bounds ----
  // A stretched bond (elements 0 and 2, distance 5 > cutoff 2) is STILL
  // evaluated, its rest length grows at a learned rate, and the caller's
  // declared bound clamps it.
  {
    auto model = makeLinear("pi_bond.json", {"r", "rest"},
                            {"d_rest_dt", "d_heat_dt"},
                            {{0.0, 2.0}, {1.0, 0.0}}, {0.0, 0.0});
    PairInteraction op;
    op.addStage("bond", DimensionScale::kMeso, model.get());
    PairInteractionRequest req = lineRequest(0.5);
    req.cutoff = 0.0;  // links only
    req.links.push_back({2, 0});  // declared out of order: canonicalised to 0,2
    req.pairFields.push_back({"rest", 0.0, 1.4});
    req.pairState = {1.0};
    const PairInteractionResult run = op.interact(req);
    expect(run.pairCount == 1 && run.linkPairCount == 1,
           "declared link evaluated with no cutoff search");
    // d_rest_dt = 2*rest = 2 -> rest = 1 + 2*0.5 = 2, clamped to the declared 1.4
    expect(approx(run.pairState[0], 1.4), "pair state respects declared bounds");
    // d_heat_dt = r = 5 -> a gains 2.5, b loses 2.5 (canonical a = element 0)
    expect(approx(run.state[0], 12.5) && approx(run.state[2], 97.5),
           "canonical orientation drives the equal-and-opposite exchange");
    expect(run.stages[0].ratedPairFields.size() == 1 &&
               run.stages[0].ratedPairFields[0] == "rest",
           "trace names the rated pair field");
  }

  // --- 4. a bond inside the cutoff is one pair, evaluated once --------------
  {
    auto model = makeLinear("pi_once.json", {"r"}, {"d_heat_dt"}, {{1.0}}, {0.0});
    PairInteraction op;
    op.addStage("once", DimensionScale::kMicro, model.get());
    PairInteractionRequest req = lineRequest(1.0);
    req.links.push_back({0, 1});  // also within the cutoff
    const PairInteractionResult run = op.interact(req);
    expect(run.pairCount == 1, "a link inside the cutoff is not double-counted");
    expect(run.linkPairCount == 1 && run.neighborPairCount == 0,
           "the duplicate resolves to the link (it carries the state)");
    expect(approx(run.state[0], 11.0), "exchange applied exactly once");
  }

  // --- 5. malformed topology is reported, never silently dropped -----------
  {
    auto model = makeLinear("pi_topo.json", {"r"}, {"d_heat_dt"}, {{0.0}}, {1.0});
    PairInteraction op;
    op.addStage("topo", DimensionScale::kMicro, model.get());
    PairInteractionRequest req = lineRequest(1.0);
    req.cutoff = 0.0;
    req.links = {{0, 0}, {0, 9}, {0, 2}, {2, 0}};
    const PairInteractionResult run = op.interact(req);
    expect(run.invalidLinks == 2, "self-pair and out-of-range link reported");
    expect(run.duplicateLinks == 1, "the repeated pair is reported and kept once");
    expect(run.pairCount == 1, "one valid pair survives");
  }

  // --- 6. two stages chain by scale band through a pair intermediate --------
  {
    auto lower = makeLinear("pi_lower.json", {"r"}, {"stiffness"}, {{2.0}}, {1.0});
    auto upper = makeLinear("pi_upper.json", {"stiffness", "a_mass"},
                            {"d_heat_dt"}, {{1.0, 10.0}}, {0.0});
    PairInteraction op;
    // Registered high-band-first: execution order must follow the SCALE, not
    // the registration order, or the forward reference would go missing.
    op.addStage("upper", DimensionScale::kMeso, upper.get());
    op.addStage("lower", DimensionScale::kMicro, lower.get());
    PairInteractionRequest req = lineRequest(1.0);
    const PairInteractionResult run = op.interact(req);
    expect(run.stagesRun == 2, "both stages ran");
    expect(run.inferenceCount == 2, "pairs x stages = 1 x 2");
    expect(run.stages[0].model == "lower" && run.stages[1].model == "upper",
           "stages execute in ascending scale order");
    expect(run.stages[1].missingInputs.empty(),
           "the higher stage resolves the lower stage's intermediate");
    // stiffness = 1 + 2*1 = 3 ; rate = 3 + 10*mass_a(2) = 23
    expect(approx(run.state[0], 33.0), "chained pair inference applied");
    expect(approx(run.state[1], -19.0), "and its equal-and-opposite half");
  }

  // --- 7. missing inputs and unapplied outputs are reported ----------------
  {
    auto model = makeLinear("pi_report.json", {"a_heat", "nowhere"},
                            {"d_ghost_dt", "set_heat", "d_heat_dt"},
                            {{0.0, 0.0}, {0.0, 0.0}, {0.0, 0.0}},
                            {1.0, 99.0, 0.0});
    PairInteraction op;
    op.addStage("report", DimensionScale::kMicro, model.get());
    PairInteractionRequest req = lineRequest(1.0);
    const PairInteractionResult run = op.interact(req);
    expect(run.stages[0].missingInputs.size() == 1 &&
               run.stages[0].missingInputs[0] == "nowhere",
           "an input nothing provides is reported, not hidden");
    expect(run.stages[0].unappliedFieldOutputs.size() == 2,
           "undeclared-field rate and member assignment are both unapplied");
    expect(!run.ran && run.inferenceCount == 0,
           "missing pair input skips inference despite nonzero output biases");
    expect(approx(run.state[0], 10.0),
           "an assignment to a member field changes no state");
  }

  // --- 8. a shared fact and the reserved dt reach the model ----------------
  {
    auto model = makeLinear("pi_shared.json", {"dt", "ambient_k"},
                            {"d_heat_dt"}, {{100.0, 1.0}}, {0.0});
    PairInteraction op;
    op.addStage("shared", DimensionScale::kMicro, model.get());
    PairInteractionRequest req = lineRequest(0.25);
    req.shared["ambient_k"] = 5.0;
    const PairInteractionResult run = op.interact(req);
    expect(run.stages[0].missingInputs.empty(), "dt and shared both resolve");
    // rate = 100*0.25 + 5 = 30 ; applied over dt 0.25 -> 7.5
    expect(approx(run.state[0], 17.5), "reserved dt and shared context applied");
  }

  // --- 9. aggregated per-pair trust profile --------------------------------
  {
    // Measured hull of 1 sigma on a unit-std input: the (0,1) pair sits at
    // r = 1 (in domain), the (0,2)/(1,2) links at r = 5 and 4 (far outside).
    auto model = makeLinear("pi_cov.json", {"r"}, {"d_heat_dt"}, {{0.0}}, {1.0},
                            /*radius=*/1.0);
    PairInteraction op;
    op.addStage("cov", DimensionScale::kMicro, model.get());
    PairInteractionRequest req = lineRequest(1.0);
    req.links = {{0, 2}, {1, 2}};
    const PairInteractionResult run = op.interact(req);
    expect(run.pairCount == 3, "one neighbour pair plus two links");
    expect(run.stages[0].domainMeasured, "measured hull reported as measured");
    expect(run.stages[0].pairsOutOfDomain == 2, "both stretched pairs flagged");
    expect(run.outOfDomainInferenceCount == 2,
           "out-of-domain inferences counted per pair");
    expect(run.stagesExtrapolating == 1, "the stage is flagged extrapolating");
    expect(approx(run.stages[0].maxExtrapolation, 4.0),
           "worst pair's overflow past the hull edge, in sigma");
    expect(run.stages[0].outOfDomainInputs.size() == 1 &&
               run.stages[0].outOfDomainInputs[0] == "r",
           "flagged input union reported");
  }

  // --- 10. the pair budget bounds the search and says so -------------------
  {
    auto model = makeLinear("pi_cap.json", {"r"}, {"d_heat_dt"}, {{0.0}}, {1.0});
    PairInteraction op;
    op.addStage("cap", DimensionScale::kMicro, model.get());
    PairInteractionRequest req;
    req.elementCount = 4;
    req.fields.push_back({"heat", PairSymmetry::kAntisymmetric, -1e9, 1e9});
    req.state = {0.0, 0.0, 0.0, 0.0};
    req.positions = {0.0, 0.0, 0.0, 0.1, 0.0, 0.0,
                     0.2, 0.0, 0.0, 0.3, 0.0, 0.0};
    req.cutoff = 10.0;  // all six pairs are within range
    req.dt = 1.0;
    const PairInteractionResult full = op.interact(req);
    expect(full.pairCount == 6, "dense cutoff finds every pair");
    req.maxNeighborPairs = 2;
    const PairInteractionResult capped = op.interact(req);
    expect(capped.pairCount == 2, "the budget bounds the evaluated pairs");
    expect(capped.neighborPairsSkipped == 4 && capped.neighborPairsTruncated,
           "the skipped pairs are counted and disclosed");
    // The canonical prefix is (0,1) and (0,2): element 3 stays untouched.
    expect(capped.state[3] == 0.0, "truncation keeps the canonical prefix");
  }

  // --- 11. an unloaded stage degrades gracefully ---------------------------
  {
    trech::ml::GenericSurrogate missing;  // never loaded
    PairInteraction op;
    op.addStage("missing", DimensionScale::kMicro, &missing);
    PairInteractionRequest req = lineRequest(1.0);
    const PairInteractionResult run = op.interact(req);
    expect(!run.ran && run.stagesRun == 0, "no stage could run");
    expect(run.state == req.state, "state left untouched");
    expect(run.stages.size() == 1 && !run.stages[0].ran,
           "the skipped stage is still recorded");
  }

  // --- 12. determinism / purity -------------------------------------------
  {
    auto model = makeLinear("pi_pure.json", {"a_heat", "b_heat", "r"},
                            {"d_heat_dt"}, {{-0.5, 0.5, 0.1}}, {0.0});
    PairInteraction op;
    op.addStage("pure", DimensionScale::kMicro, model.get());
    PairInteractionRequest req = lineRequest(0.2);
    req.links = {{1, 2}};
    const PairInteractionResult a = op.interact(req);
    const PairInteractionResult b = op.interact(req);
    expect(a.state == b.state, "repeat call is bit-identical");
    expect(a.inferenceCount == b.inferenceCount, "and reports the same count");
    expect(req.state[0] == 10.0, "the request is not mutated");
  }

  // --- 13. one call, several MATERIAL COMBINATIONS -------------------------
  // Three cells in a line: two still-solid grains and one melt. What happens
  // between two grains, a grain and its melt, and two melt cells are three
  // different interactions, so each canonical pair kind runs its own operator
  // and a combination nobody declared is simply not evaluated.
  {
    expect(PairInteraction::pairKindName("melt", "sand") ==
               PairInteraction::pairKindName("sand", "melt"),
           "pair kind is canonical (unordered)");
    expect(PairInteraction::pairKindName("sand", "melt") == "melt|sand",
           "pair kind composes sorted names");

    auto solidSolid = makeLinear("pi_ss.json", {"r"}, {"d_heat_dt"}, {{0.0}},
                                 {1.0});
    auto solidMelt = makeLinear("pi_sm.json", {"r"}, {"d_heat_dt"}, {{0.0}},
                                {10.0});
    PairInteraction op;
    op.addStage("grain_grain", DimensionScale::kMicro, solidSolid.get(),
                /*pairKind=*/0);
    op.addStage("grain_melt", DimensionScale::kMicro, solidMelt.get(),
                /*pairKind=*/1);

    PairInteractionRequest req;
    req.elementCount = 3;
    req.fields.push_back({"heat", PairSymmetry::kAntisymmetric, -1e9, 1e9});
    req.state = {0.0, 0.0, 0.0};
    req.positions = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 2.0, 0.0, 0.0};
    req.cutoff = 1.5;  // pairs (0,1) and (1,2), not (0,2)
    req.dt = 1.0;
    req.elementKindNames = {"melt", "sand"};
    req.elementKindIndex = {1, 1, 0};  // sand, sand, melt
    req.pairKindNames = {PairInteraction::pairKindName("sand", "sand"),
                         PairInteraction::pairKindName("sand", "melt")};

    const PairInteractionResult run = op.interact(req);
    expect(run.pairCount == 2, "two neighbour pairs inside the cutoff");
    expect(run.inferenceCount == 2,
           "each pair evaluated only by its own combination's operator");
    expect(approx(run.state[0], 1.0) && approx(run.state[2], -10.0),
           "grain-grain and grain-melt pairs used different operators");
    expect(approx(run.state[1], 9.0),
           "the shared member accumulated both interactions");
    expect(run.stages[0].pairsMatched == 1 && run.stages[1].pairsMatched == 1,
           "each stage reports the pairs it evaluated");
    expect(run.stages[0].pairKind == "sand|sand" &&
               run.stages[1].pairKind == "melt|sand",
           "each stage reports the pair kind it was bound to");

    // An undeclared combination is evaluated by nobody: make cell 2 a third
    // material and the grain-melt operator must stop firing.
    req.elementKindNames = {"glass", "sand"};
    req.elementKindIndex = {1, 1, 0};  // sand, sand, glass -> sand|glass
    const PairInteractionResult unknown = op.interact(req);
    expect(unknown.inferenceCount == 1,
           "only the declared sand|sand combination still runs");
    expect(unknown.state[2] == req.state[2],
           "an undeclared material combination leaves its member untouched");
  }

  // Pair-local intermediates may only come from stages that ran on THIS
  // material combination. No fabricated zero or previous pair's output.
  {
    auto lower = makeLinear("pi_kind_producer.json", {"r"}, {"drive"}, {{2.0}}, {0.0});
    auto upper = makeLinear("pi_kind_consumer.json", {"drive"}, {"d_heat_dt"}, {{1.0}}, {7.0});
    PairInteraction op;
    op.addStage("producer", DimensionScale::kNano, lower.get(), 0);
    op.addStage("consumer", DimensionScale::kMeso, upper.get());
    auto req = lineRequest(1.0);
    req.positions = {0, 0, 0, 1, 0, 0, 2, 0, 0};
    req.elementKindNames = {"sand", "melt"};
    req.elementKindIndex = {0, 0, 1};
    req.pairKindNames = {"sand|sand", "melt|sand"};
    const auto res = op.interact(req);
    expect(res.inferenceCount == 2 && res.stages[1].pairsMatched == 1,
           "consumer skips the pair whose producer belongs to another kind");
    expect(res.state[2] == req.state[2], "blocked member keeps its state");
    expect(res.stages[1].missingInputs == std::vector<std::string>{"drive"},
           "missing pair-local dependency is reported");
  }
  // A neighbour is not an undeclared zero-state bond. Only persistent links
  // can supply pair state to an interaction model.
  {
    auto model = makeLinear("pi_link_dependency.json", {"rest"}, {"d_heat_dt"}, {{0.0}}, {5.0});
    PairInteraction op;
    op.addStage("bond", DimensionScale::kMicro, model.get());
    auto req = lineRequest(1.0);
    req.positions = {0, 0, 0, 1, 0, 0, 2, 0, 0};
    req.cutoff = 1.5;
    req.links = {{0, 1}};
    req.pairFields.push_back({"rest", 0.0, 10.0});
    req.pairState = {1.0};
    const auto res = op.interact(req);
    expect(res.inferenceCount == 1 && res.state[2] == req.state[2],
           "a bond operator does not act on a neighbour with no link state");
  }

  // Density cause counts form a union per successful pair evaluation, while
  // trained-band counts retain their independent cause and pair multiplicity.
  {
    auto model = makeLinear("pi_trust_counts.json", {"trust_input"}, {"d_heat_dt"},
                            {{0}}, {0}, -1, R"("trained_scale_bands":["atomic"],
      "input_domain":{"standardized_radius":[10],"input_min":[0],"input_max":[4],
        "occupancy":{"bins":4,"counts":[[1,0,0,1]]},
        "joint":{"centers":[[0]],"radius":0.25}},)");
    expect(model->loaded() && model->hasJointDomain() && model->hasOccupancy(),
           "pair trust fixture carries both density checks");
    PairInteraction op;
    op.addStage("off_band", DimensionScale::kMeso, model.get());
    auto req = lineRequest(0.1);
    req.links = {{0, 2}, {1, 2}};
    req.shared["trust_input"] = 2;
    const auto res = op.interact(req);
    expect(res.inferenceCount == 3 && res.starvedInferenceCount == 3 &&
               res.scaleMismatchedInferenceCount == 3 && res.outOfDomainInferenceCount == 0,
           "density overlaps count once per pair and band counts every evaluated pair");
    expect(res.stages[0].pairsStarved == 3 && res.stages[0].pairsJointStarved == 3,
           "pair fixture actually exercises overlapping density failures");
    req.shared["trust_input"] = 0;
    const auto covered = op.interact(req);
    expect(covered.starvedInferenceCount == 0 && covered.scaleMismatchedInferenceCount == 3,
           "pair band counts do not depend on density failures");
    req.shared["trust_input"] = 2;
    PairInteraction onBand;
    onBand.addStage("on_band", DimensionScale::kAtomic, model.get());
    const auto starved = onBand.interact(req);
    expect(starved.starvedInferenceCount == 3 && starved.scaleMismatchedInferenceCount == 0,
           "pair density failures do not depend on band matching");
    req.shared.clear();
    const auto blocked = op.interact(req);
    expect(blocked.inferenceCount == 0 && blocked.starvedInferenceCount == 0 &&
               blocked.scaleMismatchedInferenceCount == 0,
           "missing-input pairs add no density or band count");
  }

  // Domain routing over PAIRS: two heat-exchange laws of one band trained on
  // separate composition regimes (`a_comp` around -5 and +5). Each pair runs
  // the law whose domain covers it; without routing both laws run everywhere.
  {
    static const trech::test::TemporaryDirectory directory;
    auto shifted = [&](const std::string& file, double mean, double rate) {
      const std::string path = (directory.path() / file).string();
      {
        std::ofstream f(path);
        f << "{\"model\":\"generic_surrogate_v1\",\"input_features\":[\"a_comp\"],"
          << "\"output_features\":[\"d_heat_dt\"],\"input_mean\":[" << mean << "],\"input_std\":[1],"
          << "\"input_domain\":{\"standardized_radius\":[1]},"
          << "\"layers\":[{\"weights\":[[0.0]],\"bias\":[" << rate << "],\"activation\":\"none\"}]}";
      }
      auto m = std::make_unique<trech::ml::GenericSurrogate>();
      m->load(path);
      std::remove(path.c_str());
      return m;
    };
    auto low = shifted("pair_route_low.json", -5.0, 1.0);
    auto high = shifted("pair_route_high.json", 5.0, 2.0);
    trech::ml::PairInteraction op;
    op.addStage("law_low", DimensionScale::kMeso, low.get());
    op.addStage("law_high", DimensionScale::kMeso, high.get());
    trech::ml::PairInteractionRequest req;
    req.elementCount = 6;
    req.fields.push_back({"heat", PairSymmetry::kAntisymmetric});
    req.auxNames = {"comp"};
    req.state.assign(6, 0.0);
    req.aux = {-5, -5, 5, 5, 50, 50};
    req.links = {{0, 1}, {2, 3}, {4, 5}};
    req.dt = 1.0;
    const auto everywhere = op.interact(req);
    expect(approx(everywhere.state[0], 3.0) && everywhere.pairs.empty() && !everywhere.routing.active,
           "without routing both rival pair laws run on every pair");
    req.routeByDomain = true;
    const auto routed = op.interact(req);
    expect(approx(routed.state[0], 1.0) && approx(routed.state[1], -1.0) &&
               approx(routed.state[2], 2.0) && approx(routed.state[3], -2.0) &&
               approx(routed.state[4], 0.0) && approx(routed.state[5], 0.0),
           "each pair runs the law whose domain covers it; the uncovered pair is untouched");
    expect(routed.routing.active && routed.routing.sets.size() == 1 &&
               routed.routing.sets[0].elementsUncovered == 1 && routed.routing.groups.size() == 3 &&
               routed.routing.elementGroup.size() == 3 && routed.pairs.size() == 3 &&
               routed.pairs[1].a == 2 && routed.pairs[1].b == 3 && routed.inferenceCount == 2,
           "routing reports one rival set, three unnamed pair groups and the canonical pairs");
  }

  // Ordered member facts of the UNORDERED pair: lo_/hi_ are the smaller and larger of the
  // two members' values whichever member the canonical order calls `a`. A routing_domain over
  // them separates a mixed pair (one member of each material, in either order) from
  // same-material pairs, which a box over a_/b_ facts cannot.
  {
    auto hi = makeLinear("pair_bound_hi.json", {"hi_x"}, {"d_heat_dt"}, {{1.0}}, {0.0});
    trech::ml::PairInteraction op;
    op.addStage("hi_law", DimensionScale::kMeso, hi.get());
    trech::ml::PairInteractionRequest req;
    req.elementCount = 4;
    req.fields.push_back({"heat", PairSymmetry::kAntisymmetric});
    req.auxNames = {"x"};
    req.state.assign(4, 0.0);
    req.aux = {3.0, 1.0, 1.0, 3.0};
    req.links = {{0, 1}, {2, 3}};
    req.dt = 1.0;
    const auto r = op.interact(req);
    expect(approx(r.state[0], 3.0) && approx(r.state[2], 3.0) && approx(r.state[1], -3.0) && approx(r.state[3], -3.0),
           "hi_ is the larger member value in either member order");
    expect(PairInteraction::boundInputName(false, "x") == "lo_x" && PairInteraction::boundInputName(true, "x") == "hi_x",
           "bound input names are lo_/hi_");

    static const trech::test::TemporaryDirectory directory;
    auto routed = [&](const std::string& file, double rate, double loMin, double loMax, double hiMin, double hiMax) {
      const std::string path = (directory.path() / file).string();
      {
        std::ofstream f(path);
        f << "{\"model\":\"generic_surrogate_v1\",\"input_features\":[\"a_heat\"],\"output_features\":[\"d_heat_dt\"],"
          << "\"input_mean\":[0],\"input_std\":[1],\"input_domain\":{\"standardized_radius\":[10]},"
          << "\"routing_domain\":{\"features\":[\"lo_phase\",\"hi_phase\"],\"min\":[" << loMin << "," << hiMin
          << "],\"max\":[" << loMax << "," << hiMax << "],\"scale\":[0.1,0.1]},"
          << "\"layers\":[{\"weights\":[[0.0]],\"bias\":[" << rate << "],\"activation\":\"none\"}]}";
      }
      auto m = std::make_unique<trech::ml::GenericSurrogate>();
      m->load(path);
      std::remove(path.c_str());
      return m;
    };
    auto solid = routed("pair_bound_solid.json", 1.0, 0.0, 0.2, 0.0, 0.2);   // solid|solid
    auto mixed = routed("pair_bound_mixed.json", 2.0, 0.0, 0.2, 0.8, 1.0);   // solid|melt, either order
    auto melt = routed("pair_bound_melt.json", 4.0, 0.8, 1.0, 0.8, 1.0);     // melt|melt
    trech::ml::PairInteraction rop;
    rop.addStage("solid_solid", DimensionScale::kMeso, solid.get());
    rop.addStage("solid_melt", DimensionScale::kMeso, mixed.get());
    rop.addStage("melt_melt", DimensionScale::kMeso, melt.get());
    trech::ml::PairInteractionRequest rr;
    rr.elementCount = 8;
    rr.fields.push_back({"heat", PairSymmetry::kAntisymmetric});
    rr.auxNames = {"phase"};
    rr.state.assign(8, 0.0);
    //            solid|solid   solid|melt    melt|solid    melt|melt
    rr.aux = {0.1, 0.0, 0.1, 0.9, 1.0, 0.0, 0.9, 1.0};
    rr.links = {{0, 1}, {2, 3}, {4, 5}, {6, 7}};
    rr.dt = 1.0;
    rr.routeByDomain = true;
    const auto rres = rop.interact(rr);
    expect(approx(rres.state[0], 1.0) && approx(rres.state[2], 2.0) && approx(rres.state[4], 2.0) &&
               approx(rres.state[6], 4.0) && rres.routing.groups.size() == 3,
           "lo_/hi_ routing features select the pair law in either member order");
  }

  // Rival arbitration over pairs: two laws cover the SAME pairs for the same
  // element rate and pair-state rate. Evidence (the pair's total contribution)
  // decides alternatives vs cooperation.
  //   up: d_heat_dt = d_bond_dt = a_x      down: d_heat_dt = d_bond_dt = 1 - a_x
  {
    auto up = makeLinear("pair_rival_up.json", {"a_x"}, {"d_heat_dt", "d_bond_dt"}, {{1.0}, {1.0}}, {0.0, 0.0}, 10.0);
    auto down = makeLinear("pair_rival_down.json", {"a_x"}, {"d_heat_dt", "d_bond_dt"}, {{-1.0}, {-1.0}}, {1.0, 1.0}, 10.0);
    trech::ml::PairInteraction op;
    op.addStage("law_up", DimensionScale::kMeso, up.get());
    op.addStage("law_down", DimensionScale::kMeso, down.get());
    constexpr std::size_t kPairs = 64;
    auto request = [&](int call) {
      trech::ml::PairInteractionRequest req;
      req.elementCount = 2 * kPairs;
      req.fields.push_back({"heat", PairSymmetry::kAntisymmetric});
      req.auxNames = {"x"};
      req.state.assign(2 * kPairs, 0.0);
      req.pairFields.push_back({"bond"});
      for (std::size_t i = 0; i < kPairs; ++i) {
        const double x = static_cast<double>((i * 37 + static_cast<std::size_t>(call) * 11) % kPairs) / 63.0;
        req.aux.push_back(x);
        req.aux.push_back(x);
        req.links.push_back({2 * i, 2 * i + 1});
        req.pairState.push_back(0.0);
      }
      req.dt = 1.0;
      req.routeByDomain = true;
      return req;
    };
    const auto plain = op.interact(request(0));
    expect(approx(plain.state[0], 1.0) && approx(plain.pairState[0], 1.0) && plain.rivals.empty(),
           "overlapping pair rivals cooperate without arbitration");

    auto run = [&](auto truth, double* lateError, double* lateSumShare, double* bondError, bool* exact) {
      trech::ml::RivalArbitration pool;
      double err = 0, berr = 0, n = 0, sum = 0, chosen = 0;
      *exact = true;
      for (int call = 0; call < 40; ++call) {
        auto req = request(call);
        const std::vector<double> aux = req.aux;
        req.arbitrateRivals = [&](const std::vector<trech::ml::PairLink>& pairs,
                                  const std::vector<std::string>& outputs,
                                  std::vector<trech::ml::RivalCandidates>& sets) {
          trech::ml::RivalArbitration::Call c;
          c.fieldNames = outputs;
          for (const auto& pair : pairs)
            for (std::size_t f = 0; f < outputs.size(); ++f) c.reference.push_back(truth(aux[pair.a]));
          c.seed = 5;
          pool.arbitrate(sets, c);
        };
        const auto r = op.interact(req);
        if (call >= 30) {
          for (std::size_t i = 0; i < kPairs; ++i) {
            const double t = truth(aux[2 * i]);
            const double d = r.state[2 * i] - t, b = r.pairState[i] - t;
            err += d * d; berr += b * b; n += 1;
            if (r.state[2 * i] + r.state[2 * i + 1] != 0.0) *exact = false;
          }
          for (const auto& rc : r.rivals)
            for (int ch : rc.choice) { sum += ch < 0 || ch == static_cast<int>(rc.members.size()) ? 1 : 0; chosen += 1; }
        }
      }
      *lateError = std::sqrt(err / n);
      *bondError = std::sqrt(berr / n);
      *lateSumShare = chosen > 0 ? sum / chosen : 0.0;
    };
    double altError = 0, altSum = 0, altBond = 0, coopError = 0, coopSum = 0, coopBond = 0;
    bool altExact = false, coopExact = false;
    run([](double x) { return x < 0.5 ? x : 1.0 - x; }, &altError, &altSum, &altBond, &altExact);
    run([](double) { return 1.0; }, &coopError, &coopSum, &coopBond, &coopExact);
    std::printf("pair rival arbitration: alternatives late rmse %.4f (bond %.4f, sum share %.2f); "
                "cooperation late rmse %.4f (bond %.4f, sum share %.2f)\n",
                altError, altBond, altSum, coopError, coopBond, coopSum);
    expect(altError < 0.05 && altBond < 0.05 && altSum < 0.1,
           "alternative pair rivals: the evidence picks the right law per context domain, for element and pair state");
    expect(coopError < 1e-9 && coopBond < 1e-9 && coopSum > 0.9,
           "cooperating pair rivals: the evidence keeps their sum");
    expect(altExact && coopExact, "an arbitrated antisymmetric contribution still cancels exactly");

    trech::ml::RivalArbitration fresh;
    auto req = request(0);
    req.arbitrateRivals = [&](const std::vector<trech::ml::PairLink>&, const std::vector<std::string>& outputs,
                              std::vector<trech::ml::RivalCandidates>& sets) {
      trech::ml::RivalArbitration::Call c;
      c.fieldNames = outputs;
      fresh.arbitrate(sets, c);
    };
    const auto same = op.interact(req);
    expect(same.state == plain.state && same.pairState == plain.pairState && fresh.empty(),
           "no evidence and no learned arbiter: byte-identical pair results");
  }

  // --- capacity-weighted exchange (2026-12-16) ------------------------------
  // A heat flow between a light and a heavy cell: the stage output is a power
  // (W), and each member converts its net receipt with its own heat capacity.
  // Plain antisymmetric temperature exchange keeps sum(T), which with unequal
  // capacities creates energy; the weighted exchange keeps sum(C T) instead.
  {
    // q = 2 W/K * (T_b - T_a): a conductance times the temperature difference.
    auto model = makeLinear("pi_heat_flow.json", {"a_temperature_k", "b_temperature_k"},
                            {"d_temperature_k_dt"}, {{-2.0, 2.0}}, {0.0});
    PairInteraction op;
    op.addStage("heat_flow", DimensionScale::kMicro, model.get());
    PairInteractionRequest req;
    req.elementCount = 4;
    req.fields.push_back({"temperature_k", PairSymmetry::kAntisymmetric, 0.0, 1e9});
    req.auxNames = {"heat_capacity_j_k"};
    req.aux = {10.0, 1000.0, 50.0, 7.0};  // element 3 is out of range
    req.state = {400.0, 300.0, 350.0, 999.0};
    req.positions = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 2.0, 0.0, 0.0, 9.0, 0.0, 0.0};
    req.cutoff = 1.5;  // pairs (0,1) and (1,2): element 1 exchanges with both
    req.dt = 0.25;
    auto energy = [&](const std::vector<double>& state) {
      double total = 0.0;
      for (std::size_t e = 0; e < req.elementCount; ++e) total += req.aux[e] * state[e];
      return total;
    };
    auto sum = [](const std::vector<double>& state) {
      return state[0] + state[1] + state[2] + state[3];
    };
    const PairInteractionResult plain = op.interact(req);
    expect(plain.ran && plain.pairCount == 2, "plain exchange ran over both pairs");
    expect(approx(sum(plain.state), sum(req.state), 1e-9),
           "plain antisymmetric exchange keeps the sum of temperatures");
    expect(std::abs(energy(plain.state) - energy(req.state)) > 100.0,
           "with unequal heat capacities, the plain exchange does not keep energy");

    req.fields[0].capacity = "heat_capacity_j_k";
    const PairInteractionResult weighted = op.interact(req);
    expect(weighted.ran && weighted.invalidCapacities == 0, "capacity-weighted exchange ran");
    // q01 = 2*(300-400) = -200 W, q12 = 2*(350-300) = 100 W; dt 0.25.
    // Element 0 receives -200 W -> -50 J / 10 J/K = -5 K; element 1, colder than both
    // neighbours, +200 + 100 = +300 W -> +75 J / 1000 J/K = +0.075 K; element 2 -100 W ->
    // -25 J / 50 J/K = -0.5 K.
    expect(approx(weighted.state[0], 395.0) && approx(weighted.state[1], 300.075) &&
               approx(weighted.state[2], 349.5),
           "each member divides its net heat receipt by its own heat capacity");
    expect(weighted.state[3] == req.state[3], "an element no pair touched is bit-identical");
    expect(std::abs(energy(weighted.state) - energy(req.state)) <= 1e-12 * energy(req.state),
           "capacity-weighted exchange keeps sum(C T) to rounding");

    // Mass transport through the same mechanism: a concentration with a volume
    // capacity keeps the amount sum(V c).
    PairInteractionRequest solute = req;
    solute.fields[0] = {"concentration_mol_l", PairSymmetry::kAntisymmetric, 0.0, 1e9};
    solute.fields[0].capacity = "volume_l";
    solute.auxNames = {"volume_l"};
    solute.aux = {0.5, 2.0, 0.25, 1.0};
    solute.state = {1.0, 0.2, 0.6, 3.0};
    auto molar = makeLinear("pi_molar_flow.json", {"a_concentration_mol_l", "b_concentration_mol_l"},
                            {"d_concentration_mol_l_dt"}, {{-0.3, 0.3}}, {0.0});
    PairInteraction diffuse;
    diffuse.addStage("molar_flow", DimensionScale::kMicro, molar.get());
    const PairInteractionResult moved = diffuse.interact(solute);
    double before = 0.0, after = 0.0;
    for (std::size_t e = 0; e < 4; ++e) {
      before += solute.aux[e] * solute.state[e];
      after += solute.aux[e] * moved.state[e];
    }
    expect(moved.ran && std::abs(after - before) <= 1e-15 * 8 && moved.state[0] < solute.state[0],
           "a volume-weighted concentration exchange keeps the amount of solute");

    // Refusals: an undeclared capacity, a non-positive capacity, a shared field.
    PairInteractionRequest missing = req;
    missing.fields[0].capacity = "mass_kg";
    const PairInteractionResult noAux = op.interact(missing);
    expect(!noAux.ran && noAux.invalidCapacities == 1 && noAux.state == req.state,
           "a capacity that is not an aux fact refuses the request");
    PairInteractionRequest zero = req;
    zero.aux[2] = 0.0;
    const PairInteractionResult noCap = op.interact(zero);
    expect(!noCap.ran && noCap.invalidCapacities == 1, "a zero capacity refuses the request");
    PairInteractionRequest shared = req;
    shared.fields[0].symmetry = PairSymmetry::kSymmetric;
    expect(op.interact(shared).invalidCapacities == 1, "a capacity on a shared field refuses the request");
  }

  // --- bounds "limit": a Zalesak exchange limiter (2026-12-16) ---------------
  // A small cell holding 0.1 mol drains into two empty neighbours at 0.3 mol/s
  // each over a 1 s step. Clamping its concentration at 0 creates 0.5 mol of
  // solute; limiting the exchange moves exactly the 0.1 mol it holds.
  {
    auto molar = makeLinear("pi_limit_flow.json", {"a_concentration_mol_l", "b_concentration_mol_l"},
                            {"d_concentration_mol_l_dt"}, {{-0.3, 0.3}}, {0.0});
    PairInteraction op;
    op.addStage("molar_flow", DimensionScale::kMicro, molar.get());
    PairInteractionRequest req;
    req.elementCount = 3;
    req.fields.push_back({"concentration_mol_l", PairSymmetry::kAntisymmetric, 0.0, 1e9});
    req.fields[0].capacity = "volume_l";
    req.auxNames = {"volume_l"};
    req.aux = {1.0, 0.1, 1.0};
    req.state = {0.0, 1.0, 0.0};
    req.positions = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 2.0, 0.0, 0.0};
    req.cutoff = 1.5;  // pairs (0,1) and (1,2)
    req.dt = 1.0;
    auto amount = [&](const std::vector<double>& state) {
      return req.aux[0] * state[0] + req.aux[1] * state[1] + req.aux[2] * state[2];
    };
    const PairInteractionResult clamped = op.interact(req);
    expect(clamped.ran && clamped.state[1] == 0.0 && approx(amount(clamped.state), 0.6),
           "clamping the drained cell at zero creates solute (0.1 mol becomes 0.6)");
    expect(clamped.limitedExchanges == 0 && clamped.minLimitFactor == 1.0,
           "a clamped field reports no limiting");

    req.fields[0].limit = true;
    const PairInteractionResult limited = op.interact(req);
    expect(limited.ran && limited.invalidLimits == 0, "a limited exchange ran");
    expect(approx(limited.state[0], 0.05) && approx(limited.state[2], 0.05) &&
               std::abs(limited.state[1]) <= 1e-15,
           "the limiter moves the 0.1 mol the cell holds, half to each neighbour");
    expect(std::abs(amount(limited.state) - amount(req.state)) <= 1e-15,
           "the limited exchange keeps the amount of solute");
    expect(limited.limitedExchanges == 2 && approx(limited.minLimitFactor, 0.1 / 0.6),
           "both exchanges are scaled by the drained cell's allowed fraction (1/6)");

    // An upper bound limits the receivers instead: each may rise to 0.04 mol/L.
    PairInteractionRequest capped = req;
    capped.fields[0].maxValue = 0.04;
    capped.state = {0.0, 0.04, 0.0};
    capped.aux = {1.0, 10.0, 1.0};  // 0.4 mol, 0.012 mol/s out per pair at dt 10
    capped.dt = 10.0;
    const PairInteractionResult upper = op.interact(capped);
    double before = 0.0, after = 0.0;
    for (std::size_t e = 0; e < 3; ++e) {
      before += capped.aux[e] * capped.state[e];
      after += capped.aux[e] * upper.state[e];
    }
    expect(upper.ran && approx(upper.state[0], 0.04) && approx(upper.state[2], 0.04) &&
               std::abs(after - before) <= 1e-15 && upper.state[1] >= 0.0,
           "receivers stop at their upper bound and the sender keeps the rest");

    // Inside the bounds the limiter changes nothing beyond rounding.
    PairInteractionRequest gentle = req;
    gentle.dt = 0.01;
    gentle.fields[0].limit = false;
    const PairInteractionResult plain = op.interact(gentle);
    gentle.fields[0].limit = true;
    const PairInteractionResult same = op.interact(gentle);
    expect(same.limitedExchanges == 0 && approx(same.state[0], plain.state[0], 1e-15) &&
               approx(same.state[1], plain.state[1], 1e-15) && approx(same.state[2], plain.state[2], 1e-15),
           "where no bound is reached, limit and clamp agree");

    // A plain (capacity-free) exchanged field is limited the same way: sum(field) is kept.
    PairInteractionRequest bare = req;
    bare.fields[0].capacity.clear();
    bare.aux = {1.0, 1.0, 1.0};
    const PairInteractionResult bareLimited = op.interact(bare);
    expect(bareLimited.ran && approx(bareLimited.state[0] + bareLimited.state[1] + bareLimited.state[2], 1.0) &&
               bareLimited.state[1] >= 0.0 && bareLimited.limitedExchanges == 0,
           "an unweighted exchange within its bounds needs no limiting (0.3 + 0.3 of 1.0)");
    bare.dt = 5.0;
    const PairInteractionResult bareDrained = op.interact(bare);
    expect(approx(bareDrained.state[0] + bareDrained.state[1] + bareDrained.state[2], 1.0) &&
               std::abs(bareDrained.state[1]) <= 1e-15 && bareDrained.limitedExchanges == 2,
           "an unweighted drained cell is limited and sum(field) is kept");

    // Refusal: a shared (symmetric) field cannot be limited.
    PairInteractionRequest shared = req;
    shared.fields[0].capacity.clear();
    shared.fields[0].symmetry = PairSymmetry::kSymmetric;
    const PairInteractionResult refused = op.interact(shared);
    expect(!refused.ran && refused.invalidLimits == 1 && refused.state == shared.state,
           "a limit on a shared field refuses the request");
  }

  // ---- message passing (2026-12-26) -----------------------------------------
  {
    using trech::ml::DimensionScale;
    using trech::ml::PairInteraction;
    using trech::ml::PairInteractionRequest;
    using trech::ml::PairInteractionResult;
    using trech::ml::PairSymmetry;
    // A chain of six cells one unit apart, coupled to the nearest neighbour.
    PairInteractionRequest chain;
    chain.elementCount = 6;
    chain.fields = {{"t", PairSymmetry::kAntisymmetric}};
    chain.state = {1.0, 5.0, 2.0, 8.0, 3.0, 4.0};
    for (int i = 0; i < 6; ++i) chain.positions.insert(chain.positions.end(), {double(i), 0.0, 0.0});
    chain.cutoff = 1.1;
    chain.dt = 0.5;
    // p_i = sum_j (t_j - t_i); q_i = sum_j (p_j - p_i); the last stage exchanges
    // 2 (t_b - t_a) + 3 (p_b - p_a) + 0.5 (q_b - q_a).
    auto sendP = makeLinear("mp_p.json", {"a_t", "b_t"}, {"to_a_p", "to_b_p"}, {{-1, 1}, {1, -1}}, {0, 0});
    auto sendQ = makeLinear("mp_q.json", {"a_p", "b_p"}, {"to_a_q", "to_b_q"}, {{-1, 1}, {1, -1}}, {0, 0});
    auto flux = makeLinear("mp_f.json", {"a_t", "b_t", "a_p", "b_p", "a_q", "b_q"}, {"d_t_dt"},
                           {{-2, 2, -3, 3, -0.5, 0.5}}, {0});
    auto byHand = [](const std::vector<double>& t, double dt) {
      const std::size_t n = t.size();
      auto spread = [n](const std::vector<double>& v) {
        std::vector<double> out(n, 0.0);
        for (std::size_t i = 0; i + 1 < n; ++i) { out[i] += v[i + 1] - v[i]; out[i + 1] += v[i] - v[i + 1]; }
        return out;
      };
      const std::vector<double> p1 = spread(t), q1 = spread(p1);
      std::vector<double> next = t;
      for (std::size_t i = 0; i + 1 < n; ++i) {
        const double f = 2 * (t[i + 1] - t[i]) + 3 * (p1[i + 1] - p1[i]) + 0.5 * (q1[i + 1] - q1[i]);
        next[i] += f * dt;
        next[i + 1] -= f * dt;
      }
      return next;
    };
    PairInteraction op;  // registered last stage first: the passes follow who reads what
    op.addStage("flux", DimensionScale::kMeso, flux.get());
    op.addStage("send_q", DimensionScale::kMeso, sendQ.get());
    op.addStage("send_p", DimensionScale::kMeso, sendP.get());
    const PairInteractionResult run = op.interact(chain);
    const std::vector<double> want = byHand(chain.state, chain.dt);
    bool same = run.ran;
    double total = 0.0;
    for (std::size_t i = 0; i < 6; ++i) { same = same && approx(run.state[i], want[i], 1e-12); total += run.state[i]; }
    expect(same, "three passes give the hand-computed chain, whatever the registration order");
    expect(approx(total, 23.0, 1e-12), "the last pass's exchange keeps the total however far its inputs looked");
    expect(run.passes == 3 && run.inferenceCount == 15 && run.stagesRun == 3, "5 pairs x 3 stages in 3 passes");
    expect(run.messageSums.size() == 2 && run.messageSums[0].elementsIncomplete == 0 &&
               run.messageSums[1].elementsIncomplete == 0 && run.messageSums[0].senders.size() == 1,
           "both sums are reported complete with their senders");
    bool traced = false;
    for (const auto& stage : run.stages)
      if (stage.model == "send_q") traced = stage.pass == 1 && stage.messageOutputs == std::vector<std::string>{"q"} &&
                                           stage.unappliedFieldOutputs.empty() && stage.missingInputs.empty();
    expect(traced, "the trace names the message and the pass");
    // Reach: cell 0's change sees cells 0..3 (its pair, then one shell per sum), not cell 4.
    auto moved = [&](std::size_t cell) {
      PairInteractionRequest other = chain;
      other.state[cell] += 1.0;
      return op.interact(other).state[0] - run.state[0];
    };
    expect(std::abs(moved(3)) > 0.1 && moved(4) == 0.0 && moved(5) == 0.0,
           "two sums reach two shells past the pair and no further");
    // A shared fact with the sum's input name never stands in for it.
    PairInteractionRequest seeded = chain;
    seeded.shared["a_p"] = 100.0;
    seeded.shared["b_p"] = -100.0;
    expect(op.interact(seeded).state == run.state, "shared context cannot replace a message sum");
    // No message, no pass: the single-pass call reports none.
    auto plain = makeLinear("mp_plain.json", {"a_t", "b_t"}, {"d_t_dt"}, {{-2, 2}}, {0});
    PairInteraction single;
    single.addStage("plain", DimensionScale::kMeso, plain.get());
    const PairInteractionResult one = single.interact(chain);
    expect(one.passes == 1 && one.messageSums.empty() && one.stages[0].messageOutputs.empty(),
           "a call without messages runs in one pass");

    // Incomplete sums: only `x|x` pairs send, so every member of another pair has an
    // incomplete sum and the pairs reading it are skipped, not given a partial sum.
    PairInteractionRequest mixed = chain;
    mixed.elementKindNames = {"x", "y"};
    mixed.elementKindIndex = {0, 0, 0, 0, 1, 1};
    mixed.pairKindNames = {"x|x"};
    auto readP = makeLinear("mp_r.json", {"a_p", "b_p"}, {"d_t_dt"}, {{-1, 1}}, {0});
    PairInteraction partial;
    partial.addStage("send_p", DimensionScale::kMeso, sendP.get(), 0);
    partial.addStage("read_p", DimensionScale::kMeso, readP.get());
    const PairInteractionResult gaps = partial.interact(mixed);
    // Pairs 0-1, 1-2, 2-3 send; 3-4 and 4-5 do not, so cells 3, 4 and 5 are incomplete.
    std::size_t readPairs = 0;
    bool named = false;
    for (const auto& stage : gaps.stages) {
      if (stage.model != "read_p") continue;
      readPairs = stage.pairsMatched;
      named = stage.missingInputs == std::vector<std::string>{"a_p", "b_p"};
    }
    expect(gaps.messageSums.size() == 1 && gaps.messageSums[0].elementsIncomplete == 3 && readPairs == 2 && named,
           "a member missing one message has no sum, and its pairs are skipped and named");
    expect(gaps.state[4] == mixed.state[4] && gaps.state[5] == mixed.state[5] && gaps.state[3] == mixed.state[3] &&
               gaps.state[0] != mixed.state[0],
           "no partial sum drives a state");

    // Order rules: a lower band cannot read a higher band's sum, and two stages that
    // need each other's sums both go without.
    PairInteraction upsideDown;
    upsideDown.addStage("send_p", DimensionScale::kMacro, sendP.get());
    upsideDown.addStage("read_p", DimensionScale::kMicro, readP.get());
    const PairInteractionResult refused = upsideDown.interact(chain);
    expect(refused.state == chain.state && refused.stagesRun == 1 && refused.passes == 1,
           "a sum from a higher band is a missing input");
    auto pFromQ = makeLinear("mp_pq.json", {"a_q", "b_q"}, {"to_a_p", "to_b_p"}, {{1, 0}, {0, 1}}, {0, 0});
    PairInteraction cycle;
    cycle.addStage("p_from_q", DimensionScale::kMeso, pFromQ.get());
    cycle.addStage("q_from_p", DimensionScale::kMeso, sendQ.get());
    cycle.addStage("read_p", DimensionScale::kMeso, readP.get());
    const PairInteractionResult circular = cycle.interact(chain);
    expect(!circular.ran && circular.state == chain.state && circular.inferenceCount == 0,
           "a circular dependency runs nothing and is reported as missing inputs");

    // A name that is already a member fact, and a message without its partner, move nothing.
    auto collide = makeLinear("mp_c.json", {"a_t", "b_t"}, {"to_a_t", "to_b_t"}, {{1, 0}, {0, 1}}, {0, 0});
    auto half = makeLinear("mp_h.json", {"a_t", "b_t"}, {"to_a_z"}, {{1, 0}}, {0});
    PairInteraction odd;
    odd.addStage("collide", DimensionScale::kMeso, collide.get());
    odd.addStage("half", DimensionScale::kMeso, half.get());
    const PairInteractionResult unapplied = odd.interact(chain);
    expect(unapplied.messageSums.empty() && unapplied.stages[0].unappliedFieldOutputs.size() == 2 &&
               unapplied.stages[1].unappliedFieldOutputs == std::vector<std::string>{"to_a_z"} &&
               unapplied.state == chain.state,
           "a message named like a field, or sent one way, is reported and unused");

    // What a pair carries between passes: an intermediate, its own state and its rate.
    PairInteractionRequest bonded = chain;
    bonded.cutoff = 0.0;
    bonded.links = {{0, 1}, {1, 2}};
    bonded.pairFields = {{"wear", 0.0, 100.0}, {"rest", 0.0, 100.0}};
    bonded.pairState = {1.0, 10.0, 2.0, 20.0};
    auto first = makeLinear("mp_b1.json", {"a_t", "b_t", "wear"}, {"to_a_p", "to_b_p", "mid", "set_rest", "d_wear_dt"},
                            {{-1, 1, 0}, {1, -1, 0}, {0, 0, 10}, {0, 0, 5}, {0, 0, 1}}, {0, 0, 0, 0, 0});
    auto second = makeLinear("mp_b2.json", {"a_p", "b_p", "mid", "rest"}, {"d_wear_dt", "d_t_dt"},
                             {{1, 1, 1, 1}, {0, 0, 1, 1}}, {0, 0});
    PairInteraction carried;
    carried.addStage("first", DimensionScale::kMicro, first.get());
    carried.addStage("second", DimensionScale::kMeso, second.get());
    const PairInteractionResult bonds = carried.interact(bonded);
    // t = 1,5,2: p = 4,-7,3. Bond 0: mid 10, rest 5, wear rate 1 + (4-7+15) = 13; bond 1: mid 20,
    // rest 10, wear rate 2 + (-7+3+30) = 28. dt = 0.5.
    expect(approx(bonds.pairState[0], 7.5) && approx(bonds.pairState[1], 5.0) && approx(bonds.pairState[2], 16.0) &&
               approx(bonds.pairState[3], 10.0) && approx(bonds.state[0], 1.0 + 7.5) &&
               approx(bonds.state[1], 5.0 - 7.5 + 15.0) && approx(bonds.state[2], 2.0 - 15.0),
           "intermediates, assigned pair state and pair rates carry into the next pass");

    // Routed rivals that read sums from inside their own band: both are scorable, each
    // pair takes the law whose measured domain covers it, and groups count every pair once.
    auto cold = makeLinear("mp_cold.json", {"a_p", "b_p", "a_mark", "b_mark"}, {"d_t_dt"}, {{-1, 1, 0, 0}}, {0}, 50.0,
                           "\"routing_domain\":{\"features\":[\"hi_mark\"],\"min\":[0.0],\"max\":[0.4],\"scale\":[1.0]},");
    auto hot = makeLinear("mp_hot.json", {"a_p", "b_p", "a_mark", "b_mark"}, {"d_t_dt"}, {{-2, 2, 0, 0}}, {0}, 50.0,
                          "\"routing_domain\":{\"features\":[\"hi_mark\"],\"min\":[0.6],\"max\":[1.0],\"scale\":[1.0]},");
    PairInteractionRequest routed = chain;
    routed.auxNames = {"mark"};
    routed.aux = {0.0, 0.1, 0.2, 0.9, 0.9, 0.8};
    routed.routeByDomain = true;
    PairInteraction rivalsOp;
    rivalsOp.addStage("a_cold", DimensionScale::kMeso, cold.get());
    rivalsOp.addStage("a_hot", DimensionScale::kMeso, hot.get());
    rivalsOp.addStage("send_p", DimensionScale::kMeso, sendP.get());
    const PairInteractionResult split = rivalsOp.interact(routed);
    std::size_t grouped = 0;
    for (const auto& group : split.routing.groups) grouped += group.elements;
    // p = 4,-7,9,-11,6,-1: fluxes (b - a) x 1 on pairs 0-1, 1-2 and x 2 on 2-3, 3-4, 4-5.
    const std::vector<double> f = {-11.0, 16.0, -40.0, 34.0, -14.0};
    bool routedRight = split.routing.active && split.passes == 2 && grouped == 5 && split.routing.groups.size() == 2;
    for (std::size_t i = 0; i < 6; ++i) {
      const double gain = (i < 5 ? f[i] : 0.0) - (i > 0 ? f[i - 1] : 0.0);
      routedRight = routedRight && approx(split.state[i], routed.state[i] + 0.5 * gain, 1e-12);
    }
    expect(routedRight, "rivals that read message sums are routed pair by pair in a later pass");
    // Arbitration sees candidates produced in a later pass, and its choice applies.
    auto warm = makeLinear("mp_warm.json", {"a_p", "b_p"}, {"d_t_dt"}, {{-5, 5}}, {0}, 50.0);
    auto mild = makeLinear("mp_mild.json", {"a_p", "b_p"}, {"d_t_dt"}, {{-1, 1}}, {0}, 50.0);
    PairInteraction contested;
    contested.addStage("mild", DimensionScale::kMeso, mild.get());
    contested.addStage("send_p", DimensionScale::kMeso, sendP.get());
    contested.addStage("warm", DimensionScale::kMeso, warm.get());
    PairInteractionRequest judged = chain;
    judged.routeByDomain = true;
    std::size_t offered = 0;
    judged.arbitrateRivals = [&](const std::vector<trech::ml::PairLink>&, const std::vector<std::string>&,
                                 std::vector<trech::ml::RivalCandidates>& sets) {
      for (auto& set : sets) { offered += set.elements.size(); set.choice.assign(set.elements.size(), 0); }
    };
    PairInteraction mildOnly;
    mildOnly.addStage("mild", DimensionScale::kMeso, mild.get());
    mildOnly.addStage("send_p", DimensionScale::kMeso, sendP.get());
    const PairInteractionResult chosen = contested.interact(judged), alone = mildOnly.interact(chain);
    bool matches = offered == 5;
    for (std::size_t i = 0; i < 6; ++i) matches = matches && approx(chosen.state[i], alone.state[i], 1e-12);
    expect(matches, "an arbitrated choice between rivals of a later pass replaces their sum");
  }

  if (failures == 0) {
    std::printf("test_pair_interaction: OK\n");
  }
  return failures == 0 ? 0 : 1;
}
