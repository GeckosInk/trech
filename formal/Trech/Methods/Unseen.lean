module

public import Mathlib.Basic.Real.Basic
public import Mathlib.Data.Finset.Basic
public import Trech.Methods.Prior
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum

/-!
# The restored arbiter's unseen rule

Role: `method_property`. `MethodArbiter::fromState` restores an arbiter whose error laws were
learned in an earlier run. A law is *remote* at an element when the element's context lies
beyond the support the law was learned on (the learner's remoteness above 1). `step` in
`src/ml/MethodArbiter.cpp` counts, per element, the methods with an error law there (`laws`)
and how many of those laws are remote (`remoteLaws`). The element is **unseen** when the arbiter was
restored, at least one method has a law there, and

* under the learned policy, at least one of those laws is remote. This policy compares the predicted
  errors of all methods, and the comparison is only as good as its worst entry: a remote law
  extrapolates, and one that wrongly promises a tiny error wins over laws that hold;
* under the leader policy, every one of them is. This policy ranks by whole calls and needs a law only
  where the leader abstains, and one that holds will do.

An unseen element is in the same position as before any evidence. So it gets the prior: the lower
median of the candidates' distinct predictions (`Trech.Methods.Prior`), and is not counted as a
learned selection. Until 2026-12-25 every law had to be remote under either policy.

The theorems here assume the caller supplied no last errors at the element. Where it did, the
arbiter has evidence from the element itself and uses that first (`Trech.Methods.LastError`,
`choice_own` and `choice_unseen_without_last`). Where some method beat the prior over all the
arbiter learned, such a method takes the element instead (`Trech.Methods.Transfer`, which puts it in
the place of `prior` here); these theorems describe every other unseen element.

The per-element choice is modelled as the engine computes it, with methods `ι`, `none` for "no
method" (the engine's `-1`):

* `leaderChoice`: the prior before evidence or where unseen, else the first method of the
  leader order that predicts here (`first`).
* `learnedChoice`: the method with the lowest predicted error (`best`), unless there is none or
  the element is unseen (then the leader choice). Hysteresis (`Trech.Methods.Hysteresis`) keeps
  the leader when `keep a b` says the predicted advantage of `a` over the leader `b` is not
  real.
* `choice`: the learned choice under the learned policy (`Trech.Methods.PolicyGate`), else the
  leader choice.

Theorems:

* `choice_unseen`: an unseen element's choice is the prior under either policy, whatever the
  leader order, the predicted errors and the hysteresis.
* `choice_unseen_fresh`, `choice_unseen_evidence_free`: so it equals the choice of an arbiter
  with no evidence at all (uninformative, leader policy), and does not depend on any evidence.
* `unseen_selects_lower_median`, `unseen_selects_within`: the chosen method's prediction is the
  lower median of the candidates' predictions, between their smallest and largest.
* `unseen_needs_restore`: within the run that learned them, remote laws are never unseen: they
  extrapolate this system's own evidence and are kept.
* `learned_seen_iff`: under the learned policy an element with a law is seen exactly when none of its
  laws is remote, so whatever it compares holds.
* `near_law_seen_leader`: under the leader policy one law that is not remote keeps the evidence.
* `no_law_not_unseen`: an element with no law is not unseen (it follows the leader or the prior by
  the evidence flag).
* `unseen_iff_counts`: the engine's count test is this definition.
* `pick_le_of_calibrated`: while every predicted error in the comparison is within `d` of the real
  one, the lowest predicted error is within `2 d` of the best method.
* `one_remote_law_breaks`: if only the winner's law does not hold, the pick can be worse than a method
  whose law was exact, by any amount.
* `near_only_misses`: ranking only the laws that hold is no repair: the method left out can be better
  than the pick by any amount.
* `rule_changes_choice`: the rule is not vacuous. Without it, a restored arbiter on its learned
  policy chooses its best remote law, not the prior (`decide`).

Mathlib supplies the finite sets (`Finset.eq_of_subset_of_card_le`); it has nothing on out-of-support decisions (`lean_mathlib_search.py`).

Classic implementation (the running path): `src/ml/MethodArbiter.cpp` (`unseen` in
`MethodArbiter::step`).

Conformance: `tests/test_formal_laws.cpp` (`unseenPriorPairs`) restores a trained arbiter on
contexts beyond its learned support, recomputes the unseen flags from the exported learners, and
checks every unseen element's choice against the lower median, a fresh arbiter, a learning restore and the trained arbiter itself (negative control).
-/

@[expose] public section

namespace Trech.Methods.Unseen

variable {ι : Type*}

/-- The engine's unseen test: restored, at least one law, and a remote one under the learned policy,
every law remote under the leader policy. -/
def IsUnseen [DecidableEq ι] (restored useLearned : Bool) (laws remote : Finset ι) : Prop :=
  restored = true ∧ laws.Nonempty ∧
    if useLearned then (laws ∩ remote).Nonempty else laws ⊆ remote

/-- The leader rule: the prior before evidence or where unseen, else the leader order's first. -/
def leaderChoice (informative unseen : Bool) (prior first : Option ι) : Option ι :=
  if !informative || unseen then prior else first

/-- The learned rule: the best predicted error unless there is none or the element is unseen;
hysteresis (`keep a b`) keeps the leader `b` over a different `a`. -/
def learnedChoice [DecidableEq ι] (unseen : Bool) (best leader : Option ι) (keep : ι → ι → Bool) :
    Option ι :=
  let l := if best.isNone || unseen then leader else best
  match l, leader with
  | some a, some b => if a ≠ b ∧ keep a b then some b else some a
  | l, _ => l

/-- One element's choice: the learned rule under the learned policy, else the leader rule. -/
def choice [DecidableEq ι] (useLearned informative unseen : Bool) (prior first best : Option ι)
    (keep : ι → ι → Bool) : Option ι :=
  if useLearned then learnedChoice unseen best (leaderChoice informative unseen prior first) keep
  else leaderChoice informative unseen prior first

theorem leaderChoice_unseen (informative : Bool) (prior first : Option ι) :
    leaderChoice informative true prior first = prior := by
  simp [leaderChoice]

theorem learnedChoice_self [DecidableEq ι] (leader best : Option ι) (keep : ι → ι → Bool) :
    learnedChoice true best leader keep = leader := by
  unfold learnedChoice
  cases leader with
  | none => simp
  | some b => simp

theorem choice_unseen [DecidableEq ι] (useLearned informative : Bool) (prior first best : Option ι)
    (keep : ι → ι → Bool) : choice useLearned informative true prior first best keep = prior := by
  unfold choice
  cases useLearned
  · simp [leaderChoice_unseen]
  · simp [learnedChoice_self, leaderChoice_unseen]

/-- An unseen element is chosen as by an arbiter with no evidence (uninformative, leader rule). -/
theorem choice_unseen_fresh [DecidableEq ι] (useLearned informative : Bool)
    (prior first best first' best' : Option ι) (keep keep' : ι → ι → Bool) :
    choice useLearned informative true prior first best keep =
      choice false false false prior first' best' keep' := by
  rw [choice_unseen]
  simp [choice, leaderChoice]

theorem choice_unseen_evidence_free [DecidableEq ι] (useLearned informative useLearned' informative' : Bool)
    (prior first best first' best' : Option ι) (keep keep' : ι → ι → Bool) :
    choice useLearned informative true prior first best keep =
      choice useLearned' informative' true prior first' best' keep' := by
  rw [choice_unseen, choice_unseen]

/-- With the prior a lower median of the predictions `s` (`Trech.Methods.Prior`), an unseen
element's chosen prediction is that lower median. -/
theorem unseen_selects_lower_median [DecidableEq ι] {α : Type*} [LinearOrder α] {s : Finset α}
    {value : ι → α} {prior : Option ι}
    (hprior : ∀ m, prior = some m → Prior.IsLowerMedian s (value m))
    (useLearned informative : Bool) (first best : Option ι) (keep : ι → ι → Bool) {m : ι}
    (hm : choice useLearned informative true prior first best keep = some m) :
    Prior.IsLowerMedian s (value m) := by
  rw [choice_unseen] at hm
  exact hprior m hm

theorem unseen_selects_within [DecidableEq ι] {α : Type*} [LinearOrder α] {s : Finset α}
    {value : ι → α} {prior : Option ι}
    (hprior : ∀ m, prior = some m → Prior.IsLowerMedian s (value m))
    (useLearned informative : Bool) (first best : Option ι) (keep : ι → ι → Bool) {m : ι}
    (hm : choice useLearned informative true prior first best keep = some m) :
    ∃ h : (value m) ∈ s, s.min' ⟨_, h⟩ ≤ value m ∧ value m ≤ s.max' ⟨_, h⟩ := by
  have hmed := unseen_selects_lower_median hprior useLearned informative first best keep hm
  exact ⟨hmed.1, Prior.lowerMedian_within hmed⟩

theorem unseen_needs_restore [DecidableEq ι] (useLearned : Bool) (laws remote : Finset ι) :
    ¬ IsUnseen false useLearned laws remote := by
  simp [IsUnseen]

/-- Under the learned policy a seen element compares only laws that are not remote. -/
theorem learned_seen_iff [DecidableEq ι] {laws remote : Finset ι} (hlaws : laws.Nonempty) :
    ¬ IsUnseen true true laws remote ↔ ∀ m ∈ laws, m ∉ remote := by
  constructor
  · intro h m hm hr
    exact h ⟨rfl, hlaws, by simpa using ⟨m, Finset.mem_inter.mpr ⟨hm, hr⟩⟩⟩
  · rintro h ⟨_, _, hu⟩
    obtain ⟨m, hm⟩ : (laws ∩ remote).Nonempty := by simpa using hu
    exact h m (Finset.mem_inter.mp hm).1 (Finset.mem_inter.mp hm).2

theorem near_law_seen_leader [DecidableEq ι] {restored : Bool} {laws remote : Finset ι} {m : ι}
    (hm : m ∈ laws) (hnear : m ∉ remote) : ¬ IsUnseen restored false laws remote := by
  rintro ⟨_, _, hu⟩
  have hsub : laws ⊆ remote := by simpa using hu
  exact hnear (hsub hm)

theorem no_law_not_unseen [DecidableEq ι] (restored useLearned : Bool) (remote : Finset ι) :
    ¬ IsUnseen restored useLearned ∅ remote := by
  simp [IsUnseen]

/-- The engine counts remote laws among the laws: `remoteLaws > 0`, or `remoteLaws == laws`. -/
theorem unseen_iff_counts [DecidableEq ι] (restored useLearned : Bool) (laws remote : Finset ι) :
    IsUnseen restored useLearned laws remote ↔
      restored = true ∧ 0 < laws.card ∧
        if useLearned then 0 < (laws ∩ remote).card else (laws ∩ remote).card = laws.card := by
  unfold IsUnseen
  rw [Finset.card_pos, Finset.card_pos]
  have h : laws ⊆ remote ↔ (laws ∩ remote).card = laws.card := by
    constructor
    · intro hsub
      rw [Finset.inter_eq_left.mpr hsub]
    · intro hcard
      exact Finset.inter_eq_left.mp (Finset.eq_of_subset_of_card_le Finset.inter_subset_left hcard.ge)
  rw [h]

/-- `predicted` are the laws' errors, `now` the real ones: the lowest predicted error is a good
choice while every entry of the comparison holds to within `d`. -/
theorem pick_le_of_calibrated {s : Finset ι} {predicted now : ι → ℝ} {m : ι} {d : ℝ} (hm : m ∈ s)
    (hle : ∀ i ∈ s, predicted m ≤ predicted i) (hd : ∀ i ∈ s, |now i - predicted i| ≤ d) {i : ι}
    (hi : i ∈ s) : now m ≤ now i + 2 * d := by
  have h1 := (abs_le.mp (hd m hm)).2
  have h2 := (abs_le.mp (hd i hi)).1
  have h3 := hle i hi
  linarith

/-- Method 1's law is exact and the winner's (method 0) is not: the pick is worse by any `K`. -/
theorem one_remote_law_breaks (K : ℝ) :
    ∃ predicted now : Fin 2 → ℝ, now 1 = predicted 1 ∧ (∀ i, predicted 0 ≤ predicted i) ∧
      now 0 = now 1 + K := by
  refine ⟨fun i => if i = 0 then -1 else 0, fun i => if i = 0 then K else 0, by simp, ?_, by simp⟩
  intro i
  by_cases h : i = 0 <;> simp [h]

/-- Picking the only near law (method 1, exact) can miss a method with a remote law by any `K`. -/
theorem near_only_misses (K : ℝ) :
    ∃ predicted now : Fin 2 → ℝ, now 1 = predicted 1 ∧ now 1 = now 0 + K :=
  ⟨fun _ => 0, fun i => if i = 0 then -K else 0, by simp, by simp⟩

/-- Without the rule: an informative arbiter on its learned policy takes its lowest predicted error
(method 0, whose law is remote), not the prior (method 1). -/
theorem rule_changes_choice :
    choice (ι := Fin 3) true true false (some 1) (some 2) (some 0) (fun _ _ => false) ≠ some 1 ∧
      choice (ι := Fin 3) true true true (some 1) (some 2) (some 0) (fun _ _ => false) = some 1 := by
  decide

end Trech.Methods.Unseen
