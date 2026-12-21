module

public import Mathlib.Analysis.SpecialFunctions.Sqrt
public import Mathlib.Algebra.BigOperators.Group.List.Basic
public import Mathlib.Algebra.Order.BigOperators.Group.List
import Mathlib.Tactic.FieldSimp
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum
import Mathlib.Tactic.Ring
import Mathlib.Tactic.Positivity

/-!
# Welford's running moments and the statistical stop

Role: `method_property`. These theorems state what the engine's running mean and sum of squared
deviations are after any sequence of per-event tallies, and when its statistical stop may end a
run; they say nothing about whether the tally is the right quantity to watch.

Classic implementations (the running path): `src/core/PrecisionTarget.cpp` with
`include/trech/core/PrecisionTarget.hpp` (`run.precisionTarget`, the stop on the standard error of
the mean) and `src/ml/OnlineEventStats.cpp` with `include/trech/ml/OnlineEventStats.hpp`
(per-feature running moments). Both apply Welford's update to each value `x` in event order:
`n ← n + 1`, `d = x − mean`, `mean ← mean + d / n`, `M2 ← M2 + d (x − mean)`
(`step`, folded by `run`).

* `run_count`, `run_mean_mul`, `run_m2_eq`: after a list `xs` the state holds its length, a mean
  with `mean · n = ∑ xs`, and `M2 = ∑ x² − mean² n`; `run_m2_centered`: `M2 = ∑ (x − mean)²`, so
  `M2 / (n − 1)` is the sample variance and `M2 / (n (n − 1))` the squared standard error of the
  mean (`stderrSq`), which `PrecisionTarget::relativeStderr` divides by `|mean|`.
* `run_m2_nonneg` and `run_perm`: `M2 ≥ 0`, and mean and `M2` depend only on the multiset of
  tallies, not on the event order (over the reals; doubles round differently per order).
* `m2_eq_zero_iff`: `M2 = 0` exactly when every tally equals the mean. A run whose first events
  all agree, as a 0/1 tally often does, reports a standard error of exactly 0
  (`oldRule_meets_constant`): the old stop ended such a run with no evidence of its error.
* `meets`: the stop the engine applies after each event since 2026-12-21: at least `minEvents`
  (and 2) events, some spread (`0 < M2`) and `stderrSq ≤ target² mean²`. `meets_iff_relStderr`:
  for a non-negative target this is `√stderrSq / |mean| ≤ target`; `constant_never_meets`: a
  constant run never stops; `meets_mean_ne_zero`: nor does one with a zero mean.
* `latch_needed`: meeting the target is not monotone in the events: on `[1, 3]` the relative
  error is 1/2, after a further 30 it is above 4/5. The engine latches the first time it is met
  (`reached_ = reached_ || …`), which is the stop's definition, not a property of the estimate.

Mathlib's `ProbabilityTheory.variance` is the measure-theoretic variance of a random variable
(`Mathlib/Probability/Moments/Variance.lean`); it has no running update and no finite sample
form, so these are stated on lists, with `List.sum_map_add`, `List.Perm.sum_eq` and
`List.sum_nonneg`. All statements are over `ℝ`: they cover the real-valued recurrence only, not
its IEEE-754 rounding (see the reals-vs-floats item of the formal roadmap).
-/

@[expose] public section

namespace Trech.Methods.Welford

/-- Welford's running state: the count, the running mean and the sum of squared deviations. -/
structure State where
  n : ℕ
  mean : ℝ
  m2 : ℝ

/-- One event's update, as `PrecisionTarget::observe` and `OnlineEventStats::update` apply it. -/
noncomputable def step (s : State) (x : ℝ) : State :=
  let mean' := s.mean + (x - s.mean) / ((s.n : ℝ) + 1)
  { n := s.n + 1, mean := mean', m2 := s.m2 + (x - s.mean) * (x - mean') }

/-- The empty state (`PrecisionTarget::begin`, a fresh `OnlineEventStats`). -/
def init : State := ⟨0, 0, 0⟩

