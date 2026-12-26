#pragma once

#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <cstdint>
#include <vector>

namespace torch::jit {
class Module;
}

namespace trech::ml {

// Scenario-agnostic learned-inference surrogate: maps a set of NAMED numeric
// inputs to a set of NAMED numeric outputs.  This is the general mechanism that
// lets any TRECH scenario (present or future) attach a Torch-trained model and
// call it deterministically from the hook layer (`ctx.predict`), without the
// C++ engine hardcoding what is being predicted.
//
// The portable, LibTorch-free representation is a JSON feed-forward model
// (`generic_surrogate_v1`, or v2 with identity/exp/sigmoid inverse links), or a
// permutation-invariant set network (`generic_surrogate_v3`: DeepSets or
// message passing over element blocks of the named inputs, see
// tools/torch/trech_torch/set_networks.py for the arithmetic contract);
// it works in a stock build, which is why it is the
// deployment format.  The two earlier specialised models are special cases and
// load through the SAME class so committed models are callable generically:
//   * ridge_optics_n_v1      -> inputs = 14 elements + density_gcm3,
//                               output  = refractive_index (linear)
//   * logistic_stratifier_v1 -> inputs = trech_event_features_v1 names,
//                               output  = p_exceptional (sigmoid)
// A TorchScript `.pt` also loads (LibTorch is a required dependency). A raw module
// carries no feature names, so on its own it serves only the positional
// predictVector()/predictInto() paths. An optional sidecar `<model>.pt.io.json`
// (schema `trech_torchscript_io_v1`, bound to the module bytes by
// `model_sha256`) declares its input/output names, optional `feature_units`
// and the same carried provenance blocks a JSON model has (`trained_scale_bands`,
// `holdout`, `prediction_interval`); the module then also serves named
// prediction (ctx.predict, cascades, operators). A present but malformed or
// mismatched sidecar fails the load instead of silently dropping the names.
class GenericSurrogate {
 public:
  GenericSurrogate();
  ~GenericSurrogate();

  GenericSurrogate(const GenericSurrogate&) = delete;
  GenericSurrogate& operator=(const GenericSurrogate&) = delete;

  bool load(const std::string& modelPath);
  bool loaded() const;

  const std::string& modelPath() const { return modelPath_; }
  const std::string& modelId() const { return modelId_; }
  // Exact bytes consumed by the loader, independent of path; empty on failure.
  // Algorithm-qualified FNV-1a-64 fingerprint, not a cryptographic trust proof.
  const std::string& contentId() const { return contentId_; }
  // Cryptographic byte identity and byte count of that same loaded snapshot.
  // Empty digest / zero size on failure; neither certifies model validity.
  const std::string& contentSha256() const { return contentSha256_; }
  std::size_t contentSizeBytes() const { return contentSizeBytes_; }
  const std::string& note() const { return note_; }
  const std::vector<std::string>& inputNames() const { return inputNames_; }
  const std::vector<std::string>& outputNames() const { return outputNames_; }
  // Optional complete named-IO unit labels carried by the loaded artifact.
  // Empty means undeclared, never dimensionless. Labels imply no conversion.
  const std::unordered_map<std::string, std::string>& inputUnits() const { return inputUnits_; }
  const std::unordered_map<std::string, std::string>& outputUnits() const { return outputUnits_; }
  // SHA-256 of the named-IO sidecar a TorchScript model was loaded with; empty
  // for JSON models and for positional-only modules.
  const std::string& ioSidecarSha256() const { return ioSidecarSha256_; }

  // Named prediction: every declared input is required; extra inputs are
  // ignored. Missing/non-finite inputs fail without publishing outputs.
  // Writes the named
  // outputs and returns true on success (JSON models only; a positional `.pt`
  // has no names, so use predictVector()).
  bool predict(const std::unordered_map<std::string, double>& inputs,
               std::unordered_map<std::string, double>* out) const;

  // Positional prediction over the declared input order.
  bool predictVector(const std::vector<double>& inputs,
                     std::vector<double>* out) const;

