# CHARTS

Scenario authoring is now a bundle: `examples/scenarios/<name>/<name>.{ui,view,validation}.js`
registers typed inputs, rendering and acceptance checks before `<name>.js` runs physics.
The C++ loader uses this path for CLI/library roots and nested includes; Studio consumes its
source/parameter/validation metadata. Shared JS modules live in `js/`.
See [the bundle contract](docs/scenarios/scenario_bundles.md).

## Independent atomic research path

```mermaid
flowchart LR
  CLI["Optional C++ trech-atomic launcher"] --> V8["Installed Node.js / V8"]
  Input["One request or bounded experiment batch"] --> V8
  V8 --> Radial["JS radial Coulomb matrix + mesh/box refinement"]
  V8 --> Matrix["JS supplied finite-basis spectrum + Feshbach projection"]
  Radial --> Output["Research JSON: energies, diagnostics, unknown decay + hashes"]
  Matrix --> Output
```

This [research reference](docs/research/atomic_stability.md) has no Geant4 or learned-cascade input.
The simulation hook runtime is TRECH's own QuickJS/V8 host, not this Node process; nuclear/QED matrix construction and cascade
integration are unfinished research work.

```mermaid
flowchart LR
    UI["scenario.ui.js: typed controls"] --> Loader["JsRuntime bundle loader"]
    View["scenario.view.js: presentation"] --> Loader
    Validation["scenario.validation.js: expectations"] --> Loader
    Physics["scenario.js: physics and interactions"] --> Loader
    Shared["js/: reusable TRECH modules"] --> Physics
    Loader --> Config["config JSON → C++ / Geant4"]
    Loader --> Inspect["inspect: parameters, sources, validation"]
    Inspect --> Studio["Studio options and source editor"]
```

## Unified experiment media refresh

```mermaid
flowchart LR
  SH["update_experiment_media.sh"] --> D["Canonical classic registry + runnable JS inventory"]
  D --> R["Fresh real engine runs; slow cases included"]
  R --> C["Classic PyVista captures"]
  R --> S["Studio capture CLI"]
  C --> T["Staged GIF / PNG"]
  S --> T
  T --> P["Promote successful media + hashes / index / audit"]
  R --> B["Blocked models or absent motion: explicit status"]
```

## Reusable JS process layers

```mermaid
flowchart LR
  S["Short scenario: water + salt / mix / heat / evaporate / crystallize"] --> D["Solution JS library: units / inventories / channels / conservation / roles"]
  D --> R["Generic JS runtime: stages / validation / blocked reports"]
  R --> B["Shared JS operator contracts: units / kinds / read-only x,y,z + cutoff / transactional proposals"]
  B --> E["Engine ctx.evolve / ctx.react / ctx.interact: complete-selection gate / contextual models + ambient Geant4 facts"]
  E -.-> C["C++ ctx.operatorCatalog(): loaded-byte FNV + SHA-256 / IO / unit labels / carried metrics; no inference or selection"]
  C -.-> P["Optional JS artifact pins + model-unit labels: all declared element or pair-kind groups"]
  P -.-> B
  E --> V["Validated proposed state or explicit missing-model result"]
  V --> O["Recorded recipe state; no spatial morphology synthesized from counts"]
  E -.-> M["JsRuntime model registry snapshot: all point / cascade / operator declarations + failed loads"]
  M --> F["GeantRunner → provenance start/end + scores: model_artifacts; config hash unchanged"]
  SL["Separate optics / stratifier loader snapshots; strict / disabled / failed statuses"] --> F
  SL --> W["Isolated stratifier workers load the same captured bytes; no path reopening"]
  F --> U["Studio Run summary: recorded hashes / byte sizes / failures / disabled states; no file rehashing"]
```

Mermaid diagrams that capture TRECH dataflow, Geant4 wiring, outputs, and the
future stratification/prediction loop. Keep these in sync with runtime behavior
and config/output schema changes.

## Studio preview capture and sharing

Bulk material playback keeps membership explicit: emitted class grids or disjoint parcel groups
feed pure display boundary extraction, then the same sorted translucent mesh path in viewport
and capture. It never infers material from color or creates motion from counts.
Typed particle/cell sampling controls go through the next engine run. Studio surface detail and
merge radius go through `RenderBudget` to display extraction; Preview forwards the same values
to fixed capture. Radius overrides may change apparent connections; recorded topology stays unchanged.

```mermaid
flowchart LR
  E["Held engine material_frame"] --> G["Explicit grid classes / parcel group indices"]
  G --> M["Separate class boundaries / per-group Gaussian display contours"]
  M --> V["Combined RGBA mesh; triangle alpha sorting; translucent depth writes off"]
  V --> U["Studio viewport"]
  V --> C["Studio export + representation metadata"]
  G --> P["Classic replay: separate class/group surfaces"]
```

```mermaid
flowchart LR
  R["Engine run directory"] --> P["Studio recorded playback / selected stream"]
  P --> N["Pure held phase / clock / HUD / legend text"]
  N --> U["Processes readout follows timeline"]
  R --> C["Preview menu: cancellable capture subprocess"]
  C --> W["Same offscreen wgpu scene renderer"]
  W --> F["Optional caption footer using shared notes"]
  N --> F
  F --> O["PNG / GIF / MP4 + JSON provenance"]
  S["Explicit suite --update-refs gate"] --> G["Compact GIF + retained JSON sidecar"]
  O --> G
```

Exports replay existing data with a standard camera; they do not rerun transport or invent
intermediate states. Native window screenshots are separate unmodified artifacts. Captions keep
comparison clocks/values and display choices visible; rendering does not validate physical accuracy.

## JS process authoring and independent reference fixtures

```mermaid
flowchart LR
  E["Studio editor: root + included JS modules"] --> I["C++ / QuickJS or V8 trech inspect"]
  E --> Guard["Dirty source drafts: Save / Discard / Cancel before replacement or close"]
  Guard -->|"Cancel / save failure"| E
  I --> S["Source inventory + TRECH_VALUE controls + TRECH_STUDIO description"]
  S --> U["Save: refresh options / process rows / panel visibility"]
  E --> R["Next TRECH run: serial Geant4 + hooks"]
  R --> G["Separate Geant4 composition probes / particle tallies"]
  R --> C["Inventory diagnostics / independent 3D Euler comparison"]
  G --> O["Provenance + labelled comparison records / material frames"]
  C --> O
  O --> V["Studio: recorded stream / native clock / sphere-vector replay"]
  T["Transport run: viz scene + canonical provenance config"] --> A["Inspector Apply: validate detached transport draft"]
  A --> Draft["Draft viewport: recorded playback hidden; source files and jobs unchanged"]
  A --> W["Pure SceneModel writer: authored edits, preserved source/material facts"]
  Draft --> SG["Unsaved scene: export / discard / cancel before replacement"]
  SG -->|"export"| W
  W --> J["Separate runnable .js draft: no callbacks or external model dependencies"]
  J --> I
  D["Pinned optional V8 source"] --> P["Standalone compile / code-cache probe; not the hook backend"]
```

Comparison solvers do not consume transport tallies as fake learned physics; both sources remain
separately labelled. Inventory/flux/replay guards measure implementation properties, not experimental
accuracy. UI descriptors do not execute trainers, mutate live Geant4 or enter physics config hashes.
Transport-scene export keeps recorded appearance as results; the writer requires matching
scene/config snapshots and preserves physics details absent from the visualization schema.
Inspector drafts hide the old run's playback and precision; they must be exported and run through
TRECH before results or preview captures exist for the edited geometry. Local code completion
suggests known executable APIs and common config keys; inspection still validates the scenario.
Callback source, companions and external model packaging remain source-authoring work.
V8 is off by default, has no TRECH host bindings and has not been linked/run in this foundation.

## Shared scenario utilities

```mermaid
flowchart LR
  S["JS scenarios"] --> H["trech_helpers.js"]
  H --> M["trech_math.js: numeric utilities"]
  H --> R["trech_random.js: seeded samplers / parcel noise"]
  H --> F["trech_material_facts.js: recorded optics / comparison identities"]
  F --> M
  W["trech_water_md.js"] --> R
  B["trech_foam_solver.js"] --> M
  B --> R
  H --> C["observer.linearClock: physical + playback time"]
```

Dependencies load once through their consumers; direct standalone imports remain available.
Importing utilities consumes no RNG. Shared Gaussian sampling preserves two draws and the engine
RNG receiver; optics/identity readers do not infer missing facts or add physical laws. Scenario
models, coefficients, and nonuniform/piecewise clocks stay with their existing owners.

## Probability field exploration

```mermaid
flowchart LR
  QM["Independent RHF solver"] --> A["Cell-average density + signed MO amplitudes"]
  QM --> D["Joint minus isolated-fragment density comparison"]
  A --> J["JS validates geometry / sign / units"]
  D --> J
  J --> C["Generic C++ finite-grid integrals + enclosed-mass thresholds"]
  C --> E["Hashed scene + quantum_frame"]
  E --> V["Studio: gradient volume / numeric slices / phase lobes / orbital overlays"]
  U["Enclosure / opacity / log window / section controls"] --> V
```

Controls change representation only. Joint ownership does not establish bonding; phase sign
is not electric charge, and spatial probability contours are not quantum energy levels.

## Shared electronic reference and diagnostics

```mermaid
flowchart LR
  D["Edited JSON geometry: CLI or Studio"] --> V["TRECH inspection: validate scene"]
  V --> Q["Optional offline PySCF RHF/6-31g tool"]
  Q --> F["Geometry-bound density + orbital grids / energies / occupations / dipole"]
  F --> R["TRECH: validate spectrum, occupation sum and live Geant4 Z-minus-charge"]
  R --> P["Hashed full scene provenance + per-frame emits"]
  G["C++ Geant4 nuclear initializer, isolated RNG"] --> N["Inventory / centroid / RMS distances / finite radial counts"]
  P --> S["Studio: held orbital fields, state table and particle counts"]
  N --> S
```

The optional quantum service is an independent comparison, not Geant4-derived electronic
physics. Studio reads emitted numbers; no physics solver is imported into its UI or renderer.
Nuclear configurations remain alternative samples of one nucleus, not physical-time dynamics.

