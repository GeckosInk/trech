module

public import Mathlib.Algebra.BigOperators.Group.Finset.Basic
public import Mathlib.Basic.Real.Basic
import Mathlib.Algebra.Order.BigOperators.Group.Finset
import Mathlib.Tactic.FieldSimp
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.Positivity
import Mathlib.Tactic.Ring

/-!
# Which rival law serves an element (`DomainRouter`)

Role: `method_property`. Several learned laws for one quantity (rivals) are each trained on their
own population. A law carries the range `[lo, hi]` of every fact it met. An element inside a law's
ranges is served by it. Ranges come from finitely many rows, so thin gaps stay between them; an
element in a gap is served by the nearest law, where nearest adds up how far the element lies beyond
each range, each fact measured in a unit `u` **shared by all the rivals** (the width of their
combined range).

* `distance_eq_zero_iff`: the distance is zero exactly inside the ranges, so
  `nearest_serves`: when some law covers the element, the nearest one does too.
* `distance_rescale`: with a unit that scales with the fact, the choice does not depend on what the
  fact is measured in (kelvin or degrees Celsius, metres or millimetres).
* `nearest_iff_midpoint`: two laws share a gap at its midpoint.
* `wrong_only_near_boundary`: if the true boundary lies somewhere in the gap, an element is given the
  wrong law only within half a gap of that boundary. `narrower_gap`: more rows make the gap, and so
  that band, no wider.
* `own_unit_shuts_out`: **why the unit must be shared.** Measured in its own small enough unit (a law
  trained at a single value has a spread of zero), a law loses every element of the gap, however
  close. The engine did this until 2026-12-26.
* `widen_covers`: adding rows to a law's ranges never takes an element away from it.
* `outside_combined_range`: an element outside the rivals' combined range is covered by none.

Real arithmetic; the engine compares doubles. A fact that is not a finite number has no place on the
line and is outside every range in the engine.

Classic implementation (the running path): `include/trech/ml/DomainRouting.hpp` and
`src/ml/DomainRouting.cpp` (`overflow`, `admits`, `decide`).

Conformance: `tests/test_formal_laws.cpp` (`domainRoute`) routes a sweep of elements through two
laws, one of them measured at a single value, and compares every choice with the midpoint rule, also
after converting the fact's unit.
-/

@[expose] public section

open Finset

namespace Trech.Methods.DomainRoute

variable {ι : Type*} [Fintype ι]

/-- How far `x` lies beyond `[lo, hi]`; zero inside. -/
noncomputable def beyond (lo hi x : ℝ) : ℝ := max 0 (max (lo - x) (x - hi))

/-- The distance of an element from a law's ranges, each fact in its shared unit. -/
noncomputable def distance (u lo hi x : ι → ℝ) : ℝ := ∑ i, beyond (lo i) (hi i) (x i) / u i

/-- The element lies inside every range of the law. -/
def Covers (lo hi x : ι → ℝ) : Prop := ∀ i, lo i ≤ x i ∧ x i ≤ hi i

theorem beyond_nonneg (lo hi x : ℝ) : 0 ≤ beyond lo hi x := le_max_left _ _

theorem beyond_eq_zero_iff (lo hi x : ℝ) : beyond lo hi x = 0 ↔ lo ≤ x ∧ x ≤ hi := by
  unfold beyond
  constructor
  · intro h
    have h1 := (le_max_left (lo - x) (x - hi)).trans (le_max_right 0 _)
    have h2 := (le_max_right (lo - x) (x - hi)).trans (le_max_right 0 _)
    constructor <;> linarith
  · rintro ⟨h1, h2⟩
    exact max_eq_left (max_le (by linarith) (by linarith))

theorem distance_nonneg {u : ι → ℝ} (hu : ∀ i, 0 < u i) (lo hi x : ι → ℝ) :
    0 ≤ distance u lo hi x :=
  sum_nonneg fun i _ => div_nonneg (beyond_nonneg _ _ _) (hu i).le

