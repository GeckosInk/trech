#include "trech/ml/MethodArbiter.hpp"

#include "trech/core/Trace.hpp"
#include "trech/ml/ComputeBudget.hpp"
#include "trech/ml/DecayedScore.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <numeric>
#include <stdexcept>

namespace trech::ml {
namespace {
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
// Lean pair (optional, for validation): Trech.Methods.Arbiter (formal/Trech/Methods/Arbiter.lean)
// proves that the squared error graded below is a strictly proper score for the mean and that
// log(error + floor) keeps the order of errors; tests/test_formal_laws.cpp checks this arbiter.
// Errors are learned as log(error + floor), floor = 1e-6 x the output scale: an absolute
// error regressed by local laws goes negative near zero and would then win every selection;
// the log keeps predicted errors positive and makes the ranking relative.
constexpr double kErrorFloor = 1e-6;
double rmseOf(double sq, double n) { return n > 0 ? std::sqrt(sq / n) : kNaN; }
}  // namespace

double methodErrorFloor(const std::vector<double>& scale, std::size_t outputs) {
  double sum = 0.0;
  for (std::size_t k = 0; k < outputs; ++k) { const double v = scale.empty() ? 1.0 : scale[k]; sum += v * v; }
  return kErrorFloor * std::sqrt(sum / static_cast<double>(outputs));
}

// Trech.Methods.Hysteresis.select: leave the leader exactly when p best + margin < p leader, with
// margin = sqrt(v best + v leader) (Hysteresis.margin). Never a method predicted worse than the
// leader (select_le_leader); a zero margin is the lowest predicted error (select_zero_margin); the
// predicted excess of a kept leader is at most the margin (regret_le_margin). An infinite
// variance gives an infinite margin and a NaN a false comparison: both keep the leader.
bool arbiterLeavesLeader(double bestLog, double leaderLog, double bestVariance, double leaderVariance) {
  const double margin = std::sqrt(bestVariance + leaderVariance);
  return bestLog + margin < leaderLog;
}

bool arbiterAppliesLearnedPolicy(bool informative, double policyScore, double leaderTotal, double learnedTotal) {
  return informative && policyScore > 0.0 && learnedTotal <= leaderTotal;
}

bool arbiterTrustsUnseen(double calls, std::size_t evidenceCalls, double logScore, double priorTotal, double methodTotal) {
  return arbiterAppliesLearnedPolicy(calls >= static_cast<double>(evidenceCalls), logScore, priorTotal, methodTotal);
}

struct MethodArbiter::Impl {
  MethodArbiterOptions o;
  std::size_t M = 0, F = 0, K = 1, fallback = 0;
  // One error learner per method: each learns from the elements its method predicts, so a
  // method that covers only part of the elements (or abstains) never blinds the others.
  std::vector<std::unique_ptr<DomainLearner>> learners;
  long calls = 0;
  double floor = kErrorFloor;  // error floor of the latest batch (raw units)
  // Run totals. Own rows: elements the method predicted. Common rows: elements every method
  // predicted (the fair comparison of single methods).
  // ownArbSq: the arbitrated squared error on the elements each method predicted, so a method
  // that covers part of the elements is compared on its own rows.
  std::vector<double> sumSq, count, commonSq, selected, ownArbSq;
  double common = 0.0, arbitratedSq = 0.0, oracleSq = 0.0, graded = 0.0;
  double learnedSelections = 0.0, totalSelections = 0.0, learnedSq = 0.0, learnedGraded = 0.0, learnedPolicyCalls = 0.0;
  nlohmann::json lastDomains = nlohmann::json::object();
  struct CallRecord { double time, n, arbitratedSq, oracleSq, common; std::vector<double> sq, cnt, commonSq, selected, ownArbSq; };
  std::vector<CallRecord> history;
  // Decayed (options.policyForgetting per graded call) squared error and rows of every method
  // (the recent leader has the lowest mean), and the score of the two selection policies.
  std::vector<double> ewSq, ewN;
  // Decayed mean of log(call RMSE) per method (calls where it predicted): the leader ranking,
  // in which each graded call counts equally.
  std::vector<double> ewLog, ewCalls;
  // Decayed prequential RMSE (log units) of each method's error learner: its own uncertainty.
  std::vector<double> learnerSq, learnerW;
  // Decayed sum of log(leader call error / learned call error): each graded call counts equally,
  // so one early transient cannot outweigh many later calls. Positive = learned has been better.
  double policyScore = 0.0;
  // Decayed total squared error of the two policies (0 = recent leader, 1 = learned): the
  // learned policy must also not lose in total, so rare large losses are not traded for many
  // small wins.
  std::array<double, 2> policyTotal{0.0, 0.0};
  // Each method against the median prior on the elements it predicted, over every ranking call and
  // never forgotten: calls, rows, summed log(prior / method call error, squared) and both summed squared
  // errors. Decides unseen elements (arbiterTrustsUnseen).
  std::vector<double> priorCalls, priorRows, priorLog, priorSq, versusPriorSq;
  bool informative = false;
  long distinguishingCalls = 0;  // graded calls whose method errors differed above the floor
  bool frozen = false;  // restored for deployment: select and grade, never learn
  double unseenSelections = 0.0;  // run total: elements far from every error law
  double lastErrorSelections = 0.0, nearLawSelections = 0.0, trustedSelections = 0.0;  // run totals: how such elements were decided
  bool restored = false;  // laws come from an earlier run (fromState)
  std::string tracedLeader;  // engine trace only: last leader reported (never exported)

