#pragma once

// How the methods' own past errors at an element are read before the next call.
//
// Elements that keep their identity between calls (a field's cells) carry each method's realized
// errors. Two readings of them can decide an element that a MethodArbiter's run-wide evidence says
// nothing about (MethodArbiterBatch::lastError / meanError): the error of the LAST graded
// interval, which follows a system that is changing, and the decayed geometric MEAN of all graded
// intervals, which averages the noise of one that is not. Neither is right for a whole run, so the
// reading is selected like everything else here: each graded call scores the method either reading
// picks on the elements that own errors decided, and the mean is in use while its picks have had
// the lower decayed log error (forgetting and error floor are the arbiter's own, no new constant).
// Until such a score exists the last error is in use.
//
// Lean pair: Trech.Methods.ErrorReading (formal/Trech/Methods/ErrorReading.lean): the mean lies
// between the smallest and the largest error it remembers (meanReading_within) and equals the last
// one after a single interval (meanReading_one); the reading in use picks a method within twice
// that reading's own miss of the best (now_inUse_le); the score is positive exactly while the
// mean's picks have the lower decayed log error (score_pos_iff); either reading can be the better
// one (last_beats_mean, mean_beats_last), which is why neither is fixed.
//
// Memory of the caller, not learning: a frozen arbiter reads it, and it is never exported.

#include "trech/ml/MethodArbiter.hpp"

#include <cstdint>
#include <vector>

#include <nlohmann/json.hpp>

namespace trech::ml {

class ErrorReading {
 public:
  // `floor` is the arbiter's error floor (methodErrorFloor), `forgetting` its policyForgetting.
  ErrorReading(std::size_t methods, double forgetting, double floor);
  // Hands both readings, and which one is in use, to the next call's batch.
  void fill(MethodArbiterBatch& batch) const;
  // A graded interval: [element][method] realized errors (NaN = unknown) and the elements the call
  // decided by own errors (MethodArbiterResult::byLastError). Scores the readings, then remembers.
  void grade(const std::vector<double>& errors, const std::vector<std::uint8_t>& decided);
  // An ungraded interval: what the methods missed there is unknown, so nothing is remembered.
  void clear();
  bool usesMean() const { return score_ > 0.0; }
  double score() const { return score_; }
  nlohmann::json summary() const;

 private:
  std::size_t methods_;
  double forgetting_, floor_;
  std::vector<double> last_, mean_, sum_, weight_;
  double score_ = 0.0;
  long scored_ = 0, meanCalls_ = 0;  // scored calls, and those on which the mean was in use
};

}  // namespace trech::ml
