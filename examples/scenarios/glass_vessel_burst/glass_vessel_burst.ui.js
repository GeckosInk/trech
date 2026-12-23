// Typed inputs for CLI, libraries and Studio. Factories resolve at the physics declaration.
TRECH_PARAMETERS({
"glass": function() { return Object.assign({}, {
  label: "Glass", group: "Material",
  description: "The batch the vessel is melted from: soda-lime (sand, soda ash, limestone) or borosilicate 3.3 (with borax). " +
               "Under pressure the two are about equally strong: scratches decide, not the batch.",
  choices: ["soda_lime", "borosilicate"], default: "soda_lime"
}, {type: "choice"}); },
"cooling": function() { return Object.assign({}, {
  label: "Cooling after forming", group: "Material",
  description: "Annealed: cooled slowly, which leaves almost no stress. Tempered: quenched with air jets, which presses the skin " +
               "together, so that the pressure has to undo that first.",
  choices: ["annealed", "tempered"], default: "annealed"
}, {type: "choice"}); },
"wall_mm": function() { return Object.assign({}, {
  label: "Wall thickness (mm)", group: "Vessel", description: "A thicker wall shares the same pressure over more glass.",
  default: 2.0, min: 1.5, max: 5.0
}, {type: "number"}); },
"fill_fraction": function() { return Object.assign({}, {
  label: "Share of the vessel filled with water", group: "Water",
  description: "The rest is air at one atmosphere when the vessel is sealed. The water swells by a third on its way to 570 K, so a " +
               "fuller vessel has less room for its steam.",
  default: 0.5, min: 0.2, max: 0.6
}, {type: "number"}); },
"oven_temperature_k": function() { return Object.assign({}, {
  label: "Oven temperature (K)", group: "Oven", description: "Temperature of the hot air around the vessel. The water can get no hotter.",
  default: 525.0, min: 380.0, max: 570.0
}, {type: "number"}); },
"oven_film_w_m2k": function() { return Object.assign({}, {
  label: "Oven film coefficient (W/m2K)", group: "Oven",
  description: "How strongly the oven hands its heat to the glass, air flow and radiation together. A still oven is near 30, one with a fan 50 or more.",
  default: 30.0, min: 5.0, max: 100.0
}, {type: "number"}); },
"heating_limit_s": function() { return Object.assign({}, {
  label: "Heating limit (s)", group: "Schedule", description: "Stop after this long if the vessel has not burst and is still warming.",
  default: 6000.0, min: 60.0, max: 20000.0
}, {type: "number"}); },
"mesh_mm": function() { return Object.assign({}, {
  label: "Mesh size (mm)", group: "Precision",
  description: "Spacing of the glass mesh. Cracks follow it, so pieces smaller than this are not resolved.",
  default: 5.0, min: 3.5, max: 6.0
}, {type: "number"}); }
});
