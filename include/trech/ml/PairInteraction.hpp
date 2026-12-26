#pragma once

#include <cstddef>
#include <functional>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

#include "trech/ml/DomainRouting.hpp"
#include "trech/ml/ScaleCascade.hpp"  // DimensionScale (shared band ordering)

namespace trech::ml {

class GenericSurrogate;

// ---------------------------------------------------------------------------
// Pair / neighbour inference: the engine-side INTERACTION operator.
//
// `StateEvolution` (`ctx.evolve`) answers "given THIS element's state, how does
// it change over dt?".  That covers a per-element rate law, but it cannot
// express the other large family of hand-written scenario physics: what one
// element does TO ANOTHER.  Every remaining authored solver in the tree is of
// that shape -- the LJ + Coulomb force loop in `trech_water_md.js`, the bonded
// growth/creep/failure network in `trech_foam_solver.js`, the PBF density and
// viscosity/cohesion neighbourhood sums in `glass_of_water_shaken.js`, the
// parcel cohesion/collision terms in `lava_lamp.js`.
//
// PairInteraction is the physics-agnostic mechanism that lets such a law be a
// *trained model the engine evaluates over pairs* instead.  The scenario
// declares:
//   * N elements with positions and named state fields that RECEIVE pair
//     contributions (velocity, heat, density, damage, ...),
//   * read-only per-element aux facts and a run-constant shared context,
//   * a neighbour cutoff and/or an explicit persistent pair list (bonds, which
//     are evaluated whether or not they are within the cutoff, because a
//     stretched bond is exactly the interesting case),
//   * optional per-pair state fields carried BY the pair (a bond's rest length,
//     its accumulated damage),
//   * a bounded dt,
// and the engine builds a deterministic neighbour list, evaluates the declared
// scale-tagged surrogates over every canonical `(a,b)` pair (a < b), and
// accumulates their outputs back onto the two members.
//
// What the engine owns (numerics and invariants, never material physics):
//   * the cell list and the canonical, implementation-independent pair order
//     (pairs are enumerated, then sorted by `(a,b)`, so the floating-point
//     accumulation order cannot change with a hash-map layout or a cell size),
//   * equal-and-opposite contributions (`a += v`, `b -= v` with the same
//     double), whose signs cancel before accumulation, integration and bounds,
//   * the caller's declared bounds, the single integration of accumulated rates
//     over dt, and honest accounting: `pairs x stages` inferences, with the
//     same per-stage training-domain trust profile every other inference path
//     reports.
//
// Naming convention (the whole domain interface -- no domain name enters C++).
// For an element field `f` and a pair field `p`, a stage output named:
//   * `d_f_dt`  -> a RATE contribution to both members, integrated once over dt
//                  as `f += (sum of contributions) * dt` and then clamped.
//   * `add_f`   -> a DIRECT increment contribution to both members (no dt): the
//                  neighbourhood-sum form (a density/coordination/overlap sum,
//                  where the caller pre-loads the field with its self term).
//   * `d_p_dt`  -> a rate on the PAIR's own state, integrated over dt.
//   * `set_p`   -> an assignment on the pair's own state, visible to
//                  higher-scale stages within the same call.
//   * `to_a_x` with `to_b_x` -> a MESSAGE to each member (2026-12-26): the
//                  engine sums the messages every member receives over all its
//                  pairs, and a later stage reads the two sums as `a_x`/`b_x`
//                  (message passing, below).
//   * anything else -> an INTERMEDIATE merged into the per-pair context for
//                  higher-scale stages, exactly like a cascade stage output.
//
// Message passing. A pair law reads its own two members, so what it returns is
// a sum of independent pair terms; a response that also depends on the members'
// OTHER neighbours needs those neighbours' facts. A stage may therefore send a
// message to each member, and any stage of the same or a higher band may read
// the per-member sums. The engine then runs the stages in passes: a pass visits
// every pair, and a stage runs only once every sum it reads is finished. Each
// further pass reaches one neighbour shell further out. The last stage usually
// writes an antisymmetric field, so the exchange stays equal and opposite
// however far its inputs looked. The order of the passes follows from who reads
// what, never from model names. Rules, all reported rather than guessed around:
//   * a member's sum needs a message from EVERY pair it takes part in; when some
//     pair could not send one (no model covers it, an input is missing) the
//     member's sum is not available and stages reading it skip that pair
//     (`messageSums[].elementsIncomplete`, `missingInputs`);
//   * a sum cannot be read by a stage of a lower band than one of its senders,
//     nor by a stage its senders depend on: that input counts as missing;
//   * a message needs both directions, and a name that is not already a declared
//     field or aux fact; otherwise it is an `unappliedFieldOutputs` entry.
// Calls whose stages send no message run in a single pass, exactly as before.
//
// Each member's own facts are read with the reserved `a_`/`b_` prefixes
// (`a_temperature_k`, `b_mass`); `lo_`/`hi_` give the smaller and larger of the
// two members' values (`lo_melt_fraction`), facts of the unordered pair that do
// not depend on which member the canonical order calls `a` (routing features
// of a law that serves a pair of materials in either order read them). The pair
// geometry is read through the reserved
// inputs `r`, `dx`/`dy`/`dz` and `ux`/`uy`/`uz` (b - a, and its unit vector)
// plus the reserved `dt`.
//
// Whether a field's contribution is equal-and-opposite (a force, a heat
// exchange: what a gains, b loses) or shared (a density sum: both gain) is the
// CALLER's declared invariant, exactly like the bounds -- the engine enforces
// it, it does not decide it.
//
// Deterministic: a pure function of the loaded weights, the numeric state,
// positions and dt.  Non-owning: the caller keeps each GenericSurrogate alive.
// Strict-mode gating and inference counting live at the JS boundary, like
// `ctx.predict` / `ctx.cascade` / `ctx.evolve` / `ctx.react`.
// ---------------------------------------------------------------------------

// How a pair's contribution to an element field is applied to the two members.
enum class PairSymmetry {
  // `a += v`, `b -= v`. The same double is added and subtracted, with rounding
  // in the resulting state and possible clipping by bounds. Forces/impulses,
  // heat and mass exchange.
  kAntisymmetric,
  // `a += v`, `b += v`.  A shared neighbourhood contribution: density,
  // coordination count, overlap, pair energy attributed to both members.
  kSymmetric
};

// One named per-element field that RECEIVES pair contributions, with the
// symmetry and bounds the caller declares as physical for it.
struct PairElementField {
  std::string name;
  PairSymmetry symmetry = PairSymmetry::kAntisymmetric;
  double minValue = -std::numeric_limits<double>::infinity();
  double maxValue = std::numeric_limits<double>::infinity();
  // Optional capacity (2026-12-16): the name of a per-element aux fact whose
  // product with this field is the quantity the pair exchanges (heat capacity
  // in J/K for a temperature, volume for a concentration). Contributions are
  // then accumulated in the exchanged quantity's units (a heat flow in W, a
  // molar flow) and each member's total is divided by its own capacity before
  // it is applied, so sum(capacity * field) is what the exchange keeps, not
  // sum(field). Antisymmetric fields only. Every element's capacity must be
  // finite and positive, or the request is malformed (`invalidCapacities`).
  // Empty: the field itself is exchanged, as before.
  std::string capacity;
  // How the bounds are kept (2026-12-16). false (default): each member's new
  // value is clamped to [minValue, maxValue], which on an exchanged field
  // destroys or creates whatever the clamp removes, so sum(capacity * field) is
  // no longer kept once a bound bites. true: the exchange is LIMITED instead --
  // a Zalesak flux limiter. Each member e gets the fraction R+_e of its
  // incoming exchange that fits below maxValue and R-_e of its outgoing
  // exchange that fits above minValue (in the exchanged quantity, so with the
  // capacity when one is declared); a pair moving q from b to a is scaled by
  // min(R+_a, R-_b) (or min(R-_a, R+_b) when q flows the other way). The
  // scaled exchange is still antisymmetric, so the weighted sum is kept to
  // rounding, and a member that starts inside its bounds ends inside them.
  // Antisymmetric fields only (`invalidLimits` otherwise).
  bool limit = false;
};

// One named state field carried by a persistent pair (a bond's rest length, its
// accumulated damage).  Only meaningful for declared links, which are the pairs
// that persist across calls.
struct PairStateField {
  std::string name;
  double minValue = -std::numeric_limits<double>::infinity();
  double maxValue = std::numeric_limits<double>::infinity();
};

// A declared persistent pair (a bond).  Always evaluated, cutoff or not.
struct PairLink {
  std::size_t a = 0;
  std::size_t b = 0;
};

struct PairStage {
  std::string name;
  DimensionScale scale = DimensionScale::kUnscaled;
  const GenericSurrogate* model = nullptr;
  // Which PAIR kind this stage serves (kAnyElementKind = every pair). A pair
  // kind is the canonical unordered combination of the two members' material
  // kinds -- `sand|sand`, `sand|melt`, `melt|melt` -- because what happens
  // between two grains of the same solid, a grain and its melt, and two melt
  // cells are three different interactions, and a run that creates a new
  // material has to switch between them as its cells transform.
  std::size_t pairKindIndex = kAnyElementKind;
};

// What one stage did, aggregated over the pairs it ran on (per-pair traces
// would be P times the run output for no added signal).
struct PairStageTrace {
  std::string model;
  DimensionScale scale = DimensionScale::kUnscaled;
  bool ran = false;
  std::string pairKind;          // "" = every pair
  std::size_t pairsMatched = 0;  // pairs this stage actually evaluated
  // Declared inputs absent from the whole per-pair context (pair state, member
  // fields/aux, geometry, dt, shared, lower-stage intermediates). Missing
  // dependencies skip that pair-stage; a neighbour without a persistent link
  // has no pair state, and a link without positions has no geometry inputs.
  std::vector<std::string> missingInputs;
  // Outputs by what they DID.
  std::vector<std::string> ratedElementFields;      // `d_f_dt`  -> members
  std::vector<std::string> incrementedElementFields;  // `add_f`  -> members
  std::vector<std::string> ratedPairFields;         // `d_p_dt`  -> pair state
  std::vector<std::string> assignedPairFields;      // `set_p`   -> pair state
  std::vector<std::string> intermediateOutputs;
  std::vector<std::string> messageOutputs;  // x of `to_a_x`/`to_b_x`, summed per member
  std::size_t pass = 0;                     // the pass this stage ran in (0 first)
  // Outputs that follow a field-directed pattern for a field the caller never
  // declared (including `set_<element field>`, which a many-to-one pair sum
  // cannot apply meaningfully).  They still enter the per-pair context under
  // their literal name, but they update NO state -- reported rather than
  // silently dropped.
  std::vector<std::string> unappliedFieldOutputs;

