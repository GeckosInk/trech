// The rival-operator choices of ctx.evolve, ctx.react, ctx.cascade and ctx.interact, recorded by the
// engine (`record_arbitration: true`) and checked against the arbiter's Lean laws
// (tests/recorded_arbitration.hpp). For each operator two laws of one role cover the same contexts,
// law_up right below x = 0.5 and law_down above it:
//   1. a run learns which one to use from evidence, records every call and exports its arbiters;
//   2. a second run restores them frozen and chooses on graded, ungraded and far contexts.
// Both record sets must satisfy the laws; a record with one forged choice must not.

#include "recorded_arbitration.hpp"

#include "TemporaryDirectory.hpp"

#include "trech/js/JsRuntime.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

namespace fs = std::filesystem;
using trech::ml::ArbitrationRecord;
int failures = 0;

void expect(bool condition, const std::string& what) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  ++failures;
}

bool checksPass(const std::vector<trech::formal::LawCheck>& checks, const std::string& label, bool print = true) {
  bool all = true;
  for (const auto& c : checks) {
    if (print) std::printf("  %-38s samples %-6zu %s\n", c.law.c_str(), c.samples, c.passed ? "pass" : "FAIL");
    if (print && !c.passed) std::fprintf(stderr, "%s %s: %s\n", label.c_str(), c.law.c_str(), c.detail.c_str());
    all = all && c.passed;
  }
  return all;
}

struct Operator {
  std::string name;       // the arbitration pool
  std::string output;     // the models' shared output
  double slope;           // law_up = slope x, law_down = slope (1 - x)
  int calls;              // learning calls
  std::string body;       // JS: call(ctx, xs, truth | null) -> the call's rival reports
};

