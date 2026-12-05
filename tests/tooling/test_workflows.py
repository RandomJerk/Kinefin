# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contract tests for what the workflows pin (runner, the lint tools of check.sh, the Flathub linter), for the job that prunes the caches and for the weekly source check."""

from __future__ import annotations

from pathlib import Path
import re
import subprocess
import sys
import unittest

from test_release_flatpak_workflow import (
    APPIMAGE_CHECK_STEP, WORKFLOW, env_of, matrix_rows, needs_of, permissions_of, run_of, run_update_check, split_jobs, step_named, steps_of, with_of,
)


ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github/workflows"
CI = (WORKFLOWS / "ci.yml").read_text(encoding="utf-8")
RUNNER = "ubuntu-24.04"
ARM_RUNNER = "ubuntu-24.04-arm"
# The jobs that build per arch, by workflow: the only ones that may run on the arm runner
ARM_JOBS = {"ci.yml": {"flatpak"}, "images.yml": {"build"}, "release.yml": {"build-flatpak-aarch64", "check-bundle"}}
FLATPAK_ARCHES = {"x86_64": RUNNER, "aarch64": ARM_RUNNER}
# The runner of the jobs that install flatpak from apt, and the flatpak release its archive has (Ubuntu 26.04: 1.16.6)
FLATPAK_RUNNER = "ubuntu-26.04"
FLATPAK_ARM_RUNNER = "ubuntu-26.04-arm"
FLATPAK_RUNNER_VERSION = (1, 16, 6)
FLATPAK_JOBS = {"ci.yml:repo-update"} | {f"release.yml:{name}" for name in ("prepare-flatpak", "check-flatpak", "sign-flatpak", "finish-flatpak", "check-bundle")}
MANIFEST = ROOT / "build/flatpak/io.github.the_beper.Kinefin.yml"
APT_INSTALLS_FLATPAK = re.compile(r"\bapt(?:-get)?\b[^\n]*\binstall\b[^\n]*\sflatpak(?:\s|$)", flags=re.MULTILINE)


def installs_flatpak(job: str) -> bool:
    """Whether a step of the job installs flatpak with apt, on a line that is not a comment"""
    lines = [line for line in job.replace("\\\n", " ").splitlines() if not line.lstrip().startswith("#")]
    return APT_INSTALLS_FLATPAK.search("\n".join(lines)) is not None


def runners_of(job: str) -> set[str]:
    """The runners a job runs on: its runs-on, or the runner of each matrix row when runs-on names it"""
    runs_on = re.findall(r"^    runs-on: (.*)$", job, flags=re.MULTILINE)
    if len(runs_on) != 1:
        raise AssertionError(f"{len(runs_on)} runs-on in a job")
    if runs_on[0] == "${{ matrix.runner }}":
        return {row["runner"] for row in matrix_rows(job)}
    return {runs_on[0]}


def step_index(steps: list[str], needle: str) -> int:
    """The position of the first step whose script contains `needle`."""
    for index, step in enumerate(steps):
        if needle in run_of(step):
            return index
    raise AssertionError(f"no step runs {needle!r}")


