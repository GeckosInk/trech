#pragma once

// Checks of a RECORDED arbitration (trech_arbitration_record_v1: options.record_arbitration of
// ctx.evolveField, record_arbitration of ctx.evolve, ctx.react, ctx.cascade and ctx.interact)
// against the Lean pairs Trech.Methods.Frozen, Trech.Methods.Unseen, Trech.Methods.LastError,
// Trech.Methods.Transfer, Trech.Methods.ErrorReading and Trech.Methods.EvidenceStart.
//
// `records` are the calls of one deployment in order; `state` is the trech_method_arbiter_v1 state
// that deployment was restored from, frozen. Shared by trech_field_evolution_cross_run (records of
// its own restores) and `test_formal_laws --recorded-arbitration` (records of a scenario run, used by
// scripts/validate_field_transfer.py).
//
// Checked, each against what the deployment recorded:
//  - call_alone: a fresh frozen restore given only that call's batch chooses the same
//    (selections_frozen), and the restored policy and leader never change (frozen_gate,
//    frozen_invariant);
//  - reference_free: the same with the call's reference removed (selections_frozen_reference_free);
//  - reversed_order: one restore stepped through the calls backwards (selections_frozen_perm);
//  - state_const: that restore's exported state is still the restored one (run_frozen);
//  - last_error: every element decided by own errors is one where the leader abstains or that is
//    unseen, and took the predicting method with the lowest recorded error of the reading in use;
//    every such element with a known one was decided that way (choice_own, both computed here
//    independently); within twice the largest distance of an error there from that reading, it is as
//    good as the best method (lowest_le_of_drift, now_inUse_le);
//  - error_reading: both recorded readings and which one was in use follow from the predictions and
//    references of the earlier records alone (meanReading, score_pos_iff), recomputed here;
//  - transfer: whether an unseen element without a known own error took the leader follows from the
//    restored state's comparison of that method with the prior, recomputed here (Transfer.choice);
//    where it did, it is the first method of the leader order that predicts there, and its mean
//    squared error over the deployment is within twice the largest drift of the prior's
//    (trusted_le_prior_of_drift);
//  - unseen: every other such element took the lower median of the finite
//    predictions, computed here independently, never a learned choice, and what an arbiter with no
//    evidence chooses on that batch (unseen_selects_lower_median, choice_unseen, choice_unseen_fresh).
// The first call of a learning restore must choose as recorded (select_before_reference), and a
// learning restore stepped through all calls is the control: `learningDiverges` counts the elements
// it chose differently, so a reader sees whether learning would have changed anything.
//
// `checkLearning` is the other half: the records of a run that LEARNED from its first call.
//  - replay: a new arbiter stepped through the calls chooses as recorded on every one;
//  - reference_free: at calls spread over the run, an arbiter taught by the earlier calls only chooses
//    the same without the call's own reference (select_before_reference);
//  - evidence_start: the median prior is in use exactly until `evidence_calls` calls have separated
//    the methods, counted here from the predictions and references (started_iff), and until then
//    every element takes the lower median (choice_before_start);
//  - transfer.recorded_scores: the comparison of every method with the prior that the run's arbiter
//    would export follows from the predictions and references alone, recomputed here call by call;
//  - unseen_needs_restore: no element of a run that learned its own laws is ever unseen.

#include "trech/core/FormalLaws.hpp"
#include "trech/ml/MethodArbiter.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace recorded_arbitration {

struct Outcome {
  std::vector<trech::formal::LawCheck> checks;
  std::size_t calls = 0, elements = 0, unseen = 0, learned = 0, abstentions = 0, learningDiverges = 0;
  std::size_t meanCalls = 0;  // calls on which the mean reading was in use
  std::size_t byLastError = 0, byNearLaw = 0, prior = 0;  // how the elements the leader leaves were decided
  std::size_t byTrusted = 0;   // unseen elements a trusted method decided
  std::string policy, leader;
};