  // Prequential variance (log units) of a method's error learner over single rows; unknown until
  // it has been graded. The hysteresis margin's fallback when a law's standard error is unknown.
  double uncertainty(std::size_t m) const { return learnerW[m] > 0 ? learnerSq[m] / learnerW[m] : std::numeric_limits<double>::infinity(); }
  double toLog(double error) const { return std::log(error + floor); }
  double priorRate(std::size_t m) const { return priorLog[m] / priorCalls[m]; }  // of a trusted method: calls > 0
  double fromLog(double value) const { return std::isfinite(value) ? std::max(0.0, std::exp(value) - floor) : kNaN; }

  bool predicts(const MethodArbiterBatch& b, std::size_t e, std::size_t m) const {
    for (std::size_t k = 0; k < K; ++k)
      if (!std::isfinite(b.predictions[(e * M + m) * K + k])) return false;
    return true;
  }
  // Squared error of one method for one element, mean over outputs (NaN if not finite).
  double squaredError(const MethodArbiterBatch& b, std::size_t e, std::size_t m) const {
    double sum = 0.0;
    for (std::size_t k = 0; k < K; ++k) {
      const double p = b.predictions[(e * M + m) * K + k], r = b.reference[e * K + k];
      if (!std::isfinite(p) || !std::isfinite(r)) return kNaN;
      sum += (p - r) * (p - r);
    }
    return sum / static_cast<double>(K);
  }
  // Methods by decayed mean error (lowest first); the declared fallback first before evidence.
  std::vector<std::size_t> leaderOrder() const {
    std::vector<std::size_t> order(M);
    std::iota(order.begin(), order.end(), 0);
    auto mean = [&](std::size_t m) { return ewCalls[m] > 0 ? ewLog[m] / ewCalls[m] : std::numeric_limits<double>::infinity(); };
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
      if (!informative) return a == fallback && b != fallback;
      return mean(a) < mean(b);
    });
    return order;
  }
};

MethodArbiter::MethodArbiter(MethodArbiterOptions options) : impl_(std::make_unique<Impl>()) {
  auto& s = *impl_;
  if (options.methods.empty()) throw std::invalid_argument("method arbiter needs at least one method");
  if (options.features.empty()) throw std::invalid_argument("method arbiter needs at least one context feature");
  if (options.outputs == 0) throw std::invalid_argument("method arbiter needs at least one output");
  if (!(options.policyForgetting > 0.0 && options.policyForgetting <= 1.0))
    throw std::invalid_argument("method arbiter policy forgetting must be in (0, 1]");
  s.o = std::move(options);
  s.M = s.o.methods.size(); s.F = s.o.features.size(); s.K = s.o.outputs;
  if (!s.o.fallback.empty()) {
    const auto it = std::find(s.o.methods.begin(), s.o.methods.end(), s.o.fallback);
    if (it == s.o.methods.end()) throw std::invalid_argument("method arbiter fallback is not a candidate");
    s.fallback = static_cast<std::size_t>(it - s.o.methods.begin());
  }
  if (s.o.evidenceCalls == 0) throw std::invalid_argument("method arbiter needs at least one evidence call");
  for (auto* v : {&s.sumSq, &s.count, &s.commonSq, &s.selected, &s.ownArbSq, &s.ewSq, &s.ewN, &s.ewLog, &s.ewCalls, &s.learnerSq, &s.learnerW,
                  &s.priorCalls, &s.priorRows, &s.priorLog, &s.priorSq, &s.versusPriorSq}) v->assign(s.M, 0.0);
  for (std::size_t m = 0; m < s.M; ++m) {
    DomainLearnerOptions lo;
    lo.features = s.o.features;
    lo.targets = {"log_error_" + s.o.methods[m]};
    lo.seed = s.o.seed + m; lo.minElements = s.o.minElements; lo.forgetting = s.o.forgetting;
    lo.supportGaps = true;
    lo.budget = hostComputeBudget(); lo.capacity = learnerCapacity(lo.budget, s.F, 1);
    s.learners.push_back(std::make_unique<DomainLearner>(lo));
  }
}

MethodArbiter::~MethodArbiter() = default;
MethodArbiter::MethodArbiter(MethodArbiter&&) noexcept = default;
MethodArbiter& MethodArbiter::operator=(MethodArbiter&&) noexcept = default;
const MethodArbiterOptions& MethodArbiter::options() const { return impl_->o; }

MethodArbiterResult MethodArbiter::step(const MethodArbiterBatch& b) {
  MethodArbiterResult r = stepUntraced(b);
  if (!trace::active()) return r;
  auto& s = *impl_;
  std::map<std::string, std::size_t> chosen;
  std::size_t learned = 0, unchosen = 0;
  for (std::size_t e = 0; e < r.selection.size(); ++e) {
    const int k = r.selection[e];
    if (k < 0) { ++unchosen; continue; }
    chosen[s.o.methods[static_cast<std::size_t>(k)]] += 1;
    if (e < r.learned.size() && r.learned[e]) ++learned;
  }
  if (trace::enabled(trace::Level::Debug, "arbiter")) {
    nlohmann::json rmse = nlohmann::json::object();
    for (std::size_t m = 0; m < s.M && m < r.callRmse.size(); ++m)
      if (std::isfinite(r.callRmse[m])) rmse[s.o.methods[m]] = r.callRmse[m];
    nlohmann::json data = {{"call", s.calls}, {"methods", s.o.methods}, {"policy", r.policy},
                           {"leader", r.leader}, {"elements", r.selection.size()},
                           {"selected", chosen}, {"selected_from_learned_errors", learned},
                           {"unpredicted", unchosen}, {"graded", r.graded},
                           {"frozen", s.frozen}};
    if (r.graded) {
      data["arbitrated_rmse"] = r.arbitratedRmse;
      data["oracle_rmse"] = r.oracleRmse;
      data["method_rmse"] = rmse;
    }
    trace::record(trace::Level::Debug, "arbiter", "method arbiter step", std::move(data));
  }
  if (r.leader != s.tracedLeader) {
    trace::record(trace::Level::Info, "arbiter",
                  s.tracedLeader.empty() ? "method arbiter leader" : "method arbiter leader changed",
                  {{"call", s.calls}, {"from", s.tracedLeader}, {"to", r.leader}, {"policy", r.policy},
                   {"methods", s.o.methods}});
    s.tracedLeader = r.leader;
  }
  return r;
}

