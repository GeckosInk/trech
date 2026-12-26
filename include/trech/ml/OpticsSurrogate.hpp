#pragma once

#include "trech/ml/RefractionModel.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace torch::jit {
class Module;
}

namespace trech::ml {

// Optics surrogate model: predicts (n, absorption_length_mm, scatter_length_mm)
// in the visible band given a fixed-length composition vector.
//
// The vector schema (kCompositionElements) is shared by the Python TorchScript
// trainer (tools/torch/train_optics_surrogate.py) and the ridge held-out
// validator (scripts/validate_optics_surrogate.py).  Each entry is the mass
// fraction of the corresponding element; the final entry is the bulk density
// in g/cm^3.  Keep all three schemas in lock-step.
//
// Three backends, picked by the model file:
//   * a RefractionModel JSON ("model": "atomic_refraction_v1"): n with its own standard
//     error, through predictIndex(). It takes elements by name, not this vector;
//   * a TorchScript module (.pt) through LibTorch (a required dependency);
//   * a ridge-regression JSON (.json) with standardisation coefficients -- the
//     validated composition->n model from the held-out validator.
// The ridge backend predicts n only; absorption/scatter are left to the caller
// (signalled by a negative sentinel in slots 1 and 2).
class OpticsSurrogate {
 public:
  // Element list and slot meanings.  Anything outside this list contributes
  // through a single 'other' bucket so unknown elements degrade gracefully
  // rather than failing the prediction.
  static constexpr std::array<const char*, 14> kCompositionElements = {
      "H", "C", "N", "O",  "F",  "Na", "Mg",
      "Al", "Si", "P", "S", "Cl", "I",  "other"};
  static constexpr int kInputFeatureCount =
      static_cast<int>(kCompositionElements.size()) + 1;  // + density

  OpticsSurrogate();
  ~OpticsSurrogate();

  OpticsSurrogate(const OpticsSurrogate&) = delete;
  OpticsSurrogate& operator=(const OpticsSurrogate&) = delete;

  bool load(const std::string& modelPath);
  bool loaded() const;
  const std::string& modelPath() const { return modelPath_; }
  const std::string& note() const { return note_; }
  // Identity of the exact successful loader snapshot, independent of its path.
  const std::string& contentId() const { return contentId_; }
  const std::string& contentSha256() const { return contentSha256_; }
  std::size_t contentSizeBytes() const { return contentSizeBytes_; }

  // Predict (n, absorption_length_mm, scatter_length_mm).  Returns true on
  // success and writes the three outputs in order.  When Torch is not built
  // or the model is not loaded this returns false and out is untouched.
  bool predict(const std::vector<float>& compositionVector,
               std::array<float, 3>* out) const;

  // The learned index and its standard error, or nullptr with the two backends that
  // state no error and answer through predict().
  const RefractionModel* refractionModel() const { return refraction_.get(); }
  // refractionModel()->predict(), traced.
  IndexPrediction predictIndex(const std::vector<std::pair<std::string, double>>& massFractions,
                               double densityGcm3) const;

  // Helper: encode (element mass fractions map + density) into the canonical
  // input vector, dispatching unknown elements into the 'other' bucket.
  static std::vector<float> encodeComposition(
      const std::vector<std::pair<std::string, double>>& massFractions,
      double densityGcm3);

 private:
  bool loadImpl(const std::string& modelPath);
  bool predictImpl(const std::vector<float>& compositionVector, std::array<float, 3>* out) const;
  // Standardised ridge model: n = bias + sum_i w_i * (x_i - mean_i) / std_i.
  // Populated when a .json model is loaded; needs no LibTorch.
  struct RidgeModel {
    std::vector<double> weights;  // length kInputFeatureCount
    std::vector<double> mean;     // length kInputFeatureCount
    std::vector<double> std;      // length kInputFeatureCount
    double bias = 0.0;
    bool valid = false;
  };
  bool loadRidgeJson(const std::string& bytes);
  const char* backend() const;

  std::string modelPath_;
  std::string note_;
  std::string contentId_;
  std::string contentSha256_;
  std::size_t contentSizeBytes_ = 0;
  RidgeModel ridge_;
  std::unique_ptr<RefractionModel> refraction_;
  std::unique_ptr<torch::jit::Module> module_;
};

}  // namespace trech::ml
