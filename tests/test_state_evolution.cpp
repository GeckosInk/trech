#include "TemporaryDirectory.hpp"

// Unit test for StateEvolution: the engine-side per-element inference operator
// that replaces hand-written per-element rate laws in scenario JavaScript.
// Covers the d_<field>_dt / set_<field> naming convention, rate accumulation
// across stages, intermediates chaining by scale band, declared bounds, the
// reserved `dt` input, aux/shared precedence, missing-input and
// unapplied-output reporting, aggregated per-element coverage, and graceful
// skipping of unloaded stages.  Geant4-free: builds tiny generic surrogates
// from temp JSON files.

#include "trech/ml/StateEvolution.hpp"
#include "trech/ml/RivalArbitration.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "trech/ml/GenericSurrogate.hpp"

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
// precisely controllable; a negative radius leaves the model hull-free (the
// heuristic 3-sigma default, domainMeasured false).
std::unique_ptr<trech::ml::GenericSurrogate> makeLinear(
    const std::string& file, const std::vector<std::string>& in,
    const std::vector<std::string>& out,
    const std::vector<std::vector<double>>& weights,
    const std::vector<double>& bias, double radius = -1.0,
    const std::string& metadata = "", const std::vector<double>& mean = {}) {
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
    means += i < mean.size() ? std::to_string(mean[i]) : std::string("0.0");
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

// Two elements, two fields (a, b), one aux (k).
trech::ml::EvolutionRequest twoElementRequest(double dt) {
  trech::ml::EvolutionRequest req;
  req.fields.push_back({"a", 0.0, 1.0});
  req.fields.push_back({"b", 0.0, 1000.0});
  req.auxNames.push_back("k");
  req.elementCount = 2;
  req.state = {0.10, 300.0,   // element 0: a=0.10, b=300
               0.50, 320.0};  // element 1: a=0.50, b=320
  req.aux = {1.0, 2.0};       // k = 1.0 and 2.0
  req.dt = dt;
  return req;
}

}  // namespace

