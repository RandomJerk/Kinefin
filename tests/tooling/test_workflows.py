# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contract tests for what the workflows pin (runner, shellcheck), for the job that prunes the caches and for the weekly source check."""

from __future__ import annotations

from pathlib import Path
import re
import unittest

from test_release_flatpak_workflow import permissions_of, run_of, split_jobs, steps_of, with_of


ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github/workflows"
CI = (WORKFLOWS / "ci.yml").read_text(encoding="utf-8")
RUNNER = "ubuntu-24.04"


def step_index(steps: list[str], needle: str) -> int:
    """The position of the first step whose script contains `needle`."""
    for index, step in enumerate(steps):
        if needle in run_of(step):
            return index
    raise AssertionError(f"no step runs {needle!r}")


class Workflows(unittest.TestCase):
    def test_every_job_runs_on_the_pinned_runner(self) -> None:
        for path in sorted(WORKFLOWS.glob("*.yml")):
            with self.subTest(workflow=path.name):
                runners = re.findall(r"^\s*runs-on:\s*(\S+)\s*$", path.read_text(encoding="utf-8"), flags=re.MULTILINE)
                self.assertTrue(runners, "no runs-on found")
                self.assertEqual(set(runners), {RUNNER})

    def test_only_the_prune_job_may_write_actions(self) -> None:
        writers = {name for name, job in split_jobs(CI).items() if re.search(r"^      actions: write$", job, flags=re.MULTILINE)}
        self.assertEqual(writers, {"prune-caches"})

    def test_the_prune_job_follows_the_cache_saves_on_pushes(self) -> None:
        jobs = split_jobs(CI)
        prune = jobs["prune-caches"]

        needs = re.search(r"^    needs: \[(.*)\]$", prune, flags=re.MULTILINE)
        self.assertIsNotNone(needs)
        self.assertLessEqual({"check", "flatpak"}, {name.strip() for name in needs.group(1).split(",")})

        condition = re.search(r"^    if: (.*)$", prune, flags=re.MULTILINE)
        self.assertIsNotNone(condition)
        self.assertIn("!cancelled()", condition.group(1))
        self.assertIn("github.event_name == 'push'", condition.group(1))

        calls = [step for step in steps_of(prune) if "prune_caches.py" in run_of(step)]
        self.assertEqual(len(calls), 2)
        prefixes = set()
        for step in calls:
            with self.subTest(step=run_of(step).strip()):
                self.assertRegex(step, r"(?m)^\s*continue-on-error: true$")
                prefixes.add(re.search(r"prune_caches\.py (\S+) \d+", run_of(step)).group(1))

        saved = [key for name in ("check", "flatpak") for step in steps_of(jobs[name]) if "uses: actions/cache/save@" in step
                 for key in re.findall(r"^          key: (.*)$", step, flags=re.MULTILINE)]
        self.assertEqual(len(saved), 2)
        for prefix in prefixes:
            with self.subTest(prefix=prefix):
                self.assertTrue(any(key.startswith(prefix) for key in saved), "no cache is saved under this prefix")
        for key in saved:
            with self.subTest(key=key):
                self.assertTrue(any(key.startswith(prefix) for prefix in prefixes), "a cache saved under no pruned prefix")

        for name in ("check", "flatpak"):
            with self.subTest(job=name):
                self.assertFalse(any("prune_caches.py" in run_of(step) for step in steps_of(jobs[name])))

    def test_shellcheck_is_pinned_and_checked(self) -> None:
        job = split_jobs(CI)["changes"]
        self.assertRegex(job, r'(?m)^      SHELLCHECK_VERSION: "\d+\.\d+\.\d+"$')
        self.assertRegex(job, r"(?m)^      SHELLCHECK_SHA256: [0-9a-f]{64}$")

        steps = steps_of(job)
        install = step_index(steps, "SHELLCHECK_SHA256")
        self.assertRegex(run_of(steps[install]), r'echo "\$SHELLCHECK_SHA256  [^"]+" \| sha256sum -c -')
        shellcheck = step_index(steps, "xargs -0 shellcheck")
        actionlint = step_index(steps, "actionlint -color")
        self.assertLess(install, shellcheck)
        self.assertLess(shellcheck, actionlint)

    def test_the_sources_workflow_checks_the_manifest_read_only(self) -> None:
        sources = (WORKFLOWS / "sources.yml").read_text(encoding="utf-8")
        self.assertRegex(sources, r"(?m)^permissions: \{\}$")
        triggers = sources.split("\non:\n", 1)[1].split("\npermissions:", 1)[0]
        self.assertEqual(set(re.findall(r"^  ([a-z_]+):", triggers, flags=re.MULTILINE)), {"schedule", "workflow_dispatch"})

        jobs = split_jobs(sources)
        self.assertEqual(set(jobs), {"outdated"})
        self.assertEqual(permissions_of(jobs["outdated"]), {"contents": "read"})

        checks = [step for step in steps_of(jobs["outdated"]) if "uses: docker://" in step]
        self.assertEqual(len(checks), 1)
        self.assertRegex(checks[0], r"(?m)^(?: {8})?uses: docker://ghcr\.io/flathub/flatpak-external-data-checker@sha256:[0-9a-f]{64}$")
        args = with_of(checks[0])["args"]
        self.assertIn("--check-outdated build/flatpak/io.github.the_beper.Kinefin.yml", args)
        for flag in ("--update", "--commit", "--edit-only"):
            with self.subTest(flag=flag):
                self.assertNotIn(flag, args)


if __name__ == "__main__":
    unittest.main()
