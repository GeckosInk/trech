// Optics surrogate training panel.
//
// Derives visible-band optical constants (n, absorption, scatter) for a broad
// set of transparent materials via the same MolecularOptics extractor the
// physics demos use (Geant4 atomic cross sections -> Kramers-Kronig + f-sum
// valence oscillator). One run emits a `derived_optics` block per material
// into trech_viz_scene.json; tools/torch/.../train_optics_surrogate.py harvests
// that as composition -> optics training data, and
// scripts/validate_optics_surrogate.py trains and grades the refractive-index models on it.
//
// Materials are declared by chemical composition only (G4 NIST component refs)
// with handbook densities so the derived electron density / n are physical. No
// handbook refractive index is fed to the engine -- n is always derived. The
// handbook n values live only in the validation script
// (scripts/validate_optics_surrogate.py) as the held-out comparison target.
//
// Run:
//   trech run examples/scenarios/optics_training_panel/optics_training_panel.js \
//        --events 1 --output build/dev/out_optics_panel

TRECH_INCLUDE("../../../js/trech_helpers.js");
const helpers = globalThis.TRECH_HELPERS;
const units = helpers.units;
const geometry = helpers.geometry;

// name, G4 NIST component, handbook density (g/cm^3).  Spread of compositions (hydrocarbons,
// aromatics, chlorinated and oxygenated liquids, oxides, halides) and densities (0.001 .. 3.97).
const panel = [
  ["air",          "G4_AIR",              0.001225],
  ["water",        "G4_WATER",            0.998],
  ["ethanol",      "G4_ETHYL_ALCOHOL",    0.789],
  ["glycerol",     "G4_GLYCEROL",         1.261],
  ["pmma",         "G4_PLEXIGLASS",       1.18],
  ["polyethylene", "G4_POLYETHYLENE",     0.94],
  ["polystyrene",  "G4_POLYSTYRENE",      1.06],
  ["pvc",          "G4_POLYVINYL_CHLORIDE", 1.38],
  ["teflon",       "G4_TEFLON",           2.20],
  ["silica",       "G4_SILICON_DIOXIDE",  2.20],
  ["pyrex",        "G4_Pyrex_Glass",      2.23],
  ["nai",          "G4_SODIUM_IODIDE",    3.667],
  ["lif",          "G4_LITHIUM_FLUORIDE", 2.635],
  ["caf2",         "G4_CALCIUM_FLUORIDE", 3.18],
  // Added 2026-12-26 with the densities of Geant4's own material table (calcite: 2.71, because the
  // table's 2.8 matches no crystal form). Their measured indices are in data/optics_handbook_anchors.json.
  ["pentane",               "G4_N-PENTANE",               0.6262],
  ["hexane",                "G4_N-HEXANE",                0.6603],
  ["heptane",               "G4_N-HEPTANE",               0.68376],
  ["octane",                "G4_OCTANE",                  0.7026],
  ["cyclohexane",           "G4_CYCLOHEXANE",             0.779],
  ["benzene",               "G4_BENZENE",                 0.87865],
  ["toluene",               "G4_TOLUENE",                 0.8669],
  ["xylene",                "G4_XYLENE",                  0.87],
  ["aniline",               "G4_ANILINE",                 1.0235],
  ["pyridine",              "G4_PYRIDINE",                0.9819],
  ["nitrobenzene",          "G4_NITROBENZENE",            1.19867],
  ["carbon_tetrachloride",  "G4_CARBON_TETRACHLORIDE",    1.594],
  ["chloroform",            "G4_CHLOROFORM",              1.4832],
  ["dichloroethane",        "G4_1,2-DICHLOROETHANE",      1.2351],
  ["dichlorodiethyl_ether", "G4_DICHLORODIETHYL_ETHER",   1.2199],
  ["chlorobenzene",         "G4_CHLOROBENZENE",           1.1058],
  ["trichloroethylene",     "G4_TRICHLOROETHYLENE",       1.46],
  ["tetrachloroethylene",   "G4_TETRACHLOROETHYLENE",     1.625],
  ["methanol",              "G4_METHANOL",                0.7914],
  ["propanol",              "G4_N-PROPYL_ALCOHOL",        0.8035],
  ["butanol",               "G4_N-BUTYL_ALCOHOL",         0.8098],
  ["acetone",               "G4_ACETONE",                 0.7899],
  ["diethyl_ether",         "G4_DIETHYL_ETHER",           0.71378],
  ["dimethylformamide",     "G4_N,N-DIMETHYL_FORMAMIDE",  0.9487],
  ["dimethyl_sulfoxide",    "G4_DIMETHYL_SULFOXIDE",      1.1014],
  ["triethyl_phosphate",    "G4_TRIETHYL_PHOSPHATE",      1.07],
  ["magnesium_oxide",       "G4_MAGNESIUM_OXIDE",         3.58],
  ["alumina",               "G4_ALUMINUM_OXIDE",          3.97],
  ["calcium_carbonate",     "G4_CALCIUM_CARBONATE",       2.71],
  ["potassium_iodide",      "G4_POTASSIUM_IODIDE",        3.13]
];

const materials = panel.map(([name, ref, densityGcm3]) => ({
  name: name,
  densityGcm3: densityGcm3,
  components: [{ material: ref, fraction: 1.0 }]
}));

globalThis.TRECH_CONFIG = {
  environment: { worldSizeMm: units.cm(30.0), worldMaterial: "air" },
  beam: { particle: "opticalphoton", energyMeV: 2.25e-6, direction: [0, 0, 1] },
  run: { nEvents: 1, seed: 20260605 },
  determinism: { mode: "strict" },
  materials: materials,
  optics: {
    enable: true,
    derive: {
      enable: true,
      mode: "microscale_geant4",
      energyMinEv: 1.6,
      energyMaxEv: 3.2,
      nEnergyBins: 16,
      kkIntegrationMinEv: 50.0,
      kkIntegrationMaxEv: 200000.0,
      kkIntegrationBins: 256,
      writeSpectrum: true
    }
  },
  viz: TRECH_VIEWS["optics_training_panel"]["viz0"](),
  geometry: {
    volumes: [
      geometry.boxVolume({
        name: "sample",
        material: "water",
        sizeMm: [units.cm(5.0), units.cm(5.0), units.cm(5.0)],
        positionMm: [0, 0, 0]
      })
    ]
  }
};