## Chemistry workspace (initial contract)

JSON scenes additionally follow `TRECH_READ_JSON → placed entities / validated geometry-bound
fields → hooks.inputs → quantum_frame → Studio density / sample views`. A joint field names
all molecular owners; Studio extracts the supplied scalar grid's isosurface directly. Explicit
physical-time frames, parameter scans and independent nuclear ensemble indices never share an
invented clock. Optional C++ `NuclearSpatialProbe → G4Fancy3DNucleus` supplies fm initial-state
proton/neutron ensembles on an isolated RNG, separate from Å molecular/electron views. The
water/D2 joint electronic reference is independent PySCF data, not Geant4-derived dynamics.

```mermaid
flowchart LR
  UI["Studio Chemistry: explicit atoms / isotopes / positions / bonds"] -->|"TRECH_VALUE string overrides"| JS["chemistry_mode.js + graph / conservation validation"]
  JS --> CFG["Config: integer stoichiometry / massNumber / hooks.inputs snapshot"]
  CFG --> G4["C++ Geant4 material construction + isotope / photon probes"]
  G4 --> AT["ctx.evolve: learned natural CHNO atomic photon response"]
  AT --> NANO["ctx.cascade: learned molecular photon response"]
  G4 --> REACT["Optional ctx.react: supplied hazards + conserved integer inventory"]
  NANO --> EMIT["chemistry_state + material_frame + reaction steps"]
  REACT --> EMIT
  JS -->|"authored coordinates / bonds"| EMIT
  EMIT --> VIEW["Studio 3D held structure + engine-results inspector"]
  CFG --> PROV["Config hash + provenance"]
  SCOPE["Strict disables inference; isotope / ion ML, general stability, polarization and atomistic reaction paths unavailable"] -.-> EMIT
```

Transport uses a homogeneous composition proxy. The Å-scale graph is authored, separate from
Geant4 transport geometry; a discrete reaction inventory never invents product trajectories.

## End-to-end workflow (JS or lab command stream -> Geant4 -> outputs)

```mermaid
flowchart LR
  subgraph Authoring
    JS["JS experiment file"] --> FLOW["TRECH_FLOW fluent builder\n(optional)"]
    JS --> VALUES["TRECH_VALUE typed declarations\n(default/type/range/step/choices)"]
    JS --> SCEN["Scenario runtime\n(config builder + helpers)"]
    FLOW --> SCEN
    VALUES -->|"ordinary TRECH: default"| SCEN
    SCEN -->|writes| CFG["TRECH_CONFIG object/JSON/function"]
    SCEN --> HOOKS["TRECH_HOOKS (optional)"]
    CMD["JSON command stream\n(patch/simulate/snapshot\n+ reload/params with a scenario)"]
  end
  subgraph Runtime
    CLI["trech run ..."] --> OV["CLI overrides\nseed/events/output + --param"]
    INSPECT["trech inspect experiment.js"] --> QMETA["config + typed parameter metadata\n(no Geant4 initialization)"]
    QMETA --> STUDIOOPT["Studio right-sidebar Options\nnative typed controls"]
    STUDIOOPT -->|"validated --param name=json"| CLI
    STUDIOOPT -->|"live lab: changed values as params"| CMD
    WATCH["--watch\n(files the script read,\nchecked before each batch)"] -->|"edited bytes: reload"| LABJS
    LABCLI["trech lab ..."] --> LABCFG["Initial JSON config\n(--config optional)"]
    LABCLI -->|"trech lab experiment.js"| LABJS["LabScriptHost\n(transactional re-evaluation,\nstable hook runtime swapped\nbetween batches)"]
    JS --> LABJS
    LABJS -->|"scenario config"| LABSESS
    LABJS -->|"hooks + lab_script identity"| HOOKDISP
    CMD --> LABSESS["Lab session state\n(live patch merge)"]
    LABCFG --> LABSESS
    CFG --> PARSE["Config parser"]
    OV --> PARSE
    LABSESS --> PARSE
    HOOKS --> HOOKDISP["Hook dispatcher\n(ctx + deterministic rng/emit + guardrails)\n(step caps + emit caps + payload limits)"]
  end
  subgraph Geant4
    PARSE --> RM["G4RunManager"]
    RM --> DET["G4VUserDetectorConstruction"]
    RM --> PHY["G4VModularPhysicsList"]
    RM --> ACT["G4VUserActionInitialization"]
    RM --> INIT["Initialize"]
    INIT --> BEAM["BeamOn"]
  end
  BEAM --> SCORE["Scoring + feature capture\n(+ nuclear cycle analysis)"]
  BEAM --> PROV["Provenance capture"]
  HOOKDISP --> SCORE
  HOOKDISP --> PROV
  SCORE --> OUT1["trech_scores.jsonl\n(run summaries + nuclear_cycles)"]
  SCORE --> OUT2["trech_event_scores.jsonl\n(stratify.enable)"]
  SCORE --> OUT3["trech_event_features.jsonl\n(stratify.dumpFeatures)"]
  SCORE --> OUT4["trech_resim_queue.jsonl\n(stratify.dumpResimQueue)"]
  PROV --> OUT5["trech_provenance.jsonl\n(config + determinism mode + stratify/nuclear counters + hook counters incl emit drops)"]
  HOOKDISP --> OUT6["trech_hook_emits.jsonl\n(ctx.emit tag/payload records)"]
  OUT6 --> HOOKVIZ["tools/viz/demos + scenario ledgers\n(md_snapshot, osmotic_particles,\nelectrolysis molecule packets,\npascal wall profiles,\ncnt visual_topologies)"]
  INIT --> OPTDER["MolecularOpticsExtractor\n(optics.derive.enable)\nG4EmCalculator + Kramers-Kronig"]
  OPTDER -->|RINDEX, ABSLENGTH, RAYLEIGH| RM
  INIT --> ANACHK["AnalyticCrossCheck\n(analytic.enable)\nclassical formula from G4EmCalculator"]
  ANACHK -->|predicted value| SCORE
  BEAM --> VIZREC["VizRecorder\n(sampled photon polylines)"]
  OPTDER --> OUT7["trech_viz_scene.json\n(viz.enable)"]
  VIZREC --> OUT8["trech_viz_trajectories.jsonl\n(viz.enable)"]
  OUT7 --> PYVIZ["tools/viz/ (PyVista viewer)"]
  OUT8 --> PYVIZ
```

## Molecular series (particle-trained atomic/nano response + independent quantum comparison)

```mermaid
flowchart LR
  GRAPH["JS molecule context / SMILES"] --> INIT["Independent RDKit scaffold\nRHF geometry optimization"]
  INIT --> QM["PySCF RHF/STO-3G rigid scan\n72 training + 24 withheld angles"]
  QM --> FIT["Fitted periodic charge/energy model\nmeasured:false, geant4_trained:false"]
  G4["Actual Geant4 transport\nlive elemental probe"] --> BUDGET["Element identity / neutral-electron consistency"]
  BUDGET --> PRED["C++ GenericSurrogate / ctx.predict\nstrict mode returns null"]
  FIT --> PRED
  QM -->|"imposed coordinates; reference only"| EMIT["material_frame + molecular_prediction\nno physical time; coverage + errors"]
  PRED --> EMIT
  PC["PubChem 3D / MMFF94\ncomparison only; never fitting"] --> CHECK["Graph/atom-ID match\ngeometry RMSD / bond MAE / charge disagreement"]
  QM --> CHECK
  CHECK --> EMIT
  G4 --> SPECTRA["C++ MaterialProbe.interactions\nG4EmCalculator particle/process/energy grid"]
  SPECTRA --> ATFIT["Shared atomic model\nGeant4-trained, held-out energies"]
  SPECTRA --> MIXFIT["Molecular composition model\nheld-out molecules + energies"]
  ATFIT --> ATOM["ctx.evolve over each atom\nlearned photon response"]
  BUDGET --> ATOM
  ATOM --> POOL["Pool per-element learned embeddings"]
  POOL --> MOL["ctx.cascade nano response"]
  MIXFIT --> MOL
  MOL --> EMIT
  EMIT --> VIZ["Existing PyVista 3D replay\nQM charge glyphs + learned particle halos\ntorsion / photon-energy streams + README GIFs"]
```

## Spectrum prediction (JS subproject -> GenericSurrogate -> Studio extension)

```mermaid
flowchart LR
  PCE["PubChem element record\nAtomic Spectra + Ground Level"] -->|"NIST ASD link"| ASD["NIST ASD neutral lines\n200-1000 nm, g_k A_ki"]
  PCC["PubChem compound\nSMILES + UV Spectra (HSDB)"] --> UV["strict UV parser\nlambda_max + log eps / molar eps"]
  ASD --> DS["dataset.json\nhashed cache, offline rebuild, reasoned rejections"]
  UV --> DS
  DS --> CAT["JS architecture catalogue\nmean / kNN / ridge / MLP / DeepSets / MPNN"]
  CAT --> PROTO["hash-stable test split + k-fold CV\n+ leave-one-family-out"]
  PROTO --> EXP["generic_surrogate_v1 exports\nholdout + hull/occupancy/joint domain"]
  EXP --> AT["ctx.cascade spectrum_atomic\n(per element, scale atomic)"]
  AT -->|"pooled atomic predictions"| MO["ctx.cascade spectrum_molecular\n(scale nano)"]
  AT --> EMIT["spectrum_prediction / summary emits\nmeasured vs learned, trust trace\nlearned comparison, not Geant4"]
  MO --> EMIT
  G4["Geant4 material probe\nsame composition"] -->|"context only"| EMIT
  EMIT --> STUDIO["Studio Spectra dock\n(studio_mode extension)"]
  STUDIO -->|"Node training job -> data_dir"| CAT
```

## Derived optics flow (composition -> n, abs, scat)

