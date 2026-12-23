# Sputnik north star — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Read the [root engine thesis](../../../AGENTS.md#essential-project-principles) and [project workflow](../AGENTS.md). The paired roadmap retains Sputnik and its bounded molecular, fluid, reaction and CNT deliverables, with their comparison/validation limitations. Implementation contracts live in the [scenario tree](../../scenarios/AGENTS.md) and [inference handbook](../../engine/inference/AGENTS.md).

The [water comparison](../../../docs/scenarios/water_molecule_spectrum.md) appends
`trimer_structure` and `hdo_fundamentals` after the dimer so earlier random draws stay
unchanged, then `tetramer_structure` and `pentamer_structure` after HDO (they draw no random
numbers). Keep the trimer's two and the tetramer's and pentamer's three dissociation channels
distinct, every pair (the diagonals too) in the pair-sum force check, and all measured and quantum
references in the validation companion. `waterRing` builds any ring of four or more molecules from
a seed and a table of dissociation channels; a larger ring needs its own oxygen seed, its own
expected free-H pattern and the relaxed alternatives that show the pattern is the lowest. In
`ringFreeSides` the four-ring normal stays the cross product of the diagonals, so the tetramer's
record keeps its bytes. Geant4 clocks this comparison only.