/-- The state after the tallies `xs`, in event order. -/
noncomputable def run (xs : List ℝ) : State := xs.foldl step init

/-- The sum of squared tallies. -/
def sumSq (xs : List ℝ) : ℝ := (xs.map fun x => x ^ 2).sum

/-- The invariant the update keeps: the mean times the count is the running sum `S`, and the
sum of squared deviations is the running sum of squares `Q` minus `mean² n`. -/
def Inv (s : State) (S Q : ℝ) : Prop := s.mean * s.n = S ∧ s.m2 = Q - s.mean ^ 2 * s.n

theorem step_inv (s : State) (S Q x : ℝ) (h : Inv s S Q) : Inv (step s x) (S + x) (Q + x ^ 2) := by
  obtain ⟨hS, hQ⟩ := h
  have hpos : (0 : ℝ) < (s.n : ℝ) + 1 := by positivity
  have hne : (s.n : ℝ) + 1 ≠ 0 := hpos.ne'
  refine ⟨?_, ?_⟩
  · simp only [step, Nat.cast_add, Nat.cast_one]
    rw [← hS]
    field_simp
    ring
  · simp only [step, Nat.cast_add, Nat.cast_one]
    rw [hQ]
    field_simp
    ring

theorem foldl_inv (xs : List ℝ) : ∀ (s : State) (S Q : ℝ), Inv s S Q →
    Inv (xs.foldl step s) (S + xs.sum) (Q + sumSq xs) := by
  induction xs with
  | nil => intro s S Q h; simpa [sumSq] using h
  | cons x xs ih =>
    intro s S Q h
    have := ih (step s x) (S + x) (Q + x ^ 2) (step_inv s S Q x h)
    simpa [List.foldl, sumSq, add_assoc] using this

theorem foldl_count (xs : List ℝ) : ∀ s : State, (xs.foldl step s).n = s.n + xs.length := by
  induction xs with
  | nil => intro s; simp
  | cons x xs ih => intro s; simp [List.foldl, ih, step]; omega

theorem run_count (xs : List ℝ) : (run xs).n = xs.length := by
  simp [run, foldl_count, init]

theorem run_inv (xs : List ℝ) : Inv (run xs) xs.sum (sumSq xs) := by
  have := foldl_inv xs init 0 0 (by simp [Inv, init])
  simpa [run] using this

/-- The running mean times the count is the sum of the tallies. -/
theorem run_mean_mul (xs : List ℝ) : (run xs).mean * xs.length = xs.sum := by
  have := (run_inv xs).1
  rwa [run_count] at this

/-- The running `M2` is the sum of squares minus `mean² n`. -/
theorem run_m2_eq (xs : List ℝ) : (run xs).m2 = sumSq xs - (run xs).mean ^ 2 * xs.length := by
  have := (run_inv xs).2
  rwa [run_count] at this

theorem sum_sq_sub (xs : List ℝ) (m : ℝ) :
    (xs.map fun x => (x - m) ^ 2).sum = sumSq xs - 2 * m * xs.sum + m ^ 2 * xs.length := by
  induction xs with
  | nil => simp [sumSq]
  | cons x xs ih =>
    simp only [List.map_cons, List.sum_cons, List.length_cons, Nat.cast_succ, sumSq] at ih ⊢
    rw [ih]
    ring

/-- The running `M2` is the sum of squared deviations from the running mean. -/
theorem run_m2_centered (xs : List ℝ) :
    (run xs).m2 = (xs.map fun x => (x - (run xs).mean) ^ 2).sum := by
  rw [sum_sq_sub, run_m2_eq, ← run_mean_mul]
  ring

theorem run_m2_nonneg (xs : List ℝ) : 0 ≤ (run xs).m2 := by
  rw [run_m2_centered]
  exact List.sum_nonneg (by intro y hy; simp only [List.mem_map] at hy; obtain ⟨x, -, rfl⟩ := hy; positivity)