  // Reusable scratch for the allocation-free inference path below.  The
  // batched operators (StateEvolution / DiscreteTransition / PairInteraction)
  // evaluate the same model over thousands of elements or pairs per step, so
  // allocating the per-layer activation buffers inside every call costs more
  // than the arithmetic does.  A Workspace carries NO state between calls --
  // every buffer is fully overwritten before it is read -- so reusing one
  // changes nothing but the malloc traffic.  One exception, exact by
  // construction: a basis-head model memoises its coefficient channels for the
  // last network-input vector it saw (keyed by model, load and the bitwise
  // standardized inputs), because per-element calls typically share their
  // context; a hit returns the very doubles a recomputation would.
  struct Workspace {
    std::vector<double> a;
    std::vector<double> b;
    // Set networks (v3) only: element states, next states, aggregate and
    // dense-stack scratch.  Untouched by dense models.
    std::vector<double> state;
    std::vector<double> nextState;
    std::vector<double> aggregate;
    std::vector<double> scratchA;
    std::vector<double> scratchB;
    // Basis heads only: memo of the last coefficient evaluation.
    const void* basisOwner = nullptr;
    std::uint64_t basisSerial = 0;
    std::vector<double> basisKey;
    std::vector<double> basisCoefficients;
  };

  // Positional prediction into caller-owned storage: allocates nothing once the
  // workspace is warm.  `inputs` holds inputNames().size() values in declared
  // order; `out` receives outputNames().size() values.  predictVector() is a
  // thin wrapper around this, so there is ONE arithmetic implementation and the
  // two forms cannot drift apart: same accumulation order, bit-identical result.
  bool predictInto(const double* inputs, std::size_t inputCount, double* out,
                   std::size_t outCount, Workspace& workspace) const;

  // Training-domain coverage: does this input point fall inside the region the
  // model was trained on?  This is the honest "am I extrapolating?" signal that
  // lets the cascade (and ctx.predict) flag a low-confidence prediction instead
  // of silently guessing on inputs the model never saw.  It is a DOMAIN check on
  // the *inputs* (in-distribution?), NOT a fabricated confidence on the output.
  //
  // Metric: each declared input's standardized deviation z_i =
  // (x_i - mean_i)/std_i. Inference rejects incomplete inputs before this
  // diagnostic is used; standalone coverage retains its legacy zero fill. An
  // input is out-of-domain when |z_i| exceeds its domain radius; that radius is
  // the per-feature training hull edge when the model carries a measured
  // `input_domain` block (domainMeasured() true), otherwise a heuristic default
  // (kDefaultStandardizedDomainRadius).  `extrapolation` is the largest overflow
  // in std units (0 when fully in-domain).
  struct Coverage {
    bool inDomain = true;
    bool domainMeasured = false;       // radii came from training, not the default
    double extrapolation = 0.0;        // max_i max(0, |z_i| - radius_i), std units
    double maxStandardizedDeviation = 0.0;  // max_i |z_i|
    std::vector<std::string> outOfDomainInputs;  // inputs beyond their radius
    // Inputs that are WITHIN the trained range but land in a bin the training
    // set never populated -- a "hole" the model interpolated through (density
    // inside the hull, not just its edge; the planner's starved-region signal).
    // Only meaningful when the model carries an `occupancy` histogram.
    std::vector<std::string> starvedInputs;

    // JOINT starvation: the multivariate version of the check above.  Both
    // radii and occupancy bins are PER FEATURE, so they cannot see a point that
    // is in range on every axis yet nowhere near any training point -- train on
    // (cold, slow) and (hot, fast), ask for (cold, fast), and every per-feature
    // check passes while the model interpolates across a hole it never saw.
    // `jointStarved` is true when NO carried training-region center lies within
    // `jointRadius` (the distance covering the training set's own quantile).
    // `jointDistance` is the exact standardized distance to the nearest center,
    // covered or starved (since 2026-11-30; before, a covered input reported the
    // first covering center's distance).  Only meaningful when
    // `jointMeasured` -- a model with no joint reference reports false/0 and
    // must be read as "not checked", not as "fine".
    bool jointMeasured = false;
    bool jointStarved = false;
    double jointDistance = 0.0;
    double jointRadius = 0.0;
  };

