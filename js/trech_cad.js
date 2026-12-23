// Ideal objects made of a real material: the "CAD inverse" of TRECH's upward cascade.
//
// A shape here is pure geometry (a vessel, a closed capsule, a plate): it knows its Geant4 volumes and its mesh, and
// nothing about matter. `solid()` makes it out of a material and hands it to the engine:
//
//   const cup   = TRECH_CAD.vessel({ innerRadiusMm: 30, heightMm: 90, wallMm: 3, baseMm: 5 });
//   const glass = TRECH_GLASS.define("soda_lime", { cooling: "tempered" });
//   const body  = TRECH_CAD.solid({ name: "cup", shape: cup, material: glass });
//   ... materials: [body.geant4Material()], geometry: { volumes: body.volumes() }, models: body.models()
//   in a hook:  body.create(ctx);  body.form(ctx) until it returns done;  body.advance(ctx, {...})
//
// What the object does then (warm up, expand, keep residual stress from its own cooling, crack,
// shatter) is the engine's answer (ctx.evolveSolid), computed from properties the material lifts
// from Geant4's composition. Nothing in this file decides behaviour.
//
// A material is any object with:
//   name, geant4()            the Geant4 material entry (elements and density)
//   models()                  the learned models its properties need
//   properties(ctx)           {properties, record}: the ctx.evolveSolid property set
//   flawDepthUm(i, random)    depth of the worst flaw at a surface vertex once handled
//   forming                   {temperatureK, filmWM2K, airK, flawDepthUm}: stress-free start, cooling
//                             and the flaws of the fresh surface
//   (js/trech_glass.js is the first one.)
//
// Mesh: a triangulated surface carried through the wall in layers of prisms, each cut into three
// tetrahedra along the diagonal from its lowest-numbered corner, so neighbours always match. The
// triangles are slightly irregular (declared seed), because cracks follow element faces.
(function () {
  "use strict";
  if (globalThis.TRECH_CAD) return;
  const TAU = 2 * Math.PI;

  function positive(value, label) {
    const n = Number(value);
    if (!(n > 0) || !Number.isFinite(n)) throw new Error("TRECH_CAD: " + label + " must be a positive number");
    return n;
  }
  function whole(value, label) {
    if (!Number.isInteger(value) || value < 1) throw new Error("TRECH_CAD: " + label + " must be a whole number >= 1");
    return value;
  }
  // Small deterministic generator (mulberry32): the mesh never depends on the run's RNG streams.
  function generator(seed) {
    let a = seed >>> 0;
    return () => {
      a = (a + 0x6D2B79F5) >>> 0;
      let t = a;
      t = Math.imul(t ^ (t >>> 15), t | 1);
      t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
  }

  // Triangles between two closed rings of points with increasing angles.
  function strip(a, b) {
    const faces = [], na = a.ids.length, nb = b.ids.length;
    if (na === 1 || nb === 1) {
      const [hub, ring] = na === 1 ? [a, b] : [b, a];
      for (let i = 0; i < ring.ids.length; i++) faces.push([hub.ids[0], ring.ids[i], ring.ids[(i + 1) % ring.ids.length]]);
      return faces;
    }
    const wrap = (x) => x - TAU * Math.round(x / TAU);
    let start = 0;
    for (let j = 1; j < nb; j++) if (Math.abs(wrap(b.angles[j] - a.angles[0])) < Math.abs(wrap(b.angles[start] - a.angles[0]))) start = j;
    const ta = [], tb = [];
    for (let i = 0; i <= na; i++) ta.push(a.angles[i % na] + (i === na ? TAU : 0));
    const base = a.angles[0] + wrap(b.angles[start] - a.angles[0]);
    for (let j = 0; j <= nb; j++) {
      const raw = b.angles[(start + j) % nb] - b.angles[start];
      tb.push(base + (j === nb ? TAU : raw < 0 ? raw + TAU : raw));
    }
    const A = (i) => a.ids[i % na], B = (j) => b.ids[(start + j) % nb];
    for (let i = 0, j = 0; i < na || j < nb;) {
      if (j === nb || (i < na && ta[i + 1] <= tb[j + 1])) { faces.push([A(i), A(i + 1), B(j)]); i++; }
      else { faces.push([A(i), B(j + 1), B(j)]); j++; }
    }
    return faces;
  }

  // Surface points {inner: [x,y,z], outer: [x,y,z]} + triangles -> layered tetrahedra.
  function thicken(points, triangles, layers, rimEdges, names) {
    const n = points.length, vertices = [];
    for (let l = 0; l <= layers; l++) {
      const f = l / layers;
      for (const p of points) vertices.push(p.inner.map((v, k) => Math.round((v + f * (p.outer[k] - v)) * 1e6) / 1e6));
    }
    const volume = (t) => {
      const [a, b, c, d] = t.map((i) => vertices[i]);
      const u = [0, 1, 2].map((k) => b[k] - a[k]), v = [0, 1, 2].map((k) => c[k] - a[k]), w = [0, 1, 2].map((k) => d[k] - a[k]);
      return (u[0] * (v[1] * w[2] - v[2] * w[1]) - u[1] * (v[0] * w[2] - v[2] * w[0]) + u[2] * (v[0] * w[1] - v[1] * w[0])) / 6;
    };
    const tetrahedra = [];
    let total = 0;
    for (let l = 0; l < layers; l++) {
      const lo = l * n, hi = (l + 1) * n;
      for (const face of triangles) {
        const [a, b, c] = face.slice().sort((x, y) => x - y);
        for (const t of [[a + lo, b + lo, c + lo, c + hi], [a + lo, b + lo, b + hi, c + hi], [a + lo, a + hi, b + hi, c + hi]]) {
          const v = volume(t);
          if (v < 0) { const s = t[2]; t[2] = t[3]; t[3] = s; }
          total += Math.abs(v);
          tetrahedra.push(t);
        }
      }
    }
    const rim = [];
    for (let l = 0; l < layers; l++) {
      for (const edge of rimEdges) {
        const [a, b] = edge.slice().sort((x, y) => x - y);
        rim.push([a + l * n, b + l * n, b + (l + 1) * n], [a + l * n, b + (l + 1) * n, a + (l + 1) * n]);
      }
    }
    const surfaces = { [names[0]]: triangles.map((t) => t.slice()), [names[1]]: triangles.map((t) => t.map((i) => i + layers * n)) };
    if (rim.length) surfaces.rim = rim;  // a closed shape has none
    return { vertices_mm: vertices, tetrahedra, volumeMm3: total, surfaces };
  }

  // A round open vessel standing on z = 0: flat base, straight wall.
  function vessel(options) {
    const o = Object.assign({ spacingMm: 5.5, layers: 4, seed: 1, irregularity: 0.22 }, options);
    const Ri = positive(o.innerRadiusMm, "innerRadiusMm"), H = positive(o.heightMm, "heightMm");
    const wall = positive(o.wallMm, "wallMm"), base = positive(o.baseMm, "baseMm"), h = positive(o.spacingMm, "spacingMm");
    const layers = whole(o.layers, "layers");
    if (base >= H) throw new Error("TRECH_CAD: the base is taller than the vessel");
    const Ro = Ri + wall, random = generator(o.seed);
    const around = Math.max(8, Math.round(TAU * (Ri + wall / 2) / h));
    const baseRings = Math.max(2, Math.round(Ri / (h * 0.9))), wallRings = Math.max(2, Math.round((H - base) / (h * 0.87)));
    const points = [], rings = [];
    const add = (r, z, count, phase, loose) => {
      const ring = { ids: [], angles: [] };
      for (let i = 0; i < count; i++) {
        const shake = () => o.irregularity * (random() - 0.5) * 2;
        const angle = TAU * (i + phase + (count > 1 ? 0.8 * shake() : 0)) / count;
        const dr = loose === "r" ? shake() * h * 0.8 : 0, dz = loose === "z" ? shake() * h * 0.8 : 0;
        const ri = r + dr, zi = z + dz, c = Math.cos(angle), s = Math.sin(angle);
        const onWall = z >= base;
        const outer = onWall && r === Ri ? [Ro * c, Ro * s, (zi - base) * H / (H - base)] : [ri * Ro / Ri * c, ri * Ro / Ri * s, 0];
        ring.ids.push(points.length);
        ring.angles.push(angle);
        points.push({ inner: [ri * c, ri * s, onWall && r === Ri ? zi : base], outer });
      }
      rings.push(ring);
    };
    add(0, base, 1, 0, null);
    for (let k = 1; k < baseRings; k++) add(Ri * k / baseRings, base, Math.max(6, Math.round(around * k / baseRings)), 0.5 * (k % 2), "r");
    for (let k = 0; k <= wallRings; k++) add(Ri, base + (H - base) * k / wallRings, around, 0.5 * (k % 2), k > 0 && k < wallRings ? "z" : null);
    const triangles = [];
    for (let k = 1; k < rings.length; k++) triangles.push(...strip(rings[k - 1], rings[k]));
    const top = rings[rings.length - 1].ids;
    const mesh = thicken(points, triangles, layers, top.map((id, i) => [id, top[(i + 1) % top.length]]), ["inside", "outside"]);
    const exact = Math.PI * (Ro * Ro * H - Ri * Ri * (H - base));
    return {
      kind: "vessel", mesh, exactVolumeMm3: exact,
      dimensions: { inner_radius_mm: Ri, outer_radius_mm: Ro, height_mm: H, wall_mm: wall, base_mm: base },
      heightMm: H, contentVolumeMm3: (levelMm) => Math.PI * Ri * Ri * levelMm,
      // Geant4 volumes: the base disc, the wall tube and, when given, what the vessel holds.
      volumes(name, material, contents, offsetZMm) {
        const z0 = offsetZMm || 0;
        const tube = (id, m, ri, ro, z, length, tags) => ({ name: id, material: m,
          shape: { type: "tube", innerRadiusMm: ri, outerRadiusMm: ro, lengthMm: length },
          placement: { parent: "world", positionMm: [0, 0, z0 + z + length / 2], rotationDeg: [0, 0, 0] }, tags });
        const list = [tube(name + "_base", material, 0, Ro, 0, base, ["solid", name]), tube(name + "_wall", material, Ri, Ro, base, H - base, ["solid", name])];
        if (contents) list.push(tube(name + "_contents", contents.material, 0, Ri, base, positive(contents.levelMm, "contents.levelMm"), ["contents", name]));
        return list;
      },
      // Parcels of a liquid filling the vessel to a level above its base.
      fill(levelMm, spacingMm) {
        const d = positive(spacingMm, "fill spacing"), out = [];
        if (!(levelMm > 0) || levelMm > H - base) throw new Error("TRECH_CAD: the level is outside the vessel");
        const m = Math.floor(Ri / d);
        for (let k = 0; (k + 0.5) * d <= levelMm; k++)
          for (let j = -m; j <= m; j++)
            for (let i = -m; i <= m; i++)
              if (Math.hypot(i * d, j * d) <= Ri - d / 2) out.push([i * d, j * d, base + (k + 0.5) * d]);
        return out;
      }
    };
  }

  // A closed round vessel standing on z = 0: a straight tube of `bodyMm` between two half spheres.
  function capsule(options) {
    const o = Object.assign({ spacingMm: 5.5, layers: 4, seed: 1, irregularity: 0.22 }, options);
    const Ri = positive(o.innerRadiusMm, "innerRadiusMm"), L = positive(o.bodyMm, "bodyMm"), wall = positive(o.wallMm, "wallMm");
    const h = positive(o.spacingMm, "spacingMm"), layers = whole(o.layers, "layers"), random = generator(o.seed);
    const Ro = Ri + wall, H = L + 2 * Ro, low = Ro, high = Ro + L;  // centres of the half spheres
    const around = Math.max(8, Math.round(TAU * (Ri + wall / 2) / h));
    const domeRings = Math.max(2, Math.round((Math.PI / 2) * (Ri + wall / 2) / (h * 0.9))), bodyRings = Math.max(2, Math.round(L / (h * 0.87)));
    const points = [], rings = [];
    // A ring at `polar` from the axis of a half sphere, or on the tube (polar = 90 degrees).
    const add = (centre, side, polar, count, phase, loose) => {
      const ring = { ids: [], angles: [] };
      for (let i = 0; i < count; i++) {
        const shake = () => o.irregularity * (random() - 0.5) * 2;
        const angle = TAU * (i + phase + (count > 1 ? 0.8 * shake() : 0)) / count;
        const t = polar + (loose === "polar" ? shake() * h * 0.8 / Ri : 0), z = centre + (loose === "z" ? shake() * h * 0.8 : 0);
        const at = (r) => [r * Math.sin(t) * Math.cos(angle), r * Math.sin(t) * Math.sin(angle), z + side * r * Math.cos(t)];
        ring.ids.push(points.length);
        ring.angles.push(angle);
        points.push({ inner: at(Ri), outer: at(Ro) });
      }
      rings.push(ring);
    };
    const dome = (centre, side, k) => {
      const polar = Math.PI / 2 * k / domeRings;
      if (k === 0) add(centre, side, 0, 1, 0, null);
      else add(centre, side, polar, Math.max(6, Math.round(around * Math.sin(polar))), 0.5 * (k % 2), "polar");
    };
    for (let k = 0; k < domeRings; k++) dome(low, -1, k);
    for (let k = 0; k <= bodyRings; k++) add(low + L * k / bodyRings, 1, Math.PI / 2, around, 0.5 * (k % 2), k > 0 && k < bodyRings ? "z" : null);
    for (let k = domeRings - 1; k >= 0; k--) dome(high, 1, k);
    const triangles = [];
    for (let k = 1; k < rings.length; k++) triangles.push(...strip(rings[k - 1], rings[k]));
    const ball = (r) => 4 / 3 * Math.PI * r * r * r, capacity = ball(Ri) + Math.PI * Ri * Ri * L;
    // Mean square radius of the body of radius r (outer or inner wall) between two heights: a disc of that
    // radius holds exactly the slice's volume.
    const meanSquare = (r, z0, z1) => {
      const antiderivative = (z) => {
        const a = Math.max(-r, Math.min(0, z - low)), b = Math.max(0, Math.min(L, z - low)), c = Math.max(0, Math.min(r, z - high));
        return r * r * a - a * a * a / 3 + r * r * b + r * r * c - c * c * c / 3;
      };
      return (antiderivative(z1) - antiderivative(z0)) / (z1 - z0);
    };
    const contentVolumeMm3 = (levelMm) => levelMm <= 0 ? 0 : Math.PI * meanSquare(Ri, wall, wall + levelMm) * levelMm;
    return {
      kind: "capsule", mesh: thicken(points, triangles, layers, [], ["inside", "outside"]), exactVolumeMm3: ball(Ro) + Math.PI * Ro * Ro * L - capacity,
      dimensions: { inner_radius_mm: Ri, outer_radius_mm: Ro, body_mm: L, height_mm: H, wall_mm: wall },
      heightMm: H, capacityMm3: capacity, contentVolumeMm3,
      // Height of a liquid of this volume above the lowest point inside.
      levelMm(volumeMm3) {
        if (!(volumeMm3 > 0) || volumeMm3 > capacity) throw new Error("TRECH_CAD: the volume is outside the capsule's capacity");
        let a = 0, b = L + 2 * Ri;
        for (let i = 0; i < 60; i++) { const m = 0.5 * (a + b); if (contentVolumeMm3(m) < volumeMm3) a = m; else b = m; }
        return 0.5 * (a + b);
      },
      // Geant4 volumes. The engine has tubes and whole spheres, so each dome is a stack of discs and rings
      // holding the exact volume of their slices.
      volumes(name, material, contents, offsetZMm) {
        const z0 = offsetZMm || 0, slices = 5, list = [];
        const tube = (id, m, r2i, r2o, a, b, tags) => { if (b - a > 1e-9 && r2o - r2i > 1e-9) list.push({ name: id, material: m,
          shape: { type: "tube", innerRadiusMm: Math.sqrt(Math.max(0, r2i)), outerRadiusMm: Math.sqrt(r2o), lengthMm: b - a },
          placement: { parent: "world", positionMm: [0, 0, z0 + (a + b) / 2], rotationDeg: [0, 0, 0] }, tags }); };
        const top = contents ? wall + positive(contents.levelMm, "contents.levelMm") : 0;
        const cuts = [0, wall];
        for (let k = 1; k <= slices; k++) cuts.push(wall + Ri * k / slices);
        for (let k = 0; k <= slices; k++) cuts.push(high + Ri * k / slices);
        cuts.push(H);
        for (let k = 1; k < cuts.length; k++) {
          const a = cuts[k - 1], b = cuts[k], hollow = a >= wall - 1e-9 && b <= H - wall + 1e-9;
          tube(name + "_glass_" + k, material, hollow ? meanSquare(Ri, a, b) : 0, meanSquare(Ro, a, b), a, b, ["solid", name]);
          // The level cuts a slice: the contents then fill its lower part.
          if (hollow && a < top) tube(name + "_contents_" + k, contents.material, 0, Math.min(meanSquare(Ri, a, Math.min(b, top)), meanSquare(Ri, a, b)), a, Math.min(b, top), ["contents", name]);
        }
        return list;
      },
      // Parcels of a liquid filling the vessel to a level above its lowest point inside.
      fill(levelMm, spacingMm) {
        const d = positive(spacingMm, "fill spacing"), out = [], m = Math.floor(Ri / d);
        if (!(levelMm > 0) || levelMm > L + 2 * Ri) throw new Error("TRECH_CAD: the level is outside the vessel");
        for (let k = 0; (k + 0.5) * d <= levelMm; k++) {
          const z = wall + (k + 0.5) * d, off = z < low ? low - z : z > high ? z - high : 0;
          for (let j = -m; j <= m; j++)
            for (let i = -m; i <= m; i++)
              if (Math.hypot(i * d, j * d, off) <= Ri - d / 2) out.push([i * d, j * d, z]);
        }
        return out;
      }
    };
  }

  // A flat rectangular plate, centred on the origin in x and y, from z = 0 to its thickness.
  function plate(options) {
    const o = Object.assign({ spacingMm: 5, layers: 4, seed: 1, irregularity: 0.22 }, options);
    const [lx, ly] = [positive(o.widthMm, "widthMm"), positive(o.depthMm, "depthMm")], t = positive(o.thicknessMm, "thicknessMm");
    const h = positive(o.spacingMm, "spacingMm"), layers = whole(o.layers, "layers"), random = generator(o.seed);
    const nx = Math.max(2, Math.round(lx / h)), ny = Math.max(2, Math.round(ly / h));
    const points = [], triangles = [], id = (i, j) => i + (nx + 1) * j;
    for (let j = 0; j <= ny; j++)
      for (let i = 0; i <= nx; i++) {
        const x = lx * (i / nx - 0.5) + (i > 0 && i < nx ? o.irregularity * (random() - 0.5) * 2 * lx / nx : 0);
        const y = ly * (j / ny - 0.5) + (j > 0 && j < ny ? o.irregularity * (random() - 0.5) * 2 * ly / ny : 0);
        points.push({ inner: [x, y, 0], outer: [x, y, t] });
      }
    for (let j = 0; j < ny; j++)
      for (let i = 0; i < nx; i++) {
        const [a, b, c, d] = [id(i, j), id(i + 1, j), id(i + 1, j + 1), id(i, j + 1)];
        if ((i + j) % 2) triangles.push([a, b, d], [b, c, d]); else triangles.push([a, b, c], [a, c, d]);
      }
    const edges = [];
    for (let i = 0; i < nx; i++) edges.push([id(i, 0), id(i + 1, 0)], [id(i, ny), id(i + 1, ny)]);
    for (let j = 0; j < ny; j++) edges.push([id(0, j), id(0, j + 1)], [id(nx, j), id(nx, j + 1)]);
    return {
      kind: "plate", mesh: thicken(points, triangles, layers, edges, ["bottom", "top"]), exactVolumeMm3: lx * ly * t,
      dimensions: { width_mm: lx, depth_mm: ly, thickness_mm: t }, heightMm: t,
      volumes: (name, material, _contents, offsetZMm) => [{ name, material, shape: { type: "box", sizeMm: [lx, ly, t] },
        placement: { parent: "world", positionMm: [0, 0, (offsetZMm || 0) + t / 2], rotationDeg: [0, 0, 0] }, tags: ["solid", name] }]
    };
  }

  // An ideal shape made of a material. `contents`: {material, levelMm, densityGcm3, parcelMm}.
  function solid(options) {
    const { name, shape, material, contents } = options;
    if (!name || !shape || !shape.mesh || !material || typeof material.properties !== "function")
      throw new Error("TRECH_CAD.solid needs a name, a shape and a material");
    const mesh = shape.mesh, random = generator(options.flawSeed === undefined ? 7 : options.flawSeed);
    const onSurface = new Uint8Array(mesh.vertices_mm.length);
    for (const faces of Object.values(mesh.surfaces)) for (const f of faces) for (const v of f) onSurface[v] = 1;
    const flaws = Array.from(onSurface, (yes, i) => (yes ? material.flawDepthUm(i, random) : 0));
    const surfaces = Object.keys(mesh.surfaces);
    let record = null, forming = null;
    const everywhere = (filmWM2K, ambientK) => surfaces.map((surface) => ({ surface, film_w_m2k: filmWM2K, ambient_k: ambientK }));
    return {
      name, shape, material, surfaces, everywhere, flawDepthUm: flaws,
      models: () => material.models(),
      geant4Material: () => material.geant4(),
      volumes: (offsetZMm) => shape.volumes(name, material.name, contents, offsetZMm),
      record: () => record,
      // Lift the material's properties and declare the body to the engine, hot and free of stress.
      create(ctx) {
        const lifted = material.properties(ctx);
        record = lifted.record;
        const f = material.forming;
        forming = { timeS: 0, lastK: f.temperatureK, dtS: 0.005 };
        return ctx.evolveSolid({
          name, body: { vertices_mm: mesh.vertices_mm, tetrahedra: mesh.tetrahedra, surfaces: mesh.surfaces },
          properties: lifted.properties, flaw_depth_um: flaws.map((d) => (d > 0 ? f.flawDepthUm : 0)), temperature_k: f.temperatureK,
          gravity_m_s2: options.gravity || [0, 0, -9.80665], supports: options.supports || [],
          friction: options.friction === undefined ? 0.4 : options.friction,
          liquid: contents && contents.parcelMm ? { positions_mm: shape.fill(contents.levelMm, contents.parcelMm),
                                                    spacing_mm: contents.parcelMm, density_g_cm3: contents.densityGcm3 } : null,
          dt_s: forming.dtS, exchanges: everywhere(f.filmWM2K, f.airK)
        });
      },
      // One stretch of the object's own cooling from its forming temperature: the residual stress it
      // ends with is whatever this leaves behind. Steps follow the cooling rate, about 2 K each through
      // the transition: the residual stress is then within 3 % of its small-step limit (8 K steps
      // lose 14 %). Call until `done`.
      form(ctx, dropK, report) {
        const f = material.forming, from = forming.lastK;
        let out = null, steps = 0;
        do {
          out = ctx.evolveSolid({ name, dt_s: forming.dtS, exchanges: everywhere(f.filmWM2K, f.airK) });
          forming.timeS += forming.dtS;
          const fell = Math.max(1e-6, forming.lastK - out.temperature_max_k);
          forming.lastK = out.temperature_max_k;
          const wanted = out.temperature_max_k > 650 ? 2 : 25;
          forming.dtS = Math.min(600, forming.dtS * Math.max(0.5, Math.min(1.6, wanted / fell)));
          steps++;
        } while (out.phase === "intact" && from - forming.lastK < dropK && forming.lastK > f.airK + 10 && steps < 1000);
        const done = forming.lastK <= f.airK + 10 || out.phase !== "intact";
        // Finished and cold, the object goes into use: from now on its surface carries handling flaws.
        const last = {};
        if (done && out.phase === "intact") last.flaw_depth_um = flaws;
        if (report || last.flaw_depth_um) out = Object.assign({}, out, ctx.evolveSolid(Object.assign({ name, dt_s: 0, report: report || [] }, last)));
        return Object.assign({}, out, { done, forming_time_s: forming.timeS });
      },
      advance: (ctx, request) => ctx.evolveSolid(Object.assign({ name }, request))
    };
  }

  globalThis.TRECH_CAD = { vessel, capsule, plate, solid };
})();
