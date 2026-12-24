module

public import Trech.Methods.Unseen
public import Trech.Methods.PolicyGate
public import Mathlib.Algebra.BigOperators.Group.List.Basic
import Mathlib.Tactic.FinCases
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum

/-!
# When a restored arbiter trusts its leader on an unseen element

Role: `method_property`. No error law says anything about an unseen element
(`Trech.Methods.Unseen`). One piece of evidence still does: how the leader compared with the
prior, the lower median of the candidates, over all the contexts the arbiter learned from.
`MethodArbiter` (`src/ml/MethodArbiter.cpp`) keeps, per method and over every ranking call, the
summed log ratio of the prior's squared error to the method's, and both summed squared errors on
the elements the method predicted. On an unseen element it takes the leader when those sums pass
the learned policy's own gate (`Trech.Methods.PolicyGate.Open`) with the prior in the leader's
place, else the prior (`arbiterTrustsLeaderUnseen`, `include/trech/ml/MethodArbiter.hpp`). Where
the caller knows the methods' own past errors at the element, those decide first
(`Trech.Methods.LastError`).

The rule (`choice`):

* `choice_unseen_trusted`, `choice_unseen_untrusted`: an unseen element takes the leader exactly
  when it is trusted, else the prior, under either policy and whatever the predicted errors.
* `choice_seen`, `choice_no_evidence`: it changes nothing on an element that is not unseen, and
  nothing before evidence distinguishes the methods.

What the gate guarantees, and what it cannot:

* `chosen_total_le_prior`: on the evidence it learned from, the pick's summed squared error is
  never above the prior's, whichever way the gate decides.
* `trusted_le_prior_of_drift`: on new contexts where neither mean error has moved by more than
  `d` from the learned one, a trusted leader's error is at most the prior's plus `2 d`.
* `trusted_lt_prior_of_gap`: if the learned gap is larger than `2 d`, it is still strictly better.
* `drift_bound_attained`, `drift_needed`: the factor 2 is attained, and without a bound on the
  drift a trusted leader can be worse than the prior by any amount. The rule rests on the new
  contexts resembling the learned ones in this sense; no evidence from the learned run can prove
  that they do.

Why nothing is forgotten, unlike the policy scores of `Trech.Methods.Decay`:

* `total_perm`: the sums do not depend on the order in which the contexts were met. An unseen
  context is a new context, not the next moment, so the latest calls say no more about it.
* `forgetting_depends_on_order`: with forgetting, the same two calls in the other order can
  reverse the decision.

Classic implementation (the running path): `arbiterTrustsLeaderUnseen` and the `versus_prior` sums
in `src/ml/MethodArbiter.cpp`.

Conformance: `tests/test_formal_laws.cpp` (`transferPairs`) and, on recorded deployments,
`tests/recorded_arbitration.hpp`.

Mathlib supplies `List.Perm.sum_eq`; it has nothing on decisions outside the learned support
(`lean_mathlib_search.py`).
-/

@[expose] public section

namespace Trech.Methods.Transfer

variable {ι : Type*}

/-- The leader's record against the prior passes the gate: compared on enough calls, a positive
summed log ratio and a summed squared error no larger than the prior's. -/
def Trusted (calls needed : ℕ) (score priorTotal leaderTotal : ℝ) : Prop :=
  needed ≤ calls ∧ PolicyGate.Open score priorTotal leaderTotal

/-- One element's choice. `first` is the first method of the leader order that predicts here. -/
def choice [DecidableEq ι] (useLearned informative unseen trusted : Bool)
    (prior first best : Option ι) (keep : ι → ι → Bool) : Option ι :=
  Unseen.choice useLearned informative unseen
    (if informative && unseen && trusted then first else prior) first best keep

theorem choice_unseen_trusted [DecidableEq ι] (useLearned : Bool) (prior first best : Option ι)
    (keep : ι → ι → Bool) : choice useLearned true true true prior first best keep = first := by
  unfold choice
  rw [Unseen.choice_unseen]
  simp

