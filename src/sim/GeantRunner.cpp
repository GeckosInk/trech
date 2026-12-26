#include "trech/sim/GeantRunner.hpp"
#include "trech/core/HookFailure.hpp"
#include "trech/core/ModelUsage.hpp"
#include "trech/sim/Geant4Trace.hpp"
#include "trech/core/LabSession.hpp"
#include "trech/core/SimulationBudget.hpp"
#include "trech/core/PrecisionTarget.hpp"
#include "trech/core/Provenance.hpp"
#include "trech/chem/DnaChemistry.hpp"
#include "trech/ml/OpticsSurrogate.hpp"
#include "trech/ml/Stratifier.hpp"
#include "trech/js/JsRuntime.hpp"
#include "trech/sim/MultiscaleBridge.hpp"
#include "trech/sim/ActionInitialization.hpp"
#include "trech/sim/AnalyticCrossCheck.hpp"
#include "trech/sim/DetectorConstruction.hpp"
#include "trech/sim/MaterialProbe.hpp"
#include "trech/sim/MolecularOptics.hpp"
#include "trech/sim/HookRegistration.hpp"

#include "G4Element.hh"
#include "G4Version.hh"
#include "G4Material.hh"
#include "G4NistManager.hh"

#include "G4PhysListFactory.hh"
#if defined(TRECH_ENABLE_DNA_CHEM)
#include "G4EmDNAChemistry.hh"
#include "G4EmDNAChemistry_option1.hh"
#include "G4EmDNAChemistry_option2.hh"
#include "G4EmDNAChemistry_option3.hh"
#include "G4EmDNAPhysics.hh"
#include "G4EmDNAPhysics_option2.hh"
#include "G4EmDNAPhysics_option4.hh"
#include "G4EmDNAPhysics_option6.hh"
#include "G4EmDNAPhysics_option8.hh"
#include "G4Version.hh"
// Geant4 11.5 removed DNA options 1, 3, 5 and 7 (see dnaPhysicsOptionAvailable).
#if G4VERSION_NUMBER < 1150
#include "G4EmDNAPhysics_option1.hh"
#include "G4EmDNAPhysics_option3.hh"
#include "G4EmDNAPhysics_option5.hh"
#include "G4EmDNAPhysics_option7.hh"
#endif
#include "G4VPhysicsConstructor.hh"
#endif
#include "G4OpticalPhysics.hh"
#include "G4ParticleTable.hh"
#include "G4RunManager.hh"
#include "G4RunManagerFactory.hh"
#include "G4UIExecutive.hh"
#include "G4UImanager.hh"
#include "G4VisExecutive.hh"
#include "G4VisManager.hh"
#include "G4VModularPhysicsList.hh"
#include "G4EmExtraPhysics.hh"
#include "G4EmParameters.hh"
#include "G4HadronicParameters.hh"
#include "G4SystemOfUnits.hh"

#include <sstream>
#include "Randomize.hh"

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

