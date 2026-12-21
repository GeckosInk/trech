#pragma once

#include <cstdint>
#include <string>
#include <utility>

namespace trech {

// Statistical stopping rule for a Monte Carlo run (`run.precisionTarget`): after each event the
// engine adds that event's total deposited energy (or, with `volume`, the event's deposit in that
// scored volume; with `tally: "primaries_transmitted_fraction"`, the fraction of the event's
// primaries that reached the world boundary; with `tally: "volume_hit_fraction"` and `volume`,
// 1 when the event deposited energy in that scored volume and 0 otherwise) and stops the run once the standard error of
// the mean, relative to the mean, is at most `relativeStderr` (and at least `minEvents` events
// ran). This is the engine's own sampling-error estimate of the run's main tally, the same
// estimator as `system_event_edep_stderr_mev`; it says nothing about the physics model's
// accuracy. A run whose events deposit nothing (mean 0) never reaches it, and neither does one
// whose tallies have all been equal so far (no spread: the estimate would be exactly 0 with no
// evidence of the error; since 2026-12-21). Lean pair: Trech.Methods.Welford.
//
// Evaluated on the event order, so runs use a serial kernel: the stop is then a pure function
// of the seed and config, and strict runs stay byte-reproducible.
class PrecisionTarget {
 public:
  // `volume` names the scored volume whose per-event deposit is the tally; empty = the event's
  // total deposit. `tally` = "primaries_transmitted_fraction" watches the per-event fraction of
  // primaries that reach the world boundary instead, "primaries_uncollided_fraction" those that
  // reach it without interacting (then `volume` is empty). "volume_hit_fraction" watches whether
  // each event deposited anything in `volume` (then `volume` is required).
  PrecisionTarget(double relativeStderr, int minEvents, std::string volume = {},
                  std::string tally = {})
      : target_(relativeStderr), minEvents_(minEvents), volume_(std::move(volume)),
        named_(std::move(tally)) {}
  void begin();
  // Adds one event's tally; returns true once the target is reached (and stays true).
  bool observe(double value);
  bool reached() const { return reached_; }
  std::int64_t events() const { return n_; }
  double mean() const { return mean_; }
  // Standard error of the mean over |mean|; +infinity before two events or with a zero mean.
  double relativeStderr() const;
  double target() const { return target_; }
  int minEvents() const { return minEvents_; }
  const std::string& volume() const { return volume_; }
  // The tally's name in scores: "event_edep_mev", "volume_event_edep_mev" for a volume, or the
  // named other tally ("primaries_transmitted_fraction").
  const char* tally() const {
    if (!named_.empty()) return named_.c_str();
    return volume_.empty() ? "event_edep_mev" : "volume_event_edep_mev";
  }
  // True when the tally is a per-event fraction rather than a deposit in MeV.
  bool fractionTally() const { return !named_.empty(); }
  bool uncollidedFraction() const { return named_ == "primaries_uncollided_fraction"; }
  bool volumeHitFraction() const { return named_ == "volume_hit_fraction"; }
  // True when the tally is not the total deposit (records then name it).
  bool namesTally() const { return !volume_.empty() || !named_.empty(); }

 private:
  double target_;
  int minEvents_;
  std::string volume_;
  std::string named_;
  std::int64_t n_ = 0;
  double mean_ = 0.0;
  double m2_ = 0.0;  // Welford sum of squared deviations
  bool reached_ = false;
};

}  // namespace trech