theorem choice_unseen_untrusted [DecidableEq ι] (useLearned informative : Bool)
    (prior first best : Option ι) (keep : ι → ι → Bool) :
    choice useLearned informative true false prior first best keep = prior := by
  unfold choice
  rw [Unseen.choice_unseen]
  simp

theorem choice_seen [DecidableEq ι] (useLearned informative trusted : Bool)
    (prior first best : Option ι) (keep : ι → ι → Bool) :
    choice useLearned informative false trusted prior first best keep =
      Unseen.choice useLearned informative false prior first best keep := by
  simp [choice]

theorem choice_no_evidence [DecidableEq ι] (useLearned unseen trusted : Bool)
    (prior first best : Option ι) (keep : ι → ι → Bool) :
    choice useLearned false unseen trusted prior first best keep =
      Unseen.choice useLearned false unseen prior first best keep := by
  simp [choice]

/-- The summed squared error, on the learned evidence, of the pick an unseen element gets. -/
noncomputable def chosenTotal (trusted : Prop) [Decidable trusted] (priorTotal leaderTotal : ℝ) : ℝ :=
  if trusted then leaderTotal else priorTotal

theorem chosen_total_le_prior {calls needed : ℕ} {score priorTotal leaderTotal : ℝ}
    [Decidable (Trusted calls needed score priorTotal leaderTotal)] :
    chosenTotal (Trusted calls needed score priorTotal leaderTotal) priorTotal leaderTotal ≤
      priorTotal := by
  unfold chosenTotal
  split
  · next h => exact h.2.2
  · exact le_refl _

/-- `P`, `L` are the learned mean errors of the prior and the leader, `p`, `l` those on the new
contexts. -/
theorem trusted_le_prior_of_drift {P L p l d : ℝ} (h : L ≤ P) (hp : |p - P| ≤ d)
    (hl : |l - L| ≤ d) : l ≤ p + 2 * d := by
  have h1 := (abs_le.mp hl).2
  have h2 := (abs_le.mp hp).1
  linarith

theorem trusted_lt_prior_of_gap {P L p l d : ℝ} (h : L + 2 * d < P) (hp : |p - P| ≤ d)
    (hl : |l - L| ≤ d) : l < p := by
  have h1 := (abs_le.mp hl).2
  have h2 := (abs_le.mp hp).1
  linarith

theorem drift_bound_attained :
    ∃ P L p l d : ℝ, L ≤ P ∧ |p - P| ≤ d ∧ |l - L| ≤ d ∧ l = p + 2 * d :=
  ⟨1, 1, 0, 2, 1, by norm_num, by norm_num, by norm_num, by norm_num⟩

theorem drift_needed (K : ℝ) : ∃ P L p l : ℝ, L < P ∧ l = p + K :=
  ⟨1, 0, 0, K, by norm_num, by simp⟩

/-- The kept sums do not depend on the order of the calls. -/
theorem total_perm {calls calls' : List ℝ} (h : calls.Perm calls') : calls.sum = calls'.sum :=
  h.sum_eq

/-- Two calls, squared errors `(leader, prior)` of `(4, 1)` and `(1, 3)`, with forgetting `1/2`. In
this order the leader's decayed total is lower (3 against 3.5); in the other it is higher (4.5
against 2.5). -/
theorem forgetting_depends_on_order :
    ((1 / 2 : ℝ) * 4 + 1 < (1 / 2) * 1 + 3) ∧ ((1 / 2 : ℝ) * 3 + 1 < (1 / 2) * 1 + 4) := by
  constructor <;> norm_num

/-- The rule is not vacuous: a trusted leader (2) replaces the prior (1). -/
theorem rule_changes_choice :
    choice (ι := Fin 3) true true true true (some 1) (some 2) (some 0) (fun _ _ => false) = some 2 ∧
      choice (ι := Fin 3) true true true false (some 1) (some 2) (some 0) (fun _ _ => false) =
        some 1 := by
  decide

end Trech.Methods.Transfer
