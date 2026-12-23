#!/usr/bin/env python3
"""js/trech_glass.js and js/trech_cad.js through the engine: chemistry, making and use of an object.

A small plate of soda-lime glass is described by its batch, formed hot, cooled fast or slowly in
ctx.evolveSolid, then heated on one face by a run that no scenario companion touches. Checked:

* a batch keeps its atoms and turns into the expected oxides; unknown inputs are refused;
* the residual tension of the quenched plate is near the exact cooling mode of a plate, the slowly
  cooled plate has almost none;
* looking (dt_s 0) changes nothing, and requests the engine cannot honour are refused by name;
* the same run twice emits the same bytes;
* strict determinism, which switches learned models off, refuses to lift a glass;
* a closed capsule fills its shape, takes a pressure on its inside in strict mode with the hoop
  stress of a thick tube, forgets it when the next call names none, and bursts when it is raised:
  the work of the pressure is booked, and loads the engine cannot honour are refused by name.

Usage: test_glass_solid.py <path to trech>
"""

from __future__ import annotations

import json
import math
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
THICKNESS_MM = 4.0

SCENARIO = """
TRECH_INCLUDE(%(glass)s);
TRECH_INCLUDE(%(cad)s);
const GLASS = globalThis.TRECH_GLASS, CAD = globalThis.TRECH_CAD;
function check(ok, message) { if (!ok) throw new Error("check failed: " + message); }
function refused(action, part) {
  try { action(); } catch (error) { check(String(error.message).includes(part), "'" + error.message + "' should mention " + part); return; }
  throw new Error("check failed: nothing refused " + part);
}
const near = (a, b, tolerance) => Math.abs(a - b) <= tolerance;

const chemistry = GLASS.define("soda_lime").chemistry, oxide = chemistry.oxide_mass_fraction;
check(chemistry.atom_balance_residual < 1e-12, "melting keeps every atom");
check(near(oxide.SiO2, 0.74, 0.01) && near(oxide.Na2O, 0.13, 0.01) && near(oxide.CaO, 0.105, 0.01), "soda-lime oxides " + JSON.stringify(oxide));
check(near(Object.values(chemistry.element_mass_fraction).reduce((a, b) => a + b, 0), 1, 1e-12), "element fractions add up");
check(near(chemistry.glass_mass_per_batch_mass + chemistry.gas_mass_per_batch_mass.CO2 + chemistry.gas_mass_per_batch_mass.H2O, 1, 1e-9),
      "glass and gas weigh what the batch did");
refused(() => GLASS.melt({ silica_sand: 1, moon_dust: 1 }), "moon_dust");
refused(() => GLASS.melt({ soda_ash: 1 }), "silica");
refused(() => GLASS.define("crystal"), "crystal");
refused(() => GLASS.define("soda_lime", { cooling: "wished" }), "wished");
refused(() => CAD.vessel({ innerRadiusMm: 30, heightMm: 5, wallMm: 3, baseMm: 6 }), "base");
const cup = CAD.vessel({ innerRadiusMm: 30, heightMm: 60, wallMm: 3, baseMm: 3, spacingMm: 8 });
check(near(cup.mesh.volumeMm3 / cup.exactVolumeMm3, 1, 0.03), "the mesh fills the shape");

const shape = CAD.plate({ widthMm: 40, depthMm: 40, thicknessMm: %(thickness)s, spacingMm: 6 });
const bodies = ["tempered", "annealed"].map((cooling) => {
  const material = GLASS.define("soda_lime", { cooling });
  return CAD.solid({ name: cooling, shape, material });
});
const layer = shape.mesh.vertices_mm.length / 5;
// Mean stress over the vertices of one layer, away from the edges.
function layerMean(values, k) {
  let sum = 0, count = 0;
  shape.mesh.vertices_mm.slice(0, layer).forEach(([x, y], i) => {
    if (Math.hypot(x, y) < 11) { sum += values[i + k * layer]; count++; }
  });
  return sum / count;
}
globalThis.TRECH_HOOKS = {
  onRunStart(ctx) {
    for (const body of bodies) {
      body.create(ctx);
      let out;
      do { out = body.form(ctx, 200); } while (!out.done);
      const seen = body.advance(ctx, { dt_s: 0, report: ["vertices"] }).vertices, again = body.advance(ctx, { dt_s: 0, report: ["vertices"] });
      check(JSON.stringify(seen) === JSON.stringify(again.vertices) && again.advanced_s === 0, "a look changes nothing");
      const m = body.record();
      ctx.emit("plate", { cooling: body.name, phase: out.phase, middle_mpa: layerMean(seen.principal_stress_mpa, 2),
        skin_mpa: layerMean(seen.least_principal_stress_mpa, 0), out_of_domain: m.out_of_domain, film: body.material.forming.filmWM2K,
        transition_k: m.transition_temperature_k, k: m.conductivity_transition_w_mk,
        stress_per_k: m.young_modulus_gpa * 1e3 * m.expansion_ppm_per_k * 1e-6 / (1 - m.poisson_ratio) });
    }
    const [body] = bodies;
    const on = (surface, film) => [{ surface, film_w_m2k: film, ambient_k: 600 }];
    refused(() => body.advance(ctx, { dt_s: 1, exchanges: on("lid", 10) }), "lid");
    refused(() => body.advance(ctx, { dt_s: 1, exchanges: on("top", NaN) }), "film_w_m2k");
    refused(() => body.advance(ctx, { dt_s: -1 }), "dt_s");
    refused(() => body.advance(ctx, { dt_s: 0, report: ["mood"] }), "mood");
    const warmed = body.advance(ctx, { dt_s: 1, exchanges: on("top", 50) });
    check(near(warmed.heat_in_j[0], warmed.stored_j, 1e-6 * warmed.stored_j) && warmed.stored_j > 0, "heat in is heat stored");
    ctx.emit("warmed", warmed);
  }
};
globalThis.TRECH_CONFIG = {
  beam: { particle: "geantino", energyMeV: 0.0, direction: [0, 0, 1] },
  run: { nEvents: 1, seed: 5, threads: 1 },
  determinism: { mode: "%(mode)s" },
  materials: [bodies[0].geant4Material()],
  materialProbe: { enable: true, materials: [bodies[0].material.name] },
  geometry: { volumes: bodies[0].volumes() },
  models: bodies[0].models()
};
"""

