module

public import Mathlib.Data.Nat.Count
public import Mathlib.Basic.Real.Basic
public import Trech.Methods.Unseen

/-!
# When evidence replaces the prior

Role: `method_property`. Before its evidence starts, `MethodArbiter` gives every element the median
prior (`Trech.Methods.Prior`). A graded call counts towards the start when it ranks the methods (a
field's call with no elapsed interval does not) and separates them: the largest and the smallest of
the methods' mean squared errors on it differ by more than the squared error floor. Evidence starts
once `N = evidence_calls` calls have counted, and never stops.

* `Separates lo hi tiny`: the call's test.
* `step N s counts`: one graded call on the pair (calls counted, evidence started).
* `run N counts T`: the pair after `T` graded calls.

Theorems:

* `run_fst`, `started_iff`: the count is the number of calls that counted (`Nat.count`), and with
  `1 ≤ N` evidence has started exactly when at least `N` have. So the start does not depend on how
  large the separations were, only on how many calls had one.
* `started_mono`: it never stops. `not_started_of_lt`: fewer than `N` calls of any kind are never
  enough, so with the engine's default 2 a single interval cannot decide (`one_call_never_starts`).
* `step_not_counting`: a call that does not count changes nothing; `run_none`: a run whose methods
  tie on every call never starts.
* `separates_floor`: errors that agree within the floor do not separate, whatever they are, and
  `tie_not_separates`: a tie never does.
* `choice_before_start`: until then every element's choice is the prior, under either policy and
  whatever the leader order, the predicted errors and the hysteresis (`Unseen.choice`).

Mathlib supplies `Nat.count`, `Nat.count_succ`, `Nat.count_monotone` and `Nat.count_le`.

Classic implementation (the running path): `src/ml/MethodArbiter.cpp` (`distinguishingCalls` and
`informative` in `MethodArbiter::step`), option `evidenceCalls` in
`include/trech/ml/MethodArbiter.hpp`.

Conformance: `tests/test_formal_laws.cpp` (`evidenceStartPairs`).
-/

@[expose] public section

namespace Trech.Methods.EvidenceStart

/-- The call separates the methods: their mean squared errors on it differ above the floor. -/
def Separates (lo hi tiny : ℝ) : Prop := tiny ^ 2 < hi - lo

theorem tie_not_separates (e tiny : ℝ) : ¬ Separates e e tiny := by
  unfold Separates
  rw [sub_self]
  exact not_lt.mpr (sq_nonneg tiny)

/-- Mean squared errors that agree within the squared floor do not separate. -/
theorem separates_floor {lo hi tiny : ℝ} (h : hi - lo ≤ tiny ^ 2) : ¬ Separates lo hi tiny :=
  not_lt.mpr h

/-- One graded call on (calls counted, evidence started). -/
def step (N : ℕ) (s : ℕ × Bool) (counts : Bool) : ℕ × Bool :=
  let n := if counts then s.1 + 1 else s.1
  (n, s.2 || decide (N ≤ n))

/-- The pair after the first `T` graded calls of a new arbiter. -/
def run (N : ℕ) (counts : ℕ → Bool) : ℕ → ℕ × Bool
  | 0 => (0, false)
  | T + 1 => step N (run N counts T) (counts T)

theorem run_fst (N : ℕ) (counts : ℕ → Bool) (T : ℕ) :
    (run N counts T).1 = Nat.count (fun t => counts t = true) T := by
  induction T with
  | zero => simp [run]
  | succ T ih =>
    rw [Nat.count_succ, ← ih]
    simp only [run, step]
    split <;> simp

/-- Evidence has started exactly when at least `N` calls have counted. -/
theorem started_iff {N : ℕ} (hN : 1 ≤ N) (counts : ℕ → Bool) (T : ℕ) :
    (run N counts T).2 = true ↔ N ≤ Nat.count (fun t => counts t = true) T := by
  induction T with
  | zero => simp [run]; omega
  | succ T ih =>
    have hfst := run_fst N counts (T + 1)
    have hmono : Nat.count (fun t => counts t = true) T ≤ Nat.count (fun t => counts t = true) (T + 1) :=
      Nat.count_monotone _ (Nat.le_succ T)
    have hsnd : (run N counts (T + 1)).2 = ((run N counts T).2 || decide (N ≤ (run N counts (T + 1)).1)) := rfl
    rw [hsnd, Bool.or_eq_true, decide_eq_true_iff, hfst, ih]
    constructor
    · rintro (h | h)
      · exact h.trans hmono
      · exact h
    · exact Or.inr

/-- Once started, always started. -/
theorem started_mono {N : ℕ} (hN : 1 ≤ N) (counts : ℕ → Bool) {S T : ℕ} (hST : S ≤ T)
    (h : (run N counts S).2 = true) : (run N counts T).2 = true := by
  rw [started_iff hN] at h ⊢
  exact h.trans (Nat.count_monotone _ hST)

/-- Fewer than `N` graded calls never start it. -/
theorem not_started_of_lt {N : ℕ} (hN : 1 ≤ N) (counts : ℕ → Bool) {T : ℕ} (hT : T < N) :
    (run N counts T).2 = false := by
  rw [← Bool.not_eq_true, started_iff hN]
  exact not_le.mpr (lt_of_le_of_lt (Nat.count_le _) hT)

/-- With the engine's default of 2, one call never decides the next one. -/
theorem one_call_never_starts (counts : ℕ → Bool) : (run 2 counts 1).2 = false :=
  not_started_of_lt (by norm_num) counts (by norm_num)

/-- A call that does not count leaves a pair whose flag is up to date unchanged. -/
theorem step_not_counting {N : ℕ} {s : ℕ × Bool} (h : N ≤ s.1 → s.2 = true) :
    step N s false = s := by
  obtain ⟨n, b⟩ := s
  have h' : N ≤ n → b = true := h
  by_cases hn : N ≤ n
  · simp [step, h' hn]
  · simp [step, hn]

/-- Methods that tie on every call never start it. -/
theorem run_none {N : ℕ} (hN : 1 ≤ N) (T : ℕ) : (run N (fun _ => false) T).2 = false := by
  rw [← Bool.not_eq_true, started_iff hN]
  have : Nat.count (fun _ : ℕ => false = true) T = 0 := by
    induction T with
    | zero => simp
    | succ T ih => rw [Nat.count_succ, ih]; simp
  omega

/-- Before the start every element takes the prior: the leader rule gives it, the learned policy is
not applied (`useLearned` needs evidence), and whether the element is unseen does not matter. -/
theorem choice_before_start {ι : Type*} [DecidableEq ι] (unseen : Bool) (prior first best : Option ι)
    (keep : ι → ι → Bool) :
    Unseen.choice false false unseen prior first best keep = prior := by
  simp [Unseen.choice, Unseen.leaderChoice]

end Trech.Methods.EvidenceStart