```mermaid
flowchart LR
  COMP["materials[].components\n(G4-NIST element refs)"] --> G4MAT["G4Material\n(after Initialize)"]
  G4MAT --> EMC["G4EmCalculator\nphotoelectric + Compton + Rayleigh\ncross sections per energy bin"]
  EMC --> EXT["Extinction k(E) = mu_abs * lambda / (4 pi)"]
  EXT --> KK["Kramers-Kronig\nn(E) - 1 = (2/pi) P int dE'\nover wide-energy spectrum"]
  KK --> MPT["G4MaterialPropertiesTable\n(RINDEX, ABSLENGTH, RAYLEIGH)"]
  MPT --> OPTPH["G4OpticalPhysics\n(boundary refraction + sampling)"]
  REF["optics.derive.validate.references\n(handbook values)"] -.->|logged delta only| MPT
```

## Analytic cross-check flow (classical formula vs Geant4 statistical result)

```mermaid
flowchart LR
  CFG["analytic.checks[]\n(type, energy, material, path, tol)"] --> ACC["computeAnalyticChecks\n(after Initialize)"]
  G4MAT2["G4Material + G4EmCalculator\ncross sections (phot/compt/Rayl/conv)\nor stopping power (CSDA)\nor CLHEP m_e c2 (Klein-Nishina)"] --> ACC
  ACC --> PRED["classical_predicted (measuredField per type)\nbeer_lambert: T = exp(-mu*x)\ncsda_range: integral dE/(dE/dx)\nphoto_fraction: phot / total\ncompton_energy_transfer: KN sigma_tr/sigma\n+ binned KN dsigma/dT and dsigma/dcos (chi2)\npair_fraction: conv / total (0 below 2 m_e c2)\nphotonuclear_fraction: gamma inelastic / total\n(total includes photonuclear)\n+ final state: 4-momentum closure,\ntarget isotope, two-body ejectile edge\n(G4NucleiProperties masses)"]
  BEAMON["BeamOn -> SteppingAction"] --> MEAS["MC statistical tally\nprimaries_uncollided_fraction /\nprimary_mean_track_length_mm /\nprimaries_photoelectric_first_fraction /\nprimaries_compton_first_mean_transfer_fraction /\nprimaries_pair_first_fraction /\nprimaries_photonuclear_first_fraction /\nphotonuclear_final_state"]
  PRED --> CMP["RunAction::EndOfRunAction\npair predicted vs measured (by measuredField)"]
  MEAS --> CMP
  CMP --> OUT["trech_scores.jsonl\nanalytic_checks[] + within_tolerance\n(classical_predicted, geant4_measured, delta, relative_error)"]
```

## Material-composition probe flow (Geant4 -> ctx.materials + scores)

Opt-in via `materialProbe.enable`. After Initialize the engine reads what Geant4 knows about every
referenced material and hands it to the hook layer (`ctx.materials`) and to scores (`material_probes`).
The magnetic-resonance scenario uses this to weight its signal by the Geant4-derived proton density
instead of hard-coding it.

```mermaid
flowchart LR
  CFG["materialProbe.{enable,materials}"] --> GATHER["GeantRunner\ngather names\n(world+medium+materials[]+volumes[]+extras)"]
  GATHER --> MP["computeMaterialProbes\n(after Initialize)"]
  G4MAT3["G4Material\n(density, VecNbOfAtomsPerVolume,\nelectron density, mean excitation I,\nradiation length)"] --> MP
  MP --> CARRIER["RunOptions.materialProbes\n(shared carrier)"]
  CARRIER --> CTX["RunAction::DispatchHook\nserialize once -> ctx.materials\n(name-keyed: numberDensityPerCm3.H = proton density)"]
  CARRIER --> SCORE2["trech_scores.jsonl\nmaterial_probes[]"]
  CTX --> HOOK["hook layer\n(e.g. Bloch M0 ~ proton density,\nLarmor discovered from FID)"]
  HOOK --> EMIT2["trech_hook_emits.jsonl\nmr_spectrum / mr_fid / mr_summary"]
```

## Magnetic-resonance Stage-2 tissue contrast (multi-run, REAL photons)

The driver `scripts/run_magnetic_resonance_tissues.py` turns Geant4's ignorant proton-density
prediction into a REAL detected photon signal per tissue: it probes N_H(T), runs the scenario
per tissue with the excitation count proportional to N_H(T), and Geant4 produces + transports
every consequent photon into a NaI shell whose deposited energy is the detected signal. No C++.

```mermaid
flowchart LR
  PROBE["trech run (probe)\nmaterialProbe = all tissues"] --> NH["N_H(T) per tissue\n(scores.material_probes, Geant4-ignorant)"]
  NH --> EVT["events(T) = round(base * N_H(T)/N_H(water))"]
  EVT --> EXC["trech run per tissue\nmedium = tissue T\n--events events(T)\n(gamma excitation)"]
  EXC --> G4PH["Geant4 produces EVERY consequent photon\n(Compton/fluorescence/brems)"]
  G4PH --> DET["NaI receiver shell\nvolume_edep_mev (REAL MC tally) = S(T)"]
  DET --> AGG["driver aggregate\nrelative_signal = S(T)/S(water)\ncorr(S, N_H)"]
  NH --> AGG
  AGG --> OUT["out_mr_tissues/trech_hook_emits.jsonl\nmr_tissue_contrast\n(cortical bone ~0.60x water)"]
```

## Magnetic-resonance Stage-3 imaging (gradient frequency encoding -> 1D image)

Single run: Geant4 builds a real NIST-tissue phantom row + supplies per-voxel proton density; the
hook layer applies a readout gradient so each position precesses at its own frequency, then
DFT-reconstructs the proton-density profile -- an actual 1D image line.

```mermaid
flowchart LR
  PHAN["phantom voxel row\n(NIST tissues + air gap + bone)\nreal G4 volumes"] --> G4T["Geant4 transport\nper-voxel edep + clock"]
  PHAN --> RHO["ctx.materials\nrho_i = 1H density per voxel"]
  RHO --> ENC["gradient encoding\nomega(x_i) = gamma*(B0 + Gx*x_i)"]
  ENC --> RO["quadrature readout\nS(t) = sum rho_i e^-t/T2* e^{i dOmega_i t}"]
  RO --> DFT["DFT reconstruction\n|rho_hat(x)| = 1D image line"]
  DFT --> IMG["trech_hook_emits.jsonl\nmr_image_line\n(position recovered <0.01mm,\nair=black, bone=dark)"]
  G4T --> IMG
```

## Magnetic-resonance Stage-4 2D brain image (phantom -> Geant4 PD -> k-space -> image)

The Geant4 scenario builds mobile-¹H proxy materials and reports each tissue's proton density; the
Python driver paints them onto a procedural BrainWeb-inspired head phantom and reconstructs the 2D
image via k-space + FFT.

```mermaid
flowchart LR
  PROXY["proxy materials\nwater(pd) + carbon\n(mobile-1H model)"] --> G4B["Geant4 build + transport\nmaterial_probes"]
  G4B --> PD["proton density per tissue\n(csf/grey/white/fat/skull/air)"]
  PHANT["procedural head phantom\n(skull/CSF/GM/WM/ventricles)"] --> RHO["rho(x,y) = phantom label -> PD"]
  PD --> RHO
  RHO --> KS["k-space = fft2(rho)\n+ mild apodization + noise"]
  KS --> RECON["recon = |ifft2(k)|\n2D brain MRI"]
  RECON --> BOUT["out_mr_brain/mr_brain_image\n(intensity<->PD r=0.998)\n+ 2D validation figure"]
  PD --> RHO3["volumetric phantom\nrho(x,y,z) = label -> PD"]
  RHO3 --> KS3["fftn + apodization + noise\n(2D-matched image SNR)"]
  KS3 --> REC3["|ifftn| volume\n(payload.volume_3d)"]
  REC3 --> GIF3["--out-gif\nmagnetic_resonance_brain.gif\n(slice sweep through the volume)"]
```

## PubChem + Geant4 reaction/chemistry-inference scenario flow

```mermaid
flowchart LR
  FETCH["tools/pubchem fetch\n--cache-dir build/..."] --> CACHE["TRECH_PUBCHEM_CACHE_DIR\nbuild-local PubChem JSON"]
  CACHE --> FORM["Hook substance parser\nformulas, CIDs, XLogP,\nmolar masses"]
  CFGMAT["Scenario materials\nH2O/H/O gases, lipid/cytosol proxies"] --> G4INIT["Geant4 Initialize"]
  G4INIT --> EMC2["G4EmCalculator\ninteraction fingerprints\n(H2O/H2/O2 or membrane/cytosol)"]
  G4INIT --> ETRAN["Scored transport\nctx.event edep + track/step stats"]
  EMC2 --> FEATURES["raw model context\ninteraction + event facts"]
  ETRAN --> FEATURES
  FORM --> SELECT["declared identity/topology\nformula conservation + XLogP"]
  FEATURES --> MODELS["committed held-out models\nmeso H2O hazards\nmicro efflux transport/crossing"]
  SELECT --> MODELS
  MODELS --> OPS["ctx.evolve + ctx.react\ncontextual selection"]
  MATRIX["JS-declared reaction/crossing deltas\nH/O or packet conservation"] --> OPS
  OPS --> LEDGER["operator-owned state\nH2O cycle or membrane efflux"]
  LEDGER --> EMITS["trech_hook_emits.jsonl\nh2o_cycle_summary / efflux_summary\n+ electrolysis molecule packets"]
  EMC2 --> SCORES["trech_scores.jsonl\nanalytic_checks labels"]
  TEACH["reference source\nvalidation-only retired JS laws"] --> PAIR["generic operator/reference gate"]
  EMITS --> VAL["scenario + paired validation\n4/4 observer gaps\n22/22 trust/accounting"]
  PAIR --> VAL
  SCORES --> VAL
```

## CNT gate topology visualization flow