# A made-up brittle material with constant properties and no learned model: the pressure path is
# mechanics only, so it runs in strict mode.
CAPSULE = """
TRECH_INCLUDE(%(cad)s);
const CAD = globalThis.TRECH_CAD;
function check(ok, message) { if (!ok) throw new Error("check failed: " + message); }
function refused(action, part) {
  try { action(); } catch (error) { check(String(error.message).includes(part), "'" + error.message + "' should mention " + part); return; }
  throw new Error("check failed: nothing refused " + part);
}
const material = {
  name: "declared_ceramic", geant4: () => ({ name: "declared_ceramic", densityGcm3: 2.5, components: [{ element: "Si", fraction: 0.4674 }, { element: "O", fraction: 0.5326 }] }),
  models: () => [], flawDepthUm: () => 50, forming: { temperatureK: 300, filmWM2K: 1, airK: 300, flawDepthUm: 50 },
  properties: () => ({ record: {}, properties: { young_modulus_gpa: 70, poisson_ratio: 0.22, density_g_cm3: 2.5, expansion_per_k: 9e-6, toughness_mpa_sqrt_m: 0.75,
    branching_ratio: 2.0, conductivity_w_mk: 1, heat_capacity_j_kgk: 800 } })
};
const Ri = 10, wall = 2, shape = CAD.capsule({ innerRadiusMm: Ri, bodyMm: 30, wallMm: wall, spacingMm: 3 });
check(!shape.mesh.surfaces.rim && Math.abs(shape.mesh.volumeMm3 / shape.exactVolumeMm3 - 1) < 0.03, "a closed capsule fills its shape");
check(Math.abs(shape.contentVolumeMm3(shape.levelMm(0.4 * shape.capacityMm3)) / shape.capacityMm3 - 0.4) < 1e-9, "level and volume agree");
refused(() => shape.levelMm(2 * shape.capacityMm3), "capacity");
const body = CAD.solid({ name: "capsule", shape, material });
const layer = shape.mesh.vertices_mm.length / 5;
globalThis.TRECH_HOOKS = {
  onRunStart(ctx) {
    body.create(ctx);
    const load = (pressure, extra) => body.advance(ctx, Object.assign({ dt_s: 1, report: ["vertices"], loads: [{ surface: "inside", pressure_mpa: pressure }] }, extra));
    refused(() => body.advance(ctx, { dt_s: 1, loads: [{ surface: "lid", pressure_mpa: 1 }] }), "lid");
    refused(() => load(1, { dt_s: 0 }), "dt_s");
    refused(() => load([1, 2]), "pressure");
    refused(() => load(NaN), "pressure_mpa");
    refused(() => body.advance(ctx, { dt_s: 1, loads: [{ surface: "inside", pressure_mpa: 1 }, { surface: "inside", pressure_mpa: 1 }] }), "inside");
    const hoop = (out) => {
      let sum = 0, count = 0;
      for (let i = 0; i < layer; i++)
        if (Math.abs(shape.mesh.vertices_mm[i][2] - shape.heightMm / 2) < 8) { sum += out.vertices.principal_stress_mpa[i]; count++; }
      return sum / count;
    };
    const pressed = load(3), each = load(shape.mesh.vertices_mm.map(() => 3));
    check(pressed.phase === "intact" && Math.abs(hoop(each) / hoop(pressed) - 1) < 1e-9, "one number or one per vertex, the same push");
    const free = body.advance(ctx, { dt_s: 1, report: ["vertices"] });
    ctx.emit("pressed", { hoop_mpa: hoop(pressed), lame_mpa: 3 * (Ri * Ri + (Ri + wall) * (Ri + wall)) / ((Ri + wall) * (Ri + wall) - Ri * Ri), free_mpa: hoop(free) });
    let out = load(20), calls = 0;
    check(out.phase === "fracturing", "a pressure above its strength breaks it");
    while (out.phase === "fracturing" && calls++ < 60) out = body.advance(ctx, { dt_s: { fracturing: 5e-6, debris: 1e-6 }, loads: [{ surface: "inside", pressure_mpa: 20 }] });
    ctx.emit("burst", { phase: out.phase, pieces: out.pieces, fracture: out.fracture });
  }
};
globalThis.TRECH_CONFIG = {
  environment: { worldSizeMm: 200.0 },
  beam: { particle: "geantino", energyMeV: 0.0, direction: [0, 0, 1] },
  run: { nEvents: 1, seed: 5, threads: 1 }, determinism: { mode: "strict" },
  materials: [body.geant4Material()], geometry: { volumes: body.volumes() }
};
"""


