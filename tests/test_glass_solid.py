#!/usr/bin/env python3
"""js/trech_glass.js and js/trech_cad.js through the engine: chemistry, making and use of an object.

A small plate of soda-lime glass is described by its batch, formed hot, cooled fast or slowly in
ctx.evolveSolid, then heated on one face by a run that no scenario companion touches. Checked:

* a batch keeps its atoms and turns into the expected oxides; unknown inputs are refused;
* the residual tension of the quenched plate is near the exact cooling mode of a plate, the slowly
  cooled plate has almost none;
* looking (dt_s 0) changes nothing, and requests the engine cannot honour are refused by name;
* the same run twice emits the same bytes;
* strict determinism, which switches learned models off, refuses to lift a glass.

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


def run(trech: str, work: Path, name: str, mode: str = "predictive"):
    folder = work / name
    folder.mkdir()
    script = folder / "plate.js"
    script.write_text(SCENARIO % dict(glass=json.dumps(str(ROOT / "js/trech_glass.js")), cad=json.dumps(str(ROOT / "js/trech_cad.js")),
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
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(3) as pool:
        work = Path(tmp)
        first, second, strict = (job.result() for job in [
            pool.submit(run, trech, work, "a"), pool.submit(run, trech, work, "b"), pool.submit(run, trech, work, "strict", "strict")])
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
    print("glass and CAD modules: all checks passed")


if __name__ == "__main__":
    main()
