# Statistical domains and multi-scale prediction

[Inference index](README.md) · [Runtime routing overview](multiscale.md#follow-changing-domains-within-a-level) · [Model execution and fitting](libtorch.md)

TRECH analyzes the feature distribution of a population, measures candidate subdivisions, and
can fit separate response models to recurring populations. The live detector is an opt-in
diagnostic. The specialist trainer freezes membership and support at fit time, chooses experts
using whole selection runs, and measures the frozen checkpoint on whole test runs. Runtime
dispatch uses the module's frozen decision rules and the current inputs.

## Live subdivision and lineage

The projected-gap detector checks feature axes, LibTorch principal components and pairwise
diagonals. The density detector uses a symmetric local distance graph when components overlap
in projection. It recovered both rings in a concentric-ring regression. In the lava lamp,
per-axis standardization stretched the geometry and failed to recover the known initial droplets.
The lamp now uses a shared spatial scale for its x, y and z coordinates.

| Lamp run | Frames | Parcel assignments | Frames with a subdivision | Initial four droplets | Group count agreed with separate spatial count |
| --- | ---: | ---: | ---: | --- | ---: |
| Nominal 600 s | 121 | 29,040 | 109 | Recovered | 82 / 121 |
| 310 K heater, 60 s | 13 | 3,120 | 6 | Recovered | 12 / 13 |
| High precision, 60 s | 13 | 6,240 | 8 | Recovered | 11 / 13 |

NumPy reproduced all 38,400 assignments and every lineage record. Each pair of runs produced
byte-identical ordinary hook output. The 13 refined-frame diagnostic records also matched
between Debug and Release. The nominal lamp recorded 375 domain ID continuations,
20 groups with multiple predecessors and 18 predecessor IDs with multiple destinations. These
are topology diagnostics of a reduced thermofluid simulation. The initial droplets are an
authored check. The separate spatial count uses a fixed connection radius, so agreement
measures consistency between two definitions of connectedness.

Enable the graph with `--param detect_domains=true --param 'domain_method="density"'`.
The [hook contract](../engine/scenario_hooks.md#ctxdetectdomains) describes its limits, and
[the emit schema](../engine/output_schema.md#statistical-domain-discovery-emits) describes lineage.

## Online response-domain learning

`ctx.learnDomains` (engine `DomainLearner`) finds domains where **one response law stops
explaining a population**, not where the feature distribution has a gap. It needs the response
the scenario's own operator produced: for `ctx.evolve` operators these are the pre-bound rates
from `report_rates`. Every prediction is made before the call's rows are learned and is graded
against a pooled single-domain law fed the same rows. The [hook contract](../engine/scenario_hooks.md)
describes the mechanism; the [emit schema](../engine/output_schema.md#response-domain-learning-emits)
describes the records.

### Unit-level evidence

`trech_domain_learner` checks behaviour on synthetic laws where the truth is known:

| Situation | Result |
| --- | --- |
| Three affine regimes on a uniform square (no feature gap) | 3 domains, membership purity 1.000, prequential RMSE 0.0034 vs pooled 0.94 |
| Frozen replay on 300 new rows | RMSE 0.0039, 0 rows off by more than 0.1; identical with or without targets |
| One quadratic law with noise | stays 1 domain |
| Every regime switches to one law at call 25 | merges fire, prequential RMSE recovers to 8 × 10⁻⁴ |
| Steady coefficient drift, with vs without the tendency predictor | RMSE 0.201 → 0.163 (−19%) on identical data |
| Curved law, one domain, online LibTorch residual network | selected; RMSE 0.0052 vs 0.50 for the affine pooled law |
| Two 3,000-row blobs, block-wise density discovery | two groups, 9 rim rows residual |

The NumPy twin ([`domain_learner.py`](../../tools/torch/trech_torch/domain_learner.py)) reproduces
routing and predictions of a 12-domain state with residual networks on 400 rows (229 extrapolated)
to 6.7 × 10⁻¹⁶ (`trech_domain_learner_numpy`).

### What live scenarios exposed and fixed

- **Clamped targets.** Learning `(after − before)/dt` of a bounded state taught the clamp. Cold
  batch cells have a negative melt rate bounded at zero, so the learned law had no restoring term.
  Deployed at 1560 K it melted cold cells in closed loop: per-step shadow RMSE 16 K and 0.84 melt
  fraction, with no glass formed, although engine and NumPy agreed to 7 × 10⁻¹⁶. `ctx.evolve`
  `report_rates` now exposes the operator's rates, and the furnace learns those.
- **Frozen grading leaked.** A frozen learner given targets still updated its predictor choice
  and bias trends. The lamp's held-out parity check failed (0.83 relative). Frozen learners now
  grade without changing anything that drives a prediction.
- **Extrapolation.** Young domains fitted on narrow ranges extrapolated badly (one lamp call at
  754σ). Linear extrapolation is bounded to two spans, curvature to the envelope and outputs to the
  observed range; extrapolated rows start on the pooled law and leave it only with strong evidence;
  rows far outside an envelope return to the pooled law.
- **Joint extrapolation.** At held-out 1560 K a catch-all domain held glass cells inside its
  per-feature box but in a contact-versus-cell-temperature region no training run visited; its
  quadratic law, exact in-sample (RMSE 5 × 10⁻⁵ K/s), was off by about 0.5 K/s there. Domains now
  carry farthest-point support centres; leaving the joint support counts as extrapolation and
  remote rows fall back to the pooled law. Residual networks may move a law by at most three of
  its residual standard deviations, and offline specialists are refused for laws that are
  already exact (one had been accepted for a 4 × 10⁻¹¹ → 3 × 10⁻¹¹ holdout change).
- **Context.** The lamp's frame-scale law depends on the heater temperature, a run constant. Without
  it the frozen domains could not condition on the operating point; it is now a feature. Within a
  domain it is constant, so remoteness is measured against the pooled law's scale.
- **Numerical residue.** Splits once chased ridge bias in near-collinear quadratic bases. A split
  must now remove at least 10⁻⁶ of the target variance as well as 5% of the cross-validated error.
- **Cost.** Refitting every domain every call made the 6,000-call efflux run take over 30 minutes.
  Refits now follow buffer turnover, and residual networks train when an eighth of the buffer is
  new. A cold furnace learn run fell from 150 s to 34 s.
- **Warm-start serialisation.** The binding converted `options` to JSON on every call, so a
  warm-started learner re-serialised its whole stored state (35 MB with reservoir rows for
  efflux) every call. The second efflux training run spent three hours in QuickJS
  `JSON.stringify`. Options are now read only when the learner is created; later calls check
  the type only.

### Glass furnace, cold start

<img src="../../studio/previews/glass_from_sand.gif" width="360" alt="Recorded furnace batch, melt and glass surfaces">

One default run at 1750 K (`learn_domains=learn`, 600 learner calls over 216 cells). The host
budget gave a quadratic basis, up to 24 domains of 3,755 reservoir rows and 32-wide residual
networks. The furnace output is byte-identical to the declared run, and the learner took 23 s of
the 32 s run. After the first tenth of calls, the prequential RMSE was 0.0021 per second for the
melt rate (pooled 0.0075, −72%) and 0.0126 K/s for the heating rate (pooled 0.0268, −53%). Over
the whole run, including the start-up while every domain is young, the gains are 50% and 3%. The
17 learned domains agree with the furnace's three material classes, which the learner never
reads: purity 0.995, adjusted Rand index 0.82. The ±1.96σ prediction interval covered 99.4% of
graded rows: conservative, not calibrated.

**The chemistry operator's odds (2026-12-09).** The same `learn` run now trains a second, cold
learner on the furnace chemistry. Its targets are the probabilities that each reaction channel
(soda calcination, lime calcination, glass fusion) fires in a cell this sub-step, the odds the
engine drew with, which `ctx.react` returns with `report_hazards: true`. Its features are the
cell's temperature, melt fraction and glass silica fraction before the draw, and the run's
inferred calcination and fusion onsets. Formed glass has no chemistry, so its cells are routed but
never graded. Over the run's 98,161 graded rows, after the first tenth of calls, the prequential
RMSE was 49–59% below the pooled single law. In probability per sub-step:

| Channel | Learned domains | Pooled law | Gain |
| --- | --- | --- | --- |
| soda calcination | 0.0134 | 0.0187 | 59% |
| lime calcination | 0.0100 | 0.0140 | 59% |
| glass fusion | 0.0022 | 0.0037 | 49% |

(the table gives whole-run RMSE; the gain column is the steady-state one). The 44 domains split
finer than the three material classes, which they never read: purity 0.97, adjusted Rand index
0.55. The furnace state stays byte-identical to the declared run; the learner added about 9 s.
The suite's `glass_domain_learning_unlabelled` case requires a gain of at least 30% per channel
and purity of at least 0.9. These odds are learned only; driving the draw from the frozen learner
is the next step ([inference roadmap](../../AGENTS/engine/inference/ROADMAP.md#priority-queue)).

**Deploying the chemistry odds (2026-12-10).** A frozen chemistry learner now drives the draws.
It was learned in five warm-started `learn` runs at 1500, 1600, 1700, 1750 and 1880 K (16 domains
over 3,000 calls), published as
[`data/glass_furnace_domain_learner/chemistry.json`](../../data/glass_furnace_domain_learner/chemistry.json)
by `tools/torch/build_furnace_chemistry_learner.py`, and deployed at the held-out 1820 K with
`learn_domains=deploy` and `chemistry_learner_model`. Each sub-step the learner predicts every
cell's odds and `ctx.react` draws with them through its new `odds` input. The engine still owns the
seeded draw, availability and conservation. The learner's trust gate (`withhold_extrapolated`)
publishes `null` for a cell it would extrapolate on, and that cell stays with the declared
operator. The same call returns the operator's own odds (`operatorHazards`), so the shadow costs
no second call. Thermal state and conduction stay declared.

The paired runs share a seed, so wherever the two laws give equal odds they draw identically. At
1820 K the learner drove 99.8% of the cell-steps the operator claims. Its per-step odds error was
small: RMSE 4.2 × 10⁻⁴ (soda calcination), 3.1 × 10⁻⁴ (lime) and 1.8 × 10⁻⁵ (fusion), almost all
in the first third of the run, with a worst single step of 0.059. Over the 150 output ticks the
glass units never left the declared run's by more than 0.31% of the final yield (tick 32), and the
released CO₂ by more than 0.21%. Every end-state observable matched exactly: 648 glass units,
first glass at the same tick. The suite case `glass_chemistry_learner_deploy_held_out_1820k`
passes 17/17. Its gates are every operator tolerance, a per-tick trajectory band, 90% driven, and
an odds RMSE per channel. The band was 5% at first and is 1% since the negative controls below.
The odds gates were half the pooled law's RMSE until 2026-12-21; they are now the committed
learner's own error, explained [below](#odds-gates-from-the-learners-own-error).

Read this result for what it shows. Each trained chemistry operator is one affine layer of
temperature and the inferred onsets, clamped to [0, 1], so a ridge domain can reproduce its odds
exactly. A learner trained at 1500 K alone does so at 1820 K to 10⁻⁹, and its deployed run is
identical to the declared one. The deploy therefore validates the pathway: driven odds, the trust
gate, the same-call shadow and the per-tick comparison. It does not test the learner on a hard
law, and that run could not make any gate fail. The five-run learner is less exact
than the one-run learner because it chose residual networks in three domains for an affine
target. Both points are queued in the
[inference roadmap](../../AGENTS/engine/inference/ROADMAP.md#priority-queue).

**Negative controls: do the gates reject a wrong law? (2026-12-14)** A gate that no wrong law can
fail proves nothing, so the deploy was repeated with deliberately wrong learners.
`python -m trech_torch.domain_learner scale --factor f` copies the committed learner and multiplies
every law's predictions by `f`. Each law predicts `s · y_scale + y_mean` from a standardized output
`s`, so scaling `y_mean`, `y_scale` and `residual_std` scales every prediction exactly. The copy
keeps the same domains, support and clamp. The trust gate therefore drives it on exactly the same
cell-steps as the original (99.8%): a scaled law is the simplest wrong law that the trust gate
cannot see. At 1820 K, same seed, against the declared run:

| Odds factor | Odds RMSE soda / lime / fusion | Per-tick glass gap (max) | Per-tick CO₂ gap (max) | End-state gates failed | Deploy case |
| --- | --- | --- | --- | --- | --- |
| 1 (committed) | 0.0004 / 0.0003 / 0.00002 | 0.31% | 0.21% | none | pass |
| 0.8 | 0.047 / 0.035 / 0.0058 | 8.5% | 3.4% | first glass tick (+4) | fail |
| 0.9 | 0.023 / 0.017 / 0.0027 | 4.3% | 2.8% | none | fail |
| 0.95 | 0.012 / 0.0087 / 0.0013 | 3.5% | 1.1% | first glass tick, minimum fusion temperature | fail |
| 1.05 | 0.0093 / 0.0070 / 0.00009 | 2.0% | 0.73% | none | fail |
| 1.1 | 0.019 / 0.014 / 0.0001 | 2.5% | 2.1% | minimum fusion temperature | fail |
| 1.25 | 0.046 / 0.035 / 0.0001 | 2.8% | 3.6% | minimum fusion temperature | fail |

The paired shadow is the strong gate. Its soda-calcination limit (0.009) rejects every control
from ±5%, because the odds RMSE grows as |f − 1| times the odds' own size. The fusion odds barely
move above `f = 1`, because they sit at the clamp of 1. The end-state observables are weak. At
1820 K the charge reacts completely whatever the rate, so even 25% too-fast chemistry ends with the
same 648 glass units and the same CO₂. Only the timing differs, and a timing-sensitive tolerance
(first glass tick, minimum fusion temperature) catches it only now and then. The 5% per-tick band
passed every control except 0.8. It is now 1%, three times the committed learner's 0.31% and
below every control's glass gap (2.0% or more). So the trajectory independently rejects every
control from ±5%, and the committed learner still passes 16/16.

The suite case `glass_chemistry_learner_deploy_negative_control_1820k` keeps this measured. It
writes ×0.9 and ×1.1 copies of the committed learner into their run directories, deploys each at
1820 K, and passes (9/9) when:

* each copy is recorded as a scaled control;
* each is driven on the same cell-steps as the committed learner (within 0.1%);
* each is rejected both by an odds-RMSE gate and by the per-tick glass band;
* the committed learner passes every gate.

This shows the gates' power against a rate error only, so a second control follows.

**A learner taught by the wrong family (2026-12-16).** A *fit error* is what a learner gets wrong
because its teacher is not the system it is deployed on. It has whatever shape the difference
has, unlike a scaled copy, which is wrong by the same factor everywhere. The furnace has a
natural wrong teacher: the hand-authored reference chemistry maps (`physics_source=reference`).
The deployed `operator` family was distilled from them, so the two differ by that distillation's
fit error. `build_furnace_chemistry_learner.py --physics-source reference` builds a learner
exactly like the committed one, five warm-started runs at 1500–1880 K, but taught by the
reference maps:
[`chemistry_wrong_teacher.json`](../../data/glass_furnace_domain_learner/chemistry_wrong_teacher.json)
(15 domains; its provenance says `negative_control: true, teacher: "reference"`). Deployed at
1820 K against the operator family, same seed:

| Learner | Odds RMSE soda / lime / fusion | Ratio to the committed learner | Per-tick glass gap (max) | Per-tick CO₂ gap (max) | Gates failed |
| --- | --- | --- | --- | --- | --- |
| Committed (operator teacher) | 0.00042 / 0.00031 / 0.000018 | 1 | 0.31% | 0.21% | none |
| Wrong teacher (reference maps) | 0.00022 / 0.00016 / 0.000061 | 0.52 / 0.52 / 3.4 | 2.2% | 0.56% | per-tick glass band only |

It is driven on the same cell-steps (99.83% against 99.81%), and its end state matches the
declared run. Its error sits in the fusion channel, three times the committed learner's. Its soda
and lime odds are, if anything, closer to the operator's than the committed learner's. Only the
per-tick glass band rejects it. The odds-RMSE gates do not: they are set at half the pooled law's
RMSE (soda 0.009, fusion 0.0018), which is 30–40 times either learner's error, so they see a 5%
rate error in the soda channel but not a fit error of this size in the fusion channel. Gates set
from the committed learner's own error do not see it either, as the next section shows.

The suite case `glass_chemistry_learner_deploy_wrong_teacher_1820k` keeps this measured. It
deploys the committed control and passes (5/5) when:

* the state records the reference maps as its teacher;
* it is driven on the same cell-steps as the committed learner (within 0.1%);
* its shadow odds RMSE is at least twice the committed learner's in some channel;
* the per-tick glass band rejects it;
* since 2026-12-23, a [signed odds gate](#signed-odds-gates-finding-a-systematic-error) rejects it;
* the committed learner passes every gate.

Whether the RMSE gates reject it is reported, not required. One limit remains: the committed
learner fits its own teacher almost exactly, because the trained chemistry operators are clamped
affine maps its ridge domains can represent. A teacher it cannot represent exactly is still queued.

### Odds gates from the learner's own error

A gate should come from the thing being graded, not from the runs it grades. Since 2026-12-21
each odds gate is the committed learner's **own error**: its prequential (predict, then learn)
RMSE per channel over the steady part of its final training run at 1880 K, after its domains
had settled. The builder records it in `chemistry.build_record.json` as `own_error`, and
`build_furnace_chemistry_learner.py --annotate` added it to the committed record from that run,
after checking that the run is the one the state was built from (same SHA-256). The deploy case
reads the gates from the record and fails if the record no longer matches the committed state.

| Channel | Old gate (half pooled RMSE) | New gate (own error) | Committed learner at 1820 K | Wrong teacher at 1820 K |
| --- | ---: | ---: | ---: | ---: |
| Soda calcination | 0.009 | 0.00119 | 0.00042 | 0.00022 |
| Lime calcination | 0.007 | 0.00090 | 0.00031 | 0.00016 |
| Glass fusion | 0.0018 | 0.00016 | 0.000018 | 0.000061 |

The new gates are 8–11 times tighter. Scaled copies of the learner (every law's odds times a
factor) show what that buys:

| Factor | Soda odds RMSE | Odds gates failed (old / new) | Per-tick glass gap |
| --- | ---: | --- | ---: |
| ×0.99 | 0.0023 | none / all three | 2.2% |
| ×0.995 | 0.0013 | none / soda, lime | 2.0% |
| ×1.005 | 0.0010 | none / none | 1.1% |
| ×1.01 | 0.0019 | none / soda, lime | 1.7% |

The old gates first rejected a soda rate error of 5%. The new ones reject 0.5% below and 1% above.
The per-tick glass band (1%) rejects all four as well. The ×0.9 and ×1.1 controls fail the same
gates as before.

**The wrong teacher still passes every odds gate.** Its fusion error, 6.1 × 10⁻⁵, is three times
the committed learner's at 1820 K but under the committed learner's own training error at 1880 K,
1.6 × 10⁻⁴. The learner simply predicts the held-out temperature better than its last training
run. So no RMSE gate set from training error can see a fit error this small. The per-tick glass
band catches it because the bias compounds along the 150 ticks. The next section adds a gate that
looks for the bias itself.

### Signed odds gates: finding a systematic error

An RMSE cannot tell scatter from bias. Errors of +1 and −1 have the same RMSE as two errors of
+1, but only the second pair moves the product. Since 2026-12-23 the deploy case also grades the
**mean signed odds error**: the learner's odds minus the operator's, averaged over every cell and
step of the run. Scatter cancels in it, a bias does not.

The mean needs an uncertainty. The furnace repeats almost the same cells from step to step, so
counting every row as independent evidence would make it look far too certain. The run is cut into 20
contiguous batches and the standard error comes from the spread between them
(`TRECH_DOMAIN_LEARNING.signedError`; for any learner, not only this one). Each channel then has
two gates:

* **Training limit.** The mean may not exceed what the learner showed in its own final training
  run: its absolute mean there plus three standard errors (soda 1.0 × 10⁻⁴, lime 7.6 × 10⁻⁵, fusion
  5.3 × 10⁻⁶, from `own_error.steady_signed_error` in the build record).
* **Not systematic.** The mean may not lie more than three of its own standard errors from zero.
  A drift worth less than one expected reaction over the whole run is allowed, because an
  integer count cannot show it.

| Learner at 1820 K | Soda mean error | Standard errors from zero | Share of the training limit | Gates failed |
| --- | ---: | ---: | ---: | --- |
| Committed | −4.0 × 10⁻⁶ | 1.2 | 0.04 | none |
| Wrong teacher | −8.8 × 10⁻⁵ | 6.5 | 0.87 | not systematic (soda, lime) |
| Scaled ×0.998 | −2.5 × 10⁻⁴ | 17.5 | 2.5 | both signed gates |
| Scaled ×1.002 | +1.8 × 10⁻⁴ | 9.5 | 1.8 | both signed gates |

Every row passes all the RMSE gates. A rate error of 0.2 % is now visible, where the RMSE gates
start at 0.5–1 %, and the wrong teacher is rejected by an odds gate for the first time.

**How these gates were chosen.** The training limit was fixed before any signed error was read,
and it does not catch the wrong teacher at 1820 K. The second gate was added after seeing that,
so 1820 K cannot count as a test of it. Both learners were then run at five temperatures that
neither the learners nor the gates had seen. The allowance for less than one reaction was added
last and changes none of these results:

| Temperature | Committed learner | Wrong teacher |
| --- | --- | --- |
| 1550 K | passes | rejected (training limit, fusion) |
| 1650 K | passes | rejected (both, fusion) |
| 1725 K | passes | **passes** |
| 1790 K | passes | **passes** |
| 1850 K | **rejected** (both, fusion) | rejected (both, fusion) |

Two things follow:

* **The gates miss errors that cancel.** The mean covers a whole run. The wrong teacher's error
  changes sign with temperature, and at 1725 and 1790 K the parts cancel. A signed mean per
  context, for example per learned domain, would not cancel this way.
* **The committed learner has a real bias at 1850 K.** Its fusion odds are low late in the run, by
  2.2 expected reactions out of 641 (4.6 standard errors, 4.3 times the training limit). Every
  RMSE gate and the per-tick glass band pass it (glass gap 0.15 %). The comparison is with the
  operator's odds for the same cells, so this is an error of the learner and not chance.

Both open points are in the [inference roadmap](../../AGENTS/engine/inference/ROADMAP.md#priority-queue).

### Glass furnace campaign: learn, freeze, deploy at held-out temperatures

[`study_domain_learning.py`](../../tools/torch/study_domain_learning.py) ran five whole training runs
(1500, 1600, 1700, 1750 and 1880 K). Each warm-starts from the previous state and its reservoir
rows. Each run took about 25 s of learner time. Steady-state prequential RMSE against the pooled
law fed the same rows:

| Training run | Melt rate (1/s), domains / pooled | Heating rate (K/s), domains / pooled | ARI vs unread classes |
| --- | ---: | ---: | ---: |
| 1500 K (cold start) | 0.00151 / 0.00455 | 0.00955 / 0.0230 | 0.77 |
| 1600 K | 0.00072 / 0.00499 | 0.00308 / 0.0179 | 0.96 |
| 1700 K | 0.00257 / 0.00782 | 0.00893 / 0.0290 | 0.91 |
| 1750 K | 0.00293 / 0.00762 | 0.0107 / 0.0292 | 0.90 |
| 1880 K | 0.00423 / 0.0101 | 0.00934 / 0.0366 | 0.30 |

The one-pass frozen state had 15 domains and 44 lineage entries (superseded 2026-11-20; see the two-pass rebuild below). Capacity-sized offline residual networks
(width 64, 3,617 epochs) were refused for every domain: each law was already exact to 10⁻⁶ of its
target variance, or too small. The state is committed as
[`data/glass_furnace_domain_learner/thermal.json`](../../data/glass_furnace_domain_learner/thermal.json)
with its [build record](../../data/glass_furnace_domain_learner/thermal.build_record.json).

Two operating points were never used for learning. `evaluate` grades the frozen learner on the
declared trajectory. `deploy` lets it drive the thermal update in place of the three per-material
operators, while the declared operator runs on a copy as a shadow.

| Held-out | Evaluate RMSE melt / heating (pooled) | Deploy shadow RMSE per step | Glass units | Other created-product observables | Mean / max temperature gap |
| --- | --- | ---: | ---: | --- | ---: |
| 1560 K | 0.00291 / 0.0217 (0.00404 / 0.0262) | 0.31 K | 324 / 324 | cells, first tick, CO₂, carbonates identical; min fusion +4.6 K | +1.1 K / +1.9 K |
| 1820 K | 0.00633 / 0.0411 (0.00754 / 0.0400) | 0.96 K | 648 / 648 | cells, first tick identical; CO₂ 1.0%, carbonates 1.9% | −15.1 K / −7.1 K |

**Two-pass rebuild (2026-11-20, the committed state).** The one-pass learner above deployed
its melt-fraction rate on every cell, including glass, whose operator rates temperature only.
Once deploy drove a field only where the replaced operator rates it, its 1820 K run ended 16 K
warmer than the operators. Most of the bias, about +2 K per step on glass, came from a domain
that mixed batch and glass rows. Its earlier 1820 K result had passed only because the bad glass
melt rates offset it. The campaign was rerun with `--passes 2` over the same five training points
and the same pinned budget: 20 domains and 48 lineage entries, with no specialist accepted. Its
second-pass steady gains over the pooled law are 0.88–0.98 (melt) and 0.83–0.98 (heating).

| Held-out | Evaluate RMSE melt / heating (pooled) | Deploy shadow RMSE per step | Glass units | Other created-product observables | Mean / max temperature gap |
| --- | --- | ---: | ---: | --- | ---: |
| 1560 K | 0.00357 / 0.0231 (0.0053 / 0.0269) | 0.30 K | 324 / 324 | cells, CO₂, carbonates identical; first glass 6 ticks early (27 vs 33); min fusion +4.8 K | +0.16 K / +0.26 K |
| 1820 K | 0.00966 / 0.0356 (0.0111 / 0.0420) | 0.56 K | 648 / 648 | cells, first tick identical; CO₂ 0.07%, carbonates 0.14%; min fusion +1.9 K | +2.3 K / +3.7 K |

At 1820 K `glass_domain_learner_deploy_held_out_1820k` passes 10/10 in both groupings. At
1560 K the first glass now forms 6 ticks early, beyond the 3-tick operator tolerance, which no
suite case grades (queued). Build: `build/domain_learning/furnace_campaign_p2`, published with
`tools/torch/publish_domain_learner.py`. The record carries `passes: 2`.

The one-pass results follow. All furnace checks passed in both deployed runs. Engine and NumPy agree on 9,600 deployed rows to
2.2 × 10⁻¹⁶. The product observables meet the scenario's operator tolerances. The temperature
tolerances (2 K mean, 1 K maximum) were set for a distilled family accurate to 10⁻⁶. At 1560 K the
mean gap meets them and the maximum (1.9 K) does not; at 1820 K both exceed them. At 1820 K the steady heating-rate error is 23% worse than the pooled
law, although the closed-loop product is unchanged. The ±1.96σ intervals covered 86% (1560 K)
and 70% (1820 K) of held-out rows: the learner's uncertainty is not calibrated under transfer.
Validation cases `glass_domain_learning_unlabelled` and `glass_domain_learner_deploy_held_out_1820k`
gate what holds and report the temperature gaps.

### Lava lamp campaign

<img src="../../studio/previews/lava_lamp.gif" width="360" alt="Recorded wax parcel motion in the lava lamp">

Frame-scale (meso) response of the wax parcels: heating rate and mean vertical velocity over one
5 s output interval. The heater temperature enters as run context. The three training heaters
were 325, 333.15 and 345 K, each a 600 s run. The step laws are authored and parcels interact,
so the response is noisy. Steady-state training gains against the pooled law ranged from −77% to
+10% for heating and from −19% to +20% for velocity. No offline specialist was accepted.

| Held-out heater | Heating (K/s), domains / pooled | Mean vertical velocity (mm/s), domains / pooled | Parity |
| --- | ---: | ---: | ---: |
| 318 K (below the training range) | 0.00868 / 0.00868 | 0.121 / 0.121 | 2.2 × 10⁻¹⁶ |
| 340 K (inside) | 0.0176 / 0.0224 | 0.275 / 0.244 | 1.2 × 10⁻¹⁵ |

At 318 K every parcel is remote from every domain's support, so the frozen learner defers entirely
to the pooled law. Before the joint-support rule, the same campaign was 11× worse than pooled
there. Inside the range, heating improves by 21% while vertical velocity worsens by 13%.
The lamp is a weak case for frozen domain laws.

**Rebuilt and deployed in closed loop (2026-11-28).** The campaign was rerun on the current engine
(same heaters, no PyTorch specialists) and published as
`data/lava_lamp_domain_learner/parcels.json`, with its build record beside it. Open-loop results
at the held-out heaters are close to the earlier ones: heating 0.00915 / 0.00833 K/s and vertical
velocity 0.137 / 0.142 mm/s at 318 K (domains / pooled), 0.0186 / 0.0226 K/s and
0.258 / 0.239 mm/s at 340 K.

With `learn_domains=deploy`, the frozen learner *drives* the lamp. Every 5 s output frame, the
authored step laws first advance the deployed state; their result is the **shadow**. The learner
then sets each parcel's temperature, height and vertical velocity from its predicted heating rate
and mean vertical velocity. Horizontal motion, the carrier column and phase relaxation stay
authored. The tolerances on the frame observers were fixed before the first run
([`lamp_observers.py`](../../tools/validation/trech_validation/lamp_observers.py)).

| Heater (600 s) | Shadow RMSE per frame, T / height | T RMSE by third (K) | Final mean wax T, authored → deploy | Time-mean height, authored → deploy | Observers within tolerance |
| --- | --- | --- | --- | --- | ---: |
| 318 K (all rows remote) | 6.59 K / 10.5 mm | 0.27 / 4.76 / 10.4 | 307.6 → 395.3 K | 36.5 → 31.1 mm | 2/6 |
| 340 K (inside) | 10.4 K / 11.2 mm | 1.23 / 6.84 / 16.6 | 309.1 → 407.3 K | 100.1 → 68.9 mm | 0/6 |

**The deployed lamp runs away.** The wax ends 67 K above the 340 K heater, and the error grows
13× from the first to the last third. As interval rates, the 340 K gaps are 2.08 K/s and
2.24 mm/s, about 90× and 9× the pooled law's open-loop error. The learned temperatures also add
heat the carrier never gave up: 40.5 K carrier-equivalent at 340 K (22.5 K at 318 K). The
failure is not a routing problem. At 318 K every row defers to the pooled law, and the run still
runs away. The engine keeps each prediction inside the response range it observed, but every
observed heating rate is positive. A frozen law that keeps predicting heating from a state
outside its training hull has no term that pulls the wax back to the carrier temperature, so
each frame's small error is integrated by the next. At 340 K, 12,889 of the 28,800
parcel-frames were extrapolating. The engine and its NumPy twin agree on 576 deployed sample
rows to 5.6 × 10⁻¹⁶, so the predictions are the learner's own.

So the open-loop gains do not survive a free closed loop for the lamp.

**Trust-gated deploy (2026-11-28, the default).** The engine can now withhold its learner's
predictions on every row the learner itself flags as extrapolating (`withhold_extrapolated`). The
lamp's deploy uses that by default (`deploy_trust_gate`): such a parcel keeps the shadow law's
response for that frame and is counted as *handed back*. The learner then only drives states
inside its own support, and the error stops feeding on itself:

| Heater (600 s, gated) | Learner share | Shadow RMSE per frame, T / height | T RMSE by third (K) | Final mean wax T, authored → deploy | Time-mean T gap | Observers within tolerance |
| --- | ---: | --- | --- | --- | ---: | ---: |
| 340 K | 85.4% | 0.51 K / 2.97 mm | 0.566 / 0.365 / 0.568 | 309.1 → 307.3 K | 0.55 K | 5/6 |
| 318 K | 0% | — | — | 307.6 → 307.6 K | 0 | 6/6 |

At 340 K the gate hands back 4,207 of the 28,800 parcel-frames, about half of them in the
first third, when the wax first warms. The carrier-heat imbalance falls from 40.5 K to −0.65 K.
At 318 K every row is remote, so every parcel is handed back and the run is the authored one;
it says nothing about the learner. The gated lamp still fails its gate, 19/23. Over the
parcel-frames it drives, the learner's per-frame gap is 0.10 K/s and 0.59 mm/s, about 4.5× and
2.5× the pooled law's open-loop error. The temperature gap by third is flat rather than falling
(0.566 → 0.568 K). The molten-fraction range differs by 0.116 against a 0.10 tolerance.

The suite case `lava_lamp_domain_learner_deploy_closed_loop` pairs `out_lava_lamp_learned_deploy_340`
(gated, the default) with the authored `out_lava_lamp_heater_340`. Ungated it scored 11/21. Gated
it scores 19/23: two gate checks replace "every parcel-frame predicted" (every parcel-frame
driven or handed back; learner share ≥ 0.5, fixed before the gated run). All nine thermal and
vertical-motion scenario checks pass in both. `--param deploy_trust_gate=false` reproduces the
runaway. Reproduce the gated run:

```bash
trech run examples/scenarios/lava_lamp/lava_lamp.js --param heater_temperature_k=340 \
  --param learn_domains='"deploy"' \
  --param domain_learner_model='"data/lava_lamp_domain_learner/parcels.json"' \
  --output build/out_lava_lamp_learned_deploy_340
```

### Membrane efflux campaign

<img src="../../studio/previews/testscenario_efflux.gif" width="360" alt="Membrane efflux comparison showing particles inside and outside a spherical cell">

This learner covers the particle transport operator, the micro-scale step of `testscenario_efflux`
with `physics_source="operator"`. It has 13 features: position, radius, velocity, mass, the
permeant and cleared flags, and the stochastic kick. It has six targets: the three
position-rate components before bounds (`report_rates`) and the three post-step velocity
components. The operating point is the run seed. Seeds 101 and 102 trained the learner with a
reservoir warm start; each was a 6,000-call run. Seed 201 was held out. The host budget probed
321 GFLOP/s on 8 threads, giving 24 domains, 5,023 buffer rows per domain, a linear basis, and
64-wide specialists trained for 3,585 epochs.

| Run | Position-rate gain vs pooled (x / y / z) | Velocity gain vs pooled (x / y / z) |
| --- | --- | --- |
| train 101, cold (steady) | 66% / 63% / 65% | 83% / 84% / 82% |
| train 102, warm (steady) | 71% / 72% / 73% | 86% / 87% / 85% |
| held-out 201, frozen domains (steady) | 77% / 75% / 73% | 87% / 88% / 85% |
| held-out 201, frozen + specialists (steady) | 78% / 76% / 74% | 89% / 91% / 88% |

Over all 6,000 held-out calls, the routed RMSE of `d_x_dt` was 0.0141 against the pooled law's
0.0655. For `set_rvx` it was 0.00218 against 0.0163. NumPy replay matched the engine to
4.4 × 10⁻¹⁶, or 6.4 × 10⁻¹⁶ with specialists. The PyTorch specialists were accepted for 23 of
24 domains on the temporal holdout; for example, domain 9's holdout MSE fell from 2.4 × 10⁻⁴ to
2.1 × 10⁻⁶. They still add little over the ridge laws when graded online. The ±1.96σ intervals
covered 99.4–99.7% of held-out rows, so they are conservative here, unlike the furnace transfer.
The learner reached its 24-domain capacity.

The agreement with particle fate (permeant / retained / cleared) has purity 0.988 and ARI 0.13.
That agreement is not independent evidence, because the permeant and cleared flags are input
features. The low ARI shows that the transport response subdivides each fate class: there are
16 permeant-dominated domains, while retained particles split across eight. A single fate label
is too coarse for the transport law.

Before the warm-start fix, the seed-102 run did not finish in three hours. With the fix, the
training runs took 341 s and 268 s, and each held-out evaluation took 240 s. These are
prequential results on a declared trajectory.

**Closed loop (2026-11-22).** With `learn_domains=deploy` the frozen learner, published as
`data/efflux_domain_learner/transport.json`, *drives* the bath: each tick it predicts every
particle's new velocity and displacement, and the transport operator runs only on a copy, from
the same state and random kicks, as a shadow. Because the learner then moves particles to places
the operator never put them, errors could compound; the per-third RMSE shows whether they do.

| Seed (6,000 ticks) | Shadow RMSE velocity / position per tick (pooled law) | By third, position | Final waste inside, operator → deploy | Retained inside | Verdict |
| --- | --- | --- | ---: | --- | --- |
| default (held out) | 0.00225 / 0.0145 (0.0163 / ≥ 0.0361) | 0.0144 / 0.0179 / 0.0074 | 2 → 3 | 30 / 30 | 11/11 |
| 201 (held out) | 0.00225 / 0.0152 | 0.0166 / 0.0148 / 0.0119 | 4 → 4 | 29 (operator) / 30 | 10/11 |

The error does not grow over the run. The clearance half-life differs by 75 and 54 ticks
(tolerance 600). The waste-inside series of the two runs differ by up to 12 packets at the
default seed, because a membrane crossing draws from the hook RNG, so once a particle reaches the
membrane at a different tick the two runs follow different random draws. At seed 201 the failing
check is the operator's: the operator-driven run let one essential molecule cross. The deploy
run is 20× slower than the operator (237 s against 12 s). To reproduce:

```bash
trech run examples/scenarios/testscenario_efflux/testscenario_efflux.js \
  --param learn_domains='"deploy"' \
  --param domain_learner_model='"data/efflux_domain_learner/transport.json"' \
  --output build/out_efflux_learned_deploy
```

The suite case `efflux_domain_learner_deploy_closed_loop` grades that run against the default
operator run `out_efflux`.

**Campaign deploy pass (2026-11-28).** `study_domain_learning.py --scenario efflux` now runs the
deploy pass too. It grades against the scenario's clearance tolerances, and the deploy emits 32
sample rows every 500 ticks. At seed 201 the published learner reproduced the shadow RMSE above
(0.0152 / 0.00225) and the per-third positions 0.0166 / 0.0148 / 0.0119. Three of four clearance
observables are within tolerance (half-life gap 54 ticks). The miss is `retained_inside`
(29 → 30), the operator run's own failure. NumPy replay of 384 deployed rows agrees to
3.4 × 10⁻¹⁶.

## Training and deploying specialists

`trech-train-domain-specialists` accepts independent TRECH runs through `--fit`,
`--selection` and `--test`. Supply `--inputs`, `--outputs` and a subset of inputs
in `--routing-features`. Copy `response.pt` with its hash-bound `response.pt.io.json`
when deploying the checkpoint. It accepts named inputs in a `models[]` declaration and can
run through point prediction or a cascade. Support checks use the measured per-expert bounds
and nearest training-region distance. A query with no accepted expert uses the pooled response.
The manifest records decisions, training data hashes, and errors per whole test run and expert.

Pass `--width auto --epochs auto` to size the networks from the engine's measured compute budget
(`trech budget`); the manifest records the budget. On the 2026-11-18 host (8 threads, about
300 GFLOP/s LibTorch double matmul) the first heuristic chose width 64 with 1,200 epochs and
under-trained two of three targets. The corrected heuristic scales epochs with the square root
of throughput (3,554 epochs). The retrained specialists reached held-out RMSE 0.0075
(photoelectric), 0.0064 (Compton) and 0.0135 (Rayleigh) on 384 rows, below both the
pooled network of that fit (0.0280, 0.0128, 0.0333) and the earlier fixed-size study below.

The atomic experiment used four fit panels, two selection panels, and two final panels. Each
panel sampled Geant4 photon-interaction tables at interleaved energies for H, C, N and O.
The trainer selected one hydrogen network and one shared carbon/nitrogen/oxygen network.
Both improved all three held-out outputs within their own domain on both panels.

| Log cross section | Pooled RMSE | Routed RMSE | Reduction |
| --- | ---: | ---: | ---: |
| Photoelectric | 0.04832 | 0.02118 | 56% |
| Compton | 0.02134 | 0.01089 | 49% |
| Rayleigh | 0.04331 | 0.01397 | 68% |

The comparison covers 384 held-out rows. The study measures interpolation over the four
element identities and uses Geant4's interaction tables as targets. In a separate native query
panel, both LibTorch and Python TorchScript produced identical results. The native run evaluated
24 H and 72 C/N/O expert queries and eight pooled queries beyond the fit range. Strict mode
recorded zero evaluations. The accepted experts differ from the pooled prediction on 96 rows.

For a negative control, the furnace supplied whole 1500, 1600, 1700, 1750, 1880 and 1890 K
fit runs, 1760 and 1860 K selection runs, and 1560 and 1820 K held-out runs. The projected
groups provided insufficient independent specialist support. The pooled affine model served all
5,211 held-out rows at RMSE 3.88 × 10⁻⁷ K/s against the thermal teacher.

At 1820 K, an independent comparison exposed when declared chemistry crossed its material
boundary with a stale class. The scenario now classifies after the thermal call. All eight
reported observer quantities then matched automatic routing. A 1,728-cell run exposed a second
problem. Rounding each ingredient separately limited local silica conversion to 75%. Distributing
whole stoichiometric batches preserves the exact initial inventory, and the high-precision
declared run now passes 11 checks and forms 547 glass cells.

The earlier learned domains covered formed glass at converted silica 0.9 only. Some refined
cells reach 1.0 and cool below the old glass temperature range. The old routed high-precision
run left 300,826 such thermal evaluations uncovered. Harvesting immediately before each operator
call and refitting on the five balanced runs plus three new high-precision runs restored measured
support. Whole-run holdouts at 1710 K and 1810 K reproduced all five reduced teacher operators to
RMSE below 4 × 10⁻¹⁴ in their output units. Two additional paired live runs at 1750 K and 1820 K
matched all eight observer values. Automatic routing agreed on 16,588,788 of 16,588,800 cell
evaluations, with the 12 disagreements at the batch-to-melt boundary. The refined checkpoints
are an opt-in study result through `operator_checkpoints`.

To reproduce the refit, emit training rows in three `precision_profile=high` furnace runs at
1680, 1770 and 1870 K, add the five balanced harvests described above (without 1890 K), and hold
out high-precision runs at 1710 K and 1810 K. Run
[study_glass_refinement.py](../../tools/torch/study_glass_refinement.py) with those
`--fit` and `--test` directories and a new `--out` directory. The tool publishes all five
models and their manifests together after adding measured routing domains.

Reproduce the table study from the repository root:

```bash
build/render-venv/bin/python tools/torch/study_atomic_domains.py \
  --binary build/dev/trech --out build/atomic_domain_study
```

## Particle-to-observer experiment

<img src="../../studio/previews/particle_observer_cascade.gif" width="360" alt="Recorded inference diagram for the particle-to-observer benchmark">

The photon study uses two learned chains on a bounded Geant4 reference. The existing
atomic and nano composition model supplies the dense observer. A separate `ctx.lift` branch
starts from trained atomic cross sections, groups atoms by elemental identity, evaluates a
nano set model for each group, and passes those group predictions into a meso set model.
The nano training labels come from fresh Geant4 element tables. Multiplication by areal density
accounts for units and material amount. Both meso models learn uncollided-photon and
deposited-energy fractions from independent Geant4 events. All predictions run before the
scenario starts transporting its photons.

The study exercises unit-density homogeneous CHNO composition proxies, 10–30 keV central
photons, and 0.25–9 mm centre-to-face paths. Fit, selection, calibration and final test use
disjoint composition inventories. Balanced blocks vary energy and path length continuously.
A separate coverage-targeted bank ranks feasible operating points by the frozen model's measured
coverage and adds separation within each material's requested experiments.

The study tools are [coverage sampling](../../tools/torch/study_particle_coverage.py),
[dense observer fitting](../../tools/torch/study_particle_observer.py),
[hierarchy fitting](../../tools/torch/study_particle_hierarchy.py), and
[native replay](../../tools/torch/replay_particle_study.py). The scenario takes explicit
`observer_model` and `lift_checkpoint` paths. For a hierarchy fitted with
`--atomic-model`, pass that same module through `lift_atomic_model`. One routed atomic query
per distinct element supplies the nano groups, and the meso set model consumes their predictions.
The native replay checks checkpoint digests, strict mode, group counts and Python parity. The existing
[observer contract](particle_observer.md) covers the default checkpoint.

### Final runs and validation

The balanced Geant4 campaign ran for 7,466 seconds and finished 17 blocks of 48 runs.
Each run transported 240,000 photons. The targeted, selection, calibration and final
test panels added 48, 40, 36 and 48 runs respectively. Together these panels transported
237.12 million photons. The fits used 1,056 conditions, including 192 additional grid
conditions at 24,576 photons per condition. The host used Geant4 11.4 patch 2, LibTorch
2.14.1, PyTorch 2.8.0 and NumPy 2.0.2.

The final test panel withheld the propylene glycol, alanine and heptane composition proxies
and their energy and geometry combinations. In each case the acceptance tolerance was the
larger of five Monte Carlo standard errors and 0.03 for uncollided fraction or 0.04 for
deposition fraction. Every model below passed 48/48 cases.

| Frozen path | Uncollided fraction RMSE | Deposited-energy fraction RMSE |
| --- | ---: | ---: |
| Committed dense observer | 0.005328 | 0.004845 |
| Fresh refit of original dense observer | 0.005143 | 0.004606 |
| TorchScript observer with cross section × areal density features | **0.001447** | **0.001975** |
| Recursive set models with the original atomic stage | 0.008035 | 0.007268 |
| Recursive set models with routed atomic specialists | 0.010277 | 0.008897 |

The selected TorchScript model reduced RMSE by 73% and 59% relative to the committed
observer. The coverage checks still flagged 29/48 per-feature gaps and 10/48 joint gaps,
down from 38/48 and 26/48. Fully supported queries rose from 3/48 to 12/48. The interval
fitted for nominal 90% coverage covered 43/48 uncollided and 40/48 deposition tests. The
hierarchies covered 27/48 uncollided tests and 35/48 (original atomic stage) or 29/48
(routed stage) deposition tests. These residual envelopes measure transfer across fixed
simulation panels. Broader calibration sampling remains open.

Each hierarchy evaluated all 144 nano groups and 48 meso groups. Nano R² across the three
interaction targets ranged from 0.99978 to 0.99991 with the original atomic stage and
0.99963 to 0.99987 with specialists. Native Debug and Release replay made 2,288 model
evaluations across the two paths, including 144 routed atomic evaluations. Strict replays
made zero. The dense model matched Python TorchScript exactly. The exported hierarchy
predictions agreed with NumPy within 8 × 10⁻¹⁶ in fraction units. The routed hierarchy
remains an experimental deployment path. Its higher end-to-end test error matters even
though the atomic specialists improved over their pooled neural baseline on the table task.

The balanced sweep indexed blocks 0–16. The targeted bank used block 0 with the 288-condition
pilot's manifest. Selection used blocks 0–4, calibration blocks 0–2 and testing blocks 0–3.
All used the same case generator and fixed seeds. To reproduce the final fit with the local
artifacts, supply the initial campaign's `split=train` rows plus the 17 `train_*.json` files
and `targeted_0000.json` to `--fit`. Supply the five selection files to `--selection`.
Use 28,000 epochs for the observer and 7,200 for each hierarchy. Run `--calibration`
on its own panel after freezing the model, followed by `--test` on the untouched cases.
Pass `--binary` to the hierarchy test to validate its nano groups with fresh table probes.
Pass the same atomic module to training, calibration, testing and native replay for the
routed variant.

These results cover bounded photon transport and the observed thermofluid and furnace
diagnostics. The study checkpoints remain opt-in. The inference roadmap tracks other observer
families, physical validation, uncovered composition ranges and calibration transfer.

### Regression checks

The full Debug scenario suite recorded 62 passes and three informational cases across 65
cases. The Release scenario rerun recorded 59 passes and three informational results.
The three slow MD/sloshing cases were covered by the full Debug run. The original photon
observer's 18-case panel also passed with the new TorchScript candidate, with fraction RMSE
0.001435 and 0.001971. The checked-out build holds the run-level JSONL, checkpoint manifests
and detailed grades in `build/multiscale_study_1118`.