def run(trech: str, work: Path, name: str, mode: str = "predictive", text: str = SCENARIO):
    folder = work / name
    folder.mkdir()
    script = folder / "plate.js"
    script.write_text(text % dict(glass=json.dumps(str(ROOT / "js/trech_glass.js")), cad=json.dumps(str(ROOT / "js/trech_cad.js")),
                                  thickness=THICKNESS_MM, mode=mode))
    done = subprocess.run([trech, "run", str(script), "--output", str(folder / "out")], cwd=ROOT, text=True, capture_output=True, timeout=300)
    emits = folder / "out" / "trech_hook_emits.jsonl"
    return done, emits.read_text().splitlines() if emits.exists() else []


def plate_tension(plate: dict) -> float:
    """Middle tension of an infinite plate that freezes in its slowest cooling mode (MPa)."""
    biot = plate["film"] * 0.5e-3 * THICKNESS_MM / plate["k"]
    low, high = 0.0, math.pi / 2
    for _ in range(60):
        l = 0.5 * (low + high)
        low, high = (l, high) if l * math.tan(l) < biot else (low, l)
    return plate["stress_per_k"] * (plate["transition_k"] - 300.0) * (1.0 - math.sin(low) / low)


def main() -> None:
    trech = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(4) as pool:
        work = Path(tmp)
        first, second, strict, capsule = (job.result() for job in [
            pool.submit(run, trech, work, "a"), pool.submit(run, trech, work, "b"), pool.submit(run, trech, work, "strict", "strict"),
            pool.submit(run, trech, work, "capsule", "strict", CAPSULE)])
    done, lines = first
    assert done.returncode == 0, done.stderr[-2000:]
    payloads = lambda rows: [json.dumps([r["tag"], r["payload"]]) for r in map(json.loads, rows)]
    assert payloads(lines) == payloads(second[1]) and len(lines) == 3, "the same run emits the same numbers"
    plates = {row["payload"]["cooling"]: row["payload"] for row in map(json.loads, lines) if row["tag"] == "plate"}
    fast, slow = plates["tempered"], plates["annealed"]
    expected = plate_tension(fast)
    print(f"quenched plate: {fast['middle_mpa']:.2f} MPa in the middle ({expected:.2f} for the exact plate), {fast['skin_mpa']:.2f} at the skin; "
          f"slowly cooled: {slow['middle_mpa']:.3f} MPa")
    assert abs(fast["middle_mpa"] / expected - 1) < 0.15, (fast, expected)
    assert fast["skin_mpa"] < -fast["middle_mpa"], "a quenched skin is pressed harder than the middle is pulled"
    assert 0 <= slow["middle_mpa"] < 0.05 * fast["middle_mpa"]
    assert all(p["phase"] == "intact" and p["out_of_domain"] == 0 for p in plates.values())
    done, lines = strict
    assert done.returncode == 1 and "predictive" in done.stderr and not lines, done.stderr[-2000:]
    done, lines = capsule
    assert done.returncode == 0, done.stderr[-2000:]
    pressed, burst = (json.loads(line)["payload"] for line in lines)
    f = burst["fracture"]
    given = f["stored_j"] + f["pressure_work_j"]
    spent = sum(f[k] for k in ("elastic_j", "kinetic_j", "cohesion_j", "contact_j", "damping_j"))
    print(f"capsule under 3 MPa: hoop {pressed['hoop_mpa']:.2f} MPa ({pressed['lame_mpa']:.2f} for the exact tube), {pressed['free_mpa']:.1e} once released; "
          f"at 20 MPa {burst['pieces']} pieces, pressure work {f['pressure_work_j']:.3f} J over {f['swept_cm3']['inside']:.3f} cm3")
    assert abs(pressed["hoop_mpa"] / pressed["lame_mpa"] - 1) < 0.05 and abs(pressed["free_mpa"]) < 1e-6, pressed
    assert burst["phase"] == "debris" and burst["pieces"] > 1, burst
    assert abs(spent / given - 1) < 3e-3 and abs(f["pressure_work_j"] / (20 * f["swept_cm3"]["inside"]) - 1) < 1e-6, f
    print("glass and CAD modules: all checks passed")


if __name__ == "__main__":
    main()