MethodArbiterResult MethodArbiter::stepUntraced(const MethodArbiterBatch& b) {
  auto& s = *impl_;
  const std::size_t n = b.count, M = s.M, K = s.K;
  if (b.features.size() != n * s.F) throw std::invalid_argument("method arbiter features do not match the elements");
  if (b.predictions.size() != n * M * K) throw std::invalid_argument("method arbiter predictions do not match elements x methods x outputs");
  if (!b.reference.empty() && b.reference.size() != n * K) throw std::invalid_argument("method arbiter reference does not match the elements");
  if (!b.scale.empty() && b.scale.size() != K) throw std::invalid_argument("method arbiter scale needs one value per output");
  if (!b.lastError.empty() && b.lastError.size() != n * M) throw std::invalid_argument("method arbiter last errors do not match elements x methods");
  if (!b.meanError.empty() && b.meanError.size() != n * M) throw std::invalid_argument("method arbiter mean errors do not match elements x methods");
  ++s.calls;
  s.floor = methodErrorFloor(b.scale, K);
  MethodArbiterResult r;
  r.graded = !b.reference.empty();
  r.selection.assign(n, -1); r.learned.assign(n, 0); r.value.assign(n * K, kNaN); r.unseen.assign(n, 0);
  r.byLastError.assign(n, 0); r.byNearLaw.assign(n, 0); r.byTrusted.assign(n, 0);
  // Predicted errors before anything of this call is learned (no side effects).
  r.predictedError.assign(n * M, kNaN);
  // Per element: how many methods have an error law there, and how many of those laws are
  // remote (the context lies beyond the support they were learned on, remoteness > 1).
  std::vector<std::size_t> laws(n, 0), remoteLaws(n, 0);
  std::vector<std::uint8_t> nearLaw(n * M, 0);  // restored: this method has a law here that is not remote
  std::vector<double> remoteness, meanStd;
  // Variance (log units) of each predicted mean log error: the squared standard error of the law
  // that predicted it. Unknown (a learner state saved without its effective rows): the learner's
  // prequential variance of single-row log errors, the margin used before 2026-12-05.
  r.errorVariance.assign(n * M, kNaN);
  for (std::size_t m = 0; m < M; ++m) {
    const auto p = s.learners[m]->predict(b.features, n, b.time, s.restored ? &remoteness : nullptr, &meanStd);
    for (std::size_t e = 0; e < n; ++e) {
      r.predictedError[e * M + m] = s.fromLog(p[e]);
      r.errorVariance[e * M + m] = std::isfinite(meanStd[e]) ? meanStd[e] * meanStd[e] : s.uncertainty(m);
      if (!std::isfinite(p[e]) || !s.predicts(b, e, m)) continue;
      ++laws[e];
      if (!s.restored) continue;
      if (remoteness[e] > 1.0) ++remoteLaws[e];
      else nearLaw[e * M + m] = 1;
    }
  }
  const auto order = s.leaderOrder();
  // Trech.Methods.PolicyGate.
  const bool useLearned = arbiterAppliesLearnedPolicy(s.informative, s.policyScore, s.policyTotal[0], s.policyTotal[1]);
  r.policy = useLearned ? "learned_domains" : s.informative ? "recent_leader" : "candidate_median";
  r.leader = s.o.methods[order.front()];
  std::vector<int> leaderSel(n, -1), learnedSel(n, -1), priorSel(n, -1);
  std::vector<std::uint8_t> trusted(M, 0);
  for (std::size_t m = 0; m < M; ++m)
    trusted[m] = arbiterTrustsUnseen(s.priorCalls[m], s.o.evidenceCalls, s.priorLog[m], s.priorSq[m], s.versusPriorSq[m]);
  for (std::size_t e = 0; e < n; ++e) {
    double bestError = std::numeric_limits<double>::infinity();
    for (std::size_t m = 0; m < M; ++m) {
      const double pe = r.predictedError[e * M + m];
      if (std::isfinite(pe) && s.predicts(b, e, m) && pe < bestError) { bestError = pe; learnedSel[e] = static_cast<int>(m); }
    }
    // A restored arbiter meets an element its evidence says nothing about when the error laws its
    // policy uses, learned in an earlier run, are remote here. The leader policy ranks by whole calls
    // and needs a law only where the leader abstains: one that holds will do, so an element is unseen
    // when all are remote. The learned policy compares the predicted errors of all methods, and that
    // is only as good as its worst entry: one remote law that wrongly promises a tiny error wins over
    // laws that hold (Trech.Methods.Unseen, formal/Trech/Methods/Unseen.lean: pick_le_of_calibrated,
    // one_remote_law_breaks), so there one is enough. What the evidence still says is which methods
    // beat the prior over all the contexts they were learned on: the leader if it did, else the best
    // of those that did (Trech.Methods.Transfer), else the prior, as before any evidence. Within the
    // run that learned them, remote laws extrapolate this system's own evidence and are kept.
    const bool unseen = s.restored && laws[e] > 0 && (useLearned ? remoteLaws[e] > 0 : remoteLaws[e] == laws[e]);
    // The lower median of the candidates' distinct predictions (first output), a prior that
    // privileges no method. Trech.Methods.Prior (formal/Trech/Methods/Prior.lean): it is one
    // candidate's prediction, and one more candidate moves it by at most one order statistic,
    // possibly to an old neighbour, so a new method can change this selection without being
    // selected.
    int median = -1;
    {
      std::vector<std::pair<double, int>> values;
      for (std::size_t m = 0; m < M; ++m)
        if (s.predicts(b, e, m)) values.push_back({b.predictions[(e * M + m) * K], static_cast<int>(m)});
      std::sort(values.begin(), values.end());
      // Identical predictions (e.g. a method falling back to another's answer) are one vote.
      values.erase(std::unique(values.begin(), values.end(), [](const auto& a, const auto& c) { return a.first == c.first; }), values.end());
      if (!values.empty()) median = values[(values.size() - 1) / 2].second;
      priorSel[e] = median;
    }
    // The element's own evidence, where the arbiter's says nothing: the leader abstains here, or the
    // element is unseen. Trech.Methods.LastError (formal/Trech/Methods/LastError.lean): the
    // chosen method had the lowest own error here, and while no method's error is further than d
    // from that reading (the last interval's, or the decayed mean: Trech.Methods.ErrorReading) its
    // error is within 2 d of the best one.
    int own = -1, near = -1;
    if (s.informative && (unseen || !s.predicts(b, e, order.front()))) {
      if (const auto& ownError = b.ownError(); !ownError.empty()) {
        double lowest = std::numeric_limits<double>::infinity();
        for (std::size_t m = 0; m < M; ++m) {
          const double past = ownError[e * M + m];
          if (std::isfinite(past) && s.predicts(b, e, m) && past < lowest) { lowest = past; own = static_cast<int>(m); }
        }
      }
      if (own < 0 && !unseen) {
        double lowest = std::numeric_limits<double>::infinity();
        for (std::size_t m = 0; m < M; ++m)
          if (nearLaw[e * M + m] && r.predictedError[e * M + m] < lowest) { lowest = r.predictedError[e * M + m]; near = static_cast<int>(m); }
      }
    }
    const bool decided = own >= 0 || near >= 0;
    if (decided) {
      leaderSel[e] = learnedSel[e] = own >= 0 ? own : near;  // under either policy
      if (own >= 0) { r.byLastError[e] = 1; s.lastErrorSelections += 1.0; }
      else { r.byNearLaw[e] = 1; s.nearLawSelections += 1.0; }
    } else if (!s.informative) {
      leaderSel[e] = median;  // no evidence distinguishes the methods yet
    } else {
      for (std::size_t m : order) if (s.predicts(b, e, m)) { leaderSel[e] = static_cast<int>(m); break; }
      if (unseen && leaderSel[e] >= 0 && !trusted[static_cast<std::size_t>(leaderSel[e])]) {
        leaderSel[e] = -1;
        for (std::size_t m = 0; m < M; ++m)
          if (trusted[m] && s.predicts(b, e, m) &&
              (leaderSel[e] < 0 || s.priorRate(m) > s.priorRate(static_cast<std::size_t>(leaderSel[e])))) leaderSel[e] = static_cast<int>(m);
      }
      if (unseen && leaderSel[e] >= 0) { r.byTrusted[e] = 1; s.trustedSelections += 1.0; }
      else if (unseen) leaderSel[e] = median;
    }
    if (learnedSel[e] < 0 || unseen) learnedSel[e] = leaderSel[e];  // no (trusted) law here
    if (unseen) { r.unseen[e] = 1; s.unseenSelections += 1.0; }
    // Hysteresis from evidence: leave the leader only when the predicted advantage exceeds the
    // uncertainty of the two predicted means (log units, standard errors combined).
    // Trech.Methods.Hysteresis (arbiterLeavesLeader); best_log: the best on raw predicted
    // errors stays the best in log units.
    if (learnedSel[e] != leaderSel[e] && leaderSel[e] >= 0) {
      const auto a = static_cast<std::size_t>(learnedSel[e]), l = static_cast<std::size_t>(leaderSel[e]);
      const double pl = r.predictedError[e * M + l];
      if (std::isfinite(pl) &&
          !arbiterLeavesLeader(s.toLog(r.predictedError[e * M + a]), s.toLog(pl), r.errorVariance[e * M + a],
                               r.errorVariance[e * M + l]))
        learnedSel[e] = leaderSel[e];
    }
    const int best = useLearned ? learnedSel[e] : leaderSel[e];
    r.learned[e] = near >= 0 || (useLearned && std::isfinite(bestError) && !unseen && own < 0) ? 1 : 0;
    r.selection[e] = best;
    if (best >= 0) {
      for (std::size_t k = 0; k < K; ++k) r.value[e * K + k] = b.predictions[(e * M + static_cast<std::size_t>(best)) * K + k];
      s.selected[static_cast<std::size_t>(best)] += 1.0;
      s.totalSelections += 1.0;
      if (r.learned[e]) s.learnedSelections += 1.0;
    }
  }
  if (useLearned) s.learnedPolicyCalls += 1.0;
  r.callRmse.assign(M, kNaN);
  r.arbitratedRmse = r.oracleRmse = kNaN;
  if (!r.graded) return r;
  // Grade and learn: every method on the elements it predicted.
  std::vector<DomainLearnerBatch> batches(M);
  std::vector<double> callSq(M, 0.0), callN(M, 0.0), callCommonSq(M, 0.0), callOwnArbSq(M, 0.0), callPriorSq(M, 0.0);
  double arbitratedSq = 0.0, oracleSq = 0.0, callCommon = 0.0;
  std::array<double, 2> policySq{0.0, 0.0};
  std::vector<double> errors(M);
  for (std::size_t e = 0; e < n; ++e) {
    if (r.selection[e] < 0) continue;
    bool all = true;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t m = 0; m < M; ++m) {
      errors[m] = s.squaredError(b, e, m);
      if (!std::isfinite(errors[m])) { all = false; continue; }
      callSq[m] += errors[m]; callN[m] += 1.0; best = std::min(best, errors[m]);
      auto& batch = batches[m];
      batch.features.insert(batch.features.end(), b.features.begin() + static_cast<std::ptrdiff_t>(e * s.F),
                            b.features.begin() + static_cast<std::ptrdiff_t>((e + 1) * s.F));
      batch.targets.push_back(s.toLog(std::sqrt(errors[m])));
      ++batch.count;
    }
    const double chosen = errors[static_cast<std::size_t>(r.selection[e])];
    if (!std::isfinite(chosen)) continue;  // reference not finite here
    if (all) { for (std::size_t m = 0; m < M; ++m) callCommonSq[m] += errors[m]; callCommon += 1.0; }
    const double prior = errors[static_cast<std::size_t>(priorSel[e])];
    for (std::size_t m = 0; m < M; ++m) if (std::isfinite(errors[m])) { callOwnArbSq[m] += chosen; callPriorSq[m] += prior; }
    arbitratedSq += chosen; oracleSq += best;
    policySq[0] += errors[static_cast<std::size_t>(leaderSel[e])];
    policySq[1] += errors[static_cast<std::size_t>(learnedSel[e])];
    if (r.learned[e]) { s.learnedSq += chosen; s.learnedGraded += 1.0; }
    ++r.gradedElements;
  }
  if (!r.gradedElements) return r;
  const double g = static_cast<double>(r.gradedElements);
  // A call that ranks nothing (b.ranks false) only trains the error learners below.
  for (std::size_t m = 0; m < M; ++m) {
    r.callRmse[m] = rmseOf(callSq[m], callN[m]);
    if (!b.ranks) continue;
    s.sumSq[m] += callSq[m]; s.count[m] += callN[m]; s.commonSq[m] += callCommonSq[m]; s.ownArbSq[m] += callOwnArbSq[m];
    if (s.frozen) continue;
    // Trech.Methods.Decay: each score is sum forgetting^age x (decayed_eq_sum). The leader ranks
    // by ewLog/ewCalls, the call weight being 1 where the method predicted (decayedMean_le).
    const double lam = s.o.policyForgetting, predicted = callN[m] > 0 ? 1.0 : 0.0;
    s.ewSq[m] = decayedUpdate(lam, s.ewSq[m], callSq[m]);
    s.ewN[m] = decayedUpdate(lam, s.ewN[m], callN[m]);
    s.ewLog[m] = decayedUpdate(lam, s.ewLog[m], predicted > 0 ? s.toLog(r.callRmse[m]) : 0.0);
    s.ewCalls[m] = decayedUpdate(lam, s.ewCalls[m], predicted);
    if (callN[m] > 0) {
      const double rows = callN[m] * s.floor * s.floor;
      s.priorCalls[m] += 1.0; s.priorRows[m] += callN[m];
      s.priorLog[m] += std::log((callPriorSq[m] + rows) / (callSq[m] + rows));
      s.priorSq[m] += callPriorSq[m]; s.versusPriorSq[m] += callSq[m];
    }
  }
  r.arbitratedRmse = std::sqrt(arbitratedSq / g); r.oracleRmse = std::sqrt(oracleSq / g);
  if (b.ranks) {
    s.common += callCommon;
    s.arbitratedSq += arbitratedSq; s.oracleSq += oracleSq; s.graded += g;
  }
  // The log-ratio score's floor term (Trech.Methods.PolicyGate.logRatio's `tiny`): the error
  // floor's rows. Reported with the call's raw policy sums so the score step can be checked exactly.
  const double tiny = g * s.floor * s.floor;
  // Trech.Methods.Frozen: a frozen arbiter updates no score, total, ranking, evidence or learner
  // (run_frozen), so its choice on a call is the restored state's choice for that call alone
  // (selections_frozen), whatever the references and the calls before it.
  if (!s.frozen && b.ranks) {
    s.policyScore = decayedUpdate(s.o.policyForgetting, s.policyScore, std::log((policySq[0] + tiny) / (policySq[1] + tiny)));
    for (std::size_t p = 0; p < 2; ++p) s.policyTotal[p] = decayedUpdate(s.o.policyForgetting, s.policyTotal[p], policySq[p]);
    // A call distinguishes the methods when their mean squared errors on it differ above the
    // floor. Trech.Methods.EvidenceStart (started_iff): evidence replaces the median prior exactly
    // once options.evidenceCalls calls have: a ranking
    // from one call has no spread across calls, and a leader chosen on it (for example on a
    // call where one method's tiny mapping round-off was the only difference) decides the next
    // call blind.
    double lo = std::numeric_limits<double>::infinity(), hi = 0.0;
    for (std::size_t m = 0; m < M; ++m)
      if (callN[m] > 0) { lo = std::min(lo, callSq[m] / callN[m]); hi = std::max(hi, callSq[m] / callN[m]); }
    if (std::isfinite(lo) && hi - lo > s.floor * s.floor) ++s.distinguishingCalls;
    s.informative = s.informative || s.distinguishingCalls >= static_cast<long>(s.o.evidenceCalls);
  }
  if (b.ranks) {
    Impl::CallRecord rec{b.time, g, arbitratedSq, oracleSq, callCommon, callSq, callN, callCommonSq, std::vector<double>(M, 0.0),
                         callOwnArbSq};
    for (int k : r.selection) if (k >= 0) rec.selected[static_cast<std::size_t>(k)] += 1.0;
    s.history.push_back(std::move(rec));
  }
  if (std::getenv("TRECH_DEBUG_ARBITER")) {  // legacy raw dump; prefer --trace debug:arbiter
    std::fprintf(stderr, "[call %ld] policy=%s leader=%s arb=%.4f leaderPol=%.4f learnedPol=%.4f |", s.calls, r.policy.c_str(), r.leader.c_str(),
                 r.arbitratedRmse, std::sqrt(policySq[0] / g), std::sqrt(policySq[1] / g));
    for (std::size_t m = 0; m < M; ++m) std::fprintf(stderr, " %s=%.4f(%g)", s.o.methods[m].c_str(), r.callRmse[m], callN[m]);
    std::fprintf(stderr, "\n");
  }
  nlohmann::json domains = nlohmann::json::object();
  for (std::size_t m = 0; m < M; ++m) {
    nlohmann::json list = nlohmann::json::array();
    if (batches[m].count && !s.frozen) {
      batches[m].time = b.time;
      const auto learned = s.learners[m]->update(batches[m]);
      if (learned.scored && !learned.routedRmse.empty() && std::isfinite(learned.routedRmse[0])) {
        s.learnerSq[m] = decayedUpdate(s.o.policyForgetting, s.learnerSq[m], learned.routedRmse[0] * learned.routedRmse[0]);
        s.learnerW[m] = decayedUpdate(s.o.policyForgetting, s.learnerW[m], 1.0);
      }
      for (const auto& d : learned.domains) {
        if (!d.elements) continue;
        nlohmann::json envelope = nlohmann::json::object();
        for (std::size_t f = 0; f < s.F && f < d.featureMin.size(); ++f) envelope[s.o.features[f]] = {d.featureMin[f], d.featureMax[f]};
        list.push_back({{"id", d.id}, {"elements", d.elements}, {"model", d.model},
                        {"predicted_error_at_mean", d.valueAtMean.empty() ? kNaN : s.fromLog(d.valueAtMean[0])},
                        {"context_envelope", envelope}});
      }
    }
    domains[s.o.methods[m]] = list;
  }
  s.lastDomains = domains;
  r.report = {{"policy", r.policy}, {"leader", r.leader}, {"policy_score", s.policyScore},
              {"policy_rmse", {{"recent_leader", std::sqrt(policySq[0] / g)}, {"learned_domains", std::sqrt(policySq[1] / g)}}},
              {"policy_sq", {{"recent_leader", policySq[0]}, {"learned_domains", policySq[1]}}}, {"policy_floor", tiny},
              {"rows", r.gradedElements}, {"domains", domains}};
  return r;
}