namespace trech {
namespace {
#if defined(TRECH_ENABLE_DNA_CHEM)

G4VPhysicsConstructor* buildDnaPhysics(int option) {
  // Fail closed: an option this Geant4 no longer ships must never fall through
  // to the default constructor (that would silently change the physics).
  const std::string unavailable =
      trech::chem::dnaPhysicsOptionUnavailableReason(option, G4VERSION_NUMBER);
  if (!unavailable.empty()) {
    throw std::runtime_error("chemistry.model: " + unavailable);
  }
  switch (option) {
#if G4VERSION_NUMBER < 1150
    case 1:
      return new G4EmDNAPhysics_option1();
    case 3:
      return new G4EmDNAPhysics_option3();
    case 5:
      return new G4EmDNAPhysics_option5();
    case 7:
      return new G4EmDNAPhysics_option7();
#endif
    case 2:
      return new G4EmDNAPhysics_option2();
    case 4:
      return new G4EmDNAPhysics_option4();
    case 6:
      return new G4EmDNAPhysics_option6();
    case 8:
      return new G4EmDNAPhysics_option8();
    default:
      return new G4EmDNAPhysics();
  }
}

G4VPhysicsConstructor* buildDnaChemistry(int option) {
  switch (option) {
    case 1:
      return new G4EmDNAChemistry_option1();
    case 2:
      return new G4EmDNAChemistry_option2();
    case 3:
      return new G4EmDNAChemistry_option3();
    default:
      return new G4EmDNAChemistry();
  }
}

std::string dnaPhysicsTag(int option) {
  if (option > 0) {
    return "DNA_Opt" + std::to_string(option);
  }
  return "DNA";
}

std::string dnaChemistryTag(int option) {
  if (option > 0) {
    return "Chem_Opt" + std::to_string(option);
  }
  return "Chem";
}

#endif
} // namespace

namespace {

nlohmann::json loaderArtifact(const std::string& loader, const std::string& path,
                              const std::string& status, const std::string& note,
                              const std::string& contentId, const std::string& sha256,
                              std::size_t sizeBytes) {
  const bool loaded = status == "loaded";
  return {{"loader", loader}, {"path", path}, {"status", status}, {"loaded", loaded},
          {"load_note", note},
          {"content_id", loaded ? nlohmann::json(contentId) : nlohmann::json(nullptr)},
          {"sha256", loaded ? nlohmann::json(sha256) : nlohmann::json(nullptr)},
          {"size_bytes", loaded ? nlohmann::json(sizeBytes) : nlohmann::json(nullptr)}};
}

// Thrown when geometry.refuseOn matches a construction substitution. The lab
// runner remembers it: its initialized kernel holds the refused geometry.
class GeometryRefusedError : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

// Writes a phase "geometry_refused" provenance record (config, seed, versions,
// the full geometry_resolution/overlap blocks and the refusal) and returns
// the error text. No events run and no run_start/run_end records follow.
std::string recordGeometryRefusal(const TrechConfig& cfg, const RunOptions& options,
                                  const std::vector<trech::sim::GeometryResolutionIssue>& refused) {
  const auto& report = *options.geometryResolution;
  ProvenanceRecord record;
  record.phase = "geometry_refused";
  record.configJson = options.runtimeMetadata && !options.runtimeMetadata->configJson.empty()
      ? options.runtimeMetadata->configJson
      : configToJsonString(cfg);
  record.configHash = hashConfigJson(record.configJson);
  if (auto* manager = G4RunManager::GetRunManager()) {
    // Trimmed like RunAction's run_start/run_end records.
    const std::string version = manager->GetVersionString();
    const auto first = version.find_first_not_of(" \t\n\r");
    if (first != std::string::npos) {
      record.geant4Version =
          version.substr(first, version.find_last_not_of(" \t\n\r") - first + 1);
    }
  }
  record.physicsList = options.physicsList;
  record.rngEngine = options.rngEngine;
  record.cliArgs = options.cliArgs;
  record.macroPath = options.macroPath;
  record.outputDir = options.outputDir;
  record.nEvents = 0;
  record.requestedEvents = cfg.run.nEvents;
  record.seed = cfg.run.seed;
  record.determinismMode = cfg.determinism.mode == "predictive" ? "predictive" : "strict";
  record.predictiveMode = record.determinismMode == "predictive";
  record.timeBudgetSeconds = cfg.run.timeBudgetSeconds;
  record.stratifyEnabled = cfg.stratify.enable;
  record.stratifyModelPath = cfg.stratify.modelPath;
  if (options.stratifierModelSnapshot && options.stratifierModelSnapshot->status == "loaded") {
    // Same bare-FNV field as RunAction's run_start record.
    record.stratifyModelHash =
        options.stratifierModelSnapshot->contentId.substr(std::string("fnv1a64:").size());
    record.stratifyModelHashAvailable = true;
  }
  // Recognised hooks, guardrails and the onInit tallies (onInit ran before
  // construction); no run/event callback ran, so those counts stay 0.
  trech::sim::fillPreRunHookProvenance(record, cfg, options);
  record.precisionProfile = cfg.precision.profile;
  record.precisionAxisCount = static_cast<int>(cfg.precision.axes.size());
  record.nuclearEnabled = cfg.nuclear.enable;
  record.nuclearCycleCount = static_cast<int>(cfg.nuclear.cycles.size());
  record.modelsLoaded = options.modelsLoaded;
  record.modelArtifactsJson = options.modelArtifactsJson;
  if (options.hookRuntime) record.pubchemInputsJson = options.hookRuntime->pubchemInputsJson();
  for (const auto& issue : report.issues) {
    record.geometryIssues.push_back({issue.kind, issue.role, issue.volume, issue.requested,
                                     issue.resolved, issue.reason, issue.depthMm});
  }
  record.geometryOverlapCheckRan = report.overlapCheck.ran;
  record.geometryOverlapSamplesPerVolume = report.overlapCheck.samplesPerVolume;
  record.geometryOverlapToleranceMm = report.overlapCheck.toleranceMm;
  record.geometryOverlapVolumesChecked = report.overlapCheck.volumesChecked;
  record.geometryOverlapPairsChecked = report.overlapCheck.pairsChecked;
  record.configUnknownKeys = cfg.unknownKeys;
  record.geometryRefused = true;
  record.geometryRefuseOn = cfg.geometry.refuseOn;
  record.geometryRefusedCount = static_cast<int>(refused.size());
  std::filesystem::path path(options.outputDir.empty() ? "." : options.outputDir);
  path /= "trech_provenance.jsonl";
  ProvenanceWriter(path.string()).write(record);
  return trech::sim::refusalMessage(refused);
}

int runGeant4Impl(const TrechConfig& cfg, RunOptions options, int argc, char** argv,
                  G4RunManager*& runManager, bool retainRunManager) {
  if (options.hookRuntime) {
    options.modelsLoaded = options.hookRuntime->loadedModelNames();
    options.modelArtifactsJson = options.hookRuntime->modelArtifactsJson();
  }
  if (cfg.run.timeBudgetSeconds > 0.0) {
    if (cfg.determinism.mode != "predictive" || retainRunManager ||
        options.enableUi || !options.macroPath.empty()) {
      throw std::runtime_error("Time budgets require a predictive batch run; strict runs use fixed work.");
    }
    options.simulationBudget = std::make_shared<SimulationBudget>(cfg.run.timeBudgetSeconds);
  }
  if (cfg.run.precisionRelativeStderr > 0.0) {
    // The stop is evaluated on the event order: a persistent lab kernel and UI/macro sessions
    // run several BeamOn calls, so only a batch run takes it.
    if (retainRunManager || options.enableUi || !options.macroPath.empty()) {
      throw std::runtime_error("run.precisionTarget requires a batch run (not lab, UI or macro mode).");
    }
    options.precisionTarget = std::make_shared<PrecisionTarget>(cfg.run.precisionRelativeStderr,
                                                                cfg.run.precisionMinEvents,
                                                                cfg.run.precisionVolume,
                                                                cfg.run.precisionTally);
  }
  if (!options.outputDir.empty()) {
    std::filesystem::create_directories(options.outputDir);
  }

  CLHEP::HepRandom::setTheSeed(cfg.run.seed);
  if (CLHEP::HepRandom::getTheEngine()) {
    options.rngEngine = CLHEP::HepRandom::getTheEngine()->name();
  }

  if (runManager) {
    if (options.enableUi || !options.macroPath.empty()) {
      throw std::runtime_error(
          "A persistent lab kernel supports direct BeamOn batches only.");
    }
    trech::hookfailure::reset();
    runManager->BeamOn(cfg.run.nEvents);
    if (trech::hookfailure::failed()) {
      throw std::runtime_error(trech::hookfailure::describe());
    }
    trech::recordModelUsageFromEnvironment(options.outputDir, options.experimentPath);
    return 0;
  }

#if defined(TRECH_ENABLE_DNA_CHEM)
  // Reject a DNA option the linked Geant4 no longer ships before any kernel,
  // physics list or model artifact is created.
  if (cfg.chemistry.enable) {
    const auto dna = trech::chem::DnaChemistryBridge(cfg.chemistry).Configure();
    const std::string unavailable = dna.dnaPhysics
        ? trech::chem::dnaPhysicsOptionUnavailableReason(dna.dnaPhysicsOption, G4VERSION_NUMBER)
        : std::string();
    if (!unavailable.empty()) {
      throw std::runtime_error("chemistry.model '" + cfg.chemistry.model + "': " + unavailable);
    }
  }
#endif

  // Capture all separate-loader artifacts before actions copy RunOptions.
  // Each stratifier worker gets isolated model state from identical bytes;
  // optics uses this very instance below, after material tables are available.
  trech::ml::OpticsSurrogate surrogate;
  auto loaders = nlohmann::json::array();
  if (!cfg.opticsDerive.surrogateModelPath.empty()) {
    std::string status;
    std::string note;
    if (cfg.determinism.mode != "predictive") {
      status = "disabled_strict";
      note = "strict mode disables model inference; artifact not opened";
    } else if (!cfg.opticsDerive.enable) {
      status = "disabled";
      note = "optics derivation is disabled; artifact not opened";
    } else {
      status = surrogate.load(trech::resolveArtifactPath(cfg.opticsDerive.surrogateModelPath,
                                                         options.experimentPath))
          ? "loaded" : "failed";
      note = surrogate.note();
    }
    loaders.push_back(loaderArtifact("optics", cfg.opticsDerive.surrogateModelPath,
        status, note, surrogate.contentId(), surrogate.contentSha256(), surrogate.contentSizeBytes()));
  }
  options.stratifierModelSnapshot = trech::ml::captureStratifierModel(
      cfg.stratify, cfg.determinism,
      trech::resolveArtifactPath(cfg.stratify.modelPath, options.experimentPath));
  if (options.stratifierModelSnapshot) {
    const auto& snapshot = *options.stratifierModelSnapshot;
    loaders.push_back(loaderArtifact("stratifier", snapshot.path, snapshot.status, snapshot.loadNote,
                                    snapshot.contentId, snapshot.sha256, snapshot.sizeBytes));
  }
  if (!loaders.empty()) {
    auto manifest = options.modelArtifactsJson.empty()
        ? nlohmann::json{{"schema", "trech_model_artifacts_v1"}, {"models", nlohmann::json::array()}}
        : nlohmann::json::parse(options.modelArtifactsJson);
    manifest["loaders"] = std::move(loaders);
    options.modelArtifactsJson = manifest.dump();
  }

  // A time budget and a precision target both stop on the event order: serial kernel.
  const bool stopsOnEventOrder = cfg.run.timeBudgetSeconds > 0.0 || cfg.run.precisionRelativeStderr > 0.0;
  runManager = stopsOnEventOrder
      ? G4RunManagerFactory::CreateRunManager(G4RunManagerType::SerialOnly)
      : G4RunManagerFactory::CreateRunManager();

  // Optional explicit worker-thread count (run.threads). 0 keeps Geant4's
  // default; a positive value (typically 1) forces deterministic serial event
  // processing for hook-driven scenarios whose state accumulates across events.
  if (cfg.run.threads > 0 && !stopsOnEventOrder) {
    runManager->SetNumberOfThreads(cfg.run.threads);
  }

  if (!options.geometryResolution) {
    options.geometryResolution = std::make_shared<trech::sim::GeometryResolutionReport>();
  }
  runManager->SetUserInitialization(new TrechDetectorConstruction(
      cfg.detector, cfg.optics, cfg.geometry, cfg.materials, options.geometryResolution));

  G4PhysListFactory factory;
  // QBBC unless the scenario names another reference list (physics.list), e.g.
  // QGSP_BIC_HP for data-driven thermal-neutron reactions that QBBC does not sample.
  const std::string physicsListName = cfg.physics.list.empty() ? "QBBC" : cfg.physics.list;
  if (!factory.IsReferencePhysList(physicsListName)) {
    throw std::runtime_error("physics.list '" + physicsListName +
                             "' is not a Geant4 reference physics list");
  }
  // Must precede process construction: G4VRadioactiveDecay reads it when built.
  if (cfg.physics.radioactiveDecayThresholdYears > 0.0) {
    G4HadronicParameters::Instance()->SetTimeThresholdForRadioactiveDecay(
        cfg.physics.radioactiveDecayThresholdYears * CLHEP::year);
  }
  G4VModularPhysicsList* phys = factory.GetReferencePhysList(physicsListName);
  // Optional photonuclear low-energy model edge (G4EmExtraPhysics, constructor
  // "G4GammaLeptoNuclearPhys"); applied before Initialize builds the processes.
  const double gnLimitMeV = cfg.physics.gammaNuclearLowEnergyModelLimitMeV;
  std::string gammaNuclearTag;
  if (gnLimitMeV >= 0.0) {
    if (gnLimitMeV > 1000.0) {
      throw std::runtime_error(
          "physics.gammaNuclearLowEnergyModelLimitMeV must be <= 1000 MeV "
          "(Geant4 ignores larger values)");
    }
    auto* extra = dynamic_cast<G4EmExtraPhysics*>(const_cast<G4VPhysicsConstructor*>(
        phys->GetPhysics("G4GammaLeptoNuclearPhys")));
    if (!extra) {
      throw std::runtime_error("physics.gammaNuclearLowEnergyModelLimitMeV: physics list '" +
                               physicsListName + "' has no G4EmExtraPhysics constructor");
    }
    extra->GammaNuclearLEModelLimit(gnLimitMeV * CLHEP::MeV);
    std::ostringstream tag;
    tag << "+GammaNuclearLE" << (gnLimitMeV <= 1.0 ? 0.0 : gnLimitMeV) << "MeV";
    gammaNuclearTag = tag.str();
  }
  // A csda_range analytic check queries G4EmCalculator::GetCSDARange, which needs
  // the unrestricted CSDA range table -- the reference physics lists do not build
  // it by default. Enable it only when such a check is configured (set before
  // Initialize so the table is built) so all other runs are unaffected.
  if (cfg.analytic.enable) {
    for (const auto& check : cfg.analytic.checks) {
      if (check.type == "csda_range") {
        G4EmParameters::Instance()->SetBuildCSDARange(true);
        break;
      }
    }
  }
#if defined(TRECH_ENABLE_DNA_CHEM)
  bool dnaPhysicsEnabled = false;
  bool dnaChemistryEnabled = false;
  int dnaPhysicsOption = 0;
  int dnaChemistryOption = 0;
#endif

  if (cfg.chemistry.enable) {
    trech::chem::DnaChemistryBridge chemistry(cfg.chemistry);
    const auto status = chemistry.Configure();
#if defined(TRECH_ENABLE_DNA_CHEM)
    if (status.dnaPhysics) {
      dnaPhysicsEnabled = true;
      dnaPhysicsOption = status.dnaPhysicsOption;
      phys->ReplacePhysics(buildDnaPhysics(status.dnaPhysicsOption));
      if (status.chemistryStage) {
        dnaChemistryEnabled = true;
        dnaChemistryOption = status.chemistryOption;
        phys->RegisterPhysics(buildDnaChemistry(status.chemistryOption));
      }
    }
#else
    (void)status;
#endif
  }
  if (cfg.multiscale.enable) {
    trech::sim::MultiscaleBridge multiscale(cfg.multiscale);
    const auto status = multiscale.Configure();
    (void)status;
  }
  if (cfg.optics.enable) {
    phys->RegisterPhysics(new G4OpticalPhysics());
  }
  options.physicsList = physicsListName + gammaNuclearTag;
#if defined(TRECH_ENABLE_DNA_CHEM)
  options.dnaPhysicsEnabled = dnaPhysicsEnabled;
  options.dnaPhysicsOption = dnaPhysicsOption;
  options.dnaChemistryEnabled = dnaChemistryEnabled;
  options.dnaChemistryOption = dnaChemistryOption;
  if (dnaPhysicsEnabled) {
    options.physicsList += "+" + dnaPhysicsTag(dnaPhysicsOption);
  }
  if (dnaChemistryEnabled) {
    options.physicsList += "+" + dnaChemistryTag(dnaChemistryOption);
  }
#endif
  if (cfg.optics.enable) {
    options.physicsList += "+Optical";
  }
  runManager->SetUserInitialization(phys);

  if (cfg.opticsDerive.enable && !options.derivedOptics) {
    options.derivedOptics = std::make_shared<std::vector<trech::sim::DerivedOpticsResult>>();
  }
  // Pre-allocate the analytic-checks carrier before the action initialization
  // copies `options`, so RunAction shares the same vector we fill after
  // Initialize (mirrors derivedOptics above).
  if (cfg.analytic.enable && !cfg.analytic.checks.empty() && !options.analyticChecks) {
    options.analyticChecks = std::make_shared<std::vector<trech::sim::AnalyticCheckResult>>();
  }
  // Same pattern for the material-composition probe carrier (filled post-Initialize).
  if (cfg.materialProbe.enable && !options.materialProbes) {
    options.materialProbes = std::make_shared<std::vector<trech::sim::MaterialProbeResult>>();
  }
  const bool orderedOutput = cfg.determinism.mode == "strict" &&
      runManager->GetNumberOfThreads() > 1;
  runManager->SetUserInitialization(new TrechActionInitialization(cfg, options, orderedOutput));

  G4UIExecutive* ui = options.enableUi ? new G4UIExecutive(argc, argv) : nullptr;
  G4VisManager* vis = nullptr;

  if (ui) {
    vis = new G4VisExecutive();
    vis->Initialize();
  }

  runManager->Initialize();
  trech::sim::g4trace::kernelInitialized(cfg, options.physicsList, runManager->GetNumberOfThreads());
  trech::sim::g4trace::geometryResolved(*options.geometryResolution);

  // The particle table is complete once the physics list is constructed. A beam particle it
  // does not know used to be replaced by e- in the primary generator, so the run reported the
  // requested particle while Geant4 transported electrons. Fail closed instead.
  if (!G4ParticleTable::GetParticleTable()->FindParticle(cfg.beam.particle)) {
    delete ui;
    delete vis;
    if (!retainRunManager) {
      delete runManager;
      runManager = nullptr;
    }
    throw std::runtime_error("beam.particle '" + cfg.beam.particle + "' is not a particle of physics list '" +
                             options.physicsList + "' (Geant4 particle table)");
  }

  if (!cfg.geometry.refuseOn.empty()) {
    const auto refused =
        trech::sim::refusedIssues(*options.geometryResolution, cfg.geometry.refuseOn);
    if (!refused.empty()) {
      const std::string message = recordGeometryRefusal(cfg, options, refused);
      delete ui;
      delete vis;
      if (!retainRunManager) {
        delete runManager;
        runManager = nullptr;
      }
      throw GeometryRefusedError(message);
    }
  }

  if (cfg.opticsDerive.enable) {
    trech::sim::MolecularOpticsExtractor extractor(
        cfg.opticsDerive, cfg.materials, cfg.opticsDerive.validationReferences);
    std::vector<std::string> materialNames;
    materialNames.reserve(cfg.materials.size() + 4);
    const auto pushIfMissing = [&](const std::string& name) {
      if (name.empty()) {
        return;
      }
      for (const auto& existing : materialNames) {
        if (existing == name) {
          return;
        }
      }
      materialNames.push_back(name);
    };
    pushIfMissing(cfg.detector.worldMaterial);
    pushIfMissing(cfg.detector.mediumMaterial);
    for (const auto& mat : cfg.materials) {
      pushIfMissing(mat.name);
    }
    for (const auto& volume : cfg.geometry.volumes) {
      pushIfMissing(volume.material);
    }
    auto derived = extractor.deriveAll(materialNames);
    auto* nist = G4NistManager::Instance();
    // Learned index, when configured. A refraction model states its error and is used only where that
    // beats the extractor's; the older ridge and TorchScript models override wherever they predict.
    // The reference comparison is redone, so it grades the index transport uses.
    const bool useSurrogate = surrogate.loaded();
    for (auto& result : derived) {
      if (!useSurrogate || !surrogate.loaded() || !result.available) {
        continue;
      }
      if (surrogate.refractionModel()) {
        trech::sim::MolecularOpticsExtractor::applyLearnedIndex(
            result, surrogate.predictIndex(result.elementMassFractions, result.densityGcm3));
        extractor.compareWithReferences(result);
        continue;
      }
      G4Material* material = nist->FindOrBuildMaterial(result.materialName);
      if (!material) {
        for (auto* m : *G4Material::GetMaterialTable()) {
          if (m && m->GetName() == result.materialName) {
            material = m;
            break;
          }
        }
      }
      if (!material) {
        continue;
      }
      std::vector<std::pair<std::string, double>> massFractions;
      const auto* elements = material->GetElementVector();
      const auto* fractions = material->GetFractionVector();
      for (std::size_t i = 0; i < material->GetNumberOfElements(); ++i) {
        if (!(*elements)[i]) {
          continue;
        }
        massFractions.emplace_back((*elements)[i]->GetSymbol(), fractions[i]);
      }
      auto composition = trech::ml::OpticsSurrogate::encodeComposition(
          massFractions, result.densityGcm3);
      std::array<float, 3> prediction{};
      if (surrogate.predict(composition, &prediction)) {
        // Shift the whole derived dispersion curve to the surrogate's predicted
        // level so transport actually uses the learned n (RINDEX is built from
        // result.samples), while keeping the f-sum dispersion *shape*. The
        // scalar mean tracks the shift.
        const double nPred = static_cast<double>(prediction[0]);
        const double shift = nPred - result.meanRefractiveIndex;
        for (auto& sample : result.samples) {
          sample.refractiveIndex += shift;
        }
        result.meanRefractiveIndex = nPred;
        // The ridge backend predicts n only and signals abs/scat "not
        // predicted" with a negative sentinel; the TorchScript backend predicts
        // all three. Only override when a real (positive) value is given.
        bool overrodeAbsScat = false;
        if (prediction[1] > 0.0f) {
          result.meanAbsorptionLengthMm = prediction[1];
          overrodeAbsScat = true;
        }
        if (prediction[2] > 0.0f) {
          result.meanScatterLengthMm = prediction[2];
          overrodeAbsScat = true;
        }
        result.note += overrodeAbsScat
                           ? " | surrogate override applied (n curve-shifted, abs, scat)"
                           : " | surrogate override applied (n curve-shifted to learned level)";
        extractor.compareWithReferences(result);
      }
    }
    for (const auto& result : derived) {
      if (!result.available || !nist) {
        continue;
      }
      G4Material* material = nist->FindOrBuildMaterial(result.materialName);
      if (!material) {
        const auto& table = *G4Material::GetMaterialTable();
        for (auto* m : table) {
          if (m && m->GetName() == result.materialName) {
            material = m;
            break;
          }
        }
      }
      if (material) {
        trech::sim::MolecularOpticsExtractor::attachToMaterial(material, result);
      }
    }
    if (options.derivedOptics) {
      *options.derivedOptics = std::move(derived);
    } else {
      options.derivedOptics =
          std::make_shared<std::vector<trech::sim::DerivedOpticsResult>>(std::move(derived));
    }
  }

  // Analytic cross-checks: evaluate the configured classical-formula predictions
  // from Geant4's particle-level data now (tables are built post-Initialize),
  // and fill the shared carrier RunAction already holds so it can pair them with
  // the run's measured tallies at run end.
  if (cfg.analytic.enable && !cfg.analytic.checks.empty() && options.analyticChecks) {
    *options.analyticChecks = trech::sim::computeAnalyticChecks(cfg.analytic, cfg);
  }

  // Material-composition probe: report what Geant4 knows about every referenced
  // material (world + medium + declared mixtures + geometry volumes, plus any
  // extra names the scenario lists). Number densities etc. are only valid once
  // the material table is built, so this runs post-Initialize like the checks.
  if (cfg.materialProbe.enable && options.materialProbes) {
    std::vector<std::string> probeNames;
    probeNames.reserve(cfg.materials.size() + cfg.geometry.volumes.size() +
                       cfg.materialProbe.materials.size() + 4);
    const auto pushProbeName = [&](const std::string& name) {
      if (name.empty()) {
        return;
      }
      for (const auto& existing : probeNames) {
        if (existing == name) {
          return;
        }
      }
      probeNames.push_back(name);
    };
    pushProbeName(cfg.detector.mediumMaterial);
    pushProbeName(cfg.detector.worldMaterial);
    for (const auto& mat : cfg.materials) {
      pushProbeName(mat.name);
    }
    for (const auto& volume : cfg.geometry.volumes) {
      pushProbeName(volume.material);
    }
    for (const auto& name : cfg.materialProbe.materials) {
      pushProbeName(name);
    }
    *options.materialProbes = trech::sim::computeMaterialProbes(probeNames, cfg.materialProbe);
  }

  auto* uiManager = G4UImanager::GetUIpointer();
  trech::hookfailure::reset();
  if (ui) {
    if (!options.macroPath.empty()) {
      uiManager->ApplyCommand("/control/execute " + options.macroPath);
    } else if (std::filesystem::exists("init_vis.mac")) {
      uiManager->ApplyCommand("/control/execute init_vis.mac");
    }
    ui->SessionStart();
    delete ui;
    delete vis;
  } else if (!options.macroPath.empty()) {
    uiManager->ApplyCommand("/control/execute " + options.macroPath);
  } else {
    uiManager->ApplyCommand("/run/beamOn " + std::to_string(cfg.run.nEvents));
  }

  if (!retainRunManager) {
    delete runManager;
    runManager = nullptr;
  }
  // A hook that threw aborted the run (RunAction latches it rather than letting it escape a
  // worker task); fail the run with the hook's message.
  if (trech::hookfailure::failed()) {
    throw std::runtime_error(trech::hookfailure::describe());
  }
  // Best effort, outside the output directory: count the loaded store checkpoints as used.
  trech::recordModelUsageFromEnvironment(options.outputDir, options.experimentPath);
  return 0;
}

} // namespace

std::string geant4LibraryVersion() {
  std::string name = G4Version;
  name.erase(std::remove(name.begin(), name.end(), '$'), name.end());
  const auto trim = [](std::string text) {
    const auto first = text.find_first_not_of(" \t\n\r");
    if (first == std::string::npos) return std::string();
    return text.substr(first, text.find_last_not_of(" \t\n\r") - first + 1);
  };
  name = trim(name);
  const std::string date = trim(G4Date);
  if (name.empty()) return std::to_string(G4VERSION_NUMBER);
  return "Geant4 version " + name + (date.empty() ? "" : "   " + date);
}

int runGeant4(const TrechConfig& cfg, RunOptions options, int argc, char** argv) {
  G4RunManager* runManager = nullptr;
  return runGeant4Impl(cfg, std::move(options), argc, argv, runManager, false);
}

struct GeantLabRunner::Impl {
  Impl(RunOptions runOptions, int runArgc, char** runArgv)
      : options(std::move(runOptions)), argc(runArgc), argv(runArgv) {
    if (options.enableUi || !options.macroPath.empty()) {
      throw std::runtime_error(
          "TRECH lab does not support UI or macro mode on its persistent kernel.");
    }
    options.runtimeMetadata = std::make_shared<RuntimeRunMetadata>();
  }