  // Heuristic per-feature domain radius (in standardized units) used when the
  // model carries no measured `input_domain` block.  ~3 sigma is the textbook
  // outlier edge; the measured hull, when present, always wins over it.
  static constexpr double kDefaultStandardizedDomainRadius = 3.0;

  // The occupancy bin of x over [lo, hi] (lo < hi, n > 0), identical to
  // numpy.histogram(range=(lo, hi), bins=n), which builds the training counts.
  static int occupancyBin(double x, double lo, double hi, int n);

  Coverage coverage(const std::unordered_map<std::string, double>& inputs) const;
  // Positional form of the same check, over the declared input order (the
  // predictVector() layout).  Batched callers (StateEvolution runs one model per
  // element) resolve the input names to slots ONCE and then evaluate thousands
  // of points, so re-hashing a string-keyed map per element would dominate the
  // cost.  coverage(map) builds this vector and delegates, so the two forms
  // report identically by construction.
  Coverage coverageVector(const std::vector<double>& inputs) const;
  // Reuse prediction scratch for joint-domain checks. Inputs are standardized
  // once per check, then compared with each center in the original order.
  Coverage coverageVector(const std::vector<double>& inputs,
                          Workspace& workspace) const;
  bool domainMeasured() const { return domainMeasured_; }

  // Optional `routing_domain`: the measured range of extra per-element facts
  // (state fields, aux facts or shared context the model does NOT read as
  // inputs) over the rows the model was trained on, e.g. the phase fraction
  // that separated the training population. Used only by domain routing to
  // tell which elements a law was trained for; never by prediction.
  //   {"features": [...], "min": [...], "max": [...], "scale": [...]}  (raw
  //   units; scale optional, default max - min, floored at a tiny positive).
  // The router measures distances in one unit shared by the rival laws, not
  // in `scale`, which describes the rows' own spread for readers of the file.
  // Present but malformed fails the load.
  struct RoutingDomain {
    std::vector<std::string> features;
    std::vector<double> min;
    std::vector<double> max;
    std::vector<double> scale;
    bool empty() const { return features.empty(); }
  };
  const RoutingDomain& routingDomain() const { return routingDomain_; }
  // Raw training range of declared input i: the measured `input_min/max` when
  // carried, else mean -/+ radius * std. False for an out-of-range index.
  bool inputRange(std::size_t i, double* lo, double* hi) const;
  // Network family of a loaded JSON model: "dense" (v1/v2) or the v3 set kinds
  // "deepsets" / "mpnn".
  const char* networkKind() const;

  // Element-block layout of a v3 set network (all zero for dense models).
  struct SetLayout {
    std::size_t elements = 0;   // member slots (capacity)
    std::size_t features = 0;   // values per member slot
    std::size_t context = 0;    // trailing global inputs
    bool hasMask = false;
    std::size_t maskFeature = 0;
  };
  SetLayout setLayout() const;

  // Optional `group_lift` declaration of a v3 model: the model maps the SET of
  // members of one group (elements, or groups of the level below) to the
  // group's own features, so GroupHierarchy can apply it recursively up the
  // scale ladder. Declared only by trained hierarchy levels; a model without
  // the block is never used as a group lift. Loading fails closed when the
  // block is present but the input names do not follow
  // `<member_prefix><slot>_<feature>` for every slot, or the presence mask is
  // not the member feature named `present`.
  struct GroupLift {
    bool declared = false;
    std::string memberPrefix;                  // e.g. "m" -> m0_present
    std::vector<std::string> memberFeatures;   // per-slot feature names
    std::vector<std::string> contextFeatures;  // remaining (global) inputs
    double cellSize = 0.0;     // trained grouping lattice edge; 0 = not carried
    double length = 0.0;       // trained rel_* normaliser; 0 = not carried
    std::string lengthUnit;    // unit of cellSize / positions (label only)
    bool latentOutputs = false;  // outputs are learned latents, not quantities
  };
  const GroupLift& groupLift() const { return groupLift_; }
  // Declared input means (raw units); used to fill absent member slots so a
  // padded slot standardizes to exactly zero and never trips the domain check.
  const std::vector<double>& inputMean() const { return inputMean_; }