namespace {
nlohmann::json finiteOrNull(double v) { return std::isfinite(v) ? nlohmann::json(v) : nlohmann::json(nullptr); }
double numberOr(const nlohmann::json& j, double fallback) { return j.is_number() ? j.get<double>() : fallback; }
std::vector<double> readSeries(const nlohmann::json& j, std::size_t n, const char* name) {
  if (!j.is_array() || j.size() != n) throw std::invalid_argument(std::string("method arbiter state: bad ") + name);
  std::vector<double> out;
  for (const auto& v : j) out.push_back(numberOr(v, kNaN));
  return out;
}
nlohmann::json writeSeries(const std::vector<double>& v) {
  nlohmann::json out = nlohmann::json::array();
  for (double x : v) out.push_back(finiteOrNull(x));
  return out;
}
nlohmann::json writeOptions(const MethodArbiterOptions& o) {
  return {{"methods", o.methods}, {"features", o.features}, {"outputs", o.outputs},
          {"fallback", o.fallback.empty() ? o.methods.front() : o.fallback}, {"min_elements", o.minElements},
          {"forgetting", o.forgetting}, {"policy_forgetting", o.policyForgetting},
          {"seed", o.seed}, {"evidence_calls", o.evidenceCalls}};
}
MethodArbiterOptions readOptions(const nlohmann::json& o) {
  MethodArbiterOptions options;
  options.methods = o.at("methods").get<std::vector<std::string>>();
  options.features = o.at("features").get<std::vector<std::string>>();
  options.outputs = o.at("outputs").get<std::size_t>();
  options.fallback = o.at("fallback").get<std::string>();
  options.minElements = o.at("min_elements").get<std::size_t>();
  options.forgetting = o.at("forgetting").get<double>();
  options.policyForgetting = o.at("policy_forgetting").get<double>();
  options.seed = o.at("seed").get<std::uint64_t>();
  // States exported before 2026-12-05 carry no evidence count: they decided on one call.
  options.evidenceCalls = o.value("evidence_calls", std::size_t{1});
  return options;
}
// Values of a recorded batch: unlike a saved state, an infinity is kept apart from a NaN, because
// a feature may be infinite (a remoteness beyond every row) and the error laws read it.
nlohmann::json writeValues(const std::vector<double>& v) {
  nlohmann::json out = nlohmann::json::array();
  for (double x : v)
    out.push_back(std::isinf(x) ? nlohmann::json(x > 0 ? "inf" : "-inf") : finiteOrNull(x));
  return out;
}
std::vector<double> readValues(const nlohmann::json& j, std::size_t n, const char* name) {
  if (!j.is_array() || j.size() != n) throw std::invalid_argument(std::string("arbitration record: bad ") + name);
  std::vector<double> out;
  out.reserve(n);
  for (const auto& v : j) {
    if (v.is_number()) out.push_back(v.get<double>());
    else if (v.is_null()) out.push_back(kNaN);
    else if (v == "inf") out.push_back(std::numeric_limits<double>::infinity());
    else if (v == "-inf") out.push_back(-std::numeric_limits<double>::infinity());
    else throw std::invalid_argument(std::string("arbitration record: bad value in ") + name);
  }
  return out;
}
}  // namespace

