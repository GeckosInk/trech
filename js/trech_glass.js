// Glass as an importable material, described from its chemistry and its making.
//
//   const glass = TRECH_GLASS.define("soda_lime", { cooling: "tempered" });
//
// 1. Batch. A recipe of raw ingredients (sand, soda ash, limestone ...) melts into oxides; the
//    carbonates and borates give off CO2 and H2O. Atoms are counted through the reaction, and the
//    element mass fractions become a Geant4 material (`geant4()`).
// 2. Lift. In a run, `properties(ctx)` takes the element number densities Geant4 reports for that
//    material up the scales with learned models (data/glass_material): ion packing and bond energy
//    (nano), stiffness and expansion (micro), and conductivity, heat capacity and viscosity against
//    temperature. The two viscosity models share one role; the engine picks by composition.
// 3. Making. `forming` says how hot the object is formed and how it is cooled. js/trech_cad.js cools
//    the real object that way in the engine, so tempering is not a property: it is what fast cooling
//    leaves in this shape of this glass.
//
// Declared, not lifted (inputs of the material, with their usual values): density, fracture
// toughness, the stress intensity at which cracks fork and the depth of surface flaws. The models are distilled from published composition
// formulas, not trained on measurements or on Geant4 transport; see
// tools/torch/distill_glass_operators.py and docs/scenarios/glass_tumbler_flame.md for how far
// each is from measured glass.
(function () {
  "use strict";
  if (globalThis.TRECH_GLASS) return;

  // Standard atomic weights: only to turn a recipe into mass fractions. Geant4 supplies its own.
  const WEIGHT = { H: 1.008, B: 10.81, C: 12.011, O: 15.999, Na: 22.990, Mg: 24.305, Al: 26.982, Si: 28.085, K: 39.098, Ca: 40.078 };
  const COMPOUNDS = {
    SiO2: { Si: 1, O: 2 }, B2O3: { B: 2, O: 3 }, Al2O3: { Al: 2, O: 3 }, Na2O: { Na: 2, O: 1 }, K2O: { K: 2, O: 1 },
    MgO: { Mg: 1, O: 1 }, CaO: { Ca: 1, O: 1 }, CO2: { C: 1, O: 2 }, H2O: { H: 2, O: 1 }
  };
  // One formula unit of each ingredient, and what melting turns it into.
  const INGREDIENTS = {
    silica_sand: { atoms: { Si: 1, O: 2 }, gives: { SiO2: 1 } },
    soda_ash: { atoms: { Na: 2, C: 1, O: 3 }, gives: { Na2O: 1, CO2: 1 } },
    limestone: { atoms: { Ca: 1, C: 1, O: 3 }, gives: { CaO: 1, CO2: 1 } },
    dolomite: { atoms: { Ca: 1, Mg: 1, C: 2, O: 6 }, gives: { CaO: 1, MgO: 1, CO2: 2 } },
    potash: { atoms: { K: 2, C: 1, O: 3 }, gives: { K2O: 1, CO2: 1 } },
    alumina: { atoms: { Al: 2, O: 3 }, gives: { Al2O3: 1 } },
    boric_acid: { atoms: { H: 3, B: 1, O: 3 }, gives: { B2O3: 0.5, H2O: 1.5 } },
    borax: { atoms: { Na: 2, B: 4, O: 17, H: 20 }, gives: { Na2O: 1, B2O3: 2, H2O: 10 } }
  };
  const GASES = ["CO2", "H2O"];
  const mass = (atoms) => Object.keys(atoms).reduce((m, e) => m + atoms[e] * WEIGHT[e], 0);

  // Melt a batch {ingredient: mass}: any mass unit, the result is per unit of batch.
  function melt(batch) {
    const moles = {}, atomsIn = {}, atomsOut = {};
    let batchMass = 0;
    for (const [name, amount] of Object.entries(batch)) {
      const ingredient = INGREDIENTS[name];
      if (!ingredient) throw new Error("TRECH_GLASS: unknown ingredient '" + name + "' (" + Object.keys(INGREDIENTS).join(", ") + ")");
      if (!(amount >= 0) || !Number.isFinite(amount)) throw new Error("TRECH_GLASS: the amount of " + name + " must not be negative");
      const units = amount / mass(ingredient.atoms);
      batchMass += amount;
      for (const e in ingredient.atoms) atomsIn[e] = (atomsIn[e] || 0) + units * ingredient.atoms[e];
      for (const c in ingredient.gives) moles[c] = (moles[c] || 0) + units * ingredient.gives[c];
    }
    if (!(moles.SiO2 > 0)) throw new Error("TRECH_GLASS: a batch needs silica");
    for (const c in moles) for (const e in COMPOUNDS[c]) atomsOut[e] = (atomsOut[e] || 0) + moles[c] * COMPOUNDS[c][e];
    let residual = 0;
    for (const e in atomsIn) residual = Math.max(residual, Math.abs(atomsIn[e] - (atomsOut[e] || 0)) / atomsIn[e]);
    if (residual > 1e-9) throw new Error("TRECH_GLASS: the melting reaction lost atoms");
    const oxides = Object.keys(COMPOUNDS).filter((c) => !GASES.includes(c) && moles[c] > 0);
    const oxideMass = oxides.reduce((m, c) => m + moles[c] * mass(COMPOUNDS[c]), 0);
    const oxideMoles = oxides.reduce((m, c) => m + moles[c], 0);
    const elementMass = {};
    for (const c of oxides) for (const e in COMPOUNDS[c]) elementMass[e] = (elementMass[e] || 0) + moles[c] * COMPOUNDS[c][e] * WEIGHT[e];
    const share = (list, f) => Object.fromEntries(list.map((k) => [k, f(k)]));
    return {
      oxide_mass_fraction: share(oxides, (c) => moles[c] * mass(COMPOUNDS[c]) / oxideMass),
      oxide_mole_fraction: share(oxides, (c) => moles[c] / oxideMoles),
      element_mass_fraction: share(Object.keys(elementMass), (e) => elementMass[e] / oxideMass),
      gas_mass_per_batch_mass: share(GASES, (c) => (moles[c] || 0) * mass(COMPOUNDS[c]) / batchMass),
      glass_mass_per_batch_mass: oxideMass / batchMass, atom_balance_residual: residual
    };
  }

  const PRESETS = {
    // Container and tableware glass: 74 SiO2, 13 Na2O, 10.5 CaO, 1.3 Al2O3, 0.3 K2O, 0.2 MgO (wt%).
    soda_lime: {
      label: "soda-lime glass", batch: { silica_sand: 74, soda_ash: 22.23, limestone: 18.24, dolomite: 0.915, alumina: 1.3, potash: 0.44 },
      densityGcm3: 2.52, toughnessMpaSqrtM: 0.75, formingTemperatureK: 950
    },
    // Laboratory and oven glass "3.3": 81 SiO2, 12.5 B2O3, 4 Na2O, 2.2 Al2O3 (wt%).
    borosilicate: {
      label: "borosilicate glass 3.3", batch: { silica_sand: 81, borax: 24.61, boric_acid: 6.243, alumina: 2.2, potash: 0.088, limestone: 0.036 },
      densityGcm3: 2.235, toughnessMpaSqrtM: 0.75, formingTemperatureK: 1000
    }
  };
  // How the formed object is cooled: the film coefficient of the air on all its surfaces.
  const COOLING = {
    annealed: { filmWM2K: 2.0, airK: 300, label: "cooled slowly in the lehr" },
    tempered: { filmWM2K: 500.0, airK: 300, label: "quenched with air jets" }
  };
  // Surface flaws set the strength. A surface fresh from the fire is nearly perfect; handling
  // scratches it: most of it carries flaws near `typicalUm`, with a heavy tail (Frechet).
  const FLAWS = { firePolishedUm: 2, typicalUm: 30, tail: 4, deepestUm: 150 };

  // A running crack in glass forks once its stress intensity is about twice the toughness (measured).
  const BRANCHING_RATIO = 2.0;

  const ELEMENTS = ["O", "Si", "B", "Al", "Na", "K", "Mg", "Ca"];
  const HEAT_ROLE = "glass_heat_property", VISCOSITY_ROLE = "glass_viscosity";
  const key = (e) => "number_density_" + e.toLowerCase() + "_nm3";
  const model = (name, scale, extra) => Object.assign({ name, scale, path: "data/glass_material/" + name + ".json" }, extra);
  const MODELS = [
    model("glass_network", "nano"), model("glass_elastic", "micro"), model("glass_expansion", "micro"),
    model("glass_heat_operator", "micro", { operator_role: HEAT_ROLE, required_context_keys: ELEMENTS.map(key) }),
    model("glass_viscosity_soda_lime", "micro", { operator_role: VISCOSITY_ROLE, required_context_keys: ELEMENTS.map(key) }),
    model("glass_viscosity_borosilicate", "micro", { operator_role: VISCOSITY_ROLE, required_context_keys: ELEMENTS.map(key) })
  ];

  // Properties over a temperature grid: ctx.evolve in assignment form (dt 0), one element per point.
  function overTemperature(ctx, role, context, temperatures, fields) {
    const state = Object.fromEntries(fields.map((f) => [f.name, temperatures.map(() => f.start)]));
    const report = ctx.evolve({ dt: 0, fields: fields.map((f) => ({ name: f.name, min: f.min, max: f.max })), state,
                                aux: { temperature_k: temperatures }, context, operator_role: role });
    if (!report || !report.ran) throw new Error("TRECH_GLASS: no " + role + " operator ran (predictive mode and data/glass_material are needed)");
    return { state, inferences: report.inferenceCount || 0, outOfDomain: report.outOfDomainInferences || 0,
             models: (report.trace || report.stages || []).filter((s) => s.ran && s.elementsMatched !== 0).map((s) => s.model) };
  }

  function define(preset, options) {
    const base = typeof preset === "string" ? PRESETS[preset] : preset;
    if (!base) throw new Error("TRECH_GLASS: unknown glass '" + preset + "' (" + Object.keys(PRESETS).join(", ") + ", or a declaration with a batch)");
    const spec = Object.assign({}, base, options);
    const cooling = typeof spec.cooling === "string" || spec.cooling === undefined ? COOLING[spec.cooling || "annealed"] : spec.cooling;
    if (!cooling) throw new Error("TRECH_GLASS: unknown cooling '" + spec.cooling + "' (" + Object.keys(COOLING).join(", ") + ")");
    if (!(spec.densityGcm3 > 0) || !(spec.toughnessMpaSqrtM > 0)) throw new Error("TRECH_GLASS: a glass needs a density and a toughness");
    const chemistry = melt(spec.batch);
    const flaws = Object.assign({}, FLAWS, spec.flaws);
    const name = spec.name || (typeof preset === "string" ? preset + "_glass" : "declared_glass");
    return {
      name, label: spec.label || name, chemistry, batch: spec.batch, coolingLabel: cooling.label || "declared cooling",
      densityGcm3: spec.densityGcm3, toughnessMpaSqrtM: spec.toughnessMpaSqrtM,
      forming: { temperatureK: spec.formingTemperatureK || 950, filmWM2K: cooling.filmWM2K, airK: cooling.airK, flawDepthUm: flaws.firePolishedUm },
      geant4: () => ({ name, densityGcm3: spec.densityGcm3,
        components: Object.entries(chemistry.element_mass_fraction).map(([element, fraction]) => ({ element, fraction })) }),
      models: () => MODELS.map((m) => Object.assign({}, m)),
      flawDepthUm: (_vertex, random) => Math.min(flaws.deepestUm, flaws.typicalUm * Math.pow(-Math.log(Math.max(1e-12, random())), -1 / flaws.tail)),
      properties(ctx) {
        const probe = ctx.materials && ctx.materials[name];
        if (!probe || !probe.available) throw new Error("TRECH_GLASS: materialProbe must include '" + name + "'");
        const context = Object.fromEntries(ELEMENTS.map((e) => [key(e), (probe.numberDensityPerCm3[e] || 0) * 1e-21]));
        const lifted = ctx.cascade(context, ["glass_network", "glass_elastic", "glass_expansion"]);
        if (!lifted) throw new Error("TRECH_GLASS needs determinism.mode = predictive");
        const grid = [];
        for (let t = 280; t <= 1480; t += 40) grid.push(t);
        const heat = overTemperature(ctx, HEAT_ROLE, context, grid, [
          { name: "conductivity_w_mk", min: 0.05, max: 20, start: 1 }, { name: "heat_capacity_j_kgk", min: 50, max: 3000, start: 800 }]);
        // Below the coldest point the viscosity is held: relaxation there would take longer than any run.
        const hot = [];
        for (let t = 760; t <= 1300; t += 15) hot.push(t);
        const flow = overTemperature(ctx, VISCOSITY_ROLE, context, hot, [{ name: "log10_viscosity_pa_s", min: 0, max: 25, start: 12 }]);
        const curve = flow.state.log10_viscosity_pa_s;
        // Where the curve crosses 10^12 Pa s: the usual glass transition temperature.
        let transitionK = null;
        for (let i = 1; i < hot.length && transitionK === null; i++)
          if (curve[i - 1] > 12 && curve[i] <= 12) transitionK = hot[i - 1] + 15 * (curve[i - 1] - 12) / (curve[i - 1] - curve[i]);
        const at = (values, t) => { const i = Math.min(grid.length - 2, Math.floor((t - 280) / 40)), f = (t - grid[i]) / 40; return values[i] * (1 - f) + values[i + 1] * f; };
        return {
          properties: {
            young_modulus_gpa: lifted.young_modulus_gpa, poisson_ratio: lifted.poisson_ratio, density_g_cm3: probe.densityGcm3 || spec.densityGcm3,
            expansion_per_k: lifted.expansion_ppm_per_k * 1e-6, toughness_mpa_sqrt_m: spec.toughnessMpaSqrtM,
            branching_ratio: BRANCHING_RATIO,
            conductivity_w_mk: { temperature_k: grid, value: heat.state.conductivity_w_mk },
            heat_capacity_j_kgk: { temperature_k: grid, value: heat.state.heat_capacity_j_kgk },
            log10_viscosity_pa_s: { temperature_k: hot, value: curve }
          },
          record: {
            glass: name, batch: spec.batch, melt: chemistry, number_density_per_nm3: context,
            packing_fraction: lifted.packing_fraction, bond_energy_density_kj_cm3: lifted.bond_energy_density_kj_cm3,
            young_modulus_gpa: lifted.young_modulus_gpa, poisson_ratio: lifted.poisson_ratio, expansion_ppm_per_k: lifted.expansion_ppm_per_k,
            conductivity_300k_w_mk: at(heat.state.conductivity_w_mk, 300), heat_capacity_300k_j_kgk: at(heat.state.heat_capacity_j_kgk, 300),
            transition_temperature_k: transitionK, conductivity_transition_w_mk: transitionK === null ? null : at(heat.state.conductivity_w_mk, transitionK), density_g_cm3: spec.densityGcm3, toughness_mpa_sqrt_m: spec.toughnessMpaSqrtM, flaws,
            viscosity_models: flow.models, inferences: heat.inferences + flow.inferences, out_of_domain: heat.outOfDomain + flow.outOfDomain,
            cascade: lifted.__cascade
          }
        };
      }
    };
  }

  globalThis.TRECH_GLASS = { INGREDIENTS, PRESETS, COOLING, FLAWS, melt, define };
})();