  // True when the model carries a per-feature training occupancy histogram (the
  // starved-region signal); false -> coverage().starvedInputs stays empty.
  bool hasOccupancy() const { return occupancyBins_ > 0; }
  // True when the model carries a JOINT training reference (a covering set of
  // standardized training rows + the radius covering the training set); false
  // -> coverage().jointMeasured is false and the joint check is not performed.
  bool hasJointDomain() const { return !jointCenters_.empty(); }

  // --- Carried training provenance / quality (empty for hand-authored maps and
  // the committed ridge/logistic, populated by `trech-train-surrogate`) ---

  // The dimension-scale band(s) the training data came from (harvester tags each
  // run atomic/nano/micro/meso/macro).  A stage used at a scale NOT among these
  // is being applied off the band it learned -- an honesty flag the cascade
  // surfaces.  Empty means "unknown" (do not judge).
  const std::vector<std::string>& trainedScaleBands() const {
    return trainedScaleBands_;
  }
  // Held-out accuracy that travels WITH the model, so a stage can report how
  // well it did on data it did not train on (grade-the-gap).  hasHoldout() is
  // false for models that carry no metrics (illustrative maps): then the numbers
  // are meaningless and must be reported as absent, never as 0 == perfect.
  bool hasHoldout() const { return hasHoldout_; }
  double holdoutR2Min() const { return holdoutR2Min_; }  // worst output's R^2
  int holdoutSamples() const { return holdoutSamples_; }

  // Per-OUTPUT held-out accuracy, in that output's own units.  `holdoutR2Min()`
  // above is one number for the whole model; this is the per-quantity split, so
  // a caller can report the uncertainty of the quantity it actually consumed
  // instead of the worst one in the model -- and, with `rmse`, can emit a
  // measured held-out root mean square residual.
  //
  // Every field is independently optional: a model trained before the metric
  // existed carries r2/mae but no rmse, and a hand-authored illustrative map
  // carries none.  Absent must be reported as absent (`has*` false), never as
  // 0 -- a 0 residual would read as a perfect model.
  struct OutputAccuracy {
    bool hasR2 = false;
    double r2 = 0.0;
    bool hasMeanAbsoluteError = false;
    double meanAbsoluteError = 0.0;
    bool hasRootMeanSquaredError = false;
    double rootMeanSquaredError = 0.0;  // held-out root mean square residual
    // Calibrated prediction interval from the model's optional top-level
    // `prediction_interval` block: `prediction +/- intervalHalfWidth` is meant
    // to contain the truth with marginal probability `intervalCoverage`
    // (nominal; e.g. a split-conformal quantile of out-of-fold residuals).
    // Its calibration source/achieved coverage travel in the model JSON; the
    // engine only carries the half-width so every learned path can report it.
    bool hasIntervalHalfWidth = false;
    double intervalHalfWidth = 0.0;
    double intervalCoverage = 0.0;
    // Normalized (input-conditional) interval from the optional
    // `prediction_interval.normalized` block (scale
    // "offset_plus_abs_prediction"): at a prediction p the half-width is
    // intervalScaleQuantile * (intervalScaleOffset + |p|), at the same nominal
    // coverage. Calibrated on the same residuals as the marginal width.
    bool hasNormalizedInterval = false;
    double intervalScaleOffset = 0.0;
    double intervalScaleQuantile = 0.0;
    double normalizedHalfWidthAt(double prediction) const {
      return intervalScaleQuantile * (intervalScaleOffset + std::fabs(prediction));
    }
    bool measured() const {
      return hasR2 || hasMeanAbsoluteError || hasRootMeanSquaredError ||
             hasIntervalHalfWidth || hasNormalizedInterval;
    }
  };
  // Accuracy of outputNames()[outputIndex]; all-absent for an out-of-range
  // index or a model that carries no per-output metrics.
  OutputAccuracy outputAccuracy(std::size_t outputIndex) const;
  // True when at least one output carries a metric (cheap pre-check before
  // building a per-output report).
  bool hasOutputAccuracy() const { return hasOutputAccuracy_; }