nlohmann::json arbitrationRecordToJson(const MethodArbiterOptions& options, const MethodArbiterBatch& b,
                                       const MethodArbiterResult& r) {
  return {{"format", "trech_arbitration_record_v1"}, {"options", writeOptions(options)},
          {"time", b.time}, {"count", b.count}, {"ranks", b.ranks},
          {"features", writeValues(b.features)}, {"predictions", writeValues(b.predictions)},
          {"reference", b.reference.empty() ? nlohmann::json(nullptr) : writeValues(b.reference)},
          {"scale", writeValues(b.scale)},
          {"last_error", b.lastError.empty() ? nlohmann::json(nullptr) : writeValues(b.lastError)},
          {"mean_error", b.meanError.empty() ? nlohmann::json(nullptr) : writeValues(b.meanError)},
          {"error_reading", b.useMeanError ? "mean" : "last"},
          {"selection", r.selection}, {"learned", r.learned}, {"unseen", r.unseen},
          {"by_last_error", r.byLastError}, {"by_near_law", r.byNearLaw}, {"by_trusted", r.byTrusted},
          {"policy", r.policy}, {"leader", r.leader}};
}

ArbitrationRecord arbitrationRecordFromJson(const nlohmann::json& j) {
  if (!j.is_object() || j.value("format", "") != "trech_arbitration_record_v1")
    throw std::invalid_argument("arbitration record: expected format trech_arbitration_record_v1");
  ArbitrationRecord out;
  out.options = readOptions(j.at("options"));
  const std::size_t n = j.at("count").get<std::size_t>(), F = out.options.features.size(),
                    M = out.options.methods.size(), K = out.options.outputs;
  out.batch.time = j.at("time").get<double>();
  out.batch.count = n;
  out.batch.ranks = j.at("ranks").get<bool>();
  out.batch.features = readValues(j.at("features"), n * F, "features");
  out.batch.predictions = readValues(j.at("predictions"), n * M * K, "predictions");
  if (!j.at("reference").is_null()) out.batch.reference = readValues(j.at("reference"), n * K, "reference");
  out.batch.scale = readValues(j.at("scale"), j.at("scale").size(), "scale");
  if (!j.at("last_error").is_null()) out.batch.lastError = readValues(j.at("last_error"), n * M, "last_error");
  // Records written before 2026-12-23's second reading carry the last errors only.
  if (j.contains("mean_error") && !j.at("mean_error").is_null()) out.batch.meanError = readValues(j.at("mean_error"), n * M, "mean_error");
  const std::string reading = j.value("error_reading", "last");
  if (reading != "last" && (reading != "mean" || out.batch.meanError.empty()))
    throw std::invalid_argument("arbitration record: bad error_reading");
  out.batch.useMeanError = reading == "mean";
  out.selection = j.at("selection").get<std::vector<int>>();
  out.learned = j.at("learned").get<std::vector<std::uint8_t>>();
  out.unseen = j.at("unseen").get<std::vector<std::uint8_t>>();
  out.byLastError = j.at("by_last_error").get<std::vector<std::uint8_t>>();
  out.byNearLaw = j.at("by_near_law").get<std::vector<std::uint8_t>>();
  // `by_leader` until 2026-12-25, when only the leader could be trusted.
  out.byTrusted = j.value(j.contains("by_leader") ? "by_leader" : "by_trusted", std::vector<std::uint8_t>(n, 0));
  if (out.selection.size() != n || out.learned.size() != n || out.unseen.size() != n || out.byLastError.size() != n ||
      out.byNearLaw.size() != n || out.byTrusted.size() != n)
    throw std::invalid_argument("arbitration record: the choices do not match the elements");
  out.policy = j.at("policy").get<std::string>();
  out.leader = j.at("leader").get<std::string>();
  return out;
}

