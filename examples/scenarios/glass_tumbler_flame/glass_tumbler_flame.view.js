// Representation of recorded state only; these functions never advance simulation state.
//
// Every vertex of the glass and every parcel of water is where the engine put it. Colours, the
// flame's shape, the tripod's legs and the playback speed are choices of this view.
TRECH_VIEWS["glass_tumbler_flame"] = {
// Seconds of playback per recorded frame, by stage: a minute of heating, a millisecond of cracking and
// half a second of falling have to share one film. The HUD always prints the physical time.
"frameS": { forming: 0.06, heating: 0.12, breaking: 0.07, falling: 0.08, survived: 0.12 },
"coolGlass": [0.70, 0.90, 0.92, 0.26],
"hotGlass": [1.00, 0.42, 0.10, 0.85],
"crackGlass": [0.93, 0.98, 1.00, 0.55],
"waterColour": [0.22, 0.55, 0.92, 0.55],

// False colour, not glow: clear at 300 K, orange at 800 K, where real glass only begins to glow.
"glassColour": function(kelvin) {
  const V = TRECH_VIEWS["glass_tumbler_flame"], x = Math.max(0, Math.min(1, (kelvin - 300) / 500));
  return V.coolGlass.map((c, i) => Math.round((c + (V.hotGlass[i] - c) * x) * 100) / 100);
},
// A surface of revolution about z through [radius, z] points.
"turned": function(profile, sides, label, colours, closed) {
  const vertices = [], faces = [], rgba = [], rings = profile.length;
  profile.forEach(([radius, z], k) => {
    for (let i = 0; i < sides; i++) {
      const a = 2 * Math.PI * i / sides;
      vertices.push([Math.round(radius * Math.cos(a) * 100) / 100, Math.round(radius * Math.sin(a) * 100) / 100, z]);
      rgba.push(colours[k]);
    }
  });
  for (let k = 0; k < (closed ? rings : rings - 1); k++)
    for (let i = 0; i < sides; i++) {
      const a = k * sides + i, b = k * sides + (i + 1) % sides, c = ((k + 1) % rings) * sides + i, d = ((k + 1) % rings) * sides + (i + 1) % sides;
      faces.push([a, b, d], [a, d, c]);
    }
  return { shape: "mesh", vertices, faces, vertex_rgba: rgba, label };
},
// The glass skin (coloured by temperature) and the faces the cracks opened, as two meshes so that each
// keeps its own shading. Broken glass has ten times the vertices: 0.1 mm is then plenty for a picture.
"glassMeshes": function(surface, scale) {
  const V = TRECH_VIEWS["glass_tumbler_flame"];
  const part = (wanted, label, colour) => {
    const ids = new Map(), vertices = [], rgba = [], faces = [];
    surface.faces.forEach((face, f) => {
      if (Boolean(surface.crack[f]) !== wanted) return;
      faces.push(face.map((v) => {
        let id = ids.get(v);
        if (id === undefined) {
          id = vertices.length;
          ids.set(v, id);
          vertices.push(surface.vertices_mm[v].map((x) => Math.round(x * scale) / scale));
          if (colour) rgba.push(colour(surface.temperature_k[v]));
        }
        return id;
      }));
    });
    if (!faces.length) return [];
    return [Object.assign({ shape: "mesh", vertices, faces, label }, colour ? { vertex_rgba: rgba } : { color_rgba: V.crackGlass, style: "solid" })];
  };
  return part(false, "glass", V.glassColour).concat(part(true, "fracture faces", null));
},
"stand": function(k) {
  const V = TRECH_VIEWS["glass_tumbler_flame"], steel = [0.42, 0.45, 0.50, 1.0], R = k.RING, z = -R.heightMm;
  const ring = V.turned([[R.innerMm, 0], [R.outerMm, 0], [R.outerMm, z], [R.innerMm, z]], 48, "tripod ring", [steel, steel, steel, steel], true);
  const legs = [0, 1, 2].map((i) => {
    const a = 2 * Math.PI * i / 3 + 0.4, at = R.outerMm - 3;
    return { shape: "cylinder", center: [at * Math.cos(a), at * Math.sin(a), (z + k.BENCH_MM) / 2], radius: 2.2, height: z - k.BENCH_MM, axis: "z",
             style: "solid", color_rgba: steel, label: "tripod leg" };
  });
  return [
    { shape: "box", center: [0, 0, k.BENCH_MM - 3], size: [230, 230, 6], style: "solid", color_rgba: [0.23, 0.21, 0.20, 1.0], label: "bench" },
    { shape: "cylinder", center: [0, 0, (k.BURNER.topMm + k.BENCH_MM) / 2], radius: k.BURNER.radiusMm, height: k.BURNER.topMm - k.BENCH_MM, axis: "z",
      style: "solid", color_rgba: [0.62, 0.50, 0.28, 1.0], label: "burner" },
    ring
  ].concat(legs);
},
"flame": function(k) {
  const V = TRECH_VIEWS["glass_tumbler_flame"], top = k.BURNER.topMm, gap = -top, r = k.BURNER.radiusMm, wide = k.flameRadiusMm;
  const blue = (a) => [0.25, 0.50, 1.0, a], tip = (a) => [1.0, 0.62, 0.20, a], core = (a) => [0.70, 0.95, 1.0, a];
  return [
    V.turned([[0.8 * r, top], [1.1 * r, top + 0.3 * gap], [1.3 * r, top + 0.65 * gap], [wide, -3.0], [1.4 * wide, -1.0]], 40, "flame",
             [blue(0.85), blue(0.80), tip(0.75), tip(0.70), tip(0.35)], false),
    V.turned([[0.55 * r, top], [0.45 * r, top + 0.3 * gap], [0.05 * r, top + 0.65 * gap]], 28, "flame cone", [core(0.95), core(0.95), core(0.9)], false)
  ];
},
"charts": function() {
  return [
    { id: "stress", title: "pull on the weakest spot", x: "flame_time_s", x_label: "flame on for (s)", y_label: "MPa", cursor: true,
      series: [{ key: "stress_mpa", label: "pull", color: "#ff8a5c" },
               { key: "strength_mpa", label: "strength", color: "#cccccc", dashed: true }] },
    { id: "temperature", title: "hottest glass and water", x: "flame_time_s", x_label: "flame on for (s)", y_label: "K", cursor: true,
      series: [{ key: "glass_hottest_k", label: "hottest glass", color: "#f4a261" }, { key: "water_k", label: "water", color: "#4ea8de" }] },
    { id: "energy", title: "where the stored energy goes", x: "crack_time_ms", x_label: "since the crack started (ms)", y_label: "J", cursor: true,
      series: [{ key: "elastic_j", label: "still stored", color: "#9ad0ff" }, { key: "cohesion_j", label: "opening cracks", color: "#e9c46a" },
               { key: "lost_j", label: "ringing and contact", color: "#9b8cff" },
               { key: "kinetic_j", label: "motion", color: "#ef476f" }] }
  ];
},
"emitFrame": function(ctx, st, k) {
  const V = TRECH_VIEWS["glass_tumbler_flame"], solid = st.solid, stage = st.stage, full = stage !== "forming";
  const seen = k.tumbler.advance(ctx, { dt_s: 0, report: full ? ["surface", "liquid"] : ["surface"] });
  const broken = stage === "breaking" || stage === "falling", formingS = st.formingS || 0;
  const step = V.frameS[stage];
  st.playbackS = st.playbackS === undefined ? 0 : st.playbackS + step;
  const water = full ? seen.liquid_mm : [];
  const samples = {}, hud = [k.glass.label, k.glass.coolingLabel];  // short lines: they stand beside the glass
  let clock, phase;
  if (!full) {
    clock = formingS.toFixed(1) + " s after forming";
    phase = "the finished tumbler cools";
    samples.glass_hottest_k = solid.temperature_max_k;
    hud.push("glass up to " + solid.temperature_max_k.toFixed(0) + " K");
  } else if (!broken) {
    clock = "flame on for " + st.timeS.toFixed(1) + " s";
    phase = stage === "survived" ? "the glass held" : "flame under the base";
    samples.flame_time_s = st.timeS;
    samples.glass_hottest_k = solid.temperature_max_k === undefined ? k.glass.forming.airK : solid.temperature_max_k;
    samples.water_k = st.water.temperatureK;
    if (st.trace.length > 0 && solid.failure_index > 0) {
      samples.stress_mpa = solid.principal_stress_mpa;
      samples.strength_mpa = solid.principal_stress_mpa / solid.failure_index;
      hud.push("glass up to " + solid.temperature_max_k.toFixed(0) + " K, water " + st.water.temperatureK.toFixed(0) + " K");
      hud.push("pull " + solid.principal_stress_mpa.toFixed(1) + " of " + samples.strength_mpa.toFixed(1) + " MPa");
    }
  } else {
    const f = solid.fracture, ms = st.breakS * 1000;
    clock = "broke after " + st.failure.time_s.toFixed(1) + " s; now +" + (ms < 1 ? ms.toFixed(3) : ms.toFixed(0)) + " ms";
    phase = stage === "breaking" ? "cracks run through the glass" : "pieces and water fall";
    hud.push("cracked at " + st.failure.stress_mpa.toFixed(1) + " MPa, " + (st.failure.position_mm[2] > 0.5 * k.wallMm ? "water" : "flame") + " side");
    if (f) {
      hud.push(f.pieces + " pieces, up to " + f.max_speed_m_s.toFixed(0) + " m/s");
      if (stage === "breaking") Object.assign(samples, { crack_time_ms: ms, elastic_j: f.elastic_j, cohesion_j: f.cohesion_j, lost_j: f.damping_j + f.contact_j, kinetic_j: f.kinetic_j });
    }
  }
  if (st.residual) hud.push(st.residual.base_middle_tension_mpa.toFixed(1) + " MPa left by its cooling");
  // The flame is drawn while it heats; what it does after the break is not modelled.
  const lit = stage === "heating" || stage === "survived";
  ctx.emit("material_frame", k.helpers.observer.frame({
    physicalTimeS: formingS + st.timeS, playbackTimeS: st.playbackS, timeScale: (formingS + st.timeS - (st.lastFrameS || 0)) / step,
    clockText: clock, phase, lengthUnit: "mm", upAxis: "z", digits: 2,
    positions: water, colors: water.map(() => V.waterColour),
    apparatus: V.stand(k).concat(lit ? V.flame(k) : [], V.glassMeshes(seen.surface, broken ? 10 : 100)),
    renderSurface: water.length ? { mode: "metaball", kernel: "gaussian", grid_spacing_mm: 0.5 * k.PARCEL_MM, sigma_mm: 0.62 * k.PARCEL_MM, iso_level: 0.42,
                                    opacity: V.waterColour[3], gloss: 0.8, fresnel_r0: 0.02, positions_unmodified: true,
                                    policy: "one surface over the engine's water parcels; parcel centres are unchanged" } : undefined,
    legend: k.helpers.observer.legend([["glass, 300 K", V.coolGlass], ["glass, 800 K", V.hotGlass],
                                       ["fracture face", V.crackGlass], ["water", V.waterColour]]),
    // The tumbler moves and breaks, so its Geant4 volumes at rest are not drawn behind it; and splinters fly
    // metres away, so the picture stays on the bench.
    showGeant4Scene: false, viewBounds: { min: [-58, -58, k.BENCH_MM - 35], max: [58, 58, k.tumbler.shape.heightMm + 6] }, camera: { yawDeg: 45, pitchDeg: 7 },
    hud, samples, charts: st.chartsDeclared ? [] : V.charts(),
    motionScope: "glass surface, cracks, pieces and water parcels are the engine's (ctx.evolveSolid); the flame's shape, " +
                 "colours and playback speed are display choices"
  }));
  st.lastFrameS = formingS + st.timeS;
  st.chartsDeclared = true;
}
};