  // Training-domain trust profile, aggregated over pairs (same metric as
  // CascadeStageResult / EvolutionStageTrace, evaluated per pair).
  bool domainMeasured = false;
  std::size_t pairsOutOfDomain = 0;
  std::size_t pairsStarved = 0;
  double maxExtrapolation = 0.0;
  double maxStandardizedDeviation = 0.0;
  std::vector<std::string> outOfDomainInputs;  // union over pairs, sorted
  std::vector<std::string> starvedInputs;      // union over pairs, sorted

  // Carried training provenance, identical in meaning to the cascade's.
  bool scaleMismatch = false;
  std::string trainedScale;
  bool hasHoldout = false;
  double holdoutR2 = 0.0;
  int holdoutSamples = 0;
  // Per-OUTPUT measured held-out accuracy of this stage's model (empty when
  // the model carries none): `holdoutR2` above is the model's worst output,
  // this is the split, with a measured 1-sigma residual per quantity.
  std::vector<NamedOutputAccuracy> outputAccuracy;
  // JOINT starvation aggregated over pairs: in range on every axis yet far
  // from any training point (the multivariate check the per-feature ones
  // cannot make). `jointMeasured` false -> the model carries no joint
  // reference and the check was not performed.
  bool jointMeasured = false;
  std::size_t pairsJointStarved = 0;
  double maxJointDistance = 0.0;
};

// One per-member message sum (`to_a_x`/`to_b_x`) of a call.
struct PairMessageSum {
  std::string name;
  std::vector<std::string> senders;     // stages that send it, execution order
  std::size_t elementsIncomplete = 0;   // members missing a message from some pair
};

// The caller's request.  `state`/`aux` are element-major dense blocks
// (state[e * fields.size() + f]); `positions` is 3 doubles per element;
// `pairState` is link-major (pairState[l * pairFields.size() + p]).
struct PairInteractionRequest {
  std::size_t elementCount = 0;
  std::vector<PairElementField> fields;
  std::vector<std::string> auxNames;
  std::vector<double> state;
  std::vector<double> aux;
  std::vector<double> positions;  // 3 * elementCount; empty -> no neighbours

