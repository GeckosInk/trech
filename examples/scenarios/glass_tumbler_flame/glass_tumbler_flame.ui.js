// Typed inputs for CLI, libraries and Studio. Factories resolve at the physics declaration.
TRECH_PARAMETERS({
"glass": function() { return Object.assign({}, {
  label: "Glass", group: "Material",
  description: "The batch the tumbler is melted from: soda-lime (sand, soda ash, limestone; tableware) or borosilicate " +
               "3.3 (with borax; laboratory glass, a third of the thermal expansion).",
  choices: ["soda_lime", "borosilicate"], default: "soda_lime"
}, {type: "choice"}); },
"cooling": function() { return Object.assign({}, {
  label: "Cooling after forming", group: "Material",
  description: "Tempered: quenched with air jets, which leaves the skin in compression and tension inside. " +
               "Annealed: cooled slowly, which leaves almost no stress.",
  choices: ["tempered", "annealed"], default: "tempered"
}, {type: "choice"}); },
"wall_mm": function() { return Object.assign({}, {
  label: "Wall and base thickness (mm)", group: "Tumbler",
  description: "Thicker glass holds a larger temperature difference between flame and water, and more stress.",
  default: 3.5, min: 2.0, max: 6.0
}, {type: "number"}); },
"water_level_mm": function() { return Object.assign({}, {
  label: "Water depth (mm)", group: "Water", description: "Depth of the water above the base (the tumbler is 90 mm tall).",
  default: 76.0, min: 10.0, max: 80.0
}, {type: "number"}); },
"water_temperature_k": function() { return Object.assign({}, {
  label: "Water start temperature (K)", group: "Water", description: "Temperature of the water when the flame is lit.",
  default: 293.0, min: 276.0, max: 365.0
}, {type: "number"}); },
"flame_temperature_k": function() { return Object.assign({}, {
  label: "Flame gas temperature (K)", group: "Flame", description: "Temperature of the gas under the middle of the base.",
  default: 1900.0, min: 600.0, max: 2300.0
}, {type: "number"}); },
"flame_film_w_m2k": function() { return Object.assign({}, {
  label: "Flame film coefficient (W/m2K)", group: "Flame",
  description: "How strongly the flame hands its heat to the glass under the middle of the base. A soft flame is near 50, " +
               "a hard burner jet 200 or more.",
  default: 250.0, min: 10.0, max: 400.0
}, {type: "number"}); },
"flame_radius_mm": function() { return Object.assign({}, {
  label: "Flame radius (mm)", group: "Flame", description: "Width of the hot footprint under the base.",
  default: 18.0, min: 5.0, max: 40.0
}, {type: "number"}); },
"heating_limit_s": function() { return Object.assign({}, {
  label: "Heating limit (s)", group: "Schedule", description: "Stop after this long if the glass has not broken.",
  default: 60.0, min: 5.0, max: 600.0
}, {type: "number"}); },
"mesh_mm": function() { return Object.assign({}, {
  label: "Mesh size (mm)", group: "Precision",
  description: "Spacing of the glass mesh. Cracks follow it, so pieces smaller than this are not resolved.",
  default: 5.5, min: 4.0, max: 10.0
}, {type: "number"}); }
});
