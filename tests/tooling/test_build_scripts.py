# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""build/build-dir.sh and build/stress.sh, run from throw-away copies of the checkout so that nothing of the real build volume is touched."""

from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ("build/build-dir.sh", "build/stress.sh")


def make_checkout(parent: Path, name: str) -> Path:
    checkout = parent / name
    for script in SCRIPTS:
        target = checkout / script
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / script, target)
    return checkout


def run(checkout: Path, script: str, *args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run([str(checkout / script), *args], capture_output=True, text=True, timeout=60, check=False, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})


class BuildDirTest(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.parent = Path(temp.name)

    def test_each_checkout_has_its_own_tree_per_kind(self) -> None:
        first = make_checkout(self.parent / "a", "Kinefin")
        second = make_checkout(self.parent / "b", "Kinefin")
        paths = {}
        for label, checkout in (("first", first), ("second", second)):
            for kind in ("check", "dev", "asan"):
                done = run(checkout, "build/build-dir.sh", kind)
                self.assertEqual(done.returncode, 0, done.stderr)
                paths[label, kind] = done.stdout.strip()
        self.assertEqual(len(set(paths.values())), 6)
        for (_, kind), path in paths.items():
            self.assertRegex(path, rf"^/buildtmp/Kinefin-[0-9a-f]+/{kind}$")
        self.assertEqual(run(first, "build/build-dir.sh").stdout.strip(), paths["first", "check"])

    def test_an_unknown_kind_is_refused(self) -> None:
        done = run(make_checkout(self.parent, "Kinefin"), "build/build-dir.sh", "release")
        self.assertEqual(done.returncode, 2)
        self.assertIn("Usage:", done.stderr)


class StressTest(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.checkout = make_checkout(Path(temp.name), "Kinefin")
        self.tree = Path(temp.name) / "tree"
        (self.tree / "bin").mkdir(parents=True)

    def add_test(self, name: str, body: str) -> None:
        path = self.tree / "bin" / name
        path.write_text("#!/bin/sh\n" + body, encoding="utf-8")
        path.chmod(0o755)

    def stress(self, *args: str) -> subprocess.CompletedProcess[str]:
        return run(self.checkout, "build/stress.sh", "-b", str(self.tree), "-n", "4", "-j", "2", *args)

    def test_a_passing_executable_passes_every_run(self) -> None:
        self.add_test("test_ok", "exit 0\n")
        done = self.stress("test_ok")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("test_ok: 4/4 passed", done.stdout)

    def test_the_functions_are_passed_to_the_executable_and_failures_are_reported(self) -> None:
        self.add_test("test_flaky", 'echo "args: $*" >&2\n[ "$1" = alpha ] || { echo "FAIL!  : Suite::beta() boom"; exit 1; }\n')
        done = self.stress("test_flaky alpha", "test_flaky beta gamma")
        self.assertEqual(done.returncode, 1)
        self.assertIn("test_flaky: 4/4 passed", done.stdout)
        self.assertIn("test_flaky: 0/4 passed", done.stdout)
        self.assertIn("4 FAIL!  : Suite::beta() boom", done.stdout)

    def test_a_list_file_is_read_and_a_missing_executable_stops_the_run(self) -> None:
        self.add_test("test_ok", "exit 0\n")
        listing = self.tree / "list.txt"
        listing.write_text("test_ok\n\n", encoding="utf-8")
        self.assertEqual(self.stress("-f", str(listing)).returncode, 0)
        missing = self.stress("test_absent")
        self.assertEqual(missing.returncode, 1)
        self.assertIn("is not built", missing.stderr)

    def test_no_spec_is_a_usage_error(self) -> None:
        done = self.stress()
        self.assertEqual(done.returncode, 2)
        self.assertIn("Usage:", done.stderr)


if __name__ == "__main__":
    unittest.main()