  // Dynamic neighbours: every pair closer than `cutoff` (<= 0 disables the
  // search).  `maxNeighborPairs` bounds the search so a collapsed/dense
  // configuration degrades visibly (reported `neighborPairsSkipped`) instead of
  // silently costing quadratic time; 0 means unbounded.
  double cutoff = 0.0;
  std::size_t maxNeighborPairs = 0;

  // Persistent topology: always evaluated, and the only pairs that carry state.
  std::vector<PairLink> links;
  std::vector<PairStateField> pairFields;
  std::vector<double> pairState;

  std::unordered_map<std::string, double> shared;
  double dt = 0.0;

  // Optional material kinds. `elementKindNames`/`elementKindIndex` give each
  // element its material class; `pairKindNames` is the caller's declared
  // vocabulary of canonical pair kinds (see PairInteraction::pairKindName), and
  // a stage's `pairKindIndex` points into it. Leave empty for a single-material
  // call -- every stage then evaluates every pair, exactly as before.
  std::vector<std::string> elementKindNames;
  std::vector<std::size_t> elementKindIndex;
  std::vector<std::string> pairKindNames;

  // Domain routing (DomainRouting.hpp) with each canonical pair as the routed
  // element: same-band, kind-free stages with a shared output are rivals, and
  // one runs on a pair only when its trained domain covers that pair's
  // context (member facts, geometry, pair state, lower-band intermediates).
  // Off by default.
  bool routeByDomain = false;
  // Optional, routing only: rival arbitration (RivalCandidates). The
  // arbitrated values are the pair's total contribution to each accumulating
  // output (`d_f_dt`, `add_f`, `d_p_dt`) that two or more members of a set
  // produce: every rival alone, then the cooperating sum (the pre-arbitration
  // behaviour). `pairs` is the canonical pair list (a < b) the candidates'
  // elements index; `outputs` the names their fields index. Assignments and
  // intermediates are not arbitrated. Choice -1 changes nothing.
  std::function<void(const std::vector<PairLink>& pairs,
                     const std::vector<std::string>& outputs,
                     std::vector<RivalCandidates>& sets)>
      arbitrateRivals;
};

struct PairInteractionResult {
  bool ran = false;
  // Element state after the accumulated contributions were applied, and the
  // evolved per-link state.  Both unchanged when !ran.
  std::vector<double> state;
  std::vector<double> pairState;

