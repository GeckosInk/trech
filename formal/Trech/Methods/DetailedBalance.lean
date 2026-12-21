module

public import Mathlib.Analysis.SpecialFunctions.Log.Basic
public import Mathlib.Algebra.BigOperators.Field
public import Mathlib.Algebra.Order.BigOperators.Group.Finset
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum

/-!
# Detailed balance of `ctx.react`'s balanced channels

Role: `method_property`. These theorems state why the engine's Metropolis acceptance makes a
balanced `ctx.react` step leave a declared stationary distribution invariant, whatever the
learned attempt model; they say nothing about which distribution a scenario declares.

Classic implementation (the running path): `src/ml/DiscreteTransition.cpp`. A channel that names
a `log_balance` aux (`TransitionChannel::balanceAux`, `include/trech/ml/DiscreteTransition.hpp`)
carries, per element, `L = ln (π(target) / π(current))`. After clamping, renormalisation and
arbitration the engine multiplies that channel's final odds by `detailedBalanceAcceptance L`, the
Metropolis acceptance `min 1 (exp L)` (`acceptance`), and rebuilds the event hazard as
`min 1 (∑ odds)`. With `hazardMode "uniform"` one learned event hazard `h` is split evenly over the
channels, so a channel and its reverse are attempted with exactly the same odds `h / n`.

* `acceptance_reverse`: `acceptance L = exp L · acceptance (-L)`, the log form the engine reads.
* `pair_balance`: with equal attempt odds `a` from both states,
  `π x · a · acceptance (ln (π y / π x)) = π y · a · acceptance (ln (π x / π y))`.
* `accepted_sum_le_one` and `fired_eq_accepted`: accepted odds of a probability vector never sum
  above 1, so the rebuilt event hazard is their sum and each channel fires with exactly
  `attempt · acceptance` (with `Trech.Methods.Transition.stepProbability_direct`).
* `stationary`: on a finite state space, a step whose off-diagonal moves satisfy detailed
  balance, and that stays put with the remaining probability (a refused or rejected move stays),
  keeps `π`: `∑ x, π x · K x y = π y`. `metropolis_stationary` combines the two.
* `unequal_attempts_break`: with unequal attempt odds for a channel and its reverse (a weighted
  route that learned different weights), detailed balance fails even with the acceptance.

Mathlib states the general measure form, `ProbabilityTheory.Kernel.IsReversible.invariant`
(`Mathlib/Probability/Kernel/Invariance.lean`): a reversible Markov kernel leaves its measure
invariant. It has no finite real-matrix form and no Metropolis acceptance; `stationary` is the
finite statement the engine's per-element step needs, proved with `Finset.add_sum_erase`,
`Finset.sum_sub_distrib` and `Finset.mul_sum`; `Real.exp_log`, `Real.log_inv` and
`Real.exp_neg` give the acceptance identities.

Conformance: `tests/test_formal_laws.cpp` (`detailedBalancePairs`) checks the acceptance identity
on the classic function, the pair balance of the odds `DiscreteTransition::react` reports in the
uniform mode, that no balanced row needs renormalisation, and a long fixed-temperature run of
a Boltzmann level ladder through `react` whose level occupancy stays at `π` (with an unbalanced
negative control that drifts away). A NaN log ratio accepts nothing (`0`); Lean's reals have no
NaN, so the C++ check covers it.
-/

@[expose] public section

open Finset

namespace Trech.Methods.DetailedBalance

/-- The Metropolis acceptance of a move whose stationary log ratio is `L`. -/
noncomputable def acceptance (L : ℝ) : ℝ := min 1 (Real.exp L)

theorem acceptance_pos (L : ℝ) : 0 < acceptance L :=
  lt_min one_pos (Real.exp_pos L)

theorem acceptance_le_one (L : ℝ) : acceptance L ≤ 1 := min_le_left _ _

/-- An uphill-in-`π` move (`L ≥ 0`) is always accepted. -/
theorem acceptance_of_nonneg {L : ℝ} (hL : 0 ≤ L) : acceptance L = 1 :=
  min_eq_left (Real.one_le_exp hL)

/-- A downhill-in-`π` move (`L ≤ 0`) is accepted with probability `exp L`. -/
theorem acceptance_of_nonpos {L : ℝ} (hL : L ≤ 0) : acceptance L = Real.exp L :=
  min_eq_right (Real.exp_le_one_iff.mpr hL)

/-- Log form of detailed balance: a move's acceptance is `exp L` times its reverse's. -/
theorem acceptance_reverse (L : ℝ) : acceptance L = Real.exp L * acceptance (-L) := by
  rcases le_total 0 L with hL | hL
  · rw [acceptance_of_nonneg hL, acceptance_of_nonpos (neg_nonpos.mpr hL), ← Real.exp_add,
      add_neg_cancel, Real.exp_zero]
  · rw [acceptance_of_nonpos hL, acceptance_of_nonneg (neg_nonneg.mpr hL), mul_one]

/-- Detailed balance of one pair of states under equal attempt odds `a`. -/
theorem pair_balance {px py : ℝ} (a : ℝ) (hx : 0 < px) (hy : 0 < py) :
    px * (a * acceptance (Real.log (py / px))) = py * (a * acceptance (Real.log (px / py))) := by
  have hrev : Real.log (px / py) = -Real.log (py / px) := by
    rw [← Real.log_inv, inv_div]
  rw [hrev, acceptance_reverse (Real.log (py / px)), Real.exp_log (div_pos hy hx)]
  field_simp