```mermaid
flowchart LR
  CNTJS["cnt_logic_gates.js\nchirality -> band gap\nFermi on/off\nstatic-CMOS gates"] --> G4CNT["Geant4 electron transport\nrepresentative (16,0) CNT channel\nctx.event drive"]
  CNTJS --> TOPO["visual_topologies\nserialized pull-up/pull-down FET paths\nNOT/BUFFER/AND/OR/NAND/NOR/XOR/XNOR"]
  G4CNT --> EMITCNT["trech_hook_emits.jsonl\ncnt_device + cnt_gates_summary"]
  TOPO --> EMITCNT
  CNTJS --> MF1["material_frame stream cnt_transfer_sweep\n(16,0)/(5,5)/(9,0) atoms from (n,m)\nglow = model drain current"]
  CNTJS --> MF2["material_frame stream cnt_cmos_gates\nnetlist per truth row\nFET conductance + node voltages"]
  MF1 --> GIF1["trech-viz --stream cnt_transfer_sweep\ncnt_structure.gif"]
  MF2 --> GIF2["trech-viz --stream cnt_cmos_gates --reframe\ncnt_circuit.gif"]
  PUBNA["PubChem"] -.->|"not used for CNT chirality/device topology"| CNTJS
```

## Geant4 lifecycle wiring (canonical order)

```mermaid
sequenceDiagram
  participant CLI as trech CLI
  participant QJS as QuickJS or V8
  participant HOOK as TRECH_HOOKS (registered)
  participant CFG as Config loader
  participant RM as G4RunManager
  participant DET as DetectorConstruction
  participant PHY as PhysicsList
  participant ACT as ActionInitialization
  CLI->>QJS: execute JS experiment
  QJS->>CFG: provide TRECH_CONFIG (object/JSON/function)
  QJS->>HOOK: register TRECH_HOOKS (optional)
  CLI->>HOOK: dispatch onInit(ctx) before Geant4 build
  HOOK->>CFG: optional deterministic override patch (whitelisted keys)
  CLI->>CFG: apply overrides (seed/events/output)
  CFG->>RM: build and configure
  RM->>DET: Construct()
  RM->>PHY: ConstructProcess()
  RM->>ACT: Build()
  RM->>RM: Initialize()
  RM->>RM: BeamOn(nEvents)
  RM->>HOOK: invoke registered callback points (init/run/event/step)
```

## Real-time lab command loop (bootstrap path)

```mermaid
sequenceDiagram
  participant USER as Lab client (3D UI / stdin)
  participant CLI as trech lab
  participant LAB as LabSession
  participant PLAN as Adaptive round planner
  participant CFG as Config parser
  participant G4 as Geant4 run
  USER->>CLI: JSON command line
  CLI->>LAB: apply action (patch/simulate/snapshot/quit)
  LAB->>CFG: normalize canonical config JSON
  alt action == simulate
    LAB->>PLAN: choose explicit count or EWMA-fit count for targetHz
    PLAN-->>CLI: planned rounds + adaptive/override provenance
    alt first compatible batch
      CLI->>G4: initialize persistent kernel + timed BeamOn
    else later compatible batch
      CLI->>G4: timed BeamOn on initialized kernel
    else kernel-bound config changed
      CLI-->>USER: restart required (no stale patch applied)
    end
    G4-->>CLI: scores + provenance JSONL append
    CLI->>PLAN: observe wall seconds / completed rounds
    PLAN-->>USER: phase=lab_round_plan telemetry
  else action == snapshot
    CLI-->>USER: current config JSON + lab.roundPlanner
  else action == quit
    CLI-->>USER: session closed
  end
```

## Studio optical fidelity + precision (one engine truth, two precision layers)

```mermaid
flowchart LR
  STEP["Geant4 step\npre/post material + ending process"] --> CLASS["SteppingAction\ntransport / boundary / world_boundary\nscatter / interaction"]
  CLASS --> VIZREC["VizRecorder\nposition, time, energy\nmaterial, process, interaction\n+ optical boundary outcome"]
  VIZREC --> TRAJ["trech_viz_trajectories.jsonl"]
  SCO["scores + provenance\nevents, tallies, viz caps/drops"] --> PREC["Studio precision.py"]
  TRAJ --> PARSE["engine/outputs.py"]
  PARSE --> PLAY["render/playback.py\nengine coordinates/times held exactly"]
  PLAY --> AIR["air path\nlabelled; 0.58x width\n0.72x opacity"]
  PLAY --> LIQ["water/glass path\nnormal medium style"]
  PLAY --> SCAT["scatter emphasis\nONLY if Geant4 says scatter"]
  PLAY --> STRENGTH["sampled optical-track count\nsets labelled ribbon width/alpha"]
  PREC --> PREVIEW["preview status + inspector\nMC/sample/process coverage"]
  PREC --> SIDE["capture JSON sidecar\nraster/supersample/frame policy"]
  AIR --> GPU["same WGSL renderer"]
  LIQ --> GPU
  SCAT --> GPU
  STRENGTH --> GPU
  GPU --> PREVIEW
  GPU --> CAP["PNG / MP4 / GIF"]
```

## Water + n-pentane beaker (structure-only PubChem, Geant4-rooted cascade)

```mermaid
flowchart LR
  G4MAT["Geant4 Initialize\nG4_WATER + G4_N-PENTANE\ndensity/composition/number densities"] --> CTXM["ctx.materials + ambient\nmaterial.* cascade seed"]
  G4MAT --> MOPT["MolecularOptics\nGeant4 cross sections -> spectrum\nrelative display_rgb"]
  MOPT --> CTXO["ctx.optics + ambient\noptics.* cascade seed"]
  PC["PubChem cache\nCID + SMILES ONLY"] --> STRUCT["structure atom counts\nno property fields"]
  CTXM --> NANO["nano_pair_descriptors\nheld-out n-alkane trend"]
  CTXO --> NANO
  STRUCT --> NANO
  NANO --> MICRO["density/polarity contrast\nlog vapour pressure + diffusivity"]
  APP["beaker context\n303.15 K, duration, surface/volume\nstill-air boundary"] --> NANO
  APP --> MACRO["macro_beaker_behavior\nphase/layer + evaporation fraction sigma"]
  MICRO --> MACRO
  MACRO --> EMIT["61 material_frame emits\nempty -> pours -> mix/separate -> plume\nphysical + 545x playback clocks"]
  EMIT --> STUDIO["Studio held-frame playback\nscenario-declared clock mapping\nlabelled tint/vapour emphasis"]
  REF["density / vapour pressure / appearance\nvalidation references ONLY"] -.->|"grade gaps; never seed"| VAL["beaker_water_n_pentane_inference\n11 checks"]
  EMIT --> VAL
```

## Duration-independent lava lamp (persistent inferred state, two 3D viewers)

```mermaid
flowchart LR
  G4["Geant4 initialize + configured geantino ticks\nG4_WATER + custom reference wax blend\ncomposition / density / electron density / optics"] --> SEED["ambient material.* seed\n+ heater / ambient / geometry context"]
  SEED --> NANO["nano_material_response\nGeant4 material descriptors"]
  NANO --> MACRO["macro_thermofluid_response\nmelting + heat/phase + viscosity/cohesion\n3D circulation + vorticity + lateral plume\ninterface coupling + sigma"]
  MACRO --> STATE["persistent ordered parcel state\nID + T + liquid fraction + density\nposition + velocity + neighbours"]
  PARAM["typed duration / cadence / parcel count\nheater + ambient conditions"] --> STATE
  MICROSTATE["initial parcel thermal fluctuations\nselect axis + handedness"] --> STEP
  STATE --> STEP["bounded internal steps\ncarrier heat diffusion -> parcel heat/phase\n-> buoyancy + radial/lateral/azimuthal flow\n-> interface coupling/cohesion -> 3D boundaries"]
  STEP --> STATE
  STATE --> DEFAULT["default validation horizon\n120 ticks -> 121 emitted states\n0..600 s physical"]
  STATE --> README["README full-horizon simulation\n100 ticks -> 101 emitted states\n0..600 s physical / 0..10 s playback"]
  STATE --> HORIZON["independent 60 s horizon\npositions match default at t=60"]
  CONTROL["same material, heater=310 K"] --> STATE
  CONTROL --> COOL["60 s control stays solid/dense\nno lighter-than-carrier step"]
  PRECISION["precision refinement\n480 parcels / 0.2 s\nfixed wax inventory"] --> STATE
  DEFAULT --> LINEAGE["persistent IDs -> dual lineage\nfine parcel + observer fluid interface"]
  LINEAGE --> PARCEL["retained fine parcel interface\n19 merges / 18 splits / 43 merged frames"]
  LINEAGE --> SURFACE["material_frame.render_surface\nGaussian field + faded pair necks\npositions/topology unchanged"]
  SURFACE --> STUDIO["Studio marching tetrahedra\nexisting WGSL surface shader"]
  SURFACE --> CLASSIC["classic trech-viz\nPyVista contour"]
  README --> STUDIOGIF["Studio WGSL capture\npost-tick states 1..100"]
  README --> CLASSICGIF["classic PyVista capture\npost-tick states 1..100"]
  SCENE["trech_viz_scene.json\nrotated tubes + labelled viz_* hints"] --> STUDIO
  SCENE --> CLASSIC
  SCENE --> STUDIOGIF
  SCENE --> CLASSICGIF
  STUDIOGIF --> SGIF["studio/tests/reference/lava_lamp.gif"]
  CLASSICGIF --> CGIF["tools/viz/demos/lava_lamp_trech_viz.gif"]
  DEFAULT --> VOLUME["centroid x/y ranges + lateral path\n12-bin azimuth occupancy"]
  VOLUME --> VAL["lava_lamp_inferred_thermofluid\n23 checks"]
  PARCEL --> VAL
  DEFAULT --> VAL
  README --> VAL
  HORIZON --> VAL
  COOL --> VAL
  PRECISION --> VAL
```

Both renderers consume the same scenario-owned persistent IDs, integrated positions, thermodynamic
state, colours, and clock mapping. The README GIFs come from a denser engine run, not from slowing
or interpolating the validation run; each of their 100 frames corresponds to a distinct post-tick
state. The wider observer interface adds smoothstep-faded density only between parcels already
inside its component radius, so it can expose a continuous neck but cannot change the component
graph. The earlier fine parcel interface remains independently emitted and validated.
Duration changes only how long `STEP` runs; it does not select another model or cycle.
Studio uses the WGSL surface path; classic `trech-viz` uses a PyVista contour plus a clock HUD.
Those surface/camera choices are representation only. Geant4 does not solve heat flow or
wax convection; the compact macro response surface and parcel solver remain illustrative.

## Detector + physics assembly (optics + DNA + nuclear-cycle path)