 private:
  enum class Activation { kNone, kRelu, kSilu, kTanh, kSigmoid };
  enum class OutputTransform { kIdentity, kExp, kSigmoid };

  struct Layer {
    // Weight block stored INPUT-major: weights[i * rows + o] is the weight from
    // layer input i to output neuron o, so the `rows` weights that all consume
    // input i are contiguous.  The evaluation loop therefore runs over inputs
    // on the outside and neurons on the inside, giving every neuron its own
    // accumulator: each accumulator still sums bias, then i = 0,1,2,... in
    // exactly the declared order (no reassociation), but the inner loop is a
    // contiguous scaled-add the compiler can vectorise -- which a per-neuron
    // dot-product reduction cannot be without reordering the sum.
    //
    // Bit-identity depends on FP contraction being OFF for this translation
    // unit (see the -ffp-contract=off compile option in CMakeLists.txt): with
    // contraction on, the vectorised form fuses multiply-add and the scalar
    // form does not, and the two disagree in the last bits.
    std::vector<double> weights;
    std::vector<double> bias;
    std::size_t rows = 0;  // output neurons  (== bias.size())
    std::size_t cols = 0;  // inputs per neuron
    Activation activation = Activation::kNone;
  };

  // Apply this layer's activation to one accumulated neuron sum.
  static double activate(Activation activation, double sum);
  // One dense layer: out[o] = act(bias[o] + sum_i w[i][o] * in[i]) with the
  // fixed accumulation order every evaluator path shares.
  static void evalLayer(const Layer& layer, const double* in, double* out);
  // A dense stack on `in`, ping-ponging between two caller buffers; returns the
  // buffer holding the last layer's output.
  static std::vector<double>& runDense(const std::vector<Layer>& layers,
                                       const double* in,
                                       std::vector<double>& x,
                                       std::vector<double>& y);
  // Parse a JSON dense-layer array whose first layer consumes `inputs` values.
  bool parseLayers(const void* jsonArray, std::size_t inputs,
                   std::vector<Layer>* out, const char* label);
  bool buildSetNetwork(const void* networkPtr, std::size_t nIn,
                       std::size_t nOut);
  // v3 forward pass on standardised inputs `z` (raw inputs only for the mask).
  std::vector<double>* predictSet(const double* z, const double* raw,
                                  Workspace& workspace) const;

  enum class NetworkKind { kDense, kDeepSets, kMpnn };
  enum class Pool { kSum, kMean, kMax };
  struct SetNetwork {
    std::size_t elements = 0;
    std::size_t features = 0;
    std::size_t context = 0;
    std::size_t hidden = 0;  // element state width (last phi layer)
    Pool pool = Pool::kSum;
    bool hasMask = false;
    std::size_t maskFeature = 0;
    std::vector<Layer> phi, message, update, rho;
    int rounds = 0;
    std::vector<std::size_t> relative;
    bool meanAggregate = true;
  };
  NetworkKind networkKind_ = NetworkKind::kDense;
  SetNetwork set_;
  GroupLift groupLift_;
  bool parseGroupLift(const void* jsonPtr);

  bool loadJson(const std::string& bytes);
  bool loadImpl(const std::string& modelPath);
  // Complete `feature_units` maps for the declared names (absent block -> true).
  bool readFeatureUnits(const void* jsonPtr);
  // Named IO for a TorchScript module from `<modelPath>.io.json`; absent ->
  // true (positional only), present but invalid -> false with note_ set.
  bool loadTorchIoSidecar(const std::string& moduleSha256);
  bool buildFromGeneric(const void* jsonPtr);
  bool buildFromRidge(const void* jsonPtr);
  bool buildFromLogistic(const void* jsonPtr);
  // Fill inputDomainRadius_/domainMeasured_ from an optional `input_domain`
  // block (jsonPtr may be null -> heuristic default for every input).
  void loadInputDomain(const void* jsonPtr, std::size_t nIn);
  // Optional `routing_domain` block; false (note_ set) when present but malformed.
  bool loadRoutingDomain(const void* jsonPtr);
  // Fill trainedScaleBands_/holdout* from optional `trained_scale_bands` +
  // `holdout` blocks (absent -> empty bands / hasHoldout_ false).
  void loadTrainingProvenance(const void* jsonPtr);
  static Activation parseActivation(const std::string& name);

