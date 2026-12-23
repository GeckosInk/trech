# Solid bodies — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Related owners: [Reusable solution and material processes](../../scenarios/processes/ROADMAP.md) · [Water and fluid comparisons](../../scenarios/fluids/ROADMAP.md) · [Scenario law migration ledger](../../scenarios/migrations/ROADMAP.md).

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P2** · R5 · Grade a break against a measurement. No measured time, stress or fragment count is compared today; the evidence is conservation, closed-form references and contrasts between glasses. Start with fragment density against stored tension in tempered plates (published counts exist) on `TRECH_CAD.plate`.
- **P2** · R5 · Opening cracks take about 56–62 % of toughness × area, and about 40 % of the stored energy ends in mesh-scale ringing that the method damps. Find out how much is mesh (repeat at two mesh sizes) and how much is cuts that never open fully, then close the gap or state its size.
- **P2** · R3 · A liquid that loads the solid. Water does not press on the glass while it cracks, and a sealed vessel cannot build steam pressure. Add a pressure load on a named surface to `BrittleSolid::equilibrate` and `fracture`, then a sealed-vessel burst scenario.
- **P2** · R3 · One engine liquid. `glass_of_water_shaken` keeps its own JavaScript position-based water; move it onto `DebrisDynamics` (needs a moving container as a support) behind its existing wave gates.
- **P3** · R5 · Fragments below the mesh size (about 5 mm on the tumbler) are lost and cracks follow element faces. Piece counts shift by several per cent when the heating step is halved (3480 to 3310). Report a count's spread over seeded mesh perturbations instead of one number.
- **P3** · R2 · The glass transition is viscosity only: no structural relaxation of volume and one expansion coefficient (the liquid's is about three times larger). Add the liquid's expansion, then compare with published residual stresses.
- **P3** · R5 · Residual stress is converged to about 3 % in the cooling step, and a settled liquid stands up to a tenth lower than its true volume.

## Declared solids that heat, crack and fall (2026-12-23)

- [x] `BrittleSolid`, `DebrisDynamics`, `SolidProcess` and `ctx.evolveSolid` in both JavaScript engines;
  shapes in `js/trech_cad.js`, glass in `js/trech_glass.js`; first scenario `glass_tumbler_flame`.
- [x] Quenched-plate tension against the exact slowest cooling mode: 45.0 against 41.6 MPa in the module
  test, 37.2 against 37.7 MPa in the tumbler's base. The first reference used a parabola with its surface
  at the transition (49.5 MPa, inside the first 25 % band); it was replaced by the exact mode after
  that comparison, and the band went down to 15 %.
- [x] Break energy: the first booking accounted for 93 to 127 % of the stored energy, because losses used
  lagged speeds. With half-kick booking it closes to 10⁻⁶ (tempered: 1.130 J stored → 0.213 elastic, 0.223
  motion, 0.142 cracks, 0.083 contact, 0.468 ringing).
- Residuals: the queue above.
