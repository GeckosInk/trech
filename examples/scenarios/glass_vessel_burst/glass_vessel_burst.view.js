// Representation of recorded state only; these functions never advance simulation state.
//
// Every vertex of the glass is where the engine put it. The water is drawn as the parcels that filled the
// vessel when it was sealed, at rest until the break. Colours, the glow of the heating ring and the
// playback speed are choices of this view.
TRECH_VIEWS["glass_vessel_burst"] = {
// Seconds of playback per recorded frame, by stage. The HUD always prints the physical time.
"frameS": { forming: 0.05, heating: 0.09, breaking: 0.08, falling: 0.09, held: 0.12 },
"coolGlass": [0.70, 0.90, 0.92, 0.28],
"hotGlass": [1.00, 0.42, 0.10, 0.85],
"crackGlass": [0.93, 0.98, 1.00, 0.6],
"waterColour": [0.22, 0.55, 0.92, 0.55],

// False colour, not glow: clear at 300 K, orange at 800 K.
"glassColour": function(kelvin) {
  const V = TRECH_VIEWS["glass_vessel_burst"], x = Math.max(0, Math.min(1, (kelvin - 300) / 500));
  return V.coolGlass.map((c, i) => Math.round((c + (V.hotGlass[i] - c) * x) * 100) / 100);
},
"oven": function(k, warm) {
  const turned = k.helpers.observer.turned, steel = [0.42, 0.45, 0.50, 1.0], S = k.STAND, z0 = k.standTopMm, z1 = z0 - S.heightMm;
  const glow = [0.30 + 0.65 * warm, 0.16 + 0.14 * warm, 0.12, 1.0], zg = k.FLOOR_MM + 6;
  const legs = [0, 1, 2].map((i) => {
    const a = 2 * Math.PI * i / 3 + 0.4, at = S.outerMm - 2;
    return { shape: "cylinder", center: [at * Math.cos(a), at * Math.sin(a), (z1 + k.FLOOR_MM) / 2], radius: 1.6, height: z1 - k.FLOOR_MM, axis: "z",
             style: "solid", color_rgba: steel, label: "stand" };
  });
  return [
    { shape: "box", center: [0, 0, k.FLOOR_MM - 3], size: [190, 190, 6], style: "solid", color_rgba: [0.23, 0.21, 0.20, 1.0], label: "oven floor" },
    turned([[S.innerMm, z0], [S.outerMm, z0], [S.outerMm, z1], [S.innerMm, z1]], 48, "stand", [steel, steel, steel, steel], true),
    turned([[42, zg - 2], [46, zg - 2], [46, zg + 2], [42, zg + 2]], 64, "heating ring", [glow, glow, glow, glow], true)
  ].concat(legs);
},
"charts": function() {
  return [
    { id: "pressure", title: "steam and air in the vessel", x: "oven_time_min", x_label: "in the oven for (min)", y_label: "MPa", cursor: true,
      series: [{ key: "pressure_mpa", label: "pressure", color: "#4ea8de" }] },
    { id: "stress", title: "pull on the weakest spot", x: "oven_time_min", x_label: "in the oven for (min)", y_label: "MPa", cursor: true,
      series: [{ key: "stress_mpa", label: "pull", color: "#ff8a5c" }, { key: "strength_mpa", label: "strength", color: "#cccccc", dashed: true }] },
    { id: "energy", title: "what the pressure's work became", x: "crack_time_ms", x_label: "since the crack started (ms)", y_label: "J", cursor: true,
      series: [{ key: "work_j", label: "work of the pressure", color: "#4ea8de" }, { key: "kinetic_j", label: "motion of the glass", color: "#ef476f" },
               { key: "elsewhere_j", label: "cracks, ringing, stored", color: "#e9c46a" }] }
  ];
},
"emitFrame": function(ctx, st, k) {
  const V = TRECH_VIEWS["glass_vessel_burst"], solid = st.solid, stage = st.stage, full = stage !== "forming";
  const seen = k.vessel.advance(ctx, { dt_s: 0, report: full ? ["surface", "liquid"] : ["surface"] });
  const broken = stage === "breaking" || stage === "falling", formingS = st.formingS || 0, step = V.frameS[stage];
  st.playbackS = st.playbackS === undefined ? 0 : st.playbackS + step;
  const water = full ? seen.liquid_mm : [], samples = {}, hud = [k.glass.label, k.glass.coolingLabel];
  let clock, phase;
  if (!full) {
    clock = formingS.toFixed(0) + " s after forming";
    phase = "the finished vessel cools";
    hud.push("glass up to " + solid.temperature_max_k.toFixed(0) + " K");
  } else if (!broken) {
    clock = "in the oven for " + (st.timeS / 60).toFixed(1) + " min";
    phase = stage === "held" ? "the vessel held" : "the oven at " + k.ovenTemperatureK.toFixed(0) + " K";
    samples.oven_time_min = st.timeS / 60;
    samples.pressure_mpa = st.contents.pressureMpa;
    hud.push("water " + st.contents.temperatureK.toFixed(0) + " K, " + (st.contents.pressureMpa / k.OUTSIDE_MPA).toFixed(1) + " atm");
    if (st.trace.length > 0 && solid.failure_index > 0) {
      samples.stress_mpa = solid.principal_stress_mpa;
      samples.strength_mpa = solid.principal_stress_mpa / solid.failure_index;
      hud.push("pull " + solid.principal_stress_mpa.toFixed(1) + " of " + samples.strength_mpa.toFixed(1) + " MPa");
    }
  } else {
    const f = solid.fracture, ms = st.breakS * 1000;
    clock = "burst after " + (st.burst.time_s / 60).toFixed(1) + " min; now +" + ms.toFixed(3) + " ms";
    phase = stage === "breaking" ? "the pressure drives the cracks" : "pieces fly, pressure spent";
    hud.push("burst at " + (st.burst.pressure_mpa / k.OUTSIDE_MPA).toFixed(1) + " atm, water " + st.burst.water_temperature_k.toFixed(0) + " K");
    if (f) {
      hud.push(f.pieces + " pieces, up to " + f.max_speed_m_s.toFixed(0) + " m/s");
      if (stage === "breaking") Object.assign(samples, { crack_time_ms: ms, work_j: f.pressure_work_j, kinetic_j: f.kinetic_j,
        elsewhere_j: f.elastic_j + f.cohesion_j + f.contact_j + f.damping_j });
    }
    hud.push("the water's flash to steam is not modelled");
  }
  const warm = full ? 1 : 0;
  ctx.emit("material_frame", k.helpers.observer.frame({
    physicalTimeS: formingS + st.timeS, playbackTimeS: st.playbackS, timeScale: (formingS + st.timeS - (st.lastFrameS || 0)) / step,
    clockText: clock, phase, lengthUnit: "mm", upAxis: "z", digits: 2,
    positions: water, colors: water.map(() => V.waterColour),
    apparatus: V.oven(k, warm).concat(k.helpers.observer.solidMeshes(seen.surface, { label: "glass", colour: V.glassColour, crackRgba: V.crackGlass, scale: broken ? 10 : 100 })),
    renderSurface: water.length ? { mode: "metaball", kernel: "gaussian", grid_spacing_mm: 0.5 * k.PARCEL_MM, sigma_mm: 0.62 * k.PARCEL_MM, iso_level: 0.42,
                                    opacity: V.waterColour[3], gloss: 0.8, fresnel_r0: 0.02, positions_unmodified: true,
                                    policy: "one surface over the engine's water parcels; parcel centres are unchanged" } : undefined,
    legend: k.helpers.observer.legend([["glass, 300 K", V.coolGlass], ["glass, 800 K", V.hotGlass], ["fracture face", V.crackGlass], ["water", V.waterColour]]),
    showGeant4Scene: false, viewBounds: { min: [-62, -62, k.FLOOR_MM - 8], max: [62, 62, k.vessel.shape.heightMm + 22] }, camera: { yawDeg: 45, pitchDeg: 7 },
    hud, samples, charts: st.chartsDeclared ? [] : V.charts(),
    motionScope: "glass surface, cracks and pieces are the engine's (ctx.evolveSolid); the water is drawn where it was sealed and its swelling and " +
                 "flashing are not shown; colours, the heating ring and playback speed are display choices"
  }));
  st.lastFrameS = formingS + st.timeS;
  st.chartsDeclared = true;
}
};
