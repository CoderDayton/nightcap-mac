#!/usr/bin/env python3
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for bench-compare with fake nightcap executables and a scratch repo.

Usage: test_bench_compare.py
"""

import os
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
COMPARE = HERE.parent / "bench-compare"
FAKE = HERE / "fixtures" / "fake-nightcap"


def compare(*args: str, env: dict | None = None):
    return subprocess.run([sys.executable, str(COMPARE), *args],
                          capture_output=True, text=True, timeout=300,
                          env=dict(os.environ, **(env or {})))


def make_fake(directory: Path, name: str, **env: str) -> Path:
    path = directory / name
    exports = " ".join(f"{key}={value}" for key, value in env.items())
    path.write_text(f"#!/bin/sh\nexec env {exports} {FAKE} \"$@\"\n")
    path.chmod(path.stat().st_mode | stat.S_IXUSR)
    return path


class BenchCompareTest(unittest.TestCase):
    def test_compares_two_executables(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            a = make_fake(root, "a", FAKE_START_MS=100, FAKE_RSS=300,
                          FAKE_FPS=60)
            b = make_fake(root, "b", FAKE_START_MS=400, FAKE_RSS=450,
                          FAKE_FPS=30)
            result = compare("--runs", "2", "--after-present-ms", "50",
                             str(a), str(b))
            self.assertEqual(result.returncode, 0, result.stderr)
            rows = {line.split("|")[1].strip(): line.split("|")[2:-1]
                    for line in result.stdout.splitlines()
                    if line.startswith("| ")}
            self.assertEqual(rows["runs ok"][0].strip(), "2/2")
            rss = [cell.strip() for cell in rows["peak RSS (MiB) (median)"]]
            self.assertEqual(rss[2:], ["+150.0", "+50.0%"])
            fps = [cell.strip() for cell in rows["fps (median)"]]
            self.assertEqual(fps[2:], ["-30.0", "-50.0%"])
            first = [cell.strip() for cell in rows["first present (s) (median)"]]
            self.assertTrue(first[2].startswith("+0."), first)
            self.assertTrue(first[3].startswith("+"), first)
            self.assertIn("A: a", result.stdout)

    def test_failed_run_exits_one(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            a = make_fake(root, "a")
            b = make_fake(root, "b", FAKE_EXIT=5)
            result = compare("--runs", "1", "--after-present-ms", "20",
                             str(a), str(b))
            self.assertEqual(result.returncode, 1)
            self.assertIn("exit code 5", result.stderr)

    def test_dry_run_prints_commands_and_runs_none(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            repo = root / "repo"
            repo.mkdir()
            git = ["git", "-C", str(repo), "-c", "user.name=t",
                   "-c", "user.email=t@example.invalid"]
            subprocess.run([*git, "init", "-q"], check=True)
            subprocess.run([*git, "commit", "-q", "--allow-empty", "-m", "x"],
                           check=True)
            cache = root / "cache"
            result = compare("--dry-run", "--repo", str(repo), "--jobs", "3",
                             "--build-type", "Release", "HEAD", "worktree",
                             "--", "--headless",
                             env={"XDG_CACHE_HOME": str(cache)})
            self.assertEqual(result.returncode, 0, result.stderr)
            out = result.stdout
            self.assertIn("archive --format=tar", out)
            self.assertIn("-DCMAKE_BUILD_TYPE=Release", out)
            self.assertIn("--target nightcap -j 3", out)
            self.assertIn("+ rm -rf ", out)
            self.assertIn("startup-bench", out)
            self.assertIn("--headless", out)
            self.assertFalse(cache.exists())

    def test_builds_a_ref_with_its_submodules(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            git = ["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                   "-c", "protocol.file.allow=always"]
            sub = root / "sub"
            sub.mkdir()
            make_fake(sub, "fake", FAKE_START_MS=50)
            subprocess.run([*git, "-C", str(sub), "init", "-q"], check=True)
            subprocess.run([*git, "-C", str(sub), "add", "fake"], check=True)
            subprocess.run([*git, "-C", str(sub), "commit", "-q", "-m", "s"],
                           check=True)
            repo = root / "repo"
            repo.mkdir()
            (repo / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\nproject(fake NONE)\n"
                "add_custom_target(nightcap\n"
                "  COMMAND ${CMAKE_COMMAND} -E make_directory tools/run\n"
                "  COMMAND ${CMAKE_COMMAND} -E copy "
                "${CMAKE_SOURCE_DIR}/third_party/sub/fake tools/run/nightcap\n"
                "  COMMAND chmod +x tools/run/nightcap)\n")
            subprocess.run([*git, "-C", str(repo), "init", "-q"], check=True)
            subprocess.run([*git, "-C", str(repo), "submodule", "add", "-q",
                            str(sub), "third_party/sub"], check=True)
            subprocess.run([*git, "-C", str(repo), "add", "-A"], check=True)
            subprocess.run([*git, "-C", str(repo), "commit", "-q", "-m", "r"],
                           check=True)
            cache = root / "cache"
            fake_b = make_fake(root, "b", FAKE_START_MS=50)
            result = compare("--repo", str(repo), "--runs", "1",
                             "--after-present-ms", "20", "HEAD", str(fake_b),
                             env={"XDG_CACHE_HOME": str(cache)})
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("runs ok", result.stdout)
            base = next((cache / "nightcap" / "bench-compare").iterdir())
            self.assertFalse((base / "src").exists())
            self.assertTrue((base / "build" / "tools" / "run" / "nightcap").exists())
            again = compare("--repo", str(repo), "--runs", "1",
                            "--after-present-ms", "20", "HEAD", str(fake_b),
                            env={"XDG_CACHE_HOME": str(cache)})
            self.assertEqual(again.returncode, 0, again.stderr)
            self.assertIn("reusing build", again.stderr)

    def test_unknown_ref_exits_two(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp) / "repo"
            repo.mkdir()
            subprocess.run(["git", "-C", str(repo), "init", "-q"], check=True)
            result = compare("--dry-run", "--repo", str(repo),
                             "no-such-ref", "worktree",
                             env={"XDG_CACHE_HOME": tmp})
            self.assertEqual(result.returncode, 2)
            self.assertIn("bench-compare:", result.stderr)


if __name__ == "__main__":
    unittest.main()