// Selection, learned and unseen flags of every element, as one vector.
inline std::vector<double> flat(const std::vector<int>& selection, const std::vector<std::uint8_t>& learned,
                                const std::vector<std::uint8_t>& unseen) {
  std::vector<double> v;
  v.reserve(3 * selection.size());
  for (std::size_t e = 0; e < selection.size(); ++e)
    v.insert(v.end(), {static_cast<double>(selection[e]), static_cast<double>(learned[e]), static_cast<double>(unseen[e])});
  return v;
}
inline std::vector<double> flat(const trech::ml::MethodArbiterResult& r) { return flat(r.selection, r.learned, r.unseen); }

// The lower median of the distinct finite predictions (first output), the first method among equal
// values; -1 when no method predicts the element. Written apart from the engine on purpose.
inline int lowerMedian(const trech::ml::MethodArbiterBatch& b, std::size_t e, std::size_t M, std::size_t K) {
  std::vector<std::pair<double, int>> values;
  for (std::size_t m = 0; m < M; ++m) {
    bool finite = true;
    for (std::size_t k = 0; k < K; ++k) finite = finite && std::isfinite(b.predictions[(e * M + m) * K + k]);
    if (finite) values.push_back({b.predictions[(e * M + m) * K], static_cast<int>(m)});
  }
  std::sort(values.begin(), values.end());
  std::vector<std::pair<double, int>> distinct;
  for (const auto& v : values)
    if (distinct.empty() || distinct.back().first != v.first) distinct.push_back(v);
  return distinct.empty() ? -1 : distinct[(distinct.size() - 1) / 2].second;
}

// The two readings of the methods' own errors and the one in use, recomputed from the earlier
// records' predictions and references (one output, elements that keep their identity). Written apart
// from trech::ml::ErrorReading on purpose.
struct Readings {
  std::vector<double> lastGot, lastWant, meanGot, meanWant, useGot, useWant;
};
inline Readings recomputeReadings(const std::vector<trech::ml::ArbitrationRecord>& records) {
  Readings out;
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const auto& options = records.front().options;
  const std::size_t M = options.methods.size(), n = records.front().batch.count, size = n * M;
  const double lam = options.policyForgetting, floor = trech::ml::methodErrorFloor(records.front().batch.scale, 1);
  std::vector<std::vector<double>> graded;  // log(error + floor) of every graded interval since the last gap
  std::vector<double> last, ratios;
  auto known = [&](double v) { return std::isfinite(v) ? std::log(v + floor) : -1e300; };
  for (const auto& r : records) {
    const auto& b = r.batch;
    // The decayed mean, summed newest first.
    std::vector<double> mean(graded.empty() ? 0 : size, nan);
    for (std::size_t i = 0; i < mean.size(); ++i) {
      double weight = 0.0, sum = 0.0, w = 1.0;
      for (std::size_t k = graded.size(); k-- > 0 && w > 1e-18; w *= lam)
        if (std::isfinite(graded[k][i])) { weight += w; sum += w * graded[k][i]; }
      if (weight > 0) mean[i] = sum / weight;
    }
    double score = 0.0, w = 1.0;
    for (std::size_t k = ratios.size(); k-- > 0; w *= lam) score += w * ratios[k];
    if (b.lastError.size() == last.size() && b.meanError.size() == mean.size()) {
      for (std::size_t i = 0; i < last.size(); ++i) {
        out.lastGot.push_back(known(b.lastError[i])); out.lastWant.push_back(known(last[i]));
        out.meanGot.push_back(known(b.meanError[i])); out.meanWant.push_back(std::isfinite(mean[i]) ? mean[i] : -1e300);
      }
    } else {
      out.lastGot.push_back(1.0); out.lastWant.push_back(0.0);  // a reading is missing or extra
    }
    out.useGot.push_back(b.useMeanError ? 1.0 : 0.0);
    out.useWant.push_back(score > 1e-12 && !mean.empty() ? 1.0 : 0.0);
    if (!b.ranks) continue;  // no elapsed interval: nothing was tested
    if (b.reference.empty()) { last.clear(); graded.clear(); continue; }
    std::vector<double> errors(size, nan), logs(size, nan);
    for (std::size_t i = 0; i < size; ++i) {
      errors[i] = std::abs(b.predictions[i] - b.reference[i / M]);
      if (std::isfinite(errors[i])) logs[i] = std::log(errors[i] + floor); else errors[i] = nan;
    }
    if (!last.empty()) {
      double lastSq = 0.0, meanSq = 0.0, rows = 0.0;
      for (std::size_t e = 0; e < n; ++e) {
        if (!r.byLastError[e]) continue;
        int byLast = -1, byMean = -1;
        for (std::size_t m = 0; m < M; ++m) {
          const std::size_t i = e * M + m;
          if (!std::isfinite(errors[i])) continue;
          // The recorded values decide ties exactly as the engine saw them.
          if (std::isfinite(b.lastError[i]) && (byLast < 0 || b.lastError[i] < b.lastError[e * M + static_cast<std::size_t>(byLast)])) byLast = static_cast<int>(m);
          if (std::isfinite(b.meanError[i]) && (byMean < 0 || b.meanError[i] < b.meanError[e * M + static_cast<std::size_t>(byMean)])) byMean = static_cast<int>(m);
        }
        if (byLast < 0 || byMean < 0) continue;
        const double el = errors[e * M + static_cast<std::size_t>(byLast)], em = errors[e * M + static_cast<std::size_t>(byMean)];
        lastSq += el * el; meanSq += em * em; rows += 1.0;
      }
      if (rows > 0) ratios.push_back(std::log((lastSq + rows * floor * floor) / (meanSq + rows * floor * floor)));
    }
    last = std::move(errors);
    graded.push_back(std::move(logs));
  }
  return out;
}

