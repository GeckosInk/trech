# Engine contracts

[Documentation index](../README.md)

Configuration, hook APIs, runtime backends, precision and the Geant4 base of truth.

## Files

| Document or asset | Purpose |
| --- | --- |
| [CLI and live lab](cli.md) | Command-line usage, modes and JSON Lines sessions, including re-tuning a scenario's hooks between live batches. |
| [Engine trace](engine_trace.md) | Turn on the verbose engine log (`--trace`) and read its attribution summary: which results came from the engine, which were null, and which emits had no engine result behind them. |
| [Fields and field evolution](field_evolution.md) | Scalar fields and free-surface heights, candidate methods, local uncertainty and frozen transfer tests. |
| [Formal laws with Lean](formal_laws.md) | The optional Lean 4 and Mathlib proofs, their C++ and JavaScript counterparts, lattice checks during runs and instructions for checking the proofs. |
| [Geant4 features and limits](GEANT4_features_and_limits.md) | Pinned-version capabilities and responsibilities above the particle base. |
| [Adaptive precision](adaptive_precision.md) | Commands, budgets, refinement and limits. |
| [Output schema](output_schema.md) | JSON/JSONL contracts consumed by Studio and analysis tools. |
| [Scenario hook API](scenario_hooks.md) | Hook context, allowed operations, host numerical helpers (field errors, closed triangle-mesh geometry) and inference/provenance contracts. |
| [V8 JavaScript backend](v8.md) | Run scenarios and hooks on V8 instead of QuickJS: build, select, verify identical results, measure speed, limits. |
