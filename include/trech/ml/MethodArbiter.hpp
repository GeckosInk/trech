#pragma once

#include "trech/ml/DomainLearner.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace trech::ml {

// Errors are compared as log(error + floor): 1e-6 x the root mean square of the output scales.
double methodErrorFloor(const std::vector<double>& scale, std::size_t outputs);

// Engine-wide statistical arbitration among prediction METHODS.
//
// Any engine path that owns more than one way to predict the same quantity (algorithmic
// methods such as lattice Boltzmann, learned operators, surrogate networks, baselines such as
// persistence, and any method added later) hands its candidates' predictions to a
// MethodArbiter. The arbiter names no physics, scenario or domain: it sees elements, their
// context features and one prediction per method per element (NaN = the method abstains for
// that element). One DomainLearner per method learns that method's error over the context,
// from the elements the method predicted; the method with the lowest PREDICTED error is
// selected per element, so the best method emerges per context domain from evidence instead
// of being chosen by a caller or a textbook threshold.
//
// Prequential discipline: errors are predicted before the call's reference is learned. Calls
// without a reference are selected from the learned errors too (deployment); they teach nothing.
// The learned selection must earn its use: the arbiter scores two policies on every graded call
// (decayed log-ratio of their call errors, and decayed total squared error), the learned
// per-domain selection and the recent leader (the method
// with the lowest decayed mean log call error, else the declared fallback), and applies the learned
// one only while it has been better on both scores. Within the learned policy an element leaves the leader
// only when the predicted log-error advantage exceeds the combined standard error of the two
// predicted means (hysteresis set by evidence, not a constant; it shrinks as a domain's rows grow). In a RESTORED arbiter (fromState),
// an error law can be remote (the context lies beyond the support it was learned on in the earlier
// run: remoteness > 1, the learner's own boundary). The learned policy compares the methods'
// predicted errors, so one remote law is enough to make the comparison meaningless; the leader policy
// does not, so there every law must be remote. Such an element is unseen. It takes the leader if, over
// everything the arbiter learned, the leader did better than the prior (arbiterTrustsUnseen), else
// the method that did so by the most per call among those that predict it, else the same prior as
// before any evidence. Within the run that learns them, remote laws still extrapolate the system's own
// evidence and are used as before.
//
// The leader is ranked on whole calls, so it says little about an element it abstains on, and
// nothing about an unseen one. On those elements (once evidence distinguishes the methods) the
// arbiter reads what the caller knows of the element itself: each method's own realized error there,
// over the last interval (MethodArbiterBatch::lastError) or as a decayed mean of the past ones
// (meanError), whichever the caller has in use (ErrorReading). The predicting method with the lowest
// one is chosen under either policy (Trech.Methods.LastError). Where none is known (the first
// interval, an ungraded deployment) an unseen element takes a trusted method or the prior as above
// (Trech.Methods.Transfer); on an element that is not unseen a restored arbiter chooses
// the lowest predicted error among the laws that are NEAR (remoteness <= 1), because a remote law
// extrapolates another run's evidence; and an arbiter in its own run follows the leader order.
//
// Before any evidence distinguishes the methods, the lower
// median of the candidates' distinct predictions is used (a prior that privileges no method). Errors are learned as log(error + 1e-6 x scale). A method
// with a non-finite prediction for an element is not a candidate for that element.
struct MethodArbiterOptions {
  std::vector<std::string> methods;   // candidate names, fixed order (at least one)
  std::vector<std::string> features;  // context feature names, fixed order (at least one)
  std::size_t outputs = 1;            // values per element and method
  std::string fallback;               // method used before any evidence; empty = the first
  std::size_t minElements = 32;       // learner rows per split side
  double forgetting = 0.97;           // per-call decay of the learner's buffered rows
  double policyForgetting = 0.8;      // per-call decay of the policy and leader scores (phases)
  // Graded calls that must distinguish the methods (their call errors differ above the floor)
  // before evidence replaces the median prior. One call ranks the methods without any spread
  // across calls, so a single interval does not decide (2026-12-05). Trech.Methods.EvidenceStart.
  std::size_t evidenceCalls = 2;
  std::uint64_t seed = 0;
};