bool MethodArbiter::frozen() const { return impl_->frozen; }

nlohmann::json MethodArbiter::exportState(bool includeRows) const {
  const auto& s = *impl_;
  nlohmann::json learners = nlohmann::json::array();
  for (const auto& l : s.learners) learners.push_back(l->exportState(includeRows, true));
  return {{"format", "trech_method_arbiter_v1"},
          {"options", writeOptions(s.o)},
          {"informative", s.informative}, {"distinguishing_calls", s.distinguishingCalls},
          {"policy_score", finiteOrNull(s.policyScore)},
          {"policy_total", {finiteOrNull(s.policyTotal[0]), finiteOrNull(s.policyTotal[1])}},
          {"ew_sq", writeSeries(s.ewSq)}, {"ew_n", writeSeries(s.ewN)},
          {"ew_log", writeSeries(s.ewLog)}, {"ew_calls", writeSeries(s.ewCalls)},
          {"learner_sq", writeSeries(s.learnerSq)}, {"learner_w", writeSeries(s.learnerW)},
          {"versus_prior", {{"calls", writeSeries(s.priorCalls)}, {"rows", writeSeries(s.priorRows)}, {"log", writeSeries(s.priorLog)},
                            {"prior_sq", writeSeries(s.priorSq)}, {"method_sq", writeSeries(s.versusPriorSq)}}},
          {"learners", learners}};
}