```mermaid
flowchart TB
  CFG["Config detector + optics + chemistry + nuclear cycles"] --> DETB["Detector builder"]
  DETB --> GEO["Medium box geometry\n+ geometry volumes"]
  DETB --> ENV["Environment: temperature/pressure"]
  DETB --> MAT["Materials + properties\n(constant or spectral optics)"]
  CFG --> OPT{optics.enable?}
  CFG --> CHEM{chemistry.enable?}
  CFG --> PLIST{"physics.list?"}
  PLIST -- "empty" --> PHYBASE["Base physics list (QBBC)"]
  PLIST -- "e.g. QGSP_BIC_HP\n(+ radioactive-decay cut)" --> PHYBASE
  OPT -- no --> PHYBASE
  OPT -- yes --> OPTPHYS["G4OpticalPhysics"]
  OPTPHYS --> PHYBASE
  CHEM -- yes --> DNAPHYS["Replace EM with\nG4EmDNAPhysics (option)"]
  CHEM -- yes --> DNACHEM["Register G4EmDNAChemistry\n(solver != stub)"]
  CFG --> NCYCLE["Nuclear cycle analyzer\n(reaction participants -> Q-values,\ncharge/baryon checks)"]
  DNAPHYS --> PHYBASE
  DNACHEM --> PHYBASE
  OPTPHYS --> OP["Optical processes:\nscattering/absorption/refraction"]
  MAT --> OP
  GEO --> SD["Scoring volumes"]
  OP --> SD
  NCYCLE --> SD
```

## Outputs + provenance (JSONL artifacts)

```mermaid
flowchart LR
  RUN["Geant4 run"] --> SCORING["Scoring summaries"]
  RUN --> PROV["Provenance record"]
  SCORING --> S1["trech_scores.jsonl\n(run summaries + volume_edep_mev + DNA/stratify/nuclear flags + analytic_checks + primaries_uncollided)"]
  SCORING --> S2["trech_event_scores.jsonl\n(stratify.enable)"]
  SCORING --> S3["trech_event_features.jsonl\n(stratify.dumpFeatures)"]
  SCORING --> S4["trech_resim_queue.jsonl\n(stratify.dumpResimQueue)"]
  SCORING --> S5["trech_hook_emits.jsonl\n(hook emit records)"]
  S5 --> V1["material_frame -> trech-viz --gif\n(held 3D solver state + samples/charts\n-> side chart panel)"]
  RUN --> VZ["trech run --viz / --viz-all\ntrech_viz_trajectories.jsonl"]
  VZ --> V2["trech-viz --gif --trajectories\n(Geant4 clock replay, fading trails,\nreaction labels, bundles, split panes)"]
  VZ --> V3["track_charts: recorded-track statistics\nvs analytic_checks (dashed formula)"]
  S1 --> V3
  PROV --> P1["trech_provenance.jsonl\n(config + determinism + stratify/nuclear metadata + hook patch/emit/drop counters)"]
  PROV --> P2["determinism/provenance fields\n(determinism_mode, predictive_mode,\nstratify_model_hash, stratify source counts,\nhook_on_* + guardrail counters)"]
```

## System aggregation (point-agnostic ensemble layer)

```mermaid
flowchart LR
  RUN["Geant4 run"] --> SCORE["Run-level totals\n(energy, photons, counts)"]
  SCORE --> SYS["System aggregation\n(point-agnostic densities + event moments)"]
  SYS --> OUTS["trech_scores.jsonl\nsystem_* fields"]
  SYS --> ML["ML/ROM scaling\n(TorchScript)"]
```

## Event stratification + prediction loop (future-facing)

```mermaid
flowchart LR
  EVENTS["Event-level features"] --> SCORE["Event scoring"]
  SCORE --> THR["Thresholds + labels\n(stratify.*)"]
  SCORE --> RUNSTATS["Run-level feature stats\nG4Accumulables merge MT workers"]
  THR --> CLASS["Predictable vs exceptional"]
  CLASS --> RESIM["Resim queue\n(trech_resim_queue.jsonl)"]
  CLASS --> STATS["Aggregate stats\n(distributions, moments)"]
  RUNSTATS --> STATS
  STATS --> MODEL["TorchScript inference\n(LibTorch, required + stratify.modelPath)"]
  MODEL --> PRED["Predicted phenomena"]
  PRED --> COMP["Compare vs observed"]
  COMP --> THR
```

## Scale-up ML loop (Geant4 -> Torch training -> inference gate)

```mermaid
flowchart LR
  SIM["High-fidelity Geant4 runs\n(H2O/CNT scenarios)"] --> FEAT["Event features + run scores\n(JSONL outputs)"]
  FEAT --> DATA["Dataset builder\n(normalize/aggregate/label)"]
  DATA --> TRAIN["Torch training/finetuning\n(export TorchScript)"]
  TRAIN --> VALID["Accuracy + coverage gates\n(compare vs Geant4)"]
  VALID -- pass --> DEPLOY["Deploy TorchScript model\n(stratify.modelPath)"]
  VALID -- fail --> SIM
  DEPLOY --> INFER["Runtime inference\n(rapid surrogate)"]
  INFER --> CONF{"Confidence OK?"}
  CONF -- yes --> PRED["Use prediction\n(lower zoom)"]
  CONF -- no --> RESIM["Queue resim\n(Geant4)"]
  RESIM --> FEAT
```

## Geant4 -> training -> inference linkage (per prediction, per dimension scale)

How each of TRECH's most important learned predictions is produced: which
Geant4 experiments generate the training data, which trainer fits which model
(with its size), which gate decides promotion, and where the engine runs
inference — organized by the dimension scale each prediction operates at.
Shared dataset harvesting for all trainers/planners lives in
`tools/torch/trech_torch/dataset.py` (schemas locked to the C++ side:
`trech_event_features_v1` and `OpticsSurrogate::kCompositionElements`).

| Prediction | Dimension scale | Geant4 experiments executed (training data) | Trainer | Deployed model + size | Promotion gate | Inference site |
|---|---|---|---|---|---|---|
| Material refractive index n (residual over the f-sum extractor) | composition sampled at atomic scale (element mass fractions from Å-level cross sections) -> applied to photon transport at meso scale (mm-m slabs/cups) | `optics_training_panel.js` — one run derives optics for 44 materials via `G4EmCalculator` cross sections + Kramers-Kronig, emitting `element_mass_fractions` per material in `trech_viz_scene.json`; handbook anchors (`data/optics_handbook_anchors.json`) are targets only | `scripts/validate_optics_surrogate.py --export-refraction` (Gaussian process on specific refraction), `--export` (ridge); alt: `tools/torch/trech_torch/train_optics_surrogate.py` (MLP, TorchScript) | **refraction `.json`: 40 training materials, solved at load (~14 KB)** — `data/optics_refraction.json`; ridge `.json`: 46 coefficients (~1.6 KB) — `data/optics_surrogate_ridge.json`, LibTorch-free; MLP `.pt`: ~1.7k params (~19 KB), runs through LibTorch | mean error on materials not trained on: sealed liquids 0.013 (ridge 0.064, extractor 0.185), one material left out 0.039 (0.046, 0.171); per material, used only where its standard error is below the extractor's rms error. The MLP failed on the first 14-material panel → not promoted | `OpticsSurrogate` in `GeantRunner`, opt-in via `optics.derive.surrogateModelPath`: scales (refraction) or shifts (ridge) the derived dispersion curve so transport's RINDEX uses the learned n |
| Event stratification (predictable vs exceptional -> resim gating) | per event, at whatever geometry scale the run uses (nm CNT channel to m-scale box); scale coverage of the training runs is recorded in the manifest | any run with `stratify.enable` + `stratify.dumpFeatures` (e.g. `config_stratify_ml.js`) — each event dumps the 7-feature `trech_event_features_v1` vector + a teacher label from the deterministic `stratify.*Threshold` rules (later: resim-confirmed labels) | `tools/torch/trech_torch/train_event_stratifier.py` (numpy logistic fit; TorchScript export from the same weights) | **logistic `.json`: 8 parameters + 14 scaler values (~1 KB)**, LibTorch-free; optional `.pt` twin (bit-parity ~1e-7) | held-out accuracy must beat the majority-class baseline (`beats_majority_baseline` in the manifest); engine additionally requires `determinism.mode: "predictive"` | `TorchScriptStub` json backend inside `EventStratifier` via `stratify.modelPath`; classified events feed `trech_event_scores.jsonl` (`source: "model"`) and the resim queue |
| Polyurethane per-parcel reaction evolution (eight state fields → six rates + two assignments) | meso (foam parcels in a cup) | `polyurethane_foam.js` reference-teacher runs at 285–310 K and 0.02–0.08 s steps; Geant4 supplies the material/composition base and the property cascade supplies the 16 shared coefficients; `operator_sample.samples[]` expands to one row per parcel sample | `trech-train-surrogate --source hook_emits --tag operator_sample --expand samples --validation-runs ...` | **portable 27→32→8 MLP: 2,216 parameters (~80 KB)** — `data/polyurethane_cascade/meso_reaction_operator.json`, LibTorch-free | 38,565 rows from independent operating-point runs, worst-output R²=0.9929; paired reference/operator observer-gap gate; measured hull and zero missing/scale-mismatched inputs required | `StateEvolution` through `ctx.evolve`: one deterministic batched pass mutates the scenario-owned state arrays; N parcels × K stages are counted as N×K inferences |
| Run/system observables (`system_*` densities, event moments + deposit, secondary-multiplicity and track-length shape: stderr, min/max, zero fraction, skewness, excess kurtosis, multiplicity dispersion index) | run scale -> macro extrapolation substrate | every run (unconditional per-event feature accumulation; MT-merged via accumulables) | none — `OnlineEventStats` is Welford accounting, not a fitted model (optionally torch-tensor-backed) | n/a | n/a | run end: `event_feature_stats` + `system_*` in `trech_scores.jsonl`; the input surface for future ROM/fluid-scale models |

