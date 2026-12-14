# Copyright 2026 InfuSafe-QNX contributors
# SPDX-License-Identifier: Apache-2.0
# Simulation only. Not a medical device.

import json
import os
import subprocess
import tempfile
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
GEN = os.path.join(ROOT, "tools", "gen_evidence.py")


def run_gen(results, units_text=""):
    tmp = tempfile.TemporaryDirectory()
    results_path = os.path.join(tmp.name, "results.json")
    units_path = os.path.join(tmp.name, "units.jsonl")
    out = os.path.join(tmp.name, "out")
    with open(results_path, "w", encoding="utf-8") as fh:
        json.dump(results, fh)
    if units_text:
        with open(units_path, "w", encoding="utf-8") as fh:
            fh.write(units_text)
    cmd = [
        "python3", GEN,
        "--results", results_path,
        "--hazards", os.path.join(ROOT, "data", "hazards.json"),
        "--out-dir", out,
    ]
    if units_text:
        cmd.extend(["--units", units_path])
    proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    with open(os.path.join(out, "evidence.md"), encoding="utf-8") as fh:
        md = fh.read()
    with open(os.path.join(out, "evidence.html"), encoding="utf-8") as fh:
        html = fh.read()
    tmp.cleanup()
    return proc, md, html


class EvidenceTests(unittest.TestCase):
    def fixture(self):
        return {
            "sim": True,
            "platform": "test-fixture",
            "timings": "fixture timings",
            "design_e2e_us": 250000,
            "design_stop_us": 100000,
            "hash_chain_ok": True,
            "scenarios": [
                {
                    "id": "decimal_10x",
                    "hazard_id": "H-DOSE-10X",
                    "passed": True,
                    "skipped": False,
                    "e2e_us": 80,
                    "supervisor_us": 0,
                    "within_design_budget": True,
                    "alarm": "dose_rejected",
                    "fidelity": "host",
                    "notes": "insulin 50 blocked",
                },
                {
                    "id": "runaway_rate",
                    "hazard_id": "H-RUNAWAY",
                    "passed": False,
                    "skipped": False,
                    "e2e_us": 900000,
                    "supervisor_us": 40,
                    "within_design_budget": False,
                    "alarm": "runaway_rate",
                    "fidelity": "host",
                    "notes": "too slow",
                },
            ],
        }

    def test_maps_hazard_to_measured_result(self):
        proc, md, html_text = run_gen(self.fixture())
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("H-DOSE-10X", md)
        self.assertIn("Decimal-point slip", md)
        self.assertIn("80 us", md)
        self.assertIn("dose_rejected", md)
        self.assertIn("H-RUNAWAY", md)
        self.assertIn("| fail |", md)
        self.assertIn("H-AIR", md)
        self.assertIn("not measured", md)
        self.assertIn("Hash chain: **ok**", md)
        self.assertIn("Simulation only", html_text)
        self.assertIn("H-DOSE-KCL", html_text)
        self.assertIn("not measured", md)
        self.assertIn("class=\"fail\"", html_text)

    def test_hash_chain_failure_is_visible(self):
        results = self.fixture()
        results["hash_chain_ok"] = False
        proc, md, html_text = run_gen(results)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("Hash chain: **FAIL**", md)
        self.assertIn("FAIL", html_text)

    def test_unit_jsonl_counts(self):
        proc, md, _html = run_gen(
            self.fixture(),
            '{"name":"kcl_concentrate_hard_block","pass":true}\n{"name":"bad_one","pass":false}\n',
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("2 checks, 1 failed", md)
        self.assertIn("bad_one", md)
        self.assertIn("kcl_concentrate_hard_block", md)
        self.assertIn("unit test", md)

    def test_escapes_html_in_notes_are_not_required_for_markdown_table(self):
        results = self.fixture()
        results["scenarios"][0]["notes"] = "rate < 30 & ok"
        proc, _md, html_text = run_gen(results)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("rate &lt; 30 &amp; ok", html_text)
        self.assertNotIn("<script", html_text)


if __name__ == "__main__":
    unittest.main()