class Workflows(unittest.TestCase):
    def test_every_job_runs_on_a_pinned_runner(self) -> None:
        for path in sorted(WORKFLOWS.glob("*.yml")):
            text = path.read_text(encoding="utf-8")
            with self.subTest(workflow=path.name):
                self.assertTrue(re.search(r"^\s*runs-on:", text, flags=re.MULTILINE), "no runs-on found")
            for name, job in split_jobs(text).items():
                if "\n    uses: " in job:
                    continue  # a reusable workflow: its own jobs are checked with its file
                with self.subTest(workflow=path.name, job=name):
                    allowed = {RUNNER, ARM_RUNNER} if name in ARM_JOBS.get(path.name, ()) else {RUNNER}
                    if installs_flatpak(job):
                        allowed = {FLATPAK_RUNNER, FLATPAK_ARM_RUNNER} if name in ARM_JOBS.get(path.name, ()) else {FLATPAK_RUNNER}
                    self.assertLessEqual(runners_of(job), allowed)

    def test_the_jobs_that_install_flatpak_from_apt_get_one_that_meets_the_app_minimum(self) -> None:
        required = re.search(r"(?m)^  - --require-version=(\d+)\.(\d+)\.(\d+)$", MANIFEST.read_text(encoding="utf-8"))
        self.assertIsNotNone(required)
        # A higher minimum needs a runner whose flatpak meets it: Ubuntu 24.04's 1.14 refuses to install the app
        self.assertLessEqual(tuple(int(part) for part in required.groups()), FLATPAK_RUNNER_VERSION)
        found = set()
        for path in sorted(WORKFLOWS.glob("*.yml")):
            for name, job in split_jobs(path.read_text(encoding="utf-8")).items():
                if "\n    uses: " not in job and installs_flatpak(job):
                    with self.subTest(workflow=path.name, job=name):
                        self.assertEqual(runners_of(job), {FLATPAK_RUNNER, FLATPAK_ARM_RUNNER} if name in ARM_JOBS.get(path.name, ()) else {FLATPAK_RUNNER})
                    found.add(f"{path.name}:{name}")
        # The detector still sees every job that installs flatpak
        self.assertEqual(found, FLATPAK_JOBS)
        for sample in ("sudo apt-get install -y flatpak ostree", "apt-get -y install flatpak", "sudo apt install ostree flatpak",
                       "sudo apt-get install -y \\\n            ostree flatpak"):
            with self.subTest(sample=sample):
                self.assertTrue(installs_flatpak(sample))
        for sample in ("sudo apt-get install -y flatpak-builder", "# sudo apt-get install -y flatpak", "flatpak install --user app"):
            with self.subTest(sample=sample):
                self.assertFalse(installs_flatpak(sample))

    def test_the_flatpak_job_builds_each_arch_on_its_native_runner(self) -> None:
        job = split_jobs(CI)["flatpak"]
        self.assertEqual({row["arch"]: row["runner"] for row in matrix_rows(job)}, FLATPAK_ARCHES)
        self.assertEqual(runners_of(job), set(FLATPAK_ARCHES.values()))
        self.assertRegex(job, r"(?m)^      fail-fast: false$")
        restore = next(step for step in steps_of(job) if "uses: actions/cache/restore@" in step)
        save = next(step for step in steps_of(job) if "uses: actions/cache/save@" in step)
        # One state per arch: the build state of one arch is useless to the other, and a shared prefix would let them evict each other
        for step in (restore, save):
            self.assertRegex(step, r"(?m)^          key: flatpak-state-v\d+-\$\{\{ matrix\.arch \}\}-")
        self.assertRegex(restore, r"(?m)^          restore-keys: flatpak-state-v\d+-\$\{\{ matrix\.arch \}\}-")
        uploads = [with_of(step)["name"] for step in steps_of(job) if "uses: actions/upload-artifact@" in step]
        self.assertEqual(uploads, ["Kinefin-${{ matrix.arch }}.flatpak", "flatpak-repo-${{ matrix.arch }}"])
        smoke = next(step for step in steps_of(job) if "build/flatpak/test-flatpak.sh" in run_of(step))
        self.assertEqual(run_of(smoke).strip(), 'build/flatpak/test-flatpak.sh "dist/Kinefin-$ARCH.flatpak"')

    def test_the_flatpak_job_lints_its_build_with_the_pinned_linter_before_the_uploads(self) -> None:
        steps = steps_of(split_jobs(CI)["flatpak"])
        lint = step_index(steps, "build/flatpak/lint-flatpak.sh")
        self.assertEqual(run_of(steps[lint]).strip(), "build/flatpak/lint-flatpak.sh")
        self.assertLess(step_index(steps, "build/flatpak/build-flatpak.sh"), lint)
        self.assertLess(lint, next(i for i, step in enumerate(steps) if "uses: actions/upload-artifact@" in step))
        script = (ROOT / "build/flatpak/lint-flatpak.sh").read_text(encoding="utf-8")
        # One image, by digest: a tag would let the rules change under an unchanged commit
        images = re.findall(r"ghcr\.io/flathub/flatpak-builder-lint\S*", script)
        self.assertEqual(len(images), 1)
        self.assertRegex(images[0], r"^ghcr\.io/flathub/flatpak-builder-lint@sha256:(?!0{64})[0-9a-f]{64}$")
        # Errors fail the script: no option that turns them into a pass
        self.assertNotIn("|| true", script)
        self.assertIn("--user-exceptions", script)
        self.assertNotIn("--exceptions-repo", script)

    def test_the_repository_update_test_takes_the_x86_64_repository(self) -> None:
        job = split_jobs(CI)["repo-update"]
        downloads = [with_of(step)["name"] for step in steps_of(job) if "uses: actions/download-artifact@" in step]
        self.assertEqual(downloads, ["flatpak-repo-x86_64"])

    def test_the_jobs_that_verify_the_screenshot_links_fetch_the_whole_history(self) -> None:
        # The links name a commit before the bump, which a shallow checkout lacks: changes runs the preflight, gates the Python tests that run it
        jobs = split_jobs(CI)
        for name in ("changes", "gates"):
            with self.subTest(job=name):
                checkout = next(step for step in steps_of(jobs[name]) if "uses: actions/checkout@" in step)
                self.assertEqual(with_of(checkout).get("fetch-depth"), "0")
        # gates runs git in its job container, as root on the runner's checkout
        steps = steps_of(jobs["gates"])
        self.assertLess(step_index(steps, 'git config --global --add safe.directory "$GITHUB_WORKSPACE"'), step_index(steps, "build/check.sh gates"))

    def test_only_the_prune_job_may_write_actions(self) -> None:
        writers = {name for name, job in split_jobs(CI).items() if re.search(r"^      actions: write$", job, flags=re.MULTILINE)}
        self.assertEqual(writers, {"prune-caches"})

    def test_the_prune_job_follows_the_cache_saves_on_pushes(self) -> None:
        jobs = split_jobs(CI)
        prune = jobs["prune-caches"]

        needs = re.search(r"^    needs: \[(.*)\]$", prune, flags=re.MULTILINE)
        self.assertIsNotNone(needs)
        self.assertLessEqual({"check", "minimum", "flatpak"}, {name.strip() for name in needs.group(1).split(",")})

        condition = re.search(r"^    if: (.*)$", prune, flags=re.MULTILINE)
        self.assertIsNotNone(condition)
        self.assertIn("!cancelled()", condition.group(1))
        self.assertIn("github.event_name == 'push'", condition.group(1))

        calls = [step for step in steps_of(prune) if "prune_caches.py" in run_of(step)]
        self.assertEqual(len(calls), 2 + len(FLATPAK_ARCHES))
        prefixes = set()
        for step in calls:
            with self.subTest(step=run_of(step).strip()):
                self.assertRegex(step, r"(?m)^\s*continue-on-error: true$")
                prefixes.add(re.search(r"prune_caches\.py (\S+) \d+", run_of(step)).group(1))

        saved = [key for name in ("check", "minimum", "flatpak") for step in steps_of(jobs[name]) if "uses: actions/cache/save@" in step
                 for key in re.findall(r"^          key: (.*)$", step, flags=re.MULTILINE)]
        self.assertEqual(len(saved), 3)
        # The flatpak job saves one key per leg of its matrix
        saved = [key.replace("${{ matrix.arch }}", arch) for key in saved for arch in (FLATPAK_ARCHES if "${{ matrix.arch }}" in key else [""])]
        self.assertEqual(len(saved), 2 + len(FLATPAK_ARCHES))
        for prefix in prefixes:
            with self.subTest(prefix=prefix):
                self.assertTrue(any(key.startswith(prefix) for key in saved), "no cache is saved under this prefix")
        for key in saved:
            with self.subTest(key=key):
                self.assertTrue(any(key.startswith(prefix) for prefix in prefixes), "a cache saved under no pruned prefix")

        for name in ("check", "minimum", "flatpak"):
            with self.subTest(job=name):
                self.assertFalse(any("prune_caches.py" in run_of(step) for step in steps_of(jobs[name])))

    def test_the_lint_tools_are_pinned_and_run_by_check_sh(self) -> None:
        conf = (ROOT / "build/lint-tools.conf").read_text(encoding="utf-8")
        for tool in ("SHELLCHECK", "ACTIONLINT", "ZIZMOR"):
            with self.subTest(tool=tool):
                self.assertRegex(conf, rf'(?m)^{tool}_VERSION="\d+\.\d+\.\d+"$')
                self.assertRegex(conf, rf"(?m)^{tool}_SHA256=[0-9a-f]{{64}}$")
                self.assertNotIn(tool, CI)
        check = (ROOT / "build/check.sh").read_text(encoding="utf-8")
        # The archive is verified before anything is extracted from it
        self.assertRegex(check, r'sha256sum -c -')
        self.assertLess(check.index("sha256sum -c -"), check.index("tar -xf"))
        for invocation in ("xargs -0 shellcheck -x --severity=warning", "actionlint ||", "zizmor --offline .github/workflows"):
            with self.subTest(invocation=invocation):
                self.assertIn(invocation, check)
        # CI runs them through the gates phase of check.sh and has no copy of the pins or of the invocations
        jobs = split_jobs(CI)
        self.assertTrue(any(run_of(step).strip() == "build/check.sh gates" for step in steps_of(jobs["gates"])))
        for name, job in jobs.items():
            with self.subTest(job=name):
                for word in ("shellcheck", "actionlint", "zizmor"):
                    self.assertNotIn(word, "".join(run_of(step) for step in steps_of(job)))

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

    def test_the_images_workflow_builds_the_appimage_image_on_amd64_only(self) -> None:
        build = split_jobs((WORKFLOWS / "images.yml").read_text(encoding="utf-8"))["build"]
        rows = [row for row in matrix_rows(build) if row["image"] == "kinefin-appimage"]
        # There is no aarch64 AppImage: one leg, on the x86_64 runner, with no arch key (the flatpak legs have one)
        self.assertEqual(rows, [{"image": "kinefin-appimage", "file": "build/appimage/Containerfile", "context": "build/appimage",
                                 "tag": "arch", "runner": RUNNER}])
        self.assertTrue((ROOT / rows[0]["file"]).is_file())

    def test_the_appimage_job_builds_on_every_packaging_change_and_is_required(self) -> None:
        jobs = split_jobs(CI)
        job = jobs["appimage"]
        self.assertEqual(runners_of(job), {RUNNER})
        self.assertEqual(re.findall(r"^    needs: (.*)$", job, flags=re.MULTILINE), ["changes"])
        self.assertEqual(re.findall(r"^    if: (.*)$", job, flags=re.MULTILINE), ["needs.changes.outputs.packaging == 'true'"])
        checkout = next(step for step in steps_of(job) if "uses: actions/checkout@" in step)
        self.assertEqual(with_of(checkout), {"persist-credentials": "false"})
        # The version `--version` must print comes from the sources, never from the AppImage that is tested
        steps = steps_of(job)
        smoke = next(step for step in steps if "build/appimage/test-appimage.sh" in run_of(step))
        self.assertEqual(run_of(smoke).strip(), "build/appimage/test-appimage.sh dist/Kinefin-x86_64.AppImage")
        self.assertEqual(re.findall(r"(?m)^          KINEFIN_EXPECT_VERSION: (.*)$", smoke), ["${{ steps.current.outputs.version }}"])
        current = next(step for step in steps if "id: current" in step)
        # The version the sources agree on (CMake and the newest AppStream entry), read as the manual run of the release reads it, and not by a pattern on CMakeLists.txt
        validate = split_jobs(WORKFLOW)["validate"]
        self.assertEqual(run_of(current).strip(), 'python3 -I build/release/verify_release.py --current --outputs >> "$GITHUB_OUTPUT"')
        self.assertEqual(run_of(current), run_of(step_named(validate, "Read the version of the sources")))
        done = subprocess.run([sys.executable, "-I", str(ROOT / "build/release/verify_release.py"), "--current", "--outputs"], capture_output=True, text=True, check=True)
        self.assertRegex(done.stdout, r"^version=[0-9]+\.[0-9]+\.[0-9]+\nbranch=(?:stable|beta)\n$")
        # The real AppImage is checked on the same files as a release, as the release v<version> that this job builds the update information for (it builds with the channel latest), after the smoke test and before the upload
        check = step_named(job, APPIMAGE_CHECK_STEP)
        self.assertEqual(steps.index(check), steps.index(smoke) + 1)
        self.assertLess(steps.index(check), min(steps.index(step) for step in steps if "uses: actions/upload-artifact@" in step))
        self.assertEqual(env_of(check), {"KINEFIN_APPIMAGE_TAG": "v${{ steps.current.outputs.version }}"})
        release_check = step_named(split_jobs(WORKFLOW)["build-appimage"], APPIMAGE_CHECK_STEP)
        self.assertEqual(run_of(check), run_of(release_check))
        for tag in ("v1.2.3", "v0.11.0"):
            with self.subTest(tag=tag):
                self.assertEqual(run_update_check(run_of(check), tag, "latest").returncode, 0)
        self.assertNotEqual(run_update_check(run_of(check), "v1.2.3", "v1.2.3-rc.1").returncode, 0)
        uploads = [step for step in steps if "uses: actions/upload-artifact@" in step]
        self.assertEqual([with_of(step)["name"] for step in uploads], ["Kinefin-x86_64.AppImage"])
        self.assertEqual(with_of(uploads[0])["path"], "dist/Kinefin-x86_64.AppImage")
        self.assertEqual(with_of(uploads[0])["retention-days"], "1")
        # A workflow that no job of ci.yml could start with a different one: `required` waits for it and fails on a skip it did not ask for
        required = jobs["required"]
        self.assertIn("appimage", needs_of(required))
        self.assertIn('"appimage": "packaging",', required)
        self.assertNotIn("appimage", needs_of(jobs["prune-caches"]))


if __name__ == "__main__":
    unittest.main()
