# Sputnik north star — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Read the [root engine thesis](../../../AGENTS.md#essential-project-principles) and [project workflow](../AGENTS.md). The paired roadmap retains Sputnik and its bounded molecular, fluid, reaction and CNT deliverables, with their comparison/validation limitations. Implementation contracts live in the [scenario tree](../../scenarios/AGENTS.md) and [inference handbook](../../engine/inference/AGENTS.md).

The [water comparison](../../../docs/scenarios/water_molecule_spectrum.md) appends
`trimer_structure` and `hdo_fundamentals` after the dimer so earlier random draws stay
unchanged, then `tetramer_structure`, `pentamer_structure` and `hexamer_structure` after HDO
(they draw no random numbers). Keep the trimer's two and the tetramer's and pentamer's three dissociation channels
distinct, every pair (the diagonals too) in the pair-sum force check, and all measured and quantum
references in the validation companion. `waterRing` builds any ring of four or more molecules from
a seed and a table of dissociation channels; a larger ring needs its own oxygen seed, its own
expected free-H pattern and the relaxed alternatives that show the pattern is the lowest. In
`ringFreeSides` the four-ring normal stays the cross product of the diagonals, so the tetramer's
record keeps its bytes. The hexamer is not a ring stage: `hexamerFrames` gives four oxygen frames,
`hydrogenArrangements` directs their bonds every allowed way, and `frameOf` names each relaxed
structure by its bonds and small rings, so a seed that changes shape is counted under the shape it
reached. The order of the shapes is reported and must never be gated or tuned for on this surface;
it is a test for the learned operator. Geant4 clocks this comparison only.