/-- The mean of a non-empty run is its sum over its length. -/
theorem run_mean (xs : List ℝ) (h : xs ≠ []) : (run xs).mean = xs.sum / xs.length := by
  have hl : (xs.length : ℝ) ≠ 0 := by exact_mod_cast (List.length_pos_of_ne_nil h).ne'
  rw [← run_mean_mul]
  field_simp

/-- Mean and `M2` depend only on the multiset of tallies, not on their order. -/
theorem run_perm {xs ys : List ℝ} (p : xs.Perm ys) :
    (run xs).mean = (run ys).mean ∧ (run xs).m2 = (run ys).m2 := by
  have hl : xs.length = ys.length := p.length_eq
  have hs : xs.sum = ys.sum := p.sum_eq
  have hq : sumSq xs = sumSq ys := (p.map _).sum_eq
  rcases eq_or_ne xs [] with rfl | hx
  · have : ys = [] := (List.Perm.nil_eq p).symm
    subst this; exact ⟨rfl, rfl⟩
  have hy : ys ≠ [] := fun h => hx (List.Perm.eq_nil (h ▸ p))
  have hm : (run xs).mean = (run ys).mean := by rw [run_mean xs hx, run_mean ys hy, hs, hl]
  refine ⟨hm, ?_⟩
  rw [run_m2_eq, run_m2_eq, hm, hq, hl]

/-- `M2 = 0` exactly when every tally equals the mean. -/
theorem m2_eq_zero_iff (xs : List ℝ) : (run xs).m2 = 0 ↔ ∀ x ∈ xs, x = (run xs).mean := by
  rw [run_m2_centered]
  constructor
  · intro h x hx
    have := List.all_zero_of_le_zero_le_of_sum_eq_zero (by
      intro y hy; simp only [List.mem_map] at hy; obtain ⟨z, -, rfl⟩ := hy; positivity) h
      (List.mem_map.2 ⟨x, hx, rfl⟩)
    have : x - (run xs).mean = 0 := pow_eq_zero_iff (two_ne_zero) |>.1 this
    linarith
  · intro h
    apply List.sum_eq_zero
    intro y hy
    simp only [List.mem_map] at hy
    obtain ⟨x, hx, rfl⟩ := hy
    rw [h x hx]; ring

/-- A run whose tallies are all equal has `M2 = 0`. -/
theorem constant_m2_zero (c : ℝ) (k : ℕ) : (run (List.replicate k c)).m2 = 0 := by
  rcases Nat.eq_zero_or_pos k with rfl | hk
  · simp [run, init]
  have hne : List.replicate k c ≠ [] := by simp; omega
  rw [m2_eq_zero_iff, run_mean _ hne]
  intro x hx
  rw [List.eq_of_mem_replicate hx]
  simp [List.sum_replicate]
  field_simp

/-- The squared standard error of the mean, `M2 / (n (n − 1))`. -/
noncomputable def stderrSq (s : State) : ℝ := s.m2 / ((s.n : ℝ) * ((s.n : ℝ) - 1))

/-- The stop as the engine applies it since 2026-12-21. -/
def meets (target : ℝ) (minEvents : ℕ) (s : State) : Prop :=
  minEvents ≤ s.n ∧ 2 ≤ s.n ∧ 0 < s.m2 ∧ stderrSq s ≤ target ^ 2 * s.mean ^ 2

/-- The stop before 2026-12-21: no spread required. -/
def oldRule (target : ℝ) (minEvents : ℕ) (s : State) : Prop :=
  minEvents ≤ s.n ∧ 2 ≤ s.n ∧ s.mean ≠ 0 ∧ stderrSq s ≤ target ^ 2 * s.mean ^ 2

theorem stderrSq_pos (s : State) (h2 : 2 ≤ s.n) (hm : 0 < s.m2) : 0 < stderrSq s := by
  have : (2 : ℝ) ≤ s.n := by exact_mod_cast h2
  unfold stderrSq
  apply div_pos hm
  nlinarith