```mermaid
flowchart LR
  subgraph Geant4Experiments["Geant4 experiments (training data)"]
    PANEL["optics_training_panel.js\n44 materials, optics.derive.enable\nG4EmCalculator + KK -> derived n\n+ element_mass_fractions"]
    STRATRUNS["stratify runs\n(stratify.enable + dumpFeatures)\n7-feature vectors + threshold\nteacher labels per event"]
    ANYRUN["every run\n(unconditional event features)"]
  end
  subgraph Training["Training (tools/torch + scripts)"]
    HARVEST["trech_torch.dataset\nshared harvester\n(schema-locked to C++)"]
    RIDGE["refraction model + ridge\nleft-out materials, families, sealed liquids\nvalidate_optics_surrogate.py"]
    MLP["MLP trainer (TorchScript)\ntrain_optics_surrogate.py\n~1.7k params"]
    LOGI["logistic trainer\ntrain_event_stratifier.py\n8 params + scaler"]
  end
  subgraph Models["Deployed models"]
    RJSON["optics refraction .json (states its error)\n+ optics ridge .json\n(LibTorch-free)"]
    LJSON["stratify logistic .json\n~1 KB (LibTorch-free)\n+ optional .pt twin"]
  end
  subgraph Inference["Inference in the engine"]
    OSUR["OpticsSurrogate\noptics.derive.surrogateModelPath\nn -> RINDEX curve shift\n(meso-scale transport)"]
    ESTR["EventStratifier / TorchScriptStub\nstratify.modelPath (predictive mode)\nlabel + score per event"]
    STATS["OnlineEventStats\nWelford moments (no fit)\nsystem_* substrate"]
  end
  PANEL --> HARVEST
  STRATRUNS --> HARVEST
  ANYRUN --> STATS
  HARVEST --> RIDGE --> RJSON --> OSUR
  HARVEST --> MLP -.->|"LOO gate failed on the 14-material panel\n(not promoted)"| RJSON
  HARVEST --> LOGI --> LJSON --> ESTR
  ESTR --> RESIM["resim queue\n(exceptional events)"]
  RESIM -->|"re-simulated in Geant4\n-> new teacher labels"| STRATRUNS
```

### Learning what Geant4 must simulate next (active-learning planner)

The reverse link: `trech-plan-geant4-experiments`
(`tools/torch/trech_torch/plan_experiments.py`) reads the same harvested
datasets the trainers use, measures where the learned predictions are starved,
and emits a ranked machine-readable plan (`geant4_experiment_plan.json`) of
concrete simulation requests — closing the loop from model weakness back to
`trech run` commands.

```mermaid
flowchart LR
  DATA["harvested datasets\n(optics panel + stratify runs\n+ run/provenance metadata)"] --> PLANNER["trech-plan-geant4-experiments"]
  PLANNER --> DIAG1["optics coverage\nthin elements / density gaps\n(air OOD) / LOO hotspots\n/ missing anchors"]
  PLANNER --> DIAG2["event coverage\nlabel balance / degenerate\nfeatures / energy variety\n/ dimension-scale bands"]
  DIAG1 --> PLAN["geant4_experiment_plan.json\nranked recommendations, each with\nscenario + config levers"]
  DIAG2 --> PLAN
  PLAN --> RUN["trech run <scenario>\n(new Geant4 experiments)"]
  RUN --> DATA
```

Dimension-scale bands used for coverage accounting (characteristic length from
`system_volume_mm3` / `detector.mediumBoxMm`): **atomic** (<1 nm, molecular
MD), **nano** (1 nm-1 um, CNT channels), **micro** (1 um-1 mm, cells/membranes),
**meso** (1 mm-1 m, lab bench), **macro** (>1 m). Each stratifier manifest
records which bands its training events came from, so deploying a model at an
uncovered scale is a visible extrapolation, not a silent one.

## Generic surrogate: Torch in ANY scenario (`models[]` + `ctx.predict`)

The two predictions above (optics n, event stratification) are hardwired
call-sites. The **generic surrogate** makes learned inference available to
*every* scenario — present or future — without new C++ per prediction. A
scenario declares named models in config and any hook calls them
deterministically; what a model predicts is defined entirely by the model
file's own named inputs/outputs, so the engine stays physics-agnostic.

- **Declare** (physics-agnostic config collection): `models: [{ name, path }]`
  — `path` points at a `GenericSurrogate`-loadable file (portable `.json`, or
  `.pt` with LibTorch). Normalized single-or-array, conditionally serialized,
  round-trip tested.
  Raw `.pt` modules currently expose positional C++ inference only; named hook/operator calls
  require portable JSON with declared IO. Torch-enabled ML targets/consumers use C++20;
  ordinary builds retain C++17. The conditional `test_torch_backends` gate exercises real modules,
  snapshot identities and strict stratification without treating synthetic models as physics.
- **Call** (hook sideband): `ctx.predict(name, { feature: value, ... })` returns
  `{ outputName: value, ... }`. Ambient Geant4 facts seed the inputs; explicit
  numeric features override keys. Missing required inputs return `null`, extras
  are ignored. Deterministic (pure function of
  weights + numeric inputs); **disabled in strict mode** (returns `null`) and
  enabled in predictive mode, matching the determinism invariant; **logged** as
  `hook_predict_count` + `models_loaded` in scores/provenance.
- **Train** (any scenario's Geant4 outputs): `trech-train-surrogate` harvests
  named numeric columns from `trech_scores.jsonl` / `trech_event_features.jsonl`
  / `trech_hook_emits.jsonl` (`--source`/`--tag`), fits a linear (numpy) or MLP
  (torch) model with baked-in input/output standardisation, and exports the
  portable `generic_surrogate_v1` `.json` (v2 with `--log-outputs`, + optional `.pt`) plus a
  model-size/held-out-metrics manifest.

Positive targets may be fitted in log space. V2 nests the dense layers under `network.layers`
and declares `output_transforms` (`identity`/`exp`); C++ decodes after destandardisation, before
any operator sees the outputs. Failed decoding publishes no partial output. Holdout errors are
always computed after decoding, in physical units. Existing v1 models retain their arithmetic.

The `GenericSurrogate` C++ class (LibTorch-free JSON evaluator) subsumes the two
specialised loaders: it also reads `ridge_optics_n_v1` and
`logistic_stratifier_v1`, so the committed optics/stratifier models are callable
through the same `ctx.predict` path.

```mermaid
flowchart LR
  subgraph AnyScenario["Any scenario (JS)"]
    DECL["models: [{name, path}]\n(config collection)"]
    HOOK["hook: ctx.predict(name, features)\n-> {output: value}"]
  end
  subgraph Engine["Engine (deterministic, logged)"]
    REG["JsRuntime model registry\nloadDeclaredModels()"]
    GS["GenericSurrogate (C++)\nJSON feed-forward, no LibTorch\n(+ ridge/logistic/.pt)"]
    GATE{"determinism\nmode?"}
    PROV["hook_predict_count\nmodels_loaded\n(scores + provenance)"]
  end
  subgraph Training["Training (tools/torch)"]
    HARV["dataset.harvest_table\nscores | event_features | hook_emits"]
    TRAIN["trech-train-surrogate\nlinear (numpy) | MLP (torch)\nbaked standardisation"]
    JSON["generic_surrogate_v1/v2 .json\n(+ optional .pt)"]
  end
  DECL --> REG --> GS
  HOOK --> GATE
  GATE -- predictive --> GS
  GATE -- strict --> NULLV["null (inference disabled)"]
  GS --> HOOK
  HOOK --> PROV
  GEANT["Geant4 run outputs\n(JSONL)"] --> HARV --> TRAIN --> JSON --> DECL
```

Because the harvester reads whatever a run emits (including arbitrary hook-emit
payloads by tag), a new scenario can define a novel observable, emit it, train a
surrogate for it, and consume the surrogate through `ctx.predict` — all without
touching the C++ engine. Demo: `examples/scenarios/surrogate_generic_demo/surrogate_generic_demo.js`.

## Multi-scale inference cascade (`models[].scale` + `ctx.cascade`)

The engine's **core doctrine** ([essential principles](AGENTS.md#essential-project-principles),
[inference workstreams](AGENTS/engine/inference/ROADMAP.md)):
take the precise Geant4 particle/nano base and lift it **scale by scale up the
dimension ladder** (atomic → nano → micro → meso → macro) to the observer scale
— predicting a context's behaviour by default, not one hardcoded quantity per
hand-wired `ctx.predict` call. `ctx.predict` is a single point-predictor;
`ctx.cascade` chains declared models by their `scale` band in one pass, so each
stage's named outputs automatically become the next-higher stage's inputs.
`ctx.cascade(seed, modelNames)` optionally selects one model family when a
scenario declares independent property and per-element-operator models.

The scenario declares WHICH models and at WHAT scale; the engine (`ScaleCascade`)
decides the ordering (ascending scale, dependency-ready first within a band; registration order breaks ties) and the
plumbing. **The bottom of the ladder is auto-seeded from the real Geant4 base**
(workstream 1): `ctx.cascade()` with no argument runs `buildAmbientGeant4Seed`,
which pulls the per-event tallies (`edep_mev`, `track_length_mm`, `step_count`,
`track_count`, `optical_photon_*`) and — when `materialProbe` is on — the
`material.<name>.*` probes (density, electron density, mean-I, X0, per-element
number density) straight off `ctx.event`/`ctx.materials`; an explicit
`ctx.cascade(seed)` overrides/augments per key, and the sorted `__cascade.seedKeys`
report which ambient facts seeded the pass. Deterministic; strict mode returns
null; each ran stage counts as one `hook_predict_count` inference; missing inputs
block that stage and its dependent stages, with `ran:false` and `missingInputs`
recorded; unscaled models run last. Batched operators check intermediates per
element/material or pair/material combination; no zero substitute is inferred
or counted and discrete blocked stages draw no RNG.