  std::string modelPath_;
  std::string modelId_;
  std::string contentId_;
  std::string contentSha256_;
  std::size_t contentSizeBytes_ = 0;
  std::string ioSidecarSha256_;
  std::string note_;
  std::vector<std::string> inputNames_;
  std::vector<std::string> outputNames_;
  std::unordered_map<std::string, std::string> inputUnits_;
  std::unordered_map<std::string, std::string> outputUnits_;
  std::vector<double> inputMean_;   // length = inputs (defaults 0)
  std::vector<double> inputStd_;    // length = inputs (defaults 1)
  std::vector<double> outputMean_;  // length = outputs (defaults 0)
  std::vector<double> outputStd_;   // length = outputs (defaults 1)
  // v2 inverse links after destandardisation (identity for every legacy model).
  std::vector<OutputTransform> outputTransforms_;
  std::vector<double> inputDomainRadius_;  // per-input |z| hull edge (length nIn)
  bool domainMeasured_ = false;     // inputDomainRadius_ came from training
  RoutingDomain routingDomain_;
  std::vector<double> inputMin_;    // per-input trained min (for occupancy bins)
  std::vector<double> inputMax_;    // per-input trained max
  std::vector<std::vector<int>> occupancyCounts_;  // nIn x bins training counts
  int occupancyBins_ = 0;           // 0 -> no occupancy histogram carried
  // Joint training reference: `jointCenterCount_` standardized training rows,
  // stored row-major (center c starts at jointCenters_[c * nIn]).
  std::vector<double> jointCenters_;
  std::size_t jointCenterCount_ = 0;
  double jointRadius_ = 0.0;        // standardized distance covering training
  std::vector<std::string> trainedScaleBands_;  // dimension bands seen in training
  bool hasHoldout_ = false;         // held-out metrics carried with the model
  double holdoutR2Min_ = 0.0;       // worst output R^2 on held-out data
  int holdoutSamples_ = 0;          // held-out row count
  // Per-output held-out metrics, indexed like outputNames_ (empty when the
  // model carries none).
  std::vector<OutputAccuracy> outputAccuracy_;
  bool hasOutputAccuracy_ = false;
  std::vector<Layer> layers_;
  // Optional v2 `network.basis` output head: the dense network sees only
  // `basisNetworkInputs_` and emits coefficient channels; each output is the sum of
  // its coefficients times the raw values of its term inputs (plus an optional bias
  // channel). Term inputs never enter the network, so the response is exactly
  // linear in them and they are left out of the coverage checks.
  struct BasisOutput {
    std::vector<std::size_t> terms;  // input indices multiplied by a channel each
    bool bias = false;               // one more channel added as a constant
    std::size_t firstChannel = 0;
  };
  bool hasBasis_ = false;
  std::uint64_t loadSerial_ = 0;  // distinct per successful load (basis memo key)
  std::vector<std::size_t> basisNetworkInputs_;
  std::vector<double> basisChannelMean_;
  std::vector<double> basisChannelStd_;
  std::vector<BasisOutput> basisOutputs_;
  std::vector<bool> basisTermInput_;  // per input: true when it is a term (not a network input)
  bool parseBasis(const void* networkPtr, std::size_t nIn, std::size_t nOut);
  bool predictBasis(const double* inputs, double* out, Workspace& workspace) const;
  bool valid_ = false;

  bool predictTorchVector(const double* inputs, std::size_t inputCount,
                          std::vector<double>* out) const;
  bool predictTorchVectorImpl(const double* inputs, std::size_t inputCount,
                          std::vector<double>* out) const;
  std::unique_ptr<torch::jit::Module> module_;
  int torchInputCount_ = 0;
};

}  // namespace trech::ml