MethodArbiter MethodArbiter::fromState(const nlohmann::json& state, bool frozen) {
  if (!state.is_object() || state.value("format", "") != "trech_method_arbiter_v1")
    throw std::invalid_argument("method arbiter state: expected format trech_method_arbiter_v1");
  const MethodArbiterOptions options = readOptions(state.at("options"));
  MethodArbiter arbiter(options);
  auto& s = *arbiter.impl_;
  const auto& learners = state.at("learners");
  if (!learners.is_array() || learners.size() != s.M)
    throw std::invalid_argument("method arbiter state: one learner per method expected");
  for (std::size_t m = 0; m < s.M; ++m)
    s.learners[m] = std::make_unique<DomainLearner>(DomainLearner::fromState(learners[m], frozen));
  s.informative = state.at("informative").get<bool>();
  s.distinguishingCalls = state.value("distinguishing_calls", s.informative ? static_cast<long>(options.evidenceCalls) : 0L);
  s.policyScore = numberOr(state.at("policy_score"), 0.0);
  const auto& total = state.at("policy_total");
  if (!total.is_array() || total.size() != 2) throw std::invalid_argument("method arbiter state: bad policy_total");
  s.policyTotal = {numberOr(total[0], 0.0), numberOr(total[1], 0.0)};
  s.ewSq = readSeries(state.at("ew_sq"), s.M, "ew_sq");
  s.ewN = readSeries(state.at("ew_n"), s.M, "ew_n");
  s.ewLog = readSeries(state.at("ew_log"), s.M, "ew_log");
  s.ewCalls = readSeries(state.at("ew_calls"), s.M, "ew_calls");
  s.learnerSq = readSeries(state.at("learner_sq"), s.M, "learner_sq");
  s.learnerW = readSeries(state.at("learner_w"), s.M, "learner_w");
  // States exported before 2026-12-24 did not compare the methods with the prior: unseen elements
  // keep the prior until this run has compared them.
  if (state.contains("versus_prior")) {
    const auto& v = state.at("versus_prior");
    s.priorCalls = readSeries(v.at("calls"), s.M, "versus_prior.calls");
    s.priorRows = readSeries(v.at("rows"), s.M, "versus_prior.rows");
    s.priorLog = readSeries(v.at("log"), s.M, "versus_prior.log");
    s.priorSq = readSeries(v.at("prior_sq"), s.M, "versus_prior.prior_sq");
    s.versusPriorSq = readSeries(v.at("method_sq"), s.M, "versus_prior.method_sq");
  }
  s.frozen = frozen;
  s.restored = true;
  return arbiter;
}