const std::vector<Operator>& operators() {
  static const std::vector<Operator> list = {
      {"evolve", "d_temp_dt", 1.0, 40, R"JS(
const call = (ctx, x, truth) => {
  const s = {dt: 1, fields: [{name: "temp"}], state: {temp: x.map(() => 0)}, aux: {x}, operator_role: "split",
             record_arbitration: true};
  if (truth) s.reference_rates = {temp: truth};
  return ctx.evolve(s).rival_arbitration;
};)JS"},
      {"react", "hazard_electrolysis", 0.4, 40, R"JS(
const call = (ctx, x, truth) => {
  const fill = v => x.map(() => v);
  const s = {dt: 1, species: ["water", "hydrogen", "oxygen"], aux: {x},
             state: {water: fill(4), hydrogen: fill(0), oxygen: fill(0)}, operator_role: "split",
             channels: [{name: "electrolysis", delta: {water: -2, hydrogen: 2, oxygen: 1}}],
             conservation: [{name: "H", coefficients: {water: 2, hydrogen: 2}},
                            {name: "O", coefficients: {water: 1, oxygen: 2}}],
             record_arbitration: true};
  if (truth) s.reference_hazards = {electrolysis: truth};
  return ctx.react(s).rival_arbitration;
};)JS"},
      // One context per call: the first of the call's contexts.
      {"cascade", "y", 1.0, 80, R"JS(
const call = (ctx, x, truth) => ctx.cascade({x: x[0]}, ["law_up", "law_down"],
  Object.assign({record_arbitration: true}, truth ? {reference: {y: truth[0]}} : {})).__cascade.rival_arbitration;)JS"},
      {"interact", "d_heat_dt", 1.0, 40, R"JS(
const call = (ctx, x, truth) => {
  const both = [], a = [], b = [];
  x.forEach((v, i) => { both.push(v, v); a.push(2 * i); b.push(2 * i + 1); });
  const s = {dt: 1, fields: [{name: "heat", symmetry: "antisymmetric"}], state: {heat: both.map(() => 0)},
             aux: {x: both}, links: {a, b}, operator_role: "split", record_arbitration: true};
  if (truth) s.reference_pairs = {values: {d_heat_dt: truth}};
  return ctx.interact(s).rival_arbitration;
};)JS"}};
  return list;
}

std::vector<nlohmann::json> run(const fs::path& script, std::uint64_t seed) {
  trech::JsRuntime js;
  (void)js.evalExperimentAndGetConfigJson(script.string());
  trech::HookRuntimeContext context{};
  context.determinismMode = "predictive";
  context.seed = seed;
  context.eventId = 0;
  (void)js.dispatchHook("onEventEnd", context, nullptr, false);
  std::vector<nlohmann::json> payloads;
  for (const auto& e : js.takeEmittedRecords()) payloads.push_back(nlohmann::json::parse(e.payloadJson));
  return payloads;
}

void check(const Operator& op, const fs::path& directory) {
  std::printf("ctx.%s\n", op.name.c_str());
  auto model = [&](const char* name, double weight, double bias) {
    const fs::path path = directory / (op.name + "_" + name + ".json");
    const std::string input = op.name == "interact" ? "a_x" : "x";
    std::ofstream(path) << nlohmann::json{{"model", "generic_surrogate_v1"}, {"input_features", {input}},
        {"output_features", {op.output}}, {"input_mean", {0}}, {"input_std", {1}},
        {"input_domain", {{"standardized_radius", {100}}}},
        {"layers", {{{"weights", {{weight}}}, {"bias", {bias}}, {"activation", "none"}}}}}.dump();
    return path.generic_string();
  };
  const std::string up = model("up", op.slope, 0.0), down = model("down", -op.slope, op.slope);
  const std::string head =
      "globalThis.TRECH_CONFIG={run:{nEvents:1,seed:5},determinism:{mode:\"predictive\"},models:[\n"
      " {name:\"law_up\",scale:\"nano\",operator_role:\"split\",element_kind:\"a\",path:\"" + up + "\"},\n"
      " {name:\"law_down\",scale:\"nano\",operator_role:\"split\",element_kind:\"b\",path:\"" + down + "\"}]};\n" + op.body +
      "\nconst N=64, SLOPE=" + std::to_string(op.slope) + ";\n"
      "const xs=(k)=>Array.from({length:N},(_,e)=>((e*37+k*11)%N)/63);\n"
      "const truth=(x)=>x.map(v=>SLOPE*(v<0.5?v:1-v));\n";
  const fs::path learn = directory / (op.name + "_learn.js"), deploy = directory / (op.name + "_deploy.js"),
                 statePath = directory / (op.name + "_state.json");
  // Call 0 is ungraded with no arbiter yet, so it must report nothing. Call 5 is ungraded later.
  std::ofstream(learn) << head << "globalThis.TRECH_HOOKS={onEventEnd(ctx){\n"
      " ctx.emit(\"silent\",{silent:call(ctx,xs(0),null)===undefined});\n"
      " for(let k=0;k<" << op.calls << ";k++){const x=xs(k); ctx.emit(\"call\",call(ctx,x,k===5?null:truth(x)));}\n"
      " ctx.emit(\"state\",ctx.arbitrationState());\n}};\n";
  // The last four calls lie far outside the learned contexts (x in [0, 1]).
  std::ofstream(deploy) << head << "const STATE=TRECH_READ_JSON(\"" << statePath.generic_string() << "\");\n"
      "globalThis.TRECH_HOOKS={onEventEnd(ctx){\n ctx.restoreArbitration(STATE,{frozen:true});\n"
      " for(let k=0;k<12;k++){const x=xs(100+k).map(v=>k<8?v:20+v); ctx.emit(\"call\",call(ctx,x,k%2?truth(x):null));}\n}};\n";

  std::vector<ArbitrationRecord> learned, frozen;
  nlohmann::json state;
  for (const auto& p : run(learn, 5)) {
    if (p.contains("silent")) expect(p.at("silent").get<bool>(), op.name + ": no evidence and no arbiter must report nothing");
    else if (p.contains("pools")) state = p;
    else learned.push_back(trech::ml::arbitrationRecordFromJson(p.at("sets").at(0).at("arbitration_record")));
  }
  expect(static_cast<int>(learned.size()) == op.calls && !state.is_null(), op.name + ": one record per learning call");
  if (learned.empty() || state.is_null()) return;
  std::ofstream(statePath) << state.dump();
  std::string key;
  for (const auto& p : run(deploy, 6)) {
    key = p.at("sets").at(0).at("set").get<std::string>();
    frozen.push_back(trech::ml::arbitrationRecordFromJson(p.at("sets").at(0).at("arbitration_record")));
  }
  expect(frozen.size() == 12, op.name + ": one record per deployment call");
  const auto& sets = state.at("pools").at(op.name).at("sets");
  expect(sets.contains(key), op.name + ": the record names its set in the exported state");
  if (!sets.contains(key)) return;

  const auto learning = recorded_arbitration::checkLearning(learned);
  std::printf(" learned over %zu calls: %zu separate the laws, prior on %zu, learned policy on %zu\n", learning.calls,
              learning.separating, learning.priorCalls, learning.learnedCalls);
  expect(checksPass(learning.checks, op.name), op.name + ": the learning run's records satisfy the laws");
  expect(learning.graded + 1 == learning.calls && learning.priorCalls >= learned.front().options.evidenceCalls &&
             learning.priorCalls < learning.calls, op.name + ": both sides of the evidence start are exercised");
  const auto deployed = recorded_arbitration::check(frozen, sets.at(key).at("arbiter"));
  std::printf(" deployed frozen over %zu calls: %zu elements, %zu unseen, %zu learned, policy %s\n", deployed.calls,
              deployed.elements, deployed.unseen, deployed.learned, deployed.policy.c_str());
  expect(checksPass(deployed.checks, op.name), op.name + ": the frozen deployment's records satisfy the laws");
  expect(deployed.unseen > 0 && deployed.unseen < deployed.elements && deployed.learned > 0,
         op.name + ": the deployment meets known and unseen contexts");

  // Negative controls: another last choice, and evidence claimed to start on the first call.
  auto forgedLearning = learned;
  forgedLearning.back().selection[0] = (forgedLearning.back().selection[0] + 1) % 3;
  forgedLearning.front().policy = "recent_leader";
  const auto refuted = recorded_arbitration::checkLearning(forgedLearning).checks;
  for (const char* law : {"learning.recorded_replay", "learning.recorded_reference_free", "evidence_start.recorded_started"})
    expect(std::any_of(refuted.begin(), refuted.end(), [&](const auto& c) { return c.law == law && !c.passed; }),
           op.name + ": a forged learning record must fail " + law);
  auto forgedFrozen = frozen;
  forgedFrozen.back().selection[0] = (forgedFrozen.back().selection[0] + 1) % 3;
  expect(!checksPass(recorded_arbitration::check(forgedFrozen, sets.at(key).at("arbiter")).checks, op.name, false),
         op.name + ": a forged frozen choice must fail");
}

}  // namespace

int main() {
  const trech::test::TemporaryDirectory fixture("trech_rival_records");
  try {
    for (const Operator& op : operators()) check(op, fixture.path());
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
  return failures ? 1 : 0;
}
