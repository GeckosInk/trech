# Precision profiles and runtime budgets — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [Panels, run reports and resource controls](../../studio/workspace/AGENTS.md) · [Scenario bundles and shared helpers](../../scenarios/bundles/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

- **Precision is a profile mapped onto scenario axes, never one global "quality" number.**
  `config.precision` carries a rung (`preview`/`balanced`/`high`/`convergence`, or `custom` when a
  control overrode it) plus the axes the scenario mapped onto it, each with a physics-agnostic role
  (`spatial`/`temporal`/`output`/`statistical`/`representation`), its control, unit, resolved value
  and `balanced` reference. C++ owns the vocabulary + uniform reporting
  ([`src/core/Config.cpp`](../../../src/core/Config.cpp), `precision_profile`/`precision_axes` in scores,
  `precision_profile`/`precision_axis_count` in provenance); the *ladder* lives in
  `helpers.precision` ([`js/trech_helpers.js`](../../../js/trech_helpers.js))
  because only the scenario knows what refining its own axis means. A `representation` axis is
  forced display-only by the parser, so a render knob can never read as improved physics.
- **Continuous precision and budgets:** `--refinement` injects `TRECH_REFINEMENT` for
  `helpers.precision.resolve` (or use JS `factor`); scenario bounds/overrides remain authoritative.
  `run.timeBudgetSeconds`/`--time-budget` are predictive batch-only soft event-boundary budgets,
  using `src/core/SimulationBudget.cpp` and a serial Geant4 manager. Run-end `n_events` is actual;
  `requested_events`, budget, wall time and stop reason are conditional metadata. Strict rejects
  timing budgets. `ScaleCascade` chooses dependency-ready stages within a band, with registration
  order breaking ties; optional third-argument `ctx.cascade` limits (`maxStages`, `targetOutputs`)
  disclose every omitted stage. No three-stage cap. Full contract: [`docs/engine/adaptive_precision.md`](../../../docs/engine/adaptive_precision.md).
- **Statistical precision target:** `run.precisionTarget {relativeStderr, minEvents}` /
  `--precision-target` (`src/core/PrecisionTarget.cpp`, Welford over each event's total deposit,
  the `system_event_edep_*` tally). `TrechEventAction` observes after `RecordEventSummary` and
  soft-aborts with the time budget; `TrechRunAction::stopReason` picks `precision_target` >
  `time_budget` > `event_limit`. Serial manager (`stopsOnEventOrder` in `GeantRunner.cpp`), so
  strict mode keeps replay; threads > 1 is refused in `applyRunOverrides`, lab/UI/macro in
  `runGeant4Impl`. Scores `precision_target` (`trech_precision_target_v1`); provenance
  `precision_target` / `stop_reason`. A sampling-error stop, never a model-accuracy claim.
  Since 2026-12-21 a stop also needs spread (`m2_ > 0`): equal tallies give an error of exactly
  0 and keep the run going (Lean pair `Trech.Methods.Welford`, checks in `test_formal_laws`).
  `precisionTarget.volume` / `--precision-volume` (2026-12-01) swaps the tally for one `scoreEdep`
  volume's per-event deposit (`TrechRunAction::ClosedEventVolumeEdepMeV`, copied as
  `RecordEventSummary` closes the event); validated in `applyRunOverrides`; `tally`/`volume`
  are written only for a volume target. `precisionTarget.tally: "primaries_transmitted_fraction"`
  (2026-12-02, config only) watches each event's transmitted primaries over its primaries
  (`TrechEventAction` differences `TrechRunAction::PrimariesTransmittedLocal` from the event's
  start); `Config.cpp` normalises the deposit tally names to empty and refuses unknown names and
  a volume with the fraction (`applyRunOverrides` also refuses `--precision-volume` with it);
  records name `tally` whenever it is not the total deposit (`PrecisionTarget::namesTally`), and
  scores write `mean` instead of `mean_mev` for the fraction. `primaries_uncollided_fraction` and
  `--precision-tally` (2026-12-02) follow the same path (`normalizePrecisionTally` in
  `Config.cpp`, shared by the config parser and `applyRunOverrides`;
  `TrechRunAction::PrimariesUncollidedLocal`). Tests: `test_adaptive_precision.cpp`,
  `tests/test_precision_target.py` (binomial check on 50 keV photons in water).
  `volume_hit_fraction` (2026-12-02) needs `volume` and keeps it: `TrechEventAction` turns
  `ClosedEventVolumeEdepMeV(volume)` into 1/0 (`PrecisionTarget::volumeHitFraction`); its mean is
  1 - that volume's `zero_fraction` (checked in `tests/test_precision_target.py`).
