module

public import Mathlib.Algebra.BigOperators.Ring.Finset
public import Mathlib.Algebra.Order.BigOperators.Group.Finset
public import Mathlib.Analysis.SpecialFunctions.Log.Basic
public import Mathlib.Basic.Real.Basic
import Mathlib.Tactic.FieldSimp
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum
import Mathlib.Tactic.Ring
public import Trech.Methods.Decay
public import Trech.Methods.LastError

/-!
# Two readings of a method's own past errors

Role: `method_property`. Where the arbiter's run-wide evidence says nothing about an element, it is
decided by the methods' own errors there (`Trech.Methods.LastError`). `ErrorReading` keeps two
readings of them, the error of the last graded interval and the decayed geometric mean of all
graded ones, and uses the mean while the methods the mean would have picked have had the lower
decayed log error.

* `decayedMean lam c x T`: the decayed mean of `x` over the calls `c` marks.
* `meanReading`: `exp (decayedMean of log (err + tiny)) - tiny`, the engine's mean.
* `inUse score last mean`: the mean while the score is positive, else the last error.

Theorems:

* `decayedMean_within`, `meanReading_within`: the mean lies between any bounds of the errors it
  remembers, so it is never an extrapolation. `meanReading_one`: after one graded interval it is
  that interval's error, so the readings agree until a second one.
* `lowest_le_of_reading`: a method lowest on any reading is, while no method's error now is further
  than `d` from its reading, within `2 d` of every candidate (`LastError.lowest_le_of_drift`).
  `now_inUse_le`: so the choice is bounded by the miss of the reading in use alone.
* `score_pos_iff`: the decayed sum of log ratios is positive exactly when the mean's picks have the
  lower decayed log error, so the reading in use is the one that has done better (`score_const_pos`:
  a mean that did better on every scored call is in use).
* `last_beats_mean`, `mean_beats_last`: after a jump the last error picks the better method and the
  mean does not; under alternating noise it is the other way round. Neither reading can be fixed.

Mathlib has the weighted geometric mean (`Real.geom_mean_weighted_of_constant`) and `Real.log`
monotonicity, and nothing on moving averages or on choosing between two predictors by their past
errors (`lean_mathlib_search.py`).

Classic implementation (the running path): `src/ml/ErrorReading.cpp`
(`include/trech/ml/ErrorReading.hpp`), which `src/ml/FieldEvolution.cpp` keeps for a field's cells and
hands to `src/ml/MethodArbiter.cpp`.

Conformance: `tests/test_formal_laws.cpp` (`errorReadingPairs`) and
`tests/recorded_arbitration.hpp` on recorded field deployments.
-/

@[expose] public section

open Finset

namespace Trech.Methods.ErrorReading

open Trech.Methods.Decay

/-- The decayed mean of `x` over the calls, call `t` weighing `c t` (1 where the error is known). -/
noncomputable def decayedMean (lam : ℝ) (c x : ℕ → ℝ) (T : ℕ) : ℝ :=
  decayed lam (fun t => c t * x t) T / decayed lam c T

/-- Errors within `[lo, hi]` have a decayed mean within `[lo, hi]`. -/
theorem decayedMean_within {lam lo hi : ℝ} (hlam : 0 ≤ lam) {c x : ℕ → ℝ} {T : ℕ}
    (hc : ∀ t < T, 0 ≤ c t) (hpos : 0 < decayed lam c T) (hx : ∀ t < T, lo ≤ x t ∧ x t ≤ hi) :
    lo ≤ decayedMean lam c x T ∧ decayedMean lam c x T ≤ hi := by
  have scale : ∀ v : ℝ, decayed lam (fun t => c t * v) T = decayed lam c T * v := by
    intro v
    rw [decayed_eq_sum, decayed_eq_sum, Finset.sum_mul]
    exact Finset.sum_congr rfl fun t _ => by ring
  constructor
  · rw [decayedMean, le_div_iff₀ hpos, mul_comm, ← scale]
    exact decayed_mono hlam T fun t ht => mul_le_mul_of_nonneg_left (hx t ht).1 (hc t ht)
  · rw [decayedMean, div_le_iff₀ hpos, mul_comm, ← scale]
    exact decayed_mono hlam T fun t ht => mul_le_mul_of_nonneg_left (hx t ht).2 (hc t ht)

/-- The engine's mean reading: the decayed geometric mean of the floored errors. -/
noncomputable def meanReading (lam tiny : ℝ) (c err : ℕ → ℝ) (T : ℕ) : ℝ :=
  Real.exp (decayedMean lam c (fun t => Real.log (err t + tiny)) T) - tiny

/-- The mean of errors within `[lo, hi]` (`0 ≤ lo`) lies within `[lo, hi]`. -/
theorem meanReading_within {lam tiny lo hi : ℝ} (hlam : 0 ≤ lam) (htiny : 0 < tiny) (hlo : 0 ≤ lo)
    {c err : ℕ → ℝ} {T : ℕ} (hc : ∀ t < T, 0 ≤ c t) (hpos : 0 < decayed lam c T)
    (herr : ∀ t < T, lo ≤ err t ∧ err t ≤ hi) (hlohi : lo ≤ hi) :
    lo ≤ meanReading lam tiny c err T ∧ meanReading lam tiny c err T ≤ hi := by
  have h1 : 0 < lo + tiny := by linarith
  have h2 : 0 < hi + tiny := by linarith
  have h := decayedMean_within (lo := Real.log (lo + tiny)) (hi := Real.log (hi + tiny)) hlam hc hpos
    (x := fun t => Real.log (err t + tiny)) fun t ht =>
      ⟨Real.log_le_log h1 (by linarith [(herr t ht).1]),
        Real.log_le_log (by linarith [(herr t ht).1]) (by linarith [(herr t ht).2])⟩
  have e1 := Real.exp_le_exp.mpr h.1
  have e2 := Real.exp_le_exp.mpr h.2
  rw [Real.exp_log h1] at e1
  rw [Real.exp_log h2] at e2
  constructor <;> unfold meanReading <;> linarith

