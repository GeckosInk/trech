module

public import Mathlib.Algebra.Order.BigOperators.Group.Finset
public import Mathlib.Basic.Real.Basic
public import Mathlib.Data.Finset.Max
public import Mathlib.Tactic.FinCases
public import Mathlib.Tactic.Linarith
public import Mathlib.Tactic.NormNum
public import Trech.Methods.Unseen

/-!
# Choosing by the methods' own last errors

Role: `method_property`. `MethodArbiter::step` ranks the methods on whole calls (the leader) and
by error laws over the context. Both can say nothing about one element: the leader may abstain
there, and in a restored arbiter the error laws may be remote (`Trech.Methods.Unseen`). On such
an element the engine reads each method's realized error at that element over the last interval
(`MethodArbiterBatch::lastError`), which is known before the call, and takes the predicting
method with the lowest one. Where none is known, an unseen element keeps the prior, and a
restored arbiter takes the lowest predicted error among the laws that are not remote.

* `IsLowest s err m`: `m` is a candidate of `s` with the lowest `err`.
* `choice`: the element's rule. `own` is the method with the lowest last error, `near` the one
  with the lowest predicted error among the laws that are not remote, `rest` what the arbiter
  chooses otherwise (`Trech.Methods.Unseen.choice`).

Theorems:

* `lowest_le_of_drift`: while no candidate's error moves by more than `d` between two intervals,
  the chosen method's error now is within `2 d` of every candidate's, so of the best one's.
  `sum_lowest_le_of_drift` adds this over the elements. `drift_bound_attained`: the factor 2 is
  exact. `drift_needed`: without a bound on the drift the choice can be worse by any amount, so
  the rule is only as good as the errors are persistent, which the recorded runs measure.
* `choice_own`: with a last error, the choice does not depend on the policy, the leader order,
  the laws or the prior.
* `choice_unseen_without_last`: an unseen element without one keeps the prior
  (`Unseen.choice_unseen`).
* `choice_leader_predicts`, `choice_no_evidence`: where the leader predicts a seen element, or
  before evidence, the rule changes nothing.
* `near_nonempty`, `near_not_remote`: a seen element of a restored arbiter that has a law has one
  that is not remote, and only such a law is chosen.
* `rule_changes_choice`: the rule is not vacuous (`decide`).

Mathlib supplies the minimum over a finite set (`Finset.exists_min_image`), `Finset.sdiff_nonempty`
and `Finset.sum_le_sum`; it has nothing on choosing by a previous error
(`lean_mathlib_search.py`).

Classic implementation (the running path): `src/ml/MethodArbiter.cpp` (`own` and `near` in
`MethodArbiter::step`; the input is `ownError()` in `include/trech/ml/MethodArbiter.hpp`: the last
interval's errors here, or their decayed mean where that reading has done better, for which
`Trech.Methods.ErrorReading` restates the bound);
`src/ml/FieldEvolution.cpp` supplies the last errors of a field's cells.

Conformance: `tests/test_formal_laws.cpp` (`lastErrorPairs`) on a synthetic run, and
`tests/recorded_arbitration.hpp` on recorded field deployments.
-/

@[expose] public section

namespace Trech.Methods.LastError

variable {ι : Type*}

/-- `m` is a candidate of `s` with the lowest `err`. -/
def IsLowest (s : Finset ι) (err : ι → ℝ) (m : ι) : Prop :=
  m ∈ s ∧ ∀ i ∈ s, err m ≤ err i

theorem exists_isLowest {s : Finset ι} (hs : s.Nonempty) (err : ι → ℝ) : ∃ m, IsLowest s err m := by
  obtain ⟨m, hm, hle⟩ := Finset.exists_min_image s err hs
  exact ⟨m, hm, hle⟩

/-- Errors that move by at most `d` between two intervals: the method that was lowest is now
within `2 d` of every candidate. -/
theorem lowest_le_of_drift {s : Finset ι} {last now : ι → ℝ} {m : ι} {d : ℝ}
    (hm : IsLowest s last m) (hd : ∀ i ∈ s, |now i - last i| ≤ d) {i : ι} (hi : i ∈ s) :
    now m ≤ now i + 2 * d := by
  have h1 := (abs_le.mp (hd m hm.1)).2
  have h2 := (abs_le.mp (hd i hi)).1
  have h3 := hm.2 i hi
  linarith

/-- Errors that do not move: the choice is the best method. -/
theorem lowest_of_constant {s : Finset ι} {last now : ι → ℝ} {m : ι} (hm : IsLowest s last m)
    (h : ∀ i ∈ s, now i = last i) : IsLowest s now m := by
  refine ⟨hm.1, fun i hi => ?_⟩
  rw [h m hm.1, h i hi]
  exact hm.2 i hi

