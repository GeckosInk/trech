#include "trech/sim/RunAction.hpp"
#include "trech/sim/Geant4Trace.hpp"
#include "trech/sim/HookRegistration.hpp"

#include "trech/sim/EnergyBalance.hpp"
#include "trech/sim/EventHistogram.hpp"
#include "trech/sim/EventMoments.hpp"
#include "trech/sim/EventRecords.hpp"
#include "trech/sim/GeometryResolution.hpp"
#include "trech/sim/KleinNishina.hpp"
#include "trech/sim/PhotonuclearKinematics.hpp"
#include "trech/core/SimulationBudget.hpp"
#include "trech/core/PrecisionTarget.hpp"
#include "trech/core/FormalLaws.hpp"
#include "trech/core/HookFailure.hpp"
#include "trech/core/Trace.hpp"

#include "trech/core/Config.hpp"
#include "trech/js/DeterministicMath.h"
#include "trech/js/JsRuntime.hpp"
#include "trech/js/LabScriptHost.hpp"
#include "trech/ml/FeaturePipeline.hpp"
#include "trech/ml/OnlineEventStats.hpp"
#include "trech/ml/Stratifier.hpp"
#include "trech/sim/AnalyticCrossCheck.hpp"
#include "trech/sim/AttenuationLaw.hpp"
#include "trech/sim/MaterialProbe.hpp"
#include "trech/sim/MolecularOptics.hpp"
#include "trech/sim/NuclearCycleAnalyzer.hpp"
#include "trech/sim/VizRecorder.hpp"

#include "G4AccumulableManager.hh"
#include "G4Run.hh"
#include "G4RunManager.hh"
#include "G4StateManager.hh"
#include "G4SystemOfUnits.hh"
#include "G4VPhysicalVolume.hh"
#include "G4Threading.hh"
#include "G4Version.hh"