// Every method against the prior (the lower median) on the elements it predicted, over all ranking
// calls (MethodArbiter's `versus_prior`): calls, rows, summed log ratio, both summed squared
// errors, five values per method. Written apart from the engine on purpose.
inline std::vector<double> versusPrior(const std::vector<trech::ml::MethodArbiterBatch>& batches, std::size_t M, std::size_t K) {
  std::vector<double> out(5 * M, 0.0);
  for (const auto& b : batches) {
    if (b.reference.empty() || !b.ranks) continue;
    const double floor = trech::ml::methodErrorFloor(b.scale, K);
    for (std::size_t m = 0; m < M; ++m) {
      double rows = 0.0, mine = 0.0, priors = 0.0;
      for (std::size_t e = 0; e < b.count; ++e) {
        const int median = lowerMedian(b, e, M, K);
        if (median < 0) continue;
        double a = 0.0, p = 0.0;
        for (std::size_t k = 0; k < K; ++k) {
          const double r = b.reference[e * K + k];
          a += std::pow(b.predictions[(e * M + m) * K + k] - r, 2);
          p += std::pow(b.predictions[(e * M + static_cast<std::size_t>(median)) * K + k] - r, 2);
        }
        if (!std::isfinite(a) || !std::isfinite(p)) continue;
        rows += 1.0; mine += a / static_cast<double>(K); priors += p / static_cast<double>(K);
      }
      if (rows == 0.0) continue;
      const double tiny = rows * floor * floor;
      const double add[5] = {1.0, rows, std::log(priors + tiny) - std::log(mine + tiny), priors, mine};
      for (std::size_t i = 0; i < 5; ++i) out[5 * m + i] += add[i];
    }
  }
  return out;
}
inline std::vector<double> versusPrior(const nlohmann::json& state, std::size_t M) {
  std::vector<double> out(5 * M, 0.0);
  if (!state.contains("versus_prior")) return out;  // exported before 2026-12-24
  const char* names[5] = {"calls", "rows", "log", "prior_sq", "method_sq"};
  for (std::size_t m = 0; m < M; ++m)
    for (std::size_t i = 0; i < 5; ++i) out[5 * m + i] = state.at("versus_prior").at(names[i]).at(m).get<double>();
  return out;
}

