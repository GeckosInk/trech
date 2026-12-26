#include "trech/ml/RefractionModel.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace trech::ml {
namespace {

// (n^2 - 1) / (n^2 + 2) is below 1 for any index; larger predictions are cut here.
constexpr double kLargestLorentz = 0.95;

double positive(const nlohmann::json& from, const char* key) {
  const double value = from.at(key).get<double>();
  if (!(value > 0.0) || !std::isfinite(value)) {
    throw std::runtime_error(std::string("refraction model: ") + key + " must be positive");
  }
  return value;
}

std::vector<double> solveLower(const std::vector<std::vector<double>>& factor, std::vector<double> b) {
  for (std::size_t i = 0; i < b.size(); ++i) {
    for (std::size_t j = 0; j < i; ++j) b[i] -= factor[i][j] * b[j];
    b[i] /= factor[i][i];
  }
  return b;
}

std::string shortNumber(double value) {
  std::ostringstream out;
  out.precision(3);
  out << value;
  return out.str();
}

}  // namespace

RefractionModel::RefractionModel(const nlohmann::json& file) {
  if (file.at("model").get<std::string>() != kModelId) {
    throw std::runtime_error("refraction model: unknown model id");
  }
  elements_ = file.at("elements").get<std::vector<std::string>>();
  atomicMasses_ = file.at("atomic_masses").get<std::vector<double>>();
  valenceElectrons_ = file.at("valence_electrons").get<std::vector<double>>();
  if (elements_.empty() || atomicMasses_.size() != elements_.size() ||
      valenceElectrons_.size() != elements_.size() ||
      std::any_of(atomicMasses_.begin(), atomicMasses_.end(), [](double m) { return !(m > 0.0); })) {
    throw std::runtime_error("refraction model: elements, atomic_masses and valence_electrons disagree");
  }
  const auto& kernel = file.at("kernel");
  common_ = positive(kernel, "common");
  element_ = kernel.at("element").get<double>();
  bonding_ = kernel.at("bonding").get<double>();
  bondingLength_ = positive(kernel, "bonding_length");
  noise_ = positive(file, "noise");
  errorScale_ = positive(file, "error_scale");
  extractorRmsError_ = positive(file, "extractor_rms_error");
  wavelengthNm_ = positive(file, "wavelength_nm");

  std::vector<double> target;
  for (const auto& entry : file.at("materials")) {
    const auto fractions = entry.at("mass_fractions").get<std::vector<double>>();
    if (fractions.size() != elements_.size()) {
      throw std::runtime_error("refraction model: a material's mass_fractions do not match elements");
    }
    materials_.push_back(describe(fractions));
    const double n = positive(entry, "refractive_index");
    target.push_back((n * n - 1.0) / (n * n + 2.0) / positive(entry, "density_gcm3"));
  }
  if (materials_.empty()) throw std::runtime_error("refraction model: no training materials");

  const std::size_t size = materials_.size();
  factor_.assign(size, std::vector<double>(size, 0.0));
  for (std::size_t i = 0; i < size; ++i) {
    for (std::size_t j = 0; j <= i; ++j) {
      double value = covariance(materials_[i], materials_[j]) + (i == j ? noise_ * noise_ : 0.0);
      for (std::size_t k = 0; k < j; ++k) value -= factor_[i][k] * factor_[j][k];
      if (i == j) {
        if (!(value > 0.0)) throw std::runtime_error("refraction model: covariance is not positive definite");
        factor_[i][i] = std::sqrt(value);
      } else {
        factor_[i][j] = value / factor_[j][j];
      }
    }
  }
  alpha_ = solveLower(factor_, std::move(target));
  for (std::size_t i = size; i-- > 0;) {
    for (std::size_t j = i + 1; j < size; ++j) alpha_[i] -= factor_[j][i] * alpha_[j];
    alpha_[i] /= factor_[i][i];
  }
}

RefractionModel::Material RefractionModel::describe(const std::vector<double>& massFractions) const {
  double massSum = 0.0;
  for (const double fraction : massFractions) massSum += fraction;
  if (!(massSum > 0.0)) throw std::runtime_error("refraction model: a material has no mass fractions");
  Material out;
  double atomSum = 0.0;
  for (std::size_t e = 0; e < elements_.size(); ++e) {
    const double moles = massFractions[e] / massSum / atomicMasses_[e];
    out.atoms.push_back(moles);
    out.electrons.push_back(moles * valenceElectrons_[e]);
    atomSum += moles;
    out.electronSum += out.electrons.back();
  }
  for (double& proportion : out.atoms) proportion /= atomSum;
  return out;
}

double RefractionModel::covariance(const Material& a, const Material& b) const {
  double distance = 0.0;
  double sameElement = 0.0;
  for (std::size_t e = 0; e < elements_.size(); ++e) {
    distance += (a.atoms[e] - b.atoms[e]) * (a.atoms[e] - b.atoms[e]);
    sameElement += a.electrons[e] * b.electrons[e];
  }
  const double shared = common_ * common_ +
                        bonding_ * bonding_ * std::exp(-distance / (2.0 * bondingLength_ * bondingLength_));
  return shared * a.electronSum * b.electronSum + element_ * element_ * sameElement;
}

IndexPrediction RefractionModel::predict(const std::vector<std::pair<std::string, double>>& massFractions,
                                         double densityGcm3) const {
  IndexPrediction out;
  out.wavelengthNm = wavelengthNm_;
  std::vector<double> known(elements_.size(), 0.0);
  double sum = 0.0;
  for (const auto& [symbol, fraction] : massFractions) {
    if (!(fraction > 0.0)) continue;
    const auto at = std::find(elements_.begin(), elements_.end(), symbol);
    if (at == elements_.end()) {
      out.reason = "the model has no data for the element " + symbol;
      return out;
    }
    known[static_cast<std::size_t>(at - elements_.begin())] += fraction;
    sum += fraction;
  }
  if (!(sum > 0.0) || !(densityGcm3 > 0.0)) {
    out.reason = "the material has no composition or no density";
    return out;
  }
  const Material material = describe(known);
  std::vector<double> cross;
  double refraction = 0.0;
  for (std::size_t i = 0; i < materials_.size(); ++i) {
    cross.push_back(covariance(material, materials_[i]));
    refraction += cross.back() * alpha_[i];
  }
  double variance = covariance(material, material);
  for (const double part : solveLower(factor_, std::move(cross))) variance -= part * part;
  const double error = std::sqrt(std::max(variance, 0.0) + noise_ * noise_);

  const double lorentz = std::clamp(refraction * densityGcm3, 0.0, kLargestLorentz);
  const double n = std::sqrt((1.0 + 2.0 * lorentz) / (1.0 - lorentz));
  out.refractiveIndex = n;
  out.standardError =
      errorScale_ * error * densityGcm3 * 1.5 / (n * (1.0 - lorentz) * (1.0 - lorentz));
  out.usable = out.standardError < extractorRmsError_;
  out.reason = "standard error " + shortNumber(out.standardError) +
               (out.usable ? " is below" : " is not below") + " the extractor's rms error " +
               shortNumber(extractorRmsError_);
  return out;
}

}  // namespace trech::ml
