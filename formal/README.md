# TRECH formal laws (optional Lean package)

Lean 4 definitions and proofs that sit beside TRECH's classic C++/JavaScript implementations,
for validation. Lean is optional: the classic code is what runs, and nothing in the TRECH build
needs this folder. Guide: [`docs/engine/formal_laws.md`](../docs/engine/formal_laws.md).
Contract: [formal-laws handbook](../AGENTS/engine/formal/AGENTS.md).

| File | Lean namespace | Classic implementation |
| --- | --- | --- |
| [`Trech/Laws/Compton.lean`](Trech/Laws/Compton.lean) | `Trech.Laws.Compton` | [`KleinNishina.hpp`](../include/trech/sim/KleinNishina.hpp), [`trech_formal_laws.js`](../js/trech_formal_laws.js) |
| [`Trech/Laws/EnergyBalance.lean`](Trech/Laws/EnergyBalance.lean) | `Trech.Laws.EnergyBalance` | [`EnergyBalance.hpp`](../include/trech/sim/EnergyBalance.hpp) (read on Geant4 Compton steps in [`SteppingAction.cpp`](../src/sim/SteppingAction.cpp)) |
| [`Trech/Laws/TwoBody.lean`](Trech/Laws/TwoBody.lean) | `Trech.Laws.TwoBody` | [`KleinNishina.hpp`](../include/trech/sim/KleinNishina.hpp), [`EnergyBalance.hpp`](../include/trech/sim/EnergyBalance.hpp) (momentum balance) |
| [`Trech/Laws/Attenuation.lean`](Trech/Laws/Attenuation.lean) | `Trech.Laws.Attenuation` | [`AnalyticCrossCheck.cpp`](../src/sim/AnalyticCrossCheck.cpp), [`trech_formal_laws.js`](../js/trech_formal_laws.js) |
| [`Trech/Methods/Lattice.lean`](Trech/Methods/Lattice.lean) | `Trech.Methods.Lattice` | [`LatticeKinetic.cpp`](../src/core/LatticeKinetic.cpp), [`LatticeContinuum.cpp`](../src/core/LatticeContinuum.cpp) |
| [`Trech/Methods/Transition.lean`](Trech/Methods/Transition.lean) | `Trech.Methods.Transition` | [`DiscreteTransition.cpp`](../src/ml/DiscreteTransition.cpp) (channel probabilities and count conservation) |
| [`Trech/Methods/Evolve.lean`](Trech/Methods/Evolve.lean) | `Trech.Methods.Evolve` | [`BoundedStep.hpp`](../include/trech/ml/BoundedStep.hpp), called by [`StateEvolution.cpp`](../src/ml/StateEvolution.cpp) and [`PairInteraction.cpp`](../src/ml/PairInteraction.cpp) (bounded explicit step) |
| [`Trech/Methods/SetPool.lean`](Trech/Methods/SetPool.lean) | `Trech.Methods.SetPool` | [`GenericSurrogate.cpp`](../src/ml/GenericSurrogate.cpp) (set-network pooling and message passing) |
| [`Trech/Methods/OutputLink.lean`](Trech/Methods/OutputLink.lean) | `Trech.Methods.OutputLink` | [`GenericSurrogate.cpp`](../src/ml/GenericSurrogate.cpp) (`exp` and `sigmoid` output transforms) |
| [`Trech/Methods/Withhold.lean`](Trech/Methods/Withhold.lean) | `Trech.Methods.Withhold` | [`DomainLearner.cpp`](../src/ml/DomainLearner.cpp) (`withholdExtrapolated`, the `ctx.learnDomains` trust gate) |
| [`Trech/Methods/Wall.lean`](Trech/Methods/Wall.lean) | `Trech.Methods.Wall` | [`LatticeKinetic.cpp`](../src/core/LatticeKinetic.cpp) (`scalarStep`, anti-bounce-back Dirichlet links) |
| [`Trech/Methods/Force.lean`](Trech/Methods/Force.lean) | `Trech.Methods.Force` | [`LatticeKinetic.cpp`](../src/core/LatticeKinetic.cpp) (`flowStep`, Guo body force with the half-step velocity) |
| [`Trech/Methods/Relax.lean`](Trech/Methods/Relax.lean) | `Trech.Methods.Relax` | [`LatticeKinetic.cpp`](../src/core/LatticeKinetic.cpp) (the scalar lattice's relaxation source) |
| [`Trech/Methods/MovingWall.lean`](Trech/Methods/MovingWall.lean) | `Trech.Methods.MovingWall` | [`LatticeKinetic.cpp`](../src/core/LatticeKinetic.cpp), [`LatticeContinuum.cpp`](../src/core/LatticeContinuum.cpp) (moving-wall bounce-back of the flow lattice) |
| [`Trech/Methods/Advect.lean`](Trech/Methods/Advect.lean) | `Trech.Methods.Advect` | [`LatticeKinetic.cpp`](../src/core/LatticeKinetic.cpp) (`scalarStep`, the advection flux of the scalar lattice) |
| [`Trech/Methods/Buoyancy.lean`](Trech/Methods/Buoyancy.lean) | `Trech.Methods.Buoyancy` | [`LatticeKinetic.cpp`](../src/core/LatticeKinetic.cpp) (`advanceLattice`, the convective coupling's mean-reference buoyancy) |
| [`Trech/Methods/Splitting.lean`](Trech/Methods/Splitting.lean) | `Trech.Methods.Splitting` | [`LatticeKinetic.cpp`](../src/core/LatticeKinetic.cpp) (`advanceLattice`, the step order of the convective coupling) |
| [`Trech/Methods/Stop.lean`](Trech/Methods/Stop.lean) | `Trech.Methods.Stop` | [`LatticeKinetic.cpp`](../src/core/LatticeKinetic.cpp) (`advanceLattice`, the stop on a nonphysical cell) |
| [`Trech/Methods/Projection.lean`](Trech/Methods/Projection.lean) | `Trech.Methods.Projection` | [`FieldMethods.cpp`](../src/ml/FieldMethods.cpp) (overlap-weighted projection and reference nudging) |
| [`Trech/Methods/NeighbourSet.lean`](Trech/Methods/NeighbourSet.lean) | `Trech.Methods.NeighbourSet` | [`FieldMethods.cpp`](../src/ml/FieldMethods.cpp) (`neighbour_set_operator`: antisymmetric pair pooling, conservative shared readout) |
| [`Trech/Methods/Timestep.lean`](Trech/Methods/Timestep.lean) | `Trech.Methods.Timestep` | [`FieldMethods.cpp`](../src/ml/FieldMethods.cpp) (`buildLattice`, the timestep of the lattice field methods) |
| [`Trech/Methods/Rates.lean`](Trech/Methods/Rates.lean) | `Trech.Methods.Rates` | [`LatticeContinuum.cpp`](../src/core/LatticeContinuum.cpp) (`Lattice::Lattice`, the TRT relaxation rates) |
| [`Trech/Methods/VelocitySets.lean`](Trech/Methods/VelocitySets.lean) | `Trech.Methods.VelocitySets` | [`LatticeContinuum.cpp`](../src/core/LatticeContinuum.cpp) (`sets`, the four velocity tables and their moments) |
| [`Trech/Methods/AbsentSlot.lean`](Trech/Methods/AbsentSlot.lean) | `Trech.Methods.AbsentSlot` | [`GroupHierarchy.cpp`](../src/ml/GroupHierarchy.cpp) (coverage of the absent slots `ctx.lift` fills) |
| [`Trech/Methods/Group.lean`](Trech/Methods/Group.lean) | `Trech.Methods.Group` | [`GroupHierarchy.cpp`](../src/ml/GroupHierarchy.cpp) (group assembly of `ctx.lift`, its recursion to any depth and its lineage flags) |
| [`Trech/Methods/LeastSquares.lean`](Trech/Methods/LeastSquares.lean) | `Trech.Methods.LeastSquares` | [`LeastSquaresStatistics.hpp`](../include/trech/ml/LeastSquaresStatistics.hpp), called by [`DomainLearner.cpp`](../src/ml/DomainLearner.cpp) (split score) |
| [`Trech/Methods/PairInteraction.lean`](Trech/Methods/PairInteraction.lean) | `Trech.Methods.PairInteraction` | [`PairInteraction.cpp`](../src/ml/PairInteraction.cpp) (antisymmetric exchange) |
| [`Trech/Methods/MessagePassing.lean`](Trech/Methods/MessagePassing.lean) | `Trech.Methods.MessagePassing` | [`PairInteraction.cpp`](../src/ml/PairInteraction.cpp) (messages between pair stages: reach, conservation, passes) |
| [`Trech/Methods/DomainRoute.lean`](Trech/Methods/DomainRoute.lean) | `Trech.Methods.DomainRoute` | [`DomainRouting.cpp`](../src/ml/DomainRouting.cpp) (which rival law serves an element) |
| [`Trech/Methods/Arbiter.lean`](Trech/Methods/Arbiter.lean) | `Trech.Methods.Arbiter` | [`MethodArbiter.cpp`](../src/ml/MethodArbiter.cpp) |
| [`Trech/Methods/Band.lean`](Trech/Methods/Band.lean) | `Trech.Methods.Band` | [`StateEvolution.cpp`](../src/ml/StateEvolution.cpp) (stage order inside a `ctx.evolve` scale band) |
| [`Trech/Methods/Route.lean`](Trech/Methods/Route.lean) | `Trech.Methods.Route` | [`DomainLearner.cpp`](../src/ml/DomainLearner.cpp) (domain routing, splits and merges of `ctx.learnDomains`) |
| [`Trech/Methods/Cascade.lean`](Trech/Methods/Cascade.lean) | `Trech.Methods.Cascade` | [`ScaleCascade.cpp`](../src/ml/ScaleCascade.cpp) (registration order of `ctx.cascade` stages) |
| [`Trech/Methods/Coverage.lean`](Trech/Methods/Coverage.lean) | `Trech.Methods.Coverage` | [`GenericSurrogate.cpp`](../src/ml/GenericSurrogate.cpp) (the pruned joint-coverage scan) |
| [`Trech/Methods/Domain.lean`](Trech/Methods/Domain.lean) | `Trech.Methods.Domain` | [`GenericSurrogate.cpp`](../src/ml/GenericSurrogate.cpp) (the per-feature domain verdict and the occupancy bin) |
| [`Trech/Methods/Decay.lean`](Trech/Methods/Decay.lean) | `Trech.Methods.Decay` | [`DecayedScore.hpp`](../include/trech/ml/DecayedScore.hpp), called by [`MethodArbiter.cpp`](../src/ml/MethodArbiter.cpp) (decayed prequential scores and the leader ranking) |

[`laws.json`](laws.json) lists the pairs. `tests/test_formal_law_pairs.py` checks that both sides
exist and cite each other; `tests/test_formal_laws.cpp` runs the classic code against each
statement. Neither needs Lean.

**Status (2026-12-04): all 219 theorems compile and use only the standard axioms**
(`propext`, `Classical.choice`, `Quot.sound`), with Lean `v4.37.0-rc2` and Mathlib
`f32678fb`, on macOS arm64. Transition counts are proved over mathematical integers.
Checks for real-valued proofs state a tolerance where the classic results round.

Set up once (the Mathlib cache is about 7 GB, kept in ignored `thirds/mathlib4/.lake`):

```bash
brew install elan-init        # or the elan installer; the toolchain follows lean-toolchain
../scripts/pull_lean.sh
lake exe cache get
```

Check the proofs (build plus axiom audit, about 12 s once cached):

```bash
python3 ../scripts/check_lean_laws.py
python3 ../scripts/check_lean_laws.py --report ../build/lean_audit.json   # also save the audit as JSON
```

`lake` must match [`lean-toolchain`](lean-toolchain), which must equal
`thirds/mathlib4/lean-toolchain`; after a Mathlib pull, copy it, run `lake update` and
`lake exe cache get` again, and commit [`lake-manifest.json`](lake-manifest.json).
Configuring TRECH with `-DTRECH_ENABLE_LEAN_CHECK=ON` registers the same check as the CTest
entry `trech_formal_lean_build`.

Every file uses Lean's module system: `module`, `public import` for what the statements need,
plain `import` for proof tactics, and `@[expose] public section`.
