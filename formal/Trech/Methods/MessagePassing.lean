module

public import Mathlib.Algebra.BigOperators.Group.Finset.Basic
public import Mathlib.Combinatorics.SimpleGraph.Metric
public import Mathlib.Basic.Real.Basic
import Mathlib.Algebra.BigOperators.Group.Finset.Piecewise
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.Ring

/-!
# Message passing between pairs (`ctx.interact`)

Role: `method_property`. A pair stage may send a message to each of its two members. The engine
adds up what every element receives over all its pairs, and stages that read the sums run in a later
pass over the pairs. Pairs are the edges of a graph `G` on the elements. One pass updates every
element's knowledge `h i` from its own and from the sum of the messages of its neighbours; the last
stage writes an exchange across each pair.

* `run_eq_of_agree`: **reach.** After `k` passes an element depends only on elements at most `k`
  pairs away. `exchange_eq_of_agree`: an exchange read after `k` passes depends only on elements
  at most `k` away from one of its two members.
* `receipts_sum_zero`: **conservation.** However far the exchange looked, applying it with opposite
  signs to the two members keeps the total.
* `run_relabel`: **no order.** Renumbering the elements (with their pairs) renumbers the result.
* `sweep_le`, `fixed_is_schedule`: **the passes.** The engine numbers the stages by raising a
  number whenever a stage reads a sum that is not finished yet (`sweep`), starting from 0, until
  nothing changes. Then every stage runs after all its senders, and no valid order needs fewer
  passes: each stage's number is at most its number in any valid order.

Reach is an upper bound: a model may ignore what it receives. Real sums do not depend on the order
of the pairs; the engine adds doubles in one fixed order, so its result is reproducible.

Classic implementation (the running path): `src/ml/PairInteraction.cpp` (`interact`: the pass
planning, the sums, the final accumulation).

Conformance: `tests/test_formal_laws.cpp` (`messagePassing`) moves one element of a chain and
checks that exactly the elements within reach change, that the exchanged total is kept, that
renumbering the chain renumbers the result, and that a stage chain of known depth gets that many
passes.
-/

@[expose] public section

open Finset

namespace Trech.Methods.MessagePassing

variable {ι H M : Type*} [Fintype ι]

/-- One pass: every element updates its knowledge with the sum of its neighbours' messages. -/
def pass [AddCommMonoid M] (G : SimpleGraph ι) [DecidableRel G.Adj] (message : H → H → M)
    (update : H → M → H) (h : ι → H) : ι → H :=
  fun i => update (h i) (∑ j with G.Adj i j, message (h i) (h j))

/-- Several passes, each with its own message and update, first pass first. -/
def run [AddCommMonoid M] (G : SimpleGraph ι) [DecidableRel G.Adj] :
    List ((H → H → M) × (H → M → H)) → (ι → H) → (ι → H)
  | [], h => h
  | s :: stages, h => run G stages (pass G s.1 s.2 h)

/-- After `k` passes an element's knowledge depends only on elements at most `k` pairs away. -/
theorem run_eq_of_agree [AddCommMonoid M] (G : SimpleGraph ι) [DecidableRel G.Adj]
    (stages : List ((H → H → M) × (H → M → H))) (x y : ι → H) (i : ι)
    (agree : ∀ j, G.edist i j ≤ stages.length → x j = y j) :
    run G stages x i = run G stages y i := by
  induction stages generalizing x y with
  | nil => exact agree i (by simp)
  | cons s stages ih =>
    refine ih (pass G s.1 s.2 x) (pass G s.1 s.2 y) fun j hj => ?_
    have near : ∀ l, G.edist j l ≤ 1 → x l = y l := fun l hl => agree l (by
      calc G.edist i l ≤ G.edist i j + G.edist j l := G.edist_triangle
        _ ≤ stages.length + 1 := add_le_add hj hl
        _ = ((s :: stages).length : ℕ∞) := by simp)
    have hself : x j = y j := near j (by simp)
    unfold pass
    have hsum : ∑ l with G.Adj j l, s.1 (x j) (x l) = ∑ l with G.Adj j l, s.1 (y j) (y l) := by
      refine sum_congr rfl fun l hl => ?_
      rw [hself, near l (SimpleGraph.edist_eq_one_iff_adj.mpr (mem_filter.mp hl).2).le]
    rw [hsum, hself]