#include "G4EmProcessSubType.hh"
#include "G4HadronicProcessType.hh"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace trech {
namespace {

void copyGeometryIssues(const RunOptions& options, ProvenanceRecord& record) {
  if (!options.geometryResolution) {
    return;
  }
  for (const auto& issue : options.geometryResolution->issues) {
    record.geometryIssues.push_back({issue.kind, issue.role, issue.volume, issue.requested,
                                     issue.resolved, issue.reason, issue.depthMm});
  }
  const auto& overlap = options.geometryResolution->overlapCheck;
  record.geometryOverlapCheckRan = overlap.ran;
  record.geometryOverlapSamplesPerVolume = overlap.samplesPerVolume;
  record.geometryOverlapToleranceMm = overlap.toleranceMm;
  record.geometryOverlapVolumesChecked = overlap.volumesChecked;
  record.geometryOverlapPairsChecked = overlap.pairsChecked;
}

std::string joinPath(const std::string& dir, const std::string& file) {
  if (dir.empty()) {
    return file;
  }
  std::filesystem::path path(dir);
  path /= file;
  return path.string();
}

std::string trimCopy(const std::string& input) {
  const auto start = input.find_first_not_of(" \t\n\r");
  if (start == std::string::npos) {
    return "";
  }
  const auto end = input.find_last_not_of(" \t\n\r");
  return input.substr(start, end - start + 1);
}

std::string resolveGeant4Version() {
  std::string version;
  if (auto* manager = G4RunManager::GetRunManager()) {
    version = manager->GetVersionString();
  }
  version = trimCopy(version);
  if (!version.empty()) {
    return version;
  }

  std::string fallback = trimCopy(G4Version);
  if (!fallback.empty()) {
    return fallback;
  }

#ifdef G4VERSION_TAG
  std::string tag = trimCopy(G4VERSION_TAG);
  if (!tag.empty()) {
    return tag;
  }
#endif

#ifdef G4VERSION_NUMBER
  return std::to_string(G4VERSION_NUMBER);
#else
  return "unknown";
#endif
}

bool isMasterRunAction() {
  return G4Threading::IsMasterThread();
}

// `scenario_sources` of a `trech run` of a JavaScript scenario: what the evaluation and the hooks
// have read so far (a hook's TRECH_READ_JSON joins at run end). Labs record `lab_script` instead.
std::string scenarioSourcesJson(const RunOptions& options, const std::string& labScriptJson) {
  if (!labScriptJson.empty() || !options.hookRuntime || options.command != CliCommand::Run ||
      options.experimentPath.empty()) {
    return {};
  }
  return scenarioSourceIdentity(options.experimentPath, options.hookRuntime->sourceDigests()).dump();
}

std::string normalizeDeterminismMode(std::string mode) {
  std::transform(mode.begin(), mode.end(), mode.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  if (mode == "predictive") {
    return mode;
  }
  return "strict";
}

std::string stratifierSnapshotHash(const RunOptions& options) {
  if (!options.stratifierModelSnapshot || options.stratifierModelSnapshot->status != "loaded") {
    return {};
  }
  // Preserve the legacy bare-FNV field, now pinned to the loaded snapshot.
  return options.stratifierModelSnapshot->contentId.substr(std::string("fnv1a64:").size());
}

struct SystemVolume {
  double volumeMm3 = 0.0;
  std::string source = "unknown";
};

SystemVolume resolveSystemVolume(const TrechConfig& cfg) {
  if (!cfg.system.enable) {
    return {0.0, "disabled"};
  }
  if (cfg.system.volumeMm3 > 0.0) {
    return {cfg.system.volumeMm3, "config"};
  }
  if (cfg.detector.mediumBoxMm > 0.0) {
    const auto side = std::min(cfg.detector.mediumBoxMm, cfg.detector.worldSizeMm);
    if (side > 0.0) {
      return {side * side * side, "medium_box"};
    }
  }
  if (cfg.detector.worldSizeMm > 0.0) {
    const auto side = cfg.detector.worldSizeMm;
    return {side * side * side, "world"};
  }
  return {0.0, "unknown"};
}

nlohmann::json sampleToJson(const sim::DerivedOpticsSample& sample) {
  nlohmann::json out;
  out["energy_ev"] = sample.energyEv;
  out["wavelength_nm"] = sample.wavelengthNm;
  out["refractive_index"] = sample.refractiveIndex;
  out["extinction_k"] = sample.extinctionK;
  out["absorption_length_mm"] = sample.absorptionLengthMm;
  out["scatter_length_mm"] = sample.scatterLengthMm;
  out["mu_abs_per_mm"] = sample.muAbsPerMm;
  out["mu_scat_per_mm"] = sample.muScatPerMm;
  return out;
}

nlohmann::json derivedResultToJson(const sim::DerivedOpticsResult& result,
                                   bool includeSpectrum) {
  nlohmann::json out;
  out["material_name"] = result.materialName;
  out["config_material_key"] = result.configMaterialKey;
  out["density_gcm3"] = result.densityGcm3;
  out["mean_molar_mass_g_per_mol"] = result.meanMolarMassGperMol;
  out["number_density_per_cm3"] = result.numberDensityPerCm3;
  out["electron_density_per_cm3"] = result.electronDensityPerCm3;
  out["valence_electron_density_per_cm3"] = result.valenceElectronDensityPerCm3;
  out["mean_excitation_energy_ev"] = result.meanExcitationEnergyEv;
  out["plasma_energy_ev"] = result.plasmaEnergyEv;
  out["valence_resonance_ev"] = result.valenceResonanceEv;
  if (!result.elementMassFractions.empty()) {
    nlohmann::json fractions = nlohmann::json::object();
    for (const auto& [symbol, fraction] : result.elementMassFractions) {
      fractions[symbol] = fraction;
    }
    out["element_mass_fractions"] = fractions;
  }
  out["mean_refractive_index"] = result.meanRefractiveIndex;
  out["mean_absorption_length_mm"] = result.meanAbsorptionLengthMm;
  out["mean_scatter_length_mm"] = result.meanScatterLengthMm;
  out["available"] = result.available;
  out["note"] = result.note;
  out["display_rgb"] = {result.displayRgb[0], result.displayRgb[1], result.displayRgb[2]};
  if (includeSpectrum) {
    auto samples = nlohmann::json::array();
    for (const auto& s : result.samples) {
      samples.push_back(sampleToJson(s));
    }
    out["samples"] = samples;
  }
  if (result.learnedIndex.consulted) {
    const auto& learned = result.learnedIndex;
    nlohmann::json entry;
    entry["used"] = learned.prediction.usable;
    entry["wavelength_nm"] = learned.prediction.wavelengthNm;
    entry["extractor_refractive_index"] = learned.extractorRefractiveIndex;
    entry["reason"] = learned.prediction.reason;
    if (learned.prediction.standardError > 0.0) {
      entry["refractive_index"] = learned.prediction.refractiveIndex;
      entry["standard_error"] = learned.prediction.standardError;
    }
    out["learned_index"] = entry;
  }
  if (!result.referenceDeltas.empty()) {
    auto deltas = nlohmann::json::array();
    for (const auto& d : result.referenceDeltas) {
      nlohmann::json entry;
      entry["energy_ev"] = d.energyEv;
      entry["refractive_index"] = d.refractiveIndex;
      entry["refractive_index_reference"] = d.refractiveIndexReference;
      entry["refractive_index_delta"] = d.refractiveIndexDelta;
      entry["absorption_length_mm"] = d.absorptionLengthMm;
      entry["absorption_length_reference_mm"] = d.absorptionLengthReferenceMm;
      entry["scatter_length_mm"] = d.scatterLengthMm;
      entry["scatter_length_reference_mm"] = d.scatterLengthReferenceMm;
      entry["source"] = d.source;
      deltas.push_back(entry);
    }
    out["reference_deltas"] = deltas;
  }
  return out;
}

void writeVizSceneManifest(const TrechConfig& cfg, const RunOptions& options,
                           const std::string& outputDir, int nEvents,
                           std::uint64_t seed) {
  if (!cfg.viz.enable) {
    return;
  }
  std::filesystem::path scenePath(cfg.viz.scenePath);
  std::string scenePathString;
  if (scenePath.is_absolute() || scenePath.has_parent_path()) {
    scenePathString = scenePath.string();
  } else {
    scenePathString = joinPath(outputDir, cfg.viz.scenePath);
  }

  nlohmann::json scene;
  scene["schema"] = "trech_viz_scene_v1";
  scene["seed"] = seed;
  scene["n_events"] = nEvents;
  scene["determinism_mode"] = cfg.determinism.mode;
  scene["world"] = {
      {"size_mm", cfg.detector.worldSizeMm},
      {"material", cfg.detector.worldMaterial},
      {"temperature_k", cfg.detector.temperatureK},
      {"pressure_atm", cfg.detector.pressureAtm},
  };
  if (cfg.detector.mediumBoxMm > 0.0) {
    scene["medium"] = {
        {"size_mm", cfg.detector.mediumBoxMm},
        {"material", cfg.detector.mediumMaterial},
    };
  }

  auto volumes = nlohmann::json::array();
  for (const auto& volume : cfg.geometry.volumes) {
    nlohmann::json entry;
    entry["name"] = volume.name;
    entry["material"] = volume.material;
    entry["parent"] = volume.placement.parent;
    entry["position_mm"] = {volume.placement.positionMm.x, volume.placement.positionMm.y,
                            volume.placement.positionMm.z};
    entry["rotation_deg"] = {volume.placement.rotationDeg.x,
                             volume.placement.rotationDeg.y,
                             volume.placement.rotationDeg.z};
    nlohmann::json shape;
    shape["type"] = volume.shape.type;
    if (volume.shape.sizeXmm > 0.0 || volume.shape.sizeYmm > 0.0 ||
        volume.shape.sizeZmm > 0.0) {
      shape["size_mm"] = {volume.shape.sizeXmm, volume.shape.sizeYmm,
                          volume.shape.sizeZmm};
    }
    if (volume.shape.outerRadiusMm > 0.0) {
      shape["outer_radius_mm"] = volume.shape.outerRadiusMm;
    }
    if (volume.shape.innerRadiusMm > 0.0) {
      shape["inner_radius_mm"] = volume.shape.innerRadiusMm;
    }
    if (volume.shape.lengthMm > 0.0) {
      shape["length_mm"] = volume.shape.lengthMm;
    }
    entry["shape"] = shape;
    entry["tags"] = volume.tags;
    entry["score_edep"] = volume.scoreEdep;
    volumes.push_back(entry);
  }
  scene["volumes"] = volumes;

  auto materials = nlohmann::json::array();
  for (const auto& material : cfg.materials) {
    nlohmann::json entry;
    entry["name"] = material.name;
    if (!material.smiles.empty()) {
      entry["smiles"] = material.smiles;
    }
    if (material.densityGcm3 > 0.0) {
      entry["density_gcm3"] = material.densityGcm3;
    }
    auto components = nlohmann::json::array();
    for (const auto& component : material.components) {
      // Lossless: element, stoichiometric atoms and isotope mass number are
      // emitted when the config declares them, so Studio's Inspector can show
      // and edit the authored composition (viz output only; no config hash).
      nlohmann::json comp;
      comp["material"] = component.material;
      comp["fraction"] = component.fraction;
      if (!component.element.empty()) {
        comp["element"] = component.element;
      }
      if (component.atoms > 0) {
        comp["atoms"] = component.atoms;
      }
      if (component.massNumber > 0) {
        comp["massNumber"] = component.massNumber;
      }
      components.push_back(comp);
    }
    entry["components"] = components;
    materials.push_back(entry);
  }
  scene["materials"] = materials;

  if (options.derivedOptics && !options.derivedOptics->empty()) {
    auto derived = nlohmann::json::array();
    for (const auto& result : *options.derivedOptics) {
      derived.push_back(derivedResultToJson(result, cfg.opticsDerive.writeSpectrum));
    }
    scene["derived_optics"] = derived;
  }

  auto beams = nlohmann::json::array();
  const auto& beamList = !cfg.beams.empty() ? cfg.beams : std::vector<BeamConfig>{cfg.beam};
  for (const auto& beam : beamList) {
    nlohmann::json entry;
    if (!beam.name.empty()) {
      entry["name"] = beam.name;
    }
    entry["particle"] = beam.particle;
    entry["energy_mev"] = beam.energyMeV;
    entry["energy_ev"] = beam.energyMeV * 1.0e6;
    entry["direction"] = {beam.directionX, beam.directionY, beam.directionZ};
    entry["active"] = beam.active;
    beams.push_back(entry);
  }
  scene["beams"] = beams;

  scene["viz"] = {
      {"max_trajectories", cfg.viz.maxTrajectories},
      {"sample_every_nth", cfg.viz.sampleEveryNth},
      {"max_segments_per_trajectory", cfg.viz.maxSegmentsPerTrajectory},
      {"include_non_optical", cfg.viz.includeNonOptical},
      {"trajectories_path", cfg.viz.trajectoriesPath},
  };

  std::ofstream out(scenePathString, std::ios::trunc);
  if (out) {
    out << scene.dump(2) << '\n';
  }
}

nlohmann::json parseEmitPayload(const std::string& raw) {
  if (raw.empty()) {
    return nullptr;
  }
  try {
    return nlohmann::json::parse(raw);
  } catch (const std::exception&) {
    return raw;
  }
}

nlohmann::json nuclearReactionToJson(const sim::NuclearReactionMetrics& reaction) {
  nlohmann::json value;
  value["name"] = reaction.name;
  value["available"] = reaction.available;
  value["mass_resolved"] = reaction.massResolved;
  value["q_value_mev"] = reaction.qValueMeV;
  value["reactant_baryon_number"] = reaction.reactantBaryonNumber;
  value["product_baryon_number"] = reaction.productBaryonNumber;
  value["reactant_charge_number"] = reaction.reactantChargeNumber;
  value["product_charge_number"] = reaction.productChargeNumber;
  value["baryon_conserved"] = reaction.baryonConserved;
  value["charge_conserved"] = reaction.chargeConserved;
  if (reaction.halfLifeYears > 0.0) {
    value["half_life_years"] = reaction.halfLifeYears;
  }
  if (!reaction.unresolvedParticipants.empty()) {
    value["unresolved_participants"] = reaction.unresolvedParticipants;
  }
  return value;
}

nlohmann::json nuclearCycleToJson(const sim::NuclearCycleMetrics& cycle) {
  nlohmann::json value;
  value["name"] = cycle.name;
  value["enabled"] = cycle.enabled;
  value["source"] = {
      {"symbol", cycle.source.symbol},
      {"material", cycle.source.material},
      {"z", cycle.source.z},
      {"a", cycle.source.a},
      {"phase", cycle.source.phase},
      {"density_gcm3", cycle.source.densityGcm3},
  };
  value["target"] = {
      {"symbol", cycle.target.symbol},
      {"material", cycle.target.material},
      {"z", cycle.target.z},
      {"a", cycle.target.a},
      {"phase", cycle.target.phase},
      {"density_gcm3", cycle.target.densityGcm3},
  };
  value["phase_transition"] = cycle.phaseTransition;
  value["density_delta_gcm3"] = cycle.densityDeltaGcm3;
  value["density_ratio"] = cycle.densityRatio;
  value["atomic_mass_conserved"] = cycle.atomicMassConserved;
  value["forward"] = nuclearReactionToJson(cycle.forward);
  value["backward"] = nuclearReactionToJson(cycle.backward);
  value["cycle_consistent"] = cycle.cycleConsistent;
  return value;
}


// Fixed-grid log10 histogram (sim::event_histogram slot layout) as JSON:
// {scheme, bins_per_decade, low_<unit>, high_<unit>, zero/underflow/overflow
// counts, edges_<unit>, counts}. Integer counts, merge-order independent; only
// the populated span of bins is written, the three special slots always are,
// so the tallies sum to the event count. Missing slots read as empty.
nlohmann::json logHistogramJson(
    const std::vector<std::unique_ptr<G4Accumulable<G4int>>>& slots, const std::string& unit) {
  namespace eh = sim::event_histogram;
  const auto slotValue = [&](int slot) -> std::int64_t {
    return slot < static_cast<int>(slots.size()) && slots[slot] ? slots[slot]->GetValue() : 0;
  };
  std::vector<std::int64_t> binCounts;
  binCounts.reserve(eh::kLogBins);
  for (int bin = 0; bin < eh::kLogBins; ++bin) {
    binCounts.push_back(slotValue(eh::kLogFirstBinSlot + bin));
  }
  const auto span = eh::populatedSpan(binCounts);
  nlohmann::json edges = nlohmann::json::array();
  nlohmann::json counts = nlohmann::json::array();
  if (span.first <= span.last) {
    for (int bin = span.first; bin <= span.last + 1; ++bin) {
      edges.push_back(eh::logEdge(bin));
    }
    for (int bin = span.first; bin <= span.last; ++bin) {
      counts.push_back(binCounts[bin]);
    }
  }
  return {
      {"scheme", "log10"},
      {"bins_per_decade", eh::kLogBinsPerDecade},
      {"low_" + unit, eh::logEdge(0)},
      {"high_" + unit, eh::logEdge(eh::kLogBins)},
      {"zero_count", slotValue(eh::kLogZeroSlot)},
      {"underflow_count", slotValue(eh::kLogUnderflowSlot)},
      {"overflow_count", slotValue(eh::kLogOverflowSlot)},
      {"edges_" + unit, edges},
      {"counts", counts},
  };
}

// Secondary-multiplicity histogram (sim::event_histogram integer-then-log2
// layout) as JSON: {scheme, exact_below, overflow_at, overflow_count, edges,
// counts}. Bin [edges[i], edges[i+1]) holds the integer counts
// edges[i] .. edges[i+1] - 1; only the populated span is written, so
// sum(counts) + overflow_count is the event count. Missing slots read as empty.
nlohmann::json multiplicityHistogramJson(
    const std::vector<std::unique_ptr<G4Accumulable<G4int>>>& slots) {
  namespace eh = sim::event_histogram;
  const auto slotValue = [&](int slot) -> std::int64_t {
    return slot < static_cast<int>(slots.size()) && slots[slot] ? slots[slot]->GetValue() : 0;
  };
  std::vector<std::int64_t> binCounts;
  binCounts.reserve(eh::kMultiplicityBins);
  for (int bin = 0; bin < eh::kMultiplicityBins; ++bin) {
    binCounts.push_back(slotValue(bin));
  }
  const auto span = eh::populatedSpan(binCounts);
  nlohmann::json edges = nlohmann::json::array();
  nlohmann::json counts = nlohmann::json::array();
  if (span.first <= span.last) {
    for (int bin = span.first; bin <= span.last + 1; ++bin) {
      edges.push_back(eh::multiplicityEdge(bin));
    }
    for (int bin = span.first; bin <= span.last; ++bin) {
      counts.push_back(binCounts[bin]);
    }
  }
  return {
      {"scheme", "integer_then_log2"},
      {"exact_below", eh::kMultiplicityExactBelow},
      {"overflow_at", eh::multiplicityEdge(eh::kMultiplicityBins)},
      {"overflow_count", slotValue(eh::kMultiplicityOverflowSlot)},
      {"edges", edges},
      {"counts", counts},
  };
}

} // namespace

void sim::ScoreSum::Register(G4AccumulableManager* manager, bool exact) {
  if (exact) exact_ = std::make_unique<ExactSum>();
  manager->Register(this);
}

TrechRunAction::TrechRunAction(const TrechConfig& cfg, const RunOptions& options,
                               const std::shared_ptr<EventRecords>& eventRecords,
                               bool orderedOutput)
    : cfg_(cfg),
      options_(options),
      eventRecords_(eventRecords),
      orderedOutput_(orderedOutput),
      provenance_(joinPath(options.outputDir, "trech_provenance.jsonl")),
      scoresPath_(joinPath(options.outputDir, "trech_scores.jsonl")),
      hookEmitsPath_(joinPath(options.outputDir, "trech_hook_emits.jsonl")),
      opticalPhotonSteps_(0),
      opticalPhotonTracks_(0),
      primariesEmittedCount_(0),
      primariesTransmittedCount_(0),
      primariesAbsorbedCount_(0),
      primariesUncollidedCount_(0),
      primariesFirstInteractionCount_(0),
      primariesPhotoelectricFirstCount_(0),
      primariesComptonFirstCount_(0),
      comptonFirstTransferMax_(0.0, G4MergeMode::kMaximum),
      primariesPairFirstCount_(0),
      primariesPhotonuclearFirstCount_(0),
      comptonFirstAngleCount_(0),
      comptonFirstKinematicResidualMax_(0.0, G4MergeMode::kMaximum),
      comptonEnergyBalanceCount_(0),
      comptonEnergyBalanceViolations_(0),
      comptonEnergyBalanceResidualMax_(0.0, G4MergeMode::kMaximum),
      comptonMomentumBalanceCount_(0),
      comptonMomentumBalanceViolations_(0),
      comptonMomentumBalanceResidualMax_(0.0, G4MergeMode::kMaximum),
      comptonMomentumBalanceToleranceMax_(0.0, G4MergeMode::kMaximum),
      photonuclearFinalStateCount_(0),
      photonuclearTargetUnmatchedCount_(0),
      photonuclearNeutronCount_(0),
      photonuclearProtonCount_(0),
      photonuclearAlphaCount_(0),
      photonuclearGammaCount_(0),
      photonuclearOtherCount_(0),
      photonuclearEnergyClosureAbsMax_(0.0, G4MergeMode::kMaximum),
      photonuclearMomentumClosureMax_(0.0, G4MergeMode::kMaximum),
      photonuclearNeutronKineticMax_(0.0, G4MergeMode::kMaximum),
      photonuclearEdgeTestedCount_(0),
      photonuclearEdgeExcessMax_(-std::numeric_limits<G4double>::infinity(),
                                 G4MergeMode::kMaximum),
      eventStats_(std::make_unique<ml::OnlineEventStats>()),
      featureStatsCount_(0),
      stratifyTotalCount_(0),
      stratifyPredictableCount_(0),
      stratifyExceptionalCount_(0),
      stratifyLowConfidenceCount_(0),
      stratifyUnclassifiedCount_(0),
      stratifyThresholdCount_(0),
      stratifyModelCount_(0),
      stratifySourceUnknownCount_(0),
      eventSummaryCount_(0),
      eventEdepZeroCount_(0),
      eventEdepMinMeV_(std::numeric_limits<double>::max(), G4MergeMode::kMinimum),
      eventEdepMaxMeV_(std::numeric_limits<double>::lowest(), G4MergeMode::kMaximum),
      eventMultiplicityCount_(0),
      hookOnInitCount_(0),
      hookOnRunStartCount_(0),
      hookOnEventStartCount_(0),
      hookOnStepRawCount_(0),
      hookOnEventEndCount_(0),
      hookOnRunEndCount_(0),
      hookOnTrackStartRawCount_(0),
      hookOnTrackEndRawCount_(0),
      hookPatchCount_(0),
      hookEmitCount_(0),
      hookEmitDroppedCount_(0),
      hookPredictCount_(0),
      hookOutOfDomainCount_(0),
      hookNonFiniteStepCount_(0) {
  auto* manager = G4AccumulableManager::Instance();
  totalEdep_.Register(manager, orderedOutput_);
  for (const auto& volume : cfg_.geometry.volumes) {
    if (!volume.scoreEdep || volume.name.empty()) {
      continue;
    }
    if (volumeScoreIndex_.find(volume.name) != volumeScoreIndex_.end()) {
      continue;
    }
    VolumeScore score;
    score.name = volume.name;
    score.edep = std::make_unique<sim::ScoreSum>();
    score.eventEdepMeV = std::make_unique<EventScalarAccumulables>();
    volumeScoreIndex_[score.name] = volumeScores_.size();
    volumeScores_.push_back(std::move(score));
    volumeScores_.back().edep->Register(manager, orderedOutput_);
    volumeScores_.back().eventEdepMeV->Register(manager, orderedOutput_);
    auto& added = volumeScores_.back();
    added.eventTrackLengthMm = std::make_unique<EventScalarAccumulables>();
    added.eventTrackLengthMm->Register(manager, orderedOutput_);
    added.eventSecondaries = std::make_unique<EventScalarAccumulables>();
    added.eventSecondaries->Register(manager, orderedOutput_);
    for (auto* split : {&added.eventSecondarySpecies, &added.eventEdepSpecies,
                        &added.eventTrackLengthSpecies}) {
      for (auto& species : *split) {
        species = std::make_unique<EventScalarAccumulables>();
        species->Register(manager, orderedOutput_);
      }
    }
    const auto addSlots = [&](std::vector<std::unique_ptr<G4Accumulable<G4int>>>& slots,
                              int count) {
      slots.reserve(static_cast<std::size_t>(count));
      for (int slot = 0; slot < count; ++slot) {
        slots.push_back(std::make_unique<G4Accumulable<G4int>>(0));
        manager->Register(*slots.back());
      }
    };
    addSlots(added.eventEdepHistogram, sim::event_histogram::kLogSlots);
    addSlots(added.eventTrackLengthHistogram, sim::event_histogram::kLogSlots);
    addSlots(added.eventSecondaryHistogram, sim::event_histogram::kMultiplicitySlots);
  }
  volumeEventEdepMeV_.assign(volumeScores_.size(), 0.0);
  volumeEventTrackLengthMm_.assign(volumeScores_.size(), 0.0);
  volumeEventSecondaries_.assign(volumeScores_.size(), 0.0);
  volumeEventSecondarySpecies_.assign(volumeScores_.size(), {});
  volumeEventEdepSpecies_.assign(volumeScores_.size(), {});
  volumeEventTrackLengthSpecies_.assign(volumeScores_.size(), {});
  manager->Register(opticalPhotonSteps_);
  manager->Register(opticalPhotonTracks_);
  opticalPhotonTrackLength_.Register(manager, orderedOutput_);
  manager->Register(primariesEmittedCount_);
  manager->Register(primariesTransmittedCount_);
  manager->Register(primariesAbsorbedCount_);
  manager->Register(primariesUncollidedCount_);
  primaryTrackLength_.Register(manager, orderedOutput_);
  manager->Register(primariesFirstInteractionCount_);
  manager->Register(primariesPhotoelectricFirstCount_);
  manager->Register(primariesComptonFirstCount_);
  comptonFirstTransferSum_.Register(manager, orderedOutput_);
  comptonFirstTransferSumSq_.Register(manager, orderedOutput_);
  manager->Register(comptonFirstTransferMax_);
  manager->Register(primariesPairFirstCount_);
  manager->Register(primariesPhotonuclearFirstCount_);
  comptonFirstTransferHistogram_.reserve(sim::klein_nishina::kTransferHistogramBins);
  for (int bin = 0; bin < sim::klein_nishina::kTransferHistogramBins; ++bin) {
    comptonFirstTransferHistogram_.push_back(std::make_unique<G4Accumulable<G4int>>(0));
    manager->Register(*comptonFirstTransferHistogram_.back());
  }
  manager->Register(comptonFirstAngleCount_);
  comptonFirstCosSum_.Register(manager, orderedOutput_);
  comptonFirstCosSumSq_.Register(manager, orderedOutput_);
  manager->Register(comptonFirstKinematicResidualMax_);
  manager->Register(&stepEnergyBalance_);
  manager->Register(comptonEnergyBalanceCount_);
  manager->Register(comptonEnergyBalanceViolations_);
  manager->Register(comptonEnergyBalanceResidualMax_);
  manager->Register(comptonMomentumBalanceCount_);
  manager->Register(comptonMomentumBalanceViolations_);
  manager->Register(comptonMomentumBalanceResidualMax_);
  manager->Register(comptonMomentumBalanceToleranceMax_);
  comptonFirstCosHistogram_.reserve(sim::klein_nishina::kCosThetaHistogramBins);
  for (int bin = 0; bin < sim::klein_nishina::kCosThetaHistogramBins; ++bin) {
    comptonFirstCosHistogram_.push_back(std::make_unique<G4Accumulable<G4int>>(0));
    manager->Register(*comptonFirstCosHistogram_.back());
  }
  manager->Register(photonuclearFinalStateCount_);
  manager->Register(photonuclearTargetUnmatchedCount_);
  manager->Register(photonuclearNeutronCount_);
  manager->Register(photonuclearProtonCount_);
  manager->Register(photonuclearAlphaCount_);
  manager->Register(photonuclearGammaCount_);
  manager->Register(photonuclearOtherCount_);
  photonuclearEnergyClosureSum_.Register(manager, orderedOutput_);
  manager->Register(photonuclearEnergyClosureAbsMax_);
  manager->Register(photonuclearMomentumClosureMax_);
  manager->Register(photonuclearNeutronKineticMax_);
  manager->Register(photonuclearEdgeTestedCount_);
  manager->Register(photonuclearEdgeExcessMax_);
  photonuclearNeutronMultiplicity_.reserve(sim::photonuclear::kNeutronMultiplicityBins);
  for (int bin = 0; bin < sim::photonuclear::kNeutronMultiplicityBins; ++bin) {
    photonuclearNeutronMultiplicity_.push_back(std::make_unique<G4Accumulable<G4int>>(0));
    manager->Register(*photonuclearNeutronMultiplicity_.back());
  }
  manager->Register(featureStatsCount_);
  const auto featureNames = ml::FeaturePipeline{}.FeatureNames();
  featureScores_.reserve(featureNames.size());
  for (const auto& name : featureNames) {
    FeatureScore score;
    score.name = name;
    score.sum = std::make_unique<sim::ScoreSum>();
    score.sumSq = std::make_unique<sim::ScoreSum>();
    score.min = std::make_unique<G4Accumulable<G4double>>(
        std::numeric_limits<G4double>::infinity(), G4MergeMode::kMinimum);
    score.max = std::make_unique<G4Accumulable<G4double>>(
        -std::numeric_limits<G4double>::infinity(), G4MergeMode::kMaximum);
    score.sum->Register(manager, orderedOutput_);
    score.sumSq->Register(manager, orderedOutput_);
    manager->Register(*score.min);
    manager->Register(*score.max);
    featureScores_.push_back(std::move(score));
  }
  manager->Register(stratifyTotalCount_);
  manager->Register(stratifyPredictableCount_);
  manager->Register(stratifyExceptionalCount_);
  manager->Register(stratifyLowConfidenceCount_);
  manager->Register(stratifyUnclassifiedCount_);
  manager->Register(stratifyThresholdCount_);
  manager->Register(stratifyModelCount_);
  manager->Register(stratifySourceUnknownCount_);
  manager->Register(eventSummaryCount_);
  eventEdepSumMeV_.Register(manager, orderedOutput_);
  eventEdepSqSumMeV2_.Register(manager, orderedOutput_);
  eventEdepCubeSumMeV3_.Register(manager, orderedOutput_);
  eventEdepQuartSumMeV4_.Register(manager, orderedOutput_);
  manager->Register(eventEdepZeroCount_);
  manager->Register(eventEdepMinMeV_);
  manager->Register(eventEdepMaxMeV_);
  manager->Register(eventMultiplicityCount_);
  eventSecondaryCount_.Register(manager, orderedOutput_);
  eventTrackLengthMm_.Register(manager, orderedOutput_);
  for (auto& species : eventSecondarySpecies_) {
    species.Register(manager, orderedOutput_);
  }
  for (auto* split : {&eventEdepByClass_, &eventTrackLengthByClass_}) {
    for (auto& species : *split) {
      species.Register(manager, orderedOutput_);
    }
  }
  eventEdepHistogram_.reserve(sim::event_histogram::kDepositSlots);
  for (int slot = 0; slot < sim::event_histogram::kDepositSlots; ++slot) {
    eventEdepHistogram_.push_back(std::make_unique<G4Accumulable<G4int>>(0));
    manager->Register(*eventEdepHistogram_.back());
  }
  eventSecondaryHistogram_.reserve(sim::event_histogram::kMultiplicitySlots);
  for (int slot = 0; slot < sim::event_histogram::kMultiplicitySlots; ++slot) {
    eventSecondaryHistogram_.push_back(std::make_unique<G4Accumulable<G4int>>(0));
    manager->Register(*eventSecondaryHistogram_.back());
  }
  eventTrackLengthHistogram_.reserve(sim::event_histogram::kLogSlots);
  for (int slot = 0; slot < sim::event_histogram::kLogSlots; ++slot) {
    eventTrackLengthHistogram_.push_back(std::make_unique<G4Accumulable<G4int>>(0));
    manager->Register(*eventTrackLengthHistogram_.back());
  }
  for (auto& speciesHistogram : eventSecondarySpeciesHistogram_) {
    speciesHistogram.reserve(sim::event_histogram::kMultiplicitySlots);
    for (int slot = 0; slot < sim::event_histogram::kMultiplicitySlots; ++slot) {
      speciesHistogram.push_back(std::make_unique<G4Accumulable<G4int>>(0));
      manager->Register(*speciesHistogram.back());
    }
  }
  manager->Register(hookOnInitCount_);
  manager->Register(hookOnRunStartCount_);
  manager->Register(hookOnEventStartCount_);
  manager->Register(hookOnStepRawCount_);
  manager->Register(hookOnEventEndCount_);
  manager->Register(hookOnRunEndCount_);
  manager->Register(hookOnTrackStartRawCount_);
  manager->Register(hookOnTrackEndRawCount_);
  manager->Register(hookPatchCount_);
  manager->Register(hookEmitCount_);
  manager->Register(hookEmitDroppedCount_);
  manager->Register(hookPredictCount_);
  manager->Register(hookOutOfDomainCount_);
  manager->Register(hookNonFiniteStepCount_);

  hookMaxStepCallbacks_ = std::max(0, cfg_.hooks.maxStepCallbacks);
  hookMaxTrackCallbacks_ = std::max(0, cfg_.hooks.maxTrackCallbacks);
  hookMaxEmitsPerCallback_ = std::max(0, cfg_.hooks.maxEmitsPerCallback);
  hookMaxEmitPayloadBytes_ = std::max(0, cfg_.hooks.maxEmitPayloadBytes);
  // Shared with the geometry-refusal record, which is written before any run.
  const auto hooks = sim::classifyRegisteredHooks(cfg_.hooks.registered);
  hookOnInitEnabled_ = hooks.onInit;
  hookOnRunStartEnabled_ = hooks.onRunStart;
  hookOnEventStartEnabled_ = hooks.onEventStart;
  hookOnStepEnabled_ = hooks.onStep;
  hookOnEventEndEnabled_ = hooks.onEventEnd;
  hookOnRunEndEnabled_ = hooks.onRunEnd;
  hookOnTrackStartEnabled_ = hooks.onTrackStart;
  hookOnTrackEndEnabled_ = hooks.onTrackEnd;
  hookUnknownRegisteredCount_ = hooks.unknownCount;
  hooksEnabled_ = hooks.any();
}

void TrechRunAction::fillTrackHookCounters(ProvenanceRecord& record) const {
  record.hookTrackCallbacksActive = hookOnTrackStartEnabled_ || hookOnTrackEndEnabled_;
  if (!record.hookTrackCallbacksActive) {
    return;
  }
  const int startRaw = hookOnTrackStartRawCount_.GetValue();
  const int endRaw = hookOnTrackEndRawCount_.GetValue();
  record.hooksGuardrailMaxTrackCallbacks = hookMaxTrackCallbacks_;
  record.hookOnTrackStartRawCount = startRaw;
  record.hookOnTrackStartCount = std::min(startRaw, hookMaxTrackCallbacks_);
  record.hookOnTrackStartDroppedCount = std::max(0, startRaw - hookMaxTrackCallbacks_);
  record.hookOnTrackEndRawCount = endRaw;
  record.hookOnTrackEndCount = std::min(endRaw, hookMaxTrackCallbacks_);
  record.hookOnTrackEndDroppedCount = std::max(0, endRaw - hookMaxTrackCallbacks_);
}

void TrechRunAction::BeginOfRunAction(const G4Run* run) {
  if (options_.simulationBudget) options_.simulationBudget->begin();
  if (options_.precisionTarget) options_.precisionTarget->begin();
  activeNEvents_ = run ? run->GetNumberOfEventToBeProcessed() : cfg_.run.nEvents;
  activeSeed_ = cfg_.run.seed;
  activeRunId_ = run ? run->GetRunID() : -1;
  activeConfigJson_ = configToJsonString(cfg_);
  activeHookInit_ = {options_.hookInitDispatched, options_.hookInitPatchCount,
                     options_.hookInitIgnoredPatchPaths, options_.hookInitEmitCount,
                     options_.hookInitEmitDroppedCount, options_.hookInitPredictCount,
                     options_.hookInitOutOfDomainCount, options_.hookInitNonFiniteStepCount};
  activeLabScriptJson_.clear();
  if (options_.runtimeMetadata) {
    activeNEvents_ = options_.runtimeMetadata->nEvents;
    activeSeed_ = options_.runtimeMetadata->seed;
    activeConfigJson_ = options_.runtimeMetadata->configJson;
    if (options_.runtimeMetadata->hasHookInit) {
      activeHookInit_ = options_.runtimeMetadata->hookInit;
    }
    activeLabScriptJson_ = options_.runtimeMetadata->labScriptJson;
  }
  G4AccumulableManager::Instance()->Reset();
  std::fill(volumeEventEdepMeV_.begin(), volumeEventEdepMeV_.end(), 0.0);
  std::fill(volumeEventTrackLengthMm_.begin(), volumeEventTrackLengthMm_.end(), 0.0);
  std::fill(volumeEventSecondaries_.begin(), volumeEventSecondaries_.end(), 0.0);
  for (auto* buffers : {&volumeEventSecondarySpecies_, &volumeEventEdepSpecies_,
                        &volumeEventTrackLengthSpecies_}) {
    for (auto& values : *buffers) {
      values.fill(0.0);
    }
  }
  volumeIndexByPlacement_.clear();
  if (!isMasterRunAction()) {
    return;
  }
  eventRecords_->beginRun(orderedOutput_);
  sim::g4trace::runStarted(run, cfg_, activeNEvents_, static_cast<unsigned long long>(activeSeed_));
  RecordHookOnInit();
  RecordHookOnRunStart();
  DispatchHook("onRunStart");

  ProvenanceRecord record;
  record.phase = "run_start";
  record.configJson = activeConfigJson_;
  record.configHash = hashConfigJson(record.configJson);
  record.geant4Version = resolveGeant4Version();
  record.physicsList = options_.physicsList;
  record.rngEngine = options_.rngEngine;
  record.cliArgs = options_.cliArgs;
  record.macroPath = options_.macroPath;
  record.outputDir = options_.outputDir;
  record.nEvents = activeNEvents_;
  record.requestedEvents = activeNEvents_;
  record.timeBudgetSeconds = cfg_.run.timeBudgetSeconds;
  if (options_.precisionTarget) {
    nlohmann::json precision{
        {"relative_stderr", options_.precisionTarget->target()},
        {"min_events", options_.precisionTarget->minEvents()}};
    if (options_.precisionTarget->namesTally()) precision["tally"] = options_.precisionTarget->tally();
    if (!options_.precisionTarget->volume().empty()) {
      precision["volume"] = options_.precisionTarget->volume();
    }
    record.precisionTargetJson = precision.dump();
  }
  record.seed = activeSeed_;
  record.determinismMode = normalizeDeterminismMode(cfg_.determinism.mode);
  record.predictiveMode = record.determinismMode == "predictive";
  record.stratifyEnabled = cfg_.stratify.enable;
  record.stratifyModelPath = cfg_.stratify.modelPath;
  record.stratifyModelHash = stratifierSnapshotHash(options_);
  record.stratifyModelHashAvailable = !record.stratifyModelHash.empty();
  record.hooksEnabled = hooksEnabled_;
  record.hooksMath = hooksEnabled_ ? trech_dmath_id() : "";
  // Written only for a non-QuickJS engine, so QuickJS runs keep their historical record shape.
  record.jsEngine = hooksEnabled_ && options_.hookRuntime &&
                            options_.hookRuntime->engine() != JsEngine::QuickJs
                        ? options_.hookRuntime->engineIdentity()
                        : "";
  record.exactScoreReduction = orderedOutput_;
  record.hooksRegistered = cfg_.hooks.registered;
  record.hooksGuardrailMaxStepCallbacks = hookMaxStepCallbacks_;
  record.hooksGuardrailMaxEmitsPerCallback = hookMaxEmitsPerCallback_;
  record.hooksGuardrailMaxEmitPayloadBytes = hookMaxEmitPayloadBytes_;
  record.hookOnInitCount = hookOnInitCount_.GetValue();
  record.hookOnRunStartCount = hookOnRunStartCount_.GetValue();
  record.hookOnEventStartCount = hookOnEventStartCount_.GetValue();
  record.hookOnStepCount = std::min(hookOnStepRawCount_.GetValue(), hookMaxStepCallbacks_);
  record.hookOnStepRawCount = hookOnStepRawCount_.GetValue();
  record.hookOnStepDroppedCount =
      std::max(0, hookOnStepRawCount_.GetValue() - hookMaxStepCallbacks_);
  record.hookOnEventEndCount = hookOnEventEndCount_.GetValue();
  record.hookOnRunEndCount = hookOnRunEndCount_.GetValue();
  fillTrackHookCounters(record);
  record.hookUnknownRegisteredCount = hookUnknownRegisteredCount_;
  record.hookPatchCount = activeHookInit_.patchCount + hookPatchCount_.GetValue();
  record.hookEmitCount = activeHookInit_.emitCount + hookEmitCount_.GetValue();
  record.hookEmitDroppedCount =
      activeHookInit_.emitDroppedCount + hookEmitDroppedCount_.GetValue();
  record.hookPredictCount =
      activeHookInit_.predictCount + hookPredictCount_.GetValue();
  record.hookOutOfDomainCount =
      activeHookInit_.outOfDomainCount + hookOutOfDomainCount_.GetValue();
  record.hookNonFiniteStepCount =
      activeHookInit_.nonFiniteStepCount + hookNonFiniteStepCount_.GetValue();
  record.modelsLoaded = options_.modelsLoaded;
  record.modelArtifactsJson = options_.modelArtifactsJson;
  record.labScriptJson = activeLabScriptJson_;
  record.scenarioSourcesJson = scenarioSourcesJson(options_, activeLabScriptJson_);
  if (options_.hookRuntime) record.pubchemInputsJson = options_.hookRuntime->pubchemInputsJson();
  record.precisionProfile = cfg_.precision.profile;
  record.precisionAxisCount = static_cast<int>(cfg_.precision.axes.size());
  record.nuclearEnabled = cfg_.nuclear.enable;
  record.nuclearCycleCount = static_cast<int>(cfg_.nuclear.cycles.size());
  record.nuclearConsistentCycleCount = 0;
  copyGeometryIssues(options_, record);
  record.configUnknownKeys = cfg_.unknownKeys;
  record.hookPatchIgnoredPaths = activeHookInit_.ignoredPatchPaths;
  provenance_.write(record);

  if (cfg_.viz.enable) {
    sim::VizRecorder::instance().configure(cfg_.viz, options_.outputDir, activeSeed_, orderedOutput_);
    writeVizSceneManifest(cfg_, options_, options_.outputDir, activeNEvents_, activeSeed_);
  }
}

// Why a run that may stop early ended: the precision target first (it is the reason to stop),
// then the time budget, else every requested event ran.
std::string TrechRunAction::stopReason(int requestedEvents) const {
  if (options_.precisionTarget && options_.precisionTarget->reached() && activeNEvents_ < requestedEvents) {
    return "precision_target";
  }
  if (options_.simulationBudget && activeNEvents_ < requestedEvents) return "time_budget";
  return "event_limit";
}

void TrechRunAction::EndOfRunAction(const G4Run* run) {
  const int requestedEvents = activeNEvents_;
  if ((options_.simulationBudget || options_.precisionTarget) && run) activeNEvents_ = run->GetNumberOfEvent();
  auto* accumulables = G4AccumulableManager::Instance();
  if (isMasterRunAction()) {
    RecordHookOnRunEnd();
    DispatchHook("onRunEnd");
  }
  accumulables->Merge();
  if (!isMasterRunAction()) {
    return;
  }
  eventRecords_->endRun();
  const double simulationWallSeconds = options_.simulationBudget
      ? options_.simulationBudget->elapsed() : 0.0;

  const auto totalEdepMeV = totalEdep_.GetValue() / MeV;
  const auto photonSteps = opticalPhotonSteps_.GetValue();
  const auto photonTracks = opticalPhotonTracks_.GetValue();
  const auto photonTrackLengthMm = opticalPhotonTrackLength_.GetValue() / mm;
  const auto stratifyTotal = stratifyTotalCount_.GetValue();
  const auto stratifyPredictable = stratifyPredictableCount_.GetValue();
  const auto stratifyExceptional = stratifyExceptionalCount_.GetValue();
  const auto stratifyLowConfidence = stratifyLowConfidenceCount_.GetValue();
  const auto stratifyUnclassified = stratifyUnclassifiedCount_.GetValue();
  const auto stratifyThreshold = stratifyThresholdCount_.GetValue();
  const auto stratifyModel = stratifyModelCount_.GetValue();
  const auto stratifyUnknown = stratifySourceUnknownCount_.GetValue();
  const auto hookOnInitCount = hookOnInitCount_.GetValue();
  const auto hookOnRunStartCount = hookOnRunStartCount_.GetValue();
  const auto hookOnEventStartCount = hookOnEventStartCount_.GetValue();
  const auto hookOnStepRawCount = hookOnStepRawCount_.GetValue();
  const auto hookOnEventEndCount = hookOnEventEndCount_.GetValue();
  const auto hookOnRunEndCount = hookOnRunEndCount_.GetValue();
  const auto hookOnStepCount = std::min(hookOnStepRawCount, hookMaxStepCallbacks_);
  const auto hookOnStepDroppedCount =
      std::max(0, hookOnStepRawCount - hookMaxStepCallbacks_);
  const auto hookPatchCount =
      activeHookInit_.patchCount + hookPatchCount_.GetValue();
  const auto hookEmitCount =
      activeHookInit_.emitCount + hookEmitCount_.GetValue();
  const auto hookEmitDroppedCount =
      activeHookInit_.emitDroppedCount + hookEmitDroppedCount_.GetValue();
  const auto hookPredictCount =
      activeHookInit_.predictCount + hookPredictCount_.GetValue();
  const auto hookOutOfDomainCount =
      activeHookInit_.outOfDomainCount + hookOutOfDomainCount_.GetValue();
  const auto hookNonFiniteStepCount =
      activeHookInit_.nonFiniteStepCount + hookNonFiniteStepCount_.GetValue();
  const auto eventCount = eventSummaryCount_.GetValue();
  const auto eventEdepSumMeV = eventEdepSumMeV_.GetValue();
  const auto eventEdepSqSumMeV2 = eventEdepSqSumMeV2_.GetValue();
  double eventEdepMeanMeV = 0.0;
  double eventEdepVarianceMeV2 = 0.0;
  double eventEdepStddevMeV = 0.0;
  if (eventCount > 0) {
    eventEdepMeanMeV = eventEdepSumMeV / static_cast<double>(eventCount);
    eventEdepVarianceMeV2 =
        std::max(0.0, (eventEdepSqSumMeV2 / static_cast<double>(eventCount)) -
                           (eventEdepMeanMeV * eventEdepMeanMeV));
    eventEdepStddevMeV = std::sqrt(eventEdepVarianceMeV2);
  }
  // Shape of the event-deposit distribution from the same Geant4 events
  // (descriptive statistics; see EventMoments.hpp). Mean/variance above keep
  // their historical computation so existing scores stay byte-identical.
  sim::event_moments::PowerSums eventEdepSums;
  eventEdepSums.count = static_cast<double>(eventCount);
  eventEdepSums.sum1 = eventEdepSumMeV;
  eventEdepSums.sum2 = eventEdepSqSumMeV2;
  eventEdepSums.sum3 = eventEdepCubeSumMeV3_.GetValue();
  eventEdepSums.sum4 = eventEdepQuartSumMeV4_.GetValue();
  eventEdepSums.zeroCount = static_cast<double>(eventEdepZeroCount_.GetValue());
  eventEdepSums.minimum = eventEdepMinMeV_.GetValue();
  eventEdepSums.maximum = eventEdepMaxMeV_.GetValue();
  const auto eventEdepShape = sim::event_moments::summarize(eventEdepSums);
  // Secondary multiplicity and summed track length per event, from the same
  // events (descriptive shape of what Geant4 sampled, never a physics law).
  const auto eventScalarSums = [&](const EventScalarAccumulables& acc) {
    sim::event_moments::PowerSums sums;
    sums.count = static_cast<double>(eventMultiplicityCount_.GetValue());
    sums.sum1 = acc.sum1.GetValue();
    sums.sum2 = acc.sum2.GetValue();
    sums.sum3 = acc.sum3.GetValue();
    sums.sum4 = acc.sum4.GetValue();
    sums.zeroCount = static_cast<double>(acc.zeroCount.GetValue());
    sums.minimum = acc.minimum.GetValue();
    sums.maximum = acc.maximum.GetValue();
    return sums;
  };
  const auto eventSecondaryShape =
      sim::event_moments::summarize(eventScalarSums(eventSecondaryCount_));
  const auto eventTrackLengthShape =
      sim::event_moments::summarize(eventScalarSums(eventTrackLengthMm_));
  const auto determinismMode = normalizeDeterminismMode(cfg_.determinism.mode);
  const bool predictiveMode = determinismMode == "predictive";
  const auto stratifyModelHash = stratifierSnapshotHash(options_);
  const auto systemVolume = resolveSystemVolume(cfg_);
  double systemEdepDensity = 0.0;
  double systemOpticalTrackLengthDensity = 0.0;
  double systemOpticalTracksDensity = 0.0;
  double systemOpticalStepsDensity = 0.0;
  if (systemVolume.volumeMm3 > 0.0) {
    systemEdepDensity = totalEdepMeV / systemVolume.volumeMm3;
    systemOpticalTrackLengthDensity = photonTrackLengthMm / systemVolume.volumeMm3;
    systemOpticalTracksDensity = static_cast<double>(photonTracks) / systemVolume.volumeMm3;
    systemOpticalStepsDensity = static_cast<double>(photonSteps) / systemVolume.volumeMm3;
  }
  std::vector<sim::NuclearCycleMetrics> nuclearCycles;
  int nuclearConsistentCycleCount = 0;
  if (cfg_.nuclear.enable) {
    nuclearCycles.reserve(cfg_.nuclear.cycles.size());
    for (const auto& cycle : cfg_.nuclear.cycles) {
      auto metrics = sim::analyzeNuclearCycle(cycle);
      if (metrics.cycleConsistent) {
        ++nuclearConsistentCycleCount;
      }
      nuclearCycles.push_back(std::move(metrics));
    }
  }
  nlohmann::json scores;
  scores["phase"] = "run_end";
  // Engine-side law check of the first-Compton energy balance, recorded only for runs that
  // configure a compton_energy_transfer analytic check and measured at least one scatter, so
  // other runs keep their bytes. Observation only (sim/EnergyBalance.hpp).
  const G4int energyBalanceSamples = comptonEnergyBalanceCount_.GetValue();
  const bool energyBalanceChecked =
      energyBalanceSamples > 0 && options_.analyticChecks &&
      std::any_of(options_.analyticChecks->begin(), options_.analyticChecks->end(),
                  [](const auto& check) { return check.type == "compton_energy_transfer"; });
  if (energyBalanceChecked) {
    formal::LawCheck check;
    check.law = "energy.step_balance";
    check.leanDeclaration = "Trech.Laws.EnergyBalance.residual_eq_zero_iff";
    check.kind = "invariant";
    check.samples = static_cast<std::size_t>(energyBalanceSamples);
    check.violations = static_cast<std::size_t>(comptonEnergyBalanceViolations_.GetValue());
    check.maxAbsError = comptonEnergyBalanceResidualMax_.GetValue();
    check.tolerance = sim::energy_balance::kRelativeTolerance;
    check.passed = check.violations == 0;
    if (!check.passed) {
      check.detail = "first-Compton step: E_pre != E_post + sum T_secondary + deposit (relative)";
    }
    formal::recordRunCheck(check, "engine");
  }
  if (cfg_.analytic.stepEnergyBalance) {
    // Every recorded step of every generation (analytic.stepEnergyBalance; sim/EnergyBalance.hpp
    // stepAccount), per defining process. Two law checks: electromagnetic, decay and transport
    // steps at the strict double tolerance, hadronic steps at Geant4's own model levels.
    nlohmann::json byProcess = nlohmann::json::object();
    struct Class {
      long long samples = 0, violations = 0;
      double worstRelative = 0.0, worstAbsolute = 0.0;
    } strict, hadronic;
    long long unaccounted = 0;
    for (const auto& [process, entry] : stepEnergyBalance_.entries()) {
      nlohmann::json row = {{"class", entry.hadronic ? "hadronic" : "strict"},
                            {"samples", entry.samples},
                            {"violations", entry.violations},
                            {"max_relative_residual", entry.maxRelativeResidual},
                            {"max_abs_residual_mev", entry.maxAbsoluteResidualMeV},
                            {"max_abs_rest_mass_released_mev", entry.maxRestMassReleasedMeV}};
      if (entry.stoppedInMedium > 0) row["stopped_in_medium"] = entry.stoppedInMedium;
      if (!entry.unaccounted.empty()) row["unaccounted"] = entry.unaccounted;
      byProcess[process] = row;
      auto& cls = entry.hadronic ? hadronic : strict;
      cls.samples += entry.samples;
      cls.violations += entry.violations;
      cls.worstRelative = std::max(cls.worstRelative, entry.maxRelativeResidual);
      cls.worstAbsolute = std::max(cls.worstAbsolute, entry.maxAbsoluteResidualMeV);
      for (const auto& [reason, n] : entry.unaccounted) unaccounted += n;
    }
    scores["step_energy_balance"] = {{"schema", "trech_step_energy_balance_v1"},
                                     {"tolerance", sim::energy_balance::kRelativeTolerance},
                                     {"samples", strict.samples + hadronic.samples},
                                     {"violations", strict.violations + hadronic.violations},
                                     {"unaccounted", unaccounted},
                                     {"by_process", byProcess}};
    if (strict.samples > 0) {
      formal::LawCheck check;
      check.law = "energy.step_balance_all";
      check.leanDeclaration = "Trech.Laws.EnergyBalance.residual_eq_zero_iff";
      check.kind = "invariant";
      check.samples = static_cast<std::size_t>(strict.samples);
      check.violations = static_cast<std::size_t>(strict.violations);
      check.maxAbsError = strict.worstRelative;
      check.tolerance = sim::energy_balance::kRelativeTolerance;
      check.passed = strict.violations == 0;
      if (!check.passed) {
        check.detail = "recorded non-hadronic step: E_pre + Q != E_post + sum T_secondary + deposit "
                       "(relative); see step_energy_balance.by_process";
      }
      formal::recordRunCheck(check, "engine");
    }
    if (hadronic.samples > 0) {
      formal::LawCheck check;
      check.law = "energy.step_balance_hadronic";
      check.leanDeclaration = "Trech.Laws.EnergyBalance.residual_eq_zero_iff";
      check.kind = "invariant";
      check.samples = static_cast<std::size_t>(hadronic.samples);
      check.violations = static_cast<std::size_t>(hadronic.violations);
      // Absolute residual (MeV); each step is graded at its model's own levels
      // (G4HadronicInteraction::GetFatalEnergyCheckLevels), so no single tolerance applies.
      check.maxAbsError = hadronic.worstAbsolute;
      check.tolerance = 0.0;
      check.passed = hadronic.violations == 0;
      check.detail = check.passed
          ? "graded per step at Geant4's model energy-check levels (absolute MeV residual reported)"
          : "hadronic step outside its model's Geant4 energy-check levels; see step_energy_balance.by_process";
      formal::recordRunCheck(check, "engine");
    }
  }
  const G4int momentumBalanceSamples = comptonMomentumBalanceCount_.GetValue();
  if (energyBalanceChecked && momentumBalanceSamples > 0) {
    // Hypothesis of Trech.Laws.TwoBody: the recorded scatter conserves three-momentum.
    formal::LawCheck check;
    check.law = "compton.momentum_balance";
    check.leanDeclaration = "Trech.Laws.TwoBody.compton_relation";
    check.kind = "hypothesis";
    check.samples = static_cast<std::size_t>(momentumBalanceSamples);
    check.violations = static_cast<std::size_t>(comptonMomentumBalanceViolations_.GetValue());
    check.maxAbsError = comptonMomentumBalanceResidualMax_.GetValue();
    // Per-scatter rounding bound (momentumRoundingBound); the largest one used is reported.
    check.tolerance = comptonMomentumBalanceToleranceMax_.GetValue();
    check.passed = check.violations == 0;
    if (!check.passed) {
      check.detail = "first-Compton step: p_pre != p_post + sum p_secondary (relative, per component)";
    }
    formal::recordRunCheck(check, "engine");
  }
  if (options_.analyticChecks) {
    // Trech.Laws.Attenuation.survival_add at Geant4's own coefficients (AttenuationLaw.hpp).
    std::vector<std::pair<double, double>> muAndPath;
    for (const auto& result : *options_.analyticChecks)
      if (result.type == "beer_lambert" && result.available && result.muTotalPerMm > 0.0)
        muAndPath.push_back({result.muTotalPerMm, result.pathLengthMm});
    if (!muAndPath.empty()) formal::recordRunCheck(sim::attenuation_law::memorylessAtCoefficients(muAndPath), "engine");
  }
  // Law checks performed since the previous run end (engine lattices, validation companions;
  // onRunEnd already ran). Written only when there are any, so other runs keep their bytes.
  const nlohmann::json lawChecks = formal::takeRunChecks();
  if (!lawChecks.empty()) scores["law_checks"] = lawChecks;
  scores["total_edep_mev"] = totalEdepMeV;
  if (!volumeScores_.empty()) {
    nlohmann::json volumeEdep = nlohmann::json::object();
    for (const auto& volume : volumeScores_) {
      if (volume.edep) {
        volumeEdep[volume.name] = volume.edep->GetValue() / MeV;
      }
    }
    if (!volumeEdep.empty()) {
      scores["volume_edep_mev"] = volumeEdep;
    }
  }
  scores["optics_enabled"] = cfg_.optics.enable;
  scores["optical_photon_tracks"] = photonTracks;
  scores["optical_photon_steps"] = photonSteps;
  scores["optical_photon_track_length_mm"] = photonTrackLengthMm;
  const auto primariesEmitted = primariesEmittedCount_.GetValue();
  const auto primariesTransmitted = primariesTransmittedCount_.GetValue();
  const auto primariesAbsorbed = primariesAbsorbedCount_.GetValue();
  const auto primariesUncollided = primariesUncollidedCount_.GetValue();
  const double transmittedFraction =
      primariesEmitted > 0
          ? static_cast<double>(primariesTransmitted) / static_cast<double>(primariesEmitted)
          : 0.0;
  const double uncollidedFraction =
      primariesEmitted > 0
          ? static_cast<double>(primariesUncollided) / static_cast<double>(primariesEmitted)
          : 0.0;
  scores["primaries_emitted"] = primariesEmitted;
  scores["primaries_transmitted"] = primariesTransmitted;
  scores["primaries_absorbed"] = primariesAbsorbed;
  scores["primaries_uncollided"] = primariesUncollided;
  scores["primaries_transmitted_fraction"] = transmittedFraction;
  scores["primaries_uncollided_fraction"] = uncollidedFraction;
  // Mean primary-track path length: the Monte-Carlo counterpart of the analytic
  // CSDA range (only meaningful when primaries fully stop inside the geometry).
  const double primaryTrackLengthTotalMm = primaryTrackLength_.GetValue() / mm;
  const double primaryMeanTrackLengthMm =
      primariesEmitted > 0
          ? primaryTrackLengthTotalMm / static_cast<double>(primariesEmitted)
          : 0.0;
  scores["primary_track_length_total_mm"] = primaryTrackLengthTotalMm;
  scores["primary_mean_track_length_mm"] = primaryMeanTrackLengthMm;
  // Process-branching tally: of the primaries that had a discrete interaction,
  // what fraction had it be photoelectric. This is the Monte-Carlo counterpart of
  // the analytic photo-fraction check (sigma_phot / sigma_total).
  const auto primariesFirstInteraction = primariesFirstInteractionCount_.GetValue();
  const auto primariesPhotoelectricFirst = primariesPhotoelectricFirstCount_.GetValue();
  const double photoelectricFirstFraction =
      primariesFirstInteraction > 0
          ? static_cast<double>(primariesPhotoelectricFirst) /
                static_cast<double>(primariesFirstInteraction)
          : 0.0;
  scores["primaries_first_interaction"] = primariesFirstInteraction;
  scores["primaries_photoelectric_first"] = primariesPhotoelectricFirst;
  scores["primaries_photoelectric_first_fraction"] = photoelectricFirstFraction;
  // Compton energy-transfer tally: for primaries whose first discrete interaction
  // is a Compton scatter, the fraction of the photon energy given to the electron
  // ((E - E')/E). Its mean is the Monte-Carlo counterpart of the Klein-Nishina
  // sigma_tr/sigma prediction and its maximum approaches the Compton edge.
  const auto primariesComptonFirst = primariesComptonFirstCount_.GetValue();
  const double comptonTransferSum = comptonFirstTransferSum_.GetValue();
  const double comptonTransferSumSq = comptonFirstTransferSumSq_.GetValue();
  double comptonMeanTransfer = 0.0;
  double comptonTransferStderr = 0.0;
  if (primariesComptonFirst > 0) {
    const double n = static_cast<double>(primariesComptonFirst);
    comptonMeanTransfer = comptonTransferSum / n;
    if (primariesComptonFirst > 1) {
      const double variance =
          std::max(0.0, (comptonTransferSumSq - n * comptonMeanTransfer * comptonMeanTransfer) /
                            (n - 1.0));
      comptonTransferStderr = std::sqrt(variance / n);
    }
  }
  const double comptonMaxTransfer =
      primariesComptonFirst > 0 ? comptonFirstTransferMax_.GetValue() : 0.0;
  scores["primaries_compton_first"] = primariesComptonFirst;
  scores["primaries_compton_first_mean_transfer_fraction"] = comptonMeanTransfer;
  scores["primaries_compton_first_transfer_fraction_stderr"] = comptonTransferStderr;
  scores["primaries_compton_first_max_transfer_fraction"] = comptonMaxTransfer;
  // Pair-production branching tally: of the primaries that had a discrete
  // interaction, what fraction converted (counterpart of pair_fraction).
  const auto primariesPairFirst = primariesPairFirstCount_.GetValue();
  const double pairFirstFraction =
      primariesFirstInteraction > 0
          ? static_cast<double>(primariesPairFirst) /
                static_cast<double>(primariesFirstInteraction)
          : 0.0;
  scores["primaries_pair_first"] = primariesPairFirst;
  scores["primaries_pair_first_fraction"] = pairFirstFraction;
  // Photonuclear branching tally (counterpart of photonuclear_fraction): of the
  // primaries that interacted, the fraction absorbed by a nucleus first.
  const auto primariesPhotonuclearFirst = primariesPhotonuclearFirstCount_.GetValue();
  const double photonuclearFirstFraction =
      primariesFirstInteraction > 0
          ? static_cast<double>(primariesPhotonuclearFirst) /
                static_cast<double>(primariesFirstInteraction)
          : 0.0;
  scores["primaries_photonuclear_first"] = primariesPhotonuclearFirst;
  scores["primaries_photonuclear_first_fraction"] = photonuclearFirstFraction;
  // Photonuclear final state (first absorptions only). Serialized only when a
  // photonuclear absorption was analysed, so other scenarios' scores keep
  // their shape.
  nlohmann::json photonuclearFinalState;
  const auto photonuclearAnalysed = photonuclearFinalStateCount_.GetValue();
  if (photonuclearAnalysed > 0) {
    const double n = static_cast<double>(photonuclearAnalysed);
    std::vector<G4int> multiplicity;
    multiplicity.reserve(photonuclearNeutronMultiplicity_.size());
    for (const auto& bin : photonuclearNeutronMultiplicity_) {
      multiplicity.push_back(bin->GetValue());
    }
    const auto edgeTested = photonuclearEdgeTestedCount_.GetValue();
    photonuclearFinalState = {
        {"absorptions", photonuclearAnalysed},
        {"target_unmatched", photonuclearTargetUnmatchedCount_.GetValue()},
        {"neutrons", photonuclearNeutronCount_.GetValue()},
        {"protons", photonuclearProtonCount_.GetValue()},
        {"alphas", photonuclearAlphaCount_.GetValue()},
        {"gammas", photonuclearGammaCount_.GetValue()},
        {"others", photonuclearOtherCount_.GetValue()},
        {"neutrons_per_absorption", photonuclearNeutronCount_.GetValue() / n},
        {"protons_per_absorption", photonuclearProtonCount_.GetValue() / n},
        {"alphas_per_absorption", photonuclearAlphaCount_.GetValue() / n},
        {"neutron_multiplicity_histogram", multiplicity},
        {"neutron_max_kinetic_mev", photonuclearNeutronKineticMax_.GetValue()},
        {"energy_closure_mean", photonuclearEnergyClosureSum_.GetValue() / n},
        {"energy_closure_abs_max", photonuclearEnergyClosureAbsMax_.GetValue()},
        {"momentum_closure_max", photonuclearMomentumClosureMax_.GetValue()},
        {"edge_tested", edgeTested},
        {"edge_excess_max",
         edgeTested > 0 ? nlohmann::json(photonuclearEdgeExcessMax_.GetValue()) : nlohmann::json()}};
    scores["photonuclear_final_state"] = photonuclearFinalState;
    const auto primariesEmittedForYield = primariesEmittedCount_.GetValue();
    scores["photoneutrons_per_primary"] =
        primariesEmittedForYield > 0
            ? static_cast<double>(photonuclearNeutronCount_.GetValue()) /
                  static_cast<double>(primariesEmittedForYield)
            : 0.0;
  }
  std::vector<G4int> comptonTransferHistogram;
  comptonTransferHistogram.reserve(comptonFirstTransferHistogram_.size());
  for (const auto& bin : comptonFirstTransferHistogram_) {
    comptonTransferHistogram.push_back(bin->GetValue());
  }
  // Scattered-photon direction tally (counterpart of the Klein-Nishina angular
  // distribution): mean cos(theta) with its standard error, the largest
  // free-electron energy-angle residual, and the cos(theta) histogram.
  const auto comptonAngleCount = comptonFirstAngleCount_.GetValue();
  double comptonMeanCos = 0.0;
  double comptonCosStderr = 0.0;
  if (comptonAngleCount > 0) {
    const double n = static_cast<double>(comptonAngleCount);
    comptonMeanCos = comptonFirstCosSum_.GetValue() / n;
    if (comptonAngleCount > 1) {
      const double variance = std::max(
          0.0, (comptonFirstCosSumSq_.GetValue() - n * comptonMeanCos * comptonMeanCos) /
                   (n - 1.0));
      comptonCosStderr = std::sqrt(variance / n);
    }
  }
  const double comptonMaxKinematicResidual =
      comptonAngleCount > 0 ? comptonFirstKinematicResidualMax_.GetValue() : 0.0;
  scores["primaries_compton_first_mean_cos_theta"] = comptonMeanCos;
  scores["primaries_compton_first_cos_theta_stderr"] = comptonCosStderr;
  scores["primaries_compton_first_max_kinematic_residual"] = comptonMaxKinematicResidual;
  std::vector<G4int> comptonCosHistogram;
  comptonCosHistogram.reserve(comptonFirstCosHistogram_.size());
  for (const auto& bin : comptonFirstCosHistogram_) {
    comptonCosHistogram.push_back(bin->GetValue());
  }

  // Analytic cross-checks: pair each classical-formula prediction (computed
  // up front from Geant4 cross sections) with this run's measured tally, and
  // emit the gap. This is the "classical formula vs Geant4-statistical result"
  // comparison surface.
  if (options_.analyticChecks && !options_.analyticChecks->empty()) {
    auto checks = nlohmann::json::array();
    bool allWithinTolerance = true;
    for (const auto& check : *options_.analyticChecks) {
      double measured = 0.0;
      if (check.measuredField == "primaries_uncollided_fraction") {
        measured = uncollidedFraction;
      } else if (check.measuredField == "primaries_transmitted_fraction") {
        measured = transmittedFraction;
      } else if (check.measuredField == "primary_mean_track_length_mm") {
        measured = primaryMeanTrackLengthMm;
      } else if (check.measuredField == "primaries_photoelectric_first_fraction") {
        measured = photoelectricFirstFraction;
      } else if (check.measuredField == "primaries_compton_first_mean_transfer_fraction") {
        measured = comptonMeanTransfer;
      } else if (check.measuredField == "primaries_pair_first_fraction") {
        measured = pairFirstFraction;
      } else if (check.measuredField == "primaries_photonuclear_first_fraction") {
        measured = photonuclearFirstFraction;
      }
      const double predicted = check.predictedValue;
      const double delta = measured - predicted;
      const double relativeError =
          std::abs(predicted) > 1.0e-12 ? std::abs(delta) / std::abs(predicted) : 0.0;
      // A prediction of exactly zero (e.g. pair production below 2 m_e c^2) has
      // no relative scale: it is satisfied only by a measurement of exactly zero.
      const bool zeroPrediction = std::abs(predicted) <= 1.0e-12;
      const bool withinTolerance =
          check.available &&
          (zeroPrediction ? std::abs(delta) <= 1.0e-12
                          : (check.toleranceRel <= 0.0 || relativeError <= check.toleranceRel));
      if (check.available && !withinTolerance) {
        allWithinTolerance = false;
      }
      nlohmann::json entry;
      entry["type"] = check.type;
      entry["label"] = check.label;
      entry["available"] = check.available;
      entry["formula"] = check.formula;
      entry["note"] = check.note;
      entry["particle"] = check.particle;
      entry["material"] = check.material;
      entry["energy_mev"] = check.energyMeV;
      entry["path_length_mm"] = check.pathLengthMm;
      entry["measured_field"] = check.measuredField;
      // classical_predicted = expected from the closed-form formula;
      // geant4_measured = this run's Monte-Carlo statistical tally.
      entry["classical_predicted"] = predicted;
      entry["geant4_measured"] = measured;
      entry["delta"] = delta;
      entry["relative_error"] = relativeError;
      entry["tolerance_rel"] = check.toleranceRel;
      entry["within_tolerance"] = withinTolerance;
      if (check.type == "beer_lambert") {
        entry["mu_total_per_mm"] = check.muTotalPerMm;
        entry["mu_photoelectric_per_mm"] = check.muPhotoElectricPerMm;
        entry["mu_compton_per_mm"] = check.muComptonPerMm;
        entry["mu_rayleigh_per_mm"] = check.muRayleighPerMm;
        entry["mu_pair_per_mm"] = check.muPairPerMm;
        entry["mu_photonuclear_per_mm"] = check.muPhotonuclearPerMm;
        entry["mean_free_path_mm"] = check.meanFreePathMm;
      } else if (check.type == "csda_range") {
        entry["csda_range_mm"] = check.csdaRangeMm;
        entry["stopping_power_mev_per_mm"] = check.stoppingPowerMeVPerMm;
        entry["primaries_emitted"] = primariesEmitted;
        entry["primaries_absorbed"] = primariesAbsorbed;
        entry["primaries_transmitted"] = primariesTransmitted;
      } else if (check.type == "photo_fraction") {
        entry["mu_total_per_mm"] = check.muTotalPerMm;
        entry["mu_photoelectric_per_mm"] = check.muPhotoElectricPerMm;
        entry["mu_compton_per_mm"] = check.muComptonPerMm;
        entry["mu_rayleigh_per_mm"] = check.muRayleighPerMm;
        entry["mu_pair_per_mm"] = check.muPairPerMm;
        entry["mu_photonuclear_per_mm"] = check.muPhotonuclearPerMm;
        entry["primaries_first_interaction"] = primariesFirstInteraction;
        entry["primaries_photoelectric_first"] = primariesPhotoelectricFirst;
      } else if (check.type == "compton_energy_transfer") {
        entry["mu_total_per_mm"] = check.muTotalPerMm;
        entry["mu_compton_per_mm"] = check.muComptonPerMm;
        entry["klein_nishina_mean_transfer_fraction"] = check.kleinNishinaMeanTransferFraction;
        entry["compton_edge_fraction"] = check.comptonEdgeFraction;
        entry["primaries_first_interaction"] = primariesFirstInteraction;
        entry["primaries_compton_first"] = primariesComptonFirst;
        entry["measured_stderr"] = comptonTransferStderr;
        entry["z_score"] = comptonTransferStderr > 0.0 ? delta / comptonTransferStderr : 0.0;
        entry["measured_max_transfer_fraction"] = comptonMaxTransfer;
        // Binned spectrum shape: Pearson chi^2 of the measured u = T/T_max
        // histogram against the Klein-Nishina bin probabilities. Bins with an
        // expected count below 5 are pooled into their neighbour so the chi^2
        // approximation holds; dof = pooled bins - 1 (the total is fixed).
        const auto& probabilities = check.kleinNishinaTransferBinProbabilities;
        entry["transfer_histogram_bins"] = static_cast<int>(probabilities.size());
        entry["klein_nishina_bin_probabilities"] = probabilities;
        entry["measured_transfer_histogram"] = comptonTransferHistogram;
        if (primariesComptonFirst > 0) {
          const auto shape =
              sim::klein_nishina::pooledPearsonChi2(comptonTransferHistogram, probabilities);
          if (shape.valid) {
            entry["transfer_histogram_entries"] = shape.entries;
            entry["transfer_histogram_chi2"] = shape.chi2;
            entry["transfer_histogram_dof"] = shape.dof;
          }
        }
        // Angular distribution from the photon's momentum direction, read
        // independently of its energy loss: KN <cos theta> with a z-score, the
        // binned dsigma/dcos(theta) chi^2, and the free-electron energy-angle
        // closure |E'/E - 1/(1+eps(1-cos theta))| (zero up to rounding for
        // G4KleinNishinaCompton; Doppler-broadened models would break it).
        const auto& cosProbabilities = check.kleinNishinaCosThetaBinProbabilities;
        entry["klein_nishina_mean_cos_theta"] = check.kleinNishinaMeanCosTheta;
        entry["measured_mean_cos_theta"] = comptonMeanCos;
        entry["measured_cos_theta_stderr"] = comptonCosStderr;
        entry["cos_theta_z_score"] =
            comptonCosStderr > 0.0 ? (comptonMeanCos - check.kleinNishinaMeanCosTheta) /
                                         comptonCosStderr
                                   : 0.0;
        entry["measured_max_kinematic_residual"] = comptonMaxKinematicResidual;
        // Energy balance E = E' + sum T + deposit of the same scatters (sim/EnergyBalance.hpp).
        entry["energy_balance_samples"] = energyBalanceSamples;
        entry["measured_max_energy_balance_residual"] =
            energyBalanceSamples > 0 ? comptonEnergyBalanceResidualMax_.GetValue() : 0.0;
        // Momentum balance k = k' + p of the scatters whose products are all tracks.
        entry["momentum_balance_samples"] = momentumBalanceSamples;
        entry["measured_max_momentum_balance_residual"] =
            momentumBalanceSamples > 0 ? comptonMomentumBalanceResidualMax_.GetValue() : 0.0;
        entry["cos_theta_histogram_bins"] = static_cast<int>(cosProbabilities.size());
        entry["klein_nishina_cos_theta_bin_probabilities"] = cosProbabilities;
        entry["measured_cos_theta_histogram"] = comptonCosHistogram;
        if (comptonAngleCount > 0) {
          const auto angular =
              sim::klein_nishina::pooledPearsonChi2(comptonCosHistogram, cosProbabilities);
          if (angular.valid) {
            entry["cos_theta_histogram_entries"] = angular.entries;
            entry["cos_theta_histogram_chi2"] = angular.chi2;
            entry["cos_theta_histogram_dof"] = angular.dof;
          }
        }
      } else if (check.type == "pair_fraction") {
        entry["mu_total_per_mm"] = check.muTotalPerMm;
        entry["mu_photoelectric_per_mm"] = check.muPhotoElectricPerMm;
        entry["mu_compton_per_mm"] = check.muComptonPerMm;
        entry["mu_rayleigh_per_mm"] = check.muRayleighPerMm;
        entry["mu_pair_per_mm"] = check.muPairPerMm;
        entry["mu_photonuclear_per_mm"] = check.muPhotonuclearPerMm;
        entry["pair_threshold_mev"] = check.pairThresholdMeV;
        entry["below_pair_threshold"] = check.belowPairThreshold;
        entry["primaries_first_interaction"] = primariesFirstInteraction;
        entry["primaries_pair_first"] = primariesPairFirst;
        entry["primaries_photonuclear_first"] = primariesPhotonuclearFirst;
        // Binomial standard error of the measured fraction under the prediction.
        const double sigma =
            primariesFirstInteraction > 0
                ? std::sqrt(std::max(0.0, predicted * (1.0 - predicted)) /
                            static_cast<double>(primariesFirstInteraction))
                : 0.0;
        entry["binomial_sigma"] = sigma;
        entry["z_score"] = sigma > 0.0 ? delta / sigma : 0.0;
      } else if (check.type == "photonuclear_fraction") {
        entry["mu_total_per_mm"] = check.muTotalPerMm;
        entry["mu_photoelectric_per_mm"] = check.muPhotoElectricPerMm;
        entry["mu_compton_per_mm"] = check.muComptonPerMm;
        entry["mu_rayleigh_per_mm"] = check.muRayleighPerMm;
        entry["mu_pair_per_mm"] = check.muPairPerMm;
        entry["mu_photonuclear_per_mm"] = check.muPhotonuclearPerMm;
        entry["primaries_first_interaction"] = primariesFirstInteraction;
        entry["primaries_pair_first"] = primariesPairFirst;
        entry["primaries_photonuclear_first"] = primariesPhotonuclearFirst;
        const double sigma =
            primariesFirstInteraction > 0
                ? std::sqrt(std::max(0.0, predicted * (1.0 - predicted)) /
                            static_cast<double>(primariesFirstInteraction))
                : 0.0;
        entry["binomial_sigma"] = sigma;
        entry["z_score"] = sigma > 0.0 ? delta / sigma : 0.0;
        // Final-state references derived from Geant4's nuclear mass table: the
        // lowest neutron-emission threshold and the largest two-body neutron
        // edge over the material's isotopes, against the measured final state.
        if (check.photoneutronThresholdMeV > 0.0) {
          entry["photoneutron_threshold_mev"] = check.photoneutronThresholdMeV;
          entry["below_photoneutron_threshold"] = check.belowPhotoneutronThreshold;
          entry["neutron_edge_mev"] = check.neutronEdgeMeV;
          nlohmann::json channels = nlohmann::json::array();
          for (const auto& channel : check.photoneutronChannels) {
            channels.push_back({{"target", channel.target},
                                {"abundance", channel.abundance},
                                {"threshold_mev", channel.thresholdMeV},
                                {"open", channel.open},
                                {"neutron_edge_mev", channel.neutronEdgeMeV}});
          }
          entry["photoneutron_channels"] = channels;
        }
        if (photonuclearAnalysed > 0) {
          entry["final_state"] = photonuclearFinalState;
        }
      }
      checks.push_back(entry);
    }
    scores["analytic_checks"] = checks;
    scores["analytic_checks_within_tolerance"] = allWithinTolerance;
  }
  // Geant4 material-composition probes (opt-in): report what Geant4 knows about
  // every referenced material so scenarios/validators can compare against the
  // hook layer's own use of ctx.materials. Present only when requested, so other
  // scenarios' scores stay byte-identical.
  if (options_.materialProbes && !options_.materialProbes->empty()) {
    scores["material_probes"] = materialProbesToJson(*options_.materialProbes);
  }
  if (!featureScores_.empty()) {
    nlohmann::json featureStats = nlohmann::json::object();
    const auto featureCount = featureStatsCount_.GetValue();
    for (const auto& score : featureScores_) {
      const double sum = score.sum ? score.sum->GetValue() : 0.0;
      const double sumSq = score.sumSq ? score.sumSq->GetValue() : 0.0;
      const double mean = featureCount > 0 ? sum / static_cast<double>(featureCount) : 0.0;
      double variance = 0.0;
      if (featureCount > 1) {
        variance =
            (sumSq - (sum * sum / static_cast<double>(featureCount))) /
            static_cast<double>(featureCount - 1);
        variance = std::max(0.0, variance);
      }
      const double minValue =
          score.min && std::isfinite(score.min->GetValue()) ? score.min->GetValue() : 0.0;
      const double maxValue =
          score.max && std::isfinite(score.max->GetValue()) ? score.max->GetValue() : 0.0;
      nlohmann::json entry;
      entry["count"] = featureCount;
      entry["mean"] = mean;
      entry["variance"] = variance;
      entry["stddev"] = std::sqrt(variance);
      entry["min"] = minValue;
      entry["max"] = maxValue;
      featureStats[score.name] = entry;
    }
    scores["event_feature_stats"] = featureStats;
  }
  scores["n_events"] = activeNEvents_;
  if (options_.simulationBudget) {
    scores["requested_events"] = requestedEvents;
    scores["simulation_wall_seconds"] = simulationWallSeconds;
    scores["time_budget_seconds"] = cfg_.run.timeBudgetSeconds;
    scores["stop_reason"] = stopReason(requestedEvents);
  }
  if (options_.precisionTarget) {
    const auto& target = *options_.precisionTarget;
    const double achieved = target.relativeStderr();
    scores["requested_events"] = requestedEvents;
    scores["stop_reason"] = stopReason(requestedEvents);
    scores["precision_target"] = {
        {"schema", "trech_precision_target_v1"},
        {"tally", target.tally()},
        {"relative_stderr", target.target()},
        {"min_events", target.minEvents()},
        {"reached", target.reached()},
        {"events", target.events()},
        {target.fractionTally() ? "mean" : "mean_mev", target.mean()},
        // null before two events or with a zero mean (never a fake 0).
        {"achieved_relative_stderr", std::isfinite(achieved) ? nlohmann::json(achieved) : nlohmann::json()}};
    if (!target.volume().empty()) scores["precision_target"]["volume"] = target.volume();
  }
  if ((options_.simulationBudget || options_.precisionTarget) && cfg_.viz.enable) {
    writeVizSceneManifest(cfg_, options_, options_.outputDir, activeNEvents_, activeSeed_);
  }
  scores["seed"] = activeSeed_;
  scores["physics_list"] = options_.physicsList;
  scores["determinism_mode"] = determinismMode;
  scores["predictive_mode"] = predictiveMode;
  scores["hooks_enabled"] = hooksEnabled_;
  scores["hooks_registered"] = cfg_.hooks.registered;
  scores["hooks_guardrail_max_step_callbacks"] = hookMaxStepCallbacks_;
  scores["hooks_guardrail_max_emits_per_callback"] = hookMaxEmitsPerCallback_;
  scores["hooks_guardrail_max_emit_payload_bytes"] = hookMaxEmitPayloadBytes_;
  scores["hook_on_init_count"] = hookOnInitCount;
  scores["hook_on_run_start_count"] = hookOnRunStartCount;
  scores["hook_on_event_start_count"] = hookOnEventStartCount;
  scores["hook_on_step_count"] = hookOnStepCount;
  scores["hook_on_step_raw_count"] = hookOnStepRawCount;
  scores["hook_on_step_dropped_count"] = hookOnStepDroppedCount;
  scores["hook_on_event_end_count"] = hookOnEventEndCount;
  scores["hook_on_run_end_count"] = hookOnRunEndCount;
  {
    // Same conditional counters as provenance: only runs registering a track hook.
    ProvenanceRecord trackCounters;
    fillTrackHookCounters(trackCounters);
    if (trackCounters.hookTrackCallbacksActive) {
      scores["hooks_guardrail_max_track_callbacks"] = trackCounters.hooksGuardrailMaxTrackCallbacks;
      scores["hook_on_track_start_count"] = trackCounters.hookOnTrackStartCount;
      scores["hook_on_track_start_raw_count"] = trackCounters.hookOnTrackStartRawCount;
      scores["hook_on_track_start_dropped_count"] = trackCounters.hookOnTrackStartDroppedCount;
      scores["hook_on_track_end_count"] = trackCounters.hookOnTrackEndCount;
      scores["hook_on_track_end_raw_count"] = trackCounters.hookOnTrackEndRawCount;
      scores["hook_on_track_end_dropped_count"] = trackCounters.hookOnTrackEndDroppedCount;
    }
  }
  scores["hook_unknown_registered_count"] = hookUnknownRegisteredCount_;
  scores["hook_patch_count"] = hookPatchCount;
  scores["hook_emit_count"] = hookEmitCount;
  scores["hook_emit_dropped_count"] = hookEmitDroppedCount;
  scores["hook_predict_count"] = hookPredictCount;
  scores["hook_predict_out_of_domain_count"] = hookOutOfDomainCount;
  if (hookNonFiniteStepCount > 0) scores["hook_non_finite_step_count"] = hookNonFiniteStepCount;
  scores["models_loaded"] = options_.modelsLoaded;
  if (!options_.modelArtifactsJson.empty()) {
    scores["model_artifacts"] = nlohmann::json::parse(options_.modelArtifactsJson);
  }
  if (!activeLabScriptJson_.empty()) {
    scores["lab_script"] = nlohmann::json::parse(activeLabScriptJson_);
  }
  // Uniform precision reporting: the profile the scenario resolved plus the
  // axes it mapped onto it, each with its physics-agnostic role and whether it
  // is representation-only. Emitted only when a scenario declares a profile, so
  // existing runs keep their score shape. TRECH never claims one global
  // "quality" number: these axes are what actually changed.
  if (!cfg_.precision.profile.empty() || !cfg_.precision.axes.empty()) {
    scores["precision_profile"] = cfg_.precision.profile;
    if (!cfg_.precision.note.empty()) {
      scores["precision_note"] = cfg_.precision.note;
    }
    auto axes = nlohmann::json::array();
    for (const auto& axis : cfg_.precision.axes) {
      nlohmann::json entry;
      entry["name"] = axis.name;
      entry["role"] = axis.role;
      entry["control"] = axis.control;
      entry["unit"] = axis.unit;
      entry["value"] = axis.value;
      entry["baseline_value"] = axis.baselineValue;
      entry["representation_only"] = axis.representationOnly;
      entry["overridden"] = axis.overridden;
      axes.push_back(entry);
    }
    scores["precision_axes"] = axes;
  }
  scores["system_enabled"] = cfg_.system.enable;
  scores["system_mode"] = cfg_.system.mode;
  scores["system_frame"] = cfg_.system.frame;
  scores["system_ensemble"] = cfg_.system.ensemble;
  scores["system_volume_mm3"] = systemVolume.volumeMm3;
  scores["system_volume_source"] = systemVolume.source;
  scores["system_edep_mev_per_mm3"] = systemEdepDensity;
  scores["system_optical_track_length_mm_per_mm3"] = systemOpticalTrackLengthDensity;
  scores["system_optical_tracks_per_mm3"] = systemOpticalTracksDensity;
  scores["system_optical_steps_per_mm3"] = systemOpticalStepsDensity;
  scores["system_event_count"] = eventCount;
  scores["system_event_edep_mean_mev"] = eventEdepMeanMeV;
  scores["system_event_edep_variance_mev2"] = eventEdepVarianceMeV2;
  scores["system_event_edep_stddev_mev"] = eventEdepStddevMeV;
  scores["system_event_edep_stderr_mev"] = eventEdepShape.stderrMean;
  scores["system_event_edep_min_mev"] = eventEdepShape.minimum;
  scores["system_event_edep_max_mev"] = eventEdepShape.maximum;
  scores["system_event_edep_zero_fraction"] = eventEdepShape.zeroFraction;
  scores["system_event_edep_shape_defined"] = eventEdepShape.shapeDefined;
  if (eventEdepShape.shapeDefined) {
    scores["system_event_edep_skewness"] = eventEdepShape.skewness;
    scores["system_event_edep_excess_kurtosis"] = eventEdepShape.excessKurtosis;
  } else {
    scores["system_event_edep_skewness"] = nullptr;
    scores["system_event_edep_excess_kurtosis"] = nullptr;
  }
  // Multiplicity/track-length/species/per-volume shape fields are collected
  // here, merged into the scores record and copied verbatim into the run_end
  // provenance record (same keys and values in both files).
  nlohmann::json eventShapeScores = nlohmann::json::object();
  // One class of a per-species split: mean/stddev/stderr/min/max, zero fraction and, since
  // 2026-12-03, the shape (skewness, excess kurtosis; null when the shape is undefined).
  const auto speciesShapeJson = [](const sim::event_moments::Summary& shape,
                                   const std::string& unitSuffix, bool any) {
    return nlohmann::json{
        {"mean" + unitSuffix, shape.mean},
        {"stddev" + unitSuffix, shape.stddev},
        {"stderr" + unitSuffix, shape.stderrMean},
        {"min" + unitSuffix, any ? nlohmann::json(shape.minimum) : nlohmann::json()},
        {"max" + unitSuffix, any ? nlohmann::json(shape.maximum) : nlohmann::json()},
        {"zero_fraction", shape.zeroFraction},
        {"shape_defined", shape.shapeDefined},
        {"skewness", shape.shapeDefined ? nlohmann::json(shape.skewness) : nlohmann::json()},
        {"excess_kurtosis",
         shape.shapeDefined ? nlohmann::json(shape.excessKurtosis) : nlohmann::json()},
    };
  };
  const auto writeEventScalarShape = [&](const std::string& prefix,
                                        const std::string& unitSuffix,
                                        const sim::event_moments::Summary& shape,
                                        bool withDispersion) {
    const bool any = eventMultiplicityCount_.GetValue() > 0;
    auto& scores = eventShapeScores;
    scores[prefix + "_mean" + unitSuffix] = shape.mean;
    scores[prefix + "_stddev" + unitSuffix] = shape.stddev;
    scores[prefix + "_stderr" + unitSuffix] = shape.stderrMean;
    scores[prefix + "_min" + unitSuffix] = any ? nlohmann::json(shape.minimum) : nlohmann::json();
    scores[prefix + "_max" + unitSuffix] = any ? nlohmann::json(shape.maximum) : nlohmann::json();
    scores[prefix + "_zero_fraction"] = shape.zeroFraction;
    scores[prefix + "_shape_defined"] = shape.shapeDefined;
    scores[prefix + "_skewness"] =
        shape.shapeDefined ? nlohmann::json(shape.skewness) : nlohmann::json();
    scores[prefix + "_excess_kurtosis"] =
        shape.shapeDefined ? nlohmann::json(shape.excessKurtosis) : nlohmann::json();
    if (withDispersion) {
      const double dispersion = sim::event_moments::dispersionIndex(shape);
      scores[prefix + "_dispersion_index"] =
          std::isfinite(dispersion) ? nlohmann::json(dispersion) : nlohmann::json();
    }
  };
  writeEventScalarShape("system_event_secondaries", "", eventSecondaryShape, true);
  writeEventScalarShape("system_event_track_length", "_mm", eventTrackLengthShape, false);
  // Per-species split of the same events' secondaries (compact summary: the
  // full shape stays on the total). Counts are tracks with a non-zero parent
  // ID at their first step, so the species means sum to the secondary total
  // whenever every primary steps.
  {
    auto& scores = eventShapeScores;
    const bool any = eventMultiplicityCount_.GetValue() > 0;
    for (std::size_t i = 0; i < eventSecondarySpecies_.size(); ++i) {
      const auto shape =
          sim::event_moments::summarize(eventScalarSums(eventSecondarySpecies_[i]));
      const std::string prefix =
          "system_event_secondaries_" +
          std::string(sim::secondary_species::name(
              static_cast<sim::secondary_species::Species>(i)));
      scores[prefix + "_mean"] = shape.mean;
      scores[prefix + "_stddev"] = shape.stddev;
      scores[prefix + "_stderr"] = shape.stderrMean;
      scores[prefix + "_min"] = any ? nlohmann::json(shape.minimum) : nlohmann::json();
      scores[prefix + "_max"] = any ? nlohmann::json(shape.maximum) : nlohmann::json();
      scores[prefix + "_zero_fraction"] = shape.zeroFraction;
      // Shape since 2026-12-03, from the power sums the split already kept.
      scores[prefix + "_shape_defined"] = shape.shapeDefined;
      scores[prefix + "_skewness"] =
          shape.shapeDefined ? nlohmann::json(shape.skewness) : nlohmann::json();
      scores[prefix + "_excess_kurtosis"] =
          shape.shapeDefined ? nlohmann::json(shape.excessKurtosis) : nlohmann::json();
      const double dispersion = sim::event_moments::dispersionIndex(shape);
      scores[prefix + "_dispersion_index"] =
          std::isfinite(dispersion) ? nlohmann::json(dispersion) : nlohmann::json();
    }
    // Whole-event deposit and step length split by the stepping particle's
    // class (summary with shape since 2026-12-03; the class means sum to system_event_edep_mean_mev
    // and system_event_track_length_mean_mm).
    const auto classSplit =
        [&](const std::array<EventScalarAccumulables, sim::secondary_species::kCount>& split,
            const std::string& unitSuffix) {
          nlohmann::json out = nlohmann::json::object();
          for (std::size_t k = 0; k < split.size(); ++k) {
            const auto shape = sim::event_moments::summarize(eventScalarSums(split[k]));
            out[std::string(sim::secondary_species::name(
                static_cast<sim::secondary_species::Species>(k)))] =
                speciesShapeJson(shape, unitSuffix, any);
          }
          return out;
        };
    scores["system_event_edep_species"] = classSplit(eventEdepByClass_, "_mev");
    scores["system_event_track_length_species"] = classSplit(eventTrackLengthByClass_, "_mm");
  }
  // Per-volume event-deposit shape for `scoreEdep` volumes: the same Geant4
  // events' deposit in each volume (descriptive statistics, like the total).
  // mean_mev * system_event_count equals volume_edep_mev up to rounding.
  // Since 2026-11-12 the same volumes also report the per-event step length
  // taken in them (volume_event_track_length, mm) and the secondaries created
  // in them (volume_event_secondaries), both attributed by pre-step volume.
  if (!volumeScores_.empty()) {
    nlohmann::json perVolume = nlohmann::json::object();
    nlohmann::json perVolumeLength = nlohmann::json::object();
    nlohmann::json perVolumeSecondaries = nlohmann::json::object();
    const auto events = static_cast<double>(eventSummaryCount_.GetValue());
    const bool any = events > 0.0;
    const auto summarizeVolume = [&](const EventScalarAccumulables& acc) {
      sim::event_moments::PowerSums sums;
      sums.count = events;
      sums.sum1 = acc.sum1.GetValue();
      sums.sum2 = acc.sum2.GetValue();
      sums.sum3 = acc.sum3.GetValue();
      sums.sum4 = acc.sum4.GetValue();
      sums.zeroCount = static_cast<double>(acc.zeroCount.GetValue());
      sums.minimum = acc.minimum.GetValue();
      sums.maximum = acc.maximum.GetValue();
      return sim::event_moments::summarize(sums);
    };
    const auto shapeJson = [&](const sim::event_moments::Summary& shape,
                               const std::string& unitSuffix) {
      return nlohmann::json{
          {"mean" + unitSuffix, shape.mean},
          {"stddev" + unitSuffix, shape.stddev},
          {"stderr" + unitSuffix, shape.stderrMean},
          {"min" + unitSuffix, any ? nlohmann::json(shape.minimum) : nlohmann::json()},
          {"max" + unitSuffix, any ? nlohmann::json(shape.maximum) : nlohmann::json()},
          {"zero_fraction", shape.zeroFraction},
          {"shape_defined", shape.shapeDefined},
          {"skewness", shape.shapeDefined ? nlohmann::json(shape.skewness) : nlohmann::json()},
          {"excess_kurtosis",
           shape.shapeDefined ? nlohmann::json(shape.excessKurtosis) : nlohmann::json()},
      };
    };
    // Compact per-class split of a continuous per-volume quantity (deposit or
    // step length) by the stepping particle's class: the class means sum to the
    // volume's mean.
    const auto classSplitJson =
        [&](const std::array<std::unique_ptr<EventScalarAccumulables>,
                             sim::secondary_species::kCount>& split,
            const std::string& unitSuffix) {
          nlohmann::json out = nlohmann::json::object();
          for (std::size_t k = 0; k < split.size(); ++k) {
            if (!split[k]) {
              continue;
            }
            const auto shape = summarizeVolume(*split[k]);
            out[std::string(sim::secondary_species::name(
                static_cast<sim::secondary_species::Species>(k)))] =
                speciesShapeJson(shape, unitSuffix, any);
          }
          return out;
        };
    for (const auto& volume : volumeScores_) {
      if (volume.eventEdepMeV) {
        auto entry = shapeJson(summarizeVolume(*volume.eventEdepMeV), "_mev");
        entry["histogram"] = logHistogramJson(volume.eventEdepHistogram, "mev");
        entry["species"] = classSplitJson(volume.eventEdepSpecies, "_mev");
        perVolume[volume.name] = entry;
      }
      if (volume.eventTrackLengthMm) {
        auto entry = shapeJson(summarizeVolume(*volume.eventTrackLengthMm), "_mm");
        entry["histogram"] = logHistogramJson(volume.eventTrackLengthHistogram, "mm");
        entry["species"] = classSplitJson(volume.eventTrackLengthSpecies, "_mm");
        perVolumeLength[volume.name] = entry;
      }
      if (volume.eventSecondaries) {
        const auto shape = summarizeVolume(*volume.eventSecondaries);
        auto entry = shapeJson(shape, "");
        const double dispersion = sim::event_moments::dispersionIndex(shape);
        entry["dispersion_index"] =
            std::isfinite(dispersion) ? nlohmann::json(dispersion) : nlohmann::json();
        entry["histogram"] = multiplicityHistogramJson(volume.eventSecondaryHistogram);
        // Species split of the secondaries created here (compact summary, like
        // system_event_secondaries_<species>_*): the species means sum to `mean`.
        nlohmann::json species = nlohmann::json::object();
        for (std::size_t k = 0; k < volume.eventSecondarySpecies.size(); ++k) {
          if (!volume.eventSecondarySpecies[k]) {
            continue;
          }
          const auto split = summarizeVolume(*volume.eventSecondarySpecies[k]);
          const double splitDispersion = sim::event_moments::dispersionIndex(split);
          auto speciesEntry = speciesShapeJson(split, "", any);
          speciesEntry["dispersion_index"] = std::isfinite(splitDispersion)
                                                 ? nlohmann::json(splitDispersion)
                                                 : nlohmann::json();
          species[std::string(sim::secondary_species::name(
              static_cast<sim::secondary_species::Species>(k)))] = speciesEntry;
        }
        entry["species"] = species;
        perVolumeSecondaries[volume.name] = entry;
      }
    }
    if (!perVolume.empty()) {
      eventShapeScores["volume_event_edep"] = perVolume;
    }
    if (!perVolumeLength.empty()) {
      eventShapeScores["volume_event_track_length"] = perVolumeLength;
    }
    if (!perVolumeSecondaries.empty()) {
      eventShapeScores["volume_event_secondaries"] = perVolumeSecondaries;
    }
  }
  // Fixed-binning per-event histograms (integer counts, merge-order
  // independent). Only the populated span of bins is written; the zero /
  // underflow / overflow slots are always present so the counts sum to the
  // event count.
  eventShapeScores["system_event_edep_histogram"] =
      logHistogramJson(eventEdepHistogram_, "mev");
  eventShapeScores["system_event_track_length_histogram"] =
      logHistogramJson(eventTrackLengthHistogram_, "mm");
  eventShapeScores["system_event_secondaries_histogram"] =
      multiplicityHistogramJson(eventSecondaryHistogram_);
  // Per-species split of the same events' multiplicity, same bin layout. The
  // per-bin counts are not additive across species (each event lands in one
  // bin per species), but every species histogram counts every event.
  for (std::size_t i = 0; i < eventSecondarySpeciesHistogram_.size(); ++i) {
    eventShapeScores["system_event_secondaries_" +
                     std::string(sim::secondary_species::name(
                         static_cast<sim::secondary_species::Species>(i))) +
                     "_histogram"] =
        multiplicityHistogramJson(eventSecondarySpeciesHistogram_[i]);
  }
  scores.update(eventShapeScores);
  scores["multiscale_enabled"] = cfg_.multiscale.enable;
  scores["multiscale_method"] = cfg_.multiscale.method;
  scores["multiscale_mode"] = cfg_.multiscale.mode;
  scores["chemistry_enabled"] = cfg_.chemistry.enable;
  scores["chemistry_model"] = cfg_.chemistry.model;
  scores["chemistry_solver"] = cfg_.chemistry.solver;
  scores["dna_physics_enabled"] = options_.dnaPhysicsEnabled;
  scores["dna_physics_option"] = options_.dnaPhysicsOption;
  scores["dna_chemistry_enabled"] = options_.dnaChemistryEnabled;
  scores["dna_chemistry_option"] = options_.dnaChemistryOption;
  scores["nuclear_enabled"] = cfg_.nuclear.enable;
  scores["nuclear_cycle_count"] = cfg_.nuclear.enable
                                      ? static_cast<int>(nuclearCycles.size())
                                      : 0;
  scores["nuclear_consistent_cycle_count"] =
      cfg_.nuclear.enable ? nuclearConsistentCycleCount : 0;
  if (!nuclearCycles.empty()) {
    auto cycles = nlohmann::json::array();
    for (const auto& cycle : nuclearCycles) {
      cycles.push_back(nuclearCycleToJson(cycle));
    }
    scores["nuclear_cycles"] = cycles;
  }
  scores["stratify_enabled"] = cfg_.stratify.enable;
  scores["stratify_total_count"] = stratifyTotal;
  scores["stratify_predictable_count"] = stratifyPredictable;
  scores["stratify_exceptional_count"] = stratifyExceptional;
  scores["stratify_low_confidence_count"] = stratifyLowConfidence;
  scores["stratify_unclassified_count"] = stratifyUnclassified;
  scores["stratify_source_thresholds_count"] = stratifyThreshold;
  scores["stratify_source_model_count"] = stratifyModel;
  scores["stratify_source_unknown_count"] = stratifyUnknown;
  scores["stratify_model_path"] = cfg_.stratify.modelPath;
  scores["stratify_model_hash"] = stratifyModelHash;
  scores["stratify_model_hash_available"] = !stratifyModelHash.empty();

  if (options_.hookRuntime) {
    auto emitted = options_.hookRuntime->takeEmittedRecords();
    if (!emitted.empty()) {
      std::ofstream emitsOut(hookEmitsPath_, std::ios::app);
      for (const auto& emit : emitted) {
        nlohmann::json emitRecord;
        emitRecord["phase"] = "hook_emit";
        emitRecord["hook"] = emit.hook;
        emitRecord["event_id"] = emit.eventId;
        emitRecord["step_index"] = emit.stepIndex;
        emitRecord["tag"] = emit.tag;
        emitRecord["payload"] = parseEmitPayload(emit.payloadJson);
        emitsOut << emitRecord.dump() << '\n';
      }
    }
  }

  if (cfg_.viz.enable) {
    sim::VizRecorder::instance().flush();
    scores["viz_enabled"] = true;
    scores["viz_trajectories"] = sim::VizRecorder::instance().recordedTrajectoryCount();
    scores["viz_segments"] = sim::VizRecorder::instance().recordedSegmentCount();
    scores["viz_dropped"] = sim::VizRecorder::instance().droppedTrajectoryCount();
    scores["viz_capped"] = sim::VizRecorder::instance().cappedTrajectoryCount();
  }

  std::ofstream scoreOut(scoresPath_, std::ios::app);
  scoreOut << scores.dump() << '\n';

  ProvenanceRecord record;
  record.phase = "run_end";
  record.configJson = activeConfigJson_;
  record.configHash = hashConfigJson(record.configJson);
  record.geant4Version = resolveGeant4Version();
  record.physicsList = options_.physicsList;
  record.rngEngine = options_.rngEngine;
  record.cliArgs = options_.cliArgs;
  record.macroPath = options_.macroPath;
  record.outputDir = options_.outputDir;
  record.nEvents = activeNEvents_;
  record.requestedEvents = requestedEvents;
  record.timeBudgetSeconds = cfg_.run.timeBudgetSeconds;
  if (options_.precisionTarget) {
    const auto& target = *options_.precisionTarget;
    const double achieved = target.relativeStderr();
    nlohmann::json precision{
        {"relative_stderr", target.target()},
        {"min_events", target.minEvents()},
        {"reached", target.reached()},
        {"events", target.events()},
        {"achieved_relative_stderr",
         std::isfinite(achieved) ? nlohmann::json(achieved) : nlohmann::json()}};
    // Named only for a tally other than the total, so total-deposit records keep their bytes.
    if (target.namesTally()) precision["tally"] = target.tally();
    if (!target.volume().empty()) precision["volume"] = target.volume();
    record.precisionTargetJson = precision.dump();
  }
  if (options_.simulationBudget) {
    record.simulationWallSeconds = simulationWallSeconds;
  }
  if (options_.simulationBudget || options_.precisionTarget) {
    record.stopReason = stopReason(requestedEvents);
  }
  record.seed = activeSeed_;
  record.determinismMode = determinismMode;
  record.predictiveMode = predictiveMode;
  record.stratifyEnabled = cfg_.stratify.enable;
  record.stratifyModelPath = cfg_.stratify.modelPath;
  record.stratifyModelHash = stratifyModelHash;
  record.stratifyModelHashAvailable = !record.stratifyModelHash.empty();
  record.stratifyTotalCount = stratifyTotal;
  record.stratifyPredictableCount = stratifyPredictable;
  record.stratifyExceptionalCount = stratifyExceptional;
  record.stratifyLowConfidenceCount = stratifyLowConfidence;
  record.stratifyUnclassifiedCount = stratifyUnclassified;
  record.stratifySourceThresholdsCount = stratifyThreshold;
  record.stratifySourceModelCount = stratifyModel;
  record.stratifySourceUnknownCount = stratifyUnknown;
  record.hooksEnabled = hooksEnabled_;
  record.hooksMath = hooksEnabled_ ? trech_dmath_id() : "";
  // Written only for a non-QuickJS engine, so QuickJS runs keep their historical record shape.
  record.jsEngine = hooksEnabled_ && options_.hookRuntime &&
                            options_.hookRuntime->engine() != JsEngine::QuickJs
                        ? options_.hookRuntime->engineIdentity()
                        : "";
  record.exactScoreReduction = orderedOutput_;
  record.hooksRegistered = cfg_.hooks.registered;
  record.hooksGuardrailMaxStepCallbacks = hookMaxStepCallbacks_;
  record.hooksGuardrailMaxEmitsPerCallback = hookMaxEmitsPerCallback_;
  record.hooksGuardrailMaxEmitPayloadBytes = hookMaxEmitPayloadBytes_;
  record.hookOnInitCount = hookOnInitCount;
  record.hookOnRunStartCount = hookOnRunStartCount;
  record.hookOnEventStartCount = hookOnEventStartCount;
  record.hookOnStepCount = hookOnStepCount;
  record.hookOnStepRawCount = hookOnStepRawCount;
  record.hookOnStepDroppedCount = hookOnStepDroppedCount;
  record.hookOnEventEndCount = hookOnEventEndCount;
  record.hookOnRunEndCount = hookOnRunEndCount;
  fillTrackHookCounters(record);
  record.hookUnknownRegisteredCount = hookUnknownRegisteredCount_;
  record.hookPatchCount = hookPatchCount;
  record.hookEmitCount = hookEmitCount;
  record.hookEmitDroppedCount = hookEmitDroppedCount;
  record.hookPredictCount = hookPredictCount;
  record.hookOutOfDomainCount = hookOutOfDomainCount;
  record.hookNonFiniteStepCount = hookNonFiniteStepCount;
  record.modelsLoaded = options_.modelsLoaded;
  record.modelArtifactsJson = options_.modelArtifactsJson;
  record.labScriptJson = activeLabScriptJson_;
  record.scenarioSourcesJson = scenarioSourcesJson(options_, activeLabScriptJson_);
  if (options_.hookRuntime) record.pubchemInputsJson = options_.hookRuntime->pubchemInputsJson();
  record.precisionProfile = cfg_.precision.profile;
  record.precisionAxisCount = static_cast<int>(cfg_.precision.axes.size());
  record.nuclearEnabled = cfg_.nuclear.enable;
  record.nuclearCycleCount = cfg_.nuclear.enable
                                 ? static_cast<int>(nuclearCycles.size())
                                 : 0;
  record.nuclearConsistentCycleCount =
      cfg_.nuclear.enable ? nuclearConsistentCycleCount : 0;
  record.systemEventCount = eventCount;
  record.systemEventEdepMeanMeV = eventEdepMeanMeV;
  record.systemEventEdepVarianceMeV2 = eventEdepVarianceMeV2;
  record.systemEventEdepStddevMeV = eventEdepStddevMeV;
  record.systemEventShapeRecorded = true;
  record.systemEventEdepStderrMeV = eventEdepShape.stderrMean;
  record.systemEventEdepMinMeV = eventEdepShape.minimum;
  record.systemEventEdepMaxMeV = eventEdepShape.maximum;
  record.systemEventEdepZeroFraction = eventEdepShape.zeroFraction;
  record.systemEventEdepShapeDefined = eventEdepShape.shapeDefined;
  record.systemEventShapeJson = eventShapeScores.dump();
  record.systemEventEdepSkewness = eventEdepShape.skewness;
  record.systemEventEdepExcessKurtosis = eventEdepShape.excessKurtosis;
  copyGeometryIssues(options_, record);
  record.configUnknownKeys = cfg_.unknownKeys;
  record.hookPatchIgnoredPaths = activeHookInit_.ignoredPatchPaths;
  sim::g4trace::runEnded(run, activeNEvents_);
  if (!lawChecks.empty()) {
    std::string audit = options_.formalAuditPath;
    if (audit.empty())
      if (const char* env = std::getenv("TRECH_FORMAL_AUDIT")) audit = env;
    record.formalJson = formal::provenanceBlock(lawChecks, audit).dump();
  }
  // Observation-only: closes this batch's trace summary and stores its reference (null when off).
  if (const auto traceRef = trace::batchSummary(activeRunId_); !traceRef.is_null()) {
    record.traceJson = traceRef.dump();
  }
  provenance_.write(record);
}

void TrechRunAction::AddEnergyDeposit(G4double edep) {
  totalEdep_ += edep;
}

namespace {
// Clamp a species class index into the reporting bins; unknown or negative
// classes fall into "other", matching secondary_species::name.
std::size_t speciesSlot(int species) {
  return species < 0 ? static_cast<std::size_t>(sim::secondary_species::kOther)
                     : std::min(static_cast<std::size_t>(species),
                                static_cast<std::size_t>(sim::secondary_species::kOther));
}
} // namespace

void TrechRunAction::AddVolumeEnergyDeposit(const std::string& volumeName, G4double edep,
                                            int stepSpecies) {
  const auto it = volumeScoreIndex_.find(volumeName);
  if (it != volumeScoreIndex_.end()) {
    AddVolumeEnergyDeposit(static_cast<int>(it->second), edep, stepSpecies);
  }
}

void TrechRunAction::AddVolumeEnergyDeposit(int volumeIndex, G4double edep, int stepSpecies) {
  if (volumeIndex < 0 || static_cast<std::size_t>(volumeIndex) >= volumeScores_.size()) {
    return;
  }
  const auto index = static_cast<std::size_t>(volumeIndex);
  auto& score = volumeScores_[index];
  if (score.edep) {
    *(score.edep) += edep;
  }
  if (index < volumeEventEdepMeV_.size()) {
    volumeEventEdepMeV_[index] += edep / MeV;
  }
  if (index < volumeEventEdepSpecies_.size()) {
    volumeEventEdepSpecies_[index][speciesSlot(stepSpecies)] += edep / MeV;
  }
}

int TrechRunAction::VolumeScoreIndex(const G4VPhysicalVolume* volume) {
  return volumeIndexByPlacement_.lookup(volume);
}

void TrechRunAction::AddVolumeStep(const std::string& volumeName, G4double stepLength,
                                   int stepSpecies, int createdSpecies) {
  const auto it = volumeScoreIndex_.find(volumeName);
  if (it != volumeScoreIndex_.end()) {
    AddVolumeStep(static_cast<int>(it->second), stepLength, stepSpecies, createdSpecies);
  }
}

void TrechRunAction::AddVolumeStep(int volumeIndex, G4double stepLength, int stepSpecies,
                                   int createdSpecies) {
  if (volumeIndex < 0) {
    return;
  }
  const auto index = static_cast<std::size_t>(volumeIndex);
  if (index < volumeEventTrackLengthMm_.size()) {
    volumeEventTrackLengthMm_[index] += stepLength / mm;
  }
  if (index < volumeEventTrackLengthSpecies_.size()) {
    volumeEventTrackLengthSpecies_[index][speciesSlot(stepSpecies)] += stepLength / mm;
  }
  if (createdSpecies >= 0 && index < volumeEventSecondaries_.size()) {
    volumeEventSecondaries_[index] += 1.0;
    if (index < volumeEventSecondarySpecies_.size()) {
      volumeEventSecondarySpecies_[index][speciesSlot(createdSpecies)] += 1.0;
    }
  }
}

void TrechRunAction::AddOpticalPhotonStep(G4double stepLength) {
  opticalPhotonSteps_ += 1;
  opticalPhotonTrackLength_ += stepLength;
}

void TrechRunAction::AddOpticalPhotonTrack() {
  opticalPhotonTracks_ += 1;
}

void TrechRunAction::AddPrimaryEmitted() {
  primariesEmittedCount_ += 1;
}

long long TrechRunAction::PrimariesTransmittedLocal() const {
  return primariesTransmittedCount_.GetValue();
}

long long TrechRunAction::PrimariesUncollidedLocal() const {
  return primariesUncollidedCount_.GetValue();
}

void TrechRunAction::AddPrimaryTransmitted() {
  primariesTransmittedCount_ += 1;
}

void TrechRunAction::AddPrimaryAbsorbed() {
  primariesAbsorbedCount_ += 1;
}

void TrechRunAction::AddPrimaryUncollided() {
  primariesUncollidedCount_ += 1;
}

void TrechRunAction::AddPrimaryTrackLength(G4double stepLength) {
  primaryTrackLength_ += stepLength;
}

void TrechRunAction::AddPrimaryFirstInteraction(G4int emSubType, G4double transferFraction,
                                                G4int transferBin, G4double cosTheta,
                                                G4double kinematicResidual,
                                                G4double energyBalanceResidual,
                                                G4double momentumResidual,
                                                G4double momentumTolerance) {
  primariesFirstInteractionCount_ += 1;
  if (emSubType == fPhotoElectricEffect) {
    primariesPhotoelectricFirstCount_ += 1;
  } else if (emSubType == fComptonScattering) {
    primariesComptonFirstCount_ += 1;
    if (!std::isnan(energyBalanceResidual)) {
      comptonEnergyBalanceCount_ += 1;
      if (!(energyBalanceResidual <= sim::energy_balance::kRelativeTolerance)) {
        comptonEnergyBalanceViolations_ += 1;
      }
      if (energyBalanceResidual > comptonEnergyBalanceResidualMax_.GetValue()) {
        comptonEnergyBalanceResidualMax_ = energyBalanceResidual;  // per-thread; kMaximum merge
      }
    }
    if (!std::isnan(momentumResidual)) {
      comptonMomentumBalanceCount_ += 1;
      if (!(momentumResidual <= momentumTolerance)) {
        comptonMomentumBalanceViolations_ += 1;
      }
      if (momentumTolerance > comptonMomentumBalanceToleranceMax_.GetValue()) {
        comptonMomentumBalanceToleranceMax_ = momentumTolerance;  // per-thread; kMaximum merge
      }
      if (momentumResidual > comptonMomentumBalanceResidualMax_.GetValue()) {
        comptonMomentumBalanceResidualMax_ = momentumResidual;  // per-thread; kMaximum merge
      }
    }
    comptonFirstTransferSum_ += transferFraction;
    comptonFirstTransferSumSq_ += transferFraction * transferFraction;
    if (transferFraction > comptonFirstTransferMax_.GetValue()) {
      comptonFirstTransferMax_ = transferFraction;  // per-thread; kMaximum merge
    }
    if (transferBin >= 0 &&
        transferBin < static_cast<G4int>(comptonFirstTransferHistogram_.size())) {
      *comptonFirstTransferHistogram_[static_cast<std::size_t>(transferBin)] += 1;
    }
    const G4int cosBin = sim::klein_nishina::cosThetaHistogramBin(cosTheta);
    if (cosBin >= 0 && cosBin < static_cast<G4int>(comptonFirstCosHistogram_.size())) {
      comptonFirstAngleCount_ += 1;
      comptonFirstCosSum_ += cosTheta;
      comptonFirstCosSumSq_ += cosTheta * cosTheta;
      *comptonFirstCosHistogram_[static_cast<std::size_t>(cosBin)] += 1;
      if (kinematicResidual > comptonFirstKinematicResidualMax_.GetValue()) {
        comptonFirstKinematicResidualMax_ = kinematicResidual;  // per-thread; kMaximum merge
      }
    }
  } else if (emSubType == fGammaConversion) {
    primariesPairFirstCount_ += 1;
  } else if (emSubType == fHadronInelastic) {
    primariesPhotonuclearFirstCount_ += 1;
  }
}

void TrechRunAction::AddStepEnergyBalance(const std::string& process, bool hadronic,
                                          bool accountable, bool violated, bool stoppedInMedium,
                                          double relativeResidual, double absoluteResidualMeV,
                                          double restMassReleasedMeV, const std::string& reason) {
  stepEnergyBalance_.add(process, hadronic, accountable, violated, stoppedInMedium,
                         relativeResidual, absoluteResidualMeV, restMassReleasedMeV, reason);
}

void TrechRunAction::AddPhotonuclearFinalState(const PhotonuclearFinalState& state) {
  photonuclearFinalStateCount_ += 1;
  if (!state.targetMatched) {
    photonuclearTargetUnmatchedCount_ += 1;
  }
  photonuclearNeutronCount_ += state.neutrons;
  photonuclearProtonCount_ += state.protons;
  photonuclearAlphaCount_ += state.alphas;
  photonuclearGammaCount_ += state.gammas;
  photonuclearOtherCount_ += state.others;
  if (std::isfinite(state.energyClosure)) {
    photonuclearEnergyClosureSum_ += state.energyClosure;
    const double absClosure = std::abs(state.energyClosure);
    if (absClosure > photonuclearEnergyClosureAbsMax_.GetValue()) {
      photonuclearEnergyClosureAbsMax_ = absClosure;  // per-thread; kMaximum merge
    }
  }
  if (state.momentumClosure > photonuclearMomentumClosureMax_.GetValue()) {
    photonuclearMomentumClosureMax_ = state.momentumClosure;
  }
  if (state.neutronKineticMax > photonuclearNeutronKineticMax_.GetValue()) {
    photonuclearNeutronKineticMax_ = state.neutronKineticMax;
  }
  if (state.edgeTested > 0) {
    photonuclearEdgeTestedCount_ += state.edgeTested;
    if (state.edgeExcessMax > photonuclearEdgeExcessMax_.GetValue()) {
      photonuclearEdgeExcessMax_ = state.edgeExcessMax;
    }
  }
  const int bin = sim::photonuclear::neutronMultiplicityBin(state.neutrons);
  if (bin >= 0 && bin < static_cast<int>(photonuclearNeutronMultiplicity_.size())) {
    *photonuclearNeutronMultiplicity_[static_cast<std::size_t>(bin)] += 1;
  }
}

double TrechRunAction::ClosedEventVolumeEdepMeV(const std::string& volume) const {
  const auto found = volumeScoreIndex_.find(volume);
  if (found == volumeScoreIndex_.end() || found->second >= closedEventVolumeEdepMeV_.size()) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  return closedEventVolumeEdepMeV_[found->second];
}

void TrechRunAction::RecordEventSummary(G4double eventEdep) {
  eventSummaryCount_ += 1;
  const auto edepMeV = eventEdep / MeV;
  eventEdepSumMeV_ += edepMeV;
  eventEdepSqSumMeV2_ += (edepMeV * edepMeV);
  eventEdepCubeSumMeV3_ += (edepMeV * edepMeV * edepMeV);
  eventEdepQuartSumMeV4_ += (edepMeV * edepMeV * edepMeV * edepMeV);
  if (edepMeV == 0.0) {
    eventEdepZeroCount_ += 1;
  }
  if (edepMeV < eventEdepMinMeV_.GetValue()) {
    eventEdepMinMeV_ = edepMeV;
  }
  if (edepMeV > eventEdepMaxMeV_.GetValue()) {
    eventEdepMaxMeV_ = edepMeV;
  }
  {
    const auto slot = static_cast<std::size_t>(sim::event_histogram::depositSlot(edepMeV));
    if (slot < eventEdepHistogram_.size()) {
      *eventEdepHistogram_[slot] += 1;
    }
  }
  // Close this event's per-volume deposits (same event count as above).
  closedEventVolumeEdepMeV_.assign(volumeEventEdepMeV_.begin(), volumeEventEdepMeV_.end());
  for (std::size_t i = 0; i < volumeScores_.size() && i < volumeEventEdepMeV_.size(); ++i) {
    if (volumeScores_[i].eventEdepMeV) {
      volumeScores_[i].eventEdepMeV->Add(volumeEventEdepMeV_[i]);
    }
    const auto slot =
        static_cast<std::size_t>(sim::event_histogram::logSlot(volumeEventEdepMeV_[i]));
    if (slot < volumeScores_[i].eventEdepHistogram.size()) {
      *volumeScores_[i].eventEdepHistogram[slot] += 1;
    }
    volumeEventEdepMeV_[i] = 0.0;
  }
  const auto flush = [](std::vector<G4double>& buffer, std::size_t i,
                        EventScalarAccumulables* acc,
                        std::vector<std::unique_ptr<G4Accumulable<G4int>>>& slots, int slot) {
    if (acc) {
      acc->Add(buffer[i]);
    }
    if (slot >= 0 && static_cast<std::size_t>(slot) < slots.size()) {
      *slots[static_cast<std::size_t>(slot)] += 1;
    }
    buffer[i] = 0.0;
  };
  for (std::size_t i = 0; i < volumeScores_.size(); ++i) {
    auto& volume = volumeScores_[i];
    if (i < volumeEventTrackLengthMm_.size()) {
      flush(volumeEventTrackLengthMm_, i, volume.eventTrackLengthMm.get(),
            volume.eventTrackLengthHistogram,
            sim::event_histogram::trackLengthSlot(volumeEventTrackLengthMm_[i]));
    }
    if (i < volumeEventSecondaries_.size()) {
      flush(volumeEventSecondaries_, i, volume.eventSecondaries.get(),
            volume.eventSecondaryHistogram,
            sim::event_histogram::multiplicitySlot(volumeEventSecondaries_[i]));
    }
    const auto flushSplit =
        [i](std::vector<std::array<G4double, sim::secondary_species::kCount>>& buffers,
            std::array<std::unique_ptr<EventScalarAccumulables>, sim::secondary_species::kCount>&
                split) {
          if (i >= buffers.size()) {
            return;
          }
          auto& values = buffers[i];
          for (std::size_t k = 0; k < values.size(); ++k) {
            if (split[k]) {
              split[k]->Add(values[k]);
            }
            values[k] = 0.0;
          }
        };
    flushSplit(volumeEventSecondarySpecies_, volume.eventSecondarySpecies);
    flushSplit(volumeEventEdepSpecies_, volume.eventEdepSpecies);
    flushSplit(volumeEventTrackLengthSpecies_, volume.eventTrackLengthSpecies);
  }
}

TrechRunAction::EventScalarAccumulables::EventScalarAccumulables()
    : zeroCount(0),
      minimum(std::numeric_limits<double>::max(), G4MergeMode::kMinimum),
      maximum(std::numeric_limits<double>::lowest(), G4MergeMode::kMaximum) {}

void TrechRunAction::EventScalarAccumulables::Add(G4double value) {
  const G4double v2 = value * value;
  sum1 += value;
  sum2 += v2;
  sum3 += v2 * value;
  sum4 += v2 * v2;
  if (value == 0.0) {
    zeroCount += 1;
  }
  if (value < minimum.GetValue()) {
    minimum = value;
  }
  if (value > maximum.GetValue()) {
    maximum = value;
  }
}

void TrechRunAction::EventScalarAccumulables::Register(G4AccumulableManager* manager, bool exact) {
  sum1.Register(manager, exact);
  sum2.Register(manager, exact);
  sum3.Register(manager, exact);
  sum4.Register(manager, exact);
  manager->Register(zeroCount);
  manager->Register(minimum);
  manager->Register(maximum);
}

void TrechRunAction::RecordEventMultiplicity(G4double secondaryCount,
                                             G4double trackLengthMm) {
  eventMultiplicityCount_ += 1;
  eventSecondaryCount_.Add(secondaryCount);
  eventTrackLengthMm_.Add(trackLengthMm);
  const auto slot = static_cast<std::size_t>(sim::event_histogram::multiplicitySlot(secondaryCount));
  if (slot < eventSecondaryHistogram_.size()) {
    *eventSecondaryHistogram_[slot] += 1;
  }
  const auto lengthSlot =
      static_cast<std::size_t>(sim::event_histogram::trackLengthSlot(trackLengthMm));
  if (lengthSlot < eventTrackLengthHistogram_.size()) {
    *eventTrackLengthHistogram_[lengthSlot] += 1;
  }
}

void TrechRunAction::RecordEventSecondarySpecies(
    const std::array<int, sim::secondary_species::kCount>& counts) {
  for (std::size_t i = 0; i < counts.size(); ++i) {
    eventSecondarySpecies_[i].Add(static_cast<G4double>(counts[i]));
    const auto slot = static_cast<std::size_t>(
        sim::event_histogram::multiplicitySlot(static_cast<double>(counts[i])));
    if (slot < eventSecondarySpeciesHistogram_[i].size()) {
      *eventSecondarySpeciesHistogram_[i][slot] += 1;
    }
  }
}

void TrechRunAction::RecordEventClassSplit(
    const std::array<double, sim::secondary_species::kCount>& edepMeV,
    const std::array<double, sim::secondary_species::kCount>& lengthMm) {
  for (std::size_t k = 0; k < edepMeV.size(); ++k) {
    eventEdepByClass_[k].Add(edepMeV[k]);
    eventTrackLengthByClass_[k].Add(lengthMm[k]);
  }
}

void TrechRunAction::RecordEventFeatureVector(const ml::EventFeatures& features) {
  const auto values = ml::FeaturePipeline{}.ToVector(features);
  if (values.size() == featureScores_.size()) {
    featureStatsCount_ += 1;
    for (std::size_t i = 0; i < values.size(); ++i) {
      const auto value = static_cast<G4double>(values[i]);
      if (featureScores_[i].sum) {
        *featureScores_[i].sum += value;
      }
      if (featureScores_[i].sumSq) {
        *featureScores_[i].sumSq += value * value;
      }
      if (featureScores_[i].min) {
        *featureScores_[i].min = std::min(featureScores_[i].min->GetValue(), value);
      }
      if (featureScores_[i].max) {
        *featureScores_[i].max = std::max(featureScores_[i].max->GetValue(), value);
      }
    }
  }
  if (!eventStats_) {
    return;
  }
  std::lock_guard<std::mutex> lock(eventStatsMutex_);
  eventStats_->update(features);
}

void TrechRunAction::AddStratifyResult(const ml::StratifyResult& result) {
  if (!cfg_.stratify.enable) {
    return;
  }
  stratifyTotalCount_ += 1;
  if (result.label == cfg_.stratify.labelPredictable) {
    stratifyPredictableCount_ += 1;
  } else if (result.label == cfg_.stratify.labelExceptional) {
    stratifyExceptionalCount_ += 1;
  } else {
    stratifyUnclassifiedCount_ += 1;
  }

  if (result.source == "thresholds") {
    stratifyThresholdCount_ += 1;
  } else if (result.source == "model") {
    stratifyModelCount_ += 1;
  } else {
    stratifySourceUnknownCount_ += 1;
  }
}

void TrechRunAction::RecordHookOnInit() {
  // onInit runs in the CLI before construction, or once per lab script (re)load.
  if (hookOnInitEnabled_ && activeHookInit_.dispatched) {
    hookOnInitCount_ += 1;
  }
}

void TrechRunAction::RecordHookOnRunStart() {
  if (hookOnRunStartEnabled_) {
    hookOnRunStartCount_ += 1;
  }
}

void TrechRunAction::RecordHookOnEventStart() {
  if (hookOnEventStartEnabled_) {
    hookOnEventStartCount_ += 1;
  }
}

bool TrechRunAction::RecordHookOnStep() {
  if (hookOnStepEnabled_) {
    hookOnStepRawCount_ += 1;
    return hookOnStepRawCount_.GetValue() <= hookMaxStepCallbacks_;
  }
  return false;
}

bool TrechRunAction::RecordHookOnTrackStart() {
  if (hookOnTrackStartEnabled_) {
    hookOnTrackStartRawCount_ += 1;
    return hookOnTrackStartRawCount_.GetValue() <= hookMaxTrackCallbacks_;
  }
  return false;
}

bool TrechRunAction::RecordHookOnTrackEnd() {
  if (hookOnTrackEndEnabled_) {
    hookOnTrackEndRawCount_ += 1;
    return hookOnTrackEndRawCount_.GetValue() <= hookMaxTrackCallbacks_;
  }
  return false;
}

void TrechRunAction::RecordHookOnEventEnd() {
  if (hookOnEventEndEnabled_) {
    hookOnEventEndCount_ += 1;
  }
}

void TrechRunAction::RecordHookOnRunEnd() {
  if (hookOnRunEndEnabled_) {
    hookOnRunEndCount_ += 1;
  }
}

HookInferenceCounts TrechRunAction::DispatchHook(const std::string& hookName, int eventId, int stepIndex,
                                 double stepEdepMeV, double stepLengthMm,
                                 double eventEdepMeV,
                                 double eventTotalTrackLengthMm,
                                 int eventTotalStepCount,
                                 int eventTotalTrackCount,
                                 int eventOpticalPhotonSteps,
                                 int eventOpticalPhotonTracks,
                                 double eventOpticalPhotonTrackLengthMm) {
  if (!options_.hookRuntime) {
    return {};
  }
  HookRuntimeContext context;
  context.eventId = eventId;
  context.stepIndex = stepIndex;
  context.stepEdepMeV = stepEdepMeV;
  context.stepLengthMm = stepLengthMm;
  context.eventEdepMeV = eventEdepMeV;
  context.eventTotalTrackLengthMm = eventTotalTrackLengthMm;
  context.eventTotalStepCount = eventTotalStepCount;
  context.eventTotalTrackCount = eventTotalTrackCount;
  context.eventOpticalPhotonSteps = eventOpticalPhotonSteps;
  context.eventOpticalPhotonTracks = eventOpticalPhotonTracks;
  context.eventOpticalPhotonTrackLengthMm = eventOpticalPhotonTrackLengthMm;
  return dispatchHookContext(hookName, context);
}

HookInferenceCounts TrechRunAction::DispatchStepHook(const HookRuntimeContext& stepDetail) {
  if (!options_.hookRuntime) {
    return {};
  }
  HookRuntimeContext context = stepDetail;
  context.hasStepDetail = true;
  return dispatchHookContext("onStep", context);
}

HookInferenceCounts TrechRunAction::DispatchTrackHook(const std::string& hookName,
                                                      const HookRuntimeContext& trackDetail) {
  if (!options_.hookRuntime) {
    return {};
  }
  HookRuntimeContext context = trackDetail;
  context.hasTrackDetail = true;
  return dispatchHookContext(hookName, context);
}

HookInferenceCounts TrechRunAction::dispatchHookContext(const std::string& hookName,
                                                        HookRuntimeContext& context) {
  context.seed = activeSeed_;
  context.nEvents = activeNEvents_;
  context.runId = activeRunId_;
  context.determinismMode = normalizeDeterminismMode(cfg_.determinism.mode);
  context.maxEmitsPerCallback = hookMaxEmitsPerCallback_;
  context.maxEmitPayloadBytes = hookMaxEmitPayloadBytes_;
  // Serialize the Geant4 material-composition probes once (they are run-constant)
  // and hand the JSON to every hook context as ctx.materials.
  if (!hookMaterialsJsonReady_) {
    if (options_.materialProbes && !options_.materialProbes->empty()) {
      hookMaterialsJson_ = materialProbesToJson(*options_.materialProbes).dump();
    }
    hookMaterialsJsonReady_ = true;
  }
  context.materialsJson = hookMaterialsJson_;
  // Keep the hook layer and Studio on one optical truth: this is the exact
  // DerivedOpticsResult carrier attached to Geant4 materials and written into
  // trech_viz_scene.json, not a JS-side re-derivation.
  if (!hookOpticsJsonReady_) {
    if (options_.derivedOptics && !options_.derivedOptics->empty()) {
      auto optics = nlohmann::json::array();
      for (const auto& result : *options_.derivedOptics) {
        optics.push_back(derivedResultToJson(result, cfg_.opticsDerive.writeSpectrum));
      }
      hookOpticsJson_ = optics.dump();
    }
    hookOpticsJsonReady_ = true;
  }
  context.opticsJson = hookOpticsJson_;
  // A hook that threw ends the run: no later hook runs, and every event loop that reaches a
  // dispatch stops (soft abort: the current event finishes).
  if (trech::hookfailure::failed()) {
    abortRunAfterHookFailure();
    return {};
  }
  HookDispatchReport report;
  try {
    report = options_.hookRuntime->dispatchHook(hookName, context, nullptr, false);
  } catch (const std::exception& error) {
    // An exception must not escape a Geant4 user action: on a worker task it ends the task and
    // the master waits for it forever. Latch it; the runner reports it after BeamOn.
    if (trech::hookfailure::record(hookName, error.what())) {
      G4cerr << "TRECH: " << trech::hookfailure::describe() << "\n"
             << "TRECH: aborting the run (no further hooks are dispatched)." << G4endl;
    }
    abortRunAfterHookFailure();
    return {};
  }
  if (report.patchApplied) {
    hookPatchCount_ += 1;
  }
  if (report.emitCount > 0) {
    hookEmitCount_ += static_cast<int>(report.emitCount);
  }
  if (report.emitDroppedCount > 0) {
    hookEmitDroppedCount_ += static_cast<int>(report.emitDroppedCount);
  }
  if (report.predictCount > 0) {
    hookPredictCount_ += static_cast<int>(report.predictCount);
  }
  if (report.outOfDomainCount > 0) {
    hookOutOfDomainCount_ += static_cast<int>(report.outOfDomainCount);
  }
  if (report.nonFiniteStepCount > 0) {
    hookNonFiniteStepCount_ += static_cast<int>(report.nonFiniteStepCount);
  }
  return {report.outOfDomainCount, report.starvedCount, report.scaleMismatchCount};
}

void TrechRunAction::abortRunAfterHookFailure() {
  // The calling thread's run manager: a worker ends its own event loop. A soft abort never
  // cuts an event short, so tallies stay whole-event.
  if (auto* manager = G4RunManager::GetRunManager()) {
    const auto state = G4StateManager::GetStateManager()->GetCurrentState();
    if (state == G4State_GeomClosed || state == G4State_EventProc) {
      manager->AbortRun(true);
    }
  }
}

void TrechRunAction::AddLowConfidenceEvent() {
  stratifyLowConfidenceCount_ += 1;
}

} // namespace trech
