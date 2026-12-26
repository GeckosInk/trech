#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace trech::ml {

// A learned refractive index at one wavelength, and how far to trust it.
struct IndexPrediction {
  bool usable = false;          // false: keep the extractor's index; `reason` says why
  double refractiveIndex = 0.0;
  double standardError = 0.0;   // of refractiveIndex, already widened by the trainer's error scale
  double wavelengthNm = 0.0;
  std::string reason;
};

// Refractive index from the atoms a material is made of ("atomic_refraction_v1").
//
// The specific refraction (n^2 - 1) / (n^2 + 2) / density is a Gaussian process over the element mass
// fractions Geant4 reports: a part shared by all valence electrons, a part per element, and a part
// shared by materials with similar proportions of atoms. scripts/refraction_model.py trains it and
// explains the terms; this class evaluates the same expressions from the training materials in the
// file. The model states its own error. Where that exceeds the extractor's measured rms error, or the
// material holds an element the model has no data for, the prediction is not usable.
class RefractionModel {
 public:
  static constexpr const char* kModelId = "atomic_refraction_v1";

  // Throws std::runtime_error naming what is wrong.
  explicit RefractionModel(const nlohmann::json& file);

  IndexPrediction predict(const std::vector<std::pair<std::string, double>>& massFractions,
                          double densityGcm3) const;
  std::size_t materialCount() const { return materials_.size(); }

 private:
  struct Material {
    std::vector<double> electrons;  // valence electrons per gram, by element (moles)
    std::vector<double> atoms;      // proportions of atoms, by element
    double electronSum = 0.0;
  };
  Material describe(const std::vector<double>& massFractions) const;
  double covariance(const Material& a, const Material& b) const;

  std::vector<std::string> elements_;
  std::vector<double> atomicMasses_;
  std::vector<double> valenceElectrons_;
  std::vector<Material> materials_;
  std::vector<std::vector<double>> factor_;  // Cholesky factor of the training covariance
  std::vector<double> alpha_;
  double common_ = 0.0, element_ = 0.0, bonding_ = 0.0, bondingLength_ = 0.0;
  double noise_ = 0.0;
  double errorScale_ = 1.0;
  double extractorRmsError_ = 0.0;
  double wavelengthNm_ = 0.0;
};

}  // namespace trech::ml