/-- A run that meets the target has a non-zero mean. -/
theorem meets_mean_ne_zero {t : ℝ} {k : ℕ} {s : State} (h : meets t k s) : s.mean ≠ 0 := by
  intro h0
  obtain ⟨-, h2, hm, hle⟩ := h
  have := stderrSq_pos s h2 hm
  rw [h0] at hle
  nlinarith

/-- For a non-negative target, `meets` is the engine's `relativeStderr() ≤ target` with spread. -/
theorem meets_iff_relStderr (t : ℝ) (ht : 0 ≤ t) (k : ℕ) (s : State) (h2 : 2 ≤ s.n)
    (hm : 0 < s.m2) (hmean : s.mean ≠ 0) :
    meets t k s ↔ k ≤ s.n ∧ Real.sqrt (stderrSq s) / |s.mean| ≤ t := by
  have habs : 0 < |s.mean| := abs_pos.2 hmean
  have hse := (stderrSq_pos s h2 hm).le
  have key : Real.sqrt (stderrSq s) / |s.mean| ≤ t ↔ stderrSq s ≤ t ^ 2 * s.mean ^ 2 := by
    rw [div_le_iff₀ habs, Real.sqrt_le_left (by positivity), mul_pow, sq_abs]
  unfold meets
  rw [key]
  constructor
  · rintro ⟨hk, -, -, h⟩; exact ⟨hk, h⟩
  · rintro ⟨hk, h⟩; exact ⟨hk, h2, hm, h⟩

/-- A run of equal tallies never meets the target, whatever the target. -/
theorem constant_never_meets (t c : ℝ) (k j : ℕ) : ¬ meets t j (run (List.replicate k c)) := by
  rintro ⟨-, -, hm, -⟩
  rw [constant_m2_zero] at hm
  exact lt_irrefl 0 hm

/-- The old rule stopped a constant run of a non-zero tally as soon as it had `max 2 minEvents`
events, with any non-negative target: its standard error was exactly 0. -/
theorem oldRule_meets_constant (t c : ℝ) (hc : c ≠ 0) (k j : ℕ) (hk : 2 ≤ k) (hj : j ≤ k) :
    oldRule t j (run (List.replicate k c)) := by
  have hne : List.replicate k c ≠ [] := by simp; omega
  have hmean : (run (List.replicate k c)).mean = c := by
    rw [run_mean _ hne]; simp [List.sum_replicate]; field_simp
  refine ⟨by simpa [run_count] using hj, by simpa [run_count] using hk, by rw [hmean]; exact hc, ?_⟩
  rw [stderrSq, constant_m2_zero, zero_div]
  positivity

/-- Meeting the target is not monotone in the events, so the engine latches it. -/
theorem latch_needed : meets (3 / 5) 2 (run [1, 3]) ∧ ¬ meets (3 / 5) 2 (run [1, 3, 30]) := by
  have m2a : (run [1, 3]).m2 = 2 := by
    rw [run_m2_eq, run_mean _ (by simp)]; simp [sumSq]; norm_num
  have meana : (run [1, 3]).mean = 2 := by rw [run_mean _ (by simp)]; norm_num
  have m2b : (run [1, 3, 30]).m2 = 1574 / 3 := by
    rw [run_m2_eq, run_mean _ (by simp)]; simp [sumSq]; norm_num
  have meanb : (run [1, 3, 30]).mean = 34 / 3 := by rw [run_mean _ (by simp)]; norm_num
  have na : (run [1, 3]).n = 2 := by simp [run_count]
  have nb : (run [1, 3, 30]).n = 3 := by simp [run_count]
  refine ⟨⟨by rw [na], by rw [na], by rw [m2a]; norm_num, ?_⟩, ?_⟩
  · rw [stderrSq, m2a, na, meana]; norm_num
  · rintro ⟨-, -, -, h⟩
    rw [stderrSq, m2b, nb, meanb] at h
    norm_num at h

end Trech.Methods.Welford