  std::size_t pairCount = 0;          // pairs actually evaluated
  std::size_t linkPairCount = 0;      // declared persistent pairs among them
  std::size_t neighborPairCount = 0;  // cutoff pairs among them
  std::size_t neighborPairsSkipped = 0;  // dropped by maxNeighborPairs
  bool neighborPairsTruncated = false;
  // A well-formed request whose canonical pair list is EMPTY (no declared link,
  // no neighbour inside the cutoff): there was nothing to evaluate. Distinct
  // from a malformed block (false, pairCount 0) and from stages that were
  // planned but skipped; `ran` stays false either way, and whether "nothing to
  // do" completes a step is the caller's declared contract, never inferred here.
  bool noPairs = false;
  // Declared links the engine refused: a self-pair or an out-of-range index
  // (`invalidLinks`), or the same pair declared twice (`duplicateLinks`, kept
  // once).  Reported rather than silently dropped, so a broken topology shows
  // up here instead of as quietly missing physics.
  std::size_t invalidLinks = 0;
  std::size_t duplicateLinks = 0;
  // Capacity-weighted fields whose capacity is not a declared aux fact, that
  // are not antisymmetric, or where some element's capacity is not finite and
  // positive. Any nonzero count makes the request malformed: nothing runs.
  std::size_t invalidCapacities = 0;
  // Fields declared `limit` that are not antisymmetric: malformed, nothing runs.
  std::size_t invalidLimits = 0;
  // Pair exchanges on limited fields that the limiter scaled below their
  // full value (one count per pair and field); 0 when no bound was reached.
  std::size_t limitedExchanges = 0;
  // The smallest factor the limiter applied (1 when nothing was limited).
  double minLimitFactor = 1.0;