// Transfer.IsPick from the versusPrior sums: the first of the leader order that predicts (`first`) if
// it is trusted, else the trusted method that predicts here with the highest mean log ratio per
// call, the first method on a tie; -1 without one. Written apart from the engine on purpose.
inline bool trusts(const std::vector<double>& versus, std::size_t m, std::size_t evidenceCalls) {
  const double* v = &versus[5 * m];
  return v[0] >= static_cast<double>(evidenceCalls) && v[2] > 0.0 && v[4] <= v[3];
}
inline int trustedPick(const std::vector<double>& versus, std::size_t evidenceCalls, int first,
                       const std::vector<bool>& predicts) {
  if (first < 0) return -1;
  if (trusts(versus, static_cast<std::size_t>(first), evidenceCalls)) return first;
  int pick = -1;
  double best = 0.0;
  for (std::size_t m = 0; m < predicts.size(); ++m) {
    if (!predicts[m] || !trusts(versus, m, evidenceCalls)) continue;
    const double rate = versus[5 * m + 2] / versus[5 * m];
    if (pick < 0 || rate > best) { pick = static_cast<int>(m); best = rate; }
  }
  return pick;
}

inline Outcome check(const std::vector<trech::ml::ArbitrationRecord>& records, const nlohmann::json& state) {
  namespace formal = trech::formal;
  using trech::ml::MethodArbiter;
  Outcome out;
  const std::size_t T = records.size();
  out.calls = T;
  if (!T) return out;
  out.policy = records.front().policy;
  out.leader = records.front().leader;
  std::vector<std::vector<double>> recorded(T), alone(T), blind(T), reversed(T), fresh(T), learning(T);
  std::vector<double> gateGot(2 * T, 0.0);
  std::string restoredText;
  std::vector<double> stateChanged(1, 1.0);

  // The five replays are independent of one another, so they run side by side.
  std::vector<std::function<void()>> replays;
  replays.push_back([&] {
    for (std::size_t t = 0; t < T; ++t) {
      auto one = MethodArbiter::fromState(state, true);
      const auto r = one.step(records[t].batch);
      alone[t] = flat(r);
      gateGot[2 * t] = r.policy == records[t].policy && records[t].policy == out.policy ? 1.0 : 0.0;
      gateGot[2 * t + 1] = r.leader == records[t].leader && records[t].leader == out.leader ? 1.0 : 0.0;
    }
  });
  replays.push_back([&] {
    auto one = MethodArbiter::fromState(state, true);
    for (std::size_t t = 0; t < T; ++t) {
      auto batch = records[t].batch;
      batch.reference.clear();
      blind[t] = flat(one.step(batch));
    }
  });
  replays.push_back([&] {
    auto one = MethodArbiter::fromState(state, true);
    const auto before = one.exportState();
    for (std::size_t t = T; t-- > 0;) reversed[t] = flat(one.step(records[t].batch));
    stateChanged[0] = one.exportState() == before ? 0.0 : 1.0;
  });
  replays.push_back([&] {
    for (std::size_t t = 0; t < T; ++t) {
      MethodArbiter none(records[t].options);
      fresh[t] = flat(none.step(records[t].batch));
    }
  });
  replays.push_back([&] {
    auto one = MethodArbiter::fromState(state, false);
    for (std::size_t t = 0; t < T; ++t) learning[t] = flat(one.step(records[t].batch));
  });
  std::vector<std::thread> threads;
  std::vector<std::exception_ptr> errors(replays.size());
  for (std::size_t i = 0; i < replays.size(); ++i)
    threads.emplace_back([&, i] {
      try { replays[i](); } catch (...) { errors[i] = std::current_exception(); }
    });
  for (auto& t : threads) t.join();
  for (const auto& e : errors) if (e) std::rethrow_exception(e);

  std::vector<double> want, aloneAll, blindAll, reversedAll, medianGot, medianWant, learnedGot, freshGot, freshWant;
  std::vector<double> ownGot, ownWant, flagGot, flagWant, driftExcess, driftBound;
  // The leader order and the comparison with the prior, both read from the restored state.
  const std::size_t methods = records.front().options.methods.size();
  const auto versus = versusPrior(state, methods);
  std::vector<std::size_t> order(methods);
  std::vector<double> rank(methods, std::numeric_limits<double>::infinity());
  for (std::size_t m = 0; m < methods; ++m) {
    order[m] = m;
    const auto& calls = state.at("ew_calls").at(m);
    if (calls.is_number() && calls.get<double>() > 0) rank[m] = state.at("ew_log").at(m).get<double>() / calls.get<double>();
  }
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return rank[a] < rank[b]; });
  std::vector<double> byTrustedGot, byTrustedWant, transferGot, transferWant;
  std::vector<double> nowRows(methods, 0.0), nowMine(methods, 0.0), nowPrior(methods, 0.0);
  for (std::size_t t = 0; t < T; ++t) {
    const auto& r = records[t];
    recorded[t] = flat(r.selection, r.learned, r.unseen);
    want.insert(want.end(), recorded[t].begin(), recorded[t].end());
    aloneAll.insert(aloneAll.end(), alone[t].begin(), alone[t].end());
    blindAll.insert(blindAll.end(), blind[t].begin(), blind[t].end());
    reversedAll.insert(reversedAll.end(), reversed[t].begin(), reversed[t].end());
    const std::size_t M = r.options.methods.size(), K = r.options.outputs;
    out.elements += r.batch.count;
    for (std::size_t e = 0; e < r.batch.count; ++e) {
      out.learned += r.learned[e];
      out.learningDiverges += learning[t][3 * e] != recorded[t][3 * e] ? 1 : 0;
      for (std::size_t m = 0; m < M; ++m) out.abstentions += std::isfinite(r.batch.predictions[(e * M + m) * K]) ? 0 : 1;
      out.unseen += r.unseen[e]; out.byLastError += r.byLastError[e]; out.byNearLaw += r.byNearLaw[e];
      // The lowest own error among the predicting methods, first method on a tie.
      const auto& b = r.batch;
      const auto& past = b.ownError();
      int own = -1;
      bool leaderPredicts = false;
      for (std::size_t m = 0; m < M; ++m) {
        bool predicts = true;
        for (std::size_t k = 0; k < K; ++k) predicts = predicts && std::isfinite(b.predictions[(e * M + m) * K + k]);
        if (!predicts) continue;
        if (r.options.methods[m] == r.leader) leaderPredicts = true;
        if (past.empty() || !std::isfinite(past[e * M + m])) continue;
        if (own < 0 || past[e * M + m] < past[e * M + static_cast<std::size_t>(own)]) own = static_cast<int>(m);
      }
      const bool applies = r.policy != "candidate_median" && own >= 0 && (r.unseen[e] || !leaderPredicts);
      flagGot.push_back(r.byLastError[e]);
      flagWant.push_back(applies ? 1.0 : 0.0);
      if (applies) {
        ownGot.push_back(r.selection[e]);
        ownWant.push_back(own);
        if (K == 1 && !b.reference.empty() && std::isfinite(b.reference[e])) {
          double drift = 0.0, best = std::numeric_limits<double>::infinity();
          auto now = [&](std::size_t m) { return std::abs(b.predictions[e * M + m] - b.reference[e]); };
          for (std::size_t m = 0; m < M; ++m) {
            if (!std::isfinite(b.predictions[e * M + m]) || !std::isfinite(past[e * M + m])) continue;
            drift = std::max(drift, std::abs(now(m) - past[e * M + m]));
            best = std::min(best, now(m));
          }
          driftExcess.push_back(now(static_cast<std::size_t>(own)) - best);
          driftBound.push_back(2.0 * drift);
        }
      }
      if (!r.unseen[e] || applies) { byTrustedGot.push_back(r.byTrusted[e]); byTrustedWant.push_back(0.0); continue; }
      int first = -1;
      std::vector<bool> here(M, true);
      for (std::size_t m = 0; m < M; ++m)
        for (std::size_t k = 0; k < K; ++k) here[m] = here[m] && std::isfinite(b.predictions[(e * M + m) * K + k]);
      if (r.policy != "candidate_median")
        for (std::size_t m : order) if (here[m]) { first = static_cast<int>(m); break; }
      const int pick = trustedPick(versus, r.options.evidenceCalls, first, here);
      const bool trusted = pick >= 0;
      byTrustedGot.push_back(r.byTrusted[e]);
      byTrustedWant.push_back(trusted ? 1.0 : 0.0);
      if (trusted) {
        ++out.byTrusted;
        transferGot.push_back(r.selection[e]);
        transferWant.push_back(pick);
        const auto f = static_cast<std::size_t>(pick);
        const auto p = static_cast<std::size_t>(lowerMedian(b, e, M, K));
        double mine = 0.0, priors = 0.0;
        for (std::size_t k = 0; k < K && !b.reference.empty(); ++k) {
          mine += std::pow(b.predictions[(e * M + f) * K + k] - b.reference[e * K + k], 2) / static_cast<double>(K);
          priors += std::pow(b.predictions[(e * M + p) * K + k] - b.reference[e * K + k], 2) / static_cast<double>(K);
        }
        if (!b.reference.empty() && std::isfinite(mine) && std::isfinite(priors)) {
          nowRows[f] += 1.0; nowMine[f] += mine; nowPrior[f] += priors;
        }
        continue;
      }
      ++out.prior;
      medianGot.push_back(r.selection[e]);
      medianWant.push_back(lowerMedian(r.batch, e, M, K));
      learnedGot.push_back(r.learned[e]);
      freshGot.push_back(r.selection[e]);
      freshWant.push_back(fresh[t][3 * e]);
    }
  }
  const auto agree = [&](const char* law, const char* lean, const std::vector<double>& a, const std::vector<double>& b) {
    out.checks.push_back(formal::checkAgreement(law, lean, a, b, 0.0, 0.0));
  };
  agree("frozen.recorded_call_alone", "Trech.Methods.Frozen.selections_frozen", aloneAll, want);
  agree("frozen.recorded_gate_and_leader", "Trech.Methods.Frozen.frozen_gate", gateGot, std::vector<double>(gateGot.size(), 1.0));
  agree("frozen.recorded_reference_free", "Trech.Methods.Frozen.selections_frozen_reference_free", blindAll, want);
  agree("frozen.recorded_reversed_order", "Trech.Methods.Frozen.selections_frozen_perm", reversedAll, want);
  agree("frozen.recorded_state_const", "Trech.Methods.Frozen.run_frozen", stateChanged, {0.0});
  agree("frozen.recorded_learning_first_call", "Trech.Methods.Frozen.select_before_reference", learning[0], recorded[0]);
  agree("last_error.recorded_where", "Trech.Methods.LastError.choice", flagGot, flagWant);
  if (out.byLastError) {
    agree("last_error.recorded_choice", "Trech.Methods.LastError.choice_own", ownGot, ownWant);
    out.checks.push_back(formal::checkWithinBounds("last_error.recorded_drift_bound", "Trech.Methods.LastError.lowest_le_of_drift",
                                                   driftExcess, std::vector<double>(driftExcess.size(), 0.0), driftBound, 1e-9));
  }
  for (const auto& r : records) out.meanCalls += r.batch.useMeanError ? 1 : 0;
  if (records.front().options.outputs == 1 && T > 1 && !records.back().batch.meanError.empty()) {
    const auto readings = recomputeReadings(records);
    agree("error_reading.recorded_last", "Trech.Methods.ErrorReading.inUse", readings.lastGot, readings.lastWant);
    out.checks.push_back(formal::checkAgreement("error_reading.recorded_mean", "Trech.Methods.ErrorReading.meanReading",
                                                readings.meanGot, readings.meanWant, 1e-9, 1e-9));
    agree("error_reading.recorded_in_use", "Trech.Methods.ErrorReading.score_pos_iff", readings.useGot, readings.useWant);
  }
  agree("transfer.recorded_where", "Trech.Methods.Transfer.choice", byTrustedGot, byTrustedWant);
  if (out.byTrusted) {
    agree("transfer.recorded_choice", "Trech.Methods.Transfer.choice_unseen_pick", transferGot, transferWant);
    std::vector<double> excess, bound;
    for (std::size_t m = 0; m < methods; ++m) {
      if (nowRows[m] == 0.0) continue;
      const double l = nowMine[m] / nowRows[m], p = nowPrior[m] / nowRows[m];
      const double L = versus[5 * m + 4] / versus[5 * m + 1], P = versus[5 * m + 3] / versus[5 * m + 1];
      excess.push_back(l - p);
      bound.push_back(2.0 * std::max(std::abs(l - L), std::abs(p - P)));
    }
    if (!excess.empty())
      out.checks.push_back(formal::checkWithinBounds("transfer.recorded_drift_bound", "Trech.Methods.Transfer.trusted_le_prior_of_drift",
                                                     excess, std::vector<double>(excess.size(), -std::numeric_limits<double>::max()), bound, 1e-12));
  }
  if (out.prior) {
    agree("unseen.recorded_lower_median", "Trech.Methods.Unseen.unseen_selects_lower_median", medianGot, medianWant);
    agree("unseen.recorded_not_learned", "Trech.Methods.Unseen.choice_unseen", learnedGot, std::vector<double>(out.prior, 0.0));
    agree("unseen.recorded_fresh_choice", "Trech.Methods.Unseen.choice_unseen_fresh", freshGot, freshWant);
  }
  return out;
}