struct MethodArbiterBatch {
  double time = 0.0;
  std::size_t count = 0;
  std::vector<double> features;     // element-major, options.features order
  std::vector<double> predictions;  // element-major: [element][method][output]
  std::vector<double> reference;    // [element][output], empty when ungraded; NaN skips an element
  std::vector<double> scale;        // per output scale (sets the 1e-6 error floor), empty = 1
  // [element][method]: the method's realized error at this element over the last interval, known
  // before this call (NaN = unknown, for example where it abstained); empty when the caller's
  // elements keep no identity between calls. Context, not learning: a frozen arbiter reads it too.
  std::vector<double> lastError;
  // The same errors averaged over the past intervals (decayed geometric mean, NaN = never known), and
  // whether that reading is the one in use. ErrorReading keeps both and chooses between them.
  std::vector<double> meanError;
  bool useMeanError = false;
  // The reading in use (Trech.Methods.ErrorReading.inUse).
  const std::vector<double>& ownError() const { return useMeanError ? meanError : lastError; }
  // false: a graded call that tests no prediction (for a field, no elapsed interval). Its rows
  // train the error laws, but it does not rank the methods (leader and policy scores, the
  // evidence count) and is left out of the run's totals and phases.
  bool ranks = true;
};

struct MethodArbiterResult {
  std::vector<int> selection;           // per element: method index, -1 when no method predicts it
  std::vector<std::uint8_t> learned;    // 1 when chosen from learned (predicted) errors
  // Restored arbiters only: 1 when error laws are remote at the element (remoteness > 1, beyond the
  // support learned in the earlier run): any of them under the learned policy, all of them under the
  // leader policy. The element then takes its own past errors' choice, else a trusted method where
  // byTrusted, else the median prior, as before evidence.
  std::vector<std::uint8_t> unseen;
  // 1 when an unseen element took a method because it beat the prior over all the arbiter learned:
  // the leader if it did, else the best of those that did.
  std::vector<std::uint8_t> byTrusted;
  // 1 when the element was decided by the methods' own past errors (MethodArbiterBatch::ownError),
  // and 1 when a restored arbiter decided it among its near error laws because the leader abstains.
  std::vector<std::uint8_t> byLastError, byNearLaw;
  std::vector<double> value;            // [element][output] of the selected method
  std::vector<double> predictedError;   // [element][method], NaN when no law yet
  // [element][method]: variance (log units) of the predicted mean log error, the squared
  // standard error of the law that predicted it (DomainLearner::predict meanStd); where that is
  // unknown, the learner's prequential variance over single rows (+inf before it is graded).
  // The hysteresis margin is sqrt(variance[best] + variance[leader]) (arbiterLeavesLeader).
  std::vector<double> errorVariance;
  std::string policy;                   // "learned_domains", "recent_leader" or "candidate_median"
  std::string leader;                   // method with the lowest decayed realized error
  bool graded = false;
  std::size_t gradedElements = 0;      // elements with a finite reference and a selection
  std::vector<double> callRmse;         // per method, this call, on the elements it predicted
  double arbitratedRmse = 0.0, oracleRmse = 0.0;
  nlohmann::json report;                // learner call: domains with their winning method
};

// The learned policy's hysteresis (Trech.Methods.Hysteresis, formal/Trech/Methods/Hysteresis.lean):
// an element leaves the leader for the method with the lowest predicted log error only when
// bestLog + sqrt(bestVariance + leaderVariance) < leaderLog. False (keep the leader) when the
// advantage is not larger, a variance is infinite (an ungraded learner: no evidence, infinite
// margin) or any value is NaN.
bool arbiterLeavesLeader(double bestLog, double leaderLog, double bestVariance, double leaderVariance);

// The policy gate (Trech.Methods.PolicyGate, formal/Trech/Methods/PolicyGate.lean): the learned
// policy selects only while it beats the recent leader on both decayed scores, the log-ratio
// score (positive) and the summed squared error (learned total no larger), and enough calls
// have distinguished the methods (informative). Behind an open gate a call can leave the learned
// total above the leader's by at most its own excess (excess_le_last_call); neither score alone
// suffices (score_alone_admits_worse_total, total_alone_admits_worse_score). False on any NaN.
bool arbiterAppliesLearnedPolicy(bool informative, double policyScore, double leaderTotal, double learnedTotal);

