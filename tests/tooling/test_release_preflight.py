# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline checks for the local all-in-one release preflight."""

from __future__ import annotations

import inspect
from pathlib import Path
import re
import subprocess
import sys
import unittest

from test_release_flatpak_workflow import split_jobs

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "build/release"))
import preflight  # noqa: E402
import verify_release  # noqa: E402

# The verifiers that need arguments or a network, so preflight does not run them
VERIFIERS_WITH_ARGUMENTS = {"verify_release.py", "verify_attestation.py", "verify_release_assets.py"}


class PreflightTests(unittest.TestCase):
    def setUp(self) -> None:
        self.calls: list[list[str]] = []

    def runner(self, command, **kwargs):
        self.calls.append(command)
        self.assertEqual(kwargs["cwd"], ROOT)
        self.assertEqual(kwargs["timeout"], 120)
        self.assertFalse(kwargs["check"])
        return subprocess.CompletedProcess(command, 0)

    def test_source_checks_run_without_tag_or_credentials(self):
        preflight.verify(runner=self.runner)
        self.assertEqual([Path(call[2]).name for call in self.calls], list(preflight.COMMANDS))

    def test_a_tag_adds_the_check_of_its_metadata(self):
        for tag in ("v1.2.3", "v1.2.3-rc.1"):
            with self.subTest(tag=tag):
                self.calls.clear()
                preflight.verify(tag, runner=self.runner)
                self.assertEqual(len(self.calls), len(preflight.COMMANDS) + 1)
                self.assertEqual(Path(self.calls[-1][2]).name, "verify_release.py")
                self.assertEqual(self.calls[-1][-1], tag)

    def test_invalid_tags_rejected_before_starting_commands(self):
        for tag in (
            "v01.2.3", "1.2.3", "v1.2", "v1.2.3; rm -rf /", "v1.2.3\n",
            "v1.2.3-rc1", "v1.2.3-rc.0", "v1.2.3-rc.01", "v1.2.3-rc.1\n", "v1.2.3-beta.1",
        ):
            with self.subTest(tag=tag), self.assertRaisesRegex(preflight.PreflightError, "tag"):
                preflight.verify(tag, runner=self.runner)
        self.assertEqual(self.calls, [])

    def test_the_tag_grammar_is_the_one_of_the_verifier(self):
        self.assertIs(preflight.TAG, verify_release.TAG)

    def test_the_image_digest_is_a_pin_not_an_argument(self):
        self.assertNotIn("digest", " ".join(inspect.signature(preflight.verify).parameters))
        process = subprocess.run([sys.executable, "-I", str(ROOT / "build/release/preflight.py"), "--require-image-digest"],
                                 cwd=ROOT, capture_output=True, text=True, timeout=30)
        self.assertEqual(process.returncode, 2)
        self.assertIn("unrecognized arguments: --require-image-digest", process.stderr)
        # The pins are verified with the other source gates, in a run with no digest in the environment
        self.assertIn("verify_runtime_pins.py", preflight.COMMANDS)
        self.assertNotIn("KINEFIN_RELEASE_FLATPAK_DIGEST", (ROOT / "build/release/preflight.py").read_text(encoding="utf-8"))

    def test_failed_subprocess_stops_remaining_checks(self):
        def failing(command, **kwargs):
            self.calls.append(command)
            return subprocess.CompletedProcess(command, 42)
        with self.assertRaisesRegex(preflight.PreflightError, "failed.*42"):
            preflight.verify(runner=failing)
        self.assertEqual(len(self.calls), 1)

    def test_missing_subprocess_is_rejected(self):
        def missing(command, **kwargs):
            raise FileNotFoundError("python is not available")
        with self.assertRaisesRegex(preflight.PreflightError, "cannot finish"):
            preflight.verify(runner=missing)

    def test_cli_without_tag_works_on_the_checkout(self):
        process = subprocess.run([sys.executable, "-I", str(ROOT / "build/release/preflight.py")],
                                 cwd=ROOT, capture_output=True, text=True, timeout=30)
        self.assertEqual(process.returncode, 0, process.stderr)
        self.assertIn("Offline release-source checks passed", process.stdout)

    def test_cli_fails_on_a_tag_that_is_not_the_checkout_version(self):
        for tag in ("v0.0.1", "v0.0.1-rc.1"):
            with self.subTest(tag=tag):
                process = subprocess.run([sys.executable, "-I", str(ROOT / "build/release/preflight.py"),
                                          "--tag", tag],
                                         cwd=ROOT, capture_output=True, text=True, timeout=30)
                self.assertNotEqual(process.returncode, 0)
                self.assertIn("does not match CMake version", process.stderr)
                self.assertIn("release-preflight: verify_release.py failed", process.stderr)

    def test_every_verifier_without_arguments_is_listed(self):
        scripts = {path.name for path in (ROOT / "build/release").glob("verify_*.py")} - VERIFIERS_WITH_ARGUMENTS
        self.assertEqual(scripts, set(preflight.COMMANDS))

    def test_ci_runs_the_preflight_once_in_the_changes_job(self):
        ci = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        command = "python3 -I build/release/preflight.py"
        self.assertEqual(ci.count(command), 1)
        self.assertIn(command, split_jobs(ci)["changes"])
        # The one verifier that CI calls by itself reads the version of the sources for the AppImage job, as the manual run of the release does
        self.assertEqual(re.findall(r"build/release/(verify_\w+\.py)([^\n]*)", ci), [("verify_release.py", ' --current --outputs >> "$GITHUB_OUTPUT"')])

    def test_release_validate_checks_only_the_tag(self):
        release = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
        validate = split_jobs(release)["validate"].replace("\\\n", " ")
        calls = re.findall(r"build/release/(verify_\w+\.py)([^\n]*)", validate)
        # The version of a manual run, which has no tag, is the one other call of verify_release.py
        self.assertEqual([name for name, arguments in calls if "--current" in arguments], ["verify_release.py"])
        self.assertEqual([name for name, arguments in calls if "--current" not in arguments], ["verify_release.py"])

    def test_packaged_icon_checks_are_in_flatpak_smoke(self):
        smoke = (ROOT / "build/flatpak/test-flatpak.sh").read_text()
        self.assertIn('flatpak info --system --show-location "$id"', smoke)
        self.assertIn('"$install_root/files/share/icons/hicolor/${size}x${size}/apps/$id.png"', smoke)
        self.assertIn('"$install_root/files/share/icons/hicolor/scalable/apps/$id.svg"', smoke)


if __name__ == "__main__":
    unittest.main()