struct LearningOutcome {
  std::vector<trech::formal::LawCheck> checks;
  std::size_t calls = 0, elements = 0, graded = 0;
  std::size_t separating = 0;   // calls that told the methods apart
  std::size_t priorCalls = 0;   // calls decided by the median prior
  std::size_t learnedCalls = 0; // calls on which the learned policy was applied
  std::string leader;           // on the last call
};

// Whether the call's methods have mean squared errors that differ above the squared floor
// (EvidenceStart.Separates), over the elements some method predicts. Written apart from the engine.
inline bool separates(const trech::ml::ArbitrationRecord& r) {
  const auto& b = r.batch;
  if (b.reference.empty() || !b.ranks) return false;
  const std::size_t M = r.options.methods.size(), K = r.options.outputs;
  double lo = std::numeric_limits<double>::infinity(), hi = 0.0;
  bool any = false, chosenGraded = false;
  for (std::size_t m = 0; m < M; ++m) {
    double sum = 0.0, count = 0.0;
    for (std::size_t e = 0; e < b.count; ++e) {
      double square = 0.0;
      for (std::size_t k = 0; k < K; ++k) {
        const double d = b.predictions[(e * M + m) * K + k] - b.reference[e * K + k];
        square += d * d;
      }
      if (!std::isfinite(square)) continue;
      sum += square / static_cast<double>(K);
      count += 1.0;
      if (r.selection[e] == static_cast<int>(m)) chosenGraded = true;
    }
    if (count == 0.0) continue;
    any = true;
    lo = std::min(lo, sum / count);
    hi = std::max(hi, sum / count);
  }
  const double floor = trech::ml::methodErrorFloor(b.scale, K);
  return any && chosenGraded && hi - lo > floor * floor;
}

