#include "trech/ml/ErrorReading.hpp"

#include "trech/ml/DecayedScore.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace trech::ml {
namespace {
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
}  // namespace

ErrorReading::ErrorReading(std::size_t methods, double forgetting, double floor)
    : methods_(methods), forgetting_(forgetting), floor_(floor) {
  if (!methods) throw std::invalid_argument("error reading needs at least one method");
  if (!(forgetting > 0.0 && forgetting <= 1.0)) throw std::invalid_argument("error reading forgetting must be in (0, 1]");
  if (!(floor > 0.0)) throw std::invalid_argument("error reading floor must be positive");
}

void ErrorReading::fill(MethodArbiterBatch& batch) const {
  batch.lastError = last_;
  batch.meanError = mean_;
  batch.useMeanError = usesMean() && !mean_.empty();
}

void ErrorReading::grade(const std::vector<double>& errors, const std::vector<std::uint8_t>& decided) {
  const std::size_t M = methods_, n = errors.size() / M;
  if (errors.size() != n * M || decided.size() != n) throw std::invalid_argument("error reading: errors do not match elements x methods");
  if (!last_.empty() && last_.size() != errors.size()) throw std::invalid_argument("error reading: the elements changed");
  if (!last_.empty()) {
    // The method each reading would have picked here, and what that pick missed by.
    double lastSq = 0.0, meanSq = 0.0, rows = 0.0;
    auto pick = [&](const std::vector<double>& reading, std::size_t e) {
      int best = -1;
      for (std::size_t m = 0; m < M; ++m) {
        const double v = reading[e * M + m];
        if (std::isfinite(v) && std::isfinite(errors[e * M + m]) && (best < 0 || v < reading[e * M + static_cast<std::size_t>(best)]))
          best = static_cast<int>(m);
      }
      return best;
    };
    for (std::size_t e = 0; e < n; ++e) {
      if (!decided[e]) continue;
      const int a = pick(last_, e), b = pick(mean_, e);
      if (a < 0 || b < 0) continue;
      const double ea = errors[e * M + static_cast<std::size_t>(a)], eb = errors[e * M + static_cast<std::size_t>(b)];
      lastSq += ea * ea; meanSq += eb * eb; rows += 1.0;
    }
    if (rows > 0) {
      ++scored_;
      if (usesMean()) ++meanCalls_;
      const double tiny = rows * floor_ * floor_;
      // Trech.Methods.ErrorReading.score_pos_iff over Trech.Methods.Decay.
      score_ = decayedUpdate(forgetting_, score_, std::log((lastSq + tiny) / (meanSq + tiny)));
    }
  }
  if (sum_.empty()) { sum_.assign(errors.size(), 0.0); weight_.assign(errors.size(), 0.0); }
  last_ = errors;
  mean_.assign(errors.size(), kNaN);
  for (std::size_t i = 0; i < errors.size(); ++i) {
    const bool known = std::isfinite(errors[i]);
    if (!known) last_[i] = kNaN;
    sum_[i] = decayedUpdate(forgetting_, sum_[i], known ? std::log(errors[i] + floor_) : 0.0);
    weight_[i] = decayedUpdate(forgetting_, weight_[i], known ? 1.0 : 0.0);
    if (weight_[i] > 0) mean_[i] = std::max(0.0, std::exp(sum_[i] / weight_[i]) - floor_);
  }
}

void ErrorReading::clear() {
  last_.clear(); mean_.clear(); sum_.clear(); weight_.clear();
}

nlohmann::json ErrorReading::summary() const {
  return {{"in_use", usesMean() ? "mean" : "last"}, {"score", score_}, {"scored_calls", scored_}, {"mean_calls", meanCalls_}};
}

}  // namespace trech::ml