/-- Accepted odds of a sub-probability vector never sum above 1, so the engine's rebuilt event
hazard `min 1 (∑ odds)` is the sum itself and no balanced row is renormalised. -/
theorem accepted_sum_le_one {C : Type*} [Fintype C] (p L : C → ℝ) (hp : ∀ c, 0 ≤ p c)
    (h1 : ∑ c, p c ≤ 1) : ∑ c, p c * acceptance (L c) ≤ 1 := by
  calc ∑ c, p c * acceptance (L c) ≤ ∑ c, p c :=
        Finset.sum_le_sum fun c _ => mul_le_of_le_one_right (hp c) (acceptance_le_one (L c))
    _ ≤ 1 := h1

/-- The engine rebuilds the event hazard as the accepted sum and routes by the accepted odds, so a
channel fires with exactly `attempt · acceptance` (`Transition.stepProbability` with `h = ∑ q`). -/
theorem fired_eq_accepted {C : Type*} [Fintype C] (p L : C → ℝ)
    (hS : ∑ k, p k * acceptance (L k) ≠ 0) (c : C) :
    (∑ k, p k * acceptance (L k)) * (p c * acceptance (L c)) / ∑ k, p k * acceptance (L k) =
      p c * acceptance (L c) :=
  mul_div_cancel_left₀ _ hS

variable {S : Type*} [Fintype S] [DecidableEq S]

/-- One step of a single element: move to `y ≠ x` with probability `P x y`, otherwise stay. A move
the engine refuses (a count would leave its range) or the acceptance rejects stays. -/
noncomputable def kernel (P : S → S → ℝ) (x y : S) : ℝ :=
  if x = y then 1 - ∑ z ∈ univ.erase x, P x z else P x y

theorem kernel_self (P : S → S → ℝ) (x : S) : kernel P x x = 1 - ∑ z ∈ univ.erase x, P x z := by
  simp [kernel]

theorem kernel_ne (P : S → S → ℝ) {x y : S} (h : x ≠ y) : kernel P x y = P x y := by
  simp [kernel, h]

/-- Each row of the step sums to 1. -/
theorem kernel_row_sum (P : S → S → ℝ) (x : S) : ∑ y, kernel P x y = 1 := by
  have off : ∑ y ∈ univ.erase x, kernel P x y = ∑ y ∈ univ.erase x, P x y :=
    Finset.sum_congr rfl fun y hy => kernel_ne P (Ne.symm (ne_of_mem_erase hy))
  rw [← Finset.add_sum_erase _ _ (mem_univ x), kernel_self, off]
  ring

/-- Detailed balance makes `π` stationary: one step from `π` returns `π`. -/
theorem stationary (π : S → ℝ) (P : S → S → ℝ) (hdb : ∀ x y, π x * P x y = π y * P y x)
    (y : S) : ∑ x, π x * kernel P x y = π y := by
  have off : ∑ x ∈ univ.erase y, π x * kernel P x y = π y * ∑ x ∈ univ.erase y, P y x := by
    rw [Finset.mul_sum]
    exact Finset.sum_congr rfl fun x hx => by rw [kernel_ne P (ne_of_mem_erase hx), hdb x y]
  rw [← Finset.add_sum_erase _ _ (mem_univ y), kernel_self, off]
  ring

omit [Fintype S] [DecidableEq S] in
/-- A Metropolis step: symmetric attempt odds `a` and the acceptance of `ln (π y / π x)`. -/
noncomputable def metropolis (π : S → ℝ) (a : S → S → ℝ) (x y : S) : ℝ :=
  a x y * acceptance (Real.log (π y / π x))

omit [Fintype S] [DecidableEq S] in
theorem metropolis_balance (π : S → ℝ) (a : S → S → ℝ) (hπ : ∀ x, 0 < π x)
    (ha : ∀ x y, a x y = a y x) (x y : S) :
    π x * metropolis π a x y = π y * metropolis π a y x := by
  unfold metropolis
  rw [ha y x]
  exact pair_balance (a x y) (hπ x) (hπ y)

/-- The engine's balanced step keeps the declared distribution, whatever the attempt odds, as
long as a channel and its reverse are attempted alike. -/
theorem metropolis_stationary (π : S → ℝ) (a : S → S → ℝ) (hπ : ∀ x, 0 < π x)
    (ha : ∀ x y, a x y = a y x) (y : S) :
    ∑ x, π x * kernel (metropolis π a) x y = π y :=
  stationary π _ (metropolis_balance π a hπ ha) y

/-- Equal attempts are needed: with `π` uniform on two states (every acceptance 1) and attempt
odds `1/2` one way and `1/4` the other, the flows differ. -/
theorem unequal_attempts_break :
    (1 : ℝ) * ((1 / 2) * acceptance (Real.log (1 / 1))) ≠
      (1 : ℝ) * ((1 / 4) * acceptance (Real.log (1 / 1))) := by
  rw [div_one, Real.log_one, acceptance_of_nonneg le_rfl]
  norm_num

end Trech.Methods.DetailedBalance