/-- Over the elements `E` of a call, each with its own candidates, drift and best method. -/
theorem sum_lowest_le_of_drift {ε : Type*} (E : Finset ε) (s : ε → Finset ι)
    (last now : ε → ι → ℝ) (m best : ε → ι) (d : ε → ℝ)
    (hm : ∀ e ∈ E, IsLowest (s e) (last e) (m e))
    (hd : ∀ e ∈ E, ∀ i ∈ s e, |now e i - last e i| ≤ d e) (hbest : ∀ e ∈ E, best e ∈ s e) :
    ∑ e ∈ E, now e (m e) ≤ ∑ e ∈ E, (now e (best e) + 2 * d e) :=
  Finset.sum_le_sum fun e he => lowest_le_of_drift (hm e he) (hd e he) (hbest e he)

/-- The factor 2 is attained: equal last errors, one rises by 1 and the other falls by 1. -/
theorem drift_bound_attained :
    ∃ (last now : Fin 2 → ℝ) (d : ℝ), IsLowest Finset.univ last 0 ∧
      (∀ i ∈ (Finset.univ : Finset (Fin 2)), |now i - last i| ≤ d) ∧ now 0 = now 1 + 2 * d := by
  refine ⟨fun _ => 1, fun i => if i = 0 then 2 else 0, 1, ⟨Finset.mem_univ _, fun _ _ => le_refl _⟩, ?_, ?_⟩
  · intro i _
    fin_cases i <;> norm_num
  · norm_num

/-- Without a bound on the drift, the choice can be worse than another candidate by any `K`. -/
theorem drift_needed (K : ℝ) :
    ∃ (last now : Fin 2 → ℝ), IsLowest Finset.univ last 0 ∧ now 0 = now 1 + K :=
  ⟨fun _ => 0, fun i => if i = 0 then K else 0, ⟨Finset.mem_univ _, fun _ _ => le_refl _⟩, by simp⟩

/-- One element's rule. It acts once evidence distinguishes the methods, where the leader abstains
or the element is unseen; everywhere else the choice is `rest`. -/
def choice (informative abstains unseen : Bool) (own near rest : Option ι) : Option ι :=
  if informative && (abstains || unseen) then
    match own, unseen, near with
    | some m, _, _ => some m
    | none, true, _ => rest
    | none, false, some m => some m
    | none, false, none => rest
  else rest

theorem choice_own {abstains unseen : Bool} (h : (abstains || unseen) = true) (m : ι)
    (near rest near' rest' : Option ι) :
    choice true abstains unseen (some m) near rest = some m ∧
      choice true abstains unseen (some m) near rest = choice true abstains unseen (some m) near' rest' := by
  simp [choice, h]

/-- An unseen element without a last error keeps the prior, whatever its near laws and evidence. -/
theorem choice_unseen_without_last [DecidableEq ι] (useLearned informative abstains : Bool)
    (near prior first best : Option ι) (keep : ι → ι → Bool) :
    choice informative abstains true none near
        (Unseen.choice useLearned informative true prior first best keep) = prior := by
  rw [Unseen.choice_unseen]
  unfold choice
  split <;> rfl

theorem choice_leader_predicts (informative : Bool) (own near rest : Option ι) :
    choice informative false false own near rest = rest := by
  simp [choice]

theorem choice_no_evidence (abstains unseen : Bool) (own near rest : Option ι) :
    choice false abstains unseen own near rest = rest := by
  simp [choice]

/-- Among the laws of a seen element, at least one is not remote. -/
theorem near_nonempty [DecidableEq ι] {useLearned : Bool} {laws remote : Finset ι}
    (hlaws : laws.Nonempty) (hseen : ¬ Unseen.IsUnseen true useLearned laws remote) :
    (laws \ remote).Nonempty := by
  rw [Finset.sdiff_nonempty]
  intro hsub
  refine hseen ⟨rfl, hlaws, ?_⟩
  cases useLearned
  · simpa using hsub
  · simpa [Finset.inter_eq_left.mpr hsub] using hlaws

theorem near_not_remote [DecidableEq ι] {laws remote : Finset ι} {predicted : ι → ℝ} {m : ι}
    (hm : IsLowest (laws \ remote) predicted m) : m ∈ laws ∧ m ∉ remote :=
  Finset.mem_sdiff.mp hm.1

/-- The rule changes choices: an unseen element takes its last best (0), not the prior (1); a seen
one the leader leaves takes its near law (2), not the leader order (1). -/
theorem rule_changes_choice :
    choice (ι := Fin 3) true false true (some 0) none (some 1) = some 0 ∧
      choice (ι := Fin 3) true true false none (some 2) (some 1) = some 2 ∧
      choice (ι := Fin 3) true false true none (some 2) (some 1) = some 1 := by
  decide

end Trech.Methods.LastError
