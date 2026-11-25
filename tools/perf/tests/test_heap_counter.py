#!/usr/bin/env python3
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
"""Runs alloc_probe under libnightcap_heap_counter.so and checks the report.

Usage: test_heap_counter.py LIBRARY PROBE
"""

import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

LIBRARY = ""
PROBE = ""

LINE = re.compile(
    r"^\[heap\] pid (?P<pid>\d+) (?P<label>\S+): (?P<malloc>\d+) malloc (?P<calloc>\d+) calloc "
    r"(?P<realloc>\d+) realloc (?P<aligned>\d+) aligned (?P<free>\d+) free, "
    r"\+(?P<alloc>[\d.]+) MiB -(?P<freed>[\d.]+) MiB, "
    r"live (?P<live>[\d.]+) MiB, peak (?P<peak>[\d.]+) MiB$")


def run_probe(extra_env: dict[str, str]) -> subprocess.CompletedProcess:
    env = dict(os.environ, LD_PRELOAD=LIBRARY, **extra_env)
    return subprocess.run([PROBE], env=env, capture_output=True, text=True,
                          timeout=60)


def parse(text: str) -> list[dict]:
    lines = []
    for line in text.splitlines():
        if not line.startswith("[heap]"):
            continue
        match = LINE.match(line)
        if not match:
            raise AssertionError(f"unparsable line: {line!r}")
        lines.append(match.groupdict())
    return lines


class HeapCounterTest(unittest.TestCase):
    def test_file_report(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "heap.log"
            result = run_probe({"NIGHTCAP_HEAP_COUNTER_INTERVAL_MS": "100",
                                "NIGHTCAP_HEAP_COUNTER_FILE": str(path)})
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn("[heap]", result.stderr)
            lines = parse(path.read_text())
        periodic = [line for line in lines if line["label"] == "100ms"]
        totals = [line for line in lines if line["label"] == "total"]
        self.assertGreaterEqual(len(periodic), 1)
        self.assertGreaterEqual(len(totals), 1)
        self.assertGreaterEqual(len({line["pid"] for line in totals}), 2)
        total = max(totals, key=lambda line: int(line["malloc"]))
        self.assertGreaterEqual(int(total["malloc"]), 1000)
        self.assertGreaterEqual(int(total["calloc"]), 1)
        self.assertGreaterEqual(int(total["realloc"]), 1)
        self.assertGreaterEqual(int(total["aligned"]), 1)
        self.assertGreaterEqual(int(total["free"]), 1000)
        self.assertGreaterEqual(float(total["alloc"]), 0.9)
        self.assertGreaterEqual(float(total["peak"]), 0.9)
        self.assertLessEqual(float(total["live"]), float(total["peak"]))
        interval_sum = sum(int(line["malloc"]) for line in periodic)
        self.assertLessEqual(interval_sum, int(total["malloc"]))
        self.assertGreaterEqual(interval_sum, 1000)

    def test_stderr_total_only_when_periodic_off(self):
        result = run_probe({"NIGHTCAP_HEAP_COUNTER_INTERVAL_MS": "0"})
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = parse(result.stderr)
        self.assertTrue(lines)
        self.assertTrue(all(line["label"] == "total" for line in lines))
        self.assertGreaterEqual(max(int(line["malloc"]) for line in lines), 1000)


if __name__ == "__main__":
    LIBRARY, PROBE = sys.argv[1], sys.argv[2]
    unittest.main(argv=[sys.argv[0], *sys.argv[3:]])