inline LearningOutcome checkLearning(const std::vector<trech::ml::ArbitrationRecord>& records) {
  namespace formal = trech::formal;
  using trech::ml::MethodArbiter;
  LearningOutcome out;
  const std::size_t T = records.size();
  out.calls = T;
  if (!T) return out;
  out.leader = records.back().leader;
  std::vector<std::size_t> probes;  // calls checked without their reference
  for (std::size_t i = 0; i < 8; ++i) {
    const std::size_t t = T > 1 ? i * (T - 1) / 7 : 0;
    if (probes.empty() || probes.back() != t) probes.push_back(t);
  }
  std::vector<std::vector<double>> replay(T), blind(probes.size());
  nlohmann::json learnedState;
  std::vector<std::function<void()>> jobs;
  jobs.push_back([&] {
    MethodArbiter one(records.front().options);
    for (std::size_t t = 0; t < T; ++t) replay[t] = flat(one.step(records[t].batch));
    learnedState = one.exportState();
  });
  for (std::size_t i = 0; i < probes.size(); ++i)
    jobs.push_back([&, i] {
      MethodArbiter one(records.front().options);
      for (std::size_t t = 0; t < probes[i]; ++t) (void)one.step(records[t].batch);
      auto batch = records[probes[i]].batch;
      batch.reference.clear();
      blind[i] = flat(one.step(batch));
    });
  std::vector<std::thread> threads;
  std::vector<std::exception_ptr> errors(jobs.size());
  for (std::size_t i = 0; i < jobs.size(); ++i)
    threads.emplace_back([&, i] {
      try { jobs[i](); } catch (...) { errors[i] = std::current_exception(); }
    });
  for (auto& t : threads) t.join();
  for (const auto& e : errors) if (e) std::rethrow_exception(e);

  std::vector<double> want, got, blindWant, blindGot, startGot, startWant, priorGot, priorWant, unseenGot;
  std::size_t counted = 0;
  for (std::size_t t = 0; t < T; ++t) {
    const auto& r = records[t];
    const auto recorded = flat(r.selection, r.learned, r.unseen);
    want.insert(want.end(), recorded.begin(), recorded.end());
    got.insert(got.end(), replay[t].begin(), replay[t].end());
    const bool started = counted >= r.options.evidenceCalls;
    startGot.push_back(r.policy == "candidate_median" ? 0.0 : 1.0);
    startWant.push_back(started ? 1.0 : 0.0);
    out.elements += r.batch.count;
    out.graded += r.batch.reference.empty() ? 0 : 1;
    out.priorCalls += r.policy == "candidate_median" ? 1 : 0;
    out.learnedCalls += r.policy == "learned_domains" ? 1 : 0;
    for (std::size_t e = 0; e < r.batch.count; ++e) {
      unseenGot.push_back(r.unseen[e]);
      if (started) continue;
      priorGot.push_back(r.selection[e]);
      priorWant.push_back(lowerMedian(r.batch, e, r.options.methods.size(), r.options.outputs));
    }
    if (separates(r)) ++counted;
  }
  out.separating = counted;
  for (std::size_t i = 0; i < probes.size(); ++i) {
    const auto& r = records[probes[i]];
    const auto recorded = flat(r.selection, r.learned, r.unseen);
    blindWant.insert(blindWant.end(), recorded.begin(), recorded.end());
    blindGot.insert(blindGot.end(), blind[i].begin(), blind[i].end());
  }
  const auto agree = [&](const char* law, const char* lean, const std::vector<double>& a, const std::vector<double>& b) {
    out.checks.push_back(formal::checkAgreement(law, lean, a, b, 0.0, 0.0));
  };
  agree("learning.recorded_replay", "", got, want);
  agree("learning.recorded_reference_free", "Trech.Methods.Frozen.select_before_reference", blindGot, blindWant);
  agree("evidence_start.recorded_started", "Trech.Methods.EvidenceStart.started_iff", startGot, startWant);
  agree("evidence_start.recorded_prior", "Trech.Methods.EvidenceStart.choice_before_start", priorGot, priorWant);
  std::vector<trech::ml::MethodArbiterBatch> batches;
  for (const auto& r : records) batches.push_back(r.batch);
  const auto& options = records.front().options;
  out.checks.push_back(formal::checkAgreement("transfer.recorded_scores", "Trech.Methods.Transfer.Trusted",
                                              versusPrior(learnedState, options.methods.size()),
                                              versusPrior(batches, options.methods.size(), options.outputs), 1e-9, 1e-9));
  agree("unseen.recorded_needs_restore", "Trech.Methods.Unseen.unseen_needs_restore", unseenGot, std::vector<double>(unseenGot.size(), 0.0));
  return out;
}

}  // namespace recorded_arbitration
