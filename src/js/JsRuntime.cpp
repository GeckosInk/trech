#include "trech/js/JsRuntime.hpp"
#include "JsEngineBackend.hpp"

#include "trech/js/DeterministicMath.h"

#include "trech/core/Config.hpp"
#include "trech/core/Provenance.hpp"
#include "trech/core/ScalarField.hpp"
#include "trech/core/SolidProcess.hpp"
#include "trech/core/TriangleMesh.hpp"
#include "trech/core/FormalLaws.hpp"
#include "trech/core/Trace.hpp"
#include "trech/ml/BoundedStep.hpp"
#include "trech/ml/DiscreteTransition.hpp"
#include "trech/ml/DomainDiscovery.hpp"
#include "trech/ml/DomainLearner.hpp"
#include "trech/ml/FieldEvolution.hpp"
#include "trech/ml/RivalArbitration.hpp"
#include "trech/ml/GenericSurrogate.hpp"
#include "trech/ml/GroupHierarchy.hpp"
#include "trech/ml/PairInteraction.hpp"
#include "trech/ml/ScaleCascade.hpp"
#include "trech/ml/StateEvolution.hpp"

#include <algorithm>
#include <utility>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

// This file is the JavaScript host, written once against the QuickJS C API. The default build
// compiles it with QuickJS; src/js/JsRuntimeV8.cpp defines TRECH_JS_BACKEND_V8 and compiles it
// again against the V8 implementation of the same API (src/js/V8QuickJsApi.hpp). Each build
// lives in its own namespace and is reached through the trech::JsRuntime facade.
#ifdef TRECH_JS_BACKEND_V8
#include "V8QuickJsApi.hpp"
#define TRECH_JS_BACKEND_NS v8engine
#define TRECH_JS_ENTER(context) ::trech::v8engine::JsEnter trechJsEnter_(context)
#else
extern "C" {
#include "quickjs.h"
}
#define TRECH_JS_BACKEND_NS quickjs
#define TRECH_JS_ENTER(context) ((void)0)
#endif

namespace trech {
namespace TRECH_JS_BACKEND_NS {

// The engine-specific host behind trech::JsRuntime (see JsEngineBackend.hpp).
class JsRuntime final : public JsEngineBackend {
public:
  JsRuntime();
  ~JsRuntime() override;
  JsRuntime(const JsRuntime&) = delete;
  JsRuntime& operator=(const JsRuntime&) = delete;

  std::string evalExperimentAndGetConfigJson(const std::string& path) override;
  void setScriptParameterOverrides(const std::vector<std::string>& overrides) override;
  void setPrecisionRefinement(double factor) override;
  std::string scriptParametersJson() const override;
  std::string authoringMetadataJson() const override;
  std::vector<std::string> sourceFiles() const override;
  std::vector<JsSourceDigest> sourceDigests() const override;
  void swap(JsRuntime& other) noexcept;
  HookDispatchReport dispatchHook(const std::string& hookName, const HookRuntimeContext& context,
                                  TrechConfig* cfgForPatch, bool allowPatch) override;
  std::vector<HookEmitRecord> takeEmittedRecords() override;
  void loadDeclaredModels() override;
  std::vector<std::string> loadedModelNames() const override;
  std::string modelArtifactsJson() const override;
  std::string pubchemInputsJson() const override;
  int totalPredictCount() const override;
  int totalOutOfDomainCount() const override;

private:
  struct Impl;
  Impl* impl_ = nullptr;
};

struct ModelOperatorMetadata {
  std::string declaredPath;
  std::string role;
  std::vector<std::string> requiredContextKeys;
  std::string elementKind;
};

struct JsRuntimeState {
  std::string baseDir;
  std::vector<std::string> includeStack;
  std::vector<std::string> sourceFiles;
  // SHA-256 of the bytes each script source and TRECH_READ_JSON data file had when this
  // evaluation read them (first read wins), so identities never re-read a later edit.
  std::map<std::string, std::string> sourceDigests;
  std::vector<std::string> dataFiles;
  // PubChem cache records TRECH_PUBCHEM returned, by the name it was called with (first read
  // wins): {file, bytes, sha256}, the record shape of trech_pubchem_input_snapshot_v1.
  std::map<std::string, nlohmann::json> pubchemReads;
  std::string lastConfigJson;
  std::string activeHookName;
  HookRuntimeContext activeHookContext;
  // Lazily built once per dispatch, shared by all five inference entry points.
  // Callers copy it before applying overrides or merging model outputs.
  std::optional<std::unordered_map<std::string, double>> ambientGeant4Seed;
  std::vector<HookEmitRecord> emittedRecords;
  std::vector<HookEmitRecord> callEmits;
  int callMaxEmitsPerCallback = 0;
  int callMaxEmitPayloadBytes = 0;
  std::size_t callDroppedEmits = 0;
  bool experimentLoaded = false;
  // Typed scenario values declared through TRECH_VALUE. Overrides arrive from
  // `trech run/inspect --param name=<json>`; definitions are retained in source
  // order for Studio's right-sidebar controls.
  nlohmann::json scriptParameterOverrides = nlohmann::json::object();
  std::set<std::string> usedScriptParameterOverrides;
  std::vector<nlohmann::json> scriptParameters;
  std::map<std::string, nlohmann::json> scriptParameterDefinitions;
  // Scenario-declared learned-inference models, keyed by config name. Loaded
  // once after config eval; called from hooks via ctx.predict. std::map keeps
  // the provenance model-name listing deterministic (sorted).
  std::map<std::string, std::unique_ptr<trech::ml::GenericSurrogate>> models;
  // Closed triangle meshes registered through TRECH_MESH_CREATE; the handle is the index.
  std::vector<std::unique_ptr<trech::TriangleMesh>> meshes;
  // Per-model dimension-scale band (name -> "atomic"/.../"macro"/""), captured
  // alongside the models so `ctx.cascade` can chain them by scale.
  std::map<std::string, std::string> modelScales;
  // Contextual operator selection metadata. Models without a role remain
  // ordinary point/cascade models and are never pulled into ctx.evolve merely
  // because they happen to be declared in the same scenario.
  std::map<std::string, ModelOperatorMetadata> modelOperatorMetadata;
  std::size_t callReactSequence = 0;  // deterministic sub-seed per ctx.react call
  std::size_t callPredictCount = 0;   // reset per dispatch (report parity)
  std::size_t totalPredictCount = 0;  // run-total (init-hook path etc.)
  // Subset of the above that ran outside the model's trained domain
  // (low-confidence extrapolations) -- workstream 3a run-level accountability.
  std::size_t callOutOfDomainCount = 0;
  std::size_t totalOutOfDomainCount = 0;
  // Bounded-step escapes of ctx.evolve / ctx.interact (per dispatch and per runtime); the first one
  // of a runtime writes one trace warning.
  std::size_t callNonFiniteSteps = 0;
  std::size_t totalNonFiniteSteps = 0;
  std::size_t callStarvedCount = 0;
  std::size_t callScaleMismatchCount = 0;
  // Engine-trace attribution for the running hook invocation (only counted while tracing):
  // ctx.* inference calls made, how many returned an engine result, ctx.authored reports.
  std::size_t callEngineCalls = 0;
  std::size_t callEngineBacked = 0;
  std::size_t callAuthored = 0;
  // Online domain learners (ctx.learnDomains), persistent across hook calls
  // of one run and keyed by their scenario-chosen name.
  std::map<std::string, std::unique_ptr<trech::ml::DomainLearner>> domainLearners;
  // Engine field-evolution arbiters (ctx.evolveField), keyed by the declared field name.
  std::map<std::string, std::unique_ptr<trech::ml::FieldEvolution>> fieldEvolutions;
  // Declared solid bodies (ctx.evolveSolid), keyed by the declared body name.
  std::map<std::string, std::unique_ptr<trech::solid::SolidProcess>> solids;
  // Evidence-driven choice among overlapping ctx.evolve rivals, keyed by rival set.
  trech::ml::RivalArbitration rivalArbitration;
  // The same for overlapping ctx.react hazard rivals (separate evidence).
  trech::ml::RivalArbitration reactRivalArbitration;
  // The same for ctx.cascade stages of one band that declare a shared output.
  trech::ml::RivalArbitration cascadeRivalArbitration;  // The same for routed ctx.interact pair rivals.
  trech::ml::RivalArbitration interactRivalArbitration;
};

// Adds one call's bounded-step escapes (Trech.Methods.Evolve: a non-finite increment or a NaN
// result) to the dispatch and runtime totals. The runtime's first one writes a trace warning, which
// reaches stderr when the trace is off, so a run cannot carry NaN state silently.
void countNonFiniteSteps(JsRuntimeState& state, const char* call, std::size_t steps) {
  if (steps == 0) return;
  const bool first = state.totalNonFiniteSteps == 0;
  state.callNonFiniteSteps += steps;
  state.totalNonFiniteSteps += steps;
  if (first)
    trech::trace::record(trech::trace::Level::Summary, "operator",
                         std::string(call) + " took a non-finite step (outside the bounded-step theorems)",
                         {{"call", call}, {"non_finite_steps", steps}, {"hook", state.activeHookName}}, "warn");
}

struct JsRuntime::Impl {
  JSRuntime* rt = nullptr;
  JSContext* ctx = nullptr;
  JsRuntimeState state;
  mutable std::mutex mutex;
};

static std::string readFile(const std::string& path) {
  std::ifstream file(path);
  if (!file) {
    throw std::runtime_error("Cannot open: " + path);
  }
  std::stringstream buffer;
  buffer << file.rdbuf();
  return buffer.str();
}

static std::string baseDirFromPath(const std::string& path) {
  std::filesystem::path pathObj(path);
  if (pathObj.has_parent_path()) {
    return pathObj.parent_path().string();
  }
  return ".";
}

static std::string resolveIncludePath(const JsRuntimeState* state,
                                      const std::string& includePath) {
  std::filesystem::path inc(includePath);
  if (inc.is_absolute()) {
    return inc.lexically_normal().string();
  }
  std::filesystem::path base(".");
  if (state && !state->includeStack.empty()) {
    base = std::filesystem::path(state->includeStack.back()).parent_path();
  } else if (state && !state->baseDir.empty()) {
    base = state->baseDir;
  }
  return (base / inc).lexically_normal().string();
}

static std::string slugifyPubChemName(const std::string& name) {
  std::string out;
  bool lastDash = false;
  for (unsigned char ch : name) {
    if (std::isalnum(ch)) {
      out.push_back(static_cast<char>(std::tolower(ch)));
      lastDash = false;
    } else if (!lastDash && !out.empty()) {
      out.push_back('-');
      lastDash = true;
    }
  }
  while (!out.empty() && out.back() == '-') {
    out.pop_back();
  }
  return out;
}

static std::vector<std::filesystem::path> pubChemCacheDirs(const JsRuntimeState* state) {
  std::vector<std::filesystem::path> dirs;
  if (const char* env = std::getenv("TRECH_PUBCHEM_CACHE_DIR")) {
    if (env[0] != '\0') {
      dirs.emplace_back(env);
    }
  }
  if (state && !state->baseDir.empty()) {
    dirs.push_back((std::filesystem::path(state->baseDir) / ".." / ".." /
                    "data" / "pubchem").lexically_normal());
  }
  dirs.push_back((std::filesystem::current_path() / "data" / "pubchem").lexically_normal());
  return dirs;
}

static std::string readPubChemCompoundJson(const JsRuntimeState* state,
                                           const std::string& name,
                                           std::filesystem::path& resolvedPath) {
  const std::string slug = slugifyPubChemName(name);
  if (slug.empty()) {
    throw std::runtime_error("empty PubChem compound name");
  }
  for (const auto& dir : pubChemCacheDirs(state)) {
    std::filesystem::path candidate = dir / (slug + ".json");
    if (!std::filesystem::exists(candidate)) {
      continue;
    }
    resolvedPath = candidate.lexically_normal();
    return readFile(resolvedPath.string());
  }
  throw std::runtime_error("PubChem cache miss for '" + name +
                           "' (set TRECH_PUBCHEM_CACHE_DIR or fetch it first)");
}

static std::string normalizeDeterminismMode(std::string mode) {
  for (auto& ch : mode) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  if (mode == "predictive") {
    return mode;
  }
  return "strict";
}

static std::string jsonStringifyValue(JSContext* ctx, JSValueConst value) {
  JSValue jsonValue = JS_JSONStringify(ctx, value, JS_UNDEFINED, JS_UNDEFINED);
  if (JS_IsException(jsonValue)) {
    JS_FreeValue(ctx, jsonValue);
    return {};
  }
  const char* raw = JS_ToCString(ctx, jsonValue);
  std::string out = raw ? raw : "";
  if (raw) {
    JS_FreeCString(ctx, raw);
  }
  JS_FreeValue(ctx, jsonValue);
  return out;
}

static bool validScriptParameterId(const std::string& id) {
  if (id.empty()) {
    return false;
  }
  for (unsigned char ch : id) {
    if (!std::isalnum(ch) && ch != '_' && ch != '-' && ch != '.') {
      return false;
    }
  }
  return true;
}

static bool scriptParameterValueValid(const nlohmann::json& definition,
                                      const nlohmann::json& value,
                                      std::string& reason) {
  const std::string type = definition.value("type", std::string());
  if (type == "number") {
    if (!value.is_number() || !std::isfinite(value.get<double>())) {
      reason = "must be a finite number";
      return false;
    }
  } else if (type == "integer") {
    if (!value.is_number_integer()) {
      reason = "must be an integer";
      return false;
    }
  } else if (type == "boolean") {
    if (!value.is_boolean()) {
      reason = "must be a boolean";
      return false;
    }
  } else if (type == "string") {
    if (!value.is_string()) {
      reason = "must be a string";
      return false;
    }
  } else if (type == "choice") {
    const auto choices = definition.find("choices");
    if (choices == definition.end() || !choices->is_array() || choices->empty()) {
      reason = "requires a non-empty choices array";
      return false;
    }
    if (std::find(choices->begin(), choices->end(), value) == choices->end()) {
      reason = "must be one of the declared choices";
      return false;
    }
  } else {
    reason = "has unsupported type '" + type + "'";
    return false;
  }

  if ((type == "number" || type == "integer") && value.is_number()) {
    const double numeric = value.get<double>();
    if (definition.contains("min") && definition.at("min").is_number() &&
        numeric < definition.at("min").get<double>()) {
      reason = "is below min";
      return false;
    }
    if (definition.contains("max") && definition.at("max").is_number() &&
        numeric > definition.at("max").get<double>()) {
      reason = "is above max";
      return false;
    }
  }
  return true;
}

// __TRECH_VALUE(name, definition) is wrapped by the ergonomic TRECH_VALUE
// helpers installed below. It validates metadata and returns either the
// command-line/Studio override or the declaration's default.
static JSValue jsTrechValue(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                            JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state || argc < 2) {
    return JS_ThrowTypeError(ctx, "TRECH_VALUE requires a name and definition");
  }
  const char* rawId = JS_ToCString(ctx, argv[0]);
  if (!rawId) {
    return JS_ThrowTypeError(ctx, "TRECH_VALUE name must be a string");
  }
  const std::string id = rawId;
  JS_FreeCString(ctx, rawId);
  if (!validScriptParameterId(id)) {
    return JS_ThrowTypeError(
        ctx, "TRECH_VALUE name may contain only letters, digits, '.', '_' and '-'");
  }

  const std::string rawDefinition = jsonStringifyValue(ctx, argv[1]);
  nlohmann::json supplied = nlohmann::json::parse(
      rawDefinition, nullptr, /*allow_exceptions=*/false);
  if (!supplied.is_object() || !supplied.contains("default")) {
    return JS_ThrowTypeError(ctx, "TRECH_VALUE definition requires a default value");
  }

  nlohmann::json definition = nlohmann::json::object();
  definition["id"] = id;
  if (!supplied.contains("type") || !supplied.at("type").is_string()) {
    return JS_ThrowTypeError(ctx, "TRECH_VALUE type must be a string");
  }
  if (supplied.contains("label") && !supplied.at("label").is_string()) {
    return JS_ThrowTypeError(ctx, "TRECH_VALUE label must be a string");
  }
  for (const char* key : {"description", "group", "unit"}) {
    if (supplied.contains(key) && !supplied.at(key).is_string()) {
      return JS_ThrowTypeError(ctx, "TRECH_VALUE %s must be a string", key);
    }
  }
  definition["type"] = supplied.at("type");
  definition["label"] = supplied.contains("label") ? supplied.at("label")
                                                      : nlohmann::json(id);
  definition["default"] = supplied.at("default");
  for (const char* key : {"description", "group", "unit", "min", "max", "step",
                          "choices"}) {
    if (supplied.contains(key)) {
      definition[key] = supplied.at(key);
    }
  }
  const std::string type = definition.value("type", std::string());
  if (type == "number" || type == "integer") {
    for (const char* key : {"min", "max", "step"}) {
      if (definition.contains(key) &&
          (!definition.at(key).is_number() ||
           !std::isfinite(definition.at(key).get<double>()))) {
        return JS_ThrowTypeError(ctx, "TRECH_VALUE numeric %s must be finite", key);
      }
      if (type == "integer" && definition.contains(key) &&
          !definition.at(key).is_number_integer()) {
        return JS_ThrowTypeError(ctx, "TRECH_VALUE integer %s must be an integer", key);
      }
    }
  }
  if ((type == "number" || type == "integer") && definition.contains("step") &&
      definition.at("step").get<double>() <= 0.0) {
    return JS_ThrowRangeError(ctx, "TRECH_VALUE numeric step must be positive");
  }
  if ((type == "number" || type == "integer") && definition.contains("min") &&
      definition.contains("max") && definition.at("min").is_number() &&
      definition.at("max").is_number() &&
      definition.at("min").get<double>() > definition.at("max").get<double>()) {
    return JS_ThrowRangeError(ctx, "TRECH_VALUE min must not exceed max");
  }
  std::string reason;
  if (!scriptParameterValueValid(definition, definition.at("default"), reason)) {
    return JS_ThrowTypeError(ctx, "TRECH_VALUE '%s' default %s", id.c_str(), reason.c_str());
  }
  if (state->scriptParameterDefinitions.count(id) != 0) {
    return JS_ThrowTypeError(ctx, "TRECH_VALUE name '%s' is declared more than once", id.c_str());
  }

  nlohmann::json selected = definition.at("default");
  bool overridden = false;
  const auto override = state->scriptParameterOverrides.find(id);
  if (override != state->scriptParameterOverrides.end()) {
    if (!scriptParameterValueValid(definition, *override, reason)) {
      return JS_ThrowRangeError(ctx, "TRECH_VALUE '%s' override %s", id.c_str(), reason.c_str());
    }
    selected = *override;
    overridden = true;
    state->usedScriptParameterOverrides.insert(id);
  }
  definition["value"] = selected;
  definition["overridden"] = overridden;
  state->scriptParameterDefinitions[id] = definition;
  state->scriptParameters.push_back(definition);

  const std::string selectedJson = selected.dump();
  return JS_ParseJSON(ctx, selectedJson.c_str(), selectedJson.size(), "<TRECH_VALUE>");
}

// Leaf paths of an override patch (an empty object or any non-object is a leaf).
static void collectPatchLeaves(const nlohmann::json& j, const std::string& path,
                               std::vector<std::string>& out) {
  if (!j.is_object() || j.empty()) {
    if (!path.empty()) {
      out.push_back(path);
    }
    return;
  }
  for (auto it = j.begin(); it != j.end(); ++it) {
    const auto& key = it.key();
    const std::string leafPath = key.empty() || key.find_first_of(".[]") != std::string::npos
                                     ? path + "[" + nlohmann::json(key).dump() + "]"
                                     : (path.empty() ? key : path + "." + key);
    collectPatchLeaves(it.value(), leafPath, out);
  }
}

// Arrays are atomic leaves. Object components are reported at the axis itself.
static std::vector<std::string> ignoredPatchLeaves(const nlohmann::json& patch,
                                                   const std::vector<std::string>& applied) {
  std::vector<std::string> leaves;
  collectPatchLeaves(patch, "", leaves);
  std::vector<std::string> ignored;
  for (const auto& leaf : leaves) {
    if (std::find(applied.begin(), applied.end(), leaf) == applied.end()) {
      ignored.push_back(leaf);
    }
  }
  return ignored;
}

static void patchHookTriple(const nlohmann::json& value, const std::string& path,
                            std::vector<std::string>& appliedPaths,
                            double& x, double& y, double& z) {
  if (value.is_array() && value.size() >= 3 && value[0].is_number() &&
      value[1].is_number() && value[2].is_number()) {
    x = value[0].get<double>();
    y = value[1].get<double>();
    z = value[2].get<double>();
    appliedPaths.push_back(path);
    return;
  }
  if (!value.is_object()) return;

  const auto patchAxis = [&](const char* axis, double& component) {
    const auto it = value.find(axis);
    if (it != value.end() && it->is_number()) {
      component = it->get<double>();
      appliedPaths.push_back(path + "." + axis);
    }
  };
  patchAxis("x", x);
  patchAxis("y", y);
  patchAxis("z", z);
}

static void patchHookInt(const nlohmann::json& run, const char* key, int minimum,
                         int& target, std::vector<std::string>& appliedPaths) {
  const auto it = run.find(key);
  if (it == run.end() || !it->is_number_integer() ||
      (!it->is_number_unsigned() && it->get<std::int64_t>() < 0)) return;

  const auto value = it->get<std::uint64_t>();
  if (value >= static_cast<std::uint64_t>(minimum) &&
      value <= static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
    target = static_cast<int>(value);
    appliedPaths.push_back(std::string("run.") + key);
  }
}

static bool applyHookOverridePatch(TrechConfig& cfg, const nlohmann::json& patch,
                                   std::vector<std::string>& appliedPaths) {
  if (!patch.is_object()) {
    return false;
  }

  if (patch.contains("beam") && patch.at("beam").is_object()) {
    const auto& beam = patch.at("beam");
    if (beam.contains("particle") && beam.at("particle").is_string()) {
      cfg.beam.particle = beam.at("particle").get<std::string>();
      appliedPaths.push_back("beam.particle");
    }
    if (beam.contains("energyMeV") && beam.at("energyMeV").is_number()) {
      cfg.beam.energyMeV = beam.at("energyMeV").get<double>();
      appliedPaths.push_back("beam.energyMeV");
    }
    if (beam.contains("direction")) {
      patchHookTriple(beam.at("direction"), "beam.direction", appliedPaths,
                      cfg.beam.directionX, cfg.beam.directionY, cfg.beam.directionZ);
    }
    if (beam.contains("originMm")) {
      patchHookTriple(beam.at("originMm"), "beam.originMm", appliedPaths,
                      cfg.beam.originXMm, cfg.beam.originYMm, cfg.beam.originZMm);
    }
  }

  if (patch.contains("run") && patch.at("run").is_object()) {
    const auto& run = patch.at("run");
    patchHookInt(run, "nEvents", 1, cfg.run.nEvents, appliedPaths);
    patchHookInt(run, "threads", 0, cfg.run.threads, appliedPaths);
    if (run.contains("seed") && run.at("seed").is_number_unsigned()) {
      cfg.run.seed = run.at("seed").get<std::uint64_t>();
      appliedPaths.push_back("run.seed");
    } else if (run.contains("seed") && run.at("seed").is_number_integer()) {
      const auto seed = run.at("seed").get<long long>();
      if (seed >= 0) {
        cfg.run.seed = static_cast<std::uint64_t>(seed);
        appliedPaths.push_back("run.seed");
      }
    }
  }

  if (patch.contains("optics") && patch.at("optics").is_object()) {
    const auto& optics = patch.at("optics");
    if (optics.contains("enable") && optics.at("enable").is_boolean()) {
      cfg.optics.enable = optics.at("enable").get<bool>();
      appliedPaths.push_back("optics.enable");
    }
    if (optics.contains("refractiveIndex") && optics.at("refractiveIndex").is_number()) {
      cfg.optics.refractiveIndex = optics.at("refractiveIndex").get<double>();
      appliedPaths.push_back("optics.refractiveIndex");
    }
    if (optics.contains("absorptionLengthMm") &&
        optics.at("absorptionLengthMm").is_number()) {
      cfg.optics.absorptionLengthMm = optics.at("absorptionLengthMm").get<double>();
      appliedPaths.push_back("optics.absorptionLengthMm");
    }
    if (optics.contains("scatterLengthMm") && optics.at("scatterLengthMm").is_number()) {
      cfg.optics.scatterLengthMm = optics.at("scatterLengthMm").get<double>();
      appliedPaths.push_back("optics.scatterLengthMm");
    }
  }

  if (patch.contains("system") && patch.at("system").is_object()) {
    const auto& system = patch.at("system");
    if (system.contains("enable") && system.at("enable").is_boolean()) {
      cfg.system.enable = system.at("enable").get<bool>();
      appliedPaths.push_back("system.enable");
    }
    if (system.contains("mode") && system.at("mode").is_string()) {
      cfg.system.mode = system.at("mode").get<std::string>();
      appliedPaths.push_back("system.mode");
    }
    if (system.contains("frame") && system.at("frame").is_string()) {
      cfg.system.frame = system.at("frame").get<std::string>();
      appliedPaths.push_back("system.frame");
    }
    if (system.contains("ensemble") && system.at("ensemble").is_string()) {
      cfg.system.ensemble = system.at("ensemble").get<std::string>();
      appliedPaths.push_back("system.ensemble");
    }
    if (system.contains("volumeMm3") && system.at("volumeMm3").is_number()) {
      cfg.system.volumeMm3 = system.at("volumeMm3").get<double>();
      appliedPaths.push_back("system.volumeMm3");
    }
  }

  if (patch.contains("stratify") && patch.at("stratify").is_object()) {
    const auto& stratify = patch.at("stratify");
    if (stratify.contains("edepMeVThreshold") &&
        stratify.at("edepMeVThreshold").is_number()) {
      cfg.stratify.edepMeVThreshold = stratify.at("edepMeVThreshold").get<double>();
      appliedPaths.push_back("stratify.edepMeVThreshold");
    }
    if (stratify.contains("opticalTrackLengthMmThreshold") &&
        stratify.at("opticalTrackLengthMmThreshold").is_number()) {
      cfg.stratify.opticalTrackLengthMmThreshold =
          stratify.at("opticalTrackLengthMmThreshold").get<double>();
      appliedPaths.push_back("stratify.opticalTrackLengthMmThreshold");
    }
    if (stratify.contains("totalTrackLengthMmThreshold") &&
        stratify.at("totalTrackLengthMmThreshold").is_number()) {
      cfg.stratify.totalTrackLengthMmThreshold =
          stratify.at("totalTrackLengthMmThreshold").get<double>();
      appliedPaths.push_back("stratify.totalTrackLengthMmThreshold");
    }
    if (stratify.contains("totalTrackCountThreshold") &&
        stratify.at("totalTrackCountThreshold").is_number_integer()) {
      cfg.stratify.totalTrackCountThreshold =
          stratify.at("totalTrackCountThreshold").get<int>();
      appliedPaths.push_back("stratify.totalTrackCountThreshold");
    }
    if (stratify.contains("totalStepCountThreshold") &&
        stratify.at("totalStepCountThreshold").is_number_integer()) {
      cfg.stratify.totalStepCountThreshold =
          stratify.at("totalStepCountThreshold").get<int>();
      appliedPaths.push_back("stratify.totalStepCountThreshold");
    }
    if (stratify.contains("opticalPhotonTrackThreshold") &&
        stratify.at("opticalPhotonTrackThreshold").is_number_integer()) {
      cfg.stratify.opticalPhotonTrackThreshold =
          stratify.at("opticalPhotonTrackThreshold").get<int>();
      appliedPaths.push_back("stratify.opticalPhotonTrackThreshold");
    }
    if (stratify.contains("opticalPhotonStepThreshold") &&
        stratify.at("opticalPhotonStepThreshold").is_number_integer()) {
      cfg.stratify.opticalPhotonStepThreshold =
          stratify.at("opticalPhotonStepThreshold").get<int>();
      appliedPaths.push_back("stratify.opticalPhotonStepThreshold");
    }
    if (stratify.contains("labelPredictable") &&
        stratify.at("labelPredictable").is_string()) {
      cfg.stratify.labelPredictable =
          stratify.at("labelPredictable").get<std::string>();
      appliedPaths.push_back("stratify.labelPredictable");
    }
    if (stratify.contains("labelExceptional") &&
        stratify.at("labelExceptional").is_string()) {
      cfg.stratify.labelExceptional =
          stratify.at("labelExceptional").get<std::string>();
      appliedPaths.push_back("stratify.labelExceptional");
    }
    if (stratify.contains("labelUnclassified") &&
        stratify.at("labelUnclassified").is_string()) {
      cfg.stratify.labelUnclassified =
          stratify.at("labelUnclassified").get<std::string>();
      appliedPaths.push_back("stratify.labelUnclassified");
    }
  }

  return !appliedPaths.empty();
}

static std::uint64_t hashHookSeed(const std::string& hookName,
                                  const HookRuntimeContext& context) {
  std::uint64_t hash = 14695981039346656037ull;
  const std::uint64_t prime = 1099511628211ull;
  const auto mixByte = [&](unsigned char byte) {
    hash ^= static_cast<std::uint64_t>(byte);
    hash *= prime;
  };
  for (unsigned char ch : hookName) {
    mixByte(ch);
  }
  const auto mixIntegral = [&](std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
      mixByte(static_cast<unsigned char>((value >> (8 * i)) & 0xffu));
    }
  };
  mixIntegral(context.seed);
  mixIntegral(static_cast<std::uint64_t>(context.nEvents));
  mixIntegral(static_cast<std::uint64_t>(context.eventId + 1));
  mixIntegral(static_cast<std::uint64_t>(context.stepIndex + 1));
  // Track hooks only: every track of an event gets its own stream. Mixing it
  // conditionally leaves every other hook's seed (and ctx.rng replay) unchanged.
  if (context.hasTrackDetail) {
    mixIntegral(static_cast<std::uint64_t>(context.trackId + 1));
  }
  return hash;
}

static std::uint64_t xorshift64(std::uint64_t state) {
  state ^= (state << 13);
  state ^= (state >> 7);
  state ^= (state << 17);
  return state;
}

static JSValue jsHookEmit(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                          JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) {
    return JS_EXCEPTION;
  }
  if (argc < 1) {
    return JS_ThrowTypeError(ctx, "ctx.emit(tag, payload) requires a tag");
  }
  const char* tagRaw = JS_ToCString(ctx, argv[0]);
  if (!tagRaw) {
    return JS_ThrowTypeError(ctx, "ctx.emit tag must be a string");
  }
  if (tagRaw[0] == '\0') {
    JS_FreeCString(ctx, tagRaw);
    return JS_ThrowTypeError(ctx, "ctx.emit tag must be a non-empty string");
  }
  if (state->callMaxEmitsPerCallback > 0 &&
      static_cast<int>(state->callEmits.size()) >= state->callMaxEmitsPerCallback) {
    JS_FreeCString(ctx, tagRaw);
    state->callDroppedEmits += 1;
    return JS_UNDEFINED;
  }
  HookEmitRecord emit;
  emit.hook = state->activeHookName;
  emit.tag = tagRaw;
  emit.eventId = state->activeHookContext.eventId;
  emit.stepIndex = state->activeHookContext.stepIndex;
  JS_FreeCString(ctx, tagRaw);
  if (argc > 1) {
    emit.payloadJson = jsonStringifyValue(ctx, argv[1]);
    if (emit.payloadJson.empty()) {
      state->callDroppedEmits += 1;
      return JS_UNDEFINED;
    }
  } else {
    emit.payloadJson = "null";
  }
  if (state->callMaxEmitPayloadBytes > 0 &&
      static_cast<int>(emit.payloadJson.size()) > state->callMaxEmitPayloadBytes) {
    state->callDroppedEmits += 1;
    return JS_UNDEFINED;
  }
  state->emittedRecords.push_back(emit);
  state->callEmits.push_back(emit);
  return JS_UNDEFINED;
}

static void setOutputUncertaintyProperties(
    JSContext* ctx, JSValueConst entry, const trech::ml::NamedOutputAccuracy& record) {
  if (record.hasRootMeanSquaredError) {
    JS_SetPropertyStr(ctx, entry, "rmse", JS_NewFloat64(ctx, record.rootMeanSquaredError));
  }
  if (record.hasIntervalHalfWidth) {
    JS_SetPropertyStr(ctx, entry, "interval_half_width", JS_NewFloat64(ctx, record.intervalHalfWidth));
  }
  if (record.hasIntervalHalfWidth || record.hasNormalizedInterval) {
    JS_SetPropertyStr(ctx, entry, "interval_coverage", JS_NewFloat64(ctx, record.intervalCoverage));
  }
  if (record.hasNormalizedInterval) {
    JSValue norm = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, norm, "scale", JS_NewString(ctx, "offset_plus_abs_prediction"));
    JS_SetPropertyStr(ctx, norm, "offset", JS_NewFloat64(ctx, record.intervalScaleOffset));
    JS_SetPropertyStr(ctx, norm, "quantile", JS_NewFloat64(ctx, record.intervalScaleQuantile));
    JS_SetPropertyStr(ctx, entry, "interval_normalized", norm);
  }
  if (record.hasPredictionHalfWidth) {
    JS_SetPropertyStr(ctx, entry, "interval_half_width_at_prediction",
                      JS_NewFloat64(ctx, record.predictionHalfWidth));
  }
}

// Build the `{ <output>: {r2?, mae?, rmse?, ...} }` object every stage
// path reports its MEASURED held-out accuracy through. An output whose model
// carries no metric is simply absent (an illustrative hand-authored map yields
// an empty object) -- absent means "not measured", never "zero error".
static JSValue newOutputAccuracyObject(
    JSContext* ctx, const std::vector<trech::ml::NamedOutputAccuracy>& records) {
  JSValue accuracy = JS_NewObject(ctx);
  for (const auto& record : records) {
    JSValue entry = JS_NewObject(ctx);
    if (record.hasR2) {
      JS_SetPropertyStr(ctx, entry, "r2", JS_NewFloat64(ctx, record.r2));
    }
    if (record.hasMeanAbsoluteError) {
      JS_SetPropertyStr(ctx, entry, "mae",
                        JS_NewFloat64(ctx, record.meanAbsoluteError));
    }
    setOutputUncertaintyProperties(ctx, entry, record);
    JS_SetPropertyStr(ctx, accuracy, record.name.c_str(), entry);
  }
  return accuracy;
}

static void setCascadeOutputUncertainty(JSContext* ctx, JSValueConst meta,
                                        const trech::ml::CascadeResult& run) {
  // Match the last successful producer of each final prediction. An
  // unmeasured overwrite must replace the earlier measurement with null.
  std::map<std::string, const trech::ml::NamedOutputAccuracy*> estimates;
  for (const auto& stage : run.stages) {
    if (!stage.ran) continue;
    for (const auto& name : stage.outputs) {
      const auto accuracy = std::lower_bound(
          stage.outputAccuracy.begin(), stage.outputAccuracy.end(), name,
          [](const auto& entry, const auto& output) { return entry.name < output; });
      estimates[name] = accuracy != stage.outputAccuracy.end() && accuracy->name == name &&
          (accuracy->hasRootMeanSquaredError || accuracy->hasIntervalHalfWidth ||
           accuracy->hasNormalizedInterval) ? &*accuracy : nullptr;
    }
  }
  JSValue uncertainty = JS_NewObjectProto(ctx, JS_NULL);
  std::size_t measured = 0;
  for (const auto& [name, accuracy] : estimates) {
    JSValue entry = JS_NULL;
    if (accuracy) {
      ++measured;
      entry = JS_NewObject(ctx);
      setOutputUncertaintyProperties(ctx, entry, *accuracy);
    }
    JS_SetPropertyStr(ctx, uncertainty, name.c_str(), entry);
  }
  JS_SetPropertyStr(ctx, meta, "outputUncertainty", uncertainty);
  JS_SetPropertyStr(ctx, meta, "measuredUncertaintyFraction",
                    estimates.empty() ? JS_NULL : JS_NewFloat64(
                        ctx, static_cast<double>(measured) / static_cast<double>(estimates.size())));
}

static JSValue newStringArray(JSContext* ctx,
                              const std::vector<std::string>& items) {
  JSValue arr = JS_NewArray(ctx);
  for (std::size_t i = 0; i < items.size(); ++i) {
    JS_SetPropertyUint32(ctx, arr, static_cast<uint32_t>(i),
                         JS_NewString(ctx, items[i].c_str()));
  }
  return arr;
}

// One snapshot serializer for both the operator catalog and run provenance.
// This describes loaded artifacts, not selection or physical validation.
static nlohmann::json modelArtifactEntries(const JsRuntimeState& state,
                                          bool operatorsOnly) {
  nlohmann::json entries = nlohmann::json::array();
  for (const auto& [name, model] : state.models) {
    const auto meta = state.modelOperatorMetadata.find(name);
    if (meta == state.modelOperatorMetadata.end() ||
        (operatorsOnly && meta->second.role.empty())) continue;
    const auto& metadata = meta->second;
    const auto scale = state.modelScales.find(name);
    const bool loaded = model && model->loaded();
    nlohmann::json entry = {
        {"name", name}, {"path", metadata.declaredPath}, {"loaded", loaded},
        {"operator_role", metadata.role}, {"element_kind", metadata.elementKind},
        {"required_context_keys", metadata.requiredContextKeys},
        {"scale", scale == state.modelScales.end() ? "" : scale->second},
        {"model_id", loaded ? model->modelId() : ""},
        {"content_id", loaded ? nlohmann::json(model->contentId()) : nlohmann::json(nullptr)},
        {"sha256", loaded ? nlohmann::json(model->contentSha256()) : nlohmann::json(nullptr)},
        {"size_bytes", loaded ? nlohmann::json(model->contentSizeBytes()) : nlohmann::json(nullptr)},
        {"load_note", model ? model->note() : "model unavailable"},
        {"inputs", loaded ? model->inputNames() : std::vector<std::string>{}},
        {"outputs", loaded ? model->outputNames() : std::vector<std::string>{}},
        {"feature_units", nullptr},
        {"domain_measured", loaded && model->domainMeasured()},
        {"trained_scale_bands", loaded ? model->trainedScaleBands() : std::vector<std::string>{}},
        {"holdout", nullptr}, {"output_accuracy", nlohmann::json::object()}};
    if (loaded && !model->ioSidecarSha256().empty()) {
      // A TorchScript module named by its `.io.json` sidecar: record which one.
      entry["io_sidecar_sha256"] = model->ioSidecarSha256();
    }
    if (loaded && model->hasHoldout()) {
      entry["holdout"] = {{"r2_min", model->holdoutR2Min()},
                           {"samples", model->holdoutSamples()}};
    }
    if (loaded) {
      if (!model->inputUnits().empty() && !model->outputUnits().empty()) {
        entry["feature_units"] = {{"inputs", model->inputUnits()},
                                    {"outputs", model->outputUnits()}};
      }
      for (std::size_t i = 0; i < model->outputNames().size(); ++i) {
        const auto accuracy = model->outputAccuracy(i);
        if (!accuracy.measured()) continue;
        auto& output = entry["output_accuracy"][model->outputNames()[i]];
        output = nlohmann::json::object();
        if (accuracy.hasR2) output["r2"] = accuracy.r2;
        if (accuracy.hasMeanAbsoluteError) output["mae"] = accuracy.meanAbsoluteError;
        if (accuracy.hasRootMeanSquaredError) output["rmse"] = accuracy.rootMeanSquaredError;
        if (accuracy.hasIntervalHalfWidth) {
          output["interval_half_width"] = accuracy.intervalHalfWidth;
          output["interval_coverage"] = accuracy.intervalCoverage;
        }
        if (accuracy.hasNormalizedInterval) {
          output["interval_coverage"] = accuracy.intervalCoverage;
          output["interval_normalized"] = {{"scale", "offset_plus_abs_prediction"},
                                           {"offset", accuracy.intervalScaleOffset},
                                           {"quantile", accuracy.intervalScaleQuantile}};
        }
      }
    }
    entries.push_back(std::move(entry));
  }
  return entries;
}

// Read-only registry metadata, available even in strict mode.
static JSValue jsHookOperatorCatalog(JSContext* ctx, JSValueConst, int,
                                      JSValueConst*) {
  const auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) return JS_EXCEPTION;
  const std::string json = nlohmann::json({{"schema", "trech_operator_catalog_v1"},
      {"operators", modelArtifactEntries(*state, true)}}).dump();
  return JS_ParseJSON(ctx, json.data(), json.size(), "<operator-catalog>");
}

// All stage traces carry the same training provenance. Keep missing metrics
// null (and missing per-output metrics absent) across every inference path.
template <typename StageTrace>
static void setStageTrainingProperties(JSContext* ctx, JSValueConst object,
                                       const StageTrace& stage) {
  JS_SetPropertyStr(ctx, object, "scaleMismatch",
                    JS_NewBool(ctx, stage.scaleMismatch));
  JS_SetPropertyStr(ctx, object, "trainedScale",
                    JS_NewString(ctx, stage.trainedScale.c_str()));
  JS_SetPropertyStr(ctx, object, "holdoutR2",
                    stage.hasHoldout ? JS_NewFloat64(ctx, stage.holdoutR2)
                                     : JS_NULL);
  JS_SetPropertyStr(ctx, object, "holdoutSamples",
                    stage.hasHoldout ? JS_NewInt32(ctx, stage.holdoutSamples)
                                     : JS_NULL);
  JS_SetPropertyStr(ctx, object, "outputAccuracy",
                    newOutputAccuracyObject(ctx, stage.outputAccuracy));
}

static const std::unordered_map<std::string, double>& buildAmbientGeant4Seed(
    JsRuntimeState* state);

// ctx.predict(modelName, featuresObject) -> { outputName: value, ... } | null
//
// The general Torch-inference entry point for any scenario: look up a declared
// GenericSurrogate model by name, feed it the named numeric fields of the
// features object over the ambient Geant4 facts (extras ignored), and return
// the named outputs. Missing required inputs yield null instead of invented
// zeros. Returns null (never throws for control flow) when learned inference
// is unavailable, so scenarios degrade gracefully:
//   * strict determinism mode disables model inference paths (invariant);
//   * an undeclared name or a model that failed to load (e.g. a `.pt` without
//     LibTorch) yields null.
// Deterministic: a pure function of the loaded weights and numeric inputs.
static JSValue jsHookPredict(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                             JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) {
    return JS_EXCEPTION;
  }
  if (argc < 1) {
    return JS_ThrowTypeError(ctx, "ctx.predict(model, features) requires a model name");
  }
  // Strict mode disables learned inference (determinism invariant).
  if (normalizeDeterminismMode(state->activeHookContext.determinismMode) !=
      "predictive") {
    return JS_NULL;
  }
  const char* nameRaw = JS_ToCString(ctx, argv[0]);
  if (!nameRaw) {
    return JS_ThrowTypeError(ctx, "ctx.predict model name must be a string");
  }
  const std::string modelName = nameRaw;
  JS_FreeCString(ctx, nameRaw);

  const auto it = state->models.find(modelName);
  if (it == state->models.end() || !it->second || !it->second->loaded()) {
    return JS_NULL;  // undeclared or unloaded model: degrade gracefully
  }

  std::unordered_map<std::string, double> inputs =
      buildAmbientGeant4Seed(state);
  if (argc > 1 && JS_IsObject(argv[1])) {
    JSPropertyEnum* props = nullptr;
    uint32_t propCount = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &propCount, argv[1],
                               JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
      for (uint32_t i = 0; i < propCount; ++i) {
        JSValue key = JS_AtomToString(ctx, props[i].atom);
        const char* keyRaw = JS_ToCString(ctx, key);
        JSValue val = JS_GetProperty(ctx, argv[1], props[i].atom);
        double num = 0.0;
        if (keyRaw && JS_IsNumber(val) && JS_ToFloat64(ctx, &num, val) == 0) {
          inputs[keyRaw] = num;
        }
        if (keyRaw) {
          JS_FreeCString(ctx, keyRaw);
        }
        JS_FreeValue(ctx, val);
        JS_FreeValue(ctx, key);
        JS_FreeAtom(ctx, props[i].atom);
      }
      js_free(ctx, props);
    }
  }

  std::unordered_map<std::string, double> outputs;
  if (!it->second->predict(inputs, &outputs)) {
    return JS_NULL;
  }
  state->callPredictCount += 1;
  state->totalPredictCount += 1;

  JSValue result = JS_NewObject(ctx);
  for (const auto& [key, value] : outputs) {
    JS_SetPropertyStr(ctx, result, key.c_str(), JS_NewFloat64(ctx, value));
  }
  // Reserved `__coverage`: the honest "am I extrapolating?" signal for this
  // single-model prediction (the same domain check the cascade surfaces per
  // stage). inDomain=false means the model predicted on inputs outside the
  // region it was trained on -- the caller should treat the output as
  // low-confidence, not a silent guess.
  const trech::ml::GenericSurrogate::Coverage cov =
      it->second->coverage(inputs);
  if (!cov.inDomain) {
    state->callOutOfDomainCount += 1;
    state->totalOutOfDomainCount += 1;
  }
  if (!cov.starvedInputs.empty() || cov.jointStarved) {
    state->callStarvedCount += 1;
  }
  const auto declaredScale = trech::ml::parseDimensionScale(state->modelScales.at(modelName));
  const auto& trainedBands = it->second->trainedScaleBands();
  const bool scaleMeasured = !trainedBands.empty() &&
      declaredScale != trech::ml::DimensionScale::kUnscaled;
  const bool scaleMismatch = scaleMeasured &&
      std::find(trainedBands.begin(), trainedBands.end(),
                trech::ml::dimensionScaleName(declaredScale)) == trainedBands.end();
  if (scaleMismatch) state->callScaleMismatchCount += 1;
  JSValue covObj = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, covObj, "inDomain", JS_NewBool(ctx, cov.inDomain));
  JS_SetPropertyStr(ctx, covObj, "domainMeasured",
                    JS_NewBool(ctx, cov.domainMeasured));
  JS_SetPropertyStr(ctx, covObj, "extrapolation",
                    JS_NewFloat64(ctx, cov.extrapolation));
  JS_SetPropertyStr(ctx, covObj, "maxStandardizedDeviation",
                    JS_NewFloat64(ctx, cov.maxStandardizedDeviation));
  JS_SetPropertyStr(ctx, covObj, "outOfDomainInputs",
                    newStringArray(ctx, cov.outOfDomainInputs));
  JS_SetPropertyStr(ctx, covObj, "starvedInputs",
                    newStringArray(ctx, cov.starvedInputs));
  // Joint (multivariate) starvation: in range on every axis yet far from any
  // training point. `jointMeasured:false` means the model carries no joint
  // reference and the check was NOT performed -- unknown, not a pass.
  JS_SetPropertyStr(ctx, covObj, "jointMeasured",
                    JS_NewBool(ctx, cov.jointMeasured));
  JS_SetPropertyStr(ctx, covObj, "jointStarved",
                    cov.jointMeasured ? JS_NewBool(ctx, cov.jointStarved)
                                      : JS_NULL);
  JS_SetPropertyStr(ctx, covObj, "jointDistance",
                    cov.jointMeasured ? JS_NewFloat64(ctx, cov.jointDistance)
                                      : JS_NULL);
  JS_SetPropertyStr(ctx, covObj, "jointRadius",
                    cov.jointMeasured ? JS_NewFloat64(ctx, cov.jointRadius)
                                      : JS_NULL);
  JS_SetPropertyStr(ctx, result, "__coverage", covObj);

  // Reserved `__accuracy`: the model's MEASURED held-out error for each output
  // it just produced, keyed by output name. `rmse` is a measured 1-sigma
  // residual in that output's own units, so a scenario can emit the engine's
  // uncertainty instead of typing a sigma of its own. The key is absent
  // entirely for a model that carries no held-out metrics (an illustrative
  // hand-authored map) -- absent means unknown, never "zero error".
  if (it->second->hasOutputAccuracy()) {
    JS_SetPropertyStr(
        ctx, result, "__accuracy",
        newOutputAccuracyObject(ctx,
                                trech::ml::collectOutputAccuracy(*it->second)));
  }
  return result;
}

// Build the ambient Geant4 seed for ctx.cascade: the real particle/nano-scale
// facts already carried on the active hook context -- per-event Geant4 tallies
// (edep, track length, step/track counts, optical-photon transport) plus the
// material-composition probes (density, electron density, mean excitation
// energy I, radiation length, per-element number densities). Keyed by stable,
// physics-agnostic names so a stage model can declare them as inputs.
//
// This is workstream 1 of the multi-scale doctrine ("the bottom of the ladder
// is ALWAYS the real Geant4 base", see the ROADMAP "Multi-scale statistical
// inference" standing objective): the scenario no longer has to copy
// ctx.event/ctx.materials into a features object by hand -- ctx.cascade() with
// no argument auto-seeds from these. Deterministic: a pure function of the
// numeric Geant4 facts.
static const std::unordered_map<std::string, double>& buildAmbientGeant4Seed(
    JsRuntimeState* state) {
  if (state->ambientGeant4Seed) return *state->ambientGeant4Seed;
  const HookRuntimeContext& context = state->activeHookContext;
  std::unordered_map<std::string, double> seed;

  // Per-event Geant4 tallies (only meaningful inside an event: eventId >= 0).
  if (context.eventId >= 0) {
    seed["edep_mev"] = context.eventEdepMeV;
    seed["track_length_mm"] = context.eventTotalTrackLengthMm;
    seed["step_count"] = static_cast<double>(context.eventTotalStepCount);
    seed["track_count"] = static_cast<double>(context.eventTotalTrackCount);
    seed["optical_photon_steps"] =
        static_cast<double>(context.eventOpticalPhotonSteps);
    seed["optical_photon_tracks"] =
        static_cast<double>(context.eventOpticalPhotonTracks);
    seed["optical_photon_track_length_mm"] =
        context.eventOpticalPhotonTrackLengthMm;
  }

  // Geant4 material-composition probes (run-constant): namespaced by material
  // name so multiple materials never collide (material.<name>.<fact>).
  if (!context.materialsJson.empty()) {
    nlohmann::json parsed =
        nlohmann::json::parse(context.materialsJson, nullptr, /*allow_exceptions=*/false);
    if (parsed.is_array()) {
      for (const auto& mat : parsed) {
        if (!mat.is_object()) continue;
        const std::string name = mat.value("name", std::string());
        if (name.empty()) continue;
        const std::string prefix = "material." + name + ".";
        auto setNum = [&](const char* jsonKey, const char* seedKey) {
          const auto it = mat.find(jsonKey);
          if (it != mat.end() && it->is_number()) {
            seed[prefix + seedKey] = it->get<double>();
          }
        };
        setNum("density_g_per_cm3", "density_g_per_cm3");
        setNum("electron_density_per_cm3", "electron_density_per_cm3");
        setNum("mean_excitation_energy_ev", "mean_excitation_energy_ev");
        setNum("radiation_length_mm", "radiation_length_mm");
        const auto nd = mat.find("numberDensityPerCm3");
        if (nd != mat.end() && nd->is_object()) {
          for (const auto& [sym, val] : nd->items()) {
            if (val.is_number()) {
              seed[prefix + "number_density." + sym] = val.get<double>();
            }
          }
        }
        // Only recorded isotope facts are seeded. An absent isotope is unknown,
        // never zero. Aggregate split components (e.g. H-1 plus H-2) by nuclide.
        const auto elements = mat.find("elements");
        if (elements != mat.end() && elements->is_array()) {
          for (const auto& element : *elements) {
            const auto isotopes = element.find("isotopes");
            if (isotopes == element.end() || !isotopes->is_array()) continue;
            for (const auto& isotope : *isotopes) {
              if (!isotope.contains("z") || !isotope.contains("a")) continue;
              const auto key = prefix + "isotope.Z" + std::to_string(isotope.at("z").get<int>()) +
                  ".A" + std::to_string(isotope.at("a").get<int>()) + ".";
              for (const auto* field : {"atomic_mass_amu", "neutrons"}) {
                if (isotope.contains(field) && isotope.at(field).is_number())
                  seed[key + field] = isotope.at(field).get<double>();
              }
              if (isotope.contains("atoms_per_cm3") && isotope.at("atoms_per_cm3").is_number())
                seed[key + "number_density_per_cm3"] += isotope.at("atoms_per_cm3").get<double>();
            }
          }
        }
      }
    }
  }

  // Geant4-derived optical facts, namespaced like materials. These are the
  // exact spectra attached to transport and emitted to the viz scene.
  if (!context.opticsJson.empty()) {
    nlohmann::json parsed =
        nlohmann::json::parse(context.opticsJson, nullptr, /*allow_exceptions=*/false);
    if (parsed.is_array()) {
      for (const auto& opt : parsed) {
        if (!opt.is_object()) continue;
        std::string name = opt.value("config_material_key", std::string());
        if (name.empty()) name = opt.value("material_name", std::string());
        if (name.empty()) continue;
        const std::string prefix = "optics." + name + ".";
        auto setNum = [&](const char* jsonKey, const char* seedKey) {
          const auto it = opt.find(jsonKey);
          if (it != opt.end() && it->is_number()) {
            seed[prefix + seedKey] = it->get<double>();
          }
        };
        setNum("mean_refractive_index", "mean_refractive_index");
        setNum("mean_absorption_length_mm", "mean_absorption_length_mm");
        setNum("mean_scatter_length_mm", "mean_scatter_length_mm");
        const auto rgb = opt.find("display_rgb");
        if (rgb != opt.end() && rgb->is_array() && rgb->size() >= 3) {
          for (std::size_t i = 0; i < 3; ++i) {
            if ((*rgb)[i].is_number()) {
              static const char* keys[] = {"display_r", "display_g", "display_b"};
              seed[prefix + keys[i]] = (*rgb)[i].get<double>();
            }
          }
        }
      }
    }
  }

  state->ambientGeant4Seed = std::move(seed);
  return *state->ambientGeant4Seed;
}

// ctx.cascade(seedFeatures?, modelNames?) ->
//   { ...context, __cascade: {stagesRun, trace} } | null
//
// The multi-scale entry point: chain every declared model by its `scale` band
// (atomic->nano->micro->meso->macro, unscaled last) into ONE deterministic
// pass. The seed object (Geant4-derived facts + whatever the hook supplies)
// becomes the initial context; each stage reads the named inputs it needs from
// the current context (seed + lower-scale outputs) and merges its named outputs
// back, so a higher-scale model automatically consumes lower-scale predictions
// without the scenario hand-wiring the chain. Returns the flat, augmented
// context (every fact + prediction as { name: value }) plus a reserved
// `__cascade` metadata object (stagesRun + per-stage trace + seedKeys). Like
// ctx.predict: deterministic, disabled in strict mode (returns null), degrades
// to just the seed when no models load, and each stage that runs counts as one
// inference (hook_predict_count).
//
// The cascade ALWAYS starts from the ambient Geant4 base (buildAmbientGeant4Seed
// above), so ctx.cascade() with no argument auto-populates from the real
// per-event tallies + material probes; an explicit seed object overrides or
// augments those (override-on-demand). The optional second argument narrows the
// pass to named stages. This matters when one scenario declares independent
// model families (for example a property cascade plus a per-element operator):
// a missing-input model must not be evaluated on implicit zeros merely because
// it shares the config's `models` registry.
static JSValue jsHookCascade(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                             JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) {
    return JS_EXCEPTION;
  }
  // Strict mode disables learned inference (determinism invariant).
  if (normalizeDeterminismMode(state->activeHookContext.determinismMode) !=
      "predictive") {
    return JS_NULL;
  }

  // Seed the bottom of the ladder with the real Geant4 base by default; the
  // explicit argument (if any) overrides/augments per key below.
  std::unordered_map<std::string, double> seed =
      buildAmbientGeant4Seed(state);
  if (argc > 0 && JS_IsObject(argv[0])) {
    JSPropertyEnum* props = nullptr;
    uint32_t propCount = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &propCount, argv[0],
                               JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
      for (uint32_t i = 0; i < propCount; ++i) {
        JSValue key = JS_AtomToString(ctx, props[i].atom);
        const char* keyRaw = JS_ToCString(ctx, key);
        JSValue val = JS_GetProperty(ctx, argv[0], props[i].atom);
        double num = 0.0;
        if (keyRaw && JS_ToFloat64(ctx, &num, val) == 0) {
          seed[keyRaw] = num;
        }
        if (keyRaw) {
          JS_FreeCString(ctx, keyRaw);
        }
        JS_FreeValue(ctx, val);
        JS_FreeValue(ctx, key);
        JS_FreeAtom(ctx, props[i].atom);
      }
      js_free(ctx, props);
    }
  }

  std::set<std::string> selectedModels;
  bool modelsFiltered = false;
  if (argc > 1 && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1])) {
    if (JS_IsArray(ctx, argv[1]) != 1) {
      return JS_ThrowTypeError(
          ctx, "ctx.cascade modelNames must be an array of model names");
    }
    JSValue lengthVal = JS_GetPropertyStr(ctx, argv[1], "length");
    std::uint32_t modelCount = 0;
    const bool lengthOk = JS_ToUint32(ctx, &modelCount, lengthVal) == 0;
    JS_FreeValue(ctx, lengthVal);
    if (!lengthOk) {
      return JS_ThrowTypeError(
          ctx, "ctx.cascade modelNames must be an array of model names");
    }
    modelsFiltered = true;
    for (std::uint32_t i = 0; i < modelCount; ++i) {
      JSValue entry = JS_GetPropertyUint32(ctx, argv[1], i);
      if (!JS_IsString(entry)) {
        JS_FreeValue(ctx, entry);
        return JS_ThrowTypeError(
            ctx, "ctx.cascade modelNames entries must be strings");
      }
      const char* raw = JS_ToCString(ctx, entry);
      if (!raw) {
        JS_FreeValue(ctx, entry);
        return JS_ThrowTypeError(
            ctx, "ctx.cascade modelNames entries must be strings");
      }
      selectedModels.insert(raw);
      JS_FreeCString(ctx, raw);
      JS_FreeValue(ctx, entry);
    }
  }

  trech::ml::ScaleCascade cascade;
  for (const auto& [name, model] : state->models) {
    if (modelsFiltered && selectedModels.find(name) == selectedModels.end()) {
      continue;
    }
    const auto scaleIt = state->modelScales.find(name);
    const std::string scaleName = scaleIt != state->modelScales.end()
                                      ? scaleIt->second
                                      : std::string("");
    cascade.addStage(name, trech::ml::parseDimensionScale(scaleName),
                     model.get());
  }

  trech::ml::CascadeOptions limits;
  if (argc > 2 && !JS_IsUndefined(argv[2]) && !JS_IsNull(argv[2])) {
    if (!JS_IsObject(argv[2]) || JS_IsArray(ctx, argv[2])) {
      return JS_ThrowTypeError(ctx, "ctx.cascade options must be an object");
    }
    JSValue maxStages = JS_GetPropertyStr(ctx, argv[2], "maxStages");
    double count = 0.0;
    const bool valid = JS_IsUndefined(maxStages) ||
        (JS_IsNumber(maxStages) && JS_ToFloat64(ctx, &count, maxStages) == 0 &&
         std::isfinite(count) && count >= 0 && count <= 2147483647 && std::floor(count) == count);
    JS_FreeValue(ctx, maxStages);
    if (!valid) return JS_ThrowTypeError(ctx, "maxStages must be a non-negative integer");
    limits.maxStages = static_cast<std::size_t>(count);
    JSValue targets = JS_GetPropertyStr(ctx, argv[2], "targetOutputs");
    if (!JS_IsUndefined(targets)) {
      if (JS_IsArray(ctx, targets) != 1) {
        JS_FreeValue(ctx, targets);
        return JS_ThrowTypeError(ctx, "targetOutputs must be an array of names");
      }
      JSValue length = JS_GetPropertyStr(ctx, targets, "length");
      std::uint32_t n = 0;
      JS_ToUint32(ctx, &n, length);
      JS_FreeValue(ctx, length);
      for (std::uint32_t i = 0; i < n; ++i) {
        JSValue entry = JS_GetPropertyUint32(ctx, targets, i);
        if (!JS_IsString(entry)) {
          JS_FreeValue(ctx, entry);
          JS_FreeValue(ctx, targets);
          return JS_ThrowTypeError(ctx, "targetOutputs entries must be strings");
        }
        const char* raw = JS_ToCString(ctx, entry);
        limits.targetOutputs.emplace_back(raw ? raw : "");
        if (raw) JS_FreeCString(ctx, raw);
        JS_FreeValue(ctx, entry);
      }
    }
    JS_FreeValue(ctx, targets);
  }
  // Rival arbitration: options.reference {output: value} is evidence for the
  // outputs that same-band rival stages share (RivalArbitration.hpp).
  trech::ml::RivalArbitration::Call rivalCall;
  nlohmann::json rivalReports = nlohmann::json::array();
  bool reportArbitration = false;
  const std::vector<std::string> rivalNames = cascade.rivalOutputs();
  if (argc > 2 && JS_IsObject(argv[2])) {
    JSValue ref = JS_GetPropertyStr(ctx, argv[2], "reference");
    if (!JS_IsUndefined(ref) && !JS_IsNull(ref)) {
      nlohmann::json j;
      try { j = nlohmann::json::parse(jsonStringifyValue(ctx, ref)); } catch (const std::exception&) { j = nullptr; }
      JS_FreeValue(ctx, ref);
      if (!j.is_object()) return JS_ThrowTypeError(ctx, "ctx.cascade reference must be {output: value}");
      rivalCall.reference.assign(rivalNames.size(), std::numeric_limits<double>::quiet_NaN());
      for (auto& [name, value] : j.items()) {
        const auto it = std::lower_bound(rivalNames.begin(), rivalNames.end(), name);
        if (!value.is_number() && !value.is_null()) {
          return JS_ThrowTypeError(ctx, "ctx.cascade reference.%s must be a number or null", name.c_str());
        }
        // Evidence for an output no rival set shares grades nothing; it is ignored.
        if (it != rivalNames.end() && *it == name && value.is_number())
          rivalCall.reference[static_cast<std::size_t>(it - rivalNames.begin())] = value.get<double>();
      }
    } else {
      JS_FreeValue(ctx, ref);
    }
    JSValue rep = JS_GetPropertyStr(ctx, argv[2], "report_arbitration");
    reportArbitration = JS_ToBool(ctx, rep) > 0;
    JS_FreeValue(ctx, rep);
    // `record_arbitration`: each set's report carries the batch its arbiter saw and its choice.
    JSValue rec = JS_GetPropertyStr(ctx, argv[2], "record_arbitration");
    rivalCall.record = JS_ToBool(ctx, rec) > 0;
    JS_FreeValue(ctx, rec);
  }
  if (!rivalNames.empty() && (!rivalCall.reference.empty() || !state->cascadeRivalArbitration.empty())) {
    rivalCall.fieldNames = rivalNames;
    rivalCall.combination = trech::ml::RivalArbitration::kMean;
    rivalCall.minElements = 4;  // one context per call: rows accumulate across calls
    rivalCall.seed = state->activeHookContext.seed;
    limits.arbitrateRivals = [&](std::vector<trech::ml::RivalCandidates>& sets) {
      for (auto& report : state->cascadeRivalArbitration.arbitrate(sets, rivalCall)) rivalReports.push_back(report);
    };
  }
  const trech::ml::CascadeResult run = cascade.run(seed, limits);
  state->callPredictCount += static_cast<std::size_t>(run.stagesRun);
  state->totalPredictCount += static_cast<std::size_t>(run.stagesRun);
  state->callOutOfDomainCount +=
      static_cast<std::size_t>(run.stagesExtrapolating);
  state->totalOutOfDomainCount +=
      static_cast<std::size_t>(run.stagesExtrapolating);
  state->callStarvedCount += static_cast<std::size_t>(run.stagesStarved);
  state->callScaleMismatchCount += static_cast<std::size_t>(run.stagesScaleMismatched);

  // Flat, ergonomic result: every fact + prediction as { name: value }.
  JSValue result = JS_NewObject(ctx);
  for (const auto& [key, value] : run.context) {
    JS_SetPropertyStr(ctx, result, key.c_str(), JS_NewFloat64(ctx, value));
  }

  // Reserved metadata: stage count + deterministic per-stage trace + the
  // (sorted) seed keys the cascade started from. seedKeys surfaces the ambient
  // Geant4 base a scenario can confirm was auto-populated (workstream 1).
  JSValue meta = JS_NewObject(ctx);
  if (argc > 2) {
    JS_SetPropertyStr(ctx, meta, "stagesLimited", JS_NewInt32(ctx, run.stagesLimited));
    JS_SetPropertyStr(ctx, meta, "targetsReached", JS_NewBool(ctx, run.targetsReached));
    JS_SetPropertyStr(ctx, meta, "stopReason", JS_NewString(ctx, run.stopReason.c_str()));
  }
  JS_SetPropertyStr(ctx, meta, "stagesRun", JS_NewInt32(ctx, run.stagesRun));
  // Count local and inherited out-of-domain predictions. A bounded output
  // cannot erase an upstream model's out-of-domain evidence.
  JS_SetPropertyStr(ctx, meta, "stagesExtrapolating",
                    JS_NewInt32(ctx, run.stagesExtrapolating));
  // Count of ran stages applied OFF the dimension-scale band their model was
  // trained on (workstream 3b) -- 0 when every stage runs at a scale it learned.
  JS_SetPropertyStr(ctx, meta, "stagesScaleMismatched",
                    JS_NewInt32(ctx, run.stagesScaleMismatched));
  // Count of ran stages with an input in an unpopulated training bin (in-hull
  // hole / starved region, workstream-3 follow-up) -- 0 when every stage's
  // inputs sat in a region the training set actually sampled.
  JS_SetPropertyStr(ctx, meta, "stagesStarved",
                    JS_NewInt32(ctx, run.stagesStarved));
  std::vector<std::string> seedKeys;
  seedKeys.reserve(seed.size());
  for (const auto& [key, value] : seed) {
    (void)value;
    seedKeys.push_back(key);
  }
  std::sort(seedKeys.begin(), seedKeys.end());
  JS_SetPropertyStr(ctx, meta, "seedKeys",
                    newStringArray(ctx, seedKeys));
  JSValue trace = JS_NewArray(ctx);
  uint32_t ti = 0;
  for (const auto& stage : run.stages) {
    JSValue s = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, s, "model", JS_NewString(ctx, stage.model.c_str()));
    JS_SetPropertyStr(ctx, s, "scale",
                      JS_NewString(ctx, trech::ml::dimensionScaleName(stage.scale)));
    JS_SetPropertyStr(ctx, s, "ran", JS_NewBool(ctx, stage.ran));
    if (!stage.skipReason.empty()) {
      JS_SetPropertyStr(ctx, s, "skipReason", JS_NewString(ctx, stage.skipReason.c_str()));
    }
    JS_SetPropertyStr(ctx, s, "missingInputs",
                      newStringArray(ctx, stage.missingInputs));
    JS_SetPropertyStr(ctx, s, "outputs",
                      newStringArray(ctx, stage.outputs));
    // Training-domain coverage for this stage (workstream 3): whether it
    // predicted in-distribution, how far it extrapolated (training-sigma units),
    // and which inputs sat outside the trained hull -- surfaced so a scenario /
    // Studio can flag a low-confidence stage instead of trusting a silent guess.
    JS_SetPropertyStr(ctx, s, "inDomain", JS_NewBool(ctx, stage.inDomain));
    JS_SetPropertyStr(ctx, s, "localInDomain", JS_NewBool(ctx, stage.localInDomain));
    JS_SetPropertyStr(ctx, s, "upstreamOutOfDomainInputs",
                      newStringArray(ctx, stage.upstreamOutOfDomainInputs));
    JS_SetPropertyStr(ctx, s, "starved", JS_NewBool(ctx, stage.starved));
    JS_SetPropertyStr(ctx, s, "localStarved", JS_NewBool(ctx, stage.localStarved));
    JS_SetPropertyStr(ctx, s, "upstreamStarvedInputs",
                      newStringArray(ctx, stage.upstreamStarvedInputs));
    JS_SetPropertyStr(ctx, s, "localScaleMismatch", JS_NewBool(ctx, stage.localScaleMismatch));
    JS_SetPropertyStr(ctx, s, "upstreamScaleMismatchedInputs",
                      newStringArray(ctx, stage.upstreamScaleMismatchedInputs));
    JS_SetPropertyStr(ctx, s, "domainMeasured",
                      JS_NewBool(ctx, stage.domainMeasured));
    JS_SetPropertyStr(ctx, s, "extrapolation",
                      JS_NewFloat64(ctx, stage.extrapolation));
    JS_SetPropertyStr(ctx, s, "maxStandardizedDeviation",
                      JS_NewFloat64(ctx, stage.maxStandardizedDeviation));
    JS_SetPropertyStr(ctx, s, "outOfDomainInputs",
                      newStringArray(ctx, stage.outOfDomainInputs));
    JS_SetPropertyStr(ctx, s, "starvedInputs",
                      newStringArray(ctx, stage.starvedInputs));
    JS_SetPropertyStr(ctx, s, "jointMeasured",
                      JS_NewBool(ctx, stage.jointMeasured));
    JS_SetPropertyStr(ctx, s, "jointStarved",
                      stage.jointMeasured ? JS_NewBool(ctx, stage.jointStarved)
                                          : JS_NULL);
    JS_SetPropertyStr(ctx, s, "jointDistance",
                      stage.jointMeasured
                          ? JS_NewFloat64(ctx, stage.jointDistance)
                          : JS_NULL);
    JS_SetPropertyStr(ctx, s, "jointRadius",
                      stage.jointMeasured
                          ? JS_NewFloat64(ctx, stage.jointRadius)
                          : JS_NULL);
    // Training provenance / quality carried with the stage's model (workstream 3
    // b + c): applied off its trained band? which band(s)? and its held-out
    // accuracy (null, never 0, when the model carries no metrics).
    setStageTrainingProperties(ctx, s, stage);
    JS_SetPropertyUint32(ctx, trace, ti++, s);
  }
  JS_SetPropertyStr(ctx, meta, "trace", trace);
  setCascadeOutputUncertainty(ctx, meta, run);
  if (!rivalReports.empty() || reportArbitration) {
    nlohmann::json out = {{"sets", rivalReports}};
    if (reportArbitration) out["summary"] = state->cascadeRivalArbitration.summary();
    const std::string text = out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    JS_SetPropertyStr(ctx, meta, "rival_arbitration", JS_ParseJSON(ctx, text.c_str(), text.size(), "<rival_arbitration>"));
  }
  JS_SetPropertyStr(ctx, result, "__cascade", meta);
  return result;
}

// --- ctx.evolve: the per-element inference OPERATOR ------------------------
//
// ctx.evolve(spec) -> { stagesRun, elementsEvolved, inferenceCount, trace, ... }
//                     | null
//
// Where ctx.cascade answers "given this context, what are the properties?",
// ctx.evolve answers "given this state, how does it CHANGE over dt?" -- the half
// of the physics scenarios have had to hand-write as JavaScript loops (a
// reaction rate law, a relaxation law, a transfer law). Declaring the state and
// letting scale-tagged trained models drive it moves that law out of the
// scenario and into the engine's inference layer, where it carries a training
// domain, a scale band and held-out accuracy like any other stage.
//
//   ctx.evolve({
//     dt: 0.04,
//     fields: [{ name: "gel", min: 0, max: 1 }, "temperature_k"],
//     state:  { gel: Float64Array, temperature_k: Float64Array },  // in place
//     aux:    { exposure: Float64Array },                          // read-only
//     context:{ ...whatever a ctx.cascade already inferred },
//     operator_role: "reaction_state",     // contextual default
//     element_kind: "foam_parcel",
//     models: ["reaction_operator"]        // optional explicit override
//   })
//
// A stage output named `d_<field>_dt` is a rate (accumulated across stages,
// integrated once over dt), `set_<field>` is an assignment, anything else is an
// intermediate a higher-scale stage can consume. The engine knows only the
// names; which fields exist and what bounds are physical are the scenario's
// declarations.
//
// The `state` arrays are mutated IN PLACE (they are typically Float64Arrays the
// scenario already owns), so an operator call allocates no per-step JS garbage.
// Like ctx.predict/ctx.cascade: deterministic, disabled in strict mode (returns
// null), degrades to leaving the state untouched when no model loads, and every
// model evaluation counts as one inference -- a batched operator over N
// elements reports N*stagesRun predictions rather than hiding them behind one
// call. The shared context always starts from the ambient Geant4 base, so the
// operator's run-constant facts are the real particle base by default.
namespace {

// Read an array-like JS value (Array or Float64Array) into `out` at `stride`
// spacing starting at `offset`; returns false when it is not array-like or is
// shorter than `count`.
bool readNumericSeries(JSContext* ctx, JSValueConst arr, std::size_t count,
                       std::size_t offset, std::size_t stride,
                       std::vector<double>* out, bool numbersOnly = false) {
  if (!JS_IsObject(arr)) {
    return false;
  }
  JSValue lengthVal = JS_GetPropertyStr(ctx, arr, "length");
  std::uint32_t length = 0;
  const bool ok = JS_ToUint32(ctx, &length, lengthVal) == 0;
  JS_FreeValue(ctx, lengthVal);
  if (!ok || length < count) {
    return false;
  }
  for (std::size_t i = 0; i < count; ++i) {
    JSValue item = JS_GetPropertyUint32(ctx, arr, static_cast<uint32_t>(i));
    double num = 0.0;
    const bool numeric = (!numbersOnly || JS_IsNumber(item)) &&
                         JS_ToFloat64(ctx, &num, item) == 0;
    JS_FreeValue(ctx, item);
    if (!numeric) {
      return false;
    }
    (*out)[i * stride + offset] = num;
  }
  return true;
}

// Length of an array-like JS value, or -1 when it is not array-like.
long long numericSeriesLength(JSContext* ctx, JSValueConst arr) {
  if (!JS_IsObject(arr)) {
    return -1;
  }
  JSValue lengthVal = JS_GetPropertyStr(ctx, arr, "length");
  std::uint32_t length = 0;
  const bool ok = JS_ToUint32(ctx, &length, lengthVal) == 0;
  JS_FreeValue(ctx, lengthVal);
  return ok ? static_cast<long long>(length) : -1;
}

// Copy a numeric property from a JS object into a map, ignoring non-numerics.
void collectNumericProperties(JSContext* ctx, JSValueConst obj,
                              std::unordered_map<std::string, double>* out) {
  if (!JS_IsObject(obj)) {
    return;
  }
  JSPropertyEnum* props = nullptr;
  uint32_t propCount = 0;
  if (JS_GetOwnPropertyNames(ctx, &props, &propCount, obj,
                             JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0) {
    return;
  }
  for (uint32_t i = 0; i < propCount; ++i) {
    JSValue key = JS_AtomToString(ctx, props[i].atom);
    const char* keyRaw = JS_ToCString(ctx, key);
    JSValue val = JS_GetProperty(ctx, obj, props[i].atom);
    double num = 0.0;
    if (keyRaw && JS_ToFloat64(ctx, &num, val) == 0) {
      (*out)[keyRaw] = num;
    }
    if (keyRaw) {
      JS_FreeCString(ctx, keyRaw);
    }
    JS_FreeValue(ctx, val);
    JS_FreeValue(ctx, key);
    JS_FreeAtom(ctx, props[i].atom);
  }
  js_free(ctx, props);
}

struct OperatorSelectionEntry {
  std::string model;
  std::string role;
  std::string elementKind;
  std::string reason;
  std::vector<std::string> missingContextKeys;
  bool compatible = false;
  // Which requested element kind this compatibility verdict was reached FOR.
  // With several materials in one call the same model is judged once per kind.
  std::string requestedFor;
};

// One requested element kind (one material/species population) and the operator
// group it selected. A call over several kinds carries one group per kind, so a
// scenario is no longer locked to a single fixed operator for the whole run.
struct OperatorSelectionGroup {
  std::string elementKind;
  std::string status;                 // selected|ambiguous|no_compatible
  std::set<std::string> selected;
  std::size_t elementCount = 0;       // filled by the caller that knows the data
};

struct OperatorSelection {
  bool explicitSelection = false;
  std::string requestedRole;
  std::string requestedElementKind;   // scalar form (single-population call)
  // selected | partial | ambiguous | no_compatible. `partial` only occurs for a
  // multi-kind call where some materials selected an operator and others did
  // not -- the unselected ones are reported and left untouched.
  std::string status;
  std::set<std::string> selected;     // union over groups
  std::vector<OperatorSelectionGroup> groups;
  std::vector<OperatorSelectionEntry> trace;
  // Domain routing (trech/ml/DomainRouting.hpp): the selected pool is not split
  // by author-declared kinds; the operator decides per element, band by band,
  // which rival stages' trained domains cover it. Set when an undeclared call
  // would otherwise be ambiguous between kinds of one role, or when the pool
  // holds unlabelled operator models.
  bool routeByDomain = false;
  std::string groupByError;  // non-empty: invalid `group_by`
};

std::string optionalStringProperty(JSContext* ctx, JSValueConst object,
                                   const char* snake, const char* camel) {
  JSValue value = JS_GetPropertyStr(ctx, object, snake);
  if (JS_IsUndefined(value) && camel) {
    JS_FreeValue(ctx, value);
    value = JS_GetPropertyStr(ctx, object, camel);
  }
  std::string out;
  if (JS_IsString(value)) {
    const char* raw = JS_ToCString(ctx, value);
    if (raw) {
      out = raw;
      JS_FreeCString(ctx, raw);
    }
  }
  JS_FreeValue(ctx, value);
  return out;
}

bool objectKeysWithin(JSContext* ctx, JSValueConst object,
                      const std::set<std::string>& allowed,
                      std::string* unexpected) {
  if (!JS_IsObject(object)) {
    return false;
  }
  JSPropertyEnum* props = nullptr;
  uint32_t count = 0;
  if (JS_GetOwnPropertyNames(ctx, &props, &count, object,
                             JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0) {
    return false;
  }
  bool valid = true;
  for (uint32_t i = 0; i < count; ++i) {
    JSValue key = JS_AtomToString(ctx, props[i].atom);
    const char* raw = JS_ToCString(ctx, key);
    if (raw && allowed.find(raw) == allowed.end() && valid) {
      valid = false;
      if (unexpected) {
        *unexpected = raw;
      }
    }
    if (raw) {
      JS_FreeCString(ctx, raw);
    }
    JS_FreeValue(ctx, key);
    JS_FreeAtom(ctx, props[i].atom);
  }
  js_free(ctx, props);
  return valid;
}

// Match the loaded operator models against one requested role + element kind.
// Returns the status and fills `trace` with a per-model verdict tagged with the
// kind it was judged for.
OperatorSelectionGroup matchOperatorGroup(
    const JsRuntimeState* state, const std::string& requestedRole,
    const std::string& requestedElementKind,
    const std::unordered_map<std::string, double>& shared,
    std::vector<OperatorSelectionEntry>* trace, bool acceptUnlabelled = false) {
  OperatorSelectionGroup group;
  group.elementKind = requestedElementKind;
  std::map<std::pair<std::string, std::string>, std::vector<std::string>>
      compatibleGroups;
  const std::size_t traceBegin = trace->size();
  for (const auto& [name, model] : state->models) {
    OperatorSelectionEntry entry;
    entry.model = name;
    entry.requestedFor = requestedElementKind;
    const auto metaIt = state->modelOperatorMetadata.find(name);
    if (metaIt != state->modelOperatorMetadata.end()) {
      entry.role = metaIt->second.role;
      entry.elementKind = metaIt->second.elementKind;
    }
    if (!model || !model->loaded()) {
      entry.reason = "unloaded";
    } else if (entry.role.empty()) {
      entry.reason = "not_operator";
    } else if (entry.elementKind.empty() &&
               !(acceptUnlabelled && requestedElementKind.empty())) {
      entry.reason = "missing_element_kind_metadata";
    } else if (!requestedRole.empty() && entry.role != requestedRole) {
      entry.reason = "role_mismatch";
    } else if (!requestedElementKind.empty() &&
               entry.elementKind != requestedElementKind) {
      entry.reason = "element_kind_mismatch";
    } else {
      for (const std::string& key : metaIt->second.requiredContextKeys) {
        if (shared.find(key) == shared.end()) {
          entry.missingContextKeys.push_back(key);
        }
      }
      if (!entry.missingContextKeys.empty()) {
        entry.reason = "missing_context";
      } else {
        entry.compatible = true;
        entry.reason = "compatible";
        compatibleGroups[{entry.role, entry.elementKind}].push_back(name);
      }
    }
    trace->push_back(std::move(entry));
  }
  if (compatibleGroups.empty()) {
    group.status = "no_compatible";
  } else if (compatibleGroups.size() > 1) {
    group.status = "ambiguous";
    // Compatibility means "could run", not "selected". Make the distinction
    // explicit in the trace while declining all mutation for this kind.
    for (std::size_t i = traceBegin; i < trace->size(); ++i) {
      if ((*trace)[i].compatible) {
        (*trace)[i].reason = "ambiguous_group";
      }
    }
  } else {
    group.status = "selected";
    group.selected.insert(compatibleGroups.begin()->second.begin(),
                          compatibleGroups.begin()->second.end());
  }
  return group;
}

// `elementKinds` non-empty selects PER KIND (one group each): the multi-material
// form, where every population in the same call is matched to its own operator.
// Read an optional per-element material-kind array from a spec
// (`element_kind` / `element_kinds`, singular string = "not per element").
// Fills `names` with the deterministic sorted vocabulary and `indexOf` with one
// index per element. Returns false when the property is absent or scalar.
bool readElementKinds(JSContext* ctx, JSValueConst spec, std::size_t elementCount,
                      std::vector<std::string>* names,
                      std::vector<std::size_t>* indexOf) {
  JSValue value = JS_GetPropertyStr(ctx, spec, "element_kinds");
  if (JS_IsUndefined(value)) {
    JS_FreeValue(ctx, value);
    value = JS_GetPropertyStr(ctx, spec, "elementKinds");
  }
  if (JS_IsUndefined(value)) {
    JS_FreeValue(ctx, value);
    JSValue single = JS_GetPropertyStr(ctx, spec, "element_kind");
    if (JS_IsUndefined(single)) {
      JS_FreeValue(ctx, single);
      single = JS_GetPropertyStr(ctx, spec, "elementKind");
    }
    if (JS_IsString(single)) {
      JS_FreeValue(ctx, single);  // scalar form: one population
      return false;
    }
    value = single;
  }
  const long long count = numericSeriesLength(ctx, value);
  if (count < static_cast<long long>(elementCount) || elementCount == 0) {
    JS_FreeValue(ctx, value);
    return false;
  }
  std::vector<std::string> perElement(elementCount);
  std::map<std::string, std::size_t> indexOfKind;
  for (std::size_t e = 0; e < elementCount; ++e) {
    JSValue item = JS_GetPropertyUint32(ctx, value, static_cast<uint32_t>(e));
    const char* raw = JS_ToCString(ctx, item);
    if (raw) {
      perElement[e] = raw;
      JS_FreeCString(ctx, raw);
    }
    JS_FreeValue(ctx, item);
    indexOfKind.emplace(perElement[e], 0);
  }
  JS_FreeValue(ctx, value);
  std::size_t next = 0;
  names->clear();
  for (auto& [name, index] : indexOfKind) {
    index = next++;
    names->push_back(name);  // sorted: kind indices never depend on element order
  }
  indexOf->assign(elementCount, trech::ml::kAnyElementKind);
  for (std::size_t e = 0; e < elementCount; ++e) {
    (*indexOf)[e] = indexOfKind[perElement[e]];
  }
  return true;
}

OperatorSelection selectOperatorModels(
    JSContext* ctx, JSValueConst spec, const JsRuntimeState* state,
    const std::unordered_map<std::string, double>& shared,
    const std::vector<std::string>& elementKinds = {},
    bool allowDomainRouting = false) {
  OperatorSelection selection;
  // `group_by`: "domain" (default) lets an undeclared population be grouped by
  // trained domain; "declared" keeps the label-only contract (an undeclared
  // call over several kinds stays ambiguous).
  bool groupByDomain = allowDomainRouting;
  {
    const std::string groupBy = optionalStringProperty(ctx, spec, "group_by", "groupBy");
    if (groupBy == "declared") {
      groupByDomain = false;
    } else if (!groupBy.empty() && groupBy != "domain") {
      selection.groupByError = "group_by must be \"domain\" or \"declared\"";
      return selection;
    }
  }
  JSValue modelsVal = JS_GetPropertyStr(ctx, spec, "models");
  const long long modelCount = numericSeriesLength(ctx, modelsVal);
  if (modelCount >= 0) {
    selection.explicitSelection = true;
    for (long long i = 0; i < modelCount; ++i) {
      JSValue item =
          JS_GetPropertyUint32(ctx, modelsVal, static_cast<uint32_t>(i));
      const char* raw = JS_ToCString(ctx, item);
      if (raw) {
        selection.selected.insert(raw);
        JS_FreeCString(ctx, raw);
      }
      JS_FreeValue(ctx, item);
    }
  }
  JS_FreeValue(ctx, modelsVal);
  selection.requestedRole =
      optionalStringProperty(ctx, spec, "operator_role", "operatorRole");
  selection.requestedElementKind =
      optionalStringProperty(ctx, spec, "element_kind", "elementKind");

  if (selection.explicitSelection) {
    for (const std::string& name : selection.selected) {
      OperatorSelectionEntry entry;
      entry.model = name;
      const auto modelIt = state->models.find(name);
      if (modelIt == state->models.end()) {
        entry.reason = "unknown_model";
      } else {
        entry.compatible = true;
        entry.reason = "explicit_override";
        const auto metaIt = state->modelOperatorMetadata.find(name);
        if (metaIt != state->modelOperatorMetadata.end()) {
          entry.role = metaIt->second.role;
          entry.elementKind = metaIt->second.elementKind;
        }
      }
      selection.trace.push_back(std::move(entry));
    }
    selection.status =
        std::any_of(selection.trace.begin(), selection.trace.end(),
                    [](const OperatorSelectionEntry& entry) {
                      return entry.compatible;
                    })
            ? "selected"
            : "no_compatible";
    // An explicit model list also needs one group for a scalar population.
    // Otherwise selection reports success but the operators register no stages.
    const auto kinds = elementKinds.empty()
        ? std::vector<std::string>{selection.requestedElementKind} : elementKinds;
    for (const std::string& kind : kinds) {
      OperatorSelectionGroup group;
      group.elementKind = kind;
      group.status = selection.status;
      group.selected = selection.selected;
      selection.groups.push_back(std::move(group));
    }
    return selection;
  }

  const std::vector<std::string> kinds =
      elementKinds.empty()
          ? std::vector<std::string>{selection.requestedElementKind}
          : elementKinds;
  std::size_t selectedGroups = 0;
  for (const std::string& kind : kinds) {
    OperatorSelectionGroup group = matchOperatorGroup(
        state, selection.requestedRole, kind, shared, &selection.trace,
        groupByDomain && elementKinds.empty());
    if (group.status == "selected") {
      ++selectedGroups;
      selection.selected.insert(group.selected.begin(), group.selected.end());
    }
    selection.groups.push_back(std::move(group));
  }
  if (elementKinds.empty()) {
    // Single-population call: the run's status IS that one group's status
    // (unchanged contract).
    selection.status = selection.groups.front().status;
    if (groupByDomain && selection.requestedElementKind.empty()) {
      OperatorSelectionGroup& group = selection.groups.front();
      std::set<std::string> roles;
      std::set<std::string> pool;
      bool unlabelled = false;
      for (const OperatorSelectionEntry& entry : selection.trace) {
        if (!entry.compatible) continue;
        roles.insert(entry.role);
        pool.insert(entry.model);
        unlabelled = unlabelled || entry.elementKind.empty();
      }
      // Kinds of ONE role compete for the same population; different roles
      // are different physics and stay ambiguous.
      if (roles.size() == 1 && (group.status == "ambiguous" || unlabelled)) {
        selection.routeByDomain = true;
        group.status = "selected";
        group.selected = pool;
        selection.selected = pool;
        selection.status = "selected";
        for (OperatorSelectionEntry& entry : selection.trace) {
          if (entry.compatible) entry.reason = "domain_routed";
        }
      }
    }
  } else if (selectedGroups == kinds.size()) {
    selection.status = "selected";
  } else if (selectedGroups == 0) {
    // Nothing selected anywhere: report the shared reason when the kinds agree.
    const bool anyAmbiguous =
        std::any_of(selection.groups.begin(), selection.groups.end(),
                    [](const OperatorSelectionGroup& g) {
                      return g.status == "ambiguous";
                    });
    selection.status = anyAmbiguous ? "ambiguous" : "no_compatible";
  } else {
    // Some materials have an operator and some do not. The ones that do run;
    // the ones that do not are reported and left untouched -- never advanced by
    // another material's law.
    selection.status = "partial";
  }
  return selection;
}

JSValue operatorSelectionToJs(JSContext* ctx,
                              const OperatorSelection& selection) {
  JSValue out = JS_NewObject(ctx);
  JS_SetPropertyStr(
      ctx, out, "mode",
      JS_NewString(ctx, selection.explicitSelection ? "explicit"
                                                    : "contextual"));
  JS_SetPropertyStr(ctx, out, "status",
                    JS_NewString(ctx, selection.status.c_str()));
  JS_SetPropertyStr(ctx, out, "operatorRole",
                    JS_NewString(ctx, selection.requestedRole.c_str()));
  JS_SetPropertyStr(
      ctx, out, "elementKind",
      JS_NewString(ctx, selection.requestedElementKind.c_str()));
  // Only a routed call carries the field, so declared-kind outputs keep their
  // exact bytes.
  if (selection.routeByDomain) {
    JS_SetPropertyStr(ctx, out, "grouping", JS_NewString(ctx, "domain"));
  }
  const std::vector<std::string> selectedNames(selection.selected.begin(),
                                                selection.selected.end());
  JS_SetPropertyStr(ctx, out, "selectedModels",
                    newStringArray(ctx, selectedNames));
  // Per-material groups: which operator each requested element kind selected,
  // and how many elements it covers. Present for every call (one entry for the
  // single-population form) so a consumer reads one shape.
  JSValue groups = JS_NewArray(ctx);
  for (std::size_t g = 0; g < selection.groups.size(); ++g) {
    const OperatorSelectionGroup& group = selection.groups[g];
    JSValue item = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, item, "elementKind",
                      JS_NewString(ctx, group.elementKind.c_str()));
    JS_SetPropertyStr(ctx, item, "status",
                      JS_NewString(ctx, group.status.c_str()));
    const std::vector<std::string> names(group.selected.begin(),
                                         group.selected.end());
    JS_SetPropertyStr(ctx, item, "selectedModels", newStringArray(ctx, names));
    JS_SetPropertyStr(
        ctx, item, "elements",
        JS_NewInt64(ctx, static_cast<std::int64_t>(group.elementCount)));
    JS_SetPropertyUint32(ctx, groups, static_cast<uint32_t>(g), item);
  }
  JS_SetPropertyStr(ctx, out, "groups", groups);
  JSValue trace = JS_NewArray(ctx);
  for (std::size_t i = 0; i < selection.trace.size(); ++i) {
    const OperatorSelectionEntry& entry = selection.trace[i];
    JSValue item = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, item, "model",
                      JS_NewString(ctx, entry.model.c_str()));
    JS_SetPropertyStr(ctx, item, "operatorRole",
                      JS_NewString(ctx, entry.role.c_str()));
    JS_SetPropertyStr(ctx, item, "elementKind",
                      JS_NewString(ctx, entry.elementKind.c_str()));
    JS_SetPropertyStr(ctx, item, "requestedFor",
                      JS_NewString(ctx, entry.requestedFor.c_str()));
    JS_SetPropertyStr(ctx, item, "compatible",
                      JS_NewBool(ctx, entry.compatible));
    JS_SetPropertyStr(ctx, item, "reason",
                      JS_NewString(ctx, entry.reason.c_str()));
    JS_SetPropertyStr(ctx, item, "missingContextKeys",
                      newStringArray(ctx, entry.missingContextKeys));
    JS_SetPropertyUint32(ctx, trace, static_cast<uint32_t>(i), item);
  }
  JS_SetPropertyStr(ctx, out, "trace", trace);
  return out;
}

// The unnamed groups a routed call found: each rival set (one band, one shared
// output) with how many elements each member's trained domain covered, and
// each group as its id + path + size, plus every element's group id. Present
// only when the call routed by domain.
JSValue domainRoutingToJs(JSContext* ctx, const trech::ml::DomainRouting& routing) {
  JSValue out = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, out, "mode", JS_NewString(ctx, "domain"));
  JSValue sets = JS_NewArray(ctx);
  for (std::size_t s = 0; s < routing.sets.size(); ++s) {
    const trech::ml::DomainRivalSet& set = routing.sets[s];
    JSValue item = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, item, "scale",
                      JS_NewString(ctx, trech::ml::dimensionScaleName(set.scale)));
    JS_SetPropertyStr(ctx, item, "models", newStringArray(ctx, set.models));
    JSValue covered = JS_NewObject(ctx);
    JSValue measured = JS_NewObject(ctx);
    for (std::size_t m = 0; m < set.models.size(); ++m) {
      JS_SetPropertyStr(ctx, covered, set.models[m].c_str(),
                        JS_NewInt64(ctx, static_cast<std::int64_t>(set.elementsCovered[m])));
      JS_SetPropertyStr(ctx, measured, set.models[m].c_str(),
                        JS_NewBool(ctx, set.domainMeasured[m]));
    }
    JS_SetPropertyStr(ctx, item, "elementsCovered", covered);
    JS_SetPropertyStr(ctx, item, "domainMeasured", measured);
    JS_SetPropertyStr(ctx, item, "elementsUncovered",
                      JS_NewInt64(ctx, static_cast<std::int64_t>(set.elementsUncovered)));
    JS_SetPropertyStr(ctx, item, "elementsNearest",
                      JS_NewInt64(ctx, static_cast<std::int64_t>(set.elementsNearest)));
    JS_SetPropertyStr(ctx, item, "elementsOverlapping",
                      JS_NewInt64(ctx, static_cast<std::int64_t>(set.elementsOverlapping)));
    JS_SetPropertyStr(ctx, item, "elementsUnscorable",
                      JS_NewInt64(ctx, static_cast<std::int64_t>(set.elementsUnscorable)));
    JS_SetPropertyUint32(ctx, sets, static_cast<uint32_t>(s), item);
  }
  JS_SetPropertyStr(ctx, out, "sets", sets);
  JSValue groups = JS_NewArray(ctx);
  for (std::size_t g = 0; g < routing.groups.size(); ++g) {
    const trech::ml::DomainGroup& group = routing.groups[g];
    JSValue item = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, item, "id", JS_NewString(ctx, group.id.c_str()));
    JS_SetPropertyStr(ctx, item, "path", newStringArray(ctx, group.path));
    JS_SetPropertyStr(ctx, item, "elements",
                      JS_NewInt64(ctx, static_cast<std::int64_t>(group.elements)));
    JS_SetPropertyUint32(ctx, groups, static_cast<uint32_t>(g), item);
  }
  JS_SetPropertyStr(ctx, out, "groups", groups);
  JSValue elementGroups = JS_NewArray(ctx);
  for (std::size_t e = 0; e < routing.elementGroup.size(); ++e) {
    const std::size_t g = routing.elementGroup[e];
    const std::string id = g < routing.groups.size() ? routing.groups[g].id : std::string();
    JS_SetPropertyUint32(ctx, elementGroups, static_cast<uint32_t>(e),
                         JS_NewString(ctx, id.c_str()));
  }
  JS_SetPropertyStr(ctx, out, "elementGroups", elementGroups);
  return out;
}

// Optional selection-only gate for transactional process batches. This runs
// before operator inference and, for react, before allocating a call sequence.
// It does not certify intermediate input availability or physical validity.
JSValue checkCompleteOperatorSelection(JSContext* ctx, JSValueConst spec,
                                       const OperatorSelection& selection) {
  JSValue flag = JS_GetPropertyStr(ctx, spec, "require_complete_selection");
  if (JS_IsException(flag)) return flag;
  if (JS_IsUndefined(flag)) return flag;
  if (!JS_IsBool(flag)) {
    JS_FreeValue(ctx, flag);
    return JS_ThrowTypeError(ctx, "require_complete_selection must be boolean");
  }
  const bool required = JS_ToBool(ctx, flag);
  JS_FreeValue(ctx, flag);
  if (!required || selection.status == "selected") return JS_UNDEFINED;
  JSValue result = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, result, "ran", JS_NewBool(ctx, false));
  JS_SetPropertyStr(ctx, result, "blockedReason", JS_NewString(ctx, "incomplete_selection"));
  JS_SetPropertyStr(ctx, result, "inferenceCount", JS_NewInt32(ctx, 0));
  JS_SetPropertyStr(ctx, result, "drawCount", JS_NewInt32(ctx, 0));
  JS_SetPropertyStr(ctx, result, "selection", operatorSelectionToJs(ctx, selection));
  return result;
}

// Optional `report_empty_population` flag for ctx.evolve/ctx.react. Without it a
// zero-element call returns null exactly as before. With it, a call whose spec
// is otherwise well-formed returns an explicit "no_elements" verdict carrying
// its operator selection, so a caller can tell "nothing to advance" from a
// malformed or unavailable operator. Whether that completes a step is the
// caller's declared contract, never inferred here.
JSValue readReportEmptyPopulation(JSContext* ctx, JSValueConst spec, bool* report) {
  *report = false;
  JSValue flag = JS_GetPropertyStr(ctx, spec, "report_empty_population");
  if (JS_IsException(flag)) return flag;
  if (JS_IsUndefined(flag)) return JS_UNDEFINED;
  if (!JS_IsBool(flag)) {
    JS_FreeValue(ctx, flag);
    return JS_ThrowTypeError(ctx, "report_empty_population must be boolean");
  }
  *report = JS_ToBool(ctx, flag) != 0;
  JS_FreeValue(ctx, flag);
  return JS_UNDEFINED;
}

// The zero-element verdict: no stage ran, no inference, no draw and no call
// sequence index was consumed, so replay of later calls is unaffected.
JSValue emptyPopulationResult(JSContext* ctx, const OperatorSelection& selection) {
  JSValue result = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, result, "ran", JS_NewBool(ctx, false));
  JS_SetPropertyStr(ctx, result, "blockedReason", JS_NewString(ctx, "no_elements"));
  JS_SetPropertyStr(ctx, result, "elementCount", JS_NewInt32(ctx, 0));
  JS_SetPropertyStr(ctx, result, "inferenceCount", JS_NewInt32(ctx, 0));
  JS_SetPropertyStr(ctx, result, "drawCount", JS_NewInt32(ctx, 0));
  JS_SetPropertyStr(ctx, result, "selection", operatorSelectionToJs(ctx, selection));
  return result;
}

}  // namespace

static JSValue jsHookDetectDomains(JSContext* ctx, JSValueConst, int argc,
                                   JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) return JS_EXCEPTION;
  if (normalizeDeterminismMode(state->activeHookContext.determinismMode) != "predictive") {
    return JS_NULL;
  }
  if (argc < 1 || !JS_IsObject(argv[0])) {
    return JS_ThrowTypeError(ctx, "ctx.detectDomains requires a spec object");
  }
  const JSValueConst spec = argv[0];
  trech::ml::DomainDiscoveryRequest request;
  auto readLimit = [&](const char* name, std::size_t min, std::size_t max,
                       std::size_t& value) {
    JSValue config = JS_GetPropertyStr(ctx, spec, name);
    const bool missing = JS_IsUndefined(config);
    double n = 0.0;
    const bool valid = JS_IsNumber(config) && JS_ToFloat64(ctx, &n, config) == 0 &&
                       n >= min && n <= max && std::trunc(n) == n;
    JS_FreeValue(ctx, config);
    if (valid) value = static_cast<std::size_t>(n);
    return valid || missing;
  };
  if (!readLimit("min_elements", 2, UINT32_MAX, request.minElements) ||
      !readLimit("max_depth", 0, 16, request.maxDepth)) {
    return JS_ThrowRangeError(ctx, "ctx.detectDomains needs integer min_elements >= 2 and max_depth in [0,16]");
  }

  JSValue method = JS_GetPropertyStr(ctx, spec, "method");
  if (!JS_IsUndefined(method)) {
    std::size_t length = 0;
    const char* name = JS_IsString(method) ? JS_ToCStringLen(ctx, &length, method) : nullptr;
    const std::string value(name ? name : "", length);
    if (name) JS_FreeCString(ctx, name);
    JS_FreeValue(ctx, method);
    if (value == "density") request.method = trech::ml::DomainDiscoveryMethod::Density;
    else if (value != "projected") {
      return JS_ThrowRangeError(ctx, "ctx.detectDomains method must be projected or density");
    }
  } else {
    JS_FreeValue(ctx, method);
  }

  JSValue sharedScale = JS_GetPropertyStr(ctx, spec, "shared_distance_scale");
  if (!JS_IsUndefined(sharedScale) && !JS_IsBool(sharedScale)) {
    JS_FreeValue(ctx, sharedScale);
    return JS_ThrowTypeError(ctx, "ctx.detectDomains shared_distance_scale must be boolean");
  }
  request.sharedDistanceScale = JS_ToBool(ctx, sharedScale) > 0;
  JS_FreeValue(ctx, sharedScale);

  JSValue features = JS_GetPropertyStr(ctx, spec, "features");
  JSPropertyEnum* props = nullptr;
  uint32_t propCount = 0;
  if (!JS_IsObject(features) || JS_GetOwnPropertyNames(ctx, &props, &propCount, features,
      JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0 || !propCount) {
    js_free(ctx, props);
    JS_FreeValue(ctx, features);
    return JS_ThrowTypeError(ctx, "ctx.detectDomains features must be a non-empty object of numeric arrays");
  }
  std::vector<std::pair<std::string, JSValue>> columns;
  bool valid = true;
  for (uint32_t i = 0; i < propCount; ++i) {
    JSValue key = JS_AtomToString(ctx, props[i].atom);
    std::size_t length = 0;
    const char* name = JS_ToCStringLen(ctx, &length, key);
    JSValue column = JS_GetProperty(ctx, features, props[i].atom);
    if (name) columns.emplace_back(std::string(name, length), column);
    else {
      JS_FreeValue(ctx, column);
      valid = false;
    }
    if (name) JS_FreeCString(ctx, name);
    JS_FreeValue(ctx, key);
    JS_FreeAtom(ctx, props[i].atom);
  }
  js_free(ctx, props);
  JS_FreeValue(ctx, features);
  std::sort(columns.begin(), columns.end(), [](const auto& a, const auto& b) {
    return a.first < b.first;
  });
  auto columnLength = [&](JSValueConst column) -> long long {
    if (!JS_IsObject(column)) return -1;
    JSValue length = JS_GetPropertyStr(ctx, column, "length");
    double n = 0.0;
    const bool ok = JS_IsNumber(length) && JS_ToFloat64(ctx, &n, length) == 0 &&
                    n >= 0 && n <= UINT32_MAX && std::trunc(n) == n;
    JS_FreeValue(ctx, length);
    return ok ? static_cast<long long>(n) : -1;
  };
  const long long count = valid ? columnLength(columns.front().second) : -1;
  request.featureCount = columns.size();
  valid = count >= 0 && static_cast<std::size_t>(count) <= request.values.max_size() / propCount;
  // Check lengths before allocating the interleaved population.
  for (const auto& [name, column] : columns) {
    valid = valid && columnLength(column) == count;
  }
  if (valid) request.values.resize(static_cast<std::size_t>(count) * columns.size());
  for (std::size_t f = 0; f < columns.size(); ++f) {
    const JSValue column = columns[f].second;
    valid = valid && readNumericSeries(ctx, column, count, f, columns.size(), &request.values, true);
    JS_FreeValue(ctx, column);
  }
  if (!valid) return JS_ThrowTypeError(ctx, "ctx.detectDomains needs equal-length numeric feature arrays");

  JSValue parents = JS_GetPropertyStr(ctx, spec, "parent_groups");
  if (!JS_IsUndefined(parents)) {
    valid = JS_IsArray(ctx, parents) > 0 && columnLength(parents) == count;
    for (long long i = 0; valid && i < count; ++i) {
      JSValue entry = JS_GetPropertyUint32(ctx, parents, static_cast<uint32_t>(i));
      std::size_t length = 0;
      const char* raw = JS_IsString(entry) ? JS_ToCStringLen(ctx, &length, entry) : nullptr;
      valid = raw != nullptr;
      if (raw) {
        request.parents.emplace_back(raw, length);
        JS_FreeCString(ctx, raw);
      }
      JS_FreeValue(ctx, entry);
    }
  }
  JS_FreeValue(ctx, parents);
  if (!valid) return JS_ThrowTypeError(ctx, "ctx.detectDomains parent_groups must have one string per row");

  trech::ml::DomainDiscovery result;
  try {
    result = trech::ml::discoverDomains(request);
  } catch (const std::exception& error) {
    return JS_ThrowInternalError(ctx, "ctx.detectDomains failed: %s", error.what());
  }
  JSValue out = JS_NewObject(ctx);
  JSValue groups = JS_NewArray(ctx);
  for (uint32_t g = 0; g < result.groups.size(); ++g) {
    const auto& group = result.groups[g];
    JSValue item = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, item, "parent", JS_NewStringLen(ctx, group.parent.data(), group.parent.size()));
    JS_SetPropertyStr(ctx, item, "path", JS_NewString(ctx, group.path.c_str()));
    JS_SetPropertyStr(ctx, item, "elements", JS_NewInt64(ctx, group.elements));
    JS_SetPropertyUint32(ctx, groups, g, item);
  }
  JS_SetPropertyStr(ctx, out, "groups", groups);
  JSValue indices = JS_NewArray(ctx);
  for (uint32_t i = 0; i < result.elementGroups.size(); ++i) {
    const int group = result.elementGroups[i];
    JS_SetPropertyUint32(ctx, indices, i, group < 0 ? JS_NULL : JS_NewInt32(ctx, group));
  }
  JS_SetPropertyStr(ctx, out, "elementGroups", indices);
  return out;
}

namespace {

// Read an object of equal-length numeric arrays into element-major rows,
// columns in sorted name order. Returns an empty string on success.
std::string readNamedColumns(JSContext* ctx, JSValueConst object, std::vector<std::string>* names,
                             std::vector<double>* values, long long* count) {
  JSPropertyEnum* props = nullptr;
  uint32_t propCount = 0;
  if (!JS_IsObject(object) || JS_GetOwnPropertyNames(ctx, &props, &propCount, object,
      JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0 || !propCount) {
    js_free(ctx, props);
    return "must be a non-empty object of numeric arrays";
  }
  std::vector<std::pair<std::string, JSValue>> columns;
  for (uint32_t i = 0; i < propCount; ++i) {
    const char* name = JS_AtomToCString(ctx, props[i].atom);
    JSValue column = JS_GetProperty(ctx, object, props[i].atom);
    columns.emplace_back(name ? name : "", column);
    if (name) JS_FreeCString(ctx, name);
    JS_FreeAtom(ctx, props[i].atom);
  }
  js_free(ctx, props);
  std::sort(columns.begin(), columns.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  std::string error;
  const long long length = numericSeriesLength(ctx, columns.front().second);
  if (length < 0 || (*count >= 0 && length != *count)) error = "needs equal-length numeric arrays";
  for (const auto& [name, column] : columns) {
    if (error.empty() && numericSeriesLength(ctx, column) != length) error = "needs equal-length numeric arrays";
  }
  if (error.empty()) {
    values->assign(static_cast<std::size_t>(length) * columns.size(), 0.0);
    for (std::size_t f = 0; f < columns.size() && error.empty(); ++f) {
      // Non-finite entries are kept: the learner skips those rows.
      if (!readNumericSeries(ctx, columns[f].second, static_cast<std::size_t>(length), f,
                             columns.size(), values, false)) {
        error = "needs numeric arrays";
      }
    }
  }
  for (auto& [name, column] : columns) {
    names->push_back(name);
    JS_FreeValue(ctx, column);
  }
  *count = length;
  return error;
}

nlohmann::json tendencyJson(const trech::ml::TendencyEstimate& e) {
  return {{"series", e.series}, {"value", e.value}, {"level", e.level}, {"slope", e.slope},
          {"slope_stderr", e.slopeStdErr}, {"forecast", e.forecast}, {"forecast_std", e.forecastStd},
          {"z", e.z}, {"updates", e.updates}, {"significant", e.significant}};
}

}  // namespace

// ctx.evolveField: the scenario declares a continuum field (region, cells, values, properties,
// exchanges, optional reference); the ENGINE chooses the prediction method per context domain
// (trech/ml/FieldEvolution.hpp). Predictive mode only (the arbitration is statistical); strict
// mode returns null. Persistent per run under `name`; region/cells/values/properties/options
// are read on the creating call only.
static JSValue jsHookEvolveField(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) return JS_EXCEPTION;
  if (normalizeDeterminismMode(state->activeHookContext.determinismMode) != "predictive") return JS_NULL;
  if (argc < 1 || !JS_IsObject(argv[0])) return JS_ThrowTypeError(ctx, "ctx.evolveField requires a spec object");
  try {
    const auto spec = nlohmann::json::parse(jsonStringifyValue(ctx, argv[0]));
    const std::string name = spec.value("name", std::string());
    if (name.empty()) throw std::invalid_argument("needs a non-empty name");
    auto numbers = [](const nlohmann::json& v, const char* what) {
      std::vector<double> out;
      if (v.is_null()) return out;
      if (!v.is_array() || v.size() > 1000000) throw std::invalid_argument(std::string(what) + " must be a numeric array");
      for (const auto& x : v) {
        if (!x.is_number()) throw std::invalid_argument(std::string(what) + " must hold finite numbers");
        out.push_back(x.get<double>());
      }
      return out;
    };
    auto& evolution = state->fieldEvolutions[name];
    const bool createdNow = !evolution;
    if (!evolution) {
      trech::ml::FieldRegion region;
      const auto& r = spec.at("region");
      region.shape = r.value("shape", std::string("box"));
      region.radiusMm = r.value("radius_mm", 0.0);
      region.lengthMm = r.value("length_mm", 0.0);
      if (r.contains("size_mm")) {
        const auto size = numbers(r.at("size_mm"), "region.size_mm");
        if (size.size() != 3) throw std::invalid_argument("region.size_mm needs three numbers");
        region.sizeMm = {size[0], size[1], size[2]};
      }
      // Declared boundary values: faces held at a value (Dirichlet walls), for the methods that
      // can represent them (lattice_dirichlet); the other methods are unchanged by them.
      if (spec.contains("boundary") && spec.at("boundary").is_object() && spec.at("boundary").contains("walls")) {
        const auto& walls = spec.at("boundary").at("walls");
        if (!walls.is_array()) throw std::invalid_argument("boundary.walls must be an array of {face, value}");
        for (const auto& w : walls) {
          if (!w.is_object() || !w.contains("face") || !w.at("face").is_string() || !w.contains("value") ||
              !w.at("value").is_number())
            throw std::invalid_argument("boundary.walls entries need a face name and a numeric value");
          region.walls.push_back({w.at("face").get<std::string>(), w.at("value").get<double>()});
        }
      }
      std::vector<std::array<double, 3>> lo, hi;
      for (const char* key : {"min_mm", "max_mm"}) {
        const auto& rows = spec.at("cells").at(key);
        if (!rows.is_array()) throw std::invalid_argument("cells.min_mm/max_mm must be arrays of [x,y,z]");
        for (const auto& row : rows) {
          const auto v = numbers(row, "cell corner");
          if (v.size() != 3) throw std::invalid_argument("cell corners need three numbers");
          (key[1] == 'i' ? lo : hi).push_back({v[0], v[1], v[2]});
        }
      }
      trech::ml::FieldProperties props;
      const auto& p = spec.at("properties");
      // What the values are: a transported scalar (default) or a free-surface height (mm).
      props.quantity = p.value("quantity", std::string("scalar"));
      props.kinematicViscosityM2S = p.value("kinematic_viscosity_m2_s", 0.0);
      props.diffusivityM2S = p.value("diffusivity_m2_s", 0.0);
      props.expansionPerUnit = p.value("expansion_per_unit", 0.0);
      if (p.contains("body_acceleration_m_s2")) {
        const auto g = numbers(p.at("body_acceleration_m_s2"), "body_acceleration_m_s2");
        if (g.size() != 3) throw std::invalid_argument("body_acceleration_m_s2 needs three numbers");
        props.bodyAccelerationM2S = {g[0], g[1], g[2]};
      }
      trech::ml::FieldEvolutionOptions o;
      o.seed = state->activeHookContext.seed;
      // What grades the methods (teacher, analytic, measured, geant4); reported in the summary.
      if (spec.contains("reference_kind")) {
        if (!spec.at("reference_kind").is_string()) throw std::invalid_argument("reference_kind must be a string");
        o.referenceKind = spec.at("reference_kind").get<std::string>();
      }
      if (spec.contains("options") && spec.at("options").is_object()) {
        const auto& opt = spec.at("options");
        o.cellMm = opt.value("cell_mm", o.cellMm);
        o.machTarget = opt.value("mach_target", o.machTarget);
        o.twinRatio = opt.value("twin_ratio", o.twinRatio);
        o.waveCourant = opt.value("wave_courant", o.waveCourant);
        o.minElements = opt.value("min_elements", o.minElements);
        // Training rows for an offline field surrogate: each graded step returns `transitions`.
        o.recordTransitions = opt.value("record_transitions", false);
        // The arbiter's exact batch and choice per call, for offline replay: `arbitration_record`.
        o.recordArbitration = opt.value("record_arbitration", false);
      }
      auto created = std::make_unique<trech::ml::FieldEvolution>(region, lo, hi, props, numbers(spec.at("values"), "values"), o);
      // A learned state from an earlier run (ctx.evolveField export_state): continue learning,
      // or with frozen: true deploy it unchanged (the held-out test of the choice).
      if (spec.contains("options") && spec.at("options").is_object() && spec.at("options").contains("warm_start"))
        created->restore(spec.at("options").at("warm_start"), spec.at("options").value("frozen", false));
      evolution = std::move(created);
    }
    trech::ml::FieldEvolutionInput in;
    in.timeS = spec.at("time_s").get<double>();
    if (spec.contains("exchanges")) {
      const auto& e = spec.at("exchanges");
      in.rate = numbers(e.value("rate_per_s", nlohmann::json()), "exchanges.rate_per_s");
      in.target = numbers(e.value("target", nlohmann::json()), "exchanges.target");
      in.loadPerS = numbers(e.value("load_per_s", nlohmann::json()), "exchanges.load_per_s");
    }
    in.reference = numbers(spec.value("reference", nlohmann::json()), "reference");
    nlohmann::json out;
    try {
      out = evolution->step(in);
    } catch (...) {
      // A first step that could not build (for example a warm start that does not fit the
      // declared system) leaves no half-made evolution behind.
      if (createdNow) state->fieldEvolutions.erase(name);
      throw;
    }
    out["name"] = name;
    if (spec.value("report", std::string()) == "summary") out["summary"] = evolution->summary();
    if (spec.value("export_state", false)) out["state"] = evolution->exportState(spec.value("export_rows", false));
    const std::string text = out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    return JS_ParseJSON(ctx, text.c_str(), text.size(), "<evolveField>");
  } catch (const std::exception& e) {
    return JS_ThrowTypeError(ctx, "ctx.evolveField: %s", e.what());
  }
}

// ctx.evolveSolid(spec): the scenario declares a solid body (mesh, properties, flaws, surroundings,
// the liquid it holds); the engine advances it and decides from its state when it breaks
// (trech/core/SolidProcess.hpp). Numerical mechanics without inference or randomness, so it also
// runs in strict mode. Persistent per run under `name`; everything but dt_s, exchanges, loads and report
// is read on the creating call only.
static JSValue jsHookEvolveSolid(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) return JS_EXCEPTION;
  if (argc < 1 || !JS_IsObject(argv[0])) return JS_ThrowTypeError(ctx, "ctx.evolveSolid requires a spec object");
  try {
    const auto spec = nlohmann::json::parse(jsonStringifyValue(ctx, argv[0]));
    const std::string name = spec.value("name", std::string());
    if (name.empty()) throw std::invalid_argument("needs a non-empty name");
    auto found = state->solids.find(name);
    if (found == state->solids.end())
      found = state->solids.emplace(name, std::make_unique<trech::solid::SolidProcess>(spec)).first;
    auto out = found->second->advance(spec);
    out["name"] = name;
    const std::string text = out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    return JS_ParseJSON(ctx, text.c_str(), text.size(), "<evolveSolid>");
  } catch (const std::exception& e) {
    return JS_ThrowTypeError(ctx, "ctx.evolveSolid: %s", e.what());
  }
}

// ctx.learnDomains(spec): online emergence of response domains with
// per-domain learned laws and tendencies (predictive mode only).
static JSValue jsHookLearnDomains(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) return JS_EXCEPTION;
  if (normalizeDeterminismMode(state->activeHookContext.determinismMode) != "predictive") {
    return JS_NULL;
  }
  if (argc < 1 || !JS_IsObject(argv[0])) {
    return JS_ThrowTypeError(ctx, "ctx.learnDomains requires a spec object");
  }
  const JSValueConst spec = argv[0];
  JSValue nameVal = JS_GetPropertyStr(ctx, spec, "name");
  const char* rawName = JS_IsString(nameVal) ? JS_ToCString(ctx, nameVal) : nullptr;
  const std::string name = rawName ? rawName : "";
  if (rawName) JS_FreeCString(ctx, rawName);
  JS_FreeValue(ctx, nameVal);
  if (name.empty()) return JS_ThrowTypeError(ctx, "ctx.learnDomains needs a non-empty name");

  trech::ml::DomainLearnerBatch batch;
  std::vector<std::string> featureNames, targetNames;
  long long count = -1;
  JSValue features = JS_GetPropertyStr(ctx, spec, "features");
  std::string error = readNamedColumns(ctx, features, &featureNames, &batch.features, &count);
  JS_FreeValue(ctx, features);
  if (!error.empty()) return JS_ThrowTypeError(ctx, "ctx.learnDomains features %s", error.c_str());
  JSValue targets = JS_GetPropertyStr(ctx, spec, "targets");
  if (!JS_IsUndefined(targets) && !JS_IsNull(targets)) {
    error = readNamedColumns(ctx, targets, &targetNames, &batch.targets, &count);
  }
  JS_FreeValue(ctx, targets);
  if (!error.empty()) return JS_ThrowTypeError(ctx, "ctx.learnDomains targets %s", error.c_str());
  batch.count = static_cast<std::size_t>(count);

  // Options (including a warm_start state that may hold megabytes of reservoir rows) are only
  // consumed when the learner is created. Serialising them on every call made warm-started
  // learning quadratic in practice, so later calls only check the type.
  const bool exists = state->domainLearners.count(name) > 0;
  nlohmann::json options;
  {
    JSValue raw = JS_GetPropertyStr(ctx, spec, "options");
    const bool absent = JS_IsUndefined(raw) || JS_IsNull(raw);
    const bool isObject = JS_IsObject(raw) && !JS_IsArray(ctx, raw);
    if (!absent && !isObject) {
      JS_FreeValue(ctx, raw);
      return JS_ThrowTypeError(ctx, "ctx.learnDomains options must be a JSON object");
    }
    if (!exists && isObject) {
      try {
        options = nlohmann::json::parse(jsonStringifyValue(ctx, raw));
      } catch (const std::exception&) {
        JS_FreeValue(ctx, raw);
        return JS_ThrowTypeError(ctx, "ctx.learnDomains options must be a JSON object");
      }
    }
    JS_FreeValue(ctx, raw);
  }

  auto& learner = state->domainLearners[name];
  try {
    if (!learner) {
      const bool frozen = options.is_object() && options.value("frozen", false);
      if (options.is_object() && options.contains("warm_start")) {
        learner = std::make_unique<trech::ml::DomainLearner>(
            trech::ml::DomainLearner::fromState(options.at("warm_start"), frozen));
      } else {
        trech::ml::DomainLearnerOptions o;
        o.features = featureNames;
        o.targets = targetNames;
        o.seed = state->activeHookContext.seed;
        o.budget = trech::ml::hostComputeBudget();
        o.capacity = trech::ml::learnerCapacity(o.budget, featureNames.size(), targetNames.size());
        o.frozen = frozen;
        if (options.is_object()) {
          o.minElements = options.value("min_elements", o.minElements);
          o.maxDepth = options.value("max_depth", o.maxDepth);
          o.forgetting = options.value("forgetting", o.forgetting);
          o.ridge = options.value("ridge", o.ridge);
          o.exactLaw = options.value("exact_law", o.exactLaw);
          o.splitPenalty = options.value("split_penalty", o.splitPenalty);
          o.minGain = options.value("min_gain", o.minGain);
          o.minSupportCalls = options.value("min_support_calls", o.minSupportCalls);
          o.refineEvery = options.value("refine_every", o.refineEvery);
          o.mergeCooldown = options.value("merge_cooldown", o.mergeCooldown);
          o.tendencyDecay = options.value("tendency_decay", o.tendencyDecay);
          o.driftZ = options.value("drift_z", o.driftZ);
          o.tendencyPredictor = options.value("tendency_predictor", o.tendencyPredictor);
          o.seed = options.value("seed", o.seed);
          if (options.contains("capacity")) {
            const auto& c = options.at("capacity");
            o.capacity.maxDomains = c.value("max_domains", o.capacity.maxDomains);
            o.capacity.bufferRows = c.value("buffer_rows", o.capacity.bufferRows);
            o.capacity.splitCandidates = c.value("split_candidates", o.capacity.splitCandidates);
            o.capacity.basisDegree = c.value("basis_degree", o.capacity.basisDegree);
            o.capacity.residualHidden = c.value("residual_hidden", o.capacity.residualHidden);
            o.capacity.residualSteps = c.value("residual_steps", o.capacity.residualSteps);
          }
        }
        learner = std::make_unique<trech::ml::DomainLearner>(std::move(o));
      }
    }
  } catch (const std::exception& e) {
    state->domainLearners.erase(name);
    return JS_ThrowRangeError(ctx, "ctx.learnDomains %s: %s", name.c_str(), e.what());
  }
  const auto& o = learner->options();
  if (featureNames != o.features || (!targetNames.empty() && targetNames != o.targets)) {
    return JS_ThrowTypeError(ctx, "ctx.learnDomains %s: features/targets differ from the learner's", name.c_str());
  }
  JSValue timeVal = JS_GetPropertyStr(ctx, spec, "time");
  double time = 0.0;
  const bool hasTime = JS_IsNumber(timeVal) && JS_ToFloat64(ctx, &time, timeVal) == 0;
  JS_FreeValue(ctx, timeVal);
  JSValue reportVal = JS_GetPropertyStr(ctx, spec, "report");
  const char* rawReport = JS_IsString(reportVal) ? JS_ToCString(ctx, reportVal) : nullptr;
  const std::string report = rawReport ? rawReport : "summary";
  if (rawReport) JS_FreeCString(ctx, rawReport);
  JS_FreeValue(ctx, reportVal);
  if (report != "summary" && report != "full") {
    return JS_ThrowRangeError(ctx, "ctx.learnDomains report must be summary or full");
  }
  // Per-domain tendencies: "significant" (default: population, error and
  // significant trends) keeps per-call reports small; "all" returns every series.
  JSValue tendencyVal = JS_GetPropertyStr(ctx, spec, "tendencies");
  const char* rawTendency = JS_IsString(tendencyVal) ? JS_ToCString(ctx, tendencyVal) : nullptr;
  const std::string tendencyMode = rawTendency ? rawTendency : (report == "full" ? "all" : "significant");
  if (rawTendency) JS_FreeCString(ctx, rawTendency);
  JS_FreeValue(ctx, tendencyVal);
  if (tendencyMode != "significant" && tendencyMode != "all") {
    return JS_ThrowRangeError(ctx, "ctx.learnDomains tendencies must be significant or all");
  }

  // Per-call trust gate: `withhold_extrapolated: true` publishes no prediction for a row the
  // learner flags as extrapolating, so a caller that applies predictions keeps its own law there.
  JSValue withholdVal = JS_GetPropertyStr(ctx, spec, "withhold_extrapolated");
  const bool withhold = !JS_IsUndefined(withholdVal) && JS_ToBool(ctx, withholdVal) > 0;
  JS_FreeValue(ctx, withholdVal);

  trech::ml::DomainLearnerResult result;
  try {
    batch.time = hasTime ? time : static_cast<double>(learner->calls() + 1);
    result = learner->update(batch);
  } catch (const std::exception& e) {
    return JS_ThrowInternalError(ctx, "ctx.learnDomains %s failed: %s", name.c_str(), e.what());
  }
  const std::size_t t = o.targets.size();
  if (withhold) trech::ml::withholdExtrapolated(result, t);
  nlohmann::json out = {{"name", name}, {"call", result.call}, {"time", batch.time},
                        {"frozen", o.frozen}, {"features", o.features}, {"targets", o.targets},
                        {"elementDomains", result.elementDomains},
                        {"predictionDomains", result.predictionDomains},
                        {"scored", result.scored}, {"extrapolated", result.extrapolatedCount},
                        {"seconds", result.seconds}};
  if (withhold) out["withheld"] = result.withheldCount;
  nlohmann::json predictions = nlohmann::json::object(), stds = nlohmann::json::object();
  nlohmann::json routed = nlohmann::json::object(), pooled = nlohmann::json::object();
  nlohmann::json coverage = nlohmann::json::object(), meanError = nlohmann::json::object();
  for (std::size_t k = 0; k < t; ++k) {
    std::vector<double> column(batch.count), sd(batch.count);
    for (std::size_t i = 0; i < batch.count; ++i) {
      column[i] = result.predictions[i * t + k];
      sd[i] = result.predictionStd[i * t + k];
    }
    predictions[o.targets[k]] = column;
    stds[o.targets[k]] = sd;
    routed[o.targets[k]] = result.routedRmse[k];
    pooled[o.targets[k]] = result.pooledRmse[k];
    coverage[o.targets[k]] = result.intervalCoverage[k];
    meanError[o.targets[k]] = result.routedMeanError[k];
  }
  out["predictions"] = predictions;
  out["predictionStd"] = stds;
  out["metrics"] = {{"routed_rmse", routed}, {"pooled_rmse", pooled}, {"interval_coverage", coverage},
                    {"routed_mean_error", meanError}};
  nlohmann::json domains = nlohmann::json::array();
  for (const auto& dsum : result.domains) {
    nlohmann::json tendencies = nlohmann::json::object();
    for (const auto& e : dsum.tendencies) {
      if (tendencyMode == "all" || e.significant || e.series == "elements" || e.series == "error") {
        tendencies[e.series] = tendencyJson(e);
      }
    }
    domains.push_back({{"id", dsum.id}, {"predecessors", dsum.predecessors}, {"born", dsum.bornCall},
                       {"depth", dsum.depth}, {"elements", dsum.elements}, {"buffer_rows", dsum.bufferRows},
                       {"effective_rows", dsum.effectiveRows}, {"model", dsum.model},
                       {"feature_min", dsum.featureMin}, {"feature_max", dsum.featureMax},
                       {"value_at_mean", dsum.valueAtMean}, {"sensitivity", dsum.sensitivity},
                       {"error_rmse", dsum.errorRmse}, {"residual_std", dsum.residualStd},
                       {"extinction_eta", dsum.extinctionEta}, {"tendencies", tendencies}});
  }
  out["domains"] = domains;
  nlohmann::json events = nlohmann::json::array();
  for (const auto& e : result.events) {
    events.push_back({{"type", e.type}, {"domain", e.domain}, {"related", e.related}, {"detail", e.detail}});
  }
  out["events"] = events;
  nlohmann::json tendencies = nlohmann::json::object();
  for (const auto& e : result.tendencies) tendencies[e.series] = tendencyJson(e);
  out["tendencies"] = tendencies;
  out["capacity"] = o.capacity.toJson();
  out["budget"] = o.budget.toJson();
  if (report == "full") {
    JSValue rowsVal = JS_GetPropertyStr(ctx, spec, "export_rows");
    const bool rows = JS_ToBool(ctx, rowsVal) > 0;
    JS_FreeValue(ctx, rowsVal);
    out["state"] = learner->exportState(rows);
  }
  const std::string text = out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
  return JS_ParseJSON(ctx, text.c_str(), text.size(), "<learnDomains>");
}

static JSValue jsHookEvolve(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                            JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) {
    return JS_EXCEPTION;
  }
  // Strict mode disables learned inference (determinism invariant).
  if (normalizeDeterminismMode(state->activeHookContext.determinismMode) !=
      "predictive") {
    return JS_NULL;
  }
  if (argc < 1 || !JS_IsObject(argv[0])) {
    return JS_ThrowTypeError(ctx, "ctx.evolve(spec) requires a spec object");
  }
  JSValueConst spec = argv[0];

  trech::ml::EvolutionRequest request;

  JSValue dtVal = JS_GetPropertyStr(ctx, spec, "dt");
  if (JS_ToFloat64(ctx, &request.dt, dtVal) != 0) {
    request.dt = 0.0;
  }
  JS_FreeValue(ctx, dtVal);

  // ---- declared fields: "name" or { name, min, max } ----------------------
  JSValue fieldsVal = JS_GetPropertyStr(ctx, spec, "fields");
  const long long fieldCountRaw = numericSeriesLength(ctx, fieldsVal);
  if (fieldCountRaw <= 0) {
    JS_FreeValue(ctx, fieldsVal);
    return JS_ThrowTypeError(ctx, "ctx.evolve spec.fields must be a non-empty array");
  }
  for (long long i = 0; i < fieldCountRaw; ++i) {
    JSValue entry = JS_GetPropertyUint32(ctx, fieldsVal, static_cast<uint32_t>(i));
    trech::ml::EvolutionField field;
    if (JS_IsString(entry)) {
      const char* raw = JS_ToCString(ctx, entry);
      if (raw) {
        field.name = raw;
        JS_FreeCString(ctx, raw);
      }
    } else if (JS_IsObject(entry)) {
      JSValue nameVal = JS_GetPropertyStr(ctx, entry, "name");
      const char* raw = JS_ToCString(ctx, nameVal);
      if (raw) {
        field.name = raw;
        JS_FreeCString(ctx, raw);
      }
      JS_FreeValue(ctx, nameVal);
      JSValue minVal = JS_GetPropertyStr(ctx, entry, "min");
      double bound = 0.0;
      if (!JS_IsUndefined(minVal) && JS_ToFloat64(ctx, &bound, minVal) == 0) {
        field.minValue = bound;
      }
      JS_FreeValue(ctx, minVal);
      JSValue maxVal = JS_GetPropertyStr(ctx, entry, "max");
      if (!JS_IsUndefined(maxVal) && JS_ToFloat64(ctx, &bound, maxVal) == 0) {
        field.maxValue = bound;
      }
      JS_FreeValue(ctx, maxVal);
    }
    JS_FreeValue(ctx, entry);
    if (field.name.empty()) {
      JS_FreeValue(ctx, fieldsVal);
      return JS_ThrowTypeError(ctx, "ctx.evolve spec.fields entries need a name");
    }
    if (!trech::ml::boundsOrdered(field.minValue, field.maxValue)) {
      JS_FreeValue(ctx, fieldsVal);
      return JS_ThrowRangeError(ctx,
                                "ctx.evolve field \"%s\" needs min <= max (got min %g, max %g)",
                                field.name.c_str(), field.minValue, field.maxValue);
    }
    request.fields.push_back(std::move(field));
  }
  JS_FreeValue(ctx, fieldsVal);
  const std::size_t fieldCount = request.fields.size();

  // ---- per-element state arrays (mutated in place) ------------------------
  JSValue stateObj = JS_GetPropertyStr(ctx, spec, "state");
  if (!JS_IsObject(stateObj)) {
    JS_FreeValue(ctx, stateObj);
    return JS_ThrowTypeError(ctx, "ctx.evolve spec.state must be an object of arrays");
  }
  std::vector<JSValue> stateArrays(fieldCount, JS_UNDEFINED);
  auto releaseStateArrays = [&]() {
    for (JSValue& v : stateArrays) {
      JS_FreeValue(ctx, v);
    }
    JS_FreeValue(ctx, stateObj);
  };
  long long elementCount = -1;
  for (std::size_t f = 0; f < fieldCount; ++f) {
    stateArrays[f] = JS_GetPropertyStr(ctx, stateObj, request.fields[f].name.c_str());
    const long long len = numericSeriesLength(ctx, stateArrays[f]);
    if (len < 0) {
      const std::string name = request.fields[f].name;
      releaseStateArrays();
      return JS_ThrowTypeError(ctx, "ctx.evolve spec.state.%s must be an array",
                               name.c_str());
    }
    if (elementCount < 0) {
      elementCount = len;
    } else if (len != elementCount) {
      const std::string name = request.fields[f].name;
      releaseStateArrays();
      return JS_ThrowTypeError(
          ctx, "ctx.evolve spec.state.%s length %lld != %lld (every field must "
               "cover the same elements)",
          name.c_str(), len, elementCount);
    }
  }
  bool reportEmpty = false;
  JSValue reportFlag = readReportEmptyPopulation(ctx, spec, &reportEmpty);
  if (JS_IsException(reportFlag)) {
    releaseStateArrays();
    return reportFlag;
  }
  if (elementCount < 0 || (elementCount == 0 && !reportEmpty)) {
    releaseStateArrays();
    return JS_NULL;  // no elements: nothing to evolve, and nothing to report
  }
  request.elementCount = static_cast<std::size_t>(elementCount);
  request.state.assign(request.elementCount * fieldCount, 0.0);
  for (std::size_t f = 0; f < fieldCount; ++f) {
    if (!readNumericSeries(ctx, stateArrays[f], request.elementCount, f,
                           fieldCount, &request.state)) {
      const std::string name = request.fields[f].name;
      releaseStateArrays();
      return JS_ThrowTypeError(ctx, "ctx.evolve spec.state.%s is not numeric",
                               name.c_str());
    }
  }

  // ---- read-only per-element aux facts ------------------------------------
  JSValue auxObj = JS_GetPropertyStr(ctx, spec, "aux");
  if (JS_IsObject(auxObj)) {
    JSPropertyEnum* props = nullptr;
    uint32_t propCount = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &propCount, auxObj,
                               JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
      for (uint32_t i = 0; i < propCount; ++i) {
        JSValue key = JS_AtomToString(ctx, props[i].atom);
        const char* keyRaw = JS_ToCString(ctx, key);
        JSValue val = JS_GetProperty(ctx, auxObj, props[i].atom);
        if (keyRaw && numericSeriesLength(ctx, val) >=
                          static_cast<long long>(request.elementCount)) {
          request.auxNames.push_back(keyRaw);
        }
        JS_FreeValue(ctx, val);
        if (keyRaw) {
          JS_FreeCString(ctx, keyRaw);
        }
        JS_FreeValue(ctx, key);
        JS_FreeAtom(ctx, props[i].atom);
      }
      js_free(ctx, props);
    }
    // Deterministic aux ordering regardless of property-enumeration order.
    std::sort(request.auxNames.begin(), request.auxNames.end());
    const std::size_t auxCount = request.auxNames.size();
    request.aux.assign(request.elementCount * auxCount, 0.0);
    for (std::size_t a = 0; a < auxCount; ++a) {
      JSValue arr = JS_GetPropertyStr(ctx, auxObj, request.auxNames[a].c_str());
      readNumericSeries(ctx, arr, request.elementCount, a, auxCount, &request.aux);
      JS_FreeValue(ctx, arr);
    }
  }
  JS_FreeValue(ctx, auxObj);

  // ---- run-constant shared context: ambient Geant4 base, then overrides ----
  request.shared = buildAmbientGeant4Seed(state);
  JSValue contextObj = JS_GetPropertyStr(ctx, spec, "context");
  collectNumericProperties(ctx, contextObj, &request.shared);
  JS_FreeValue(ctx, contextObj);

  // ---- per-element material kinds (dynamic, in-scenario operator level) ----
  // `element_kind` may be a single string (one population) OR an array of
  // per-element kinds. The array form is what lets ONE call advance several
  // materials: each kind selects its own operator from its own context, so the
  // inference level is not fixed for the run -- a wax parcel and a carrier cell
  // in the same state arrays are advanced by different trained operators, and a
  // material that selects nothing is left untouched rather than being pushed
  // through someone else's law.
  std::vector<std::string> requestedKinds;
  if (readElementKinds(ctx, spec, request.elementCount,
                       &request.elementKindNames, &request.elementKindIndex)) {
    requestedKinds = request.elementKindNames;
  }

  // ---- stage selection: explicit override or contextual role match --------
  OperatorSelection selection = selectOperatorModels(
      ctx, spec, state, request.shared, requestedKinds, /*allowDomainRouting=*/true);
  if (!selection.groupByError.empty()) {
    releaseStateArrays();
    return JS_ThrowTypeError(ctx, "ctx.evolve %s", selection.groupByError.c_str());
  }
  request.routeByDomain = selection.routeByDomain;
  {
    JSValue reportRates = JS_GetPropertyStr(ctx, spec, "report_rates");
    request.reportRates = JS_ToBool(ctx, reportRates) > 0;
    JS_FreeValue(ctx, reportRates);
  }
  // Rival arbitration (routing only): optional `reference_rates` {field: [d_f/dt per element]}
  // is evidence; the engine chooses among overlapping rivals (RivalArbitration.hpp).
  trech::ml::RivalArbitration::Call rivalCall;
  nlohmann::json rivalReports = nlohmann::json::array();
  bool reportArbitration = false;
  {
    JSValue ref = JS_GetPropertyStr(ctx, spec, "reference_rates");
    if (!JS_IsUndefined(ref) && !JS_IsNull(ref)) {
      nlohmann::json j;
      try { j = nlohmann::json::parse(jsonStringifyValue(ctx, ref)); } catch (const std::exception&) { j = nullptr; }
      JS_FreeValue(ctx, ref);
      if (!j.is_object()) {
        releaseStateArrays();
        return JS_ThrowTypeError(ctx, "ctx.evolve reference_rates must be {field: [rate per element]}");
      }
      rivalCall.reference.assign(request.elementCount * fieldCount, std::numeric_limits<double>::quiet_NaN());
      for (auto& [name, column] : j.items()) {
        std::size_t f = 0;
        while (f < fieldCount && request.fields[f].name != name) ++f;
        if (f == fieldCount || !column.is_array() || column.size() != request.elementCount) {
          releaseStateArrays();
          return JS_ThrowTypeError(ctx, "ctx.evolve reference_rates.%s must be a declared field with one rate per element", name.c_str());
        }
        for (std::size_t e = 0; e < request.elementCount; ++e)
          if (column[e].is_number()) rivalCall.reference[e * fieldCount + f] = column[e].get<double>();
      }
    } else {
      JS_FreeValue(ctx, ref);
    }
    JSValue rep = JS_GetPropertyStr(ctx, spec, "report_arbitration");
    reportArbitration = JS_ToBool(ctx, rep) > 0;
    JS_FreeValue(ctx, rep);
    // `record_arbitration`: each set's report carries the batch its arbiter saw and its choice.
    JSValue rec = JS_GetPropertyStr(ctx, spec, "record_arbitration");
    rivalCall.record = JS_ToBool(ctx, rec) > 0;
    JS_FreeValue(ctx, rec);
  }
  if (request.routeByDomain && (!rivalCall.reference.empty() || !state->rivalArbitration.empty())) {
    for (const auto& field : request.fields) rivalCall.fieldNames.push_back(field.name);
    rivalCall.featureNames = rivalCall.fieldNames;
    rivalCall.featureNames.insert(rivalCall.featureNames.end(), request.auxNames.begin(), request.auxNames.end());
    const std::size_t A = request.auxNames.size();
    rivalCall.features.reserve(request.elementCount * (fieldCount + A));
    for (std::size_t e = 0; e < request.elementCount; ++e) {
      for (std::size_t f = 0; f < fieldCount; ++f) rivalCall.features.push_back(request.state[e * fieldCount + f]);
      for (std::size_t a = 0; a < A; ++a) rivalCall.features.push_back(request.aux[e * A + a]);
    }
    rivalCall.seed = state->activeHookContext.seed;
    request.arbitrateRivals = [&](std::vector<trech::ml::RivalCandidates>& sets) {
      rivalReports = state->rivalArbitration.arbitrate(sets, rivalCall);
    };
  }
  for (OperatorSelectionGroup& group : selection.groups) {
    std::size_t index = 0;
    while (index < request.elementKindNames.size() &&
           request.elementKindNames[index] != group.elementKind) {
      ++index;
    }
    if (index < request.elementKindNames.size()) {
      for (std::size_t e = 0; e < request.elementKindIndex.size(); ++e) {
        if (request.elementKindIndex[e] == index) {
          ++group.elementCount;
        }
      }
    } else {
      group.elementCount = request.elementCount;  // single-population call
    }
  }

  JSValue selectionGate = checkCompleteOperatorSelection(ctx, spec, selection);
  if (!JS_IsUndefined(selectionGate)) {
    releaseStateArrays();
    return selectionGate;
  }
  if (request.elementCount == 0) {
    releaseStateArrays();
    return emptyPopulationResult(ctx, selection);  // opted in above
  }

  trech::ml::StateEvolution op;
  for (std::size_t g = 0; g < selection.groups.size(); ++g) {
    const OperatorSelectionGroup& group = selection.groups[g];
    // Bind each group's stages to its own element kind (or to every element for
    // the single-population form).
    std::size_t kindIndex = trech::ml::kAnyElementKind;
    if (!request.elementKindNames.empty()) {
      for (std::size_t i = 0; i < request.elementKindNames.size(); ++i) {
        if (request.elementKindNames[i] == group.elementKind) {
          kindIndex = i;
          break;
        }
      }
    }
    for (const auto& [name, model] : state->models) {
      if (group.selected.find(name) == group.selected.end()) {
        continue;
      }
      const auto scaleIt = state->modelScales.find(name);
      const std::string scaleName =
          scaleIt != state->modelScales.end() ? scaleIt->second : std::string("");
      op.addStage(name, trech::ml::parseDimensionScale(scaleName), model.get(),
                  kindIndex);
    }
  }

  const trech::ml::EvolutionResult run = op.evolve(request);

  // ---- write the evolved state back into the caller's own arrays ----------
  if (run.ran) {
    for (std::size_t f = 0; f < fieldCount; ++f) {
      for (std::size_t e = 0; e < request.elementCount; ++e) {
        JS_SetPropertyUint32(
            ctx, stateArrays[f], static_cast<uint32_t>(e),
            JS_NewFloat64(ctx, run.state[e * fieldCount + f]));
      }
    }
  }
  releaseStateArrays();

  // Every model evaluation is one inference, so a batched operator cannot hide
  // N predictions behind a single call (same accounting as ctx.predict).
  state->callPredictCount += run.inferenceCount;
  state->totalPredictCount += run.inferenceCount;
  state->callOutOfDomainCount += run.outOfDomainInferenceCount;
  state->totalOutOfDomainCount += run.outOfDomainInferenceCount;
  countNonFiniteSteps(*state, "ctx.evolve", run.nonFiniteSteps);
  state->callStarvedCount += run.starvedInferenceCount;
  state->callScaleMismatchCount += run.scaleMismatchedInferenceCount;

  JSValue result = JS_NewObject(ctx);
  if (request.reportRates) {
    // { field: [rate | null per element] }, before integration and bounds.
    JSValue rates = JS_NewObject(ctx);
    for (std::size_t f = 0; f < fieldCount; ++f) {
      JSValue column = JS_NewArray(ctx);
      for (std::size_t e = 0; e < request.elementCount; ++e) {
        const double value = run.rates.empty() ? std::numeric_limits<double>::quiet_NaN()
                                               : run.rates[e * fieldCount + f];
        JS_SetPropertyUint32(ctx, column, static_cast<uint32_t>(e),
                             std::isfinite(value) ? JS_NewFloat64(ctx, value) : JS_NULL);
      }
      JS_SetPropertyStr(ctx, rates, request.fields[f].name.c_str(), column);
    }
    JS_SetPropertyStr(ctx, result, "rates", rates);
  }
  JS_SetPropertyStr(ctx, result, "ran", JS_NewBool(ctx, run.ran));
  JS_SetPropertyStr(ctx, result, "stagesRun", JS_NewInt32(ctx, run.stagesRun));
  JS_SetPropertyStr(ctx, result, "stagesExtrapolating",
                    JS_NewInt32(ctx, run.stagesExtrapolating));
  JS_SetPropertyStr(ctx, result, "stagesScaleMismatched",
                    JS_NewInt32(ctx, run.stagesScaleMismatched));
  JS_SetPropertyStr(ctx, result, "stagesStarved",
                    JS_NewInt32(ctx, run.stagesStarved));
  JS_SetPropertyStr(ctx, result, "elementsEvolved",
                    JS_NewInt64(ctx, static_cast<std::int64_t>(run.elementsEvolved)));
  JS_SetPropertyStr(ctx, result, "nonFiniteSteps",
                    JS_NewInt64(ctx, static_cast<std::int64_t>(run.nonFiniteSteps)));
  JS_SetPropertyStr(ctx, result, "inferenceCount",
                    JS_NewInt64(ctx, static_cast<std::int64_t>(run.inferenceCount)));
  JS_SetPropertyStr(
      ctx, result, "outOfDomainInferences",
      JS_NewInt64(ctx, static_cast<std::int64_t>(run.outOfDomainInferenceCount)));
  std::vector<std::string> sharedKeys;
  sharedKeys.reserve(request.shared.size());
  for (const auto& [key, value] : request.shared) {
    (void)value;
    sharedKeys.push_back(key);
  }
  std::sort(sharedKeys.begin(), sharedKeys.end());
  JS_SetPropertyStr(ctx, result, "sharedKeys", newStringArray(ctx, sharedKeys));
  JS_SetPropertyStr(ctx, result, "auxKeys",
                    newStringArray(ctx, request.auxNames));
  JS_SetPropertyStr(ctx, result, "selection",
                    operatorSelectionToJs(ctx, selection));
  if (run.routing.active) {
    JS_SetPropertyStr(ctx, result, "routing", domainRoutingToJs(ctx, run.routing));
  }
  if (!rivalReports.empty() || reportArbitration) {
    nlohmann::json out = {{"sets", rivalReports}};
    if (reportArbitration) out["summary"] = state->rivalArbitration.summary();
    const std::string text = out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    JS_SetPropertyStr(ctx, result, "rival_arbitration", JS_ParseJSON(ctx, text.c_str(), text.size(), "<rival_arbitration>"));
  }

  JSValue trace = JS_NewArray(ctx);
  uint32_t ti = 0;
  for (const auto& stage : run.stages) {
    JSValue s = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, s, "model", JS_NewString(ctx, stage.model.c_str()));
    JS_SetPropertyStr(ctx, s, "scale",
                      JS_NewString(ctx, trech::ml::dimensionScaleName(stage.scale)));
    JS_SetPropertyStr(ctx, s, "ran", JS_NewBool(ctx, stage.ran));
    JS_SetPropertyStr(ctx, s, "missingInputs",
                      newStringArray(ctx, stage.missingInputs));
    JS_SetPropertyStr(ctx, s, "integratedFields",
                      newStringArray(ctx, stage.integratedFields));
    JS_SetPropertyStr(ctx, s, "assignedFields",
                      newStringArray(ctx, stage.assignedFields));
    JS_SetPropertyStr(ctx, s, "intermediateOutputs",
                      newStringArray(ctx, stage.intermediateOutputs));
    JS_SetPropertyStr(ctx, s, "unappliedFieldOutputs",
                      newStringArray(ctx, stage.unappliedFieldOutputs));
    // Which material population this stage was bound to, and how many of its
    // elements it actually evaluated (a multi-material call runs each kind's
    // own operator over its own elements).
    JS_SetPropertyStr(ctx, s, "elementKind",
                      JS_NewString(ctx, stage.elementKind.c_str()));
    JS_SetPropertyStr(
        ctx, s, "elementsMatched",
        JS_NewInt64(ctx, static_cast<std::int64_t>(stage.elementsMatched)));
    // Per-element trust profile, aggregated: how many elements this stage
    // predicted out of its trained domain, and how far the worst one sat past
    // the hull edge (training-sigma units).
    JS_SetPropertyStr(ctx, s, "domainMeasured",
                      JS_NewBool(ctx, stage.domainMeasured));
    JS_SetPropertyStr(
        ctx, s, "elementsOutOfDomain",
        JS_NewInt64(ctx, static_cast<std::int64_t>(stage.elementsOutOfDomain)));
    JS_SetPropertyStr(
        ctx, s, "elementsStarved",
        JS_NewInt64(ctx, static_cast<std::int64_t>(stage.elementsStarved)));
    JS_SetPropertyStr(
        ctx, s, "elementsJointStarved",
        JS_NewInt64(ctx, static_cast<std::int64_t>(stage.elementsJointStarved)));
    JS_SetPropertyStr(ctx, s, "maxJointDistance",
                      stage.jointMeasured
                          ? JS_NewFloat64(ctx, stage.maxJointDistance)
                          : JS_NULL);
    JS_SetPropertyStr(ctx, s, "maxExtrapolation",
                      JS_NewFloat64(ctx, stage.maxExtrapolation));
    JS_SetPropertyStr(ctx, s, "maxStandardizedDeviation",
                      JS_NewFloat64(ctx, stage.maxStandardizedDeviation));
    JS_SetPropertyStr(ctx, s, "outOfDomainInputs",
                      newStringArray(ctx, stage.outOfDomainInputs));
    JS_SetPropertyStr(ctx, s, "starvedInputs",
                      newStringArray(ctx, stage.starvedInputs));
    setStageTrainingProperties(ctx, s, stage);
    JS_SetPropertyUint32(ctx, trace, ti++, s);
  }
  JS_SetPropertyStr(ctx, result, "trace", trace);
  return result;
}

// --- ctx.lift: recursive group lifting (elements -> groups -> observer) ------
//
// ctx.lift(spec) -> { levelsRun, inferenceCount, levels: [...], top } | null
//
// ctx.cascade lifts one context vector band by band; ctx.lift lifts a
// POPULATION. Each level partitions the current elements into groups and runs
// a trained set model (a v3 model carrying `group_lift`) over every group's
// members; the groups become the next level's elements. See
// include/trech/ml/GroupHierarchy.hpp for the full contract.
//
//   ctx.lift({
//     features:  { edep_mev: Float64Array, ... },  // per base element
//     positions: { x, y, z },                      // optional (cell grouping, rel_*)
//     weight:    Float64Array,                     // optional, default 1
//     context:   { ... },                          // over the ambient Geant4 seed
//     origin:    [0, 0, 0],                        // lattice origin
//     levels: [                                    // optional explicit plan
//       { model: "cluster_lift", groups: Int32Array /* explicit ids */ },
//       { model: "parcel_lift", cell_size: 4.0 },
//       { model: "observer_lift", all: true, length: 16.0 }
//     ],
//     element_kind: "..."   // auto plan filter (models with that kind or none)
//   })
//
// Without `levels` the engine plans the hierarchy itself: every declared
// model with operator_role "group_lift" in ascending scale order (name breaks
// ties), each grouped by its own carried `group_lift.cell_size` (or one group
// of everything when it carries none). Strict mode returns null; every group
// evaluation counts as one inference.
static JSValue jsHookLift(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                          JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) {
    return JS_EXCEPTION;
  }
  if (normalizeDeterminismMode(state->activeHookContext.determinismMode) !=
      "predictive") {
    return JS_NULL;
  }
  if (argc < 1 || !JS_IsObject(argv[0])) {
    return JS_ThrowTypeError(ctx, "ctx.lift(spec) requires a spec object");
  }
  JSValueConst spec = argv[0];
  trech::ml::GroupLiftInput input;

  // ---- base element features (sorted names for determinism) ----------------
  JSValue featuresObj = JS_GetPropertyStr(ctx, spec, "features");
  if (!JS_IsObject(featuresObj)) {
    JS_FreeValue(ctx, featuresObj);
    return JS_ThrowTypeError(ctx, "ctx.lift spec.features must be an object of arrays");
  }
  {
    JSPropertyEnum* props = nullptr;
    uint32_t propCount = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &propCount, featuresObj,
                               JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
      for (uint32_t i = 0; i < propCount; ++i) {
        const char* keyRaw = JS_AtomToCString(ctx, props[i].atom);
        if (keyRaw) {
          input.featureNames.push_back(keyRaw);
          JS_FreeCString(ctx, keyRaw);
        }
        JS_FreeAtom(ctx, props[i].atom);
      }
      js_free(ctx, props);
    }
  }
  std::sort(input.featureNames.begin(), input.featureNames.end());
  long long count = -1;
  for (const std::string& name : input.featureNames) {
    JSValue arr = JS_GetPropertyStr(ctx, featuresObj, name.c_str());
    const long long length = numericSeriesLength(ctx, arr);
    JS_FreeValue(ctx, arr);
    if (length < 0 || (count >= 0 && length != count)) {
      JS_FreeValue(ctx, featuresObj);
      return JS_ThrowTypeError(ctx, "ctx.lift spec.features.%s must be an array of the "
                                    "same length as every other feature", name.c_str());
    }
    count = length;
  }
  JSValue positionsObj = JS_GetPropertyStr(ctx, spec, "positions");
  const bool hasPositions = JS_IsObject(positionsObj);
  if (hasPositions) {
    JSValue xs = JS_GetPropertyStr(ctx, positionsObj, "x");
    const long long length = numericSeriesLength(ctx, xs);
    JS_FreeValue(ctx, xs);
    if (length < 0 || (count >= 0 && length != count)) {
      JS_FreeValue(ctx, featuresObj);
      JS_FreeValue(ctx, positionsObj);
      return JS_ThrowTypeError(ctx, "ctx.lift spec.positions.x must match the element count");
    }
    count = length;
  }
  if (count < 0) {
    JS_FreeValue(ctx, featuresObj);
    JS_FreeValue(ctx, positionsObj);
    return JS_ThrowTypeError(ctx, "ctx.lift needs spec.features arrays or spec.positions");
  }
  input.count = static_cast<std::size_t>(count);
  const std::size_t nFeat = input.featureNames.size();
  input.features.assign(input.count * nFeat, 0.0);
  for (std::size_t f = 0; f < nFeat; ++f) {
    JSValue arr = JS_GetPropertyStr(ctx, featuresObj, input.featureNames[f].c_str());
    const bool ok = readNumericSeries(ctx, arr, input.count, f, nFeat, &input.features);
    JS_FreeValue(ctx, arr);
    if (!ok) {
      JS_FreeValue(ctx, featuresObj);
      JS_FreeValue(ctx, positionsObj);
      return JS_ThrowTypeError(ctx, "ctx.lift spec.features.%s is not numeric",
                               input.featureNames[f].c_str());
    }
  }
  JS_FreeValue(ctx, featuresObj);
  if (hasPositions) {
    input.hasPositions = true;
    input.positions.assign(input.count * 3, 0.0);
    const char* axes[3] = {"x", "y", "z"};
    for (int a = 0; a < 3; ++a) {
      JSValue arr = JS_GetPropertyStr(ctx, positionsObj, axes[a]);
      const bool present = !JS_IsUndefined(arr);
      const bool ok = !present || readNumericSeries(ctx, arr, input.count,
                                                    static_cast<std::size_t>(a), 3,
                                                    &input.positions);
      JS_FreeValue(ctx, arr);
      if (!ok) {
        JS_FreeValue(ctx, positionsObj);
        return JS_ThrowTypeError(ctx, "ctx.lift spec.positions.%s must be numeric", axes[a]);
      }
    }
  }
  JS_FreeValue(ctx, positionsObj);
  JSValue weightVal = JS_GetPropertyStr(ctx, spec, "weight");
  if (!JS_IsUndefined(weightVal)) {
    input.weights.assign(input.count, 1.0);
    if (!readNumericSeries(ctx, weightVal, input.count, 0, 1, &input.weights)) {
      JS_FreeValue(ctx, weightVal);
      return JS_ThrowTypeError(ctx, "ctx.lift spec.weight must be a numeric array");
    }
    for (std::size_t i = 0; i < input.count; ++i) {
      if (!(std::isfinite(input.weights[i]) && input.weights[i] > 0.0)) {
        JS_FreeValue(ctx, weightVal);
        return JS_ThrowRangeError(ctx, "ctx.lift spec.weight[%zu] must be finite and positive "
                                       "(the number of base elements it stands for)", i);
      }
    }
  }
  JS_FreeValue(ctx, weightVal);
  JSValue originVal = JS_GetPropertyStr(ctx, spec, "origin");
  if (numericSeriesLength(ctx, originVal) >= 3) {
    std::vector<double> origin(3, 0.0);
    readNumericSeries(ctx, originVal, 3, 0, 1, &origin);
    input.origin = {origin[0], origin[1], origin[2]};
  }
  JS_FreeValue(ctx, originVal);

  input.context = buildAmbientGeant4Seed(state);
  JSValue contextObj = JS_GetPropertyStr(ctx, spec, "context");
  collectNumericProperties(ctx, contextObj, &input.context);
  JS_FreeValue(ctx, contextObj);

  // ---- level plan: explicit, or the engine's own from declared lifts --------
  auto modelScale = [&](const std::string& name) {
    const auto it = state->modelScales.find(name);
    return trech::ml::parseDimensionScale(it != state->modelScales.end() ? it->second : "");
  };
  auto modelPtr = [&](const std::string& name) -> const trech::ml::GenericSurrogate* {
    const auto it = state->models.find(name);
    return it != state->models.end() ? it->second.get() : nullptr;
  };
  std::vector<trech::ml::GroupLevelSpec> levels;
  bool planned = false;
  JSValue levelsVal = JS_GetPropertyStr(ctx, spec, "levels");
  const long long levelCount = numericSeriesLength(ctx, levelsVal);
  if (levelCount >= 0) {
    for (long long i = 0; i < levelCount; ++i) {
      JSValue item = JS_GetPropertyUint32(ctx, levelsVal, static_cast<uint32_t>(i));
      trech::ml::GroupLevelSpec level;
      JSValue modelVal = JS_GetPropertyStr(ctx, item, "model");
      const char* modelRaw = JS_ToCString(ctx, modelVal);
      if (modelRaw) {
        level.name = modelRaw;
        JS_FreeCString(ctx, modelRaw);
      }
      JS_FreeValue(ctx, modelVal);
      level.model = modelPtr(level.name);
      level.scale = modelScale(level.name);
      JSValue cellVal = JS_GetPropertyStr(ctx, item, "cell_size");
      JSValue groupsVal = JS_GetPropertyStr(ctx, item, "groups");
      JSValue allVal = JS_GetPropertyStr(ctx, item, "all");
      JSValue lengthVal = JS_GetPropertyStr(ctx, item, "length");
      double number = 0.0;
      if (!JS_IsUndefined(lengthVal) && JS_ToFloat64(ctx, &number, lengthVal) == 0) {
        level.length = number;
      }
      const long long groupLength = numericSeriesLength(ctx, groupsVal);
      if (groupLength >= 0) {
        level.grouping = trech::ml::GroupLevelSpec::Grouping::kExplicit;
        std::vector<double> ids(static_cast<std::size_t>(groupLength), 0.0);
        readNumericSeries(ctx, groupsVal, ids.size(), 0, 1, &ids);
        for (double id : ids) level.groupIds.push_back(static_cast<long long>(std::llround(id)));
      } else if (!JS_IsUndefined(cellVal) && JS_ToFloat64(ctx, &number, cellVal) == 0) {
        level.grouping = trech::ml::GroupLevelSpec::Grouping::kCell;
        level.cellSize = number;
      } else if (JS_ToBool(ctx, allVal) > 0) {
        level.grouping = trech::ml::GroupLevelSpec::Grouping::kAll;
      } else if (level.model && level.model->loaded() &&
                 level.model->groupLift().cellSize > 0.0) {
        level.grouping = trech::ml::GroupLevelSpec::Grouping::kCell;
        level.cellSize = level.model->groupLift().cellSize;
      }
      JS_FreeValue(ctx, cellVal);
      JS_FreeValue(ctx, groupsVal);
      JS_FreeValue(ctx, allVal);
      JS_FreeValue(ctx, lengthVal);
      JS_FreeValue(ctx, item);
      levels.push_back(std::move(level));
    }
  } else {
    planned = true;
    const std::string kind = optionalStringProperty(ctx, spec, "element_kind", "elementKind");
    std::vector<std::pair<int, std::string>> order;
    for (const auto& [name, metadata] : state->modelOperatorMetadata) {
      if (metadata.role != "group_lift") continue;
      if (!kind.empty() && !metadata.elementKind.empty() && metadata.elementKind != kind) continue;
      order.emplace_back(static_cast<int>(modelScale(name)), name);
    }
    std::sort(order.begin(), order.end());
    for (const auto& [scale, name] : order) {
      trech::ml::GroupLevelSpec level;
      level.name = name;
      level.model = modelPtr(name);
      level.scale = modelScale(name);
      if (level.model && level.model->loaded() && level.model->groupLift().cellSize > 0.0) {
        level.grouping = trech::ml::GroupLevelSpec::Grouping::kCell;
        level.cellSize = level.model->groupLift().cellSize;
      }
      levels.push_back(std::move(level));
    }
  }
  JS_FreeValue(ctx, levelsVal);

  const trech::ml::GroupHierarchyResult run = trech::ml::GroupHierarchy::run(input, levels);
  state->callPredictCount += run.inferenceCount;
  state->totalPredictCount += run.inferenceCount;
  state->callOutOfDomainCount += run.outOfDomainInferences;
  state->totalOutOfDomainCount += run.outOfDomainInferences;
  state->callStarvedCount += run.starvedInferences;
  state->callScaleMismatchCount += run.scaleMismatchedInferences;

  auto numberArray = [&](const std::vector<double>& values, std::size_t stride,
                         std::size_t offset, std::size_t n) {
    JSValue arr = JS_NewArray(ctx);
    for (std::size_t i = 0; i < n; ++i) {
      JS_SetPropertyUint32(ctx, arr, static_cast<uint32_t>(i),
                           JS_NewFloat64(ctx, values[i * stride + offset]));
    }
    return arr;
  };
  auto intArray = [&](const std::vector<long long>& values) {
    JSValue arr = JS_NewArray(ctx);
    for (std::size_t i = 0; i < values.size(); ++i) {
      JS_SetPropertyUint32(ctx, arr, static_cast<uint32_t>(i),
                           JS_NewInt64(ctx, static_cast<std::int64_t>(values[i])));
    }
    return arr;
  };
  auto boolArray = [&](const std::vector<unsigned char>& values) {
    JSValue arr = JS_NewArray(ctx);
    for (std::size_t i = 0; i < values.size(); ++i) {
      JS_SetPropertyUint32(ctx, arr, static_cast<uint32_t>(i), JS_NewBool(ctx, values[i] != 0));
    }
    return arr;
  };
  auto count64 = [&](std::size_t v) { return JS_NewInt64(ctx, static_cast<std::int64_t>(v)); };

  JSValue result = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, result, "planned", JS_NewBool(ctx, planned));
  JS_SetPropertyStr(ctx, result, "elements", count64(input.count));
  JS_SetPropertyStr(ctx, result, "levelsRun", JS_NewInt32(ctx, run.levelsRun));
  JS_SetPropertyStr(ctx, result, "inferenceCount", count64(run.inferenceCount));
  JS_SetPropertyStr(ctx, result, "outOfDomainInferences", count64(run.outOfDomainInferences));
  JS_SetPropertyStr(ctx, result, "starvedInferences", count64(run.starvedInferences));
  JS_SetPropertyStr(ctx, result, "stopReason", JS_NewString(ctx, run.stopReason.c_str()));
  JSValue levelsOut = JS_NewArray(ctx);
  for (std::size_t k = 0; k < run.levels.size(); ++k) {
    const trech::ml::GroupLevelResult& lr = run.levels[k];
    JSValue l = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, l, "model", JS_NewString(ctx, lr.model.c_str()));
    JS_SetPropertyStr(ctx, l, "scale", JS_NewString(ctx, trech::ml::dimensionScaleName(lr.scale)));
    JS_SetPropertyStr(ctx, l, "grouping", JS_NewString(ctx, lr.grouping.c_str()));
    JS_SetPropertyStr(ctx, l, "cellSize", lr.cellSize > 0.0 ? JS_NewFloat64(ctx, lr.cellSize) : JS_NULL);
    JS_SetPropertyStr(ctx, l, "length", lr.length > 0.0 ? JS_NewFloat64(ctx, lr.length) : JS_NULL);
    JS_SetPropertyStr(ctx, l, "ran", JS_NewBool(ctx, lr.ran));
    JS_SetPropertyStr(ctx, l, "skipReason", JS_NewString(ctx, lr.skipReason.c_str()));
    JS_SetPropertyStr(ctx, l, "missingMemberFeatures", newStringArray(ctx, lr.missingMemberFeatures));
    JS_SetPropertyStr(ctx, l, "missingContext", newStringArray(ctx, lr.missingContext));
    JS_SetPropertyStr(ctx, l, "capacity", count64(lr.capacity));
    JS_SetPropertyStr(ctx, l, "maxMembers", count64(lr.maxMembers));
    JS_SetPropertyStr(ctx, l, "groups", count64(lr.groups));
    JS_SetPropertyStr(ctx, l, "evaluated", count64(lr.evaluated));
    JS_SetPropertyStr(ctx, l, "blocked", count64(lr.blocked));
    JS_SetPropertyStr(ctx, l, "overflow", count64(lr.overflow));
    JS_SetPropertyStr(ctx, l, "blockedByMembers", count64(lr.blockedByMembers));
    JS_SetPropertyStr(ctx, l, "outOfDomain", count64(lr.outOfDomain));
    JS_SetPropertyStr(ctx, l, "localOutOfDomain", count64(lr.localOutOfDomain));
    JS_SetPropertyStr(ctx, l, "starved", count64(lr.starved));
    JS_SetPropertyStr(ctx, l, "localStarved", count64(lr.localStarved));
    JS_SetPropertyStr(ctx, l, "domainMeasured", JS_NewBool(ctx, lr.domainMeasured));
    JS_SetPropertyStr(ctx, l, "latentOutputs", JS_NewBool(ctx, lr.latentOutputs));
    JS_SetPropertyStr(ctx, l, "scaleMismatch", JS_NewBool(ctx, lr.scaleMismatch));
    JS_SetPropertyStr(ctx, l, "trainedScale", JS_NewString(ctx, lr.trainedScale.c_str()));
    JS_SetPropertyStr(ctx, l, "holdoutR2", lr.hasHoldout ? JS_NewFloat64(ctx, lr.holdoutR2) : JS_NULL);
    JS_SetPropertyStr(ctx, l, "holdoutSamples",
                      lr.hasHoldout ? JS_NewInt32(ctx, lr.holdoutSamples) : JS_NULL);
    JS_SetPropertyStr(ctx, l, "outputAccuracy", newOutputAccuracyObject(ctx, lr.outputAccuracy));
    JSValue feats = JS_NewObject(ctx);
    for (std::size_t o = 0; o < lr.featureNames.size() && lr.ran; ++o) {
      JS_SetPropertyStr(ctx, feats, lr.featureNames[o].c_str(),
                        numberArray(lr.features, lr.featureNames.size(), o, lr.groups));
    }
    JS_SetPropertyStr(ctx, l, "features", feats);
    if (lr.ran && input.hasPositions) {
      JS_SetPropertyStr(ctx, l, "x", numberArray(lr.positions, 3, 0, lr.groups));
      JS_SetPropertyStr(ctx, l, "y", numberArray(lr.positions, 3, 1, lr.groups));
      JS_SetPropertyStr(ctx, l, "z", numberArray(lr.positions, 3, 2, lr.groups));
    }
    JS_SetPropertyStr(ctx, l, "weight", numberArray(lr.weights, 1, 0, lr.weights.size()));
    JS_SetPropertyStr(ctx, l, "memberCount", intArray(lr.memberCount));
    JS_SetPropertyStr(ctx, l, "parent", intArray(lr.parent));
    JS_SetPropertyStr(ctx, l, "keys", intArray(lr.keys));
    JS_SetPropertyStr(ctx, l, "valid", boolArray(lr.valid));
    JS_SetPropertyStr(ctx, l, "inDomain", boolArray(lr.inDomain));
    JS_SetPropertyStr(ctx, l, "groupStarved", boolArray(lr.groupStarved));
    JS_SetPropertyUint32(ctx, levelsOut, static_cast<uint32_t>(k), l);
  }
  JS_SetPropertyStr(ctx, result, "levels", levelsOut);
  // The observer answer: a final level that ran and produced exactly one valid
  // group. Anything else (several groups, blocked, skipped) leaves top null so
  // a caller never mistakes a partial lift for the whole-system prediction.
  JSValue top = JS_NULL;
  if (!run.levels.empty()) {
    const trech::ml::GroupLevelResult& last = run.levels.back();
    if (last.ran && last.groups == 1 && last.valid[0]) {
      top = JS_NewObject(ctx);
      for (std::size_t o = 0; o < last.featureNames.size(); ++o) {
        JS_SetPropertyStr(ctx, top, last.featureNames[o].c_str(), JS_NewFloat64(ctx, last.features[o]));
      }
    }
  }
  JS_SetPropertyStr(ctx, result, "top", top);
  return result;
}

// ctx.arbitrationState({rows?}) -> {format, pools: {evolve, react, cascade, interact}} | null
// ctx.restoreArbitration(state, {frozen?}) -> {pools: {name: sets}, frozen} | null
//
// The learned rival arbiters of every operator path live for one run. Exporting them
// lets a later run continue learning (`frozen: false`) or deploy them unchanged
// (`frozen: true`): a frozen pool selects from what it learned and grades graded calls
// in its summary, which is the held-out test of the choice, but learns nothing.
// Strict mode returns null (no inference path is active).
static JSValue jsHookArbitrationState(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                                      JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) return JS_EXCEPTION;
  if (normalizeDeterminismMode(state->activeHookContext.determinismMode) != "predictive") return JS_NULL;
  bool rows = false;
  if (argc > 0 && JS_IsObject(argv[0])) {
    JSValue v = JS_GetPropertyStr(ctx, argv[0], "rows");
    rows = JS_ToBool(ctx, v) > 0;
    JS_FreeValue(ctx, v);
  }
  const nlohmann::json out = {
      {"format", "trech_rival_arbitration_pools_v1"},
      {"pools", {{"evolve", state->rivalArbitration.exportState(rows)},
                 {"react", state->reactRivalArbitration.exportState(rows)},
                 {"cascade", state->cascadeRivalArbitration.exportState(rows)},
                 {"interact", state->interactRivalArbitration.exportState(rows)}}}};
  const std::string text = out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
  return JS_ParseJSON(ctx, text.c_str(), text.size(), "<arbitration_state>");
}

static JSValue jsHookRestoreArbitration(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                                        JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!state) return JS_EXCEPTION;
  if (normalizeDeterminismMode(state->activeHookContext.determinismMode) != "predictive") return JS_NULL;
  if (argc < 1 || !JS_IsObject(argv[0])) {
    return JS_ThrowTypeError(ctx, "ctx.restoreArbitration(state, {frozen}) requires an exported state");
  }
  bool frozen = false;
  if (argc > 1 && JS_IsObject(argv[1])) {
    JSValue v = JS_GetPropertyStr(ctx, argv[1], "frozen");
    frozen = JS_ToBool(ctx, v) > 0;
    JS_FreeValue(ctx, v);
  }
  nlohmann::json j;
  try { j = nlohmann::json::parse(jsonStringifyValue(ctx, argv[0])); } catch (const std::exception&) { j = nullptr; }
  if (!j.is_object() || j.value("format", "") != "trech_rival_arbitration_pools_v1" ||
      !j.contains("pools") || !j["pools"].is_object()) {
    return JS_ThrowTypeError(ctx, "ctx.restoreArbitration expects a trech_rival_arbitration_pools_v1 state");
  }
  const std::pair<const char*, trech::ml::RivalArbitration*> pools[] = {
      {"evolve", &state->rivalArbitration}, {"react", &state->reactRivalArbitration},
      {"cascade", &state->cascadeRivalArbitration}, {"interact", &state->interactRivalArbitration}};
  for (const auto& [name, value] : j["pools"].items()) {
    if (std::none_of(std::begin(pools), std::end(pools), [&](const auto& p) { return name == p.first; }))
      return JS_ThrowTypeError(ctx, "ctx.restoreArbitration: unknown pool %s", name.c_str());
    (void)value;
  }
  // Validate every pool before replacing any, so a bad state changes nothing.
  std::vector<trech::ml::RivalArbitration> restored(std::size(pools));
  nlohmann::json counts = nlohmann::json::object();
  for (std::size_t i = 0; i < std::size(pools); ++i) {
    if (!j["pools"].contains(pools[i].first)) continue;
    try {
      restored[i].restore(j["pools"][pools[i].first], frozen);
    } catch (const std::exception& e) {
      return JS_ThrowTypeError(ctx, "ctx.restoreArbitration %s: %s", pools[i].first, e.what());
    }
    counts[pools[i].first] = j["pools"][pools[i].first]["sets"].size();
  }
  for (std::size_t i = 0; i < std::size(pools); ++i)
    if (j["pools"].contains(pools[i].first)) *pools[i].second = std::move(restored[i]);
  const nlohmann::json out = {{"pools", counts}, {"frozen", frozen}};
  const std::string text = out.dump();
  return JS_ParseJSON(ctx, text.c_str(), text.size(), "<restore_arbitration>");
}

// --- ctx.react: learned, seeded, discrete integer-state transitions --------
//
// The scenario declares integer species inventories, a stoichiometric channel
// matrix, and conserved linear quantities (atoms, charge, packet identity).
// Learned models predict bounded hazards; the engine owns the RNG draw,
// availability, conservation, and atomic state mutation.
static JSValue jsHookReact(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                           JSValueConst* argv) {
  auto* runtime = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!runtime) {
    return JS_EXCEPTION;
  }
  if (normalizeDeterminismMode(runtime->activeHookContext.determinismMode) !=
      "predictive") {
    return JS_NULL;  // strict: no inference, no RNG consumption, no mutation
  }
  if (argc < 1 || !JS_IsObject(argv[0])) {
    return JS_ThrowTypeError(ctx, "ctx.react(spec) requires a spec object");
  }
  JSValueConst spec = argv[0];
  trech::ml::DiscreteTransitionRequest request;

  JSValue dtVal = JS_GetPropertyStr(ctx, spec, "dt");
  if (JS_ToFloat64(ctx, &request.dt, dtVal) != 0) {
    request.dt = 0.0;
  }
  JS_FreeValue(ctx, dtVal);

  // ---- species names ------------------------------------------------------
  JSValue speciesVal = JS_GetPropertyStr(ctx, spec, "species");
  const long long speciesCountRaw = numericSeriesLength(ctx, speciesVal);
  if (speciesCountRaw <= 0) {
    JS_FreeValue(ctx, speciesVal);
    return JS_ThrowTypeError(
        ctx, "ctx.react spec.species must be a non-empty string array");
  }
  for (long long i = 0; i < speciesCountRaw; ++i) {
    JSValue entry =
        JS_GetPropertyUint32(ctx, speciesVal, static_cast<uint32_t>(i));
    if (!JS_IsString(entry)) {
      JS_FreeValue(ctx, entry);
      JS_FreeValue(ctx, speciesVal);
      return JS_ThrowTypeError(
          ctx, "ctx.react spec.species entries must be strings");
    }
    const char* raw = JS_ToCString(ctx, entry);
    request.speciesNames.emplace_back(raw ? raw : "");
    if (raw) {
      JS_FreeCString(ctx, raw);
    }
    JS_FreeValue(ctx, entry);
  }
  JS_FreeValue(ctx, speciesVal);
  const std::size_t speciesCount = request.speciesNames.size();
  const std::set<std::string> speciesSet(request.speciesNames.begin(),
                                         request.speciesNames.end());

  // ---- integer state arrays, retained for in-place writeback --------------
  JSValue stateObj = JS_GetPropertyStr(ctx, spec, "state");
  if (!JS_IsObject(stateObj)) {
    JS_FreeValue(ctx, stateObj);
    return JS_ThrowTypeError(
        ctx, "ctx.react spec.state must be an object of integer arrays");
  }
  std::vector<JSValue> stateArrays(speciesCount, JS_UNDEFINED);
  auto releaseState = [&]() {
    for (JSValue& array : stateArrays) {
      JS_FreeValue(ctx, array);
    }
    JS_FreeValue(ctx, stateObj);
  };
  long long elementCount = -1;
  for (std::size_t s = 0; s < speciesCount; ++s) {
    stateArrays[s] =
        JS_GetPropertyStr(ctx, stateObj, request.speciesNames[s].c_str());
    const long long length = numericSeriesLength(ctx, stateArrays[s]);
    if (length < 0) {
      const std::string name = request.speciesNames[s];
      releaseState();
      return JS_ThrowTypeError(
          ctx, "ctx.react spec.state.%s must be an integer array",
          name.c_str());
    }
    if (elementCount < 0) {
      elementCount = length;
    } else if (length != elementCount) {
      const std::string name = request.speciesNames[s];
      releaseState();
      return JS_ThrowTypeError(
          ctx, "ctx.react spec.state.%s length %lld != %lld", name.c_str(),
          length, elementCount);
    }
  }
  bool reportEmpty = false;
  JSValue reportFlag = readReportEmptyPopulation(ctx, spec, &reportEmpty);
  if (JS_IsException(reportFlag)) {
    releaseState();
    return reportFlag;
  }
  if (elementCount < 0 || (elementCount == 0 && !reportEmpty)) {
    releaseState();
    return JS_NULL;
  }
  request.elementCount = static_cast<std::size_t>(elementCount);
  request.state.assign(request.elementCount * speciesCount, 0);
  constexpr double kMaxExactInteger = 9007199254740991.0;  // 2^53 - 1
  for (std::size_t s = 0; s < speciesCount; ++s) {
    for (std::size_t e = 0; e < request.elementCount; ++e) {
      JSValue item =
          JS_GetPropertyUint32(ctx, stateArrays[s], static_cast<uint32_t>(e));
      double value = 0.0;
      const bool integer =
          JS_ToFloat64(ctx, &value, item) == 0 && std::isfinite(value) &&
          std::trunc(value) == value && std::abs(value) <= kMaxExactInteger;
      JS_FreeValue(ctx, item);
      if (!integer) {
        const std::string name = request.speciesNames[s];
        releaseState();
        return JS_ThrowTypeError(
            ctx, "ctx.react spec.state.%s must contain exact integers",
            name.c_str());
      }
      request.state[e * speciesCount + s] =
          static_cast<std::int64_t>(value);
    }
  }

  // ---- optional per-element aux arrays -----------------------------------
  JSValue auxObj = JS_GetPropertyStr(ctx, spec, "aux");
  if (JS_IsObject(auxObj)) {
    JSPropertyEnum* props = nullptr;
    uint32_t propCount = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &propCount, auxObj,
                               JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
      for (uint32_t i = 0; i < propCount; ++i) {
        JSValue key = JS_AtomToString(ctx, props[i].atom);
        const char* raw = JS_ToCString(ctx, key);
        JSValue value = JS_GetProperty(ctx, auxObj, props[i].atom);
        if (raw && numericSeriesLength(ctx, value) >= elementCount) {
          request.auxNames.push_back(raw);
        }
        JS_FreeValue(ctx, value);
        if (raw) {
          JS_FreeCString(ctx, raw);
        }
        JS_FreeValue(ctx, key);
        JS_FreeAtom(ctx, props[i].atom);
      }
      js_free(ctx, props);
    }
    std::sort(request.auxNames.begin(), request.auxNames.end());
    request.aux.assign(request.elementCount * request.auxNames.size(), 0.0);
    for (std::size_t a = 0; a < request.auxNames.size(); ++a) {
      JSValue array =
          JS_GetPropertyStr(ctx, auxObj, request.auxNames[a].c_str());
      if (!readNumericSeries(ctx, array, request.elementCount, a,
                             request.auxNames.size(), &request.aux)) {
        JS_FreeValue(ctx, array);
        JS_FreeValue(ctx, auxObj);
        releaseState();
        return JS_ThrowTypeError(
            ctx, "ctx.react spec.aux.%s must be numeric",
            request.auxNames[a].c_str());
      }
      JS_FreeValue(ctx, array);
    }
  }
  JS_FreeValue(ctx, auxObj);

  // ---- ambient + explicit shared context ---------------------------------
  request.shared = buildAmbientGeant4Seed(runtime);
  JSValue contextObj = JS_GetPropertyStr(ctx, spec, "context");
  collectNumericProperties(ctx, contextObj, &request.shared);
  JS_FreeValue(ctx, contextObj);

  // ---- stoichiometric channels -------------------------------------------
  JSValue channelsVal = JS_GetPropertyStr(ctx, spec, "channels");
  const long long channelCount = numericSeriesLength(ctx, channelsVal);
  if (channelCount <= 0) {
    JS_FreeValue(ctx, channelsVal);
    releaseState();
    return JS_ThrowTypeError(
        ctx, "ctx.react spec.channels must be a non-empty array");
  }
  for (long long c = 0; c < channelCount; ++c) {
    JSValue entry =
        JS_GetPropertyUint32(ctx, channelsVal, static_cast<uint32_t>(c));
    if (!JS_IsObject(entry)) {
      JS_FreeValue(ctx, entry);
      JS_FreeValue(ctx, channelsVal);
      releaseState();
      return JS_ThrowTypeError(
          ctx, "ctx.react spec.channels entries must be objects");
    }
    trech::ml::TransitionChannel channel;
    channel.name = optionalStringProperty(ctx, entry, "name", nullptr);
    channel.delta.assign(speciesCount, 0);
    JSValue deltaObj = JS_GetPropertyStr(ctx, entry, "delta");
    if (!JS_IsObject(deltaObj)) {
      JS_FreeValue(ctx, deltaObj);
      JS_FreeValue(ctx, entry);
      JS_FreeValue(ctx, channelsVal);
      releaseState();
      return JS_ThrowTypeError(
          ctx, "ctx.react channel %s requires a delta object",
          channel.name.c_str());
    }
    std::string unexpectedDelta;
    if (!objectKeysWithin(ctx, deltaObj, speciesSet, &unexpectedDelta)) {
      JS_FreeValue(ctx, deltaObj);
      JS_FreeValue(ctx, entry);
      JS_FreeValue(ctx, channelsVal);
      releaseState();
      return JS_ThrowTypeError(
          ctx, "ctx.react channel %s delta names unknown species %s",
          channel.name.c_str(), unexpectedDelta.c_str());
    }
    for (std::size_t s = 0; s < speciesCount; ++s) {
      JSValue value =
          JS_GetPropertyStr(ctx, deltaObj, request.speciesNames[s].c_str());
      if (!JS_IsUndefined(value)) {
        double number = 0.0;
        const bool integer =
            JS_ToFloat64(ctx, &number, value) == 0 &&
            std::isfinite(number) && std::trunc(number) == number &&
            std::abs(number) <= kMaxExactInteger;
        JS_FreeValue(ctx, value);
        if (!integer) {
          JS_FreeValue(ctx, deltaObj);
          JS_FreeValue(ctx, entry);
          JS_FreeValue(ctx, channelsVal);
          releaseState();
          return JS_ThrowTypeError(
              ctx, "ctx.react channel deltas must be exact integers");
        }
        channel.delta[s] = static_cast<std::int64_t>(number);
      } else {
        JS_FreeValue(ctx, value);
      }
    }
    JS_FreeValue(ctx, deltaObj);
    // Optional `log_balance`: the name of a spec.aux array holding, per element, the log ratio
    // ln(pi(target)/pi(current)) of this channel's move. The engine scales the channel's odds by
    // min(1, e^L) (detailed balance with respect to pi; DiscreteTransition.hpp).
    JSValue balanceVal = JS_GetPropertyStr(ctx, entry, "log_balance");
    if (!JS_IsUndefined(balanceVal)) {
      const char* raw = JS_IsString(balanceVal) ? JS_ToCString(ctx, balanceVal) : nullptr;
      const std::string auxName = raw ? raw : "";
      if (raw) JS_FreeCString(ctx, raw);
      JS_FreeValue(ctx, balanceVal);
      const auto found = std::find(request.auxNames.begin(), request.auxNames.end(), auxName);
      if (auxName.empty() || found == request.auxNames.end()) {
        JS_FreeValue(ctx, entry);
        JS_FreeValue(ctx, channelsVal);
        releaseState();
        return JS_ThrowTypeError(
            ctx, "ctx.react channel %s log_balance must name a spec.aux array",
            channel.name.c_str());
      }
      channel.balanceAux = static_cast<std::size_t>(found - request.auxNames.begin());
    } else {
      JS_FreeValue(ctx, balanceVal);
    }
    JS_FreeValue(ctx, entry);
    request.channels.push_back(std::move(channel));
  }
  JS_FreeValue(ctx, channelsVal);

  // ---- caller-declared conserved linear quantities ------------------------
  JSValue conservationVal = JS_GetPropertyStr(ctx, spec, "conservation");
  const long long conservationCount = numericSeriesLength(ctx, conservationVal);
  if (conservationCount >= 0) {
    for (long long q = 0; q < conservationCount; ++q) {
      JSValue entry = JS_GetPropertyUint32(
          ctx, conservationVal, static_cast<uint32_t>(q));
      if (!JS_IsObject(entry)) {
        JS_FreeValue(ctx, entry);
        JS_FreeValue(ctx, conservationVal);
        releaseState();
        return JS_ThrowTypeError(
            ctx, "ctx.react conservation entries must be objects");
      }
      trech::ml::TransitionConservation invariant;
      invariant.name = optionalStringProperty(ctx, entry, "name", nullptr);
      invariant.coefficients.assign(speciesCount, 0);
      JSValue coeffObj = JS_GetPropertyStr(ctx, entry, "coefficients");
      if (!JS_IsObject(coeffObj)) {
        JS_FreeValue(ctx, coeffObj);
        JS_FreeValue(ctx, entry);
        JS_FreeValue(ctx, conservationVal);
        releaseState();
        return JS_ThrowTypeError(
            ctx, "ctx.react conservation %s requires coefficients",
            invariant.name.c_str());
      }
      {
        std::string unexpectedCoefficient;
        if (!objectKeysWithin(ctx, coeffObj, speciesSet,
                              &unexpectedCoefficient)) {
          JS_FreeValue(ctx, coeffObj);
          JS_FreeValue(ctx, entry);
          JS_FreeValue(ctx, conservationVal);
          releaseState();
          return JS_ThrowTypeError(
              ctx,
              "ctx.react conservation %s names unknown species %s",
              invariant.name.c_str(), unexpectedCoefficient.c_str());
        }
        for (std::size_t s = 0; s < speciesCount; ++s) {
          JSValue value = JS_GetPropertyStr(
              ctx, coeffObj, request.speciesNames[s].c_str());
          if (!JS_IsUndefined(value)) {
            double number = 0.0;
            const bool integer =
                JS_ToFloat64(ctx, &number, value) == 0 &&
                std::isfinite(number) && std::trunc(number) == number &&
                std::abs(number) <= kMaxExactInteger;
            JS_FreeValue(ctx, value);
            if (!integer) {
              JS_FreeValue(ctx, coeffObj);
              JS_FreeValue(ctx, entry);
              JS_FreeValue(ctx, conservationVal);
              releaseState();
              return JS_ThrowTypeError(
                  ctx, "ctx.react conservation coefficients must be exact integers");
            }
            invariant.coefficients[s] =
                static_cast<std::int64_t>(number);
          } else {
            JS_FreeValue(ctx, value);
          }
        }
      }
      JS_FreeValue(ctx, coeffObj);
      JS_FreeValue(ctx, entry);
      request.conservation.push_back(std::move(invariant));
    }
  }
  JS_FreeValue(ctx, conservationVal);

  // Per-element material kinds: the array form of `element_kind` binds each
  // cell's own chemistry, so a batch cell and a melt cell in the same
  // inventories evaluate different learned hazards -- required by any run in
  // which a cell CHANGES material as the reaction proceeds.
  std::vector<std::string> requestedKinds;
  if (readElementKinds(ctx, spec, request.elementCount,
                       &request.elementKindNames, &request.elementKindIndex)) {
    requestedKinds = request.elementKindNames;
  }
  OperatorSelection selection = selectOperatorModels(
      ctx, spec, runtime, request.shared, requestedKinds, /*allowDomainRouting=*/true);
  if (!selection.groupByError.empty()) {
    releaseState();
    return JS_ThrowTypeError(ctx, "ctx.react %s", selection.groupByError.c_str());
  }
  request.routeByDomain = selection.routeByDomain;
  for (OperatorSelectionGroup& group : selection.groups) {
    if (request.elementKindNames.empty()) {
      group.elementCount = request.elementCount;
      continue;
    }
    for (std::size_t e = 0; e < request.elementKindIndex.size(); ++e) {
      if (request.elementKindIndex[e] < request.elementKindNames.size() &&
          request.elementKindNames[request.elementKindIndex[e]] ==
              group.elementKind) {
        ++group.elementCount;
      }
    }
  }
  JSValue selectionGate = checkCompleteOperatorSelection(ctx, spec, selection);
  if (!JS_IsUndefined(selectionGate)) {
    releaseState();
    return selectionGate;
  }
  if (request.elementCount == 0) {
    releaseState();
    return emptyPopulationResult(ctx, selection);  // no sequence index consumed
  }
  trech::ml::DiscreteTransition op;
  for (const OperatorSelectionGroup& group : selection.groups) {
    std::size_t kindIndex = trech::ml::kAnyElementKind;
    for (std::size_t i = 0; i < request.elementKindNames.size(); ++i) {
      if (request.elementKindNames[i] == group.elementKind) {
        kindIndex = i;
        break;
      }
    }
    for (const auto& [name, model] : runtime->models) {
      if (group.selected.find(name) == group.selected.end()) {
        continue;
      }
      const auto scaleIt = runtime->modelScales.find(name);
      const std::string scaleName =
          scaleIt == runtime->modelScales.end() ? "" : scaleIt->second;
      op.addStage(name, trech::ml::parseDimensionScale(scaleName), model.get(),
                  kindIndex);
    }
  }

  // Optional `report_channels` (boolean): the result then names, per element, the channel
  // that fired and was applied this step (`elementChannels`, null where none did).
  // Optional `report_hazards` (boolean): the result then carries `hazards` {channel:
  // [probability the channel fires this step | null where no stage claimed the element]},
  // the odds the draw used, the same quantity `reference_hazards` grades.
  bool reportChannels = false;
  bool reportHazards = false;
  for (auto [key, target] : {std::pair<const char*, bool*>{"report_channels", &reportChannels},
                             std::pair<const char*, bool*>{"report_hazards", &reportHazards}}) {
    JSValue flag = JS_GetPropertyStr(ctx, spec, key);
    if (JS_IsException(flag)) {
      releaseState();
      return flag;
    }
    if (!JS_IsUndefined(flag)) {
      if (!JS_IsBool(flag)) {
        JS_FreeValue(ctx, flag);
        releaseState();
        return JS_ThrowTypeError(ctx, "ctx.react %s must be boolean", key);
      }
      *target = JS_ToBool(ctx, flag) != 0;
      JS_FreeValue(ctx, flag);
    }
  }

  // Rival arbitration (routing only): optional `reference_hazards`
  // {channel: [transition probability this step, per cell]} is evidence; the
  // engine chooses among overlapping hazard rivals (RivalArbitration.hpp).
  trech::ml::RivalArbitration::Call rivalCall;
  nlohmann::json rivalReports = nlohmann::json::array();
  bool reportArbitration = false;
  {
    const std::size_t channelCount = request.channels.size();
    JSValue ref = JS_GetPropertyStr(ctx, spec, "reference_hazards");
    if (!JS_IsUndefined(ref) && !JS_IsNull(ref)) {
      nlohmann::json j;
      try { j = nlohmann::json::parse(jsonStringifyValue(ctx, ref)); } catch (const std::exception&) { j = nullptr; }
      JS_FreeValue(ctx, ref);
      if (!j.is_object()) {
        releaseState();
        return JS_ThrowTypeError(ctx, "ctx.react reference_hazards must be {channel: [probability per element]}");
      }
      rivalCall.reference.assign(request.elementCount * channelCount, std::numeric_limits<double>::quiet_NaN());
      for (auto& [name, column] : j.items()) {
        std::size_t c = 0;
        while (c < channelCount && request.channels[c].name != name) ++c;
        if (c == channelCount || !column.is_array() || column.size() != request.elementCount) {
          releaseState();
          return JS_ThrowTypeError(ctx, "ctx.react reference_hazards.%s must be a declared channel with one probability per element", name.c_str());
        }
        for (std::size_t e = 0; e < request.elementCount; ++e)
          if (column[e].is_number()) rivalCall.reference[e * channelCount + c] = column[e].get<double>();
      }
    } else {
      JS_FreeValue(ctx, ref);
    }
    JSValue rep = JS_GetPropertyStr(ctx, spec, "report_arbitration");
    reportArbitration = JS_ToBool(ctx, rep) > 0;
    JS_FreeValue(ctx, rep);
    // `record_arbitration`: each set's report carries the batch its arbiter saw and its choice.
    JSValue rec = JS_GetPropertyStr(ctx, spec, "record_arbitration");
    rivalCall.record = JS_ToBool(ctx, rec) > 0;
    JS_FreeValue(ctx, rec);
  }
  // Optional `odds` {channel: [probability this step | null, per element]}: driven odds from
  // another engine method (a frozen learned-domain law) that replace the stages' final odds of
  // every claimed element whose channels are all given (DiscreteTransitionRequest::
  // drivenProbabilities). A channel left out, or null, leaves that element to its stages.
  bool driving = false;
  {
    const std::size_t channelCount = request.channels.size();
    JSValue odds = JS_GetPropertyStr(ctx, spec, "odds");
    if (!JS_IsUndefined(odds) && !JS_IsNull(odds)) {
      nlohmann::json j;
      try { j = nlohmann::json::parse(jsonStringifyValue(ctx, odds)); } catch (const std::exception&) { j = nullptr; }
      JS_FreeValue(ctx, odds);
      if (!j.is_object()) {
        releaseState();
        return JS_ThrowTypeError(ctx, "ctx.react odds must be {channel: [probability per element]}");
      }
      request.drivenProbabilities.assign(request.elementCount * channelCount,
                                         std::numeric_limits<double>::quiet_NaN());
      for (auto& [name, column] : j.items()) {
        std::size_t c = 0;
        while (c < channelCount && request.channels[c].name != name) ++c;
        if (c == channelCount || !column.is_array() || column.size() != request.elementCount) {
          releaseState();
          return JS_ThrowTypeError(ctx, "ctx.react odds.%s must be a declared channel with one probability per element", name.c_str());
        }
        for (std::size_t e = 0; e < request.elementCount; ++e)
          if (column[e].is_number()) request.drivenProbabilities[e * channelCount + c] = column[e].get<double>();
      }
      driving = true;
    } else {
      JS_FreeValue(ctx, odds);
    }
  }
  if (request.routeByDomain && (!rivalCall.reference.empty() || !runtime->reactRivalArbitration.empty())) {
    for (const auto& channel : request.channels) rivalCall.fieldNames.push_back(channel.name);
    rivalCall.featureNames = request.speciesNames;
    rivalCall.featureNames.insert(rivalCall.featureNames.end(), request.auxNames.begin(), request.auxNames.end());
    const std::size_t A = request.auxNames.size();
    rivalCall.features.reserve(request.elementCount * (speciesCount + A));
    for (std::size_t e = 0; e < request.elementCount; ++e) {
      for (std::size_t sp = 0; sp < speciesCount; ++sp)
        rivalCall.features.push_back(static_cast<double>(request.state[e * speciesCount + sp]));
      for (std::size_t a = 0; a < A; ++a) rivalCall.features.push_back(request.aux[e * A + a]);
    }
    rivalCall.seed = runtime->activeHookContext.seed;
    request.arbitrateRivals = [&](std::vector<trech::ml::RivalCandidates>& sets) {
      rivalReports = runtime->reactRivalArbitration.arbitrate(sets, rivalCall);
    };
  }

  const std::size_t callIndex = runtime->callReactSequence++;
  request.seed =
      hashHookSeed(runtime->activeHookName, runtime->activeHookContext) ^
      (0x9e3779b97f4a7c15ull * static_cast<std::uint64_t>(callIndex + 1));
  const trech::ml::DiscreteTransitionResult run = op.react(request);

  if (run.transitionsAccepted > 0) {
    for (std::size_t s = 0; s < speciesCount; ++s) {
      for (std::size_t e = 0; e < request.elementCount; ++e) {
        JS_SetPropertyUint32(
            ctx, stateArrays[s], static_cast<uint32_t>(e),
            JS_NewInt64(ctx, run.state[e * speciesCount + s]));
      }
    }
  }
  releaseState();

  runtime->callPredictCount += run.inferenceCount;
  runtime->totalPredictCount += run.inferenceCount;
  runtime->callOutOfDomainCount += run.outOfDomainInferenceCount;
  runtime->totalOutOfDomainCount += run.outOfDomainInferenceCount;
  runtime->callStarvedCount += run.starvedInferenceCount;
  runtime->callScaleMismatchCount += run.scaleMismatchedInferenceCount;

  JSValue result = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, result, "ran", JS_NewBool(ctx, run.ran));
  JS_SetPropertyStr(ctx, result, "transitionSchemaValid",
                    JS_NewBool(ctx, run.transitionSchemaValid));
  JS_SetPropertyStr(ctx, result, "hazardSchemaValid",
                    JS_NewBool(ctx, run.hazardSchemaValid));
  JS_SetPropertyStr(ctx, result, "hazardMode",
                    JS_NewString(ctx, run.hazardMode.c_str()));
  JS_SetPropertyStr(ctx, result, "elementsEvaluated",
                    JS_NewInt64(ctx, run.elementsEvaluated));
  JS_SetPropertyStr(ctx, result, "stagesRun",
                    JS_NewInt32(ctx, run.stagesRun));
  JS_SetPropertyStr(ctx, result, "stagesExtrapolating",
                    JS_NewInt32(ctx, run.stagesExtrapolating));
  JS_SetPropertyStr(ctx, result, "stagesScaleMismatched",
                    JS_NewInt32(ctx, run.stagesScaleMismatched));
  JS_SetPropertyStr(ctx, result, "stagesStarved",
                    JS_NewInt32(ctx, run.stagesStarved));
  JS_SetPropertyStr(ctx, result, "inferenceCount",
                    JS_NewInt64(ctx, run.inferenceCount));
  JS_SetPropertyStr(ctx, result, "outOfDomainInferences",
                    JS_NewInt64(ctx, run.outOfDomainInferenceCount));
  JS_SetPropertyStr(ctx, result, "drawCount",
                    JS_NewInt64(ctx, run.drawCount));
  JS_SetPropertyStr(ctx, result, "transitionAttempts",
                    JS_NewInt64(ctx, run.transitionAttempts));
  JS_SetPropertyStr(ctx, result, "transitionsAccepted",
                    JS_NewInt64(ctx, run.transitionsAccepted));
  JS_SetPropertyStr(ctx, result, "rejectedAvailability",
                    JS_NewInt64(ctx, run.rejectedAvailability));
  JS_SetPropertyStr(ctx, result, "hazardsClamped",
                    JS_NewInt64(ctx, run.hazardsClamped));
  JS_SetPropertyStr(ctx, result, "weightsClamped",
                    JS_NewInt64(ctx, run.weightsClamped));
  JS_SetPropertyStr(ctx, result, "hazardRenormalizedElements",
                    JS_NewInt64(ctx, run.hazardRenormalizedElements));
  JS_SetPropertyStr(ctx, result, "rngCallIndex",
                    JS_NewInt64(ctx, callIndex));
  if (driving) {
    JS_SetPropertyStr(ctx, result, "elementsDriven", JS_NewInt64(ctx, run.elementsDriven));
    JS_SetPropertyStr(ctx, result, "drivenClamped", JS_NewInt64(ctx, run.drivenClamped));
    JS_SetPropertyStr(ctx, result, "drivenRenormalized", JS_NewInt64(ctx, run.drivenRenormalized));
  }
  JS_SetPropertyStr(ctx, result, "selection",
                    operatorSelectionToJs(ctx, selection));
  if (run.routing.active) {
    JS_SetPropertyStr(ctx, result, "routing", domainRoutingToJs(ctx, run.routing));
  }
  if (!rivalReports.empty() || reportArbitration) {
    nlohmann::json out = {{"sets", rivalReports}};
    if (reportArbitration) out["summary"] = runtime->reactRivalArbitration.summary();
    const std::string text = out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    JS_SetPropertyStr(ctx, result, "rival_arbitration", JS_ParseJSON(ctx, text.c_str(), text.size(), "<rival_arbitration>"));
  }
  std::vector<std::string> sharedKeys;
  for (const auto& [key, value] : request.shared) {
    (void)value;
    sharedKeys.push_back(key);
  }
  std::sort(sharedKeys.begin(), sharedKeys.end());
  JS_SetPropertyStr(ctx, result, "sharedKeys",
                    newStringArray(ctx, sharedKeys));
  JS_SetPropertyStr(ctx, result, "auxKeys",
                    newStringArray(ctx, request.auxNames));

  JSValue channelTrace = JS_NewArray(ctx);
  for (std::size_t c = 0; c < run.channelTrace.size(); ++c) {
    const auto& channel = run.channelTrace[c];
    JSValue item = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, item, "name",
                      JS_NewString(ctx, channel.name.c_str()));
    JS_SetPropertyStr(ctx, item, "valid", JS_NewBool(ctx, channel.valid));
    JS_SetPropertyStr(ctx, item, "nonZero",
                      JS_NewBool(ctx, channel.nonZero));
    JS_SetPropertyStr(ctx, item, "violatedConservation",
                      newStringArray(ctx, channel.violatedConservation));
    JS_SetPropertyStr(ctx, item, "attempted",
                      JS_NewInt64(ctx, channel.attempted));
    JS_SetPropertyStr(ctx, item, "accepted",
                      JS_NewInt64(ctx, channel.accepted));
    JS_SetPropertyStr(ctx, item, "rejectedAvailability",
                      JS_NewInt64(ctx, channel.rejectedAvailability));
    if (channel.balanced) {
      JSValue balance = JS_NewObject(ctx);
      JS_SetPropertyStr(ctx, balance, "aux",
                        JS_NewString(ctx, request.auxNames[request.channels[c].balanceAux].c_str()));
      JS_SetPropertyStr(ctx, balance, "elements", JS_NewInt64(ctx, channel.balanceEvaluated));
      JS_SetPropertyStr(ctx, balance, "meanAcceptance",
                        channel.balanceEvaluated > 0
                            ? JS_NewFloat64(ctx, channel.balanceAcceptanceSum /
                                                     static_cast<double>(channel.balanceEvaluated))
                            : JS_NULL);
      JS_SetPropertyStr(ctx, balance, "nonFinite", JS_NewInt64(ctx, channel.balanceNonFinite));
      JS_SetPropertyStr(ctx, item, "detailedBalance", balance);
    }
    JS_SetPropertyUint32(ctx, channelTrace, static_cast<uint32_t>(c), item);
  }
  JS_SetPropertyStr(ctx, result, "channels", channelTrace);
  if (reportChannels) {
    // [channel name | null per element]: the channel each element fired and applied.
    JSValue fired = JS_NewArray(ctx);
    for (std::size_t e = 0; e < request.elementCount; ++e) {
      const int c = e < run.elementChannels.size() ? run.elementChannels[e] : -1;
      JS_SetPropertyUint32(ctx, fired, static_cast<uint32_t>(e),
                           c >= 0 && static_cast<std::size_t>(c) < request.channels.size()
                               ? JS_NewString(ctx, request.channels[c].name.c_str())
                               : JS_NULL);
    }
    JS_SetPropertyStr(ctx, result, "elementChannels", fired);
  }
  if (reportHazards) {
    // {channel: [probability | null per element]} from an element-major odds block.
    const std::size_t channelCount = request.channels.size();
    auto oddsToJs = [&](const std::vector<double>& block) {
      JSValue hazards = JS_NewObject(ctx);
      for (std::size_t c = 0; c < channelCount; ++c) {
        JSValue column = JS_NewArray(ctx);
        for (std::size_t e = 0; e < request.elementCount; ++e) {
          const std::size_t at = e * channelCount + c;
          const double p = at < block.size() ? block[at] : std::numeric_limits<double>::quiet_NaN();
          JS_SetPropertyUint32(ctx, column, static_cast<uint32_t>(e),
                               std::isfinite(p) ? JS_NewFloat64(ctx, p) : JS_NULL);
        }
        JS_SetPropertyStr(ctx, hazards, request.channels[c].name.c_str(), column);
      }
      return hazards;
    };
    JS_SetPropertyStr(ctx, result, "hazards", oddsToJs(run.channelProbabilities));
    // With `odds`, the stages' own odds too: the declared operator as a same-call shadow.
    if (driving) JS_SetPropertyStr(ctx, result, "operatorHazards", oddsToJs(run.operatorProbabilities));
  }

  JSValue trace = JS_NewArray(ctx);
  for (std::size_t i = 0; i < run.stages.size(); ++i) {
    const auto& stage = run.stages[i];
    JSValue item = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, item, "model",
                      JS_NewString(ctx, stage.model.c_str()));
    JS_SetPropertyStr(
        ctx, item, "scale",
        JS_NewString(ctx, trech::ml::dimensionScaleName(stage.scale)));
    JS_SetPropertyStr(ctx, item, "ran", JS_NewBool(ctx, stage.ran));
    JS_SetPropertyStr(ctx, item, "missingInputs",
                      newStringArray(ctx, stage.missingInputs));
    JS_SetPropertyStr(ctx, item, "intermediateOutputs",
                      newStringArray(ctx, stage.intermediateOutputs));
    JS_SetPropertyStr(ctx, item, "hazardOutputs",
                      newStringArray(ctx, stage.hazardOutputs));
    JS_SetPropertyStr(ctx, item, "unappliedHazardOutputs",
                      newStringArray(ctx, stage.unappliedHazardOutputs));
    JS_SetPropertyStr(ctx, item, "elementKind",
                      JS_NewString(ctx, stage.elementKind.c_str()));
    JS_SetPropertyStr(
        ctx, item, "elementsMatched",
        JS_NewInt64(ctx, static_cast<std::int64_t>(stage.elementsMatched)));
    JS_SetPropertyStr(ctx, item, "domainMeasured",
                      JS_NewBool(ctx, stage.domainMeasured));
    JS_SetPropertyStr(ctx, item, "elementsOutOfDomain",
                      JS_NewInt64(ctx, stage.elementsOutOfDomain));
    JS_SetPropertyStr(ctx, item, "elementsStarved",
                      JS_NewInt64(ctx, stage.elementsStarved));
    JS_SetPropertyStr(ctx, item, "elementsJointStarved",
                      JS_NewInt64(ctx, stage.elementsJointStarved));
    JS_SetPropertyStr(ctx, item, "maxJointDistance",
                      stage.jointMeasured
                          ? JS_NewFloat64(ctx, stage.maxJointDistance)
                          : JS_NULL);
    JS_SetPropertyStr(ctx, item, "maxExtrapolation",
                      JS_NewFloat64(ctx, stage.maxExtrapolation));
    JS_SetPropertyStr(ctx, item, "maxStandardizedDeviation",
                      JS_NewFloat64(ctx, stage.maxStandardizedDeviation));
    JS_SetPropertyStr(ctx, item, "outOfDomainInputs",
                      newStringArray(ctx, stage.outOfDomainInputs));
    JS_SetPropertyStr(ctx, item, "starvedInputs",
                      newStringArray(ctx, stage.starvedInputs));
    setStageTrainingProperties(ctx, item, stage);
    JS_SetPropertyUint32(ctx, trace, static_cast<uint32_t>(i), item);
  }
  JS_SetPropertyStr(ctx, result, "trace", trace);
  return result;
}

// --- ctx.interact: learned PAIR / NEIGHBOUR interaction --------------------
//
// ctx.evolve answers "how does THIS element change?"; ctx.interact answers
// "what does one element do TO ANOTHER?" -- the shape of every remaining
// hand-written solver loop in the tree (the MD force loop, the bonded foam
// network, the PBF neighbourhood sums, parcel cohesion/collision terms).
//
//   ctx.interact({
//     dt: 2e-15,
//     fields: [{ name: "vx", symmetry: "antisymmetric", min, max },
//              { name: "rho", symmetry: "symmetric" },
//              { name: "temperature_k", capacity: "heat_capacity_j_k" }],
//     state:  { vx: Float64Array, rho: Float64Array },   // mutated in place
//     aux:    { mass: Float64Array },                    // read-only
//     positions: { x: Float64Array, y: ..., z: ... },
//     cutoff: 7.0,                  // dynamic neighbours (<=0 disables)
//     maxPairs: 400000,             // bounded search, truncation disclosed
//     links: { a: [...], b: [...] },        // persistent bonds
//     pair_fields: [{ name: "rest_length", min: 0 }],
//     pair_state: { rest_length: Float64Array },         // mutated in place
//     context: { ...whatever a ctx.cascade already inferred },
//     operator_role: "pair_interaction", element_kind: "foam_bond"
//   })
//
// A stage output `d_<field>_dt` is a rate contribution to both members
// (integrated once over dt), `add_<field>` a direct increment (a neighbourhood
// sum), `d_<pair field>_dt` / `set_<pair field>` drive the pair's own state,
// `to_a_<x>` with `to_b_<x>` sends a message to each member: the engine sums
// what every member receives and a later stage reads the sums as `a_<x>`/`b_<x>`
// (message passing: the call then runs in passes, one per neighbour shell), and
// anything else is an intermediate a higher-scale stage consumes.  The member
// facts are read as `a_<name>`/`b_<name>` and the geometry through the reserved
// `r`, `dx/dy/dz`, `ux/uy/uz` and `dt`.  Whether a field is equal-and-opposite
// or shared is the SCENARIO's declared invariant; the engine enforces it.
// An antisymmetric field may name a `capacity` aux array: its stage outputs are
// then the exchanged quantity (a heat flow in W for a temperature with a heat
// capacity in J/K), and each member divides its net receipt by its own
// capacity, so sum(capacity * field) is kept between unequal members.
//
// Same contract as the other operators: strict mode returns null and mutates
// nothing, selection is contextual unless `models` overrides it, and every
// model evaluation counts -- pairs x stages inferences, never one per call.
static JSValue jsHookInteract(JSContext* ctx, JSValueConst /*this_val*/,
                              int argc, JSValueConst* argv) {
  auto* runtime = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (!runtime) {
    return JS_EXCEPTION;
  }
  if (normalizeDeterminismMode(runtime->activeHookContext.determinismMode) !=
      "predictive") {
    return JS_NULL;  // strict: no inference, no mutation
  }
  if (argc < 1 || !JS_IsObject(argv[0])) {
    return JS_ThrowTypeError(ctx, "ctx.interact(spec) requires a spec object");
  }
  JSValueConst spec = argv[0];

  trech::ml::PairInteractionRequest request;

  JSValue dtVal = JS_GetPropertyStr(ctx, spec, "dt");
  if (JS_ToFloat64(ctx, &request.dt, dtVal) != 0) {
    request.dt = 0.0;
  }
  JS_FreeValue(ctx, dtVal);

  auto numberProperty = [ctx](JSValueConst object, const char* snake,
                              const char* camel, double fallback) -> double {
    JSValue value = JS_GetPropertyStr(ctx, object, snake);
    if (JS_IsUndefined(value) && camel) {
      JS_FreeValue(ctx, value);
      value = JS_GetPropertyStr(ctx, object, camel);
    }
    double out = fallback;
    if (JS_ToFloat64(ctx, &out, value) != 0) {
      out = fallback;
    }
    JS_FreeValue(ctx, value);
    return out;
  };
  request.cutoff = numberProperty(spec, "cutoff", nullptr, 0.0);
  const double maxPairs = numberProperty(spec, "max_pairs", "maxPairs", 0.0);
  request.maxNeighborPairs =
      maxPairs > 0.0 ? static_cast<std::size_t>(maxPairs) : 0;

  // ---- declared element fields: "name" or { name, symmetry, min, max } ----
  JSValue fieldsVal = JS_GetPropertyStr(ctx, spec, "fields");
  const long long fieldCountRaw = numericSeriesLength(ctx, fieldsVal);
  if (fieldCountRaw <= 0) {
    JS_FreeValue(ctx, fieldsVal);
    return JS_ThrowTypeError(
        ctx, "ctx.interact spec.fields must be a non-empty array");
  }
  for (long long i = 0; i < fieldCountRaw; ++i) {
    JSValue entry =
        JS_GetPropertyUint32(ctx, fieldsVal, static_cast<uint32_t>(i));
    trech::ml::PairElementField field;
    if (JS_IsString(entry)) {
      const char* raw = JS_ToCString(ctx, entry);
      if (raw) {
        field.name = raw;
        JS_FreeCString(ctx, raw);
      }
    } else if (JS_IsObject(entry)) {
      JSValue nameVal = JS_GetPropertyStr(ctx, entry, "name");
      const char* raw = JS_ToCString(ctx, nameVal);
      if (raw) {
        field.name = raw;
        JS_FreeCString(ctx, raw);
      }
      JS_FreeValue(ctx, nameVal);
      JSValue symVal = JS_GetPropertyStr(ctx, entry, "symmetry");
      if (JS_IsString(symVal)) {
        const char* symRaw = JS_ToCString(ctx, symVal);
        if (symRaw) {
          const std::string symmetry = symRaw;
          JS_FreeCString(ctx, symRaw);
          if (symmetry == "symmetric" || symmetry == "shared") {
            field.symmetry = trech::ml::PairSymmetry::kSymmetric;
          } else if (symmetry != "antisymmetric" && symmetry != "opposite") {
            JS_FreeValue(ctx, symVal);
            JS_FreeValue(ctx, entry);
            JS_FreeValue(ctx, fieldsVal);
            return JS_ThrowTypeError(
                ctx, "ctx.interact field symmetry must be \"antisymmetric\" or "
                     "\"symmetric\" (got \"%s\")",
                symmetry.c_str());
          }
        }
      }
      JS_FreeValue(ctx, symVal);
      // Optional `capacity`: a per-element aux fact (heat capacity, volume)
      // whose product with this field is what the pair exchanges. Checked
      // against the aux arrays once they are read.
      JSValue capVal = JS_GetPropertyStr(ctx, entry, "capacity");
      if (!JS_IsUndefined(capVal) && !JS_IsNull(capVal)) {
        const char* capRaw = JS_IsString(capVal) ? JS_ToCString(ctx, capVal) : nullptr;
        if (capRaw) {
          field.capacity = capRaw;
          JS_FreeCString(ctx, capRaw);
        }
        if (field.capacity.empty()) {
          JS_FreeValue(ctx, capVal);
          JS_FreeValue(ctx, entry);
          JS_FreeValue(ctx, fieldsVal);
          return JS_ThrowTypeError(ctx, "ctx.interact field capacity must name an aux array");
        }
      }
      JS_FreeValue(ctx, capVal);
      // Optional `bounds` (2026-12-16): "clamp" (default) clamps each member to
      // min/max; "limit" scales the exchange so no member crosses a bound and
      // the exchanged quantity is kept (antisymmetric fields only).
      JSValue boundsVal = JS_GetPropertyStr(ctx, entry, "bounds");
      if (!JS_IsUndefined(boundsVal) && !JS_IsNull(boundsVal)) {
        const char* boundsRaw = JS_IsString(boundsVal) ? JS_ToCString(ctx, boundsVal) : nullptr;
        const std::string mode = boundsRaw ? boundsRaw : "";
        if (boundsRaw) JS_FreeCString(ctx, boundsRaw);
        JS_FreeValue(ctx, boundsVal);
        if (mode != "clamp" && mode != "limit") {
          JS_FreeValue(ctx, entry);
          JS_FreeValue(ctx, fieldsVal);
          return JS_ThrowTypeError(ctx, "ctx.interact field bounds must be \"clamp\" or \"limit\"");
        }
        field.limit = mode == "limit";
      } else {
        JS_FreeValue(ctx, boundsVal);
      }
      if (field.limit && field.symmetry != trech::ml::PairSymmetry::kAntisymmetric) {
        JS_FreeValue(ctx, entry);
        JS_FreeValue(ctx, fieldsVal);
        return JS_ThrowTypeError(
            ctx, "ctx.interact field \"%s\" bounds \"limit\" applies to an antisymmetric (exchanged) field only",
            field.name.c_str());
      }
      if (!field.capacity.empty() &&
          field.symmetry != trech::ml::PairSymmetry::kAntisymmetric) {
        JS_FreeValue(ctx, entry);
        JS_FreeValue(ctx, fieldsVal);
        return JS_ThrowTypeError(
            ctx, "ctx.interact field \"%s\" capacity applies to an antisymmetric (exchanged) field only",
            field.name.c_str());
      }
      double bound = 0.0;
      JSValue minVal = JS_GetPropertyStr(ctx, entry, "min");
      if (!JS_IsUndefined(minVal) && JS_ToFloat64(ctx, &bound, minVal) == 0) {
        field.minValue = bound;
      }
      JS_FreeValue(ctx, minVal);
      JSValue maxVal = JS_GetPropertyStr(ctx, entry, "max");
      if (!JS_IsUndefined(maxVal) && JS_ToFloat64(ctx, &bound, maxVal) == 0) {
        field.maxValue = bound;
      }
      JS_FreeValue(ctx, maxVal);
    }
    JS_FreeValue(ctx, entry);
    if (field.name.empty()) {
      JS_FreeValue(ctx, fieldsVal);
      return JS_ThrowTypeError(ctx,
                               "ctx.interact spec.fields entries need a name");
    }
    if (!trech::ml::boundsOrdered(field.minValue, field.maxValue)) {
      JS_FreeValue(ctx, fieldsVal);
      return JS_ThrowRangeError(ctx,
                                "ctx.interact field \"%s\" needs min <= max (got min %g, max %g)",
                                field.name.c_str(), field.minValue, field.maxValue);
    }
    request.fields.push_back(std::move(field));
  }
  JS_FreeValue(ctx, fieldsVal);
  const std::size_t fieldCount = request.fields.size();

  // ---- per-element state arrays (mutated in place) ------------------------
  JSValue stateObj = JS_GetPropertyStr(ctx, spec, "state");
  if (!JS_IsObject(stateObj)) {
    JS_FreeValue(ctx, stateObj);
    return JS_ThrowTypeError(
        ctx, "ctx.interact spec.state must be an object of arrays");
  }
  std::vector<JSValue> stateArrays(fieldCount, JS_UNDEFINED);
  std::vector<JSValue> pairStateArrays;
  JSValue pairStateObj = JS_UNDEFINED;
  auto releaseArrays = [&]() {
    for (JSValue& v : stateArrays) {
      JS_FreeValue(ctx, v);
    }
    for (JSValue& v : pairStateArrays) {
      JS_FreeValue(ctx, v);
    }
    JS_FreeValue(ctx, pairStateObj);
    JS_FreeValue(ctx, stateObj);
  };
  long long elementCount = -1;
  for (std::size_t f = 0; f < fieldCount; ++f) {
    stateArrays[f] =
        JS_GetPropertyStr(ctx, stateObj, request.fields[f].name.c_str());
    const long long len = numericSeriesLength(ctx, stateArrays[f]);
    if (len < 0) {
      const std::string name = request.fields[f].name;
      releaseArrays();
      return JS_ThrowTypeError(ctx, "ctx.interact spec.state.%s must be an array",
                               name.c_str());
    }
    if (elementCount < 0) {
      elementCount = len;
    } else if (len != elementCount) {
      const std::string name = request.fields[f].name;
      releaseArrays();
      return JS_ThrowTypeError(
          ctx, "ctx.interact spec.state.%s length %lld != %lld (every field must "
               "cover the same elements)",
          name.c_str(), len, elementCount);
    }
  }
  if (elementCount <= 0) {
    releaseArrays();
    return JS_NULL;  // no elements: nothing to interact, nothing to report
  }
  request.elementCount = static_cast<std::size_t>(elementCount);
  request.state.assign(request.elementCount * fieldCount, 0.0);
  for (std::size_t f = 0; f < fieldCount; ++f) {
    if (!readNumericSeries(ctx, stateArrays[f], request.elementCount, f,
                           fieldCount, &request.state)) {
      const std::string name = request.fields[f].name;
      releaseArrays();
      return JS_ThrowTypeError(ctx, "ctx.interact spec.state.%s is not numeric",
                               name.c_str());
    }
  }

  // ---- read-only per-element aux facts ------------------------------------
  JSValue auxObj = JS_GetPropertyStr(ctx, spec, "aux");
  if (JS_IsObject(auxObj)) {
    JSPropertyEnum* props = nullptr;
    uint32_t propCount = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &propCount, auxObj,
                               JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
      for (uint32_t i = 0; i < propCount; ++i) {
        JSValue key = JS_AtomToString(ctx, props[i].atom);
        const char* keyRaw = JS_ToCString(ctx, key);
        JSValue val = JS_GetProperty(ctx, auxObj, props[i].atom);
        if (keyRaw && numericSeriesLength(ctx, val) >=
                          static_cast<long long>(request.elementCount)) {
          request.auxNames.push_back(keyRaw);
        }
        JS_FreeValue(ctx, val);
        if (keyRaw) {
          JS_FreeCString(ctx, keyRaw);
        }
        JS_FreeValue(ctx, key);
        JS_FreeAtom(ctx, props[i].atom);
      }
      js_free(ctx, props);
    }
    std::sort(request.auxNames.begin(), request.auxNames.end());
    const std::size_t auxCount = request.auxNames.size();
    request.aux.assign(request.elementCount * auxCount, 0.0);
    for (std::size_t a = 0; a < auxCount; ++a) {
      JSValue arr = JS_GetPropertyStr(ctx, auxObj, request.auxNames[a].c_str());
      readNumericSeries(ctx, arr, request.elementCount, a, auxCount,
                        &request.aux);
      JS_FreeValue(ctx, arr);
    }
  }
  JS_FreeValue(ctx, auxObj);
  // A capacity-weighted field divides each member's net exchange by its own
  // capacity: the capacity must be a complete aux array, finite and positive.
  for (const trech::ml::PairElementField& field : request.fields) {
    if (field.capacity.empty()) continue;
    const auto it = std::find(request.auxNames.begin(), request.auxNames.end(), field.capacity);
    if (it == request.auxNames.end()) {
      releaseArrays();
      return JS_ThrowTypeError(ctx, "ctx.interact field \"%s\" capacity \"%s\" is not an aux array covering every element",
                               field.name.c_str(), field.capacity.c_str());
    }
    const std::size_t column = static_cast<std::size_t>(it - request.auxNames.begin());
    for (std::size_t e = 0; e < request.elementCount; ++e) {
      const double c = request.aux[e * request.auxNames.size() + column];
      if (!std::isfinite(c) || c <= 0.0) {
        releaseArrays();
        return JS_ThrowRangeError(ctx, "ctx.interact capacity \"%s\" must be finite and positive (element %zu: %g)",
                                  field.capacity.c_str(), e, c);
      }
    }
  }

  // ---- positions (x/y/z arrays) -------------------------------------------
  JSValue positionsObj = JS_GetPropertyStr(ctx, spec, "positions");
  if (!JS_IsUndefined(positionsObj)) {
    if (!JS_IsObject(positionsObj)) {
      JS_FreeValue(ctx, positionsObj);
      releaseArrays();
      return JS_ThrowTypeError(ctx, "ctx.interact spec.positions must contain x/y/z arrays");
    }
    request.positions.assign(3 * request.elementCount, 0.0);
    const char* axes[3] = {"x", "y", "z"};
    for (std::size_t axis = 0; axis < 3; ++axis) {
      JSValue arr = JS_GetPropertyStr(ctx, positionsObj, axes[axis]);
      bool valid = numericSeriesLength(ctx, arr) ==
                   static_cast<long long>(request.elementCount);
      for (std::size_t e = 0; valid && e < request.elementCount; ++e) {
        JSValue value = JS_GetPropertyUint32(ctx, arr, static_cast<uint32_t>(e));
        double coordinate = 0.0;
        valid = JS_IsNumber(value) && JS_ToFloat64(ctx, &coordinate, value) == 0 &&
                std::isfinite(coordinate);
        JS_FreeValue(ctx, value);
        request.positions[3 * e + axis] = coordinate;
      }
      JS_FreeValue(ctx, arr);
      if (!valid) {
        JS_FreeValue(ctx, positionsObj);
        releaseArrays();
        return JS_ThrowTypeError(ctx, "ctx.interact positions.%s must be a complete finite element array",
                                 axes[axis]);
      }
    }
  }
  JS_FreeValue(ctx, positionsObj);

  // ---- persistent pair topology (bonds) + its own state -------------------
  JSValue linksObj = JS_GetPropertyStr(ctx, spec, "links");
  if (JS_IsObject(linksObj)) {
    JSValue aArr = JS_GetPropertyStr(ctx, linksObj, "a");
    JSValue bArr = JS_GetPropertyStr(ctx, linksObj, "b");
    const long long aLen = numericSeriesLength(ctx, aArr);
    const long long bLen = numericSeriesLength(ctx, bArr);
    const long long linkCount = std::min(aLen, bLen);
    for (long long i = 0; i < linkCount; ++i) {
      JSValue aVal = JS_GetPropertyUint32(ctx, aArr, static_cast<uint32_t>(i));
      JSValue bVal = JS_GetPropertyUint32(ctx, bArr, static_cast<uint32_t>(i));
      double a = -1.0;
      double b = -1.0;
      const bool ok =
          JS_ToFloat64(ctx, &a, aVal) == 0 && JS_ToFloat64(ctx, &b, bVal) == 0;
      JS_FreeValue(ctx, aVal);
      JS_FreeValue(ctx, bVal);
      trech::ml::PairLink link;
      // A negative/non-integer index becomes an out-of-range link, which the
      // operator reports as invalid rather than silently reinterpreting.
      link.a = ok && a >= 0.0 ? static_cast<std::size_t>(a)
                              : static_cast<std::size_t>(-1);
      link.b = ok && b >= 0.0 ? static_cast<std::size_t>(b)
                              : static_cast<std::size_t>(-1);
      request.links.push_back(link);
    }
    JS_FreeValue(ctx, aArr);
    JS_FreeValue(ctx, bArr);
  }
  JS_FreeValue(ctx, linksObj);

  JSValue pairFieldsVal = JS_GetPropertyStr(ctx, spec, "pair_fields");
  if (JS_IsUndefined(pairFieldsVal)) {
    JS_FreeValue(ctx, pairFieldsVal);
    pairFieldsVal = JS_GetPropertyStr(ctx, spec, "pairFields");
  }
  const long long pairFieldCountRaw = numericSeriesLength(ctx, pairFieldsVal);
  for (long long i = 0; i < pairFieldCountRaw; ++i) {
    JSValue entry =
        JS_GetPropertyUint32(ctx, pairFieldsVal, static_cast<uint32_t>(i));
    trech::ml::PairStateField field;
    if (JS_IsString(entry)) {
      const char* raw = JS_ToCString(ctx, entry);
      if (raw) {
        field.name = raw;
        JS_FreeCString(ctx, raw);
      }
    } else if (JS_IsObject(entry)) {
      JSValue nameVal = JS_GetPropertyStr(ctx, entry, "name");
      const char* raw = JS_ToCString(ctx, nameVal);
      if (raw) {
        field.name = raw;
        JS_FreeCString(ctx, raw);
      }
      JS_FreeValue(ctx, nameVal);
      double bound = 0.0;
      JSValue minVal = JS_GetPropertyStr(ctx, entry, "min");
      if (!JS_IsUndefined(minVal) && JS_ToFloat64(ctx, &bound, minVal) == 0) {
        field.minValue = bound;
      }
      JS_FreeValue(ctx, minVal);
      JSValue maxVal = JS_GetPropertyStr(ctx, entry, "max");
      if (!JS_IsUndefined(maxVal) && JS_ToFloat64(ctx, &bound, maxVal) == 0) {
        field.maxValue = bound;
      }
      JS_FreeValue(ctx, maxVal);
    }
    JS_FreeValue(ctx, entry);
    if (field.name.empty()) {
      JS_FreeValue(ctx, pairFieldsVal);
      releaseArrays();
      return JS_ThrowTypeError(
          ctx, "ctx.interact spec.pair_fields entries need a name");
    }
    if (!trech::ml::boundsOrdered(field.minValue, field.maxValue)) {
      JS_FreeValue(ctx, pairFieldsVal);
      releaseArrays();
      return JS_ThrowRangeError(
          ctx, "ctx.interact pair field \"%s\" needs min <= max (got min %g, max %g)",
          field.name.c_str(), field.minValue, field.maxValue);
    }
    request.pairFields.push_back(std::move(field));
  }
  JS_FreeValue(ctx, pairFieldsVal);

  const std::size_t pairFieldCount = request.pairFields.size();
  if (pairFieldCount > 0) {
    pairStateObj = JS_GetPropertyStr(ctx, spec, "pair_state");
    if (JS_IsUndefined(pairStateObj)) {
      JS_FreeValue(ctx, pairStateObj);
      pairStateObj = JS_GetPropertyStr(ctx, spec, "pairState");
    }
    if (!JS_IsObject(pairStateObj)) {
      releaseArrays();
      return JS_ThrowTypeError(
          ctx, "ctx.interact spec.pair_state must be an object of arrays when "
               "pair_fields are declared");
    }
    pairStateArrays.assign(pairFieldCount, JS_UNDEFINED);
    const std::size_t linkCount = request.links.size();
    request.pairState.assign(linkCount * pairFieldCount, 0.0);
    for (std::size_t p = 0; p < pairFieldCount; ++p) {
      pairStateArrays[p] = JS_GetPropertyStr(
          ctx, pairStateObj, request.pairFields[p].name.c_str());
      const long long len = numericSeriesLength(ctx, pairStateArrays[p]);
      if (len < static_cast<long long>(linkCount)) {
        const std::string name = request.pairFields[p].name;
        releaseArrays();
        return JS_ThrowTypeError(
            ctx, "ctx.interact spec.pair_state.%s must cover every declared link",
            name.c_str());
      }
      readNumericSeries(ctx, pairStateArrays[p], linkCount, p, pairFieldCount,
                        &request.pairState);
    }
  }

  // ---- run-constant shared context: ambient Geant4 base, then overrides ----
  request.shared = buildAmbientGeant4Seed(runtime);
  JSValue contextObj = JS_GetPropertyStr(ctx, spec, "context");
  collectNumericProperties(ctx, contextObj, &request.shared);
  JS_FreeValue(ctx, contextObj);

  // ---- per-PAIR material kinds --------------------------------------------
  // With per-element kinds declared, the engine composes the canonical
  // combinations (`sand|sand`, `melt|sand`, `melt|melt`) and selects an operator
  // for each: what happens between two grains of the same solid, a grain and its
  // melt, and two melt cells are three different interactions, and a run that
  // creates a material moves pairs between them as its cells transform.
  std::vector<std::string> requestedPairKinds;
  if (readElementKinds(ctx, spec, request.elementCount,
                       &request.elementKindNames, &request.elementKindIndex)) {
    for (std::size_t i = 0; i < request.elementKindNames.size(); ++i) {
      for (std::size_t j = i; j < request.elementKindNames.size(); ++j) {
        request.pairKindNames.push_back(trech::ml::PairInteraction::pairKindName(
            request.elementKindNames[i], request.elementKindNames[j]));
      }
    }
    std::sort(request.pairKindNames.begin(), request.pairKindNames.end());
    request.pairKindNames.erase(
        std::unique(request.pairKindNames.begin(), request.pairKindNames.end()),
        request.pairKindNames.end());
    requestedPairKinds = request.pairKindNames;
  }

  // ---- stage selection: explicit override or contextual role match --------
  OperatorSelection selection = selectOperatorModels(
      ctx, spec, runtime, request.shared, requestedPairKinds, /*allowDomainRouting=*/true);
  if (!selection.groupByError.empty()) {
    releaseArrays();
    return JS_ThrowTypeError(ctx, "ctx.interact %s", selection.groupByError.c_str());
  }
  request.routeByDomain = selection.routeByDomain;
  JSValue selectionGate = checkCompleteOperatorSelection(ctx, spec, selection);
  if (!JS_IsUndefined(selectionGate)) {
    releaseArrays();
    return selectionGate;
  }
  // Rival arbitration (routing only): optional `reference_pairs` is evidence,
  // {pairs?: [[a,b], ...], values: {output: [value per pair]}} where `pairs`
  // defaults to the declared links; each value is the pair's total
  // contribution to that accumulating output (RivalArbitration.hpp).
  std::map<std::pair<std::size_t, std::size_t>, std::size_t> referenceRow;
  std::map<std::string, std::vector<double>> referenceValues;
  bool reportArbitration = false, recordArbitration = false;
  nlohmann::json rivalReports = nlohmann::json::array();
  {
    JSValue ref = JS_GetPropertyStr(ctx, spec, "reference_pairs");
    if (!JS_IsUndefined(ref) && !JS_IsNull(ref)) {
      nlohmann::json j;
      try { j = nlohmann::json::parse(jsonStringifyValue(ctx, ref)); } catch (const std::exception&) { j = nullptr; }
      JS_FreeValue(ctx, ref);
      const char* shape = "ctx.interact reference_pairs must be {pairs?: [[a,b], ...], values: {output: [value per pair]}}";
      if (!j.is_object() || !j.contains("values") || !j["values"].is_object()) {
        releaseArrays();
        return JS_ThrowTypeError(ctx, "%s", shape);
      }
      std::vector<std::pair<std::size_t, std::size_t>> rows;
      if (j.contains("pairs")) {
        if (!j["pairs"].is_array()) { releaseArrays(); return JS_ThrowTypeError(ctx, "%s", shape); }
        for (const auto& pr : j["pairs"]) {
          if (!pr.is_array() || pr.size() != 2 || !pr[0].is_number_unsigned() || !pr[1].is_number_unsigned()) {
            releaseArrays();
            return JS_ThrowTypeError(ctx, "%s", shape);
          }
          rows.emplace_back(pr[0].get<std::size_t>(), pr[1].get<std::size_t>());
        }
      } else {
        for (const auto& link : request.links) rows.emplace_back(link.a, link.b);
      }
      std::set<std::string> known;
      for (const auto& [name, model] : runtime->models)
        if (selection.selected.count(name))
          known.insert(model->outputNames().begin(), model->outputNames().end());
      for (auto& [name, column] : j["values"].items()) {
        if (!known.count(name) || !column.is_array() || column.size() != rows.size()) {
          releaseArrays();
          return JS_ThrowTypeError(ctx, "ctx.interact reference_pairs.values.%s must be an output of a selected model with one value per pair", name.c_str());
        }
        std::vector<double>& out = referenceValues[name];
        for (const auto& v : column) out.push_back(v.is_number() ? v.get<double>() : std::numeric_limits<double>::quiet_NaN());
      }
      for (std::size_t r = 0; r < rows.size(); ++r)
        referenceRow.emplace(std::minmax(rows[r].first, rows[r].second), r);
    } else {
      JS_FreeValue(ctx, ref);
    }
    JSValue rep = JS_GetPropertyStr(ctx, spec, "report_arbitration");
    reportArbitration = JS_ToBool(ctx, rep) > 0;
    JS_FreeValue(ctx, rep);
    // `record_arbitration`: each set's report carries the batch its arbiter saw and its choice.
    JSValue rec = JS_GetPropertyStr(ctx, spec, "record_arbitration");
    recordArbitration = JS_ToBool(ctx, rec) > 0;
    JS_FreeValue(ctx, rec);
  }
  if (request.routeByDomain && (!referenceValues.empty() || !runtime->interactRivalArbitration.empty())) {
    const std::uint64_t seed = runtime->activeHookContext.seed;
    request.arbitrateRivals = [&, seed](const std::vector<trech::ml::PairLink>& pairs,
                                        const std::vector<std::string>& outputs,
                                        std::vector<trech::ml::RivalCandidates>& sets) {
      trech::ml::RivalArbitration::Call call;
      call.fieldNames = outputs;
      call.seed = seed;
      call.record = recordArbitration;
      if (!referenceValues.empty()) {
        const std::size_t F = outputs.size();
        call.reference.assign(pairs.size() * F, std::numeric_limits<double>::quiet_NaN());
        for (std::size_t i = 0; i < pairs.size(); ++i) {
          const auto row = referenceRow.find(std::minmax(pairs[i].a, pairs[i].b));
          if (row == referenceRow.end()) continue;
          for (std::size_t f = 0; f < F; ++f) {
            const auto column = referenceValues.find(outputs[f]);
            if (column != referenceValues.end()) call.reference[i * F + f] = column->second[row->second];
          }
        }
      }
      rivalReports = runtime->interactRivalArbitration.arbitrate(sets, call);
    };
  }
  trech::ml::PairInteraction op;
  for (const OperatorSelectionGroup& group : selection.groups) {
    std::size_t pairKindIndex = trech::ml::kAnyElementKind;
    for (std::size_t i = 0; i < request.pairKindNames.size(); ++i) {
      if (request.pairKindNames[i] == group.elementKind) {
        pairKindIndex = i;
        break;
      }
    }
    for (const auto& [name, model] : runtime->models) {
      if (group.selected.find(name) == group.selected.end()) {
        continue;
      }
      const auto scaleIt = runtime->modelScales.find(name);
      const std::string scaleName =
          scaleIt == runtime->modelScales.end() ? "" : scaleIt->second;
      op.addStage(name, trech::ml::parseDimensionScale(scaleName), model.get(),
                  pairKindIndex);
    }
  }

  const trech::ml::PairInteractionResult run = op.interact(request);

  // ---- write the result back into the caller's own arrays -----------------
  if (run.ran) {
    for (std::size_t f = 0; f < fieldCount; ++f) {
      for (std::size_t e = 0; e < request.elementCount; ++e) {
        JS_SetPropertyUint32(ctx, stateArrays[f], static_cast<uint32_t>(e),
                             JS_NewFloat64(ctx, run.state[e * fieldCount + f]));
      }
    }
    for (std::size_t p = 0; p < pairStateArrays.size(); ++p) {
      for (std::size_t l = 0; l < request.links.size(); ++l) {
        JS_SetPropertyUint32(
            ctx, pairStateArrays[p], static_cast<uint32_t>(l),
            JS_NewFloat64(ctx, run.pairState[l * pairFieldCount + p]));
      }
    }
  }
  releaseArrays();

  runtime->callPredictCount += run.inferenceCount;
  runtime->totalPredictCount += run.inferenceCount;
  runtime->callOutOfDomainCount += run.outOfDomainInferenceCount;
  runtime->totalOutOfDomainCount += run.outOfDomainInferenceCount;
  runtime->callStarvedCount += run.starvedInferenceCount;
  runtime->callScaleMismatchCount += run.scaleMismatchedInferenceCount;
  countNonFiniteSteps(*runtime, "ctx.interact", run.nonFiniteSteps);

  JSValue result = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, result, "ran", JS_NewBool(ctx, run.ran));
  JS_SetPropertyStr(ctx, result, "pairCount",
                    JS_NewInt64(ctx, static_cast<std::int64_t>(run.pairCount)));
  JS_SetPropertyStr(
      ctx, result, "linkPairs",
      JS_NewInt64(ctx, static_cast<std::int64_t>(run.linkPairCount)));
  JS_SetPropertyStr(
      ctx, result, "neighborPairs",
      JS_NewInt64(ctx, static_cast<std::int64_t>(run.neighborPairCount)));
  JS_SetPropertyStr(
      ctx, result, "neighborPairsSkipped",
      JS_NewInt64(ctx, static_cast<std::int64_t>(run.neighborPairsSkipped)));
  JS_SetPropertyStr(ctx, result, "neighborPairsTruncated",
                    JS_NewBool(ctx, run.neighborPairsTruncated));
  // Additive: present only when a well-formed call had no pair to evaluate.
  if (run.noPairs) {
    JS_SetPropertyStr(ctx, result, "blockedReason", JS_NewString(ctx, "no_pairs"));
  }
  JS_SetPropertyStr(
      ctx, result, "invalidLinks",
      JS_NewInt64(ctx, static_cast<std::int64_t>(run.invalidLinks)));
  JS_SetPropertyStr(
      ctx, result, "duplicateLinks",
      JS_NewInt64(ctx, static_cast<std::int64_t>(run.duplicateLinks)));
  JS_SetPropertyStr(
      ctx, result, "nonFiniteSteps",
      JS_NewInt64(ctx, static_cast<std::int64_t>(run.nonFiniteSteps)));
  // Additive: present only when some field declared bounds "limit".
  if (std::any_of(request.fields.begin(), request.fields.end(),
                  [](const trech::ml::PairElementField& f) { return f.limit; })) {
    JS_SetPropertyStr(ctx, result, "limitedExchanges",
                      JS_NewInt64(ctx, static_cast<std::int64_t>(run.limitedExchanges)));
    JS_SetPropertyStr(ctx, result, "minLimitFactor", JS_NewFloat64(ctx, run.minLimitFactor));
  }
  // Additive: present only when some stage sent per-member messages.
  if (!run.messageSums.empty()) {
    JS_SetPropertyStr(ctx, result, "passes", JS_NewInt64(ctx, static_cast<std::int64_t>(run.passes)));
    JSValue sums = JS_NewArray(ctx);
    for (std::size_t i = 0; i < run.messageSums.size(); ++i) {
      const auto& sum = run.messageSums[i];
      JSValue item = JS_NewObject(ctx);
      JS_SetPropertyStr(ctx, item, "name", JS_NewString(ctx, sum.name.c_str()));
      JS_SetPropertyStr(ctx, item, "senders", newStringArray(ctx, sum.senders));
      JS_SetPropertyStr(ctx, item, "elementsIncomplete",
                        JS_NewInt64(ctx, static_cast<std::int64_t>(sum.elementsIncomplete)));
      JS_SetPropertyUint32(ctx, sums, static_cast<uint32_t>(i), item);
    }
    JS_SetPropertyStr(ctx, result, "messageSums", sums);
  }
  JS_SetPropertyStr(ctx, result, "stagesRun", JS_NewInt32(ctx, run.stagesRun));
  JS_SetPropertyStr(ctx, result, "stagesExtrapolating",
                    JS_NewInt32(ctx, run.stagesExtrapolating));
  JS_SetPropertyStr(ctx, result, "stagesScaleMismatched",
                    JS_NewInt32(ctx, run.stagesScaleMismatched));
  JS_SetPropertyStr(ctx, result, "stagesStarved",
                    JS_NewInt32(ctx, run.stagesStarved));
  JS_SetPropertyStr(
      ctx, result, "inferenceCount",
      JS_NewInt64(ctx, static_cast<std::int64_t>(run.inferenceCount)));
  JS_SetPropertyStr(ctx, result, "outOfDomainInferences",
                    JS_NewInt64(ctx, static_cast<std::int64_t>(
                                         run.outOfDomainInferenceCount)));
  JS_SetPropertyStr(ctx, result, "selection",
                    operatorSelectionToJs(ctx, selection));
  if (run.routing.active) {
    // `elementGroups` holds one group id per canonical pair, aligned with `pairs`.
    JS_SetPropertyStr(ctx, result, "routing", domainRoutingToJs(ctx, run.routing));
    nlohmann::json pairsJson = nlohmann::json::array();
    for (const auto& pair : run.pairs) pairsJson.push_back({pair.a, pair.b});
    const std::string text = pairsJson.dump();
    JS_SetPropertyStr(ctx, result, "pairs", JS_ParseJSON(ctx, text.c_str(), text.size(), "<pairs>"));
  }
  if (!rivalReports.empty() || reportArbitration) {
    nlohmann::json out = {{"sets", rivalReports}};
    if (reportArbitration) out["summary"] = runtime->interactRivalArbitration.summary();
    const std::string text = out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    JS_SetPropertyStr(ctx, result, "rival_arbitration", JS_ParseJSON(ctx, text.c_str(), text.size(), "<rival_arbitration>"));
  }
  std::vector<std::string> sharedKeys;
  sharedKeys.reserve(request.shared.size());
  for (const auto& [key, value] : request.shared) {
    (void)value;
    sharedKeys.push_back(key);
  }
  std::sort(sharedKeys.begin(), sharedKeys.end());
  JS_SetPropertyStr(ctx, result, "sharedKeys", newStringArray(ctx, sharedKeys));
  JS_SetPropertyStr(ctx, result, "auxKeys",
                    newStringArray(ctx, request.auxNames));

  JSValue trace = JS_NewArray(ctx);
  for (std::size_t i = 0; i < run.stages.size(); ++i) {
    const auto& stage = run.stages[i];
    JSValue item = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, item, "model",
                      JS_NewString(ctx, stage.model.c_str()));
    JS_SetPropertyStr(
        ctx, item, "scale",
        JS_NewString(ctx, trech::ml::dimensionScaleName(stage.scale)));
    JS_SetPropertyStr(ctx, item, "ran", JS_NewBool(ctx, stage.ran));
    JS_SetPropertyStr(ctx, item, "missingInputs",
                      newStringArray(ctx, stage.missingInputs));
    JS_SetPropertyStr(ctx, item, "ratedElementFields",
                      newStringArray(ctx, stage.ratedElementFields));
    JS_SetPropertyStr(ctx, item, "incrementedElementFields",
                      newStringArray(ctx, stage.incrementedElementFields));
    JS_SetPropertyStr(ctx, item, "ratedPairFields",
                      newStringArray(ctx, stage.ratedPairFields));
    JS_SetPropertyStr(ctx, item, "assignedPairFields",
                      newStringArray(ctx, stage.assignedPairFields));
    JS_SetPropertyStr(ctx, item, "intermediateOutputs",
                      newStringArray(ctx, stage.intermediateOutputs));
    JS_SetPropertyStr(ctx, item, "unappliedFieldOutputs",
                      newStringArray(ctx, stage.unappliedFieldOutputs));
    if (!run.messageSums.empty()) {
      JS_SetPropertyStr(ctx, item, "messageOutputs", newStringArray(ctx, stage.messageOutputs));
      JS_SetPropertyStr(ctx, item, "pass", JS_NewInt64(ctx, static_cast<std::int64_t>(stage.pass)));
    }
    // Which material combination this stage served, and how many pairs of it
    // were actually evaluated.
    JS_SetPropertyStr(ctx, item, "pairKind",
                      JS_NewString(ctx, stage.pairKind.c_str()));
    JS_SetPropertyStr(
        ctx, item, "pairsMatched",
        JS_NewInt64(ctx, static_cast<std::int64_t>(stage.pairsMatched)));
    JS_SetPropertyStr(ctx, item, "domainMeasured",
                      JS_NewBool(ctx, stage.domainMeasured));
    JS_SetPropertyStr(
        ctx, item, "pairsOutOfDomain",
        JS_NewInt64(ctx, static_cast<std::int64_t>(stage.pairsOutOfDomain)));
    JS_SetPropertyStr(
        ctx, item, "pairsStarved",
        JS_NewInt64(ctx, static_cast<std::int64_t>(stage.pairsStarved)));
    JS_SetPropertyStr(
        ctx, item, "pairsJointStarved",
        JS_NewInt64(ctx, static_cast<std::int64_t>(stage.pairsJointStarved)));
    JS_SetPropertyStr(ctx, item, "maxJointDistance",
                      stage.jointMeasured
                          ? JS_NewFloat64(ctx, stage.maxJointDistance)
                          : JS_NULL);
    JS_SetPropertyStr(ctx, item, "maxExtrapolation",
                      JS_NewFloat64(ctx, stage.maxExtrapolation));
    JS_SetPropertyStr(ctx, item, "maxStandardizedDeviation",
                      JS_NewFloat64(ctx, stage.maxStandardizedDeviation));
    JS_SetPropertyStr(ctx, item, "outOfDomainInputs",
                      newStringArray(ctx, stage.outOfDomainInputs));
    JS_SetPropertyStr(ctx, item, "starvedInputs",
                      newStringArray(ctx, stage.starvedInputs));
    setStageTrainingProperties(ctx, item, stage);
    JS_SetPropertyUint32(ctx, trace, static_cast<uint32_t>(i), item);
  }
  JS_SetPropertyStr(ctx, result, "trace", trace);
  return result;
}

static JSValue jsHookRngUniform(JSContext* ctx, JSValueConst thisVal, int /*argc*/,
                                JSValueConst* /*argv*/) {
  std::int64_t seed = 0;
  JSValue seedValue = JS_GetPropertyStr(ctx, thisVal, "__seed");
  JS_ToInt64(ctx, &seed, seedValue);
  JS_FreeValue(ctx, seedValue);
  auto next = xorshift64(static_cast<std::uint64_t>(seed));
  JSValue self = JS_DupValue(ctx, thisVal);
  JS_SetPropertyStr(ctx, self, "__seed",
                    JS_NewInt64(ctx, static_cast<std::int64_t>(next)));
  JS_FreeValue(ctx, self);
  const double uniform = static_cast<double>(next & 0x1fffffffffffffull) /
                         static_cast<double>(0x20000000000000ull);
  return JS_NewFloat64(ctx, uniform);
}

static JSValue jsHookRngInt(JSContext* ctx, JSValueConst thisVal, int argc,
                            JSValueConst* argv) {
  if (argc < 2) {
    return JS_ThrowTypeError(ctx, "rng.int(min, max) requires two integer arguments");
  }
  std::int32_t minValue = 0;
  std::int32_t maxValue = 0;
  if (JS_ToInt32(ctx, &minValue, argv[0]) < 0 || JS_ToInt32(ctx, &maxValue, argv[1]) < 0) {
    return JS_ThrowTypeError(ctx, "rng.int(min, max) expects integers");
  }
  if (maxValue < minValue) {
    return JS_ThrowRangeError(ctx, "rng.int(min, max) expects max >= min");
  }
  JSValue uniform = jsHookRngUniform(ctx, thisVal, 0, nullptr);
  if (JS_IsException(uniform)) {
    return uniform;
  }
  double unit = 0.0;
  JS_ToFloat64(ctx, &unit, uniform);
  JS_FreeValue(ctx, uniform);
  const auto span = static_cast<double>(maxValue - minValue + 1);
  const auto sampled = minValue + static_cast<std::int32_t>(unit * span);
  return JS_NewInt32(ctx, sampled > maxValue ? maxValue : sampled);
}

static JSValue jsHookRngNormal(JSContext* ctx, JSValueConst thisVal, int argc,
                              JSValueConst* argv) {
  double mean = 0.0;
  double sigma = 1.0;
  double* parameters[] = {&mean, &sigma};
  // Validate before touching the stream. Undefined uses the default, just as
  // omitting an optional argument does; strings/null are not numeric parameters.
  for (int i = 0; i < std::min(argc, 2); ++i) {
    if (JS_IsUndefined(argv[i])) continue;
    if (!JS_IsNumber(argv[i])) {
      return JS_ThrowTypeError(ctx, "rng.normal(mean, sigma) expects numbers");
    }
    if (JS_ToFloat64(ctx, parameters[i], argv[i]) < 0) return JS_EXCEPTION;
    if (!std::isfinite(*parameters[i])) {
      return JS_ThrowRangeError(ctx, "rng.normal(mean, sigma) expects finite parameters");
    }
  }
  if (sigma < 0.0) {
    return JS_ThrowRangeError(ctx, "rng.normal(mean, sigma) expects sigma >= 0");
  }
  if (sigma == 0.0) return JS_NewFloat64(ctx, mean);

  // Box-Muller, without a cached spare or a rejection loop: every nondegenerate
  // sample consumes exactly two draws from the existing hook-local stream.
  double units[2] = {};
  for (double& unit : units) {
    JSValue draw = jsHookRngUniform(ctx, thisVal, 0, nullptr);
    if (JS_IsException(draw)) return draw;
    JS_ToFloat64(ctx, &unit, draw);
    JS_FreeValue(ctx, draw);
  }
  // log/cos come from the deterministic host math (sqrt is exact under IEEE-754), so the
  // sample replays byte for byte across platforms, not only on the same libm.
  constexpr double twoPi = 6.283185307179586476925286766559;
  const double z = std::sqrt(-2.0 * trech_dmath_log(1.0 - units[0])) *
                   trech_dmath_cos(twoPi * units[1]);
  const double sample = mean + sigma * z;
  if (!std::isfinite(sample)) {
    return JS_ThrowRangeError(ctx, "rng.normal(mean, sigma) sample overflowed");
  }
  return JS_NewFloat64(ctx, sample);
}

static constexpr const char* kTrechFlowBootstrap = R"JS(
(function(global) {
  function isPlainObject(value) {
    return value !== null && typeof value === "object" && !Array.isArray(value);
  }

  function cloneValue(value) {
    if (Array.isArray(value)) {
      return value.map(cloneValue);
    }
    if (isPlainObject(value)) {
      var out = {};
      var keys = Object.keys(value);
      for (var i = 0; i < keys.length; ++i) {
        var key = keys[i];
        out[key] = cloneValue(value[key]);
      }
      return out;
    }
    return value;
  }

  function parsePath(path) {
    if (Array.isArray(path)) {
      if (path.length === 0) {
        throw new TypeError("TRECH_FLOW path cannot be empty");
      }
      return path.slice();
    }
    if (typeof path !== "string" || path.length === 0) {
      throw new TypeError("TRECH_FLOW path must be a non-empty string or array");
    }
    var tokens = path.split(".").filter(function(token) {
      return token.length > 0;
    });
    if (tokens.length === 0) {
      throw new TypeError("TRECH_FLOW path cannot be empty");
    }
    return tokens;
  }

  function ensureObjectNode(parent, key) {
    var node = parent[key];
    if (node === undefined || node === null) {
      node = {};
      parent[key] = node;
      return node;
    }
    if (!isPlainObject(node)) {
      throw new TypeError("TRECH_FLOW path segment '" + key + "' is not an object");
    }
    return node;
  }

  function setPath(target, path, value) {
    var tokens = parsePath(path);
    var node = target;
    for (var i = 0; i < tokens.length - 1; ++i) {
      node = ensureObjectNode(node, tokens[i]);
    }
    node[tokens[tokens.length - 1]] = value;
  }

  function getPath(target, path) {
    var tokens = parsePath(path);
    var node = target;
    for (var i = 0; i < tokens.length; ++i) {
      if (node === undefined || node === null) {
        return undefined;
      }
      node = node[tokens[i]];
    }
    return node;
  }

  function pushPath(target, path, value) {
    var current = getPath(target, path);
    if (current === undefined) {
      setPath(target, path, [value]);
      return;
    }
    if (!Array.isArray(current)) {
      throw new TypeError("TRECH_FLOW push target is not an array");
    }
    current.push(value);
  }

  function deepMerge(target, patch) {
    var keys = Object.keys(patch);
    for (var i = 0; i < keys.length; ++i) {
      var key = keys[i];
      var value = patch[key];
      if (isPlainObject(value)) {
        if (!isPlainObject(target[key])) {
          target[key] = {};
        }
        deepMerge(target[key], value);
      } else {
        target[key] = cloneValue(value);
      }
    }
    return target;
  }

  function deepDefaults(target, patch) {
    var keys = Object.keys(patch);
    for (var i = 0; i < keys.length; ++i) {
      var key = keys[i];
      var value = patch[key];
      if (target[key] === undefined) {
        target[key] = cloneValue(value);
        continue;
      }
      if (isPlainObject(target[key]) && isPlainObject(value)) {
        deepDefaults(target[key], value);
      }
    }
    return target;
  }

  function ensureArrayPath(target, path) {
    var current = getPath(target, path);
    if (current === undefined || current === null) {
      setPath(target, path, []);
      return getPath(target, path);
    }
    if (Array.isArray(current)) {
      return current;
    }
    setPath(target, path, [cloneValue(current)]);
    return getPath(target, path);
  }

  function pickBeam(beams, name) {
    if (!Array.isArray(beams) || beams.length === 0) {
      return undefined;
    }
    if (typeof name === "string" && name.length > 0) {
      for (var i = 0; i < beams.length; ++i) {
        if (beams[i] && beams[i].name === name) {
          return beams[i];
        }
      }
    }
    for (var j = 0; j < beams.length; ++j) {
      if (beams[j] && beams[j].active) {
        return beams[j];
      }
    }
    return beams[0];
  }

  function normalizeDetectorAliases(state) {
    var hasEnvironment = isPlainObject(state.environment);
    var hasMedium = isPlainObject(state.medium);
    var hasDetector = isPlainObject(state.detector);
    if (!hasEnvironment && !hasMedium && !hasDetector) {
      return;
    }
    var detector = {};
    if (hasEnvironment) {
      deepMerge(detector, state.environment);
    }
    if (hasMedium) {
      deepMerge(detector, state.medium);
    }
    if (hasDetector) {
      deepMerge(detector, state.detector);
    }
    state.detector = detector;
    delete state.environment;
    delete state.medium;
  }

  function typeMatches(value, expectedType) {
    if (expectedType === "array") {
      return Array.isArray(value);
    }
    if (expectedType === "null") {
      return value === null;
    }
    if (expectedType === "object") {
      return isPlainObject(value);
    }
    return typeof value === expectedType;
  }

  function requirePath(state, path, check, message) {
    var value = getPath(state, path);
    var ok = true;
    if (check === undefined || check === null) {
      ok = value !== undefined && value !== null;
    } else if (typeof check === "string") {
      ok = typeMatches(value, check);
    } else if (typeof check === "function") {
      ok = !!check(value, cloneValue(state));
    } else {
      throw new TypeError("TRECH_FLOW require check must be a string or function");
    }
    if (!ok) {
      var pathText = Array.isArray(path) ? path.join(".") : String(path);
      var suffix = message ? ": " + message : "";
      throw new Error("TRECH_FLOW require failed at '" + pathText + "'" + suffix);
    }
  }


  // Reusable validation presets. Each preset inspects the config and returns
  // an array of issue strings ("path: problem"); flow.check() collects every
  // issue from the named presets and flow.validate() throws one aggregated
  // error. Presets only read the config: they never patch or default it.
  var validationPresets = {};

  function isFiniteNumber(value) {
    return typeof value === "number" && isFinite(value);
  }

  function collectArray(state, path) {
    var value = getPath(state, path);
    if (value === undefined || value === null) {
      return [];
    }
    if (isPlainObject(value)) {
      return [value];
    }
    return Array.isArray(value) ? value : null;
  }

  function checkUniqueNames(entries, path, issues) {
    var seen = {};
    for (var i = 0; i < entries.length; ++i) {
      var entry = entries[i];
      if (!isPlainObject(entry)) {
        issues.push(path + "[" + i + "]: must be an object");
        continue;
      }
      if (typeof entry.name !== "string" || entry.name.length === 0) {
        issues.push(path + "[" + i + "].name: must be a non-empty string");
        continue;
      }
      var key = entry.name.toLowerCase();
      if (seen[key] !== undefined) {
        issues.push(path + "[" + i + "].name: duplicates " + path + "[" + seen[key] +
                    "] ('" + entry.name + "')");
      } else {
        seen[key] = i;
      }
    }
    return seen;
  }

  validationPresets.run = function(state) {
    var issues = [];
    var n = getPath(state, "run.nEvents");
    if (n !== undefined && !(isFiniteNumber(n) && n >= 0 && Math.floor(n) === n)) {
      issues.push("run.nEvents: must be a non-negative integer");
    }
    var seed = getPath(state, "run.seed");
    if (seed !== undefined && !(isFiniteNumber(seed) && Math.floor(seed) === seed)) {
      issues.push("run.seed: must be an integer");
    }
    // determinism.mode is checked by the determinism preset.
    return issues;
  };

  function checkBeam(beam, path, issues) {
    if (!isPlainObject(beam)) {
      issues.push(path + ": must be an object");
      return;
    }
    if (beam.particle !== undefined &&
        (typeof beam.particle !== "string" || beam.particle.length === 0)) {
      issues.push(path + ".particle: must be a non-empty string");
    }
    // Zero is allowed: geantino "clock" scenarios fire 0 MeV primaries on purpose.
    if (beam.energyMeV !== undefined && !(isFiniteNumber(beam.energyMeV) && beam.energyMeV >= 0)) {
      issues.push(path + ".energyMeV: must be a non-negative finite number");
    }
    if (beam.direction !== undefined) {
      var d = beam.direction;
      var ok = Array.isArray(d) && d.length === 3 && d.every(isFiniteNumber) &&
               (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) > 0;
      if (!ok) {
        issues.push(path + ".direction: must be a non-zero finite 3-vector");
      }
    }
  }

  validationPresets.beam = function(state) {
    var issues = [];
    var beam = getPath(state, "beam");
    if (beam !== undefined) {
      checkBeam(beam, "beam", issues);
    }
    var beams = collectArray(state, "beams");
    if (beams === null) {
      issues.push("beams: must be an array");
      return issues;
    }
    var named = beams.filter(function(entry) {
      return isPlainObject(entry) && entry.name !== undefined;
    });
    if (named.length > 0) {
      checkUniqueNames(named, "beams(named)", issues);
    }
    for (var i = 0; i < beams.length; ++i) {
      checkBeam(beams[i], "beams[" + i + "]", issues);
    }
    return issues;
  };

  // Every referenced material must be a Geant4 NIST name (G4_*) or a declared
  // materials[] entry. The detector otherwise falls back silently (to the
  // world material or G4_AIR), which turns a typo into a different medium.
  validationPresets.materials = function(state) {
    var issues = [];
    var materials = collectArray(state, "materials");
    if (materials === null) {
      issues.push("materials: must be an array");
      return issues;
    }
    var declared = checkUniqueNames(materials, "materials", issues);
    function checkRef(name, path) {
      if (name === undefined || name === null || name === "") {
        return;
      }
      if (typeof name !== "string") {
        issues.push(path + ": must be a material name string");
        return;
      }
      if (name.indexOf("G4_") === 0 || declared[name.toLowerCase()] !== undefined) {
        return;
      }
      issues.push(path + ": '" + name + "' is neither a G4_* NIST material nor declared in materials[]");
    }
    var holders = ["detector", "environment", "medium"];
    for (var h = 0; h < holders.length; ++h) {
      var holder = getPath(state, holders[h]);
      if (isPlainObject(holder)) {
        checkRef(holder.worldMaterial, holders[h] + ".worldMaterial");
        checkRef(holder.mediumMaterial, holders[h] + ".mediumMaterial");
        checkRef(holder.waterMaterial, holders[h] + ".waterMaterial");
      }
    }
    var volumes = collectArray(state, "geometry.volumes");
    if (Array.isArray(volumes)) {
      for (var v = 0; v < volumes.length; ++v) {
        if (isPlainObject(volumes[v])) {
          checkRef(volumes[v].material, "geometry.volumes[" + v + "].material");
        }
      }
    }
    return issues;
  };

  // Mirrors what DetectorConstruction reads (shape.*, placement.parent) so the
  // preset flags exactly the volumes the engine would skip or re-parent.
  validationPresets.geometry = function(state) {
    var issues = [];
    var volumes = collectArray(state, "geometry.volumes");
    if (volumes === null) {
      issues.push("geometry.volumes: must be an array");
      return issues;
    }
    var names = checkUniqueNames(volumes, "geometry.volumes", issues);
    var builtins = { world: true, medium: true, mediumbox: true, medium_box: true };
    var seen = {};
    function positive(x) {
      return isFiniteNumber(x) && x > 0;
    }
    // Mirrors shapeFromJson: sizeMm is read as [x, y, z] (>= 3 entries) or
    // {x, y, z}; when any resulting extent is not positive, halfSizeMm (same
    // forms, doubled) is tried. A single number is neither form, so the engine
    // keeps zero extents and DetectorConstruction skips the volume.
    function extents(size) {
      if (Array.isArray(size)) {
        return size.length >= 3 ? [size[0], size[1], size[2]] : null;
      }
      if (isPlainObject(size)) {
        return [size.x, size.y, size.z];
      }
      return null;
    }
    function allPositive(xyz) {
      return xyz !== null && positive(xyz[0]) && positive(xyz[1]) && positive(xyz[2]);
    }
    function boxSize(shape) {
      return allPositive(extents(shape.sizeMm)) || allPositive(extents(shape.halfSizeMm));
    }
    for (var i = 0; i < volumes.length; ++i) {
      var volume = volumes[i];
      var where = "geometry.volumes[" + i + "]";
      if (!isPlainObject(volume)) {
        continue;
      }
      var flatShape = ["type", "sizeMm", "halfSizeMm", "radiusMm", "outerRadiusMm",
                       "innerRadiusMm", "lengthMm", "diameterMm"];
      for (var f = 0; f < flatShape.length; ++f) {
        if (volume[flatShape[f]] !== undefined) {
          issues.push(where + "." + flatShape[f] +
                      ": ignored by the engine; nest it under shape (helpers in TRECH_HELPERS do)");
        }
      }
      if (volume.parent !== undefined) {
        issues.push(where + ".parent: ignored by the engine; nest it as placement.parent");
      }
      var shape = volume.shape;
      if (!isPlainObject(shape)) {
        issues.push(where + ".shape: missing; the engine would not build this volume");
      } else {
        // The engine's shape type defaults to "box" when the key is absent.
        var type = shape.type === undefined ? "box"
            : (typeof shape.type === "string" ? shape.type.toLowerCase() : "");
        var radius = isFiniteNumber(shape.outerRadiusMm) && shape.outerRadiusMm > 0
            ? shape.outerRadiusMm
            : (positive(shape.radiusMm) ? shape.radiusMm
                                        : (positive(shape.diameterMm) ? 0.5 * shape.diameterMm : 0));
        var length = positive(shape.lengthMm) ? shape.lengthMm
                                              : (positive(shape.halfLengthMm) ? 2 * shape.halfLengthMm : 0);
        if (type === "box" || type === "cube") {
          if (!boxSize(shape)) {
            var scalar = isFiniteNumber(shape.sizeMm) || isFiniteNumber(shape.halfSizeMm);
            issues.push(where + ".shape.sizeMm: box dimensions must be three positive numbers" +
                        (scalar ? "; a single number is not expanded by the engine (only " +
                                  "TRECH_GEOMETRY.volume does), so it would skip this volume " +
                                  "as invalid_shape: give [x, y, z]"
                                : ""));
          }
        } else if (type === "tube" || type === "cylinder" || type === "cyl") {
          var inner = isFiniteNumber(shape.innerRadiusMm) ? Math.max(0, shape.innerRadiusMm) : 0;
          if (!(radius > inner) || !(length > 0)) {
            issues.push(where + ".shape: tube needs outer radius > inner radius and a positive length");
          }
        } else if (type === "sphere") {
          if (!(radius > 0)) {
            issues.push(where + ".shape: sphere needs a positive radius");
          }
        } else {
          issues.push(where + ".shape.type: '" + String(shape.type) +
                      "' is not box, cube, tube, cylinder, cyl or sphere");
        }
      }
      var placement = isPlainObject(volume.placement) ? volume.placement : {};
      var parent = placement.parent;
      if (parent !== undefined && parent !== "") {
        if (typeof parent !== "string") {
          issues.push(where + ".placement.parent: must be a string");
        } else {
          var key = parent.toLowerCase();
          if (typeof volume.name === "string" && key === volume.name.toLowerCase()) {
            issues.push(where + ".placement.parent: a volume cannot contain itself");
          } else if (!builtins[key] && names[key] === undefined) {
            issues.push(where + ".placement.parent: unknown volume '" + parent +
                        "'; the engine would place it in the world");
          } else if (!builtins[key] && !seen[key]) {
            issues.push(where + ".placement.parent: '" + parent +
                        "' is declared later; the engine would place it in the world");
          }
        }
      }
      if (typeof volume.name === "string") {
        seen[volume.name.toLowerCase()] = true;
      }
    }
    // geometry.overlapCheck mirrors the C++ parser (boolean or object).
    var overlapCheck = getPath(state, "geometry.overlapCheck");
    if (overlapCheck !== undefined && typeof overlapCheck !== "boolean") {
      if (!isPlainObject(overlapCheck)) {
        issues.push("geometry.overlapCheck: must be a boolean or an object");
      } else {
        var samples = overlapCheck.samplesPerVolume;
        if (samples !== undefined &&
            !(isFiniteNumber(samples) && Math.floor(samples) === samples &&
              samples >= 1 && samples <= 1000000)) {
          issues.push("geometry.overlapCheck.samplesPerVolume: must be an integer in [1, 1000000]");
        }
        var tol = overlapCheck.toleranceMm;
        if (tol !== undefined && !(isFiniteNumber(tol) && tol >= 0)) {
          issues.push("geometry.overlapCheck.toleranceMm: must be a number >= 0");
        }
        if (overlapCheck.enable !== undefined && typeof overlapCheck.enable !== "boolean") {
          issues.push("geometry.overlapCheck.enable: must be a boolean");
        }
      }
    }
    // geometry.refuseOn mirrors the C++ parser (string or array of issue kinds).
    var refuseOn = getPath(state, "geometry.refuseOn");
    if (refuseOn !== undefined) {
      var refuseKinds = {any: true, material_fallback: true, parent_fallback: true,
                         volume_skipped: true, overlap: true};
      var refuseList = typeof refuseOn === "string" ? [refuseOn] : refuseOn;
      if (!Array.isArray(refuseList)) {
        issues.push("geometry.refuseOn: must be a string or an array of strings");
      } else {
        var refusesOverlap = false;
        for (var r = 0; r < refuseList.length; ++r) {
          if (typeof refuseList[r] !== "string" || !refuseKinds[refuseList[r]]) {
            issues.push("geometry.refuseOn[" + r + "]: must be any, material_fallback, " +
                        "parent_fallback, volume_skipped or overlap");
          } else if (refuseList[r] === "any" || refuseList[r] === "overlap") {
            refusesOverlap = true;
          }
        }
        var overlapOff = overlapCheck === false ||
            (isPlainObject(overlapCheck) && overlapCheck.enable === false);
        if (refusesOverlap && overlapOff) {
          issues.push("geometry.refuseOn: refuses overlaps but geometry.overlapCheck is " +
                      "disabled, so none could be found");
        }
      }
    }
    return issues;
  };

  validationPresets.models = function(state) {
    var issues = [];
    var models = collectArray(state, "models");
    if (models === null) {
      issues.push("models: must be an array");
      return issues;
    }
    checkUniqueNames(models, "models", issues);
    for (var i = 0; i < models.length; ++i) {
      var model = models[i];
      if (!isPlainObject(model)) {
        continue;
      }
      if (typeof model.path !== "string" || model.path.length === 0) {
        issues.push("models[" + i + "].path: must be a non-empty string");
      }
      if (model.scale !== undefined && (typeof model.scale !== "string" || model.scale === "")) {
        issues.push("models[" + i + "].scale: must be a non-empty scale band name");
      }
    }
    return issues;
  };

  // Hook registrations the engine dispatches (RunAction normalises case and
  // drops non-alphanumerics; anything else only increments
  // hook_unknown_registered_count and never runs).
  validationPresets.hooks = function(state) {
    var issues = [];
    var hooks = getPath(state, "hooks");
    if (hooks === undefined) {
      return issues;
    }
    if (!isPlainObject(hooks)) {
      issues.push("hooks: must be an object");
      return issues;
    }
    var known = { oninit: true, onrunstart: true, oneventstart: true, onstep: true,
                  oneventend: true, onrunend: true, ontrackstart: true, ontrackend: true };
    var registered = hooks.registered !== undefined ? hooks.registered : hooks.names;
    var list = typeof registered === "string" ? [registered]
        : (Array.isArray(registered) ? registered : []);
    if (registered !== undefined && typeof registered !== "string" && !Array.isArray(registered)) {
      issues.push("hooks.registered: must be a string or an array of hook names");
    }
    var seenHooks = {};
    for (var i = 0; i < list.length; ++i) {
      if (typeof list[i] !== "string") {
        issues.push("hooks.registered[" + i + "]: must be a string");
        continue;
      }
      var key = list[i].replace(/[^A-Za-z0-9]/g, "").toLowerCase();
      if (!known[key]) {
        issues.push("hooks.registered[" + i + "]: '" + list[i] +
                    "' is not onInit, onRunStart, onEventStart, onStep, onTrackStart, " +
                    "onTrackEnd, onEventEnd or onRunEnd; " +
                    "the engine never dispatches it");
      } else if (seenHooks[key]) {
        issues.push("hooks.registered[" + i + "]: '" + list[i] + "' is registered twice");
      }
      seenHooks[key] = true;
    }
    var guardrails = ["maxStepCallbacks", "maxStepRecords", "maxTrackCallbacks", "maxEmitsPerCallback",
                      "maxEmitsPerCall", "maxEmits", "maxEmitPayloadBytes", "maxPayloadBytes"];
    for (var g = 0; g < guardrails.length; ++g) {
      var value = hooks[guardrails[g]];
      if (value !== undefined && !(isFiniteNumber(value) && value >= 0 && Math.floor(value) === value)) {
        issues.push("hooks." + guardrails[g] +
                    ": must be a non-negative integer (the engine ignores other values)");
      }
    }
    var handlers = globalThis.TRECH_HOOKS;
    if (isPlainObject(handlers)) {
      for (var h = 0; h < list.length; ++h) {
        if (typeof list[h] === "string" && known[list[h].replace(/[^A-Za-z0-9]/g, "").toLowerCase()] &&
            typeof handlers[list[h]] !== "function") {
          issues.push("hooks.registered[" + h + "]: no TRECH_HOOKS." + list[h] + " function is defined");
        }
      }
    }
    return issues;
  };

  // determinism.mode is normalised to "strict" for anything but "predictive",
  // so a misspelt mode silently disables inference.
  validationPresets.determinism = function(state) {
    var issues = [];
    var determinism = getPath(state, "determinism");
    if (determinism === undefined) {
      return issues;
    }
    var mode = determinism;
    if (isPlainObject(determinism)) {
      mode = determinism.mode;
      if (determinism.predictive !== undefined && typeof determinism.predictive !== "boolean") {
        issues.push("determinism.predictive: must be a boolean");
      }
      if (typeof determinism.predictive === "boolean" && typeof mode === "string" &&
          (mode.toLowerCase() === "predictive") !== determinism.predictive) {
        issues.push("determinism: mode '" + mode + "' contradicts predictive: " +
                    determinism.predictive + " (predictive wins)");
      }
    } else if (typeof determinism !== "string") {
      issues.push("determinism: must be an object or a mode string");
      return issues;
    }
    if (mode !== undefined) {
      if (typeof mode !== "string") {
        issues.push("determinism.mode: must be a string");
      } else if (mode.toLowerCase() !== "strict" && mode.toLowerCase() !== "predictive") {
        issues.push("determinism.mode: '" + mode +
                    "' is neither strict nor predictive; the engine would run strict");
      }
    }
    return issues;
  };

  // detector / environment / medium are aliases of one engine block. The
  // parser applies them in that order (environment, medium, then detector),
  // each merging onto the previous one, so a key given twice with different
  // values is silently decided by the later alias.
  validationPresets.environment = function(state) {
    var issues = [];
    var order = ["environment", "medium", "detector"];
    var present = [];
    for (var i = 0; i < order.length; ++i) {
      var holder = getPath(state, order[i]);
      if (holder === undefined || holder === null) {
        continue;
      }
      if (!isPlainObject(holder)) {
        issues.push(order[i] + ": must be an object (the engine reads it as the environment block)");
        continue;
      }
      present.push(order[i]);
    }
    if (present.length < 2) {
      return issues;
    }
    var owner = {};
    for (var p = 0; p < present.length; ++p) {
      var block = getPath(state, present[p]);
      var keys = Object.keys(block).sort();
      for (var k = 0; k < keys.length; ++k) {
        var key = keys[k];
        var previous = owner[key];
        if (previous !== undefined &&
            JSON.stringify(getPath(state, previous)[key]) !== JSON.stringify(block[key])) {
          issues.push(present[p] + "." + key + ": overrides " + previous + "." + key +
                      " (aliases merge environment -> medium -> detector; keep one block)");
        }
        owner[key] = present[p];
      }
    }
    return issues;
  };

  var builtinPresetNames = ["run", "beam", "materials", "geometry", "models", "hooks",
                            "determinism", "environment"];

  function runPresets(state, names) {
    var list;
    if (names === undefined || names === null || names === "all") {
      list = Object.keys(validationPresets).sort();
    } else if (typeof names === "string") {
      list = [names];
    } else if (Array.isArray(names)) {
      list = names.slice();
    } else {
      throw new TypeError("TRECH_FLOW validation presets must be a name, an array of names or 'all'");
    }
    var issues = [];
    for (var i = 0; i < list.length; ++i) {
      var name = list[i];
      var preset = validationPresets[name];
      if (typeof preset !== "function") {
        throw new Error("TRECH_FLOW unknown validation preset '" + name + "'");
      }
      var found = preset(cloneValue(state));
      if (!Array.isArray(found)) {
        throw new TypeError("TRECH_FLOW preset '" + name + "' must return an array of issues");
      }
      for (var k = 0; k < found.length; ++k) {
        issues.push("[" + name + "] " + String(found[k]));
      }
    }
    return issues;
  }

  function definePreset(name, check) {
    if (typeof name !== "string" || !/^[A-Za-z_][A-Za-z0-9_.-]*$/.test(name)) {
      throw new TypeError("TRECH_FLOW preset name must be an identifier-like string");
    }
    if (builtinPresetNames.indexOf(name) >= 0) {
      throw new Error("TRECH_FLOW preset '" + name + "' is built in and cannot be redefined");
    }
    var fn;
    if (typeof check === "function") {
      fn = check;
    } else if (Array.isArray(check)) {
      var rules = check.slice();
      fn = function(state) {
        var issues = [];
        for (var i = 0; i < rules.length; ++i) {
          var rule = rules[i];
          if (!isPlainObject(rule) || (typeof rule.path !== "string" && !Array.isArray(rule.path))) {
            throw new TypeError("TRECH_FLOW preset rule needs a path");
          }
          try {
            requirePath(state, rule.path, rule.check, rule.message);
          } catch (err) {
            if (err instanceof TypeError) {
              throw err;
            }
            var pathText = Array.isArray(rule.path) ? rule.path.join(".") : rule.path;
            issues.push(pathText + ": " + (rule.message || "check failed"));
          }
        }
        return issues;
      };
    } else {
      throw new TypeError("TRECH_FLOW preset needs a function or an array of {path, check, message} rules");
    }
    validationPresets[name] = fn;
    return name;
  }

  function createFlow(initialConfig) {
    var state;
    if (initialConfig === undefined || initialConfig === null) {
      state = {};
    } else if (isPlainObject(initialConfig) || Array.isArray(initialConfig)) {
      state = cloneValue(initialConfig);
    } else {
      throw new TypeError("TRECH_FLOW initial config must be an object or array");
    }

    var flow = {
      set: function(path, value) {
        setPath(state, path, cloneValue(value));
        return flow;
      },
      defaults: function(pathOrPatch, value) {
        if (isPlainObject(pathOrPatch)) {
          deepDefaults(state, pathOrPatch);
          return flow;
        }
        if (typeof pathOrPatch !== "string" && !Array.isArray(pathOrPatch)) {
          throw new TypeError(
              "TRECH_FLOW defaults path must be a string/array, or provide an object patch");
        }
        if (getPath(state, pathOrPatch) === undefined) {
          setPath(state, pathOrPatch, cloneValue(value));
        }
        return flow;
      },
      merge: function(patch) {
        if (!isPlainObject(patch)) {
          throw new TypeError("TRECH_FLOW merge patch must be an object");
        }
        deepMerge(state, patch);
        return flow;
      },
      push: function(path, value) {
        pushPath(state, path, cloneValue(value));
        return flow;
      },
      ensureArray: function(path) {
        ensureArrayPath(state, path);
        return flow;
      },
      derive: function(path, projector) {
        if (typeof projector !== "function") {
          throw new TypeError("TRECH_FLOW derive projector must be a function");
        }
        var next = projector(cloneValue(getPath(state, path)), cloneValue(state));
        if (next !== undefined) {
          setPath(state, path, cloneValue(next));
        }
        return flow;
      },
      selectBeam: function(name) {
        var beams = ensureArrayPath(state, "beams");
        var beam = pickBeam(beams, name);
        if (beam !== undefined) {
          state.beam = cloneValue(beam);
        }
        return flow;
      },
      normalizeDetectorAliases: function() {
        normalizeDetectorAliases(state);
        return flow;
      },
      finalize: function(options) {
        var opts = isPlainObject(options) ? options : {};
        if (opts.normalizeCollections !== false) {
          ensureArrayPath(state, "materials");
          ensureArrayPath(state, "geometry.volumes");
          ensureArrayPath(state, "beams");
          ensureArrayPath(state, "hooks.registered");
        }
        if (opts.normalizeDetectorAliases !== false) {
          normalizeDetectorAliases(state);
        }
        if (opts.selectBeam !== false) {
          var beamName = typeof opts.beamName === "string" ? opts.beamName : "";
          var selected = pickBeam(getPath(state, "beams"), beamName);
          if (selected !== undefined &&
              (opts.overrideBeam === true || getPath(state, "beam") === undefined)) {
            setPath(state, "beam", cloneValue(selected));
          }
        }
        return flow;
      },
      require: function(path, check, message) {
        requirePath(state, path, check, message);
        return flow;
      },
      assert: function(path, check, message) {
        requirePath(state, path, check, message);
        return flow;
      },
      check: function(presets) {
        return runPresets(state, presets);
      },
      validate: function(presets) {
        var issues = runPresets(state, presets);
        if (issues.length > 0) {
          throw new Error("TRECH_FLOW validate failed (" + issues.length + " issue" +
                          (issues.length === 1 ? "" : "s") + "):\n  " + issues.join("\n  "));
        }
        return flow;
      },
      when: function(condition, action) {
        if (!condition) {
          return flow;
        }
        if (typeof action !== "function") {
          throw new TypeError("TRECH_FLOW when action must be a function");
        }
        var next = action(flow);
        return next === undefined ? flow : next;
      },
      tap: function(action) {
        if (typeof action !== "function") {
          throw new TypeError("TRECH_FLOW tap action must be a function");
        }
        var next = action(flow);
        return next === undefined ? flow : next;
      },
      build: function() {
        return cloneValue(state);
      },
      value: function() {
        return cloneValue(state);
      },
      toJSON: function() {
        return cloneValue(state);
      }
    };
    return flow;
  }

  createFlow.definePreset = definePreset;
  createFlow.presets = function() {
    return Object.keys(validationPresets).sort();
  };
  createFlow.check = function(config, presets) {
    if (!isPlainObject(config)) {
      throw new TypeError("TRECH_FLOW.check config must be an object");
    }
    return runPresets(config, presets);
  };

  if (typeof global.TRECH_FLOW !== "function") {
    global.TRECH_FLOW = createFlow;
  }
})(globalThis);
)JS";

static void installFlowHelpers(JSContext* ctx) {
  JSValue result = JS_Eval(ctx, kTrechFlowBootstrap, std::strlen(kTrechFlowBootstrap),
                           "<TRECH_FLOW>", JS_EVAL_TYPE_GLOBAL);
  if (JS_IsException(result)) {
    JSValue exc = JS_GetException(ctx);
    const char* msg = JS_ToCString(ctx, exc);
    std::string err = msg ? msg : "TRECH_FLOW bootstrap failed";
    if (msg) {
      JS_FreeCString(ctx, msg);
    }
    JS_FreeValue(ctx, exc);
    JS_FreeValue(ctx, result);
    throw std::runtime_error(err);
  }
  JS_FreeValue(ctx, result);
}

static constexpr const char* kTrechValueBootstrap = R"JS(
(function(global) {
  var definitions = Object.create(null);
  global.TRECH_PARAMETERS = function(entries) {
    Object.keys(entries).forEach(function(name) { definitions[name] = entries[name]; });
  };
  global.TRECH_PARAMETER = function(name) {
    if (typeof definitions[name] !== "function") throw new TypeError("Unknown parameter: " + name);
    return declareValue(name, definitions[name]());
  };
  global.TRECH_VIEWS = Object.create(null);
  global.TRECH_VALIDATIONS = Object.create(null);
  function declareValue(name, definition) {
    if (definition === null || typeof definition !== "object" || Array.isArray(definition)) {
      throw new TypeError("TRECH_VALUE definition must be an object");
    }
    return global.__TRECH_VALUE(name, definition);
  }
  function typed(type) {
    return function(name, options) {
      var definition = {};
      var source = options || {};
      Object.keys(source).forEach(function(key) { definition[key] = source[key]; });
      definition.type = type;
      return declareValue(name, definition);
    };
  }
  declareValue.number = typed("number");
  declareValue.integer = typed("integer");
  declareValue.boolean = typed("boolean");
  declareValue.string = typed("string");
  declareValue.choice = typed("choice");
  global.TRECH_VALUE = declareValue;
})(globalThis);
)JS";

static void installValueHelpers(JSContext* ctx) {
  JSValue result = JS_Eval(ctx, kTrechValueBootstrap, std::strlen(kTrechValueBootstrap),
                           "<TRECH_VALUE>", JS_EVAL_TYPE_GLOBAL);
  if (JS_IsException(result)) {
    JSValue exc = JS_GetException(ctx);
    const char* msg = JS_ToCString(ctx, exc);
    std::string err = msg ? msg : "TRECH_VALUE bootstrap failed";
    if (msg) {
      JS_FreeCString(ctx, msg);
    }
    JS_FreeValue(ctx, exc);
    JS_FreeValue(ctx, result);
    throw std::runtime_error(err);
  }
  JS_FreeValue(ctx, result);
}

static JSValue parseConfigObject(JSContext* ctx, JSValueConst cfg, int depth = 0) {
  if (depth > 8) {
    return JS_ThrowTypeError(
        ctx, "TRECH_CONFIG nesting too deep; expected object, JSON string, or function result");
  }
  if (JS_IsFunction(ctx, cfg)) {
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue flowFactory = JS_GetPropertyStr(ctx, global, "TRECH_FLOW");
    JSValue argv[1] = {flowFactory};
    JSValue produced = JS_Call(ctx, cfg, global, 1, argv);
    JS_FreeValue(ctx, flowFactory);
    JS_FreeValue(ctx, global);
    if (JS_IsException(produced)) {
      return produced;
    }
    JSValue parsed = parseConfigObject(ctx, produced, depth + 1);
    JS_FreeValue(ctx, produced);
    return parsed;
  }
  if (JS_IsString(cfg)) {
    const char* raw = JS_ToCString(ctx, cfg);
    if (!raw) {
      return JS_ThrowTypeError(ctx, "TRECH_CONFIG JSON string is invalid");
    }
    JSValue parsed = JS_ParseJSON(ctx, raw, std::strlen(raw), "<TRECH_CONFIG>");
    JS_FreeCString(ctx, raw);
    return parsed;
  }
  if (JS_IsObject(cfg)) {
    return JS_DupValue(ctx, cfg);
  }
  return JS_ThrowTypeError(
      ctx, "TRECH_CONFIG must be a JSON string, object, or function returning one");
}

static void attachHookMetadata(JSContext* ctx, JSValue cfgObj, JSValueConst hooksValue) {
  if (!JS_IsObject(hooksValue)) {
    return;
  }
  JSPropertyEnum* props = nullptr;
  uint32_t propCount = 0;
  if (JS_GetOwnPropertyNames(ctx, &props, &propCount, hooksValue,
                             JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
    return;
  }
  std::vector<std::string> hookNames;
  hookNames.reserve(propCount);
  for (uint32_t i = 0; i < propCount; ++i) {
    JSAtom atom = props[i].atom;
    JSValue key = JS_AtomToString(ctx, atom);
    const char* keyStr = JS_ToCString(ctx, key);
    JSValue val = JS_GetProperty(ctx, hooksValue, atom);
    if (keyStr && JS_IsFunction(ctx, val)) {
      hookNames.emplace_back(keyStr);
    }
    JS_FreeValue(ctx, val);
    if (keyStr) {
      JS_FreeCString(ctx, keyStr);
    }
    JS_FreeValue(ctx, key);
    JS_FreeAtom(ctx, atom);
  }
  js_free(ctx, props);

  if (hookNames.empty()) {
    return;
  }

  JSValue hooksObj = JS_GetPropertyStr(ctx, cfgObj, "hooks");
  if (!JS_IsObject(hooksObj)) {
    JS_FreeValue(ctx, hooksObj);
    hooksObj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, cfgObj, "hooks", hooksObj);
    hooksObj = JS_GetPropertyStr(ctx, cfgObj, "hooks");
  }
  JSValue names = JS_NewArray(ctx);
  for (uint32_t i = 0; i < hookNames.size(); ++i) {
    JS_SetPropertyUint32(ctx, names, i, JS_NewString(ctx, hookNames[i].c_str()));
  }
  JS_SetPropertyStr(ctx, hooksObj, "registered", names);
  JS_FreeValue(ctx, hooksObj);
}

static JSValue jsTrechFieldError(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 3) return JS_ThrowTypeError(ctx, "TRECH_FIELD_ERROR requires actual, reference and spacing");
  JSValue pair = JS_NewArray(ctx);
  JS_SetPropertyUint32(ctx, pair, 0, JS_DupValue(ctx, argv[0]));
  JS_SetPropertyUint32(ctx, pair, 1, JS_DupValue(ctx, argv[1]));
  JSValue encoded = JS_JSONStringify(ctx, pair, JS_UNDEFINED, JS_UNDEFINED);
  JS_FreeValue(ctx, pair);
  if (JS_IsException(encoded)) return encoded;
  const char* bytes = JS_ToCString(ctx, encoded);
  double spacing = 0;
  const bool validSpacing = JS_IsNumber(argv[2]) && JS_ToFloat64(ctx, &spacing, argv[2]) == 0;
  try {
    if (!bytes || !validSpacing || std::strlen(bytes) > 8388608)
      throw std::invalid_argument("Invalid or oversized field-error arguments");
    const auto input = nlohmann::json::parse(bytes);
    for (const auto& values : input) {
      if (!values.is_array() || values.empty() || values.size() > 131072)
        throw std::invalid_argument("Field error requires bounded numeric arrays");
      for (const auto& value : values) if (!value.is_number())
        throw std::invalid_argument("Field error values must be numbers");
    }
    const auto result = scalarFieldError(input[0].get<std::vector<double>>(),
                                        input[1].get<std::vector<double>>(), spacing).dump();
    JS_FreeCString(ctx, bytes); JS_FreeValue(ctx, encoded);
    return JS_ParseJSON(ctx, result.c_str(), result.size(), "<scalar-field-error>");
  } catch (const std::exception& error) {
    if (bytes) JS_FreeCString(ctx, bytes);
    JS_FreeValue(ctx, encoded);
    return JS_ThrowTypeError(ctx, "TRECH_FIELD_ERROR: %s", error.what());
  }
}

static JSValue jsTrechFieldStatistics(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 2) return JS_ThrowTypeError(ctx, "TRECH_FIELD_STATS requires values and spacing");
  JSValue encoded = JS_JSONStringify(ctx, argv[0], JS_UNDEFINED, JS_UNDEFINED);
  if (JS_IsException(encoded)) return encoded;
  const char* bytes = JS_ToCString(ctx, encoded);
  double spacing = 0;
  const bool validSpacing = JS_ToFloat64(ctx, &spacing, argv[1]) == 0;
  try {
    if (!bytes || !validSpacing) throw std::invalid_argument("Invalid scalar-field arguments");
    const auto input = nlohmann::json::parse(bytes);
    if (!input.is_array() || input.size() > 131072) throw std::invalid_argument("Scalar field must be a bounded array");
    for (const auto& value : input) if (!value.is_number()) throw std::invalid_argument("Scalar field values must be numbers");
    const auto result = scalarFieldStatistics(input.get<std::vector<double>>(), spacing).dump();
    JS_FreeCString(ctx, bytes); JS_FreeValue(ctx, encoded);
    return JS_ParseJSON(ctx, result.c_str(), result.size(), "<scalar-field-statistics>");
  } catch (const std::exception& error) {
    if (bytes) JS_FreeCString(ctx, bytes);
    JS_FreeValue(ctx, encoded);
    return JS_ThrowTypeError(ctx, "TRECH_FIELD_STATS: %s", error.what());
  }
}

// Closed triangle-mesh geometry (TriangleMesh.hpp): enclosed volume, area and their vertex
// gradients. Numerical machinery only; the caller decides what the measures mean.
//   TRECH_MESH_CREATE({vertices: n, faces: [[a, b, c], ...], directions?: [[x, y, z], ...]}) -> id
//   TRECH_MESH_GEOMETRY(id, coordinates, volumeGradient?, areaGradient?) -> {volume, area}
// The topology is parsed and validated once; each geometry call reads only the coordinates
// (n radii for a radial mesh, 3n Cartesian values otherwise) and overwrites the given gradient
// arrays (typed or plain) in place.
static JSValue jsTrechMeshCreate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (argc < 1 || !state) return JS_ThrowTypeError(ctx, "TRECH_MESH_CREATE requires {vertices, faces}");
  JSValue encoded = JS_JSONStringify(ctx, argv[0], JS_UNDEFINED, JS_UNDEFINED);
  if (JS_IsException(encoded)) return encoded;
  const char* bytes = JS_ToCString(ctx, encoded);
  try {
    if (!bytes || std::strlen(bytes) > 67108864) throw std::invalid_argument("invalid or oversized mesh");
    const auto input = nlohmann::json::parse(bytes);
    if (!input.is_object() || !input.contains("vertices") || !input.contains("faces"))
      throw std::invalid_argument("mesh needs vertices and faces");
    const auto& count = input.at("vertices");
    if (!count.is_number_unsigned()) throw std::invalid_argument("vertices must be a vertex count");
    std::vector<trech::TriangleMesh::Face> faces;
    for (const auto& face : input.at("faces")) {
      if (!face.is_array() || face.size() != 3) throw std::invalid_argument("each face needs three vertex indices");
      trech::TriangleMesh::Face f{};
      for (std::size_t k = 0; k < 3; ++k) {
        if (!face[k].is_number_unsigned()) throw std::invalid_argument("face indices must be nonnegative integers");
        f[k] = face[k].get<std::size_t>();
      }
      faces.push_back(f);
    }
    std::vector<std::array<double, 3>> directions;
    if (input.contains("directions") && !input.at("directions").is_null()) {
      for (const auto& d : input.at("directions")) {
        if (!d.is_array() || d.size() != 3) throw std::invalid_argument("each direction needs three components");
        std::array<double, 3> v{};
        for (std::size_t k = 0; k < 3; ++k) {
          if (!d[k].is_number()) throw std::invalid_argument("direction components must be numbers");
          v[k] = d[k].get<double>();
        }
        directions.push_back(v);
      }
    }
    state->meshes.push_back(std::make_unique<trech::TriangleMesh>(count.get<std::size_t>(), std::move(faces),
                                                                  std::move(directions)));
    JS_FreeCString(ctx, bytes);
    JS_FreeValue(ctx, encoded);
    return JS_NewFloat64(ctx, static_cast<double>(state->meshes.size() - 1));
  } catch (const std::exception& error) {
    if (bytes) JS_FreeCString(ctx, bytes);
    JS_FreeValue(ctx, encoded);
    return JS_ThrowTypeError(ctx, "TRECH_MESH_CREATE: %s", error.what());
  }
}

static JSValue jsTrechMeshGeometry(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (argc < 2 || !state) return JS_ThrowTypeError(ctx, "TRECH_MESH_GEOMETRY requires a mesh id and coordinates");
  double id = -1;
  if (JS_ToFloat64(ctx, &id, argv[0]) != 0) return JS_EXCEPTION;
  if (!(id >= 0) || id != std::floor(id) || id >= static_cast<double>(state->meshes.size()))
    return JS_ThrowTypeError(ctx, "TRECH_MESH_GEOMETRY: unknown mesh id");
  const auto& mesh = *state->meshes[static_cast<std::size_t>(id)];
  const std::size_t n = mesh.coordinateCount();
  auto arrayLength = [&](JSValueConst value, std::size_t& out) -> bool {
    JSValue len = JS_GetPropertyStr(ctx, value, "length");
    double length = -1;
    const bool ok = JS_ToFloat64(ctx, &length, len) == 0;
    JS_FreeValue(ctx, len);
    if (!ok || !(length >= 0)) return false;
    out = static_cast<std::size_t>(length);
    return true;
  };
  std::size_t length = 0;
  if (!JS_IsObject(argv[1]) || !arrayLength(argv[1], length) || length != n)
    return JS_ThrowTypeError(ctx, "TRECH_MESH_GEOMETRY: coordinates need %zu values", n);
  std::vector<double> coordinates(n);
  for (std::size_t i = 0; i < n; ++i) {
    JSValue item = JS_GetPropertyUint32(ctx, argv[1], static_cast<std::uint32_t>(i));
    const int rc = JS_ToFloat64(ctx, &coordinates[i], item);
    JS_FreeValue(ctx, item);
    if (rc != 0) return JS_EXCEPTION;
  }
  auto wanted = [&](int index) {
    return argc > index && JS_IsObject(argv[index]);
  };
  for (int index : {2, 3}) {
    std::size_t outLength = 0;
    if (wanted(index) && (!arrayLength(argv[index], outLength) || outLength != n))
      return JS_ThrowTypeError(ctx, "TRECH_MESH_GEOMETRY: gradient arrays need %zu values", n);
  }
  std::vector<double> volumeGradient, areaGradient;
  trech::TriangleMesh::Measures measures;
  try {
    measures = mesh.measure(coordinates, wanted(2) ? &volumeGradient : nullptr,
                            wanted(3) ? &areaGradient : nullptr);
  } catch (const std::exception& error) {
    return JS_ThrowTypeError(ctx, "TRECH_MESH_GEOMETRY: %s", error.what());
  }
  const std::pair<int, const std::vector<double>*> outputs[2] = {{2, &volumeGradient}, {3, &areaGradient}};
  for (const auto& [index, values] : outputs) {
    if (!wanted(index)) continue;
    for (std::size_t i = 0; i < n; ++i)
      if (JS_SetPropertyUint32(ctx, argv[index], static_cast<std::uint32_t>(i), JS_NewFloat64(ctx, (*values)[i])) < 0)
        return JS_EXCEPTION;
  }
  JSValue result = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, result, "volume", JS_NewFloat64(ctx, measures.volume));
  JS_SetPropertyStr(ctx, result, "area", JS_NewFloat64(ctx, measures.area));
  return result;
}

// Umbrella Laplacian of one value per vertex of a registered mesh (TriangleMesh::umbrella):
//   TRECH_MESH_UMBRELLA(id, values, laplacian?, halfGradient?) -> smoothness (sum of lap^2)
// The given arrays (typed or plain, one value per vertex) are overwritten in place;
// halfGradient_i = lap_i - sum over neighbours j of lap_j / |N(j)|.
static JSValue jsTrechMeshUmbrella(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  if (argc < 2 || !state) return JS_ThrowTypeError(ctx, "TRECH_MESH_UMBRELLA requires a mesh id and values");
  double id = -1;
  if (JS_ToFloat64(ctx, &id, argv[0]) != 0) return JS_EXCEPTION;
  if (!(id >= 0) || id != std::floor(id) || id >= static_cast<double>(state->meshes.size()))
    return JS_ThrowTypeError(ctx, "TRECH_MESH_UMBRELLA: unknown mesh id");
  const auto& mesh = *state->meshes[static_cast<std::size_t>(id)];
  const std::size_t n = mesh.vertexCount();
  auto arrayLength = [&](JSValueConst value, std::size_t& out) -> bool {
    JSValue len = JS_GetPropertyStr(ctx, value, "length");
    double length = -1;
    const bool ok = JS_ToFloat64(ctx, &length, len) == 0;
    JS_FreeValue(ctx, len);
    if (!ok || !(length >= 0)) return false;
    out = static_cast<std::size_t>(length);
    return true;
  };
  std::size_t length = 0;
  if (!JS_IsObject(argv[1]) || !arrayLength(argv[1], length) || length != n)
    return JS_ThrowTypeError(ctx, "TRECH_MESH_UMBRELLA: values need %zu entries", n);
  std::vector<double> values(n);
  for (std::size_t i = 0; i < n; ++i) {
    JSValue item = JS_GetPropertyUint32(ctx, argv[1], static_cast<std::uint32_t>(i));
    const int rc = JS_ToFloat64(ctx, &values[i], item);
    JS_FreeValue(ctx, item);
    if (rc != 0) return JS_EXCEPTION;
  }
  auto wanted = [&](int index) { return argc > index && JS_IsObject(argv[index]); };
  for (int index : {2, 3}) {
    std::size_t outLength = 0;
    if (wanted(index) && (!arrayLength(argv[index], outLength) || outLength != n))
      return JS_ThrowTypeError(ctx, "TRECH_MESH_UMBRELLA: output arrays need %zu entries", n);
  }
  std::vector<double> laplacian, halfGradient;
  double smoothness = 0.0;
  try {
    smoothness = mesh.umbrella(values, wanted(2) ? &laplacian : nullptr, wanted(3) ? &halfGradient : nullptr);
  } catch (const std::exception& error) {
    return JS_ThrowTypeError(ctx, "TRECH_MESH_UMBRELLA: %s", error.what());
  }
  const std::pair<int, const std::vector<double>*> outputs[2] = {{2, &laplacian}, {3, &halfGradient}};
  for (const auto& [index, out] : outputs) {
    if (!wanted(index)) continue;
    for (std::size_t i = 0; i < n; ++i)
      if (JS_SetPropertyUint32(ctx, argv[index], static_cast<std::uint32_t>(i), JS_NewFloat64(ctx, (*out)[i])) < 0)
        return JS_EXCEPTION;
  }
  return JS_NewFloat64(ctx, smoothness);
}

// Inspect supplied, calibrated interface recordings. Format checks do not certify
// experimental accuracy and do not infer surfaces from inventories or photographs.
static JSValue jsTrechInterfaceSequence(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 1) return JS_ThrowTypeError(ctx, "TRECH_INTERFACE_SEQUENCE requires a recording");
  JSValue encoded = JS_JSONStringify(ctx, argv[0], JS_UNDEFINED, JS_UNDEFINED);
  if (JS_IsException(encoded)) return encoded;
  const char* bytes = JS_ToCString(ctx, encoded);
  try {
    if (!bytes || std::strlen(bytes) > 16777216) throw std::invalid_argument("Invalid or oversized interface recording");
    auto data = nlohmann::json::parse(bytes);
    auto require = [](bool ok, const char* message) {if (!ok) throw std::invalid_argument(message);};
    auto text = [](const nlohmann::json& value) {
      return value.is_string() && value.get<std::string>().size() <= 8192 &&
             value.get<std::string>().find_first_not_of(" \t\r\n") != std::string::npos;
    };
    auto finite = [](const nlohmann::json& value) {
      return value.is_number() && std::isfinite(value.get<double>());
    };
    require(data.at("schema") == "trech_interface_sequence_v1", "Unknown interface schema");
    const auto& source = data.at("source");
    require(source.at("kind") == "independent_measurement", "Only independent measured interface recordings are supported");
    for (const auto* name : {"citation", "method", "license"})
      require(text(source.at(name)), "Interface source/citation/method/license must be explicit");
    const auto& calibration = data.at("calibration");
    require(calibration.at("length_unit") == "um", "Interface coordinates must be calibrated in um");
    for (const auto* name : {"spatial_uncertainty_um", "time_uncertainty_s"})
      require(finite(calibration.at(name)) && calibration.at(name).get<double>() >= 0,
              "Interface calibration uncertainty must be finite and nonnegative");
    const auto& validation = data.at("validation");
    require(text(validation.at("method")) && text(validation.at("reference")), "Interface validation basis required");
    const auto& metrics = validation.at("metrics");
    require(metrics.is_object() && !metrics.empty(), "Interface validation metrics required");
    for (const auto& value : metrics) require(finite(value), "Interface validation metrics must be finite numbers");
    auto& frames = data.at("frames");
    require(frames.is_array() && !frames.empty() && frames.size() <= 500, "Interface frames must be bounded and nonempty");
    double previous = -1;
    std::size_t totalVertices = 0, totalTriangles = 0;
    for (const auto& frame : frames) {
      require(frame.dump().size() <= 2097152, "Interface frame exceeds bounded emit size");
      const auto& time = frame.at("time_s");
      require(finite(time) && time.get<double>() >= 0 && time.get<double>() > previous,
              "Interface timestamps must increase strictly in physical seconds");
      previous = time.get<double>();
      const auto& vertices = frame.at("vertices");
      const auto& triangles = frame.at("triangles");
      require(vertices.is_array() && vertices.size() >= 3 && triangles.is_array() && !triangles.empty(), "Interface mesh required");
      totalVertices += vertices.size(); totalTriangles += triangles.size();
      require(totalVertices <= 200000 && totalTriangles <= 400000, "Interface recording exceeds bounded mesh size");
      for (const auto& v : vertices) {
        require(v.is_array() && v.size() == 3, "Interface vertices must be 3D");
        for (const auto& c : v) require(finite(c), "Interface coordinates must be finite numbers");
      }
      for (const auto& triangle : triangles) {
        require(triangle.is_array() && triangle.size() == 3, "Interface triangles require three indices");
        std::size_t index[3];
        for (int k = 0; k < 3; ++k) {
          require(triangle[k].is_number_integer() && triangle[k].get<double>() >= 0 &&
                  triangle[k].get<double>() < vertices.size(), "Invalid interface triangle index");
          index[k] = triangle[k].get<std::size_t>();
        }
        double a[3], b[3];
        for (int k = 0; k < 3; ++k) {
          a[k] = vertices[index[1]][k].get<double>() - vertices[index[0]][k].get<double>();
          b[k] = vertices[index[2]][k].get<double>() - vertices[index[0]][k].get<double>();
        }
        const double area = std::hypot(std::hypot(a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2]), a[0]*b[1]-a[1]*b[0]);
        require(std::isfinite(area) && area > 0, "Degenerate interface triangle");
      }
    }
    data["inspection"] = {{"format_validated", true}, {"physical_accuracy_verified", false}};
    const auto result = data.dump();
    JS_FreeCString(ctx, bytes); JS_FreeValue(ctx, encoded);
    return JS_ParseJSON(ctx, result.c_str(), result.size(), "<interface-recording>");
  } catch (const std::exception& error) {
    if (bytes) JS_FreeCString(ctx, bytes);
    JS_FreeValue(ctx, encoded);
    return JS_ThrowTypeError(ctx, "TRECH_INTERFACE_SEQUENCE: %s", error.what());
  }
}

static JSValue jsTrechReadJson(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                             JSValueConst* argv) {
  if (argc < 1 || !JS_IsString(argv[0])) return JS_ThrowTypeError(ctx, "TRECH_READ_JSON requires a string path");
  const char* raw = JS_ToCString(ctx, argv[0]);
  if (!raw) return JS_EXCEPTION;
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  const auto path = resolveIncludePath(state, raw);
  JS_FreeCString(ctx, raw);
  try {
    const auto bytes = readFile(path);
    const auto absolute = std::filesystem::absolute(path).lexically_normal().string();
    if (state->sourceDigests.emplace(absolute, sha256Hex(bytes)).second)
      state->dataFiles.push_back(absolute);
    return JS_ParseJSON(ctx, bytes.c_str(), bytes.size(), path.c_str());
  } catch (const std::exception& error) {
    return JS_ThrowReferenceError(ctx, "TRECH_READ_JSON: %s", error.what());
  }
}

// The same bundle loader serves CLI/library roots and nested TRECH_INCLUDE calls.
// Companions register lazy declarations before physics; no companion is required
// for user-authored legacy single-file experiments.
static JSValue evalScenarioSource(JSContext* ctx, JsRuntimeState* state,
                                  const std::string& path) {
  auto evaluate = [&](const std::string& source) -> JSValue {
    std::string code;
    try { code = readFile(source); }
    catch (const std::exception& error) {
      return JS_ThrowReferenceError(ctx, "%s", error.what());
    }
    const auto absolute = std::filesystem::absolute(source).lexically_normal().string();
    if (std::find(state->sourceFiles.begin(), state->sourceFiles.end(), absolute) == state->sourceFiles.end())
      state->sourceFiles.push_back(absolute);
    state->sourceDigests.emplace(absolute, sha256Hex(code));
    state->includeStack.push_back(source);
    JSValue result = JS_Eval(ctx, code.c_str(), code.size(), source.c_str(), JS_EVAL_TYPE_GLOBAL);
    state->includeStack.pop_back();
    return result;
  };
  const std::filesystem::path root(path);
  const auto stem = root.stem().string();
  const auto role = root.stem().extension();
  const bool companion = role == ".view" || role == ".ui" || role == ".validation";
  if (root.extension() != ".js" || companion) return evaluate(path);
  auto sibling = [&](const char* role) {
    return (root.parent_path() / (stem + role + ".js")).string();
  };
  // Keep this bundle's descriptor across nested scenario includes.
  JSValue descriptor = JS_UNDEFINED;
  for (const char* role : {".ui", ".view", ".validation"}) {
    const auto source = sibling(role);
    if (!std::filesystem::exists(source)) continue;
    const bool wrapValidation = std::string(role) == ".validation" && trech::trace::active();
    if (wrapValidation) {
      static constexpr const char kMark[] = "TRECH_TRACE.__markCompanion()";
      JSValue marked = JS_Eval(ctx, kMark, sizeof(kMark) - 1, "<trech-trace-companion>", JS_EVAL_TYPE_GLOBAL);
      if (JS_IsException(marked)) { JS_FreeValue(ctx, descriptor); return marked; }
      JS_FreeValue(ctx, marked);
    }
    JSValue result = evaluate(source);
    if (JS_IsException(result)) { JS_FreeValue(ctx, descriptor); return result; }
    JS_FreeValue(ctx, result);
    // While tracing, a validation companion's functions run under the "validation" role, so the
    // engine methods it grades and the reference laws it runs are not counted as the scenario's
    // own path: those under TRECH_CHECKS[<stem>] and those it registered under any other key.
    // Untraced runs never install the wrapper.
    if (wrapValidation) {
      const std::string wrap = "TRECH_TRACE.__wrapCompanion(" + nlohmann::json(stem).dump() + ", \"validation\")";
      JSValue wrapped = JS_Eval(ctx, wrap.c_str(), wrap.size(), "<trech-trace-companion>", JS_EVAL_TYPE_GLOBAL);
      if (JS_IsException(wrapped)) { JS_FreeValue(ctx, descriptor); return wrapped; }
      JS_FreeValue(ctx, wrapped);
    }
    if (std::string(role) == ".ui") {
      JSValue global = JS_GetGlobalObject(ctx);
      descriptor = JS_GetPropertyStr(ctx, global, "TRECH_UI_DESCRIPTOR");
      JS_FreeValue(ctx, global);
    }
  }
  JSValue result = evaluate(path);
  if (!JS_IsException(result) && JS_IsFunction(ctx, descriptor)) {
    JS_FreeValue(ctx, result);
    state->includeStack.push_back(sibling(".ui"));
    result = JS_Call(ctx, descriptor, JS_UNDEFINED, 0, nullptr);
    state->includeStack.pop_back();
  }
  JS_FreeValue(ctx, descriptor);
  return result;
}

static JSValue jsTrechInclude(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                              JSValueConst* argv) {
  if (argc < 1) {
    return JS_ThrowTypeError(ctx, "TRECH_INCLUDE requires a path");
  }
  const char* rawPath = JS_ToCString(ctx, argv[0]);
  if (!rawPath) {
    return JS_ThrowTypeError(ctx, "TRECH_INCLUDE path must be a string");
  }
  std::string includePath = rawPath;
  JS_FreeCString(ctx, rawPath);

  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  const std::string resolved = resolveIncludePath(state, includePath);

  return evalScenarioSource(ctx, state, resolved);
}

static JSValue jsTrechPubChem(JSContext* ctx, JSValueConst /*this_val*/, int argc,
                              JSValueConst* argv) {
  if (argc < 1) {
    return JS_ThrowTypeError(ctx, "TRECH_PUBCHEM requires a compound name");
  }
  const char* rawName = JS_ToCString(ctx, argv[0]);
  if (!rawName) {
    return JS_ThrowTypeError(ctx, "TRECH_PUBCHEM name must be a string");
  }
  std::string name = rawName;
  JS_FreeCString(ctx, rawName);

  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  std::filesystem::path resolved;
  std::string json;
  try {
    json = readPubChemCompoundJson(state, name, resolved);
  } catch (const std::exception& ex) {
    return JS_ThrowReferenceError(ctx, "%s", ex.what());
  }

  JSValue parsed = JS_ParseJSON(ctx, json.c_str(), json.size(), resolved.string().c_str());
  if (JS_IsException(parsed)) {
    JS_FreeValue(ctx, parsed);
    return JS_ThrowSyntaxError(ctx, "TRECH_PUBCHEM cache JSON invalid: %s",
                               resolved.string().c_str());
  }
  if (state) {
    // The bytes this run read, for provenance (`pubchem_inputs`).
    state->pubchemReads.emplace(name, nlohmann::json{{"file", resolved.filename().string()},
                                                     {"bytes", json.size()},
                                                     {"sha256", sha256Hex(json)}});
  }
  return parsed;
}

// ---- Engine trace (trech/core/Trace.hpp) -------------------------------------------------
// Observation only: nothing here changes a ctx result, an RNG stream, an emit or the config.
// When tracing is off, dispatchHook installs the plain ctx functions (no wrapper at all).

static nlohmann::json traceJsonOf(JSContext* ctx, JSValueConst value) {
  if (JS_IsUndefined(value)) return nullptr;
  const std::string text = jsonStringifyValue(ctx, value);
  if (text.empty()) {
    JS_FreeValue(ctx, JS_GetException(ctx));  // a value JSON cannot hold: drop, keep running
    return "<unserializable>";
  }
  auto parsed = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
  return parsed.is_discarded() ? nlohmann::json("<unserializable>") : parsed;
}

static bool traceBoolProperty(JSContext* ctx, JSValueConst object, const char* name, bool* out) {
  JSValue v = JS_GetPropertyStr(ctx, object, name);
  const bool found = JS_IsBool(v);
  if (found) *out = JS_ToBool(ctx, v) > 0;
  JS_FreeValue(ctx, v);
  return found;
}

static bool traceNumberProperty(JSContext* ctx, JSValueConst object, const char* name, double* out) {
  JSValue v = JS_GetPropertyStr(ctx, object, name);
  const bool found = JS_IsNumber(v) && JS_ToFloat64(ctx, out, v) == 0;
  JS_FreeValue(ctx, v);
  return found;
}

// Attribution outcome of one ctx.* inference call, read from the result's own metadata:
//   engine               an engine result (learned inference / engine-owned method)
//   engine_extrapolated  an engine result produced outside its trained domain
//   engine_not_ran       an object came back but no engine stage ran (ran:false, 0 stages)
//   null_strict          null because strict determinism disables inference
//   null_unavailable     null in predictive mode (undeclared/unloaded model, nothing to run)
//   error                the call threw
static const char* traceOutcome(JSContext* ctx, JsRuntimeState* state, JSValueConst result) {
  if (JS_IsException(result)) return "error";
  if (JS_IsNull(result) || JS_IsUndefined(result)) {
    return normalizeDeterminismMode(state->activeHookContext.determinismMode) == "predictive"
               ? "null_unavailable"
               : "null_strict";
  }
  if (!JS_IsObject(result)) return "engine";
  JSValue cascadeMeta = JS_GetPropertyStr(ctx, result, "__cascade");
  const bool hasCascadeMeta = JS_IsObject(cascadeMeta);
  JSValueConst meta = hasCascadeMeta ? cascadeMeta : result;
  const char* outcome = "engine";
  bool flag = true;
  double n = 0.0;
  if ((traceBoolProperty(ctx, meta, "ran", &flag) && !flag) ||
      (traceNumberProperty(ctx, meta, "stagesRun", &n) && n == 0.0) ||
      (traceNumberProperty(ctx, meta, "levelsRun", &n) && n == 0.0)) {
    outcome = "engine_not_ran";
  } else if ((traceNumberProperty(ctx, meta, "stagesExtrapolating", &n) && n > 0.0) ||
             (traceNumberProperty(ctx, meta, "outOfDomainInferences", &n) && n > 0.0)) {
    outcome = "engine_extrapolated";
  } else {
    JSValue coverage = JS_GetPropertyStr(ctx, result, "__coverage");
    if (JS_IsObject(coverage) && traceBoolProperty(ctx, coverage, "inDomain", &flag) && !flag) {
      outcome = "engine_extrapolated";
    }
    JS_FreeValue(ctx, coverage);
  }
  JS_FreeValue(ctx, cascadeMeta);
  return outcome;
}

static bool traceEngineBacked(const char* outcome) {
  return std::strcmp(outcome, "engine") == 0 || std::strcmp(outcome, "engine_extrapolated") == 0;
}

template <JSCFunction* Inner, const char* Call>
static JSValue jsTracedCall(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv) {
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  JSValue result = Inner(ctx, thisVal, argc, argv);
  if (!state || !trech::trace::active()) return result;
  const char* outcome = traceOutcome(ctx, state, result);
  // A call made under a purpose role (a validation companion grading engine methods) is tallied
  // under that role; it never makes the hook's own emits count as engine-backed.
  if (trech::trace::role().empty()) {
    state->callEngineCalls += 1;
    if (traceEngineBacked(outcome)) state->callEngineBacked += 1;
  }
  trech::trace::countCall(Call, outcome);
  if (trech::trace::enabled(trech::trace::Level::Trace, Call)) {
    const std::size_t budget = trech::trace::options().maxDigestBytes;
    nlohmann::json data = {{"outcome", outcome},
                           {"mode", normalizeDeterminismMode(state->activeHookContext.determinismMode)}};
    if (argc > 0 && JS_IsString(argv[0])) {
      const char* raw = JS_ToCString(ctx, argv[0]);
      if (raw) {
        data["name"] = raw;
        JS_FreeCString(ctx, raw);
      }
      if (argc > 1 && !JS_IsUndefined(argv[1])) {
        data["args"] = trech::trace::digest(traceJsonOf(ctx, argv[1]), budget);
      }
    } else if (argc > 0) {
      data["args"] = trech::trace::digest(traceJsonOf(ctx, argv[0]), budget);
    }
    if (!JS_IsException(result)) {
      data["result"] = trech::trace::digest(traceJsonOf(ctx, result), budget);
    }
    trech::trace::record(trech::trace::Level::Trace, Call, std::string("ctx.") + Call, std::move(data));
  }
  return result;
}

static nlohmann::json traceLogPayload(JSContext* ctx, int argc, JSValueConst* argv, int index) {
  if (argc <= index || JS_IsUndefined(argv[index])) return nullptr;
  return trech::trace::digest(traceJsonOf(ctx, argv[index]), trech::trace::options().maxDigestBytes);
}

static std::string traceStringArg(JSContext* ctx, int argc, JSValueConst* argv, int index,
                                  const char* fallback) {
  if (argc <= index) return fallback;
  const char* raw = JS_ToCString(ctx, argv[index]);
  if (!raw) {
    JS_FreeValue(ctx, JS_GetException(ctx));
    return fallback;
  }
  std::string out = raw;
  JS_FreeCString(ctx, raw);
  return out;
}

// ctx.log(message, data?) / TRECH_LOG(message, data?): a scenario's own note in the engine
// trace (category `scenario`, info level). A no-op when tracing is off; never returns a value.
static JSValue jsTraceLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (!trech::trace::enabled(trech::trace::Level::Info, "scenario")) return JS_UNDEFINED;
  trech::trace::record(trech::trace::Level::Info, "scenario", traceStringArg(ctx, argc, argv, 0, ""),
                       traceLogPayload(ctx, argc, argv, 1));
  return JS_UNDEFINED;
}

// ctx.authored(law, detail?): the scenario declares that the value it is about to use comes
// from a law it authored (a residual law, a fallback after a null engine result, a forced
// reference). Counted per law in the run summary; one debug record per call. A no-op when off.
static JSValue jsTraceAuthored(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (!trech::trace::active()) return JS_UNDEFINED;
  auto* state = static_cast<JsRuntimeState*>(JS_GetContextOpaque(ctx));
  const std::string law = traceStringArg(ctx, argc, argv, 0, "unnamed");
  const std::size_t uses = trech::trace::countAuthored(law);
  if (state && trech::trace::role().empty()) state->callAuthored += 1;
  // Every use is counted; records are thinned to uses 1, 2, 4, 8, ... so a law called in an
  // inner loop (a reference solver's step) cannot fill the category cap.
  const bool powerOfTwo = uses != 0 && (uses & (uses - 1)) == 0;
  if (powerOfTwo && trech::trace::enabled(trech::trace::Level::Debug, "authored")) {
    nlohmann::json data = {{"uses", uses}};
    if (argc > 1 && !JS_IsUndefined(argv[1])) data["detail"] = traceLogPayload(ctx, argc, argv, 1);
    trech::trace::record(trech::trace::Level::Debug, "authored", law, std::move(data));
  }
  return JS_UNDEFINED;
}

// TRECH_FORMAL_LAWS.record (js/trech_formal_laws.js): one JSON LawCheck record from a validation
// companion into the run's law_checks (trech::formal::recordRunCheck, origin "validation").
// Recording is observation only: it never touches physics, RNG or emits.
static JSValue jsFormalRecord(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 1) return JS_ThrowTypeError(ctx, "__TRECH_FORMAL_RECORD needs a JSON record");
  const char* bytes = JS_ToCString(ctx, argv[0]);
  if (!bytes) return JS_EXCEPTION;
  const nlohmann::json j = nlohmann::json::parse(bytes, nullptr, false);
  JS_FreeCString(ctx, bytes);
  if (!j.is_object() || j.value("role", "") != "validation" || !j.contains("law") || !j["law"].is_string())
    return JS_ThrowTypeError(ctx, "law-check record must be a validation record with a law");
  trech::formal::LawCheck check;
  check.law = j["law"].get<std::string>();
  check.leanDeclaration = j.value("lean_declaration", "");
  check.kind = j.value("kind", "");
  check.samples = j.value("samples", std::size_t{0});
  check.violations = j.value("violations", std::size_t{0});
  check.maxAbsError = j.contains("max_abs_error") && j["max_abs_error"].is_number()
                          ? j["max_abs_error"].get<double>()
                          : std::numeric_limits<double>::quiet_NaN();
  check.tolerance = j.contains("tolerance") && j["tolerance"].is_number() ? j["tolerance"].get<double>() : 0.0;
  check.relativeTolerance = j.contains("relative_tolerance") && j["relative_tolerance"].is_number()
                                ? j["relative_tolerance"].get<double>()
                                : 0.0;
  check.passed = j.value("passed", false);
  check.detail = j.value("detail", "");
  trech::formal::recordRunCheck(check, "validation");
  return JS_TRUE;
}

static constexpr char kTracePredict[] = "predict";
static constexpr char kTraceCascade[] = "cascade";
static constexpr char kTraceEvolve[] = "evolve";
static constexpr char kTraceDetectDomains[] = "detectDomains";
static constexpr char kTraceLearnDomains[] = "learnDomains";
static constexpr char kTraceEvolveField[] = "evolveField";
static constexpr char kTraceEvolveSolid[] = "evolveSolid";
static constexpr char kTraceReact[] = "react";
static constexpr char kTraceInteract[] = "interact";
static constexpr char kTraceLift[] = "lift";

// Installs one inference entry point on ctx: traced when the engine trace is active.
template <JSCFunction* Inner, const char* Call>
static void setInferenceFunction(JSContext* ctx, JSValueConst contextObj, int length, bool traced) {
  JS_SetPropertyStr(ctx, contextObj, Call,
                    JS_NewCFunction(ctx, traced ? &jsTracedCall<Inner, Call> : Inner, Call, length));
}

// ---- TRECH_TRACE: the script logging and tracing API ----------------------------------------
// The same functions exist in every host that evaluates TRECH JavaScript: QuickJS and V8 (this
// host code, shared by both engines), the Node model-definition loader (tools/ml/lib/load.js)
// and plain Node through js/trech_trace.js. Nothing here returns engine state, wall time or
// anything a script could feed back into a result: every primitive returns undefined, a boolean,
// the configured level name or an opaque span id.

static trech::trace::Level traceLevelArg(JSContext* ctx, int argc, JSValueConst* argv, int index) {
  const std::string name = traceStringArg(ctx, argc, argv, index, "info");
  try {
    const auto level = trech::trace::parseLevel(name);
    return level == trech::trace::Level::Off ? trech::trace::Level::Info : level;
  } catch (const std::exception&) {
    return trech::trace::Level::Info;
  }
}

// __TRECH_TRACE_RECORD(level, category, message, data?, severity?)
static JSValue jsTraceRecord(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const auto level = traceLevelArg(ctx, argc, argv, 0);
  const std::string category = traceStringArg(ctx, argc, argv, 1, "script");
  const std::string severity = argc > 4 && !JS_IsUndefined(argv[4]) ? traceStringArg(ctx, argc, argv, 4, "") : "";
  const bool loud = severity == "warn" || severity == "error";
  if (!loud && !trech::trace::enabled(level, category)) return JS_UNDEFINED;
  trech::trace::record(level, category, traceStringArg(ctx, argc, argv, 2, ""),
                       traceLogPayload(ctx, argc, argv, 3), severity);
  return JS_UNDEFINED;
}

// __TRECH_TRACE_ENABLED(level, category) -> boolean: lets a script skip building a payload.
static JSValue jsTraceEnabled(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  return JS_NewBool(ctx, trech::trace::enabled(traceLevelArg(ctx, argc, argv, 0),
                                               traceStringArg(ctx, argc, argv, 1, "script")));
}

// __TRECH_TRACE_LEVEL() -> "off" | "summary" | "info" | "debug" | "trace"
static JSValue jsTraceLevel(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  return JS_NewString(ctx, trech::trace::levelName(trech::trace::options().level));
}

// __TRECH_TRACE_COUNT(name, amount)
static JSValue jsTraceCount(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (!trech::trace::active()) return JS_UNDEFINED;
  double amount = 1.0;
  if (argc > 1 && JS_IsNumber(argv[1])) JS_ToFloat64(ctx, &amount, argv[1]);
  trech::trace::countScript(traceStringArg(ctx, argc, argv, 0, "unnamed"), amount);
  return JS_UNDEFINED;
}

// __TRECH_TRACE_SPAN_BEGIN(category, name) -> opaque id (0 when not recorded)
static JSValue jsTraceSpanBegin(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (!trech::trace::active()) return JS_NewInt32(ctx, 0);
  const auto id = trech::trace::spanBegin(traceStringArg(ctx, argc, argv, 0, "script"),
                                          traceStringArg(ctx, argc, argv, 1, "span"));
  return JS_NewFloat64(ctx, static_cast<double>(id));
}

// __TRECH_TRACE_ROLE(role) -> previous role: sets the purpose role of the code that runs next on
// this thread ("" clears it). The bootstrap's TRECH_TRACE.role(role, fn) restores it in a finally.
static JSValue jsTraceRole(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  try {
    const std::string previous = trech::trace::setRole(traceStringArg(ctx, argc, argv, 0, ""));
    return JS_NewString(ctx, previous.c_str());
  } catch (const std::exception& error) {
    return JS_ThrowTypeError(ctx, "TRECH_TRACE.role: %s", error.what());
  }
}

// __TRECH_TRACE_SPAN_END(id, data?)
static JSValue jsTraceSpanEnd(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  double id = 0.0;
  if (argc < 1 || !JS_IsNumber(argv[0]) || JS_ToFloat64(ctx, &id, argv[0]) != 0 || id <= 0.0) {
    return JS_UNDEFINED;
  }
  trech::trace::spanEnd(static_cast<std::uint64_t>(id), traceLogPayload(ctx, argc, argv, 1));
  return JS_UNDEFINED;
}

static constexpr const char* kTrechTraceBootstrap = R"JS(
(function(global) {
  var record = global.__TRECH_TRACE_RECORD;
  var enabled = global.__TRECH_TRACE_ENABLED;
  function text(value) {
    if (typeof value === "string") return value;
    if (value === undefined) return "undefined";
    if (value !== null && typeof value === "object") {
      try { return JSON.stringify(value); } catch (e) { return String(value); }
    }
    return String(value);
  }
  function channel(category) {
    category = String(category === undefined ? "script" : category);
    function at(level, severity) {
      return function(message, data) { record(level, category, text(message), data, severity); };
    }
    var api = {
      category: category,
      info: at("info", ""),
      log: at("info", ""),
      debug: at("debug", ""),
      trace: at("trace", ""),
      warn: at("info", "warn"),
      error: at("info", "error"),
      enabled: function(level) { return enabled(level === undefined ? "info" : String(level), category); },
      count: function(name, amount) {
        global.__TRECH_TRACE_COUNT(category + "." + String(name), amount === undefined ? 1 : Number(amount));
      },
      span: function(name, fn, data) {
        if (typeof fn !== "function") throw new TypeError("TRECH_TRACE.span(name, fn) needs a function");
        var id = global.__TRECH_TRACE_SPAN_BEGIN(category, String(name));
        try { return fn(); } finally { global.__TRECH_TRACE_SPAN_END(id, data); }
      }
    };
    return api;
  }
  var root = channel("script");
  var ROLES = ["validation", "reference", "teacher", "forced"];
  root.channel = function(category) { return Object.freeze(channel(category)); };
  root.level = function() { return global.__TRECH_TRACE_LEVEL(); };
  root.authored = function(law, detail) { global.__TRECH_TRACE_AUTHORED(law, detail); };
  // role(role, fn): runs fn as validation/reference/teacher/forced code. Its ctx calls and
  // authored laws are counted under `roles`, off the scenario's own path. With the trace off it
  // only calls fn.
  root.role = function(role, fn) {
    if (typeof fn !== "function") throw new TypeError("TRECH_TRACE.role(role, fn) needs a function");
    // Checked with the trace off too, so a wrong label fails the same way in every run.
    if (ROLES.indexOf(String(role)) < 0) {
      throw new TypeError("TRECH_TRACE.role: unknown role '" + role + "' (expected " + ROLES.join(", ") + ")");
    }
    if (global.__TRECH_TRACE_LEVEL() === "off") return fn();
    var previous = global.__TRECH_TRACE_ROLE(String(role));
    try { return fn(); } finally { global.__TRECH_TRACE_ROLE(previous); }
  };
  // A validation companion may register its checks under any TRECH_CHECKS key, not only its
  // scenario's stem. The host marks the registry before it loads the companion
  // (__markCompanion), then wraps in role(role, ...) every function the companion added under
  // any key, plus every function of the stem's entry (__wrapCompanion). Functions that were
  // already there (a library or an earlier companion) keep their own role. Called only while
  // tracing.
  var companionMark = null;
  function checkFunctions(entry) {
    var names = {};
    if (entry && typeof entry === "object") {
      Object.keys(entry).forEach(function(name) {
        if (typeof entry[name] === "function") names[name] = entry[name];
      });
    }
    return names;
  }
  root.__markCompanion = function() {
    companionMark = {};
    var registry = global.TRECH_CHECKS;
    if (registry && typeof registry === "object") {
      Object.keys(registry).forEach(function(key) { companionMark[key] = checkFunctions(registry[key]); });
    }
  };
  root.__wrapCompanion = function(key, role) {
    var registry = global.TRECH_CHECKS;
    var mark = companionMark;
    companionMark = null;
    if (!registry || typeof registry !== "object") return 0;
    var n = 0;
    Object.keys(registry).forEach(function(entryKey) {
      var checks = registry[entryKey];
      if (!checks || typeof checks !== "object") return;
      var before = mark ? (mark[entryKey] || {}) : null;
      // Without a mark only the stem's entry is wrapped (the original contract).
      if (!mark && entryKey !== key) return;
      Object.keys(checks).forEach(function(name) {
        var fn = checks[name];
        if (typeof fn !== "function" || fn.__trechRole) return;
        if (entryKey !== key && before[name] === fn) return;
        var wrapped = function() {
          var self = this, args = arguments;
          return root.role(role, function() { return fn.apply(self, args); });
        };
        wrapped.__trechRole = role;
        checks[name] = wrapped;
        n++;
      });
    });
    return n;
  };
  root.host = "trech";
  global.TRECH_TRACE = Object.freeze(root);
  // console.* routes into the trace (category "console") on QuickJS and V8 alike, so a script
  // logs the same way in Node, in the browser and in TRECH. warn/error reach stderr even with
  // the trace off.
  function consoleAt(level, severity) {
    return function() {
      var parts = [];
      for (var i = 0; i < arguments.length; i++) parts.push(text(arguments[i]));
      record(level, "console", parts.join(" "), undefined, severity);
    };
  }
  global.console = Object.freeze({
    log: consoleAt("info", ""), info: consoleAt("info", ""), debug: consoleAt("debug", ""),
    trace: consoleAt("trace", ""), warn: consoleAt("info", "warn"), error: consoleAt("info", "error")
  });
})(globalThis);
)JS";

static void installTraceHelpers(JSContext* ctx) {
  JSValue global = JS_GetGlobalObject(ctx);
  JS_SetPropertyStr(ctx, global, "__TRECH_TRACE_RECORD", JS_NewCFunction(ctx, jsTraceRecord, "__TRECH_TRACE_RECORD", 5));
  JS_SetPropertyStr(ctx, global, "__TRECH_TRACE_ENABLED", JS_NewCFunction(ctx, jsTraceEnabled, "__TRECH_TRACE_ENABLED", 2));
  JS_SetPropertyStr(ctx, global, "__TRECH_TRACE_LEVEL", JS_NewCFunction(ctx, jsTraceLevel, "__TRECH_TRACE_LEVEL", 0));
  JS_SetPropertyStr(ctx, global, "__TRECH_TRACE_COUNT", JS_NewCFunction(ctx, jsTraceCount, "__TRECH_TRACE_COUNT", 2));
  JS_SetPropertyStr(ctx, global, "__TRECH_TRACE_ROLE", JS_NewCFunction(ctx, jsTraceRole, "__TRECH_TRACE_ROLE", 1));
  JS_SetPropertyStr(ctx, global, "__TRECH_TRACE_SPAN_BEGIN", JS_NewCFunction(ctx, jsTraceSpanBegin, "__TRECH_TRACE_SPAN_BEGIN", 2));
  JS_SetPropertyStr(ctx, global, "__TRECH_TRACE_SPAN_END", JS_NewCFunction(ctx, jsTraceSpanEnd, "__TRECH_TRACE_SPAN_END", 2));
  JS_SetPropertyStr(ctx, global, "__TRECH_TRACE_AUTHORED", JS_NewCFunction(ctx, jsTraceAuthored, "__TRECH_TRACE_AUTHORED", 2));
  JS_SetPropertyStr(ctx, global, "__TRECH_FORMAL_RECORD", JS_NewCFunction(ctx, jsFormalRecord, "__TRECH_FORMAL_RECORD", 1));
  JS_FreeValue(ctx, global);
  JSValue result = JS_Eval(ctx, kTrechTraceBootstrap, std::strlen(kTrechTraceBootstrap),
                           "<TRECH_TRACE>", JS_EVAL_TYPE_GLOBAL);
  if (JS_IsException(result)) {
    JSValue exc = JS_GetException(ctx);
    const char* msg = JS_ToCString(ctx, exc);
    std::string err = msg ? msg : "TRECH_TRACE bootstrap failed";
    if (msg) JS_FreeCString(ctx, msg);
    JS_FreeValue(ctx, exc);
    JS_FreeValue(ctx, result);
    throw std::runtime_error(err);
  }
  JS_FreeValue(ctx, result);
}

JsRuntime::JsRuntime() : impl_(new Impl) {
  impl_->rt = JS_NewRuntime();
  impl_->ctx = JS_NewContext(impl_->rt);
  if (!impl_->rt || !impl_->ctx) {
    throw std::runtime_error("JavaScript engine init failed");
  }
  JS_SetContextOpaque(impl_->ctx, &impl_->state);
  TRECH_JS_ENTER(impl_->ctx);
  JSValue global = JS_GetGlobalObject(impl_->ctx);
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_INCLUDE",
                    JS_NewCFunction(impl_->ctx, jsTrechInclude, "TRECH_INCLUDE", 1));
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_FIELD_STATS",
                    JS_NewCFunction(impl_->ctx, jsTrechFieldStatistics, "TRECH_FIELD_STATS", 2));
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_FIELD_ERROR",
                    JS_NewCFunction(impl_->ctx, jsTrechFieldError, "TRECH_FIELD_ERROR", 3));
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_MESH_CREATE",
                    JS_NewCFunction(impl_->ctx, jsTrechMeshCreate, "TRECH_MESH_CREATE", 1));
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_MESH_GEOMETRY",
                    JS_NewCFunction(impl_->ctx, jsTrechMeshGeometry, "TRECH_MESH_GEOMETRY", 4));
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_MESH_UMBRELLA",
                    JS_NewCFunction(impl_->ctx, jsTrechMeshUmbrella, "TRECH_MESH_UMBRELLA", 4));
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_READ_JSON",
                    JS_NewCFunction(impl_->ctx, jsTrechReadJson, "TRECH_READ_JSON", 1));
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_INTERFACE_SEQUENCE",
                    JS_NewCFunction(impl_->ctx, jsTrechInterfaceSequence, "TRECH_INTERFACE_SEQUENCE", 1));
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_PUBCHEM",
                    JS_NewCFunction(impl_->ctx, jsTrechPubChem, "TRECH_PUBCHEM", 1));
  JS_SetPropertyStr(impl_->ctx, global, "__TRECH_VALUE",
                    JS_NewCFunction(impl_->ctx, jsTrechValue, "__TRECH_VALUE", 2));
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_LOG",
                    JS_NewCFunction(impl_->ctx, jsTraceLog, "TRECH_LOG", 2));
  JS_FreeValue(impl_->ctx, global);
  installFlowHelpers(impl_->ctx);
  installValueHelpers(impl_->ctx);
  installTraceHelpers(impl_->ctx);
}

JsRuntime::~JsRuntime() {
  if (!impl_) {
    return;
  }
  if (impl_->ctx) {
    JS_FreeContext(impl_->ctx);
  }
  if (impl_->rt) {
    JS_FreeRuntime(impl_->rt);
  }
  delete impl_;
}

std::string JsRuntime::evalExperimentAndGetConfigJson(const std::string& path) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  TRECH_JS_ENTER(impl_->ctx);
  JSValue refinementGlobal = JS_GetGlobalObject(impl_->ctx);
  JS_SetPropertyStr(impl_->ctx, refinementGlobal, "__TRECH_REFINEMENT_USED", JS_FALSE);
  JS_FreeValue(impl_->ctx, refinementGlobal);
  impl_->state.baseDir = baseDirFromPath(path);
  impl_->state.includeStack.clear();
  impl_->state.sourceFiles = {std::filesystem::absolute(path).lexically_normal().string()};
  impl_->state.sourceDigests.clear();
  impl_->state.dataFiles.clear();
  impl_->state.pubchemReads.clear();
  impl_->state.emittedRecords.clear();
  impl_->state.callEmits.clear();
  impl_->state.callDroppedEmits = 0;
  impl_->state.lastConfigJson.clear();
  impl_->state.usedScriptParameterOverrides.clear();
  impl_->state.scriptParameters.clear();
  impl_->state.scriptParameterDefinitions.clear();
  impl_->state.experimentLoaded = false;

  JSValue result = evalScenarioSource(impl_->ctx, &impl_->state, path);
  if (JS_IsException(result)) {
    JSValue exc = JS_GetException(impl_->ctx);
    const char* msg = JS_ToCString(impl_->ctx, exc);
    std::string err = msg ? msg : "JS exception";
    if (msg) {
      JS_FreeCString(impl_->ctx, msg);
    }

    JSValue stack = JS_GetPropertyStr(impl_->ctx, exc, "stack");
    if (!JS_IsException(stack) && !JS_IsUndefined(stack) && !JS_IsNull(stack)) {
      const char* stackMsg = JS_ToCString(impl_->ctx, stack);
      if (stackMsg && stackMsg[0] != '\0') {
        err += "\n";
        err += stackMsg;
      }
      if (stackMsg) {
        JS_FreeCString(impl_->ctx, stackMsg);
      }
    }
    JS_FreeValue(impl_->ctx, stack);

    JS_FreeValue(impl_->ctx, exc);
    JS_FreeValue(impl_->ctx, result);
    throw std::runtime_error(err);
  }
  JS_FreeValue(impl_->ctx, result);

  for (const auto& [id, value] : impl_->state.scriptParameterOverrides.items()) {
    (void)value;
    if (impl_->state.usedScriptParameterOverrides.count(id) == 0) {
      throw std::runtime_error("Unknown TRECH_VALUE override: " + id);
    }
  }

  JSValue global = JS_GetGlobalObject(impl_->ctx);
  JSValue cfg = JS_GetPropertyStr(impl_->ctx, global, "TRECH_CONFIG");
  JSValue hooks = JS_GetPropertyStr(impl_->ctx, global, "TRECH_HOOKS");
  JS_FreeValue(impl_->ctx, global);

  if (JS_IsUndefined(cfg)) {
    JS_FreeValue(impl_->ctx, cfg);
    JS_FreeValue(impl_->ctx, hooks);
    throw std::runtime_error(
        "Experiment must define global TRECH_CONFIG (JSON string, object, or function).");
  }

  JSValue cfgObj = parseConfigObject(impl_->ctx, cfg);
  JS_FreeValue(impl_->ctx, cfg);
  if (JS_IsException(cfgObj)) {
    JSValue exc = JS_GetException(impl_->ctx);
    const char* msg = JS_ToCString(impl_->ctx, exc);
    std::string err = msg ? msg : "TRECH_CONFIG parse failed";
    if (msg) {
      JS_FreeCString(impl_->ctx, msg);
    }
    JS_FreeValue(impl_->ctx, exc);
    JS_FreeValue(impl_->ctx, hooks);
    JS_FreeValue(impl_->ctx, cfgObj);
    throw std::runtime_error(err);
  }

  attachHookMetadata(impl_->ctx, cfgObj, hooks);
  JS_FreeValue(impl_->ctx, hooks);

  JSValue jsonVal =
      JS_JSONStringify(impl_->ctx, cfgObj, JS_UNDEFINED, JS_UNDEFINED);
  JS_FreeValue(impl_->ctx, cfgObj);
  if (JS_IsException(jsonVal)) {
    JSValue exc = JS_GetException(impl_->ctx);
    const char* msg = JS_ToCString(impl_->ctx, exc);
    std::string err = msg ? msg : "TRECH_CONFIG stringify failed";
    if (msg) {
      JS_FreeCString(impl_->ctx, msg);
    }
    JS_FreeValue(impl_->ctx, exc);
    JS_FreeValue(impl_->ctx, jsonVal);
    throw std::runtime_error(err);
  }

  const char* s = JS_ToCString(impl_->ctx, jsonVal);
  std::string out = s ? s : "";
  if (s) {
    JS_FreeCString(impl_->ctx, s);
  }
  JS_FreeValue(impl_->ctx, jsonVal);
  JSValue refinementCheck = JS_GetGlobalObject(impl_->ctx);
  JSValue requestedRefinement = JS_GetPropertyStr(impl_->ctx, refinementCheck, "TRECH_REFINEMENT");
  JSValue usedRefinement = JS_GetPropertyStr(impl_->ctx, refinementCheck, "__TRECH_REFINEMENT_USED");
  const bool unsupportedRefinement = JS_IsNumber(requestedRefinement) &&
      JS_ToBool(impl_->ctx, usedRefinement) != 1;
  JS_FreeValue(impl_->ctx, requestedRefinement);
  JS_FreeValue(impl_->ctx, usedRefinement);
  JS_FreeValue(impl_->ctx, refinementCheck);
  if (unsupportedRefinement) {
    throw std::runtime_error("--refinement requires a scenario using helpers.precision.resolve");
  }
  impl_->state.lastConfigJson = out;
  impl_->state.experimentLoaded = true;
  loadDeclaredModels();
  return out;
}

void JsRuntime::setPrecisionRefinement(double factor) {
  if (!std::isfinite(factor) || factor <= 0.0) {
    throw std::runtime_error("Precision refinement must be finite and positive");
  }
  std::lock_guard<std::mutex> lock(impl_->mutex);
  TRECH_JS_ENTER(impl_->ctx);
  JSValue global = JS_GetGlobalObject(impl_->ctx);
  JS_SetPropertyStr(impl_->ctx, global, "TRECH_REFINEMENT", JS_NewFloat64(impl_->ctx, factor));
  JS_FreeValue(impl_->ctx, global);
}

std::string JsRuntime::authoringMetadataJson() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  TRECH_JS_ENTER(impl_->ctx);
  nlohmann::json metadata = {{"sources", impl_->state.sourceFiles}};
  JSValue global = JS_GetGlobalObject(impl_->ctx);
  JSValue studio = JS_GetPropertyStr(impl_->ctx, global, "TRECH_STUDIO");
  JS_FreeValue(impl_->ctx, global);
  if (!JS_IsUndefined(studio)) {
    JSValue encoded = JS_JSONStringify(impl_->ctx, studio, JS_UNDEFINED, JS_UNDEFINED);
    JS_FreeValue(impl_->ctx, studio);
    if (JS_IsException(encoded)) {
      JSValue error = JS_GetException(impl_->ctx);
      JS_FreeValue(impl_->ctx, error);
      throw std::runtime_error("TRECH_STUDIO must be JSON-serializable");
    }
    const char* bytes = JS_ToCString(impl_->ctx, encoded);
    std::string json = bytes ? bytes : "null";
    if (bytes) JS_FreeCString(impl_->ctx, bytes);
    JS_FreeValue(impl_->ctx, encoded);
    metadata["studio"] = nlohmann::json::parse(json);
  } else {
    JS_FreeValue(impl_->ctx, studio);
  }
  JSValue authoringGlobal = JS_GetGlobalObject(impl_->ctx);
  JSValue validation = JS_GetPropertyStr(impl_->ctx, authoringGlobal, "TRECH_VALIDATIONS");
  JSValue encodedValidation = JS_JSONStringify(impl_->ctx, validation, JS_UNDEFINED, JS_UNDEFINED);
  JS_FreeValue(impl_->ctx, validation);
  JS_FreeValue(impl_->ctx, authoringGlobal);
  if (JS_IsException(encodedValidation)) {
    JS_FreeValue(impl_->ctx, JS_GetException(impl_->ctx));
    throw std::runtime_error("TRECH_VALIDATIONS must be JSON-serializable");
  }
  const char* validationBytes = JS_ToCString(impl_->ctx, encodedValidation);
  if (validationBytes) {
    metadata["validation"] = nlohmann::json::parse(validationBytes);
    JS_FreeCString(impl_->ctx, validationBytes);
  }
  JS_FreeValue(impl_->ctx, encodedValidation);
  return metadata.dump();
}

std::vector<std::string> JsRuntime::sourceFiles() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->state.sourceFiles;
}

std::vector<JsSourceDigest> JsRuntime::sourceDigests() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  std::vector<JsSourceDigest> out;
  auto add = [&](const std::string& path, bool data) {
    const auto found = impl_->state.sourceDigests.find(path);
    if (found != impl_->state.sourceDigests.end()) out.push_back({path, found->second, data});
  };
  for (const auto& path : impl_->state.sourceFiles) add(path, false);
  for (const auto& path : impl_->state.dataFiles) add(path, true);
  return out;
}

void JsRuntime::swap(JsRuntime& other) noexcept {
  // The QuickJS context opaque points at Impl::state, so the state moves with its Impl.
  std::swap(impl_, other.impl_);
}

void JsRuntime::setScriptParameterOverrides(
    const std::vector<std::string>& overrides) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  nlohmann::json parsed = nlohmann::json::object();
  for (const auto& entry : overrides) {
    const auto equals = entry.find('=');
    if (equals == std::string::npos || equals == 0 || equals + 1 >= entry.size()) {
      throw std::runtime_error("Invalid --param value; expected name=<json>");
    }
    const std::string id = entry.substr(0, equals);
    if (!validScriptParameterId(id)) {
      throw std::runtime_error("Invalid TRECH_VALUE override name: " + id);
    }
    if (parsed.contains(id)) {
      throw std::runtime_error("Duplicate TRECH_VALUE override: " + id);
    }
    nlohmann::json value = nlohmann::json::parse(
        entry.substr(equals + 1), nullptr, /*allow_exceptions=*/false);
    if (value.is_discarded()) {
      throw std::runtime_error("Invalid JSON for TRECH_VALUE override: " + id);
    }
    parsed[id] = std::move(value);
  }
  impl_->state.scriptParameterOverrides = std::move(parsed);
}

std::string JsRuntime::scriptParametersJson() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return nlohmann::json(impl_->state.scriptParameters).dump();
}

void JsRuntime::loadDeclaredModels() {
  impl_->state.models.clear();
  impl_->state.modelScales.clear();
  impl_->state.modelOperatorMetadata.clear();
  impl_->state.totalPredictCount = 0;
  impl_->state.totalOutOfDomainCount = 0;
  impl_->state.totalNonFiniteSteps = 0;
  nlohmann::json root;
  try {
    root = nlohmann::json::parse(impl_->state.lastConfigJson);
  } catch (const std::exception&) {
    return;
  }
  if (!root.contains("models") || !root.at("models").is_array()) {
    return;
  }
  for (const auto& entry : root.at("models")) {
    if (!entry.is_object()) {
      continue;
    }
    const std::string name = entry.value("name", std::string(""));
    const std::string path = entry.value("path", std::string(""));
    if (name.empty() || path.empty()) {
      continue;
    }
    auto model = std::make_unique<trech::ml::GenericSurrogate>();
    // Try the path as given (relative to CWD); if that fails and the path is
    // relative, retry relative to the experiment's directory.
    bool ok = model->load(path);
    if (!ok) {
      std::filesystem::path p(path);
      if (p.is_relative() && !impl_->state.baseDir.empty()) {
        const std::string alt =
            (std::filesystem::path(impl_->state.baseDir) / p).string();
        ok = model->load(alt);
      }
    }
    // Keep the entry regardless: an unloaded model makes ctx.predict return
    // null (graceful degradation), which is deterministic and logged.
    trech::trace::countModel(name, ok);
    trech::trace::record(trech::trace::Level::Info, "model",
                         ok ? "model loaded" : "model missing: inference through it returns null",
                         {{"name", name},
                          {"path", path},
                          {"scale", entry.value("scale", std::string(""))},
                          {"loaded", ok}});
    impl_->state.models[name] = std::move(model);
    impl_->state.modelScales[name] = entry.value("scale", std::string(""));
    ModelOperatorMetadata metadata;
    metadata.declaredPath = path;
    metadata.role = entry.value("operator_role", std::string(""));
    metadata.elementKind = entry.value("element_kind", std::string(""));
    if (entry.contains("required_context_keys") &&
        entry.at("required_context_keys").is_array()) {
      for (const auto& key : entry.at("required_context_keys")) {
        if (key.is_string()) {
          metadata.requiredContextKeys.push_back(key.get<std::string>());
        }
      }
    }
    impl_->state.modelOperatorMetadata[name] = std::move(metadata);
  }
}

std::vector<std::string> JsRuntime::loadedModelNames() const {
  std::vector<std::string> names;
  for (const auto& [name, model] : impl_->state.models) {
    if (model && model->loaded()) {
      names.push_back(name);  // std::map iterates sorted -> deterministic
    }
  }
  return names;
}

std::string JsRuntime::pubchemInputsJson() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  if (impl_->state.pubchemReads.empty()) return {};
  nlohmann::json records = nlohmann::json::object();
  for (const auto& [name, record] : impl_->state.pubchemReads) records[name] = record;
  // Same digest as tools/validation/trech_validation/pubchem_inputs.py (_digest): SHA-256 of the
  // records as compact JSON with sorted keys, so a run can be compared with a suite snapshot.
  return nlohmann::json({{"schema", "trech_pubchem_input_snapshot_v1"},
                         {"records", records},
                         {"snapshot_sha256", sha256Hex(records.dump())}}).dump();
}

std::string JsRuntime::modelArtifactsJson() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  if (impl_->state.models.empty()) return {};
  return nlohmann::json({{"schema", "trech_model_artifacts_v1"},
      {"models", modelArtifactEntries(impl_->state, false)}}).dump();
}

int JsRuntime::totalPredictCount() const {
  return static_cast<int>(impl_->state.totalPredictCount);
}

int JsRuntime::totalOutOfDomainCount() const {
  return static_cast<int>(impl_->state.totalOutOfDomainCount);
}

HookDispatchReport JsRuntime::dispatchHook(const std::string& hookName,
                                           const HookRuntimeContext& context,
                                           TrechConfig* cfgForPatch,
                                           bool allowPatch) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  TRECH_JS_ENTER(impl_->ctx);
  HookDispatchReport report;
  if (!impl_->state.experimentLoaded) {
    return report;
  }

  JSContext* ctx = impl_->ctx;
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue hooks = JS_GetPropertyStr(ctx, global, "TRECH_HOOKS");
  if (!JS_IsObject(hooks)) {
    JS_FreeValue(ctx, hooks);
    JS_FreeValue(ctx, global);
    return report;
  }

  JSValue hookFn = JS_GetPropertyStr(ctx, hooks, hookName.c_str());
  if (!JS_IsFunction(ctx, hookFn)) {
    JS_FreeValue(ctx, hookFn);
    JS_FreeValue(ctx, hooks);
    JS_FreeValue(ctx, global);
    return report;
  }

  impl_->state.activeHookName = hookName;
  impl_->state.activeHookContext = context;
  impl_->state.ambientGeant4Seed.reset();
  impl_->state.callEmits.clear();
  impl_->state.callDroppedEmits = 0;
  impl_->state.callPredictCount = 0;
  impl_->state.callOutOfDomainCount = 0;
  impl_->state.callNonFiniteSteps = 0;
  impl_->state.callStarvedCount = 0;
  impl_->state.callScaleMismatchCount = 0;
  impl_->state.callReactSequence = 0;
  impl_->state.callEngineCalls = 0;
  impl_->state.callEngineBacked = 0;
  impl_->state.callAuthored = 0;
  const bool traced = trech::trace::active();
  std::optional<trech::trace::Scope> traceScope;
  if (traced) traceScope.emplace(hookName, context.eventId, context.stepIndex);
  impl_->state.callMaxEmitsPerCallback =
      context.maxEmitsPerCallback < 0 ? 0 : context.maxEmitsPerCallback;
  impl_->state.callMaxEmitPayloadBytes =
      context.maxEmitPayloadBytes < 0 ? 0 : context.maxEmitPayloadBytes;

  JSValue contextObj = JS_NewObject(ctx);
  const std::string configJson =
      cfgForPatch ? configToJsonString(*cfgForPatch) : impl_->state.lastConfigJson;
  JSValue configObj = JS_ParseJSON(ctx, configJson.c_str(), configJson.size(), "<hook_ctx>");
  if (JS_IsException(configObj)) {
    JS_FreeValue(ctx, configObj);
    configObj = JS_NewObject(ctx);
  }
  JS_SetPropertyStr(ctx, contextObj, "config", configObj);

  JSValue runtimeObj = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, runtimeObj, "seed", JS_NewInt64(ctx, static_cast<std::int64_t>(context.seed)));
  JS_SetPropertyStr(ctx, runtimeObj, "nEvents", JS_NewInt32(ctx, context.nEvents));
  JS_SetPropertyStr(ctx, runtimeObj, "mode",
                    JS_NewString(ctx, normalizeDeterminismMode(context.determinismMode).c_str()));
  JS_SetPropertyStr(ctx, runtimeObj, "runId",
                    context.runId >= 0 ? JS_NewInt32(ctx, context.runId) : JS_NULL);
  JS_SetPropertyStr(ctx, contextObj, "runtime", runtimeObj);

  // ctx.materials: Geant4-derived material composition (density, per-element
  // number densities, electron density, mean excitation energy) so scenarios can
  // read what Geant4 knows instead of hard-coding it. Present only when the
  // scenario opted into materialProbe (post-Initialize hooks); otherwise absent.
  if (!context.materialsJson.empty()) {
    JSValue materialsArr = JS_ParseJSON(ctx, context.materialsJson.c_str(),
                                        context.materialsJson.size(), "<hook_materials>");
    if (JS_IsException(materialsArr)) {
      JS_FreeValue(ctx, materialsArr);
    } else {
      // Expose both an array (ordered) and a name-keyed lookup so hooks can do
      // ctx.materials["G4_WATER"].numberDensityPerCm3.H directly.
      JSValue materialsByName = JS_NewObject(ctx);
      if (JS_IsArray(ctx, materialsArr)) {
        JSValue lenVal = JS_GetPropertyStr(ctx, materialsArr, "length");
        uint32_t len = 0;
        JS_ToUint32(ctx, &len, lenVal);
        JS_FreeValue(ctx, lenVal);
        for (uint32_t i = 0; i < len; ++i) {
          JSValue item = JS_GetPropertyUint32(ctx, materialsArr, i);
          JSValue nameVal = JS_GetPropertyStr(ctx, item, "name");
          const char* nameStr = JS_ToCString(ctx, nameVal);
          if (nameStr) {
            JS_SetPropertyStr(ctx, materialsByName, nameStr, JS_DupValue(ctx, item));
            JS_FreeCString(ctx, nameStr);
          }
          JS_FreeValue(ctx, nameVal);
          JS_FreeValue(ctx, item);
        }
      }
      JS_SetPropertyStr(ctx, materialsByName, "list", materialsArr);
      JS_SetPropertyStr(ctx, contextObj, "materials", materialsByName);
    }
  }

  // ctx.optics mirrors ctx.materials: named lookups plus `.list`. Both the
  // Geant4 material name and config material key resolve to the same item.
  if (!context.opticsJson.empty()) {
    JSValue opticsArr = JS_ParseJSON(ctx, context.opticsJson.c_str(),
                                    context.opticsJson.size(), "<hook_optics>");
    if (JS_IsException(opticsArr)) {
      JS_FreeValue(ctx, opticsArr);
    } else {
      JSValue opticsByName = JS_NewObject(ctx);
      if (JS_IsArray(ctx, opticsArr)) {
        JSValue lenVal = JS_GetPropertyStr(ctx, opticsArr, "length");
        uint32_t length = 0;
        JS_ToUint32(ctx, &length, lenVal);
        JS_FreeValue(ctx, lenVal);
        for (uint32_t i = 0; i < length; ++i) {
          JSValue item = JS_GetPropertyUint32(ctx, opticsArr, i);
          const auto bindName = [&](const char* key) {
            JSValue nameVal = JS_GetPropertyStr(ctx, item, key);
            const char* nameStr = JS_ToCString(ctx, nameVal);
            if (nameStr && nameStr[0] != '\0') {
              JS_SetPropertyStr(ctx, opticsByName, nameStr, JS_DupValue(ctx, item));
            }
            if (nameStr) JS_FreeCString(ctx, nameStr);
            JS_FreeValue(ctx, nameVal);
          };
          bindName("material_name");
          bindName("config_material_key");
          JS_FreeValue(ctx, item);
        }
      }
      JS_SetPropertyStr(ctx, opticsByName, "list", opticsArr);
      JS_SetPropertyStr(ctx, contextObj, "optics", opticsByName);
    }
  }

  if (context.eventId >= 0) {
    JSValue eventObj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, eventObj, "id", JS_NewInt32(ctx, context.eventId));
    JS_SetPropertyStr(ctx, eventObj, "edepMeV",
                      JS_NewFloat64(ctx, context.eventEdepMeV));
    JS_SetPropertyStr(ctx, eventObj, "totalTrackLengthMm",
                      JS_NewFloat64(ctx, context.eventTotalTrackLengthMm));
    JS_SetPropertyStr(ctx, eventObj, "totalStepCount",
                      JS_NewInt32(ctx, context.eventTotalStepCount));
    JS_SetPropertyStr(ctx, eventObj, "totalTrackCount",
                      JS_NewInt32(ctx, context.eventTotalTrackCount));
    JS_SetPropertyStr(ctx, eventObj, "opticalPhotonSteps",
                      JS_NewInt32(ctx, context.eventOpticalPhotonSteps));
    JS_SetPropertyStr(ctx, eventObj, "opticalPhotonTracks",
                      JS_NewInt32(ctx, context.eventOpticalPhotonTracks));
    JS_SetPropertyStr(ctx, eventObj, "opticalPhotonTrackLengthMm",
                      JS_NewFloat64(ctx, context.eventOpticalPhotonTrackLengthMm));
    JS_SetPropertyStr(ctx, contextObj, "event", eventObj);
  } else {
    JS_SetPropertyStr(ctx, contextObj, "event", JS_NULL);
  }

  if (context.stepIndex >= 0) {
    JSValue stepObj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, stepObj, "index", JS_NewInt32(ctx, context.stepIndex));
    JS_SetPropertyStr(ctx, stepObj, "edepMeV", JS_NewFloat64(ctx, context.stepEdepMeV));
    JS_SetPropertyStr(ctx, stepObj, "stepLengthMm", JS_NewFloat64(ctx, context.stepLengthMm));
    if (context.hasStepDetail) {
      const auto vec3 = [&](const std::array<double, 3>& v) {
        JSValue arr = JS_NewArray(ctx);
        for (uint32_t i = 0; i < 3; ++i) {
          JS_SetPropertyUint32(ctx, arr, i, JS_NewFloat64(ctx, v[i]));
        }
        return arr;
      };
      const auto optString = [&](const std::string& value) {
        return value.empty() ? JS_NULL : JS_NewString(ctx, value.c_str());
      };
      JS_SetPropertyStr(ctx, stepObj, "trackId", JS_NewInt32(ctx, context.trackId));
      JS_SetPropertyStr(ctx, stepObj, "parentTrackId", JS_NewInt32(ctx, context.parentTrackId));
      JS_SetPropertyStr(ctx, stepObj, "particle", optString(context.particleName));
      JS_SetPropertyStr(ctx, stepObj, "volume", optString(context.volumeName));
      JS_SetPropertyStr(ctx, stepObj, "process", optString(context.processName));
      JS_SetPropertyStr(ctx, stepObj, "prePositionMm", vec3(context.prePositionMm));
      JS_SetPropertyStr(ctx, stepObj, "postPositionMm", vec3(context.postPositionMm));
      JS_SetPropertyStr(ctx, stepObj, "preTimeNs", JS_NewFloat64(ctx, context.preGlobalTimeNs));
      JS_SetPropertyStr(ctx, stepObj, "postTimeNs", JS_NewFloat64(ctx, context.postGlobalTimeNs));
      JS_SetPropertyStr(ctx, stepObj, "preKineticEnergyMeV",
                        JS_NewFloat64(ctx, context.preKineticEnergyMeV));
      JS_SetPropertyStr(ctx, stepObj, "postKineticEnergyMeV",
                        JS_NewFloat64(ctx, context.postKineticEnergyMeV));
    }
    JS_SetPropertyStr(ctx, contextObj, "step", stepObj);
  } else {
    JS_SetPropertyStr(ctx, contextObj, "step", JS_NULL);
  }

  // ctx.track: onTrackStart/onTrackEnd only (null for every other hook).
  if (context.hasTrackDetail) {
    JSValue trackObj = JS_NewObject(ctx);
    const auto optString = [&](const std::string& value) {
      return value.empty() ? JS_NULL : JS_NewString(ctx, value.c_str());
    };
    JSValue position = JS_NewArray(ctx);
    for (uint32_t i = 0; i < 3; ++i) {
      JS_SetPropertyUint32(ctx, position, i, JS_NewFloat64(ctx, context.trackPositionMm[i]));
    }
    JS_SetPropertyStr(ctx, trackObj, "id", JS_NewInt32(ctx, context.trackId));
    JS_SetPropertyStr(ctx, trackObj, "parentId", JS_NewInt32(ctx, context.parentTrackId));
    JS_SetPropertyStr(ctx, trackObj, "primary", JS_NewBool(ctx, context.parentTrackId == 0));
    JS_SetPropertyStr(ctx, trackObj, "particle", optString(context.particleName));
    JS_SetPropertyStr(ctx, trackObj, "volume", optString(context.volumeName));
    JS_SetPropertyStr(ctx, trackObj, "process", optString(context.processName));
    JS_SetPropertyStr(ctx, trackObj, "positionMm", position);
    JS_SetPropertyStr(ctx, trackObj, "timeNs", JS_NewFloat64(ctx, context.trackGlobalTimeNs));
    JS_SetPropertyStr(ctx, trackObj, "kineticEnergyMeV",
                      JS_NewFloat64(ctx, context.trackKineticEnergyMeV));
    JS_SetPropertyStr(ctx, trackObj, "lengthMm", JS_NewFloat64(ctx, context.trackLengthMm));
    JS_SetPropertyStr(ctx, trackObj, "stepCount", JS_NewInt32(ctx, context.trackStepCount));
    JS_SetPropertyStr(ctx, contextObj, "track", trackObj);
  } else {
    JS_SetPropertyStr(ctx, contextObj, "track", JS_NULL);
  }

  JSValue stateObj = JS_GetPropertyStr(ctx, global, "__TRECH_HOOK_STATE");
  if (!JS_IsObject(stateObj)) {
    JS_FreeValue(ctx, stateObj);
    stateObj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, global, "__TRECH_HOOK_STATE", JS_DupValue(ctx, stateObj));
  }
  JS_SetPropertyStr(ctx, contextObj, "state", stateObj);

  JSValue rngObj = JS_NewObject(ctx);
  const auto hookSeed = hashHookSeed(hookName, context);
  JS_SetPropertyStr(ctx, rngObj, "__seed", JS_NewInt64(ctx, static_cast<std::int64_t>(hookSeed)));
  JS_SetPropertyStr(ctx, rngObj, "uniform",
                    JS_NewCFunction(ctx, jsHookRngUniform, "uniform", 0));
  JS_SetPropertyStr(ctx, rngObj, "int", JS_NewCFunction(ctx, jsHookRngInt, "int", 2));
  JS_SetPropertyStr(ctx, rngObj, "normal", JS_NewCFunction(ctx, jsHookRngNormal, "normal", 2));
  JS_SetPropertyStr(ctx, contextObj, "rng", rngObj);
  JS_SetPropertyStr(ctx, contextObj, "emit", JS_NewCFunction(ctx, jsHookEmit, "emit", 2));
  setInferenceFunction<jsHookPredict, kTracePredict>(ctx, contextObj, 2, traced);
  setInferenceFunction<jsHookCascade, kTraceCascade>(ctx, contextObj, 1, traced);
  setInferenceFunction<jsHookEvolve, kTraceEvolve>(ctx, contextObj, 1, traced);
  setInferenceFunction<jsHookDetectDomains, kTraceDetectDomains>(ctx, contextObj, 1, traced);
  setInferenceFunction<jsHookLearnDomains, kTraceLearnDomains>(ctx, contextObj, 1, traced);
  setInferenceFunction<jsHookEvolveField, kTraceEvolveField>(ctx, contextObj, 1, traced);
  setInferenceFunction<jsHookEvolveSolid, kTraceEvolveSolid>(ctx, contextObj, 1, traced);
  setInferenceFunction<jsHookReact, kTraceReact>(ctx, contextObj, 1, traced);
  JS_SetPropertyStr(ctx, contextObj, "arbitrationState",
                    JS_NewCFunction(ctx, jsHookArbitrationState, "arbitrationState", 1));
  JS_SetPropertyStr(ctx, contextObj, "restoreArbitration",
                    JS_NewCFunction(ctx, jsHookRestoreArbitration, "restoreArbitration", 2));
  setInferenceFunction<jsHookInteract, kTraceInteract>(ctx, contextObj, 1, traced);
  setInferenceFunction<jsHookLift, kTraceLift>(ctx, contextObj, 1, traced);
  JS_SetPropertyStr(ctx, contextObj, "operatorCatalog",
                    JS_NewCFunction(ctx, jsHookOperatorCatalog, "operatorCatalog", 0));
  JS_SetPropertyStr(ctx, contextObj, "log", JS_NewCFunction(ctx, jsTraceLog, "log", 2));
  JS_SetPropertyStr(ctx, contextObj, "authored",
                    JS_NewCFunction(ctx, jsTraceAuthored, "authored", 2));

  JSValue argv[1] = {contextObj};
  JSValue hookResult = JS_Call(ctx, hookFn, hooks, 1, argv);
  JS_FreeValue(ctx, contextObj);
  JS_FreeValue(ctx, hookFn);
  JS_FreeValue(ctx, hooks);
  JS_FreeValue(ctx, global);

  if (JS_IsException(hookResult)) {
    trech::trace::record(trech::trace::Level::Info, "hook", hookName + " threw");
    JSValue exc = JS_GetException(ctx);
    std::string err = "Hook dispatch failed";
    const char* msg = JS_ToCString(ctx, exc);
    if (msg) {
      err = msg;
      JS_FreeCString(ctx, msg);
    }
    JSValue stack = JS_GetPropertyStr(ctx, exc, "stack");
    if (!JS_IsException(stack) && !JS_IsUndefined(stack) && !JS_IsNull(stack)) {
      const char* stackMsg = JS_ToCString(ctx, stack);
      if (stackMsg && stackMsg[0] != '\0') {
        err += "\n";
        err += stackMsg;
      }
      if (stackMsg) {
        JS_FreeCString(ctx, stackMsg);
      }
    }
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, exc);
    JS_FreeValue(ctx, hookResult);
    throw std::runtime_error(err);
  }

  report.invoked = true;
  report.emitCount = impl_->state.callEmits.size();
  if (traced) {
    const auto& st = impl_->state;
    trech::trace::countHook(hookName, st.callEmits.size(), st.callEngineBacked, st.callEngineCalls);
    if (trech::trace::enabled(trech::trace::Level::Debug, "hook")) {
      nlohmann::json tags = nlohmann::json::object();
      for (const auto& emit : st.callEmits) tags[emit.tag] = tags.value(emit.tag, 0) + 1;
      trech::trace::record(
          trech::trace::Level::Debug, "hook", hookName,
          {{"engine_calls", st.callEngineCalls},
           {"engine_backed_calls", st.callEngineBacked},
           {"authored_reports", st.callAuthored},
           {"emits", st.callEmits.size()},
           {"emits_dropped", st.callDroppedEmits},
           {"emit_tags", tags},
           {"predict_count", st.callPredictCount},
           {"out_of_domain", st.callOutOfDomainCount},
           {"emits_backed_by_engine", st.callEngineBacked > 0}});
    }
  }
  report.emitDroppedCount = impl_->state.callDroppedEmits;
  report.predictCount = impl_->state.callPredictCount;
  report.outOfDomainCount = impl_->state.callOutOfDomainCount;
  report.nonFiniteStepCount = impl_->state.callNonFiniteSteps;
  report.starvedCount = impl_->state.callStarvedCount;
  report.scaleMismatchCount = impl_->state.callScaleMismatchCount;

  if (allowPatch && cfgForPatch && JS_IsObject(hookResult)) {
    JSValue override = JS_GetPropertyStr(ctx, hookResult, "override");
    if (JS_IsObject(override)) {
      const auto overrideJson = jsonStringifyValue(ctx, override);
      if (!overrideJson.empty()) {
        try {
          const auto patch = nlohmann::json::parse(overrideJson);
          report.patchApplied =
              applyHookOverridePatch(*cfgForPatch, patch, report.patchedPaths);
          report.ignoredPatchPaths = ignoredPatchLeaves(patch, report.patchedPaths);
          if (report.patchApplied) {
            impl_->state.lastConfigJson = configToJsonString(*cfgForPatch);
          }
        } catch (const std::exception&) {
          // Keep hook execution deterministic: ignore malformed override payloads.
        }
      }
    }
    JS_FreeValue(ctx, override);
  }

  JS_FreeValue(ctx, hookResult);
  return report;
}

std::vector<HookEmitRecord> JsRuntime::takeEmittedRecords() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  auto out = impl_->state.emittedRecords;
  impl_->state.emittedRecords.clear();
  return out;
}

} // namespace TRECH_JS_BACKEND_NS

#ifdef TRECH_JS_BACKEND_V8
std::unique_ptr<JsEngineBackend> makeV8Backend() { return std::make_unique<v8engine::JsRuntime>(); }
std::string v8EngineVersion() { return v8engine::engineVersion(); }
#else
std::unique_ptr<JsEngineBackend> makeQuickJsBackend() { return std::make_unique<quickjs::JsRuntime>(); }
#endif

} // namespace trech