  int stagesRun = 0;
  int stagesExtrapolating = 0;
  int stagesScaleMismatched = 0;
  // Link and element steps whose increment was not finite or whose result was
  // NaN (BoundedStep.hpp nonFiniteStep); counted, never repaired.
  std::size_t nonFiniteSteps = 0;
  int stagesStarved = 0;
  // Model evaluations performed = stagesRun * pairCount.  The honest inference
  // count the run reports: a batched pair operator does not hide P predictions
  // behind one call.
  std::size_t inferenceCount = 0;
  std::size_t outOfDomainInferenceCount = 0;
  // Successful evaluations with either density failure (counted once) or an
  // off-trained-band stage, independent of hull-domain failures.
  std::size_t starvedInferenceCount = 0;
  std::size_t scaleMismatchedInferenceCount = 0;
  std::vector<PairStageTrace> stages;  // executed (ascending-scale) order
  // Message passing: passes over the pair list (1 when no stage reads a sum) and
  // the sums the stages exchanged.
  std::size_t passes = 1;
  std::vector<PairMessageSum> messageSums;
  // Routing only: unnamed groups per canonical pair (`elementGroup[pair]`)
  // and that pair list, so a caller can map groups back to members.
  DomainRouting routing;
  std::vector<PairLink> pairs;
  // Arbitrated sets with the choices (arbitrateRivals only).
  std::vector<RivalCandidates> rivals;
};

// The operator.  Register stages (any order), then interact.
class PairInteraction {
 public:
  void addStage(std::string name, DimensionScale scale,
                const GenericSurrogate* model,
                std::size_t pairKindIndex = kAnyElementKind);

  bool empty() const { return stages_.empty(); }
  std::size_t size() const { return stages_.size(); }

  // Evaluate every canonical pair once and apply the accumulated contributions.
  // Returns the request's state untouched when nothing could run.
  PairInteractionResult interact(const PairInteractionRequest& request) const;

  // The naming convention, exposed so callers/tests/trainers agree with the
  // engine.
  static std::string rateOutputName(const std::string& field);       // d_f_dt
  static std::string incrementOutputName(const std::string& field);  // add_f
  static std::string assignOutputName(const std::string& field);     // set_f
  // Message to one member: messageOutputName(0, "load") == "to_a_load"; its
  // per-member sum is read back as memberInputName(0, "load") == "a_load".
  static std::string messageOutputName(int member, const std::string& name);
  // Member-qualified input name: memberInputName(0, "mass") == "a_mass".
  static std::string memberInputName(int member, const std::string& name);
  // Ordered member fact of the UNORDERED pair: boundInputName(false, "mass") == "lo_mass"
  // (the smaller of the two members' values), boundInputName(true, "mass") == "hi_mass".
  static std::string boundInputName(bool upper, const std::string& name);
  // Canonical (unordered) pair-kind name: pairKindName("melt", "sand") ==
  // pairKindName("sand", "melt") == "melt|sand". Exposed so scenarios, trainers
  // and tests compose the same string the engine looks up.
  static std::string pairKindName(const std::string& a, const std::string& b);

 private:
  std::vector<PairStage> stages_;
};

}  // namespace trech::ml