  ~Impl() {
    delete runManager;
  }

  RunOptions options;
  int argc = 0;
  char** argv = nullptr;
  G4RunManager* runManager = nullptr;
  std::string kernelSignature;
  // Set when the first construction was refused (geometry.refuseOn); the
  // initialized kernel keeps that geometry, so every later batch is refused.
  std::string geometryRefusal;
};

GeantLabRunner::GeantLabRunner(RunOptions options, int argc, char** argv)
    : impl_(std::make_unique<Impl>(std::move(options), argc, argv)) {}

GeantLabRunner::~GeantLabRunner() = default;

int GeantLabRunner::run(const TrechConfig& cfg) {
  const auto signature = labKernelSignature(cfg);
  if (!impl_->kernelSignature.empty() && signature != impl_->kernelSignature) {
    throw std::runtime_error(
        "This patch changes initialized Geant4 state; restart the lab session "
        "before simulating it. Event count, seed, and lab planner settings may "
        "change without a restart.");
  }
  if (impl_->kernelSignature.empty()) {
    impl_->kernelSignature = signature;
  }
  auto& metadata = *impl_->options.runtimeMetadata;
  metadata.nEvents = cfg.run.nEvents;
  metadata.seed = cfg.run.seed;
  metadata.configJson = configToJsonString(cfg);
  if (!impl_->runManager && metadata.hasHookInit) {
    // The first construction copies these into its actions (and a geometry refusal record).
    const auto& init = metadata.hookInit;
    impl_->options.hookInitDispatched = init.dispatched;
    impl_->options.hookInitPatchCount = init.patchCount;
    impl_->options.hookInitIgnoredPatchPaths = init.ignoredPatchPaths;
    impl_->options.hookInitEmitCount = init.emitCount;
    impl_->options.hookInitEmitDroppedCount = init.emitDroppedCount;
    impl_->options.hookInitPredictCount = init.predictCount;
    impl_->options.hookInitOutOfDomainCount = init.outOfDomainCount;
    impl_->options.hookInitNonFiniteStepCount = init.nonFiniteStepCount;
  }
  if (!impl_->geometryRefusal.empty()) {
    throw std::runtime_error(impl_->geometryRefusal +
                             "\nRestart the lab session with a corrected geometry.");
  }
  try {
    return runGeant4Impl(cfg, impl_->options, impl_->argc, impl_->argv,
                         impl_->runManager, true);
  } catch (const GeometryRefusedError& error) {
    impl_->geometryRefusal = error.what();
    throw;
  }
}

bool GeantLabRunner::initialized() const {
  return impl_ && impl_->runManager != nullptr;
}

bool GeantLabRunner::accepts(const TrechConfig& cfg) const {
  return impl_->kernelSignature.empty() || labKernelSignature(cfg) == impl_->kernelSignature;
}

RuntimeRunMetadata& GeantLabRunner::batchMetadata() {
  return *impl_->options.runtimeMetadata;
}

} // namespace trech
