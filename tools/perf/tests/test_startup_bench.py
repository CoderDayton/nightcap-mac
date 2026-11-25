#!/usr/bin/env python3
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
"""End-to-end tests for startup-bench against a fake nightcap.

Usage: test_startup_bench.py
"""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
BENCH = HERE.parent / "startup-bench"
FAKE = HERE / "fixtures" / "fake-nightcap"
RESET_ENV = HERE / "fixtures" / "reset-env"


def bench(*args: str, env: dict | None = None):
    return subprocess.run([sys.executable, str(BENCH), *args],
                          capture_output=True, text=True, timeout=120,
                          env=dict(os.environ, **(env or {})))


class StartupBenchTest(unittest.TestCase):
    def test_two_runs_json_and_logs(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "out.json"
            logs = Path(tmp) / "logs"
            result = bench("--runs", "2", "--after-present-ms", "100",
                           "--json", str(out), "--log-dir", str(logs),
                           "--", str(FAKE), env={"FAKE_START_MS": "200"})
            self.assertEqual(result.returncode, 0, result.stderr)
            data = json.loads(out.read_text())
            self.assertEqual(len(data["runs"]), 2)
            for run in data["runs"]:
                self.assertEqual(run["status"], "ok")
                self.assertGreaterEqual(run["first_present_s"], 0.2)
                self.assertLess(run["first_present_s"], 5)
                self.assertGreaterEqual(run["total_s"],
                                        run["first_present_s"] + 0.1)
                self.assertEqual(run["exit_code"], 0)
                self.assertEqual(run["rss_last_mib"], 300)
                self.assertEqual(run["peak_rss_mib"], 300)
                self.assertEqual(len(run["frames"]), 1)
                self.assertEqual(run["frames"][0]["fps"], 60.0)
                self.assertEqual(run["frames"][0]["p50"], "<9ms")
                self.assertEqual(run["frames"][0]["hitches"], 2)
                self.assertEqual(run["fps"], 60.0)
                self.assertIn("first Roblox frame",
                              Path(run["log"]).read_text())
            summary = data["summary"]
            self.assertEqual(summary["first_present_s"]["n"], 2)
            self.assertEqual(summary["peak_rss_mib"]["median"], 300)
            self.assertIn("**median**", result.stdout)
            self.assertIn("| 1 |", result.stdout)

    def test_env_substitution_survives_wrapper(self):
        args = ("--runs", "1", "--after-present-ms", "50", "--")
        with_marker = bench(*args, str(RESET_ENV), "@env", str(FAKE),
                            env={"FAKE_START_MS": "10"})
        self.assertEqual(with_marker.returncode, 0, with_marker.stderr)
        without = bench(*args, str(RESET_ENV), str(FAKE))
        self.assertEqual(without.returncode, 1)
        self.assertIn("exit code 3", without.stderr)

    def test_timeout_marks_run_failed(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "out.json"
            result = bench("--runs", "1", "--timeout", "1", "--json",
                           str(out), "--", str(FAKE),
                           env={"FAKE_NO_MARKER": "1"})
            self.assertEqual(result.returncode, 1)
            run = json.loads(out.read_text())["runs"][0]
            self.assertEqual(run["status"], "failed")
            self.assertTrue(run["timed_out"])
            self.assertIsNone(run["first_present_s"])
            self.assertLess(run["total_s"], 15)

    def test_missing_command_is_usage_error(self):
        result = bench("--runs", "1")
        self.assertEqual(result.returncode, 2)


if __name__ == "__main__":
    unittest.main()