**Per-stage trust profile (workstream 3).** Every stage also reports whether it
should be trusted for the point it ran on — the honest low-confidence flags, so a
suspect stage is surfaced, not a silent guess. `__cascade.trace[i]` carries three
groups: **domain coverage** (`inDomain` / `domainMeasured` / `extrapolation` in
training-σ past the hull edge / `maxStandardizedDeviation` / `outOfDomainInputs`;
plus `starvedInputs` — in-range values in an unpopulated training bin, i.e.
density *inside* the hull, not just its edge), **trained-scale band**
(`trainedScale` + `scaleMismatch` when the stage runs off the dimension band it
learned, from the harvester's per-run band tags), and **held-out accuracy carried
with the model** (`holdoutR2` / `holdoutSamples`, `null` for illustrative maps
that carry no metrics — never a fake 0). Run-level rollups
`__cascade.stagesExtrapolating` + `stagesScaleMismatched` + `stagesStarved`, and
the whole run reports `hook_predict_out_of_domain_count` in scores/provenance (a
subset of `hook_predict_count`). `ctx.predict` returns the domain part as a
reserved `__coverage` object. The trainer (`trech-train-surrogate`) exports the
hull + occupancy (`input_domain`), the bands (`trained_scale_bands`) and the
metrics (`holdout`); models without them fall back to heuristic/absent and say so.
Within one cascade pass, starvation and off-band evidence also follow consumed facts. Effective
`starved` / `scaleMismatch` and stage totals include ancestry; `localStarved` /
`localScaleMismatch`, local density/band metadata and sorted `upstreamStarvedInputs` /
`upstreamScaleMismatchedInputs` keep its source visible. Studio's ladder names these consumed
facts. These warnings do not become hull OOD failures or change OOD resim routing.
The extrapolation flag **propagates up the ladder** — a low stage that extrapolates
feeds a suspect value into the next stage's context, whose own coverage then flags
it too. **Acting on the flag:** with `stratify.resimOnLowConfidence`, an event whose
`onEventEnd` inference ran out-of-domain is routed to `trech_resim_queue.jsonl`
(`reason: inference_out_of_domain`) and counted in `stratify_low_confidence_count`.
Independent `stratify.resimOnStarvation` / `resimOnScaleMismatch` opt into sparse-training and
off-trained-band evidence from the same dispatch across all five inference APIs. Cause counts
and enabled reasons remain separate, while the event qualifies and queues once. Feature reasons
retain precedence; queue writing requires `stratify.enable` + `dumpResimQueue`. Strict mode
contributes no inference. These are recorded candidates; no automatic rerun or retraining occurs.

```mermaid
flowchart LR
  subgraph Base["Geant4 particle/nano base (real)"]
    G4["ctx.event edep / tracks\nctx.materials proton density, I, X0"]
  end
  subgraph Cascade["ScaleCascade (one deterministic pass)"]
    SEED["seed context\n{named facts}"]
    A["atomic stage"]
    N["nano stage"]
    MI["micro stage"]
    ME["meso stage"]
    MA["macro stage"]
    U["unscaled (runs last)"]
  end
  OUT["flat context\n{fact + every prediction}\n+ __cascade{stagesRun, stagesExtrapolating, stagesScaleMismatched, stagesStarved, trace, seedKeys}"]
  G4 -->|buildAmbientGeant4Seed| SEED --> A -->|outputs feed inputs| N --> MI --> ME --> MA --> U --> OUT
  OUT --> HOOK["hook reads observer-scale prediction\n(ctx.cascade)"]
```

Each arrow is "lower-scale outputs merged into the context become higher-scale
inputs". Config: `models: [{name, path, scale}]` (`scale` conditionally
serialized → pre-cascade config hashes unchanged). Wiring: `ScaleCascade`
(`src/ml/ScaleCascade.cpp`) over the `JsRuntime` `GenericSurrogate` registry,
exposed as `ctx.cascade(seed?, modelNames?)` with the ambient Geant4 seed built by
`buildAmbientGeant4Seed` (`src/js/JsRuntime.cpp`). All five inference entry points reuse a
lazy seed per hook dispatch, copying it before overrides; the next dispatch invalidates it.
Stage training metadata uses one serializer, with the same property order and null/absent
metrics. Batched joint-domain coverage reuses prediction scratch and standardizes inputs once
before scanning centers in their original order. Demo:
`examples/scenarios/cascade_multiscale_demo/cascade_multiscale_demo.js` (a Geant4 event edep lifted
nano → meso to an observer-scale number, **argument-free** — the seed comes from
the ambient base). Worked observer-scale example:
`examples/scenarios/glass_of_water_shaken/glass_of_water_shaken.js` — a nano MD measures water's
number density + H-bond coordination, `ctx.cascade` lifts them nano → micro →
macro (stage models `data/glass_cascade/`) into the fluid parameters of a
Position-Based-Fluid solver (uniform spatial grid, ~4,300 particles at ~6 mm)
that pours ~1 L into a wide glass, settles, and shakes it (no macro water
property typed; density recovered 0.1% off measured), emitted as `material_frame`s
(particles + the moving glass + a Gaussian surface contract) and fused by classic `trech-viz`
(`tools/viz/demos/render_readme_3d.py`), guarded by
`glass_of_water_shaken_waves`. Tests: `tests/test_scale_cascade.cpp` (C++) + a
two-stage case and an argument-free ambient-seed case in
`tests/test_js_runtime.cpp`. The models that ride the cascade are trained per
band exactly like the generic surrogate above (the glass-of-water stage maps are
still illustrative — density grounded, cohesion/viscosity labelled); the ROADMAP
standing objective tracks growing this from the demo to real chains.

## Engine-side state evolution (`ctx.evolve`)

`ctx.evolve` is the per-element counterpart to the property cascade. A scenario
declares arrays of named state and auxiliary fields plus shared context; the
engine runs scale-tagged `GenericSurrogate` stages for every element, applies
`d_<field>_dt` rates once over `dt`, applies `set_<field>` assignments, enforces
declared bounds, and mutates the caller's `Float64Array`s in place. C++ remains
physics-agnostic: output names define the operation and no chemistry, biology,
fluid, or mechanics domain switch enters the engine.

```mermaid
flowchart LR
  G4["ambient Geant4 facts"] --> CTX["shared named context"]
  STATE["N element states\n+ per-element aux"] --> OP["StateEvolution\nK scale-tagged models"]
  CTX --> OP
  META["operator_role + element_kind\nrequired_context_keys"] --> SELECT["contextual selector\none compatible group"]
  CTX --> SELECT
  MODEL["trained GenericSurrogate\ninput hull + scale + holdout"] --> SELECT
  SELECT --> OP
  SELECT --> SELTRACE["selected / ambiguous / no_compatible\nper-model compatibility trace"]
  OP --> RATE["d_field_dt\naccumulate then integrate once"]
  OP --> SET["set_field\nassignment visible to higher stages"]
  RATE --> NEXT["bounded state at t + dt"]
  SET --> NEXT
  NEXT --> STATE
  OP --> PROV["N×K predict count\nper-element OOD + stage trace"]
```

Strict mode returns `null` and leaves all state arrays untouched. The first
committed operator is the meso polyurethane reaction model: 27 inputs, eight
outputs, 2,216 parameters, a 115,437-row measured training hull, and an
independent 38,565-row holdout whose worst-output R² is 0.9929. It explicitly
carries `measured:false`: the teacher is the retained reduced JS reaction law,
so the paired observer-gap gate proves migration fidelity, not experimental
foam accuracy. It is the promoted polyurethane default after that pair and the
nominal/zero-gravity mechanics guard passed. Local chemical→mechanical coupling now has an
opt-in `constitutive_response` / `foam_parcel` candidate (six state/context inputs → creep/drag/
strength assignments, with log-space drag). It remains experimental: row-level R² ≥0.998 does
not pass the full-run height/lean gates. The default comparison coupling, bond/contact solver
migration and independent physical data remain tracked in `ROADMAP.md`.
Polyurethane no longer names that model on each call: `ctx.evolve` selects the
`reaction_state` / `foam_parcel` group whose required context keys are present.
Multiple compatible groups or no compatible group return `ran:false` with the
selection trace and leave state untouched; `models:[...]` remains the explicit
override.

## Engine-side discrete transitions (`ctx.react`)

`ctx.react` keeps learned stochastic transitions honest without encoding a reaction or membrane
type in C++. Models predict hazards; callers declare integer topology and conserved quantities;
the engine alone draws and mutates.

```mermaid
flowchart LR
  STATE["N integer inventories"] --> MODEL["context-selected\nscale-tagged surrogate"]
  CTX["Geant4/material context\n+ per-element aux + dt"] --> MODEL
  MODEL --> HAZARD["hazard_channel\nor hazard + weight_channel"]
  MATRIX["declared channel deltas"] --> CHECK["exact conservation check\nbefore inference/RNG"]
  CONS["declared atoms / charge /\npacket-count coefficients"] --> CHECK
  CHECK --> DRAW["deterministic per-call draw\n≤1 channel per element"]
  HAZARD --> DRAW
  DRAW --> AVAIL["non-negative availability"]
  AVAIL -->|accepted| APPLY["atomic integer delta"]
  AVAIL -->|rejected| SAME["state unchanged"]
  APPLY --> OUT["attempt / accept / reject\nN×K inference + trust trace"]
  SAME --> OUT
```

Invalid/non-conserving topology stops before inference or drawing. A mixed direct/weighted hazard
interface counts any completed model evaluations but never draws or mutates. Strict mode returns
`null` before consuming the react-call sequence.

The first normal-path consumers are now real rather than schematic:

- H2O electrolysis/combustion: 90 reaction-cell inventories, one phase-eligible channel at a
  time, exact `2 H2O ↔ 2 H2 + O2` conservation, 270,000 in-domain inferences.
- Membrane efflux: `ctx.evolve` advances molecular transport and `ctx.react` applies the
  inside→cleared packet transition; PubChem/Geant4 facts are model inputs, while the classical
  first-order curve is output validation only.

Their retired JS laws exist only under explicit `reference` parameters and feed the generic paired
validator; `tools/validation/js_law_audit.json` prevents either scenario from silently reverting to
an authored normal path.

## Engine-side pair interaction (`ctx.interact`)

`ctx.evolve` moves a per-element law behind inference; `ctx.interact` does the same for the other
half — what one element does *to another*. The engine owns neighbour construction, the canonical
pair order and the equal-and-opposite application; the learned stages own the material response.