nlohmann::json MethodArbiter::summary() const {
  const auto& s = *impl_;
  nlohmann::json methods = nlohmann::json::object();
  std::size_t best = 0;
  for (std::size_t m = 0; m < s.M; ++m) {
    methods[s.o.methods[m]] = {{"rmse", rmseOf(s.sumSq[m], s.count[m])}, {"rmse_common", rmseOf(s.commonSq[m], s.common)},
                               {"arbitrated_rmse_own", rmseOf(s.ownArbSq[m], s.count[m])},
                               {"coverage", s.graded > 0 ? s.count[m] / s.graded : kNaN},
                               {"selected_share", s.totalSelections > 0 ? s.selected[m] / s.totalSelections : kNaN}};
    if (s.commonSq[m] < s.commonSq[best]) best = m;
  }
  nlohmann::json out = {{"calls", s.calls}, {"graded_elements", s.graded}, {"common_elements", s.common}, {"features", s.o.features},
          {"methods", methods}, {"best_single_method", s.o.methods[best]},
          {"arbitrated_rmse", rmseOf(s.arbitratedSq, s.graded)}, {"oracle_rmse", rmseOf(s.oracleSq, s.graded)},
          {"learned_selection_share", s.totalSelections > 0 ? s.learnedSelections / s.totalSelections : kNaN},
          {"learned_policy_share", s.calls > 0 ? s.learnedPolicyCalls / static_cast<double>(s.calls) : kNaN},
          {"arbitrated_rmse_learned", rmseOf(s.learnedSq, s.learnedGraded)},
          {"final_domains", s.lastDomains}, {"phases", phases(3)}};
  if (s.frozen) out["frozen"] = true;  // only restored deployments carry the flag
  // Only runs that met such elements carry the shares.
  if (s.lastErrorSelections > 0) out["last_error_selection_share"] = s.lastErrorSelections / s.totalSelections;
  if (s.nearLawSelections > 0) out["near_law_selection_share"] = s.nearLawSelections / s.totalSelections;
  if (s.trustedSelections > 0) out["unseen_trusted_selection_share"] = s.trustedSelections / s.totalSelections;
  if (s.unseenSelections > 0)
    out["unseen_context_share"] = s.totalSelections > 0 ? s.unseenSelections / s.totalSelections : kNaN;
  return out;
}

nlohmann::json MethodArbiter::phases(std::size_t windows) const {
  const auto& s = *impl_;
  nlohmann::json out = nlohmann::json::array();
  const std::size_t H = s.history.size();
  if (!H || !windows) return out;
  windows = std::min(windows, H);
  for (std::size_t w = 0; w < windows; ++w) {
    const std::size_t a = w * H / windows, b = (w + 1) * H / windows;
    double n = 0, arb = 0, ora = 0, sel = 0, common = 0;
    std::vector<double> sq(s.M, 0.0), cnt(s.M, 0.0), csq(s.M, 0.0), selected(s.M, 0.0), own(s.M, 0.0);
    for (std::size_t i = a; i < b; ++i) {
      const auto& h = s.history[i];
      n += h.n; arb += h.arbitratedSq; ora += h.oracleSq; common += h.common;
      for (std::size_t m = 0; m < s.M; ++m) {
        sq[m] += h.sq[m]; cnt[m] += h.cnt[m]; csq[m] += h.commonSq[m]; own[m] += h.ownArbSq[m];
        selected[m] += h.selected[m]; sel += h.selected[m];
      }
    }
    nlohmann::json methods = nlohmann::json::object();
    std::size_t best = 0;
    for (std::size_t m = 0; m < s.M; ++m) {
      methods[s.o.methods[m]] = {{"rmse", rmseOf(sq[m], cnt[m])}, {"rmse_common", rmseOf(csq[m], common)},
                                 {"arbitrated_rmse_own", rmseOf(own[m], cnt[m])},
                                 {"coverage", n > 0 ? cnt[m] / n : kNaN}, {"selected_share", sel > 0 ? selected[m] / sel : kNaN}};
      if (csq[m] < csq[best]) best = m;
    }
    out.push_back({{"calls", {a + 1, b}},
                   {"time_s", {s.history[a].time, s.history[b - 1].time}},
                   {"arbitrated_rmse", rmseOf(arb, n)}, {"oracle_rmse", rmseOf(ora, n)},
                   {"best_single_method", s.o.methods[best]}, {"methods", methods}});
  }
  return out;
}

}  // namespace trech::ml