/-- The distance is zero exactly inside the law's ranges. -/
theorem distance_eq_zero_iff {u : ι → ℝ} (hu : ∀ i, 0 < u i) (lo hi x : ι → ℝ) :
    distance u lo hi x = 0 ↔ Covers lo hi x := by
  unfold distance Covers
  rw [sum_eq_zero_iff_of_nonneg fun i _ => div_nonneg (beyond_nonneg _ _ _) (hu i).le]
  refine ⟨fun h i => ?_, fun h i _ => ?_⟩
  · have := h i (mem_univ i)
    rw [div_eq_zero_iff, or_iff_left (hu i).ne'] at this
    exact (beyond_eq_zero_iff _ _ _).mp this
  · rw [(beyond_eq_zero_iff _ _ _).mpr (h i), zero_div]

/-- When some law covers the element, the nearest law covers it. -/
theorem nearest_serves {κ : Type*} {u : ι → ℝ} (hu : ∀ i, 0 < u i) (lo hi : κ → ι → ℝ) (x : ι → ℝ)
    (nearest : κ) (hn : ∀ k, distance u (lo nearest) (hi nearest) x ≤ distance u (lo k) (hi k) x)
    (h : ∃ k, Covers (lo k) (hi k) x) : Covers (lo nearest) (hi nearest) x := by
  obtain ⟨k, hk⟩ := h
  rw [← distance_eq_zero_iff hu] at hk ⊢
  exact le_antisymm (hk ▸ hn k) (distance_nonneg hu _ _ _)

/-- Changing what each fact is measured in (scale `c > 0`, offset `s`) changes no distance, because
the shared unit is a width of the same fact. -/
theorem distance_rescale {c : ι → ℝ} (hc : ∀ i, 0 < c i) (s u lo hi x : ι → ℝ) :
    distance (fun i => c i * u i) (fun i => c i * lo i + s i) (fun i => c i * hi i + s i)
      (fun i => c i * x i + s i) = distance u lo hi x := by
  unfold distance
  refine sum_congr rfl fun i _ => ?_
  have h : beyond (c i * lo i + s i) (c i * hi i + s i) (c i * x i + s i) =
      c i * beyond (lo i) (hi i) (x i) := by
    unfold beyond
    rw [mul_max_of_nonneg _ _ (hc i).le, mul_max_of_nonneg _ _ (hc i).le, mul_zero]
    congr 2 <;> ring
  rw [h, mul_div_mul_left _ _ (hc i).ne']

/-- In the gap `(a, b)` between a law that ends at `a` and one that starts at `b`, the lower law is
the nearer one exactly below the midpoint. -/
theorem nearest_iff_midpoint {u a b x : ℝ} (hu : 0 < u) :
    (x - a) / u < (b - x) / u ↔ x < (a + b) / 2 := by
  rw [div_lt_div_iff_of_pos_right hu]
  constructor <;> intro h <;> linarith

/-- With the true boundary `t` anywhere in the gap, an element below it that is given the upper law
lies within half a gap of the boundary. The mirrored case is the same statement on `-x`. -/
theorem wrong_only_near_boundary {u a b t x : ℝ} (hu : 0 < u) (ht : t ≤ b)
    (wrong : (b - x) / u ≤ (x - a) / u) : t - x ≤ (b - a) / 2 := by
  rw [div_le_div_iff_of_pos_right hu] at wrong
  linarith

/-- Rows that extend either law's range toward the boundary make the gap no wider. -/
theorem narrower_gap {a a' b b' : ℝ} (ha : a ≤ a') (hb : b' ≤ b) : (b' - a') / 2 ≤ (b - a) / 2 := by
  linarith

/-- A law measured in its own small enough unit `ε` loses every element `x` of the gap to any other
law, however close `x` is to it and whatever unit `v` the other law uses. -/
theorem own_unit_shuts_out {a b x v : ℝ} (hx : a < x) (hb : x < b) (hv : 0 < v) :
    ∃ ε > 0, ∀ e, 0 < e → e ≤ ε → (b - x) / v < (x - a) / e := by
  have h1 : 0 < x - a := sub_pos.mpr hx
  have h2 : 0 < b - x := sub_pos.mpr hb
  refine ⟨(x - a) * v / (2 * (b - x)), by positivity, fun e he hle => ?_⟩
  rw [div_lt_div_iff₀ hv he]
  have : (b - x) * e ≤ (b - x) * ((x - a) * v / (2 * (b - x))) := mul_le_mul_of_nonneg_left hle h2.le
  have eq : (b - x) * ((x - a) * v / (2 * (b - x))) = (x - a) * v / 2 := by
    field_simp
  have pos : 0 < (x - a) * v := mul_pos h1 hv
  linarith

omit [Fintype ι] in
/-- Widening a law's ranges never takes an element away from it. -/
theorem widen_covers {lo hi lo' hi' x : ι → ℝ} (hlo : ∀ i, lo' i ≤ lo i) (hhi : ∀ i, hi i ≤ hi' i)
    (h : Covers lo hi x) : Covers lo' hi' x :=
  fun i => ⟨(hlo i).trans (h i).1, (h i).2.trans (hhi i)⟩

omit [Fintype ι] in
/-- An element beyond the rivals' combined range in some fact is covered by none of them. -/
theorem outside_combined_range {κ : Type*} (lo hi : κ → ι → ℝ) (x : ι → ℝ) (i : ι)
    (h : (∀ k, x i < lo k i) ∨ ∀ k, hi k i < x i) (k : κ) : ¬ Covers (lo k) (hi k) x := by
  intro hc
  rcases h with h | h
  · exact absurd (hc i).1 (not_le.mpr (h k))
  · exact absurd (hc i).2 (not_le.mpr (h k))

end Trech.Methods.DomainRoute