/-- After one graded interval the mean is that interval's error. -/
theorem meanReading_one {lam tiny : ℝ} (htiny : 0 < tiny) {err : ℕ → ℝ} (herr : 0 ≤ err 0) :
    meanReading lam tiny (fun _ => 1) err 1 = err 0 := by
  have h : 0 < err 0 + tiny := by linarith
  simp [meanReading, decayedMean, decayed, decayStep, Real.exp_log h]

/-- The reading in use: the mean while its score is positive. -/
noncomputable def inUse {α : Type*} (score : ℝ) (last mean : α) : α :=
  open Classical in if 0 < score then mean else last

variable {ι : Type*}

/-- `LastError.lowest_le_of_drift` for any reading: only its distance from the errors now counts. -/
theorem lowest_le_of_reading {s : Finset ι} {reading now : ι → ℝ} {m : ι} {d : ℝ}
    (hm : LastError.IsLowest s reading m) (hd : ∀ i ∈ s, |now i - reading i| ≤ d) {i : ι}
    (hi : i ∈ s) : now m ≤ now i + 2 * d :=
  LastError.lowest_le_of_drift hm hd hi

/-- The choice is bounded by the miss of the reading in use; the other one does not enter. -/
theorem now_inUse_le {s : Finset ι} {score : ℝ} {last mean now : ι → ℝ} {m : ι} {dLast dMean : ℝ}
    (hm : LastError.IsLowest s (inUse score last mean) m)
    (hlast : ¬ 0 < score → ∀ i ∈ s, |now i - last i| ≤ dLast)
    (hmean : 0 < score → ∀ i ∈ s, |now i - mean i| ≤ dMean) {i : ι} (hi : i ∈ s) :
    now m ≤ now i + 2 * inUse score dLast dMean := by
  unfold inUse at hm ⊢
  split_ifs at hm ⊢ with h
  · exact lowest_le_of_reading hm (hmean h) hi
  · exact lowest_le_of_reading hm (hlast h) hi

/-- The score, the decayed sum of the calls' log ratios `a t - b t` (log errors of the last
reading's picks minus the mean's), is positive exactly when the mean's decayed log error is lower. -/
theorem score_pos_iff (lam : ℝ) (a b : ℕ → ℝ) (T : ℕ) :
    0 < decayed lam (fun t => a t - b t) T ↔ decayed lam b T < decayed lam a T := by
  have h : decayed lam (fun t => a t - b t) T = decayed lam a T - decayed lam b T := by
    rw [decayed_eq_sum, decayed_eq_sum, decayed_eq_sum, ← Finset.sum_sub_distrib]
    exact Finset.sum_congr rfl fun t _ => by ring
  rw [h, sub_pos]

/-- A mean whose picks did better on every scored call is in use after the first. -/
theorem score_const_pos {lam : ℝ} (hlam : 0 ≤ lam) {a b : ℕ → ℝ} {T : ℕ}
    (h : ∀ t < T + 1, b t < a t) : 0 < decayed lam (fun t => a t - b t) (T + 1) := by
  have h1 := decayed_nonneg hlam (x := fun t => a t - b t) T fun t ht =>
    (sub_pos.mpr (h t (Nat.lt_succ_of_lt ht))).le
  have h2 := h T (Nat.lt_succ_self T)
  simp only [decayed, decayStep]
  nlinarith [mul_nonneg hlam h1]

/-- Log errors in units of `log 2`, no forgetting. Method 0 jumps from 1 to 8 (logs 0, 0, 3) and
stays there, method 1 holds 4 (log 2). The last error takes method 1, the better one from now on;
the mean still takes method 0. -/
theorem last_beats_mean :
    let x : ℕ → ℝ := fun t => if t = 2 then 3 else 0
    let y : ℕ → ℝ := fun _ => 2
    y 2 < x 2 ∧ decayedMean 1 (fun _ => 1) x 3 < decayedMean 1 (fun _ => 1) y 3 := by
  simp only [decayedMean, decayed_eq_sum, Finset.sum_range_succ, Finset.sum_range_zero]
  norm_num

/-- Method 0 alternates between 64 and 1 (logs 6, 0, 6, ...), method 1 holds 4 (log 2). After an
even number of calls the last error takes method 0, whose next error is 64; the mean takes
method 1. -/
theorem mean_beats_last :
    let x : ℕ → ℝ := fun t => if t % 2 = 0 then 6 else 0
    let y : ℕ → ℝ := fun _ => 2
    x 1 < y 1 ∧ y 2 < x 2 ∧ decayedMean 1 (fun _ => 1) y 2 < decayedMean 1 (fun _ => 1) x 2 := by
  simp only [decayedMean, decayed_eq_sum, Finset.sum_range_succ, Finset.sum_range_zero]
  norm_num

end Trech.Methods.ErrorReading
