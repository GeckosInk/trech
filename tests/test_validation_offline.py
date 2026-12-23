"""Offline input preflight and orchestration tests; no physics or network runs."""

from __future__ import annotations

import contextlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "validation"))

from trech_validation.pubchem_inputs import (  # noqa: E402
    COMPOUNDS, cache_errors, main, run_errors, runs_summary, snapshot, snapshot_errors)
from trech_validation.cases import CaseResult  # noqa: E402
from trech_validation.report import portable_path, write_report  # noqa: E402
from trech_validation.__main__ import main as validation_main  # noqa: E402


def write_cache(root: Path) -> None:
    root.mkdir(parents=True, exist_ok=True)
    formulas = {"water": "H2O", "hydrogen": "H2", "oxygen": "O2"}
    for index, name in enumerate(COMPOUNDS):
        slug = re.sub(r"[^a-z0-9]+", "-", name.strip().lower()).strip("-")
        (root / f"{slug}.json").write_text(json.dumps({
            "cid": index + 1, "smiles": "O", "molecular_formula": formulas.get(name, "C"),
            "xlogp": 0, "molecular_weight": "18.015",
        }))


class CachePreflightTests(unittest.TestCase):
    def test_complete_cache_is_read_only_without_network_or_subprocess(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write_cache(root)
            before = {p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in root.iterdir()}
            with patch("urllib.request.urlopen", side_effect=AssertionError("network forbidden")), \
                    patch("subprocess.run", side_effect=AssertionError("subprocess forbidden")), \
                    contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(main(["--cache-dir", str(root), "--all"]), 0)
            after = {p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in root.iterdir()}
            self.assertEqual(before, after)

    def test_missing_and_corrupt_records_are_reported_together(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "water.json").write_text("{bad json")
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                self.assertEqual(main(["--cache-dir", str(root), "water", "hydrogen"]), 2)
            self.assertIn(str(root / "water.json"), stderr.getvalue())
            self.assertIn(str(root / "hydrogen.json"), stderr.getvalue())
            self.assertIn("No network request was attempted", stderr.getvalue())

    def test_invalid_required_values_fail_with_field_names(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "benzene.json").write_text(json.dumps({
                "cid": True, "smiles": "", "molecular_formula": "C6H6",
                "xlogp": None, "molecular_weight": "nan",
            }))
            errors = cache_errors(root, ["benzene"])
            self.assertEqual(len(errors), 1)
            for field in ("cid", "smiles", "xlogp", "molecular_weight"):
                self.assertIn(field, errors[0])
            (root / "water.json").write_text(json.dumps({
                "cid": 1, "smiles": "O", "molecular_formula": "H2",
            }))
            self.assertIn("molecular_formula=H2O", cache_errors(root, ["water"])[0])

    def test_no_legacy_fallback_for_an_incomplete_selected_cache(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            selected = root / "selected"
            selected.mkdir()
            write_cache(root / "legacy")
            errors = cache_errors(selected, ["water"])
            self.assertEqual(len(errors), 1)
            self.assertIn(str(selected / "water.json"), errors[0])


class SnapshotPinningTests(unittest.TestCase):
    def test_snapshot_detects_changed_unpinned_and_edited_records(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write_cache(root)
            pinned = snapshot(root, COMPOUNDS)
            self.assertEqual(snapshot(root, reversed(COMPOUNDS)), pinned)  # order independent
            self.assertEqual(snapshot_errors(root, COMPOUNDS, pinned), [])
            record = json.loads((root / "water.json").read_text())
            record["xlogp"] = 1  # still a valid record, but not the pinned bytes
            (root / "water.json").write_text(json.dumps(record))
            self.assertEqual(cache_errors(root, ["water"]), [])
            errors = snapshot_errors(root, COMPOUNDS, pinned)
            self.assertEqual(len(errors), 1)
            self.assertIn("water.json", errors[0])
            partial = snapshot(root, ["benzene"])
            self.assertIn("not pinned", snapshot_errors(root, ["water"], partial)[0])
            edited = json.loads(json.dumps(pinned))
            edited["records"]["water"]["sha256"] = "0" * 64
            self.assertIn("edited or truncated", snapshot_errors(root, ["water"], edited)[0])
            self.assertIn("schema", snapshot_errors(root, ["water"], {"records": {}})[0])

    def test_cli_writes_and_enforces_a_snapshot_without_touching_the_cache(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "cache"
            write_cache(root)
            manifest = Path(directory) / "pins" / "snapshot.json"
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(main(["--cache-dir", str(root), "--all", "--write-snapshot", str(manifest)]), 0)
            written = json.loads(manifest.read_text())
            self.assertIn(written["snapshot_sha256"], out.getvalue())
            before = {p.name: p.read_bytes() for p in root.iterdir()}
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(main(["--cache-dir", str(root), "--all", "--snapshot", str(manifest)]), 0)
            self.assertEqual(before, {p.name: p.read_bytes() for p in root.iterdir()})
            (root / "oxygen.json").write_text((root / "oxygen.json").read_text() + " ")
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                self.assertEqual(main(["--cache-dir", str(root), "--all", "--snapshot", str(manifest)]), 3)
            self.assertIn("oxygen.json", stderr.getvalue())
            self.assertIn("No network request was attempted", stderr.getvalue())


class RunInputsTests(unittest.TestCase):
    """A run's provenance `pubchem_inputs` (written by the engine) against a pinned snapshot."""

    def write_run(self, run: Path, block) -> None:
        run.mkdir(parents=True)
        records = [{"phase": "run_start"}, {"phase": "run_end"}]
        if block is not None:
            records[-1]["pubchem_inputs"] = block
        (run / "trech_provenance.jsonl").write_text("\n".join(json.dumps(r) for r in records) + "\n")

    def test_run_reads_are_checked_against_the_snapshot(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write_cache(root / "cache")
            pinned = snapshot(root / "cache", COMPOUNDS)
            read = snapshot(root / "cache", ["water", "benzene"])  # the engine's block has this shape
            self.write_run(root / "ok", read)
            self.assertEqual(run_errors(root / "ok", pinned), [])
            self.write_run(root / "none", None)
            self.assertEqual(run_errors(root / "none", pinned), [])
            changed = json.loads(json.dumps(read))
            changed["records"]["water"]["sha256"] = "1" * 64
            changed["snapshot_sha256"] = snapshot.__globals__["_digest"](changed["records"])
            self.write_run(root / "changed", changed)
            errors = run_errors(root / "changed", pinned)
            self.assertEqual(len(errors), 1)
            self.assertIn("'water'", errors[0])
            self.assertIn("not pin", run_errors(root / "ok", snapshot(root / "cache", ["water"]))[0])
            forged = json.loads(json.dumps(read))
            forged["records"]["water"]["bytes"] = 1
            self.write_run(root / "forged", forged)
            self.assertIn("does not match its records", run_errors(root / "forged", pinned)[0])
            manifest = root / "pins.json"
            manifest.write_text(json.dumps(pinned))
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(main(["--snapshot", str(manifest), "--run", str(root / "ok")]), 0)
            self.assertIn("2 PubChem record(s) read, all pinned", out.getvalue())
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(main(["--snapshot", str(manifest), "--run", str(root / "changed")]), 3)

    def test_refresh_snapshot_pins_what_the_runs_read(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache, runs = root / "cache", root / "runs"
            write_cache(cache)
            runs.mkdir()
            self.write_run(runs / "out_a", snapshot(cache, ["water"]))
            self.write_run(runs / "out_b", snapshot(cache, ["water", "benzene"]))
            self.write_run(runs / "out_none", None)
            target = runs / "pubchem_input_snapshot.json"
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(main(["--cache-dir", str(cache), "--from-runs", str(runs),
                                       "--write-snapshot", str(target)]), 0)
            written = json.loads(target.read_text())
            self.assertEqual(written, snapshot(cache, ["benzene", "water"]))
            self.assertEqual(runs_summary(runs, target)["status"], "consistent")
            # A record refetched after a run read it shows up as that run's mismatch.
            (cache / "water.json").write_text((cache / "water.json").read_text() + " ")
            with contextlib.redirect_stdout(io.StringIO()):
                main(["--cache-dir", str(cache), "--from-runs", str(runs), "--write-snapshot", str(target)])
            self.assertEqual(sorted(runs_summary(runs, target)["mismatched"]), ["out_a", "out_b"])
            # No run read PubChem: a stale snapshot is removed, not rewritten empty.
            for run in ("out_a", "out_b"):
                (runs / run / "trech_provenance.jsonl").unlink()
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(main(["--cache-dir", str(cache), "--from-runs", str(runs),
                                       "--write-snapshot", str(target)]), 0)
            self.assertFalse(target.exists())
            self.assertIn("no snapshot written", out.getvalue())
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                main(["--cache-dir", str(cache), "--from-runs", str(runs), "--all"])


class ReportSnapshotTests(unittest.TestCase):
    """The validation report names the PubChem inputs it was graded on."""

    def report(self, runs: Path) -> tuple[str, dict]:
        result = CaseResult(name="c", description="d", category="x", status="pass")
        write_report([result], runs / "r.md", runs / "r.json", runs_dir=runs)
        return (runs / "r.md").read_text(), json.loads((runs / "r.json").read_text())

    def test_runs_dir_never_records_the_home_directory(self):
        # Committed reports once recorded /Users/<author>/... as runs_dir (fixed 2026-11-26).
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
            runs = Path(directory)
            markdown, payload = self.report(runs)
            self.assertEqual(payload["runs_dir"], runs.resolve().relative_to(Path.cwd().resolve()).as_posix())
            self.assertIn(f"- runs_dir: `{payload['runs_dir']}`", markdown)
        self.assertEqual(portable_path(Path.home() / "outside" / "runs"), "~/outside/runs")

    def test_recorded_invalid_and_absent_snapshots(self):
        with tempfile.TemporaryDirectory() as directory:
            runs = Path(directory)
            markdown, payload = self.report(runs)
            self.assertIn("no snapshot recorded", markdown)
            self.assertEqual(payload["pubchem_inputs"], {"status": "absent"})
            cache = runs / "cache"
            write_cache(cache)
            pinned = snapshot(cache, ["water", "oxygen"])
            (runs / "pubchem_input_snapshot.json").write_text(json.dumps(pinned))
            markdown, payload = self.report(runs)
            self.assertIn(pinned["snapshot_sha256"], markdown)
            self.assertEqual(payload["pubchem_inputs"], {"status": "recorded", "records": 2,
                                                         "snapshot_sha256": pinned["snapshot_sha256"]})
            self.assertEqual(payload["pubchem_runs"], {"status": "consistent", "checked": [], "mismatched": {}})
            pinned["records"]["water"]["bytes"] += 1
            (runs / "pubchem_input_snapshot.json").write_text(json.dumps(pinned))
            markdown, payload = self.report(runs)
            self.assertIn("INVALID snapshot", markdown)
            self.assertEqual(payload["pubchem_runs"]["status"], "no_snapshot")
            self.assertEqual(payload["pubchem_inputs"]["status"], "invalid")
            (runs / "pubchem_input_snapshot.json").write_text("{")
            self.assertEqual(self.report(runs)[1]["pubchem_inputs"]["status"], "invalid")


    def test_every_run_that_read_pubchem_is_listed_against_the_snapshot(self):
        with tempfile.TemporaryDirectory() as directory:
            runs = Path(directory)
            cache = runs / "cache"
            write_cache(cache)
            pinned = snapshot(cache, ["water", "oxygen"])
            (runs / "pubchem_input_snapshot.json").write_text(json.dumps(pinned))
            writer = RunInputsTests()
            writer.write_run(runs / "out_ok", snapshot(cache, ["water"]))
            writer.write_run(runs / "out_none", None)
            writer.write_run(runs / "out_unpinned", snapshot(cache, ["water", "benzene"]))
            markdown, payload = self.report(runs)
            self.assertEqual(payload["pubchem_runs"]["status"], "mismatch")
            self.assertEqual(payload["pubchem_runs"]["checked"], ["out_ok", "out_unpinned"])
            self.assertEqual(list(payload["pubchem_runs"]["mismatched"]), ["out_unpinned"])
            self.assertIn("MISMATCH in 1 of 2 run(s)", markdown)
            self.assertIn("`out_unpinned`: 'benzene'", markdown)
            failures = write_report([CaseResult(name="c", description="d", category="x", status="pass")],
                                    runs / "r.md", runs / "r.json", runs_dir=runs)
            self.assertEqual(len(failures), 1)
            self.assertTrue(failures[0].startswith("pubchem_runs: out_unpinned: 'benzene'"))
            # The suite CLI fails on the mismatch even though every case passed.
            with patch("trech_validation.__main__.run_all",
                       return_value=[CaseResult(name="c", description="d", category="x", status="pass")]), \
                    contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as err:
                code = validation_main(["--runs-dir", str(runs), "--report", str(runs / "r.md"),
                                        "--json", str(runs / "r.json")])
            self.assertEqual(code, 1)
            self.assertIn("input integrity failure: pubchem_runs: out_unpinned", err.getvalue())
            (runs / "out_unpinned" / "trech_provenance.jsonl").unlink()
            markdown, payload = self.report(runs)
            self.assertEqual(payload["pubchem_runs"]["status"], "consistent")
            self.assertIn("- pubchem_runs: 1 run(s) read PubChem records, every one pinned", markdown)
            self.assertEqual(write_report([], runs / "r.md", None, runs_dir=runs), [])

    def test_invalid_snapshot_is_an_integrity_failure_and_an_absent_one_is_not(self):
        with tempfile.TemporaryDirectory() as directory:
            runs = Path(directory)
            self.assertEqual(write_report([], runs / "r.md", None, runs_dir=runs), [])
            (runs / "pubchem_input_snapshot.json").write_text("{")
            failures = write_report([], runs / "r.md", None, runs_dir=runs)
            self.assertEqual(len(failures), 1)
            self.assertTrue(failures[0].startswith("pubchem_inputs: invalid snapshot"))


class OfflineOrchestratorTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.runs = self.root / "runs"
        self.runs.mkdir()
        self.cache = self.root / "cache"
        write_cache(self.cache)
        self.log = self.root / "calls.jsonl"
        self.bin = self.root / "bin"
        self.bin.mkdir()
        # The engine and non-input Python drivers only record their command.
        # The actual cache preflight executes, ensuring the script is wired to
        # real local reads while this test cannot run physics or fetch PubChem.
        wrapper = f"""#!{sys.executable}
import json, os, subprocess, sys
with open(os.environ['VALIDATION_TEST_LOG'], 'a') as out:
    out.write(json.dumps([os.path.basename(sys.argv[0]), *sys.argv[1:]]) + '\\n')
if sys.argv[1:3] == ['-m', 'trech_validation.pubchem_inputs']:
    sys.exit(subprocess.run([{sys.executable!r}, *sys.argv[1:]]).returncode)
if sys.argv[1:3] == ['-m', 'trech_pubchem'] and os.environ.get('PUBCHEM_MODE') == 'cache-only':
    sys.exit('network-capable PubChem command forbidden in cache-only mode')
"""
        for path in (self.bin / "python3", self.bin / "cmake", self.runs / "trech"):
            path.write_text(wrapper)
            path.chmod(0o755)
        self.env = {
            **os.environ,
            "PATH": str(self.bin) + os.pathsep + os.environ.get("PATH", ""),
            "VALIDATION_TEST_LOG": str(self.log), "RUNS_DIR": str(self.runs),
            # The suite runs every Python step through TRECH_ML_PYTHON (else the
            # build cache value), so point it at the recording wrapper.
            "TRECH_ML_PYTHON": str(self.bin / "python3"),
            "PUBCHEM_CACHE": str(self.cache), "PUBCHEM_MODE": "cache-only",
            "SKIP_BUILD": "1", "SKIP_SCENARIOS": "0", "SKIP_FLUID": "0",
            "SKIP_GOW": "1", "SKIP_BULK": "1", "SKIP_GLASS": "1",
            "SKIP_DIFFUSION_T": "1", "SKIP_SURROGATE": "1",
            "SKIP_MR": "1", "SKIP_MR_TISSUES": "1", "SKIP_MR_IMAGING": "1",
            "SKIP_MR_BRAIN": "1", "REPORT_MD": str(self.root / "report.md"),
            "REPORT_JSON": str(self.root / "report.json"),
        }

    def run_script(self, **overrides):
        return subprocess.run(["bash", str(ROOT / "scripts" / "run_validation_suite.sh")],
                              env={**self.env, **overrides}, text=True,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)

    def calls(self):
        return [json.loads(line) for line in self.log.read_text().splitlines()] if self.log.exists() else []

    def test_complete_offline_suite_checks_cache_and_runs_every_pubchem_family(self):
        before = {p.name: p.read_bytes() for p in self.cache.iterdir()}
        result = self.run_script()
        self.assertEqual(result.returncode, 0, result.stdout)
        calls = self.calls()
        checks = [call for call in calls if call[1:3] == ["-m", "trech_validation.pubchem_inputs"]]
        self.assertEqual(len(checks), 6)  # all-input preflight + five fetch sites
        self.assertIn("--all", checks[0])
        self.assertFalse(any("trech_pubchem" in call for call in calls))
        for scenario in ("testscenario_efflux", "beaker_water_n_pentane",
                         "testscenario_h2o_electrolysis_combustion", "polyurethane_foam",
                         "elephants_toothpaste"):
            self.assertTrue(any(call[0] == "trech" and any(scenario in arg for arg in call[1:])
                                for call in calls), scenario)
        self.assertEqual(before, {p.name: p.read_bytes() for p in self.cache.iterdir()})

    def test_refresh_suite_pins_the_inputs_its_runs_read_before_grading(self):
        stale = self.runs / "pubchem_input_snapshot.json"
        stale.write_text("{}")
        result = self.run_script(PUBCHEM_MODE="refresh")
        self.assertEqual(result.returncode, 0, result.stdout)
        calls = self.calls()
        pins = [i for i, call in enumerate(calls) if "--from-runs" in call]
        grade = [i for i, call in enumerate(calls) if call[1:3] == ["-m", "trech_validation"]]
        self.assertEqual(len(pins), 1)
        self.assertTrue(grade and pins[0] < grade[0])
        self.assertIn(str(self.runs), calls[pins[0]])
        # The recording engine wrote no provenance, so no run read PubChem: the stale pin is gone.
        self.assertFalse(stale.exists())
        self.assertNotIn("--from-runs", " ".join(" ".join(c) for c in calls if "trech_pubchem" in c))

    def test_incomplete_cache_fails_before_build_or_scenario_output_removal(self):
        (self.cache / "water.json").unlink()
        stale = self.runs / "out_efflux" / "sentinel"
        stale.parent.mkdir()
        stale.write_text("preserve prior run")
        result = self.run_script(SKIP_BUILD="0")
        self.assertEqual(result.returncode, 2, result.stdout)
        self.assertIn("water.json", result.stdout)
        self.assertEqual(stale.read_text(), "preserve prior run")
        self.assertFalse(any(call[0] in ("trech", "cmake") for call in self.calls()))

    def test_skipped_scenarios_or_fluid_group_do_not_need_unused_cache(self):
        empty = self.root / "absent_cache"
        for switch in ("SKIP_SCENARIOS", "SKIP_FLUID"):
            with self.subTest(switch=switch):
                self.log.unlink(missing_ok=True)
                result = self.run_script(PUBCHEM_CACHE=str(empty), **{switch: "1"})
                self.assertEqual(result.returncode, 0, result.stdout)
                self.assertFalse(any("trech_validation.pubchem_inputs" in call for call in self.calls()))

    def test_default_mode_still_fetches_the_original_compound_groups(self):
        env = self.env.copy()
        env.pop("PUBCHEM_MODE")
        with patch.dict(self.env, env, clear=True):
            result = self.run_script()
        self.assertEqual(result.returncode, 0, result.stdout)
        fetches = [call for call in self.calls() if call[1:4] == ["-m", "trech_pubchem", "fetch"]]
        self.assertEqual(len(fetches), 5)
        self.assertTrue(all(call[4:7] == ["--cache-dir", str(self.cache), "--no-png"] for call in fetches))
        self.assertEqual([call[7:] for call in fetches], [
            ["benzene", "D-glucose"], ["water", "n-pentane"],
            ["water", "hydrogen", "oxygen"], ["glycerol", "toluene 2,4-diisocyanate", "water"],
            ["hydrogen peroxide", "potassium iodide", "water"],
        ])

    def test_cache_only_suite_records_and_enforces_pinned_snapshot(self):
        result = self.run_script()
        self.assertEqual(result.returncode, 0, result.stdout)
        recorded = self.runs / "pubchem_input_snapshot.json"
        manifest = json.loads(recorded.read_text())
        self.assertEqual(sorted(manifest["records"]), sorted(COMPOUNDS))
        pinned = self.root / "pinned.json"
        pinned.write_text(recorded.read_text())
        self.log.unlink()
        result = self.run_script(PUBCHEM_SNAPSHOT=str(pinned))
        self.assertEqual(result.returncode, 0, result.stdout)
        checks = [call for call in self.calls() if call[1:3] == ["-m", "trech_validation.pubchem_inputs"]]
        self.assertEqual(len(checks), 6)
        self.assertTrue(all("--snapshot" in call for call in checks))
        # A drifted record fails the pinned preflight before any build or engine call.
        (self.cache / "glycerol.json").write_text((self.cache / "glycerol.json").read_text() + "\n")
        self.log.unlink()
        result = self.run_script(PUBCHEM_SNAPSHOT=str(pinned), SKIP_BUILD="0")
        self.assertEqual(result.returncode, 3, result.stdout)
        self.assertIn("glycerol.json", result.stdout)
        self.assertFalse(any(call[0] in ("trech", "cmake") for call in self.calls()))

    def test_snapshot_requires_cache_only_mode(self):
        result = self.run_script(PUBCHEM_MODE="refresh", PUBCHEM_SNAPSHOT=str(self.root / "pins.json"),
                                 SKIP_BUILD="0")
        self.assertEqual(result.returncode, 2, result.stdout)
        self.assertIn("requires PUBCHEM_MODE=cache-only", result.stdout)
        self.assertEqual(self.calls(), [])

    def test_invalid_mode_fails_before_any_work(self):
        result = self.run_script(PUBCHEM_MODE="sometimes", SKIP_BUILD="0")
        self.assertEqual(result.returncode, 2, result.stdout)
        self.assertIn("PUBCHEM_MODE must be refresh or cache-only", result.stdout)
        self.assertEqual(self.calls(), [])


class TraceReferenceTests(unittest.TestCase):
    """trech_validation.trace_ref against hand-written trace files in the engine's format."""

    BATCH = ('{"cat":"summary","data":{"batch":%d,"calls":{},"totals":{"calls":0,"emits":%d},'
             '"verdict":"No ctx inference call ran.","x":1.5e-07},"level":"summary",'
             '"msg":"batch attribution summary","schema":"trech_trace_v1","seq":%d}')
    RUN = ('{"cat":"summary","data":{"batches":%d,"totals":{"calls":0}},"level":"summary",'
           '"msg":"run attribution summary","schema":"trech_trace_v1","seq":%d}')

    def make(self, directory: Path, batches=(1, 2), tamper=None, reference=True, phase="run_end") -> Path:
        from trech_validation.trace_ref import fnv1a64
        directory.mkdir(parents=True)
        lines, prov = [], [{"phase": "run_start"}] if phase == "run_end" else []
        for k, batch in enumerate(batches, 1):
            line = self.BATCH % (batch, 10 * batch, k)
            lines.append(line)
            data = line[line.index('"data":') + 7:line.index(',"level"')]
            ref = {"schema": "trech_trace_ref_v1", "level": "summary", "categories": [],
                   "path": str(directory / "trech_trace.jsonl"), "batch": batch, "seq": k,
                   "summary_hash": fnv1a64(data.encode()), "totals": {"calls": 0, "emits": 10 * batch},
                   "verdict": "No ctx inference call ran."}
            extra = {"failure": {"schema": "trech_run_failure_v1", "stage": "evaluate"}} if phase == "run_failed" else {}
            prov.append({"phase": phase, **extra, **({"trace": ref} if reference else {})})
        lines.append(self.RUN % (len(batches), len(batches) + 1))
        if tamper:
            lines[0] = lines[0].replace(*tamper)
        (directory / "trech_trace.jsonl").write_text("\n".join(lines) + "\n")
        (directory / "trech_provenance.jsonl").write_text("".join(json.dumps(r) + "\n" for r in prov))
        return directory

    def test_states(self):
        from trech_validation.trace_ref import fnv1a64, verify_run
        # Reference vectors of FNV-1a 64.
        self.assertEqual(fnv1a64(b""), "cbf29ce484222325")
        self.assertEqual(fnv1a64(b"a"), "af63dc4c8601ec8c")
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            good = verify_run(self.make(tmp / "good"))
            self.assertEqual(good["state"], "ok", good["problems"])
            self.assertEqual([r["batch"] for r in good["references"]], [1, 2])
            # The hash covers the record's bytes: re-spelling one float is caught.
            spelled = verify_run(self.make(tmp / "spelled", tamper=("1.5e-07", "1.5E-7")))
            self.assertEqual(spelled["state"], "mismatch")
            self.assertTrue(any("summary_hash" in p for p in spelled["problems"]))
            totals = verify_run(self.make(tmp / "totals", tamper=('"emits":10', '"emits":11')))
            self.assertTrue(any("totals differs" in p for p in totals["problems"]))
            missing = verify_run(self.make(tmp / "missing", tamper=('"batch":1,', '"batch":7,')))
            self.assertTrue(any("no batch attribution summary for batch 1" in p for p in missing["problems"]))
            orphan = verify_run(self.make(tmp / "orphan", reference=False))
            self.assertEqual(orphan["state"], "mismatch")
            failed = tmp / "failed"
            failed.mkdir()
            (failed / "trech_trace.jsonl").write_text(self.RUN % (0, 1) + "\n")
            early = verify_run(failed)
            self.assertEqual((early["state"], early["ok"], early["run_summary"]), ("unreferenced", True, True))
            # A run that failed before Geant4 closes one batch; its run_failed record is checked too.
            stopped = verify_run(self.make(tmp / "stopped", batches=(1,), phase="run_failed"))
            self.assertEqual((stopped["state"], stopped["failure_stages"]), ("ok", ["evaluate"]))
            self.assertEqual((stopped["run_end_records"], stopped["run_failed_records"]), (0, 1))
            forged = verify_run(self.make(tmp / "forged", batches=(1,), phase="run_failed",
                                          tamper=('"emits":10', '"emits":12')))
            self.assertEqual(forged["state"], "mismatch")
            bare = verify_run(self.make(tmp / "bare", batches=(1,), phase="run_failed", reference=False))
            self.assertEqual(bare["state"], "mismatch")
            plain = tmp / "plain"
            plain.mkdir()
            (plain / "trech_provenance.jsonl").write_text('{"phase":"run_end"}\n')
            self.assertEqual(verify_run(plain)["state"], "untraced")


def lamp_frame(t: float, z: float, temperature: float, liquid: float) -> dict:
    return {"tag": "material_frame", "payload": {
        "time_s": t, "positions_mm": [[0.0, 0.0, z - 1.0], [1.0, 0.0, z + 1.0]],
        "physics_state": {"mean_temperature_k": temperature, "mean_liquid_fraction": liquid}}}


class LavaLampObserverTests(unittest.TestCase):
    def test_frame_observers_and_reversals(self):
        from trech_validation import lamp_observers
        heights = [20.0, 30.0, 40.0, 35.0, 35.5, 50.0, 49.0]
        emits = [lamp_frame(5.0 * i, z, 300.0 + i, 0.1 * i) for i, z in enumerate(heights)]
        emits.insert(2, {"tag": "domain_learning", "payload": {}})
        seen = lamp_observers.observe(lamp_observers.frames_from_emits(emits))
        self.assertEqual(seen["frames"], 7)
        self.assertAlmostEqual(seen["time_mean_height_mm"], sum(heights) / 7)
        self.assertAlmostEqual(seen["mean_height_range_mm"], 30.0)
        self.assertAlmostEqual(seen["final_mean_temperature_k"], 306.0)
        self.assertAlmostEqual(seen["liquid_fraction_range"], 0.6)
        # up, up, down, (0.5 mm: no direction), up, (1 mm: no direction) -> two reversals
        self.assertEqual(seen["height_reversals"], 2)
        self.assertIsNone(lamp_observers.observe([]))

    def test_compare_gates_only_toleranced_observers(self):
        from trech_validation import lamp_observers
        a = {"time_mean_temperature_k": 310.0, "time_mean_height_mm": 50.0, "height_reversals": 3}
        b = {"time_mean_temperature_k": 311.5, "time_mean_height_mm": 55.0, "height_reversals": 9}
        out = lamp_observers.compare(a, b)
        self.assertFalse(out["time_mean_temperature_k"]["within"])
        self.assertTrue(out["time_mean_height_mm"]["within"])
        self.assertNotIn("within", out["height_reversals"])
        self.assertEqual(out["height_reversals"]["gap"], 6)

    def test_deploy_case_skips_without_runs_and_reads_pooled_bar(self):
        from trech_validation.cases import LavaLampDomainLearnerDeploy
        from trech_validation.runner import RunContext
        case = LavaLampDomainLearnerDeploy()
        self.assertEqual(case.evaluate(RunContext()).status, "skip")
        pooled = case._pooled()
        self.assertEqual(sorted(pooled), ["heating_k_per_s", "mean_vz_mm_s"])


if __name__ == "__main__":
    unittest.main()
