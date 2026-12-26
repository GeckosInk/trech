#include "trech/ml/OpticsSurrogate.hpp"

#include "trech/core/Trace.hpp"
#include "trech/ml/MlTrace.hpp"
#include "trech/core/Provenance.hpp"

#include <torch/script.h>
#include <torch/torch.h>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <unordered_map>

#include <nlohmann/json.hpp>

namespace trech::ml {

namespace {

bool endsWith(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

}  // namespace

OpticsSurrogate::OpticsSurrogate() = default;
OpticsSurrogate::~OpticsSurrogate() = default;

// Load a ridge-regression model from JSON. Expected shape:
//   {"model":"ridge_optics_n_v1", "elements":[...], "weights":[...],
//    "mean":[...], "std":[...], "bias":<float>}
// The element list must match kCompositionElements so the feature ordering the
// engine encodes lines up with what the model was trained on.
bool OpticsSurrogate::loadRidgeJson(const std::string& bytes) {
  ridge_ = RidgeModel{};
  nlohmann::json j;
  try {
    j = nlohmann::json::parse(bytes);
  } catch (const std::exception& e) {
    note_ = std::string("ridge json parse failed: ") + e.what();
    return false;
  }
  if (j.is_object() && j.value("model", std::string()) == RefractionModel::kModelId) {
    try {
      refraction_ = std::make_unique<RefractionModel>(j);
    } catch (const std::exception& e) {
      note_ = e.what();
      return false;
    }
    note_ = "refraction model loaded (" + std::to_string(refraction_->materialCount()) + " materials)";
    return true;
  }
  const auto n = static_cast<std::size_t>(kInputFeatureCount);
  auto readVec = [&](const char* key, std::vector<double>& out) -> bool {
    if (!j.contains(key) || !j.at(key).is_array() ||
        j.at(key).size() != n) {
      return false;
    }
    out = j.at(key).get<std::vector<double>>();
    return true;
  };
  if (!readVec("weights", ridge_.weights) || !readVec("mean", ridge_.mean) ||
      !readVec("std", ridge_.std)) {
    note_ = "ridge json missing/wrong-length weights|mean|std (need " +
            std::to_string(n) + " features)";
    return false;
  }
  // Guard the element ordering when the file records it.
  if (j.contains("elements") && j.at("elements").is_array()) {
    const auto elems = j.at("elements").get<std::vector<std::string>>();
    if (elems.size() != kCompositionElements.size()) {
      note_ = "ridge json element list length mismatch";
      return false;
    }
    for (std::size_t i = 0; i < elems.size(); ++i) {
      if (elems[i] != kCompositionElements[i]) {
        note_ = "ridge json element order mismatch at index " +
                std::to_string(i);
        return false;
      }
    }
  }
  for (double& s : ridge_.std) {
    if (s < 1e-9) {
      s = 1.0;  // mirror the trainer's zero-variance guard
    }
  }
  ridge_.bias = j.value("bias", 0.0);
  ridge_.valid = true;
  note_ = "ridge model loaded (" + std::to_string(n) + " features)";
  return true;
}

const char* OpticsSurrogate::backend() const {
  if (module_) return "torchscript";
  if (refraction_) return "refraction_json";
  return ridge_.valid ? "ridge_json" : "none";
}

bool OpticsSurrogate::load(const std::string& path) {
  const bool ok = loadImpl(path);
  if (trace::active()) {
    mltrace::modelLoaded("optics_surrogate", path, backend(),
                         ok, note_, module_ ? mltrace::describe(*module_) : nlohmann::json(nullptr));
  }
  return ok;
}

bool OpticsSurrogate::loadImpl(const std::string& path) {
  modelPath_ = path;
  note_.clear();
  contentId_.clear();
  contentSha256_.clear();
  contentSizeBytes_ = 0;
  ridge_ = RidgeModel{};
  refraction_.reset();
  module_.reset();
  if (modelPath_.empty()) {
    note_ = "empty modelPath";
    return false;
  }
  // Hash and decode one snapshot; reopening the path could identify replacement
  // bytes rather than the weights actually retained by this loader.
  std::ifstream in(modelPath_, std::ios::binary);
  if (!in) {
    note_ = "cannot open model: " + modelPath_;
    return false;
  }
  const std::string bytes((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  if (in.bad()) {
    note_ = "cannot read model: " + modelPath_;
    return false;
  }
  const auto identify = [&] {
    contentId_ = "fnv1a64:" + trech::fnv1a64Hex(bytes);
    contentSha256_ = trech::sha256Hex(bytes);
    contentSizeBytes_ = bytes.size();
  };
  // A .json model is one of the two LibTorch-free backends; anything else is treated
  // as a TorchScript module (only usable when Torch is built).
  if (endsWith(modelPath_, ".json")) {
    try {
      if (!loadRidgeJson(bytes)) return false;
      identify();
      return true;
    } catch (const std::exception& err) {
      ridge_ = RidgeModel{};
      note_ = std::string("ridge json invalid: ") + err.what();
      return false;
    }
  }
  try {
    std::istringstream stream(bytes, std::ios::in | std::ios::binary);
    module_ = std::make_unique<torch::jit::Module>(torch::jit::load(stream));
    module_->eval();
    identify();
    note_ = "torchscript model loaded";
    return true;
  } catch (const std::exception& err) {
    module_.reset();
    note_ = std::string("torch::jit::load failed: ") + err.what();
    return false;
  }
}

bool OpticsSurrogate::loaded() const {
  return ridge_.valid || refraction_ || module_;
}

bool OpticsSurrogate::predict(const std::vector<float>& composition,
                              std::array<float, 3>* out) const {
  const bool ok = predictImpl(composition, out);
  if (trace::active()) {
    std::vector<double> y;
    if (ok && out) y = {(*out)[0], (*out)[1], (*out)[2]};
    mltrace::forward("optics_surrogate", modelPath_, backend(),
                     std::vector<double>(composition.begin(), composition.end()), y, ok);
  }
  return ok;
}

IndexPrediction OpticsSurrogate::predictIndex(
    const std::vector<std::pair<std::string, double>>& massFractions, double densityGcm3) const {
  IndexPrediction out;
  if (!refraction_) {
    out.reason = "the loaded model states no error";
    return out;
  }
  out = refraction_->predict(massFractions, densityGcm3);
  if (trace::active()) {
    std::vector<double> x;
    for (const auto& [symbol, fraction] : massFractions) x.push_back(fraction);
    x.push_back(densityGcm3);
    mltrace::forward("optics_surrogate", modelPath_, backend(), x, {out.refractiveIndex, out.standardError},
                     out.usable);
  }
  return out;
}

bool OpticsSurrogate::predictImpl(const std::vector<float>& composition,
                                  std::array<float, 3>* out) const {
  if (!out) {
    return false;
  }
  if (composition.size() != static_cast<std::size_t>(kInputFeatureCount)) {
    return false;
  }
  // Ridge backend (no LibTorch): n = bias + sum_i w_i * (x_i - mean_i)/std_i.
  // Predicts n only; absorption/scatter are signalled "not predicted" with a
  // negative sentinel so the caller keeps its own (extractor-derived) values.
  if (ridge_.valid) {
    double n = ridge_.bias;
    for (std::size_t i = 0; i < composition.size(); ++i) {
      n += ridge_.weights[i] *
           ((static_cast<double>(composition[i]) - ridge_.mean[i]) /
            ridge_.std[i]);
    }
    (*out)[0] = static_cast<float>(n);
    (*out)[1] = -1.0f;
    (*out)[2] = -1.0f;
    return true;
  }
  if (!module_) {
    return false;
  }
  torch::NoGradGuard noGrad;
  auto input = torch::from_blob(const_cast<float*>(composition.data()),
                                {1, static_cast<long>(composition.size())},
                                torch::kFloat32)
                   .clone();
  std::vector<torch::jit::IValue> inputs;
  inputs.emplace_back(input);
  torch::jit::IValue output;
  try {
    output = module_->forward(inputs);
  } catch (const std::exception&) {
    return false;
  }
  if (!output.isTensor()) {
    return false;
  }
  auto tensor =
      output.toTensor().to(torch::kCPU).to(torch::kFloat32).flatten().contiguous();
  if (tensor.numel() < 3) {
    return false;
  }
  auto accessor = tensor.accessor<float, 1>();
  (*out)[0] = accessor[0];
  (*out)[1] = accessor[1];
  (*out)[2] = accessor[2];
  return true;
}

std::vector<float> OpticsSurrogate::encodeComposition(
    const std::vector<std::pair<std::string, double>>& massFractions,
    double densityGcm3) {
  std::vector<float> out(kInputFeatureCount, 0.0f);
  std::unordered_map<std::string, std::size_t> indexFor;
  for (std::size_t i = 0; i < kCompositionElements.size(); ++i) {
    indexFor[kCompositionElements[i]] = i;
  }
  const std::size_t otherIndex = kCompositionElements.size() - 1;
  for (const auto& [name, fraction] : massFractions) {
    const auto it = indexFor.find(name);
    const std::size_t idx = it != indexFor.end() ? it->second : otherIndex;
    out[idx] += static_cast<float>(std::max(0.0, fraction));
  }
  // Renormalize element fractions (all 14 slots incl. 'other') to sum <= 1,
  // matching the Python trainer's normalization of every non-density slot.
  double sum = 0.0;
  for (std::size_t i = 0; i < out.size() - 1; ++i) {
    sum += out[i];
  }
  if (sum > 1.0) {
    for (std::size_t i = 0; i < out.size() - 1; ++i) {
      out[i] = static_cast<float>(out[i] / sum);
    }
  }
  out.back() = static_cast<float>(densityGcm3);
  return out;
}

}  // namespace trech::ml
