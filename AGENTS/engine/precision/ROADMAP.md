# Precision profiles and runtime budgets — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Related owners: [Panels, run reports and resource controls](../../studio/workspace/ROADMAP.md) · [Scenario bundles and shared helpers](../../scenarios/bundles/ROADMAP.md).

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P2** · R4 · Soft deadlines cannot interrupt a long event, hook or initialization; confidence/error-driven space/time refinement needs validated scenario error estimates first. ([detail](#adaptive-precision-inference-depth-and-resource-scheduling))
- **P2** · R4 · Shared per-run inference budget: cascade caps are per call and batched `evolve`/`react`/`interact` calls are atomic. ([detail](#adaptive-precision-inference-depth-and-resource-scheduling))
- **P3** · R4 · Precision-target residuals: the stop watches the total per-event deposit, one scored volume's (2026-12-01) or the per-event transmitted or uncollided primary fraction (2026-12-02, also `--precision-tally`) or the share of events that hit a scored volume (`volume_hit_fraction`, 2026-12-02); let a run name other tallies (a declared emit, a volume's deposit-weighted or particle-type fractions) and grade several at once; a multi-threaded stop that stays reproducible (fixed event blocks merged in order); lab sessions and Studio's live lab. ([detail](#statistical-precision-target-2026-11-28))

## Statistical precision target (2026-11-28)

- [x] No stop without spread (2026-12-21): `PrecisionTarget::observe` also requires a positive
  Welford `m2_`. Before, a run whose first `minEvents` tallies were equal (common for 0/1
  fraction tallies: 886 of 4,000 seeded Bernoulli(0.95) runs at 30 events) stopped there
  reporting ±0%. Proved and checked as `Trech.Methods.Welford`
  ([formal record](../formal/ROADMAP.md#welford-2026-12-21)); `trech_precision_target` and
  `trech_adaptive_precision` still pass.

- [x] Scored-volume tally (2026-12-01): `run.precisionTarget.volume` / `--precision-volume <name>`
  makes the stop watch one `scoreEdep` volume's per-event deposit (`TrechRunAction` keeps the
  closed event's per-volume deposits; `ClosedEventVolumeEdepMeV` feeds `PrecisionTarget`).
  `applyRunOverrides` refuses an unknown/unscored volume and a volume without a target; config
  parse refuses an empty name. Scores/provenance add `tally: "volume_event_edep_mev"` and `volume`
  only for a volume target, so total-deposit records keep their bytes. Measured: a 30 mm water
  slab across a 1 MeV photon beam reached 10 % after 1036 events (achieved = the slab's own
  `volume_event_edep` stderr/mean to 1e-15) where the total reached it after 137.
  `trech_precision_target` 16/16 (7 new: early stop and estimator identity, differs from total,
  provenance, CLI equivalence, three refusals); `test_adaptive_precision` adds parse, round trip
  and refusals.

- [x] `run.precisionTarget {relativeStderr, minEvents}` / `--precision-target <r>`: a batch run stops
  (soft, after the event) once the standard error of the mean per-event deposited energy is at
  most r of the mean, after at least `minEvents` (default 30); `nEvents` stays the limit. This is
  the first engine error estimate that drives work: the Monte Carlo sampling error of the run's
  own tally, not a model-accuracy claim. Serial manager, so strict mode keeps byte replay;
  threads > 1, lab, UI and macro are refused. Scores `precision_target`
  (`trech_precision_target_v1`), `requested_events`, `stop_reason`; provenance target on
  `run_start` and outcome on `run_end`; conditional serialization keeps other config hashes.
  Measured: a 1 MeV photon beam into 200 mm of water with a 5% target stopped at 564 of 4000
  events, achieved 4.9966% = the run's `system_event_edep_stderr_mev / mean` (to 1e-15), and the
  replay was identical. CTest `trech_precision_target` 9/9 (early stop, estimator identity, strict
  replay, provenance, CLI flag equivalence, unreachable target, zero-deposit geantino, threads
  refusal, unchanged shape without a target); `test_adaptive_precision` adds the Welford-vs-direct
  estimator, min events, zero mean, NaN, parse/round-trip and refusals. Studio: the Precision dock's
  **Statistical precision** control and a run-summary section
  ([workspace roadmap](../../studio/workspace/ROADMAP.md#adaptive-precision-and-resources)).

<a name="volume-hit-precision-target-2026-12-02"></a>

## Volume-hit precision target (2026-12-02)

- [x] `precisionTarget.tally: "volume_hit_fraction"` with `volume` (or `--precision-tally
  volume_hit_fraction --precision-volume NAME`) stops on the share of events that deposit in that
  scored volume. Measured: 1 MeV photons through a 30 mm water slab, p = 0.150, 5 % after 2280
  events; mean = 1 - the slab's `zero_fraction` and the achieved error is binomial to 1e-9.
  Studio labels it "fraction of events with a deposit". Tests: `test_adaptive_precision.cpp`,
  `tests/test_precision_target.py`, `studio/tests/test_adaptive.py`.

<a name="transmitted-fraction-precision-target-2026-12-02"></a>

- [x] Transmitted-fraction tally (2026-12-02). `precisionTarget.tally:
  "primaries_transmitted_fraction"` stops on the mean of each event's transmitted primaries over
  its primaries. Measured: 50 keV photons in a 200 mm water world, 5 % target, stopped at 531 of
  4000 events with p = 0.431 and achieved 4.988 % = the binomial `sqrt(p(1-p)/(n-1))/p` of the
  run (to 1e-9). Inconsistent tally/volume combinations and unknown names are refused; spelled-out
  deposit tallies keep the default's config bytes. Same day: `primaries_uncollided_fraction`
  (1 MeV photons, p = 0.463, 467 events, binomial match) and `--precision-tally`, which matches
  the config block. CTest `trech_precision_target` 25/25, `trech_adaptive_precision`.

## Adaptive precision, inference depth and resource scheduling

- [x] Continuous scenario refinement (`--refinement`, JS `factor`) within authored axis bounds;
  explicit unsupported-scenario failures and actual-axis reporting.
- [x] C++ `SimulationBudget`: predictive serial runs stop at whole event boundaries using measured
  EWMA event cost; actual/requested counts and stop reason agree across scores/provenance/scene.
  Strict runs reject time-based scheduling; existing no-budget config serialization is unchanged.
- [x] Arbitrary cascade depth, dependency-ready scheduling within bands, deterministic stage caps
  and target-output early exit with skipped-stage traces. Twelve-stage forward/reverse chains tested.
- [x] Studio continuous refinement/time controls and adaptive representation detail/resources.
- [x] Evolvo pinned in `thirds/evolvo`; optional offline GFSL width/depth search and portable model
  export, with disjoint training/selection/test runs. Ordinary trainer supports `--depth`.
- [ ] Residual: soft deadlines cannot interrupt a long event/hook or bound initialization;
  confidence/error-driven spatial/time-step refinement requires validated scenario-specific error
  estimates. No automatic accuracy claim follows from a resource budget.
- [ ] Residual: batched evolve/react/interact calls remain atomic; cascade caps are per property
  call, not a shared per-run inference budget. Model discovery/training/deployment remain explicit.
- [x] Evolutionary search beyond uniform MLP width/depth: the GFSL-NN language (2026-11-17)
  searches DAGs of primitives and macros with per-row activations. Candidate training stays
  atomic under its time budget.
- [x] (2026-11-27) Measured search-quality comparison on Geant4 runs: `trech-compare-search`
  ranks grid, random, Evolvo width/depth, random GFSL-NN, learned GFSL-NN and knowledge reuse with
  one trainer and equal budgets on the 222 particle-observer runs (20 seeds). No strategy beats a
  24-point grid on held-out runs; the learned search transfers worse than its selection loss.
  [Results](../../../docs/inference/evolvo_architectures.md#search-quality-on-geant4-runs-2026-11-27);
  follow-ups are owned by the [training queue](../../tooling/training/ROADMAP.md#priority-queue).