int main() {
  using trech::ml::DimensionScale;
  using trech::ml::EvolutionRequest;
  using trech::ml::EvolutionResult;
  using trech::ml::StateEvolution;

  // Naming convention is engine-owned and exposed, so callers/trainers agree.
  expect(StateEvolution::rateOutputName("gel") == "d_gel_dt", "rate name");
  expect(StateEvolution::assignOutputName("gel") == "set_gel", "assign name");

  // 1) A rate output integrates over dt and honours the declared upper bound.
  //    d_a_dt = 2*k  ->  element 0: 0.10 + 2*1*0.25 = 0.60
  //                      element 1: 0.50 + 2*2*0.25 = 1.50 -> clamped to 1.0
  {
    auto rate = makeLinear("se_rate.json", {"k"}, {"d_a_dt"}, {{2.0}}, {0.0});
    expect(rate->loaded(), "rate model loads");
    StateEvolution op;
    op.addStage("rate", DimensionScale::kNano, rate.get());
    const EvolutionRequest req = twoElementRequest(0.25);
    const EvolutionResult res = op.evolve(req);
    expect(res.ran, "rate stage ran");
    expect(res.stagesRun == 1, "one stage ran");
    expect(res.elementsEvolved == 2, "both elements evolved");
    // The honest inference count: a batched operator does not hide N
    // predictions behind one call.
    expect(res.inferenceCount == 2, "inference count = stages * elements");
    expect(approx(res.state[0], 0.60), "element 0 integrated");
    expect(approx(res.state[2], 1.0), "element 1 clamped to declared max");
    // Untouched fields keep their value exactly.
    expect(approx(res.state[1], 300.0), "unaddressed field unchanged (e0)");
    expect(approx(res.state[3], 320.0), "unaddressed field unchanged (e1)");
    expect(res.stages.size() == 1 && res.stages[0].integratedFields.size() == 1 &&
               res.stages[0].integratedFields[0] == "a",
           "trace reports the integrated field");
    expect(res.stages[0].assignedFields.empty(), "no assigned fields");
  }

  // 2) The lower bound holds too (a negative rate cannot drive a below 0).
  {
    auto rate = makeLinear("se_neg.json", {"k"}, {"d_a_dt"}, {{-10.0}}, {0.0});
    StateEvolution op;
    op.addStage("rate", DimensionScale::kNano, rate.get());
    const EvolutionResult res = op.evolve(twoElementRequest(1.0));
    expect(approx(res.state[0], 0.0), "clamped to declared min");
    expect(approx(res.state[2], 0.0), "clamped to declared min (e1)");
    expect(res.rates.empty(), "rates are reported only on request");
    // reportRates: the raw law before the bound (k = 1, 2 -> -10, -20), while
    // the state is still clamped; an unrated field reports 0.
    EvolutionRequest withRates = twoElementRequest(1.0);
    withRates.reportRates = true;
    const EvolutionResult rated = op.evolve(withRates);
    expect(rated.rates.size() == 4 && approx(rated.rates[0], -10.0) && approx(rated.rates[2], -20.0),
           "reported rates are the operator's law before the bound");
    expect(approx(rated.rates[1], 0.0) && approx(rated.state[0], 0.0),
           "an unrated field reports 0 and the state stays clamped");
  }

  // 3) Two stages driving the SAME field accumulate rather than overwrite --
  //    competing reactions heating one parcel, without the caller sequencing
  //    them.  d_b_dt = 4 (nano) and d_b_dt = 6*k (meso), dt = 0.5:
  //    element 0: 300 + (4 + 6*1)*0.5 = 305 ; element 1: 320 + (4 + 12)*0.5 = 328
  {
    auto slow = makeLinear("se_acc1.json", {"k"}, {"d_b_dt"}, {{0.0}}, {4.0});
    auto fast = makeLinear("se_acc2.json", {"k"}, {"d_b_dt"}, {{6.0}}, {0.0});
    StateEvolution op;
    op.addStage("slow", DimensionScale::kNano, slow.get());
    op.addStage("fast", DimensionScale::kMeso, fast.get());
    const EvolutionResult res = op.evolve(twoElementRequest(0.5));
    expect(res.stagesRun == 2, "two stages ran");
    expect(res.inferenceCount == 4, "2 stages x 2 elements");
    expect(approx(res.state[1], 305.0), "rates accumulate (e0)");
    expect(approx(res.state[3], 328.0), "rates accumulate (e1)");
  }

  // 4) An intermediate chains up the ladder within one call, and the higher
  //    stage is ordered by SCALE, not registration order (register macro first).
  //    nano: drive = 3*k  ->  macro: d_a_dt = drive  ->  a += 3*k*dt
  //    element 0: 0.10 + 3*1*0.1 = 0.40 ; element 1: 0.50 + 3*2*0.1 = 1.10 -> 1.0
  {
    auto lower = makeLinear("se_low.json", {"k"}, {"drive"}, {{3.0}}, {0.0});
    auto upper = makeLinear("se_up.json", {"drive"}, {"d_a_dt"}, {{1.0}}, {0.0});
    StateEvolution op;
    op.addStage("upper", DimensionScale::kMacro, upper.get());  // declared first
    op.addStage("lower", DimensionScale::kNano, lower.get());
    const EvolutionResult res = op.evolve(twoElementRequest(0.1));
    expect(res.stages.size() == 2 && res.stages[0].model == "lower",
           "stages execute in ascending scale order");
    expect(approx(res.state[0], 0.40), "intermediate chained (e0)");
    expect(approx(res.state[2], 1.0), "intermediate chained + clamped (e1)");
    expect(res.stages[0].intermediateOutputs.size() == 1 &&
               res.stages[0].intermediateOutputs[0] == "drive",
           "intermediate reported on the producing stage");
    expect(res.stages[1].missingInputs.empty(),
           "a lower stage's intermediate is not a missing input");
  }

  // 5) The SAME two models with the scale order reversed cannot chain: the
  //    consumer now runs first, so `drive` is a forward reference -> reported
  //    missing, the stage is skipped, and the state does not move.
  {
    auto lower = makeLinear("se_low2.json", {"k"}, {"drive"}, {{3.0}}, {0.0});
    auto upper = makeLinear("se_up2.json", {"drive"}, {"d_a_dt"}, {{1.0}}, {0.0});
    StateEvolution op;
    op.addStage("upper", DimensionScale::kNano, upper.get());
    op.addStage("lower", DimensionScale::kMacro, lower.get());
    const EvolutionResult res = op.evolve(twoElementRequest(0.1));
    expect(res.stages[0].model == "upper", "reversed order executes upper first");
    expect(res.stages[0].missingInputs.size() == 1 &&
               res.stages[0].missingInputs[0] == "drive",
           "forward reference reported missing, not silently zero-filled");
    expect(approx(res.state[0], 0.10), "no movement from a missing input");
  }

  // 6) set_<field> assigns immediately and is visible to a higher stage, while
  //    a rate on the same field still integrates on top of the assigned value.
  //    nano: set_b = 500 ; macro: d_b_dt = 0.1*b (reads the ASSIGNED 500)
  //    -> 500 + 0.1*500*2.0 = 600 for both elements.
  {
    auto assign = makeLinear("se_set.json", {"k"}, {"set_b"}, {{0.0}}, {500.0});
    auto grow = makeLinear("se_grow.json", {"b"}, {"d_b_dt"}, {{0.1}}, {0.0});
    StateEvolution op;
    op.addStage("assign", DimensionScale::kNano, assign.get());
    op.addStage("grow", DimensionScale::kMacro, grow.get());
    const EvolutionResult res = op.evolve(twoElementRequest(2.0));
    expect(approx(res.state[1], 600.0), "assignment visible to higher stage (e0)");
    expect(approx(res.state[3], 600.0), "assignment visible to higher stage (e1)");
    expect(res.stages[0].assignedFields.size() == 1 &&
               res.stages[0].assignedFields[0] == "b",
           "trace reports the assigned field");
  }

  // 7) The reserved `dt` input: an operator that predicts a per-STEP amount
  //    rather than a rate can read the bounded step it is being integrated
  //    over.  d_a_dt = 1/dt with dt = 0.2 -> a += 5 * 0.2 = 1.0 (then clamped).
  {
    auto perStep = makeLinear("se_dt.json", {"dt"}, {"d_a_dt"}, {{0.0}}, {5.0});
    StateEvolution op;
    op.addStage("perStep", DimensionScale::kNano, perStep.get());
    EvolutionRequest req = twoElementRequest(0.2);
    req.state[0] = 0.0;
    const EvolutionResult res = op.evolve(req);
    expect(res.stages[0].missingInputs.empty(), "dt is a resolved input");
    expect(approx(res.state[0], 1.0), "dt-driven step integrated");
  }

  // 8) Shared run-constant facts resolve; an undeclared name is reported.
  //    A per-element field SHADOWS a shared key of the same name (the state is
  //    the more specific meaning), which is what keeps a Geant4 seed and a live
  //    state field from silently colliding.
  {
    auto model = makeLinear("se_shared.json", {"g4_fact", "a", "nope"},
                            {"d_b_dt"}, {{1.0, 100.0, 1.0}}, {0.0});
    StateEvolution op;
    op.addStage("m", DimensionScale::kNano, model.get());
    EvolutionRequest req = twoElementRequest(1.0);
    req.shared["g4_fact"] = 7.0;
    req.shared["a"] = 999.0;  // must NOT win over the per-element field `a`
    const EvolutionResult res = op.evolve(req);
    expect(res.stages[0].missingInputs.size() == 1 &&
               res.stages[0].missingInputs[0] == "nope",
           "only the genuinely absent input is reported missing");
    expect(res.state == req.state && res.inferenceCount == 0 && !res.ran,
           "absent facts skip inference and leave all state bit-identical");
    req.shared["nope"] = 0.0;  // an EXPLICIT zero is a real fact
    const auto supplied = op.evolve(req);
    expect(approx(supplied.state[1], 317.0) && approx(supplied.state[3], 377.0),
           "explicit zero resolves the dependency; fields still shadow shared facts");
  }

  // 9) An output aimed at a field the caller never declared updates nothing and
  //    is REPORTED, so a stale model against a changed scenario is visible
  //    instead of looking like physics that quietly stopped.
  {
    auto model = makeLinear("se_unapplied.json", {"k"}, {"d_ghost_dt", "d_a_dt"},
                            {{1.0}, {1.0}}, {0.0, 0.0});
    StateEvolution op;
    op.addStage("m", DimensionScale::kNano, model.get());
    const EvolutionResult res = op.evolve(twoElementRequest(0.1));
    expect(res.stages[0].unappliedFieldOutputs.size() == 1 &&
               res.stages[0].unappliedFieldOutputs[0] == "d_ghost_dt",
           "output for an undeclared field reported");
    expect(approx(res.state[0], 0.20), "the declared field still updates");
  }

  // 10) Per-element coverage aggregates: with a measured hull of |z| <= 1.5 and
  //     inputs k = 1.0 (in) and k = 2.0 (out), exactly one element extrapolates,
  //     and the flagged input name is surfaced.
  {
    auto model = makeLinear("se_cov.json", {"k"}, {"d_a_dt"}, {{1.0}}, {0.0},
                            /*radius=*/1.5);
    expect(model->domainMeasured(), "measured hull carried");
    StateEvolution op;
    op.addStage("m", DimensionScale::kNano, model.get());
    const EvolutionResult res = op.evolve(twoElementRequest(0.1));
    expect(res.stages[0].domainMeasured, "stage reports measured domain");
    expect(res.stages[0].elementsOutOfDomain == 1,
           "exactly one element out of domain");
    expect(res.outOfDomainInferenceCount == 1, "run-level OOD inference count");
    expect(res.stagesExtrapolating == 1, "stage flagged extrapolating");
    expect(approx(res.stages[0].maxExtrapolation, 0.5),
           "worst overflow in training-sigma units");
    expect(res.stages[0].outOfDomainInputs.size() == 1 &&
               res.stages[0].outOfDomainInputs[0] == "k",
           "flagged input surfaced");
  }

  // 11) A hull-free model reports the heuristic default honestly, and an
  //     in-domain run flags nothing.
  {
    auto model = makeLinear("se_nohull.json", {"k"}, {"d_a_dt"}, {{1.0}}, {0.0});
    StateEvolution op;
    op.addStage("m", DimensionScale::kNano, model.get());
    const EvolutionResult res = op.evolve(twoElementRequest(0.1));
    expect(!res.stages[0].domainMeasured,
           "no measured hull -> domainMeasured false");
    expect(res.stages[0].elementsOutOfDomain == 0, "k=1,2 inside heuristic 3 sigma");
    expect(res.stagesExtrapolating == 0, "nothing flagged");
    expect(!res.stages[0].hasHoldout, "illustrative map carries no holdout");
  }

  // 12) Graceful degradation: an unloaded stage is recorded and skipped, and a
  //     request with no elements leaves the state untouched.
  {
    auto missing = std::make_unique<trech::ml::GenericSurrogate>();
    expect(!missing->loaded(), "unloaded model");
    auto rate = makeLinear("se_ok.json", {"k"}, {"d_a_dt"}, {{2.0}}, {0.0});
    StateEvolution op;
    op.addStage("gone", DimensionScale::kNano, missing.get());
    op.addStage("ok", DimensionScale::kMeso, rate.get());
    const EvolutionResult res = op.evolve(twoElementRequest(0.25));
    expect(res.stages.size() == 2, "skipped stage still recorded");
    expect(!res.stages[0].ran && res.stages[1].ran, "only the loaded stage ran");
    expect(res.stagesRun == 1, "stagesRun counts loaded stages only");
    expect(approx(res.state[0], 0.60), "the loaded stage still evolved");

    EvolutionRequest empty = twoElementRequest(0.25);
    empty.elementCount = 0;
    const EvolutionResult none = op.evolve(empty);
    expect(!none.ran && none.inferenceCount == 0, "no elements -> nothing ran");
    expect(none.state == empty.state, "state returned untouched");
  }

  // 13) Determinism: the same request evaluated twice is bit-identical.
  {
    auto lower = makeLinear("se_det1.json", {"k", "a"}, {"drive"},
                            {{0.7, 1.3}}, {0.2});
    auto upper = makeLinear("se_det2.json", {"drive", "b"}, {"d_a_dt", "d_b_dt"},
                            {{0.11, 0.0007}, {0.9, -0.01}}, {0.0, 1.0});
    StateEvolution op;
    op.addStage("lower", DimensionScale::kNano, lower.get());
    op.addStage("upper", DimensionScale::kMacro, upper.get());
    const EvolutionRequest req = twoElementRequest(0.37);
    const EvolutionResult a = op.evolve(req);
    const EvolutionResult b = op.evolve(req);
    expect(a.state == b.state, "evolve is a pure function of its inputs");
  }

  // 14) Several materials in ONE call: each element kind runs its own operator.
  // This is what makes an inference level dynamic *inside* a scenario -- a wax
  // parcel and a carrier parcel in the same array are advanced by the operators
  // their own material context selected, not by one fixed law for the run.
  {
    // wax operator: d_a_dt = 1.0 (a strong response), bound to kind 0
    // carrier operator: d_a_dt = 0.1                  , bound to kind 1
    auto wax = makeLinear("se_kind_wax.json", {"k"}, {"d_a_dt"}, {{0.0}}, {1.0});
    auto carrier = makeLinear("se_kind_carrier.json", {"k"}, {"d_a_dt"}, {{0.0}},
                              {0.1});
    StateEvolution op;
    op.addStage("wax_op", DimensionScale::kMeso, wax.get(), /*kind=*/0);
    op.addStage("carrier_op", DimensionScale::kMeso, carrier.get(), /*kind=*/1);

    EvolutionRequest req;
    req.fields.push_back({"a", 0.0, 100.0});
    req.auxNames.push_back("k");
    req.elementCount = 3;
    req.state = {0.0, 0.0, 0.0};
    req.aux = {1.0, 1.0, 1.0};
    req.dt = 1.0;
    req.elementKindNames = {"wax_parcel", "carrier_cell", "glass_wall"};
    req.elementKindIndex = {0, 1, 2};  // the third kind has no operator at all

    const EvolutionResult res = op.evolve(req);
    expect(res.ran, "multi-kind pass ran");
    expect(approx(res.state[0], 1.0), "the wax element used the wax operator");
    expect(approx(res.state[1], 0.1), "the carrier element used its own operator");
    expect(res.state[2] == req.state[2],
           "a kind with no compatible operator is left bit-identical");
    expect(res.elementsEvolved == 2, "only the claimed elements are evolved");
    // Honest accounting: each stage ran on ITS elements, not on all of them.
    expect(res.inferenceCount == 2, "inferences counted per matched element");
    expect(res.stages.size() == 2 && res.stages[0].elementsMatched == 1 &&
               res.stages[1].elementsMatched == 1,
           "each stage reports the elements it actually evaluated");
    expect(res.stages[0].elementKind == "wax_parcel" &&
               res.stages[1].elementKind == "carrier_cell",
           "each stage reports the element kind it was bound to");

    // A kind-free stage still applies to every element, so a shared law and a
    // per-material law compose in one pass.
    auto shared = makeLinear("se_kind_shared.json", {"k"}, {"d_a_dt"}, {{0.0}},
                             {0.01});
    op.addStage("shared_op", DimensionScale::kMacro, shared.get());
    const EvolutionResult mixed = op.evolve(req);
    expect(approx(mixed.state[0], 1.01) && approx(mixed.state[1], 0.11) &&
               approx(mixed.state[2], 0.01),
           "an unbound stage runs on every element, including unclaimed kinds");
    expect(mixed.inferenceCount == 5, "2 kind-bound + 3 shared evaluations");
    expect(mixed.elementsEvolved == 3, "the shared law claims the third element");
  }

  // A lower stage bound to one material cannot supply a synthetic zero
  // intermediate to another. A biased consumer makes this regression visible.
  {
    auto lower = makeLinear("se_kind_producer.json", {"k"}, {"drive"}, {{2.0}}, {0.0});
    auto upper = makeLinear("se_kind_consumer.json", {"drive"}, {"d_a_dt"}, {{1.0}}, {7.0});
    StateEvolution op;
    op.addStage("producer", DimensionScale::kNano, lower.get(), 0);
    op.addStage("consumer", DimensionScale::kMeso, upper.get());
    auto req = twoElementRequest(0.25);
    req.elementKindNames = {"wax", "water"};
    req.elementKindIndex = {0, 1};
    auto res = op.evolve(req);
    expect(res.inferenceCount == 2 && res.elementsEvolved == 1,
           "only the material with a produced intermediate evolves");
    expect(res.state[2] == req.state[2] && res.state[3] == req.state[3],
           "a blocked material is bit-identical despite the consumer's bias");
    expect(res.stages[1].missingInputs == std::vector<std::string>{"drive"},
           "per-material missing intermediates are reported");
    req.shared["drive"] = 3.0;
    res = op.evolve(req);
    expect(res.inferenceCount == 3 && res.elementsEvolved == 2,
           "an explicit shared fallback is available to the other material");
  }

  // Trust counts are per successful evaluation. Feature and joint starvation
  // can overlap on one element and must not count that element twice.
  {
    auto model = makeLinear("se_trust_counts.json", {"k"}, {"d_a_dt"}, {{0}}, {0},
                            -1, R"("trained_scale_bands":["atomic"],
      "input_domain":{"standardized_radius":[10],"input_min":[0],"input_max":[4],
        "occupancy":{"bins":4,"counts":[[1,0,0,1]]},
        "joint":{"centers":[[0]],"radius":0.25}},)");
    expect(model->loaded() && model->hasJointDomain() && model->hasOccupancy(),
           "trust count fixture carries both density checks");
    StateEvolution op;
    op.addStage("off_band", DimensionScale::kMeso, model.get());
    auto req = twoElementRequest(0.1);
    const auto res = op.evolve(req);
    expect(res.inferenceCount == 2 && res.starvedInferenceCount == 2 &&
               res.scaleMismatchedInferenceCount == 2 && res.outOfDomainInferenceCount == 0,
           "overlapping density checks count once per element, separately from off-band and OOD");
    expect(res.stages[0].elementsStarved == 2 && res.stages[0].elementsJointStarved == 2,
           "fixture actually exercises overlapping density failures");
    req.aux = {0, 0};
    const auto covered = op.evolve(req);
    expect(covered.starvedInferenceCount == 0 && covered.scaleMismatchedInferenceCount == 2,
           "off-band counts are independent of density failures");
    StateEvolution onBand;
    onBand.addStage("on_band", DimensionScale::kAtomic, model.get());
    const auto starved = onBand.evolve(twoElementRequest(0.1));
    expect(starved.starvedInferenceCount == 2 && starved.scaleMismatchedInferenceCount == 0,
           "density failures are independent of trained-band matching");
    req.auxNames.clear();
    req.aux.clear();
    const auto blocked = op.evolve(req);
    expect(blocked.inferenceCount == 0 && blocked.starvedInferenceCount == 0 &&
               blocked.scaleMismatchedInferenceCount == 0,
           "missing-input elements contribute no density or band count");
  }

  // Domain routing: unnamed groups decided band by band. Two nano rivals
  // describe `phase` for separate composition regimes; three meso rivals
  // describe `d_temp_dt` and read the nano intermediate, so the meso decision
  // depends on what the nano band inferred for that element.
  //   nano_a: phase = 1        trained on comp ~ -5 (radius 1)
  //   nano_b: phase = comp     (z + 5; inputs are standardized) trained on comp ~ +5 (radius 1)
  //   meso_a: d_temp_dt = 1    trained on phase ~ 1 (radius 0.5)
  //   meso_c: d_temp_dt = 0.5  trained on phase ~ 1 (radius 0.5): cooperates
  //   meso_b: d_temp_dt = 2    trained on phase ~ 5 (radius 0.1)
  {
    auto nanoA = makeLinear("se_route_nano_a.json", {"comp"}, {"phase"}, {{0.0}}, {1.0}, 1.0, "", {-5.0});
    auto nanoB = makeLinear("se_route_nano_b.json", {"comp"}, {"phase"}, {{1.0}}, {5.0}, 1.0, "", {5.0});
    auto mesoA = makeLinear("se_route_meso_a.json", {"phase"}, {"d_temp_dt"}, {{0.0}}, {1.0}, 0.5, "", {1.0});
    auto mesoB = makeLinear("se_route_meso_b.json", {"phase"}, {"d_temp_dt"}, {{0.0}}, {2.0}, 0.1, "", {5.0});
    auto mesoC = makeLinear("se_route_meso_c.json", {"phase"}, {"d_temp_dt"}, {{0.0}}, {0.5}, 0.5, "", {1.0});
    StateEvolution op;
    op.addStage("meso_a", DimensionScale::kMeso, mesoA.get());
    op.addStage("nano_a", DimensionScale::kNano, nanoA.get());
    op.addStage("meso_b", DimensionScale::kMeso, mesoB.get());
    op.addStage("nano_b", DimensionScale::kNano, nanoB.get());
    op.addStage("meso_c", DimensionScale::kMeso, mesoC.get());
    EvolutionRequest req;
    req.fields.push_back({"temp"});
    req.auxNames.push_back("comp");
    req.elementCount = 5;
    req.state = {0.0, 0.0, 0.0, 0.0, 0.0};
    req.aux = {-5.0, -4.6, 5.0, 5.2, 50.0};
    req.dt = 1.0;

    const EvolutionResult plain = op.evolve(req);
    expect(!plain.routing.active && plain.inferenceCount == 25,
           "without routing every stage runs on every element");

    req.routeByDomain = true;
    const EvolutionResult r = op.evolve(req);
    expect(r.routing.active && r.routing.sets.size() == 2, "two rival sets (nano, meso)");
    expect(approx(r.state[0], 1.5) && approx(r.state[1], 1.5),
           "comp ~ -5: nano_a then the two cooperating meso laws (1 + 0.5)");
    expect(approx(r.state[2], 2.0), "comp ~ +5: nano_b then meso_b");
    expect(approx(r.state[3], 0.0), "phase 5.2 is outside every meso domain: no rate");
    expect(approx(r.state[4], 0.0) && r.elementsEvolved == 4,
           "comp 50 is outside every nano domain: element untouched");
    if (r.routing.sets.size() == 2) {
      const auto& nano = r.routing.sets[0];
      const auto& meso = r.routing.sets[1];
      expect(nano.scale == DimensionScale::kNano && nano.models.size() == 2 &&
                 nano.elementsCovered[0] == 2 && nano.elementsCovered[1] == 2 &&
                 nano.elementsUncovered == 1 && nano.elementsOverlapping == 0,
             "nano set: 2 + 2 covered, 1 uncovered");
      expect(meso.models.size() == 3 && meso.elementsOverlapping == 2 &&
                 meso.elementsUncovered == 1 && meso.elementsUnscorable == 1,
             "meso set: overlap on the cooperating pair, one uncovered, one unscorable");
    }
    expect(r.routing.groups.size() == 4, "four unnamed groups");
    std::size_t total = 0;
    for (const auto& group : r.routing.groups) {
      total += group.elements;
      expect(group.id.size() == 9 && group.id[0] == 'd' &&
                 group.id == trech::ml::domainGroupId(group.path),
             "group ids are content-derived");
    }
    expect(total == 5 && r.routing.elementGroup.size() == 5, "every element has a group");
    if (r.routing.elementGroup.size() == 5 && r.routing.groups.size() == 4) {
      const auto& path0 = r.routing.groups[r.routing.elementGroup[0]].path;
      expect(path0 == std::vector<std::string>{"nano_a", "meso_a", "meso_c"},
             "comp ~ -5 path climbs nano_a -> meso_a + meso_c");
      expect(r.routing.elementGroup[0] == r.routing.elementGroup[1],
             "the two comp ~ -5 elements share one group");
      expect(r.routing.groups[r.routing.elementGroup[4]].path.empty(),
             "the uncovered element's path is empty");
    }
    const EvolutionResult again = op.evolve(req);
    expect(again.state == r.state && again.routing.groups.size() == r.routing.groups.size() &&
               again.routing.groups[0].id == r.routing.groups[0].id,
           "routing is deterministic");
  }

  // Routing features: two laws read the SAME input (temperature) over the same
  // range, so input coverage cannot tell them apart; each carries the measured
  // range of the per-element `phase` it was trained on. Finite samples leave a
  // gap at the boundary (0.49 .. 0.50): a gap element runs the nearest law,
  // and an element outside every measured range stays untouched.
  {
    auto bad = makeLinear("se_route_bad.json", {"t"}, {"d_x_dt"}, {{0.0}}, {1.0}, 3.0,
                          "\"routing_domain\":{\"features\":[\"phase\"],\"min\":[1],\"max\":[0]},");
    expect(!bad->loaded(), "a malformed routing_domain fails the load");
    auto solid = makeLinear("se_route_solid.json", {"t"}, {"d_x_dt"}, {{0.0}}, {1.0}, 3.0,
                            "\"routing_domain\":{\"features\":[\"phase\"],\"min\":[0],\"max\":[0.49]},");
    auto liquid = makeLinear("se_route_liquid.json", {"t"}, {"d_x_dt"}, {{0.0}}, {2.0}, 3.0,
                             "\"routing_domain\":{\"features\":[\"phase\"],\"min\":[0.5],\"max\":[1]},");
    expect(solid->loaded() && solid->routingDomain().features.size() == 1 &&
               approx(solid->routingDomain().scale[0], 0.49),
           "routing_domain loads with its default scale");
    StateEvolution op;
    op.addStage("solid_law", DimensionScale::kMeso, solid.get());
    op.addStage("liquid_law", DimensionScale::kMeso, liquid.get());
    EvolutionRequest req;
    req.fields.push_back({"x"});
    req.auxNames = {"phase", "t"};
    req.elementCount = 4;
    req.state = {0.0, 0.0, 0.0, 0.0};
    req.aux = {0.2, 0.0,   0.8, 0.0,   0.492, 0.0,   1.5, 0.0};
    req.dt = 1.0;
    req.routeByDomain = true;
    const EvolutionResult r = op.evolve(req);
    expect(approx(r.state[0], 1.0) && approx(r.state[1], 2.0),
           "the routing feature separates laws whose inputs overlap");
    expect(approx(r.state[2], 1.0), "a gap element runs the nearest law");
    expect(approx(r.state[3], 0.0), "an element outside the envelope stays untouched");
    expect(r.routing.sets.size() == 1 && r.routing.sets[0].elementsNearest == 1 &&
               r.routing.sets[0].elementsUncovered == 1 &&
               r.routing.sets[0].elementsCovered[0] == 2 && r.routing.sets[0].elementsCovered[1] == 1,
           "nearest and uncovered elements are counted");
    req.auxNames = {"t"};
    req.aux = {0.0, 0.0, 0.0, 0.0};
    const EvolutionResult blind = op.evolve(req);
    expect(blind.routing.sets.size() == 1 && blind.routing.sets[0].elementsUnscorable == 4 &&
               approx(blind.state[0], 0.0),
           "a missing routing feature leaves the element unscorable and untouched");
  }

  // In a gap the rivals' distances share one unit per fact (the span of the rivals' combined
  // range). The first law met `share` at one value only, so its own spread is the 1e-9 floor:
  // measured in that unit it could never be the nearest, however close the element is.
  {
    auto formed = makeLinear("se_route_point.json", {"t"}, {"d_x_dt"}, {{0.0}}, {1.0}, 3.0,
                             "\"routing_domain\":{\"features\":[\"share\"],\"min\":[0.9],\"max\":[0.9],\"scale\":[1e-9]},");
    auto molten = makeLinear("se_route_wide.json", {"t"}, {"d_x_dt"}, {{0.0}}, {2.0}, 3.0,
                             "\"routing_domain\":{\"features\":[\"share\"],\"min\":[0],\"max\":[0.8],\"scale\":[0.25]},");
    StateEvolution op;
    op.addStage("formed_law", DimensionScale::kMeso, formed.get());
    op.addStage("molten_law", DimensionScale::kMeso, molten.get());
    EvolutionRequest req;
    req.fields.push_back({"x"});
    req.auxNames = {"share", "t"};
    req.elementCount = 4;
    req.state = {0.0, 0.0, 0.0, 0.0};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    req.aux = {0.87, 0.0,   0.82, 0.0,   nan, 0.0,   0.4, 0.0};
    req.dt = 1.0;
    req.routeByDomain = true;
    const EvolutionResult r = op.evolve(req);
    expect(approx(r.state[0], 1.0) && approx(r.state[1], 2.0),
           "a gap element runs the law whose range is nearer in shared units");
    expect(approx(r.state[2], 0.0) && r.routing.sets.size() == 1 && r.routing.sets[0].elementsUncovered == 1,
           "a fact that is not a number belongs to no trained regime");
    expect(approx(r.state[3], 2.0) && r.routing.sets[0].elementsNearest == 2 &&
               r.routing.sets[0].elementsOverlapping == 0,
           "only the two gap elements are counted as nearest");
    // An input that is not a number is no nearer to one law than to another.
    req.aux = {0.4, nan,   0.4, 0.0,   0.9, nan,   0.4, 0.0};
    req.state = {0.0, 0.0, 0.0, 0.0};
    const EvolutionResult blind = op.evolve(req);
    expect(approx(blind.state[0], 0.0) && approx(blind.state[2], 0.0) &&
               blind.routing.sets[0].elementsUncovered == 2,
           "an input that is not a number leaves the element untouched");
  }

  // Rival arbitration: two meso laws cover the SAME elements for the same rate.
  // Coverage cannot tell whether they are alternatives (choose one) or
  // cooperating contributions (add them); evidence (reference rates) decides.
  //   law_up:   d_temp_dt = x        law_down: d_temp_dt = 1 - x
  {
    auto up = makeLinear("se_rival_up.json", {"x"}, {"d_temp_dt"}, {{1.0}}, {0.0}, 10.0);
    auto down = makeLinear("se_rival_down.json", {"x"}, {"d_temp_dt"}, {{-1.0}}, {1.0}, 10.0);
    StateEvolution op;
    op.addStage("law_up", DimensionScale::kMeso, up.get());
    op.addStage("law_down", DimensionScale::kMeso, down.get());
    auto request = [](int call) {
      EvolutionRequest req;
      req.fields.push_back({"temp"});
      req.auxNames = {"x"};
      req.elementCount = 64;
      req.state.assign(64, 0.0);
      for (int e = 0; e < 64; ++e) req.aux.push_back(((e * 37 + call * 11) % 64) / 63.0);
      req.dt = 1.0;
      req.routeByDomain = true;
      return req;
    };
    // Without a callback the overlapping rivals cooperate, exactly as before.
    const EvolutionResult plain = op.evolve(request(0));
    expect(approx(plain.state[0], 1.0) && plain.rivals.empty(), "overlapping rivals add without arbitration");

    auto run = [&](auto truth, double* lateError, double* lateSumShare) {
      trech::ml::RivalArbitration pool;
      double err = 0, n = 0, sum = 0, chosen = 0;
      for (int call = 0; call < 40; ++call) {
        EvolutionRequest req = request(call);
        trech::ml::RivalArbitration::Call c;
        c.fieldNames = {"temp"};
        c.featureNames = {"temp", "x"};
        for (int e = 0; e < 64; ++e) { c.features.push_back(0.0); c.features.push_back(req.aux[static_cast<std::size_t>(e)]); }
        for (int e = 0; e < 64; ++e) c.reference.push_back(truth(req.aux[static_cast<std::size_t>(e)]));
        c.seed = 5;
        req.arbitrateRivals = [&](std::vector<trech::ml::RivalCandidates>& sets) { pool.arbitrate(sets, c); };
        const EvolutionResult r = op.evolve(req);
        if (call >= 30) {
          for (int e = 0; e < 64; ++e) {
            const double d = r.state[static_cast<std::size_t>(e)] - truth(req.aux[static_cast<std::size_t>(e)]);
            err += d * d; n += 1;
          }
          for (const auto& rc : r.rivals) for (int ch : rc.choice) { sum += ch < 0 || ch == static_cast<int>(rc.members.size()) ? 1 : 0; chosen += 1; }
        }
      }
      *lateError = std::sqrt(err / n);
      *lateSumShare = chosen > 0 ? sum / chosen : 0.0;
      return pool.summary();
    };
    double altError = 0, altSum = 0, coopError = 0, coopSum = 0;
    // Alternatives by context domain: law_up is right below x = 0.5, law_down above.
    run([](double x) { return x < 0.5 ? x : 1.0 - x; }, &altError, &altSum);
    // Cooperation: the truth is their sum.
    run([](double) { return 1.0; }, &coopError, &coopSum);
    std::printf("rival arbitration: alternatives late rmse %.4f (sum share %.2f); cooperation late rmse %.4f (sum share %.2f)\n",
                altError, altSum, coopError, coopSum);
    expect(altError < 0.05 && altSum < 0.1, "alternative rivals: the evidence picks the right law per context domain");
    expect(coopError < 1e-9 && coopSum > 0.9, "cooperating rivals: the evidence keeps their sum");

    // Ungraded with a fresh pool: nothing learned, so nothing changes.
    trech::ml::RivalArbitration fresh;
    EvolutionRequest req = request(0);
    trech::ml::RivalArbitration::Call c;
    c.fieldNames = {"temp"};
    c.featureNames = {"temp", "x"};
    for (int e = 0; e < 64; ++e) { c.features.push_back(0.0); c.features.push_back(req.aux[static_cast<std::size_t>(e)]); }
    req.arbitrateRivals = [&](std::vector<trech::ml::RivalCandidates>& sets) { fresh.arbitrate(sets, c); };
    const EvolutionResult same = op.evolve(req);
    expect(same.state == plain.state && fresh.empty(), "no evidence and no learned arbiter: byte-identical");

    // Export and restore: a later run deploys the learned choice frozen (the
    // held-out test), or continues learning exactly where the pool stopped.
    {
      auto truth = [](double x) { return x < 0.5 ? x : 1.0 - x; };
      auto step = [&](trech::ml::RivalArbitration& pool, int call, bool graded) {
        EvolutionRequest r = request(call);
        trech::ml::RivalArbitration::Call c;
        c.fieldNames = {"temp"};
        c.featureNames = {"temp", "x"};
        for (int e = 0; e < 64; ++e) { c.features.push_back(0.0); c.features.push_back(r.aux[static_cast<std::size_t>(e)]); }
        if (graded) for (int e = 0; e < 64; ++e) c.reference.push_back(truth(r.aux[static_cast<std::size_t>(e)]));
        c.seed = 5;
        r.arbitrateRivals = [&](std::vector<trech::ml::RivalCandidates>& sets) { pool.arbitrate(sets, c); };
        const EvolutionResult out = op.evolve(r);
        double err = 0;
        for (int e = 0; e < 64; ++e) {
          const double d = out.state[static_cast<std::size_t>(e)] - truth(r.aux[static_cast<std::size_t>(e)]);
          err += d * d;
        }
        return std::make_pair(out.state, std::sqrt(err / 64.0));
      };
      trech::ml::RivalArbitration trained;
      for (int call = 0; call < 40; ++call) step(trained, call, true);
      // Through text, as a later run would read it.
      const auto exported = nlohmann::json::parse(trained.exportState(true).dump());

      trech::ml::RivalArbitration deployed;
      deployed.restore(exported, /*frozen=*/true);
      // The call clock advances (it is time, not learning); everything else must not change.
      auto learned = [](nlohmann::json state) {
        for (auto& [key, set] : state["sets"].items()) set.erase("calls");
        return state.dump();
      };
      const std::string before = learned(deployed.exportState(true));
      double heldOut = 0, n = 0;
      for (int call = 100; call < 120; ++call) {  // contexts this pool never saw in order
        heldOut += step(deployed, call, call % 2 == 0).second;
        n += 1;
      }
      heldOut /= n;
      const auto summary = deployed.summary();
      std::printf("rival arbitration restored frozen: held-out mean rmse %.4f over 20 calls (half graded)\n", heldOut);
      expect(heldOut < 0.05, "a frozen restored pool deploys the learned per-domain choice on new calls");
      expect(learned(deployed.exportState(true)) == before && deployed.frozen(),
             "a frozen pool grades but learns nothing");
      expect(summary.begin()->contains("frozen") && summary.begin()->at("graded_elements").get<double>() > 0,
             "the frozen pool's summary grades the held-out calls");

      trech::ml::RivalArbitration continued;
      continued.restore(exported, /*frozen=*/false);
      bool identical = true;
      for (int call = 40; call < 50; ++call)
        identical = identical && step(trained, call, true).first == step(continued, call, true).first;
      expect(identical, "a restored pool (with rows) continues byte-identically to the original");

      trech::ml::RivalArbitration unseen;
      unseen.restore(nlohmann::json{{"format", "trech_rival_arbitration_v1"}, {"sets", nlohmann::json::object()}}, true);
      expect(step(unseen, 0, true).first == plain.state && unseen.empty(),
             "a frozen pool creates no arbiter for a set it has not seen");
      bool threw = false;
      try { unseen.restore(nlohmann::json{{"format", "nope"}}, false); } catch (const std::exception&) { threw = true; }
      expect(threw, "an unknown state format is rejected");
    }
  }

  if (failures == 0) {
    std::printf("test_state_evolution: OK\n");
  }
  return failures == 0 ? 0 : 1;
}