// May a method decide an element the error laws cannot rank (Trech.Methods.Transfer,
// formal/Trech/Methods/Transfer.lean)? The same gate as the learned policy's, with the median prior in
// the leader's place and nothing forgotten: an unseen context is a new context, not the next moment,
// so every call the arbiter learned from counts the same. True when the method was compared with
// the prior on at least `evidenceCalls` calls, its summed log ratio over them is positive and its
// summed squared error is no larger. False on any NaN.
bool arbiterTrustsUnseen(double calls, std::size_t evidenceCalls, double logScore, double priorTotal, double methodTotal);

class MethodArbiter {
 public:
  explicit MethodArbiter(MethodArbiterOptions options);
  ~MethodArbiter();
  MethodArbiter(MethodArbiter&&) noexcept;
  MethodArbiter& operator=(MethodArbiter&&) noexcept;

  MethodArbiterResult step(const MethodArbiterBatch& batch);
  // Run totals: per method the RMSE on its own elements, on the elements every method predicted
  // (rmse_common, the fair comparison), its coverage and selected share; the best single method
  // (on common elements); the arbitrated and oracle (best per element) RMSE; the learned
  // selection and policy shares; each method's latest error domains; three phase windows.
  nlohmann::json summary() const;
  // The graded calls split into equal consecutive windows (phases): per window, each method's
  // RMSE and selected share, the arbitrated and oracle RMSE and the best single method. A later
  // window is out-of-sample time for everything learned before it.
  nlohmann::json phases(std::size_t windows) const;
  const MethodArbiterOptions& options() const;

  // Learned state: options, each method's error learner, the leader and policy scores, and
  // the evidence flag (`trech_method_arbiter_v1`). Run totals and phase history are not part
  // of it, so a restored arbiter reports only its new run. Buffered learner rows are data and
  // are exported only on request.
  nlohmann::json exportState(bool includeRows = false) const;
  // Restore an exported arbiter. A frozen one selects from what it learned and grades graded
  // calls in its summary (the held-out test of the choice), but learns nothing.
  // Trech.Methods.Frozen (formal/Trech/Methods/Frozen.lean): its exported state never changes,
  // so the gate, the leader and the error laws stay as restored, and each call's selection is
  // the restored state's selection for that call alone: it does not depend on the call's
  // reference, on earlier calls or on their order. Only the call's batch changes it (context
  // features, which methods predict, the output scale, the time).
  static MethodArbiter fromState(const nlohmann::json& state, bool frozen);
  bool frozen() const;

 private:
  // The arbitration itself; step() adds the observation-only engine trace around it.
  MethodArbiterResult stepUntraced(const MethodArbiterBatch& batch);
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// One arbiter call as data (`trech_arbitration_record_v1`): the options it was built with, the
// exact batch it saw and what it chose. A fresh MethodArbiter given the same options (or restored
// from the same state) and the recorded batches makes the recorded choices again, so a deployment
// can be checked call by call offline (Trech.Methods.Frozen, Trech.Methods.Unseen) and another
// selection rule can be measured on the same evidence. Every number survives JSON text exactly;
// NaN is null and an infinity the string "inf" or "-inf".
struct ArbitrationRecord {
  MethodArbiterOptions options;
  MethodArbiterBatch batch;
  std::vector<int> selection;               // per element: method index, -1 when none predicts it
  std::vector<std::uint8_t> learned, unseen, byLastError, byNearLaw;
  std::vector<std::uint8_t> byTrusted;      // `by_leader` in records of 2026-12-24, all 0 in older ones
  std::string policy, leader;
};
nlohmann::json arbitrationRecordToJson(const MethodArbiterOptions& options, const MethodArbiterBatch& batch,
                                       const MethodArbiterResult& result);
// Throws std::invalid_argument on another format or on arrays that do not fit the counts.
ArbitrationRecord arbitrationRecordFromJson(const nlohmann::json& record);

}  // namespace trech::ml