```mermaid
flowchart LR
  POS["element positions + cutoff"] --> CELLS["uniform cell list\ncanonical (a,b), a &lt; b\nascending index order"]
  LINKS["declared persistent links\n(bonds, always evaluated)"] --> CELLS
  CELLS --> PAIRS["deduplicated pair list\nbounded by maxPairs\n(truncation reported)"]
  PAIRS --> MODEL["context-selected\nscale-ordered surrogates"]
  GEOM["reserved r, dx/dy/dz, ux/uy/uz, dt"] --> MODEL
  MEMBERS["a_&lt;field&gt; / b_&lt;field&gt; / a_&lt;aux&gt; / b_&lt;aux&gt;\n+ pair state + shared context"] --> MODEL
  MODEL --> OUTS["d_&lt;field&gt;_dt (rate)\nadd_&lt;field&gt; (sum)\nd_/set_ pair state"]
  MODEL -->|"to_a_/to_b_ messages"| SUMS["sum per element\n(complete or not available)"]
  SUMS -->|"next pass over the pairs"| MEMBERS
  OUTS --> ACC["accumulate per element\nsymmetry declared by caller"]
  ACC --> APPLY["apply once + declared bounds\nantisymmetric pair cancels exactly"]
  OUTS --> PSTATE["integrate the pair's own state"]
  APPLY --> OUT["P×K inferences\n+ per-pair trust coverage"]
  PSTATE --> OUT
```

Status: the mechanism is shipped and tested (`tests/test_pair_interaction.cpp`, plus the
`ctx.interact` JS-boundary case). `glass_from_sand` conducts heat through it, by default with one law
per pair of materials and optionally with a message-passing operator. The MD force loop, the
bonded foam network and the PBF neighbourhood sums are still rows in the
[scenario migration ledger](AGENTS/scenarios/migrations/ROADMAP.md), governed by the
[operator migration contract](AGENTS/engine/operators/migration/ROADMAP.md).

## Statistical domain subdivision (`ctx.detectDomains`)

```mermaid
flowchart LR
  STATE["Live per-element feature arrays"] --> PROJ["Original axes and LibTorch principal components"]
  ROUTE["Optional operator routing group IDs"] --> PROJ
  PROJ --> GAP["Recursive projected gap checks"]
  GAP --> DOM["Candidate subdomains and element assignments"]
  DOM --> EMIT["Optional domain_discovery hook emit"]
```

## Declared solid objects (`ctx.evolveSolid`)

The other direction of the ladder: a scenario declares an ideal object and its material, and the
object behaves as the material does. The scenario supplies the two top boxes; the engine decides when
the body changes phase ([contract](docs/engine/scenario_hooks.md#ctxevolvesolid),
examples: [tumbler on a flame](docs/scenarios/glass_tumbler_flame.md),
[sealed vessel under steam](docs/scenarios/glass_vessel_burst.md)). A pressure on a named surface enters while
the body is intact and while it cracks; its work is part of the energy balance.

```mermaid
flowchart TD
  BATCH["trech_glass.js\nbatch + melt reaction + cooling"] --> G4["Geant4 material probe\nelement number densities"]
  SHAPE["trech_cad.js\nvessel / capsule / plate: volumes + mesh"] --> BODY
  G4 --> PROP["ctx.cascade + ctx.evolve\nstiffness, expansion, heat, viscosity"]
  PROP --> BODY["ctx.evolveSolid: declared body"]
  BODY --> INTACT["intact\nheat, relaxation, static stress"]
  INTACT -->|"cooling through the glass transition"| RESIDUAL["residual stress"]
  RESIDUAL --> INTACT
  LOAD["loads\npressure on a named surface"] --> INTACT
  LOAD --> CRACK
  INTACT -->|"pull at a flaw reaches its strength"| CRACK["fracturing\nexplicit dynamics, energy balance"]
  CRACK -->|"no crack grows any more"| DEBRIS["debris\npieces + liquid under gravity"]
```

## Recursive group lifting (`ctx.lift`)

`ctx.cascade` lifts one context vector; `ctx.lift` lifts a population. Every level is a trained set
model applied to each group's members, and its groups become the next level's elements.

```mermaid
flowchart LR
  BASE["base elements\nnamed features + position + weight 1"] --> PART["partition\nlattice (ix,iy,iz) | explicit ids | all"]
  PART --> SLOTS["member slots (ascending)\nsynth present / weight / rel_xyz\nabsent slots = input means"]
  SLOTS --> SET["level model\nv3 DeepSets / MPNN + group_lift"]
  SET --> GROUPS["groups = next elements\noutputs (+ latents), centroid, Σ weight"]
  GROUPS -->|next level| PART
  GROUPS --> TOP["observer (one valid group)\nper-level trust + blocking report"]
```

Over-capacity groups and groups with blocked members are blocked (NaN, `valid:false`); a missing
member feature or context input stops the hierarchy. The trainer
([`trech_torch/hierarchy.py`](tools/torch/trech_torch/hierarchy.py)) replays the same partition
and trains all levels end to end on chained predictions. Status: mechanism and trainer tested on
synthetic data ([contract](docs/inference/group_hierarchy.md)); no scenario uses it yet.

## TRECH -> Geant4 API mapping (where APIs are leveraged)

```mermaid
flowchart LR
  subgraph Trech
    T1["DetectorConstruction"]
    T2["PhysicsList"]
    T3["ActionInitialization"]
    T4["PrimaryGenerator"]
    T5["RunAction"]
    T6["EventAction"]
    T7["SteppingAction"]
    T8["CLI macros/UI"]
  end
  subgraph Geant4
    G1["G4VUserDetectorConstruction"]
    G2["G4VModularPhysicsList"]
    G3["G4VUserActionInitialization"]
    G4["G4VUserPrimaryGeneratorAction"]
    G5["G4UserRunAction"]
    G6["G4UserEventAction"]
    G7["G4UserSteppingAction"]
    G8["G4UImanager / UI session"]
  end
  T1 --> G1
  T2 --> G2
  T3 --> G3
  T4 --> G4
  T5 --> G5
  T6 --> G6
  T7 --> G7
  T8 --> G8
```

## Adaptive work and representation controls

```mermaid
flowchart LR
  UI["Studio precision/resources or CLI"] --> FACTOR["Continuous refinement → scenario axes/bounds"]
  FACTOR --> CFG["Resolved config + provenance"]
  UI --> BUDGET["Predictive simulation time budget"]
  BUDGET --> EVENTS["Serial Geant4: complete event → EWMA remaining work"]
  EVENTS --> ACTUAL["Scores/provenance/scene: actual + requested counts"]
  CFG --> CASCADE["Scale order → dependency-ready stages → optional stage/target limit"]
  CASCADE --> TRACE["Recorded outputs + omitted-stage reasons"]
  ACTUAL --> VIEW["Studio viewer"]
  TRACE --> VIEW
  VIEW --> COST["CPU frame cost + viewport/particle/memory estimates"]
  COST --> DETAIL["Representation tessellation/grid/cache detail"]
  DETAIL --> VIEW
  DATA["Geant4-driven datasets"] --> EVOLVO["Offline Evolvo structure search"]
  EVOLVO --> TEST["Separate selection/test runs → portable GenericSurrogate"]
  TEST --> CASCADE
```

Timing budgets are predictive-only soft event boundaries. Rendering feedback changes no engine
state. Genetic search stays offline; independent held-out accuracy travels with deployed models.

Occupied-state profiles follow the same reference path: optional AO/MO solver → nonuniform
nucleus-centred diameter/radial arrays and complete small-system energy-component grids →
TRECH spectrum/geometry validation + total sums → Studio Electron levels plots / energy-colored
cutaway. The spherical radial measure belongs to the recorded independent reference, not to a
second Studio physics solver. No preset shell geometry enters the renderer.

## Learned CHNO photon observer (experimental)

```mermaid
flowchart LR
  G["Geant4 live element identity / number density"] --> A["Shared table-trained atomic operator\nctx.evolve per atom"]
  A --> P["Declared inventory pooling\ncount bookkeeping"]
  P --> N["Geant4-table-trained nano composition stage"]
  N --> O["Geant4-MC-trained meso observer\nsigmoid fraction outputs"]
  X["Energy + cube path / exposure context"] --> O
  subgraph C["One ctx.cascade property pass"]
    N
    O
  end
  O --> E["onRunStart prediction / trust / global held-out RMSE\nbefore current-run MC"]
  M["Independent Geant4 MC photon counts + energy moments"] --> V["Unchanged observer error gates"]
  E --> V
  V --> D["18 final + 18 fresh-realization cases pass\nsparse-coverage warnings remain visible"]
```

The source domain is a unit-density homogeneous cube with a central +z gamma source,
10–30 keV and 0.25–9 mm half length. Atomic/nano responses consume Geant4 interaction-table
labels; the observer learns actual Monte Carlo count/energy outcomes. No attenuation law drives
the observer. A failed first model is archived; development selection and frozen final-test
evidence are explicit. Passing bounded error gates does not remove the measured sparse-training
warnings or establish experimental accuracy. [Contract and residuals](docs/inference/particle_observer.md).

## Recorded interfaces and 3D scalar inspection

```mermaid
flowchart LR
  I["External measured meshes + calibration / timestamps / validation basis"] --> C["C++ TRECH_INTERFACE_SEQUENCE: format inspection; no accuracy certification"]
  C --> J["JS config / hash / provenance + held native-um interface frames"]
  P["Independent JS 3D Euler: density / x,y,z momentum / energy"] --> G["Recorded x-fastest scalar grid + mask / source / units"]
  A["Independent exact periodic entropy / shear cell averages"] --> Q["C++ TRECH_FIELD_ERROR: co-located L1 / L2 / Linf / bias"]
  P --> Q
  Q --> T["Fixed-time grid / CFL verification; no particle training labels"]
  V["JS typed perspective / orthographic camera; sections / opacity / isovalue / display mode"] --> G
  J --> S["Studio: recorded triangles; display normals only"]
  G --> R["Studio: validated scalar volume / slice / masked surface"]
  R --> E["Same live / capture renderer; display interpolation only"]
  S --> E
  N["No calibrated NaCl recording"] --> B["Unavailable status; no inventory-to-geometry animation"]
```
