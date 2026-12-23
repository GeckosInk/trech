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

- **P2** · R5 · Grade a break against a measurement. No measured time, stress or fragment count is compared today; the evidence is conservation, closed-form references and contrasts between glasses. Start with fragment density against stored tension in tempered plates (published counts exist) on `TRECH_CAD.plate`. Second: a measured burst pressure of glass tubes or bottles, which `loads` can now reproduce.
- **P2** · R5 · Opening cracks take about 56–62 % of toughness × area, and about 40 % of the stored energy ends in mesh-scale ringing that the method damps. Find out how much is mesh (repeat at two mesh sizes) and how much is cuts that never open fully, then close the gap or state its size.
- **P2** · R3 · The hot liquid's own burst. Once `glass_vessel_burst` opens, water far above its boiling point should flash to steam and drive the pieces. Today the pressure stops when the pieces come loose, steam neither leaks through the cracks nor presses on their faces, and dry and wet wall see the same pressure while the glass comes apart. Give `DebrisDynamics` a gas and flashing-liquid source with an energy account. ([detail](#a-pressure-on-a-declared-solid-2026-12-23))
- **P2** · R3 · The water in the open tumbler still does not press on its glass (0.9 kPa at the base, against tens of megapascals of thermal stress), nor does the 0.5 kPa of the sealed water's weight. `loads` takes one value per vertex, so pass the hydrostatic pressure in both scenarios, and couple the parcels' push on moving pieces. ([detail](#a-pressure-on-a-declared-solid-2026-12-23))
- **P2** · R3 · One engine liquid. `glass_of_water_shaken` keeps its own JavaScript position-based water; move it onto `DebrisDynamics` (needs a moving container as a support) behind its existing wave gates.
- **P3** · R5 · Fragments below the mesh size (about 5 mm on the tumbler) are lost and cracks follow element faces. Piece counts shift by several per cent when the heating step is halved (3480 to 3310). Report a count's spread over seeded mesh perturbations instead of one number.
- **P2** · R5 · Pieces driven by pressure are pulverised to the mesh: 3885, 5571 and 11100 pieces at 6, 5 and 3.5 mm (`glass_vessel_burst`, 540 K oven), about three tetrahedra each. A vertex beside a crack is cut as soon as it passes the tip criterion, and pressure keeps every vertex above it. Find a crack-spacing rule that converges with the mesh, and check it on a burst tube with a measured fragment size. ([detail](#a-pressure-on-a-declared-solid-2026-12-23))
- **P3** · R5 · Supports do not hold an intact body: an unbalanced load is carried as the body's own inertia. Add support reactions to `equilibrate`, checked on a plate resting on a ring under pressure. ([detail](#a-pressure-on-a-declared-solid-2026-12-23))
- **P3** · R2 · The glass transition is viscosity only: no structural relaxation of volume and one expansion coefficient (the liquid's is about three times larger). Add the liquid's expansion, then compare with published residual stresses.
- **P3** · R5 · Residual stress is converged to about 3 % in the cooling step, and a settled liquid stands up to a tenth lower than its true volume.

## A pressure on a declared solid (2026-12-23)

- [x] `BrittleSolid::setPressure`: a pressure on named surfaces, uniform or per vertex, in `equilibrate` and in
  the explicit crack stage, with its work and the swept volume in `FractureReport`; `loads` in
  `ctx.evolveSolid`. A look (`dt_s: 0`) that carries loads is refused rather than ignored.
- [x] `trech_brittle_solid_pressure`: thin tube (50/52 mm) hoop 76.15 against 76.53 MPa, thick tube (20/40 mm)
  4.88 against 5.00 MPa at the inner wall, displacements within 0.3 %, pressure outside mirrored, and a tube
  that bursts at 2.98 against 2.93 MPa with the balance open by at most 2·10⁻³ (0.05 J stored, 5.43 J of work).
- [x] `TRECH_CAD.capsule` and the scenario `glass_vessel_burst` with two learned sealed-water operators. Two
  suite cases (four runs): annealed bursts at 2.42 MPa (closed form 2.51), a 3 mm wall at 3.96 (3.94),
  tempered and a 470 K oven hold. Fracture balance closed to 5·10⁻⁶ of 171 and 256 J.
- [x] The first closed form counted pressure alone and read 11 % high at 2 mm (2.68 MPa). The gap is the wall above
  the water running up to 15 K hotter than the wall below it; with that stress the reference is within 3.5 %.
- [x] `glass_tumbler_flame` records the same hook emits byte for byte as before the change.
- Residuals: the queue above, the [process queue](../../scenarios/processes/ROADMAP.md#priority-queue) and the
  authored gas law in the [migration ledger](../../scenarios/migrations/ROADMAP.md#priority-queue).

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