/-- An exchange `q` across the pair `(a, b)`, read after `k` passes, depends only on elements at
most `k` pairs away from `a` or from `b`. -/
theorem exchange_eq_of_agree {Q : Type*} [AddCommMonoid M] (G : SimpleGraph ι) [DecidableRel G.Adj]
    (stages : List ((H → H → M) × (H → M → H))) (q : H → H → Q) (x y : ι → H) (a b : ι)
    (agree : ∀ j, G.edist a j ≤ stages.length ∨ G.edist b j ≤ stages.length → x j = y j) :
    q (run G stages x a) (run G stages x b) = q (run G stages y a) (run G stages y b) := by
  rw [run_eq_of_agree G stages x y a fun j hj => agree j (Or.inl hj),
    run_eq_of_agree G stages x y b fun j hj => agree j (Or.inr hj)]

/-- Whatever the exchange `q` of each pair was computed from, giving it to one member and taking it
from the other keeps the total. -/
theorem receipts_sum_zero [DecidableEq ι] {π : Type*} (pairs : Finset π) (a b : π → ι) (q : π → ℝ) :
    ∑ i, ∑ p ∈ pairs, ((if a p = i then q p else 0) - (if b p = i then q p else 0)) = 0 := by
  rw [sum_comm]
  refine sum_eq_zero fun p _ => ?_
  rw [sum_sub_distrib, sum_ite_eq univ (a p) (fun _ => q p), sum_ite_eq univ (b p) (fun _ => q p)]
  simp

/-- Renumbering the elements together with their pairs renumbers the result of one pass. -/
theorem pass_relabel [AddCommMonoid M] (G : SimpleGraph ι) [DecidableRel G.Adj]
    (message : H → H → M) (update : H → M → H) (h : ι → H) (σ : Equiv.Perm ι)
    [DecidableRel (G.comap σ).Adj] :
    pass (G.comap σ) message update (h ∘ σ) = pass G message update h ∘ σ := by
  funext i
  unfold pass
  simp only [Function.comp_apply]
  congr 1
  refine sum_equiv σ (fun j => by simp) fun j _ => rfl

/-- Renumbering the elements together with their pairs renumbers the result of every pass. -/
theorem run_relabel [AddCommMonoid M] (G : SimpleGraph ι) [DecidableRel G.Adj]
    (stages : List ((H → H → M) × (H → M → H))) (h : ι → H) (σ : Equiv.Perm ι)
    [DecidableRel (G.comap σ).Adj] :
    run (G.comap σ) stages (h ∘ σ) = run G stages h ∘ σ := by
  induction stages generalizing h with
  | nil => rfl
  | cons s stages ih =>
    simp only [run]
    rw [pass_relabel, ih]

section Schedule

variable {σ : Type*} [Fintype σ]

/-- One sweep of the pass numbers: a stage that reads a sum moves past every stage that sends it. -/
def sweep (sends : σ → σ → Prop) [DecidableRel sends] (number : σ → ℕ) : σ → ℕ :=
  fun r => max (number r) (univ.sup fun p => if sends p r then number p + 1 else 0)

/-- A numbering is valid when every stage comes after all the stages whose sums it reads. -/
def Valid (sends : σ → σ → Prop) (number : σ → ℕ) : Prop :=
  ∀ p r, sends p r → number p < number r

/-- A sweep never moves a stage past its place in any valid order. -/
theorem sweep_le (sends : σ → σ → Prop) [DecidableRel sends] {number valid : σ → ℕ}
    (hv : Valid sends valid) (h : ∀ s, number s ≤ valid s) (s : σ) :
    sweep sends number s ≤ valid s := by
  refine max_le (h s) (Finset.sup_le fun p _ => ?_)
  split_ifs with hp
  · exact lt_of_le_of_lt (h p) (hv p s hp)
  · exact Nat.zero_le _

/-- Any number of sweeps from 0 stays below every valid order: no valid order needs fewer passes. -/
theorem sweeps_le (sends : σ → σ → Prop) [DecidableRel sends] {valid : σ → ℕ}
    (hv : Valid sends valid) (n : ℕ) (s : σ) :
    (sweep sends)^[n] (fun _ => 0) s ≤ valid s := by
  induction n generalizing s with
  | zero => exact Nat.zero_le _
  | succ n ih =>
    rw [Function.iterate_succ_apply']
    exact sweep_le sends hv ih s

/-- When a sweep changes nothing, the numbering is valid. -/
theorem fixed_is_schedule (sends : σ → σ → Prop) [DecidableRel sends] {number : σ → ℕ}
    (fixed : sweep sends number = number) : Valid sends number := by
  intro p r hp
  have hsup : (if sends p r then number p + 1 else 0) ≤
      univ.sup fun p => if sends p r then number p + 1 else 0 :=
    Finset.le_sup (f := fun p => if sends p r then number p + 1 else 0) (mem_univ p)
  rw [ite_eq_left hp] at hsup
  have := congrFun fixed r
  unfold sweep at this
  omega

end Schedule

end Trech.Methods.MessagePassing
