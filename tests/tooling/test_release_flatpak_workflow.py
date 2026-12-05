# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contract tests for who holds which secret and permission in the release workflow, and for how it calls the release scripts."""

from __future__ import annotations

import hashlib
import os
from pathlib import Path
import posixpath
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "build/release"))
import publish_release  # noqa: E402
sys.path.insert(0, str(ROOT / "build/release/testdata"))
import fake_appimage  # noqa: E402

WORKFLOW = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
CI = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
RELEASE_DIR = ROOT / "build/release"
# One build job per release arch, and not a matrix: the outputs of a matrix job are one map for all its legs, written by whichever leg finishes last
BUILD_JOBS = ("build-flatpak-x86_64", "build-flatpak-aarch64")
BUILD_RUNNERS = {"x86_64": "ubuntu-24.04", "aarch64": "ubuntu-24.04-arm"}
JOBS = ["validate", "ci-gate", *BUILD_JOBS, "build-appimage", "prepare-flatpak", "check-flatpak", "sign-flatpak",
        "finish-flatpak", "check-bundle", "attest", "verify", "publish"]

SECRETS = re.compile(r"\bsecrets\b")
# Every way the workflow token (or the one of the environment) can be named; GHCR_TOKEN is what build-flatpak calls it for podman
TOKENS = re.compile(r"\bGH_TOKEN\b|\bGITHUB_TOKEN\b|\bgithub\.token\b|\bgithub\[\s*['\"]token['\"]\s*\]")
GH_TOKEN_JOBS = ("ci-gate", "prepare-flatpak", "sign-flatpak", "verify", "publish")
# The AppImage build is the one more job that builds: no secret, no write permission, and the outputs it reports are its own
APPIMAGE_JOB = "build-appimage"
APPIMAGE_OUTPUTS = {"image_digest", "appimage_sha256", "zsync_sha256", "appimage_artifact_id", "zsync_artifact_id"}
APPIMAGE_FILES = ("Kinefin-x86_64.AppImage", "Kinefin-x86_64.AppImage.zsync")
APPIMAGE_CHECK_STEP = "Check the zsync file and the update information"
# The jobs that run a release script or the Flatpak build: each takes the Flatpak branch of the run from validate
BRANCH_JOBS = (*BUILD_JOBS, "prepare-flatpak", "check-flatpak", "sign-flatpak", "finish-flatpak", "check-bundle")
STABLE = "needs.validate.outputs.branch == 'stable'"
# The one job with a leg per release arch (it passes nothing on, so a matrix has no outputs to share), and the runner of each arch in it
CHECK_BUNDLE_RUNNERS = {"x86_64": "ubuntu-26.04", "aarch64": "ubuntu-26.04-arm"}
ARCHES = ("x86_64", "aarch64")
# The outputs of a build job, which are those of its own arch: the pins of the later jobs and the ids of its two artifacts
BUILD_OUTPUTS = {"image_digest", "commits_sha256", "refs_sha256", "commits_artifact_id", "refs_artifact_id"}
# The jobs that take the files of the build jobs, and the files each takes: kind of output, folder the artifact is downloaded into, file name of an arch, folder the scripts read
LEG_FILES = {
    "commits": ("leg-commits", "flatpak-commits-{arch}.tar", "flatpak-commits"),
    "refs": ("leg-refs", "refs-{arch}.txt", "flatpak-refs"),
}
LEG_CONSUMERS = {"prepare-flatpak": ("commits",), "check-flatpak": ("refs",), "sign-flatpak": ("refs",), "finish-flatpak": ("refs",), "check-bundle": ("refs",)}

# The jobs and the output each EXPECT_* variable of the scripts comes from: a pin read from the wrong job is a pin that does not pin
EXPECT_SOURCES = {
    "EXPECT_COMMITS_SHA256_X86_64": "needs.build-flatpak-x86_64.outputs.commits_sha256",
    "EXPECT_COMMITS_SHA256_AARCH64": "needs.build-flatpak-aarch64.outputs.commits_sha256",
    "EXPECT_REFS_SHA256_X86_64": "needs.build-flatpak-x86_64.outputs.refs_sha256",
    "EXPECT_REFS_SHA256_AARCH64": "needs.build-flatpak-aarch64.outputs.refs_sha256",
    "EXPECT_PREPARED_SHA256": "needs.prepare-flatpak.outputs.prepared_sha256",
    "EXPECT_SIGNLIST_SHA256": "needs.prepare-flatpak.outputs.signlist_sha256",
    "EXPECT_HEADS_SHA256": "needs.prepare-flatpak.outputs.heads_sha256",
    "EXPECT_BASE_SHA": "needs.prepare-flatpak.outputs.base_sha",
    "EXPECT_CHECKED_SHA256": "needs.check-flatpak.outputs.checked_sha256",
    "EXPECT_SIGNED_SHA256": "needs.sign-flatpak.outputs.signed_sha256",
    "EXPECT_FLATPAK_SHA256_X86_64": "needs.finish-flatpak.outputs.flatpak_sha256_x86_64",
    "EXPECT_FLATPAK_SHA256_AARCH64": "needs.finish-flatpak.outputs.flatpak_sha256_aarch64",
}

# Every call of a release script in the workflow: (job, script, mode). The variables and the arguments come from the usage() of the script
SCRIPT_CALLS = [
    *[(job, "export-flatpak-commits.sh", None) for job in BUILD_JOBS],
    *[(job, "place-leg-file.sh", None) for job, kinds in LEG_CONSUMERS.items() for _ in ARCHES for _ in kinds],
    ("prepare-flatpak", "prepare-flatpak-repo.sh", None),
    ("check-flatpak", "sign-flatpak-repo.sh", "--check"),
    ("sign-flatpak", "sign-flatpak-repo.sh", "--unpack"),
    ("sign-flatpak", "sign-flatpak-repo.sh", "--sign"),
    ("sign-flatpak", "sign-flatpak-repo.sh", "--cleanup"),
    ("finish-flatpak", "finish-flatpak-repo.sh", None),
    ("check-bundle", "check-flatpak-bundle.sh", None),
    ("publish", "publish_release.py", None),
    *[(job, "place-leg-file.sh", None) for job in ("verify", "publish") for _ in APPIMAGE_FILES],
]
SHELL_SCRIPTS = {script for _, script, _ in SCRIPT_CALLS if script.endswith(".sh")}
# publish_release.py has no usage() text: its arguments are those of its argparse parser and its variables are read in main() and site_step(); GH_TOKEN is read by gh, RELEASE_TAG by the shell for the first argument
PUBLISH_ARGS = ["<tag>", "<release-assets>"]
PUBLISH_ENV = {"GH_TOKEN", "RELEASE_TAG", "RELEASE_COMMIT", "RELEASE_IMAGE_DIGEST_X86_64", "RELEASE_IMAGE_DIGEST_AARCH64", "RELEASE_IMAGE_DIGEST_APPIMAGE", "SITE_TAR", "EXPECT_SITE_SHA256", "SITE_BASE_SHA", "SITE_URL"}

def per_arch(base: str) -> list[str]:
    return [f"{base}-{arch}" for arch in ARCHES]


def leg_ids(kind: str) -> list[str]:
    """The artifact-ids downloads of the files of one kind, one per build job, as artifact_names writes them"""
    return [f"id:needs.build-flatpak-{arch}.outputs.{kind}_artifact_id" for arch in ARCHES]


# The two files of the AppImage job are taken by the ids that job reported, like the files of a Flatpak leg
APPIMAGE_IDS = [f"id:needs.build-appimage.outputs.{kind}_artifact_id" for kind in ("appimage", "zsync")]

# What each job uploads and downloads, by artifact name; "id:" is a download by artifact id, whose expression follows. What a build job uploads is downloaded by the artifact id that job reported, never by a name or a glob
ARTIFACTS = {
    "validate": ([], []),
    "ci-gate": ([], []),
    **{f"build-flatpak-{arch}": ([f"flatpak-commits-{arch}", f"flatpak-refs-{arch}"], []) for arch in ARCHES},
    "prepare-flatpak": (["flatpak-prepared"], leg_ids("commits")),
    "check-flatpak": (["flatpak-checked"], ["flatpak-prepared", *leg_ids("refs")]),
    "sign-flatpak": (["flatpak-signed"], [*leg_ids("refs"), "id:needs.check-flatpak.outputs.artifact_id"]),
    "finish-flatpak": (["asset-flatpak-x86_64", "asset-flatpak-aarch64", "flatpak-site"], ["flatpak-prepared", *leg_ids("refs"), "flatpak-signed"]),
    "check-bundle": ([], ["asset-flatpak-${{ matrix.arch }}", *leg_ids("refs")]),
    "build-appimage": (["asset-appimage", "asset-appimage-zsync"], []),
    "attest": ([], [*per_arch("asset-flatpak"), *APPIMAGE_IDS]),
    "verify": (["release-assets"], [*per_arch("asset-flatpak"), *APPIMAGE_IDS]),
    "publish": ([], ["flatpak-site", "release-assets", *APPIMAGE_IDS]),
}


def without_comments(text: str) -> str:
    return "\n".join(line for line in text.splitlines() if not line.lstrip().startswith("#"))


def split_jobs(workflow: str) -> dict[str, str]:
    """The text of each job of the jobs: section, comments removed, keyed by job id."""
    section = without_comments(workflow.split("\njobs:\n", 1)[1])
    parts = re.split(r"^  ([a-z][a-z0-9_-]*):\n", section, flags=re.MULTILINE)
    return dict(zip(parts[1::2], parts[2::2]))


def permissions_of(job: str) -> dict[str, str]:
    block = re.search(r"^    permissions:\n((?:      .*\n)+)", job, flags=re.MULTILINE)
    if block is None:
        raise AssertionError("a job without permissions")
    return dict(re.findall(r"^      ([a-z-]+): (\w+)$", block.group(1), flags=re.MULTILINE))


def needs_of(job: str) -> list[str]:
    match = re.search(r"^    needs: \[?([^\]\n]*)\]?$", job, flags=re.MULTILINE)
    return [name.strip() for name in match.group(1).split(",")] if match else []


def outputs_of(job: str) -> set[str]:
    block = re.search(r"^    outputs:\n((?:      .*\n)+)", job, flags=re.MULTILINE)
    return set(re.findall(r"^      (\w+):", block.group(1), flags=re.MULTILINE)) if block else set()


def job_env_of(job: str) -> dict[str, str]:
    block = re.search(r"^    env:\n((?:      .*\n)+)", job, flags=re.MULTILINE)
    return dict(re.findall(r"^      ([A-Za-z_][A-Za-z0-9_]*): (.*)$", block.group(1), flags=re.MULTILINE)) if block else {}


def matrix_rows(job: str) -> list[dict[str, str]]:
    """The rows of the include list of a job's matrix, each as its keys and values"""
    block = re.search(r"^        include:\n((?:          .*\n)+)", job, flags=re.MULTILINE)
    if block is None:
        raise AssertionError("a job without a matrix include list")
    rows = re.split(r"^          - ", block.group(1), flags=re.MULTILINE)[1:]
    return [dict(re.findall(r"^\s*([a-z_-]+): (.*)$", row, flags=re.MULTILINE)) for row in rows]


def steps_of(job: str) -> list[str]:
    return re.split(r"^      - ", job, flags=re.MULTILINE)[1:]


def normalised(step: str) -> str:
    """A step as its keys are indented below the first one, so that `- run:` and `- name:` as the first key read alike."""
    return "        " + step.rstrip("\n") + "\n"


def run_of(step: str) -> str:
    """The script of a step (a `run: |` block or a one-line `run:`), whichever key comes first in the step; empty when it has none."""
    match = re.search(r"^        run: (?:\|\n((?:          .*\n|\n)+)|(.*)\n)", normalised(step), flags=re.MULTILINE)
    return (match.group(1) or match.group(2) or "") if match else ""


def env_of(step: str) -> dict[str, str]:
    block = re.search(r"^        env:\n((?:          .*\n)+)", normalised(step), flags=re.MULTILINE)
    return dict(re.findall(r"^          ([A-Za-z_][A-Za-z0-9_]*): (.*)$", block.group(1), flags=re.MULTILINE)) if block else {}


def with_of(step: str) -> dict[str, str]:
    block = re.search(r"^        with:\n((?:          .*\n)+)", normalised(step), flags=re.MULTILINE)
    return dict(re.findall(r"^          ([a-z-]+): (.*)$", block.group(1), flags=re.MULTILINE)) if block else {}


def condition_of(step: str) -> str | None:
    match = re.search(r"^        if: (.*)$", normalised(step), flags=re.MULTILINE)
    return match.group(1) if match else None


def step_named(job: str, name: str) -> str:
    found = [step for step in steps_of(job) if re.search(rf"^        name: {re.escape(name)}$", normalised(step), flags=re.MULTILINE)]
    if len(found) != 1:
        raise AssertionError(f"{len(found)} steps are named {name!r}")
    return found[0]


def needs_closure(jobs: dict[str, str], name: str) -> set[str]:
    """Every job that must have run before a job, through any chain of needs."""
    seen: set[str] = set()
    pending = list(needs_of(jobs[name]))
    while pending:
        current = pending.pop()
        if current not in seen:
            seen.add(current)
            pending.extend(needs_of(jobs[current]))
    return seen


def artifact_steps(job: str, kind: str) -> list[dict[str, str]]:
    """The `with:` of every actions/<kind>-artifact step of a job."""
    return [with_of(step) for step in steps_of(job) if re.search(rf"uses: actions/{kind}-artifact@", step)]


def artifact_names(job: str, kind: str) -> list[str]:
    names = []
    for options in artifact_steps(job, kind):
        if "artifact-ids" in options:
            names.append("id:" + options["artifact-ids"].removeprefix("${{ ").removesuffix(" }}"))
        elif "pattern" in options:
            names.append("pattern:" + options["pattern"])
        else:
            names.append(options["name"])
    return sorted(names)


GHCR_IMAGE = re.compile(r"ghcr\.io/the-beper/[A-Za-z0-9._-]+(?:[:@]\S*)?")


def step_index_of(steps: list[str], needle: str) -> int:
    """The position of the one step whose script contains needle."""
    found = [index for index, step in enumerate(steps) if needle in run_of(step)]
    if len(found) != 1:
        raise AssertionError(f"{len(found)} steps run {needle!r}")
    return found[0]


def concurrency_group(event: str, ref_name: str) -> str:
    """The concurrency group release.yml gives a run of this event and ref name. The expression is evaluated with Python's and/or, which return an operand the way GitHub's && and || do."""
    expression = re.search(r"(?m)^concurrency:\n  group: \$\{\{ (.*) \}\}\n  cancel-in-progress: false$", WORKFLOW).group(1)
    python = expression.replace("github.event_name", "event").replace("&&", " and ").replace("||", " or ")
    python = re.sub(r"contains\(github\.ref_name, ('[^']*')\)", r"(\1 in ref_name)", python)
    if "github." in python:
        raise AssertionError(f"the group expression reads something this test does not model: {expression}")
    return eval(python, {"__builtins__": {}}, {"event": event, "ref_name": ref_name})


def usage_of(script: str) -> tuple[dict[str | None, list[str]], dict[str | None, set[str]]]:
    """The arguments of each mode and the variables of each mode (None: of every mode) that the usage() text of a script names. Variables GitHub sets in every job are left out."""
    text = (RELEASE_DIR / script).read_text(encoding="utf-8")
    heredoc = re.search(r"usage\(\) \{\n    cat >&2 <<'EOF'\n(.*?)\nEOF\n", text, flags=re.DOTALL)
    if heredoc is None:
        raise AssertionError(f"{script} has no usage() text")
    arguments: dict[str | None, list[str]] = {}
    variables: dict[str | None, set[str]] = {}
    for line in heredoc.group(1).splitlines():
        call = re.match(rf"^(?:usage: |       ){re.escape(script)}(?: (--[a-z]+))?((?: \[?<[^>]+>\]?)*)$", line)
        if call:
            arguments[call.group(1)] = call.group(2).split()
        names = re.match(r"^environment(?: of (--[a-z]+))?: (.*)$", line)
        if names:
            listed = re.sub(r"\([^)]*\)", "", names.group(2))
            variables[names.group(1)] = {n for n in re.findall(r"\b[A-Z][A-Z0-9_]{2,}\b", listed) if not n.startswith(("GITHUB_", "RUNNER_"))}
    return arguments, variables


def calls_in(job: str) -> list[tuple[str, str | None, list[str], dict[str, str], str]]:
    """Every call of a release script in the run blocks of a job: script, mode, the arguments after the mode, the env of its step and the step."""
    found = []
    for step in steps_of(job):
        script_text = run_of(step).replace("\\\n", " ")
        for line in script_text.splitlines():
            for script in sorted(SHELL_SCRIPTS | {"publish_release.py"}):
                if not re.search(rf"(?:^|\s)(?:\S*/)?build/release/{re.escape(script)}(?:\s|$)", line):
                    continue
                tokens = shlex.split(line)
                after = tokens[next(i for i, t in enumerate(tokens) if t.endswith("build/release/" + script)) + 1:]
                mode = after.pop(0) if script == "sign-flatpak-repo.sh" else None
                found.append((script, mode, after, env_of(step), step))
    return found


def usage_for(script: str, mode: str | None) -> tuple[list[str], set[str]]:
    if script == "publish_release.py":
        return PUBLISH_ARGS, PUBLISH_ENV
    arguments, variables = usage_of(script)
    return arguments[mode], variables.get(None, set()) | variables.get(mode, set())


def workflow_expression(expression: str, **names: object) -> object:
    """A `${{ ... }}` expression of the workflows, evaluated with Python's and/or (which return an operand the way GitHub's && and || do) and no builtins, over the names it reads"""
    match = re.fullmatch(r"\$\{\{ (.*) \}\}", expression)
    if match is None:
        raise AssertionError(f"not an expression: {expression}")
    python = match.group(1).replace("&&", " and ").replace("||", " or ")
    for name in sorted(names, key=len, reverse=True):
        python = python.replace(name.replace("__", "."), name)
    if "github." in python or "needs." in python or "steps." in python:
        raise AssertionError(f"the expression reads something this test does not model: {expression}")
    return eval(python, {"__builtins__": {}}, {**names, "format": lambda text, *values: text.format(*values)})


def run_update_check(script: str, tag: str, channel: str, **zsync_fields: str | None) -> subprocess.CompletedProcess[str]:
    """Runs the script of an update-information check step as a runner does, in a folder with the build/release of this checkout and a dist/ that holds a fake AppImage following channel and its .zsync file"""
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        (work / "build").mkdir()
        (work / "build/release").symlink_to(RELEASE_DIR)
        (work / "dist").mkdir()
        data = fake_appimage.fake_appimage(fake_appimage.update_info(channel))
        (work / "dist" / fake_appimage.APPIMAGE).write_bytes(data)
        (work / "dist" / fake_appimage.ZSYNC).write_bytes(fake_appimage.zsync_file(data, **zsync_fields))
        return subprocess.run(
            ["bash", "-e", "-c", textwrap.dedent(script)], cwd=work, env={**os.environ, "KINEFIN_APPIMAGE_TAG": tag},
            capture_output=True, text=True, timeout=60, check=False,
        )


class ReleaseFlatpakWorkflowTest(unittest.TestCase):
    def setUp(self) -> None:
        self.jobs = split_jobs(WORKFLOW)

    def test_jobs_and_default_permissions(self) -> None:
        self.assertEqual(list(self.jobs), JOBS)
        self.assertRegex(WORKFLOW, r"(?m)^permissions: \{\}$")
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                self.assertIn("timeout-minutes:", job)
                self.assertEqual(job.count("actions/checkout@"), job.count("persist-credentials: false"))
                self.assertNotIn("continue-on-error", job)
                self.assertNotIn("|| true", job)

    def test_the_header_describes_every_job_in_one_line(self) -> None:
        header = WORKFLOW.split("\non:\n", 1)[0]
        for name in JOBS:
            with self.subTest(job=name):
                self.assertRegex(header, rf"(?m)^# {name} +\S")
        self.assertRegex(header, r"(?m)^# verify +the attestation of every artifact, the update information of the AppImage, PROVENANCE\.json and the exact SHA256SUMS$")
        self.assertRegex(header, r"(?m)^# check-bundle +.*passes nothing on")

    def test_sign_flatpak_is_the_only_job_with_an_environment(self) -> None:
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                if name == "sign-flatpak":
                    self.assertRegex(job, r"(?m)^    environment: release-signing$")
                else:
                    self.assertNotIn("environment:", job)

    def test_the_secret_is_on_the_sign_step_only(self) -> None:
        # \bsecrets\b, not "secrets.": toJSON(secrets) and secrets['NAME'] reach the secret too
        self.assertEqual(len(SECRETS.findall(without_comments(WORKFLOW))), 1)
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                if name != "sign-flatpak":
                    self.assertEqual(SECRETS.findall(job), [])
                    continue
                self.assertEqual(len(SECRETS.findall(job)), 1)
                holders = [step for step in steps_of(job) if SECRETS.search(step)]
                self.assertEqual(len(holders), 1)
                self.assertEqual(env_of(holders[0]), {"FLATPAK_GPG_PRIVATE_KEY": "${{ secrets.FLATPAK_GPG_PRIVATE_KEY }}"})
                self.assertIn("build/release/sign-flatpak-repo.sh --sign ", holders[0])
                self.assertNotIn("--unpack", holders[0])

    def test_the_token_goes_only_where_it_is_needed(self) -> None:
        before_jobs = without_comments(WORKFLOW.split("\njobs:\n", 1)[0])
        self.assertIsNone(TOKENS.search(before_jobs))
        self.assertIsNone(re.search(r"\bGHCR_TOKEN\b", before_jobs))
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                if name in (*BUILD_JOBS, APPIMAGE_JOB):
                    # the token reaches podman as GHCR_TOKEN and nothing else of the job
                    self.assertEqual(job.count("GHCR_TOKEN: ${{ github.token }}"), 1)
                    self.assertIsNone(TOKENS.search(job.replace("GHCR_TOKEN: ${{ github.token }}", "")))
                    continue
                self.assertIsNone(re.search(r"\bGHCR_TOKEN\b", job))
                if name in GH_TOKEN_JOBS:
                    self.assertEqual(job.count("github.token"), job.count("GH_TOKEN: ${{ github.token }}"))
                    self.assertIsNone(re.search(r"\bGITHUB_TOKEN\b|\bgithub\[", job))
                else:
                    self.assertIsNone(TOKENS.search(job))

    def test_sign_flatpak_waits_for_every_check(self) -> None:
        needs = needs_of(self.jobs["sign-flatpak"])
        for name in ("validate", "ci-gate", *BUILD_JOBS, APPIMAGE_JOB, "prepare-flatpak", "check-flatpak"):
            self.assertIn(name, needs)

    def test_ci_gate_checks_the_signing_environment_before_waiting(self) -> None:
        job = self.jobs["ci-gate"]
        steps = steps_of(job)
        check = step_named(job, "Check the protection of release-signing")
        wait = step_named(job, "Wait for the CI run of this commit on main")
        self.assertEqual(run_of(check).strip(), "python3 -I build/release/check_signing_env.py")
        # The token is the only variable: the script reads the repository from the runner's own GITHUB_REPOSITORY
        self.assertEqual(env_of(check), {"GH_TOKEN": "${{ github.token }}"})
        # No condition: a tag push and a manual run both check it
        self.assertIsNone(condition_of(check))
        self.assertEqual(condition_of(wait), "github.event_name == 'push'")
        # The checkout, the check, then the wait: the check comes first of the two that read GitHub
        self.assertIn("uses: actions/checkout@", steps[0])
        self.assertEqual(steps.index(check), 1)
        self.assertEqual(steps.index(wait), 2)
        # sign-flatpak needs ci-gate (test_sign_flatpak_waits_for_every_check), so a failed check keeps the key from being offered for approval
        self.assertIn("ci-gate", needs_of(self.jobs["sign-flatpak"]))
        self.assertTrue((RELEASE_DIR / "check_signing_env.py").is_file())

    def test_sign_flatpak_checks_the_signing_environment_again_before_it_holds_the_key(self) -> None:
        job = self.jobs["sign-flatpak"]
        steps = steps_of(job)
        check = step_named(job, "Check the protection of release-signing")
        # the same script and the same token as the check of ci-gate, which stays
        gate = step_named(self.jobs["ci-gate"], "Check the protection of release-signing")
        self.assertEqual(run_of(check).strip(), "python3 -I build/release/check_signing_env.py")
        self.assertEqual(run_of(check), run_of(gate))
        self.assertEqual(env_of(check), {"GH_TOKEN": "${{ github.token }}"})
        self.assertIsNone(condition_of(check))
        # first after the checkout: nothing is installed, downloaded or unpacked before it, and it is long before the step with the key
        self.assertIn("uses: actions/checkout@", steps[0])
        self.assertEqual(steps.index(check), 1)
        holder = next(step for step in steps if SECRETS.search(step))
        self.assertLess(steps.index(check), steps.index(holder))
        # the token is the check's alone, not the job's and not the step with the key
        self.assertNotIn("GH_TOKEN", job_env_of(job))
        self.assertNotIn("GH_TOKEN", env_of(holder))

    def test_manual_run_has_no_inputs_and_its_own_concurrency_group(self) -> None:
        triggers = without_comments(WORKFLOW.split("\non:\n", 1)[1].split("\npermissions:", 1)[0])
        self.assertEqual(re.findall(r"^  ([a-z_]+):", triggers, flags=re.MULTILINE), ["push", "workflow_dispatch"])
        self.assertRegex(triggers, r"(?m)^  push:\n    tags: \[\"v\*\"\]\n  workflow_dispatch:$")
        # No input exists, so nothing a person types can reach a shell, a path or a ref
        self.assertIsNone(re.search(r"\binputs\b", without_comments(WORKFLOW)))
        # A pending run is replaced by the next one of its group, and nothing is cancelled once it runs
        self.assertRegex(WORKFLOW, r"(?m)^concurrency:\n  group: \$\{\{ [^\n]* \}\}\n  cancel-in-progress: false$")

    def test_a_candidate_a_release_and_a_manual_run_never_share_a_concurrency_group(self) -> None:
        stable = concurrency_group("push", "v0.9.7")
        self.assertEqual(stable, "release")
        self.assertEqual(concurrency_group("push", "v1.0.0"), stable)
        candidate = concurrency_group("push", "v0.9.7-rc.1")
        self.assertEqual(concurrency_group("push", "v1.0.0-rc.12"), candidate)
        manual = concurrency_group("workflow_dispatch", "main")
        # a manual run from a tag of the repository is still a manual run
        self.assertEqual(concurrency_group("workflow_dispatch", "v0.9.7-rc.1"), manual)
        self.assertEqual(concurrency_group("workflow_dispatch", "v0.9.7"), manual)
        self.assertEqual(len({stable, candidate, manual}), 3)

    def test_manual_run_never_reaches_signing(self) -> None:
        push = "github.event_name == 'push'"
        self.assertRegex(self.jobs["sign-flatpak"], rf"(?m)^    if: {re.escape(push)}$")
        reached_before_signing = {"validate", "ci-gate", *BUILD_JOBS, APPIMAGE_JOB, "prepare-flatpak", "check-flatpak"}
        for name in JOBS:
            with self.subTest(job=name):
                if name in reached_before_signing | {"sign-flatpak"}:
                    continue
                # finish, check-bundle, attest, verify and publish are skipped through their needs, whatever their own conditions
                self.assertIn("sign-flatpak", needs_closure(self.jobs, name))
                self.assertNotRegex(self.jobs[name], r"(?m)^    if: .*\b(?:always|failure|cancelled)\(")
        for name in reached_before_signing:
            with self.subTest(job=name):
                job = self.jobs[name]
                self.assertNotIn("environment:", job)
                self.assertIsNone(SECRETS.search(job))
                self.assertEqual({value for value in permissions_of(job).values()}, {"read"})
                self.assertNotRegex(job, r"(?m)^    if: ")
        self.assertRegex(WORKFLOW.split("\non:\n", 1)[0], r"(?m)^# A manual run \(Actions, Release, Run workflow, no input\) .*never signs or publishes")

    def test_tag_checks_run_only_on_a_tag_push(self) -> None:
        push = "github.event_name == 'push'"
        validate = self.jobs["validate"]
        self.assertEqual(condition_of(step_named(validate, "Check tag, CMake, AppStream and main ancestry")), push)
        # A manual run has no tag: it reads the version and the branch of the sources, checked against themselves, and passes them on as the tag run does
        current = step_named(validate, "Read the version of the sources")
        self.assertEqual(condition_of(current), "github.event_name == 'workflow_dispatch'")
        self.assertIn("id: current", normalised(current))
        self.assertEqual(run_of(current).strip(), 'python3 -I build/release/verify_release.py --current --outputs >> "$GITHUB_OUTPUT"')
        self.assertIn("version: ${{ steps.check.outputs.version || steps.current.outputs.version }}", validate)
        # Nothing a manual run reaches names the tag, which would be a branch there
        wait = step_named(self.jobs["ci-gate"], "Wait for the CI run of this commit on main")
        self.assertEqual(condition_of(wait), push)
        for name in ("validate", "ci-gate", *BUILD_JOBS, APPIMAGE_JOB, "prepare-flatpak", "check-flatpak"):
            for step in steps_of(self.jobs[name]):
                with self.subTest(job=name, step=step.splitlines()[0]):
                    if "ref_name" in step or "RELEASE_TAG" in step:
                        self.assertTrue(condition_of(step).startswith(push), condition_of(step))

    def test_sign_flatpak_takes_the_checked_repository_by_id_and_cleans_up_always(self) -> None:
        job = self.jobs["sign-flatpak"]
        downloads = artifact_steps(job, "download")
        # the other downloads by id are those of the build jobs, checked with the files they hold
        by_id = [options for options in downloads if options.get("artifact-ids", "").startswith("${{ needs.check-flatpak.")]
        self.assertEqual(len(by_id), 1)
        self.assertEqual(by_id[0]["artifact-ids"], "${{ needs.check-flatpak.outputs.artifact_id }}")
        self.assertEqual(by_id[0]["path"], "flatpak-checked")
        self.assertNotIn("name: flatpak-checked", job)
        self.assertNotIn("name", by_id[0])
        check = self.jobs["check-flatpak"]
        self.assertIn("artifact_id: ${{ steps.upload.outputs.artifact-id }}", check)
        self.assertEqual([with_of(step)["name"] for step in steps_of(check) if re.search(r"id: upload$", step, flags=re.MULTILINE)], ["flatpak-checked"])
        steps = steps_of(job)
        cleanup = [step for step in steps if "sign-flatpak-repo.sh --cleanup" in run_of(step)]
        self.assertEqual(len(cleanup), 1)
        self.assertRegex(normalised(cleanup[0]), r"(?m)^        if: always\(\)$")
        sign = next(i for i, step in enumerate(steps) if "sign-flatpak-repo.sh --sign " in run_of(step))
        self.assertGreater(steps.index(cleanup[0]), sign)

    def test_artifact_names_are_exactly_the_designed_ones(self) -> None:
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                uploads, downloads = ARTIFACTS[name]
                self.assertEqual(artifact_names(job, "upload"), sorted(uploads))
                self.assertEqual(artifact_names(job, "download"), sorted(downloads))

    def test_no_download_takes_a_glob_or_merges_artifacts_by_pattern(self) -> None:
        # A glob would also take an artifact a compromised leg uploaded under another name, carrying the file names of the other arch
        for name, job in self.jobs.items():
            for options in artifact_steps(job, "download"):
                with self.subTest(job=name, options=options):
                    self.assertNotIn("pattern", options)
                    if "merge-multiple" in options:
                        self.assertIn("artifact-ids", options)

    def test_every_list_of_checksums_is_checked_strictly(self) -> None:
        # without --strict, sha256sum -c skips a malformed line with a warning and still exits 0
        checks = re.findall(r"sha256sum -c\b[^\n]*", WORKFLOW)
        # the hashes of the files before the attestation, the same before the provenance, the sums, and the AppImage files before the publication
        self.assertEqual(len(checks), 4)
        for check in checks:
            self.assertIn("sha256sum -c --strict ", check)

    def test_only_attest_may_attest(self) -> None:
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                permissions = permissions_of(job)
                if name == "attest":
                    self.assertEqual(permissions, {"contents": "read", "id-token": "write",
                                                   "attestations": "write", "artifact-metadata": "write"})
                else:
                    self.assertNotIn("id-token", permissions)
                    self.assertNotEqual(permissions.get("attestations"), "write")
                    self.assertNotIn("artifact-metadata", permissions)
                    self.assertNotIn("actions/attest@", job)

    def test_only_publish_may_write_contents(self) -> None:
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                permissions = permissions_of(job)
                if name == "publish":
                    self.assertEqual(permissions, {"contents": "write", "attestations": "read"})
                else:
                    self.assertNotEqual(permissions.get("contents"), "write")

    def test_job_permissions_are_as_small_as_designed(self) -> None:
        for name in (*BUILD_JOBS, APPIMAGE_JOB):
            self.assertEqual(permissions_of(self.jobs[name]), {"contents": "read", "packages": "read"}, name)
        # the environment check reads the environment and its deployment policies, as in ci-gate
        self.assertEqual(permissions_of(self.jobs["sign-flatpak"]), permissions_of(self.jobs["ci-gate"]))
        self.assertEqual(permissions_of(self.jobs["sign-flatpak"]), {"contents": "read", "actions": "read"})
        for name in ("prepare-flatpak", "check-flatpak", "finish-flatpak", "check-bundle"):
            with self.subTest(job=name):
                self.assertEqual(permissions_of(self.jobs[name]), {"contents": "read"})

    def test_finish_flatpak_holds_no_write_permission_and_does_not_install_the_bundle(self) -> None:
        job = self.jobs["finish-flatpak"]
        for permission, value in permissions_of(job).items():
            self.assertEqual(value, "read", permission)
        self.assertNotIn("environment:", job)
        self.assertIsNone(TOKENS.search(job))
        for arch in ARCHES:
            self.assertIn(f"flatpak_sha256_{arch}: ${{{{ steps.finish.outputs.flatpak_sha256_{arch} }}}}", job)
        script = (RELEASE_DIR / "finish-flatpak-repo.sh").read_text(encoding="utf-8")
        self.assertIn("flatpak build-bundle", script)
        self.assertNotRegex(script, r"flatpak install[^\n]*--bundle")
        self.assertNotIn("bundle-client", script)

    def test_check_bundle_deploys_the_bundle_and_passes_nothing_on(self) -> None:
        job = self.jobs["check-bundle"]
        self.assertEqual(permissions_of(job), {"contents": "read"})
        self.assertNotIn("outputs:", job)
        self.assertNotIn("upload-artifact", job)
        self.assertNotIn("environment:", job)
        self.assertIsNone(TOKENS.search(job))
        self.assertIsNone(SECRETS.search(job))
        self.assertNotIn("GITHUB_OUTPUT", job)
        self.assertNotIn("GITHUB_ENV", job)
        self.assertNotIn("GITHUB_PATH", job)
        self.assertNotIn("actions/attest@", job)
        self.assertEqual(set(needs_of(job)), {"validate", *BUILD_JOBS, "finish-flatpak"})
        self.assertEqual(job.count("check-flatpak-bundle.sh"), 1)
        # nothing reads what it produces
        for name, other in self.jobs.items():
            self.assertNotIn("needs.check-bundle.", other, name)
        for name in ("attest", "publish"):
            with self.subTest(job=name):
                self.assertIn("check-bundle", needs_of(self.jobs[name]))
        script = (RELEASE_DIR / "check-flatpak-bundle.sh").read_text(encoding="utf-8")
        self.assertRegex(script, r"flatpak install[^\n]*--bundle")
        self.assertNotRegex(script, r">>?\s*\"?\$\{?GITHUB_(OUTPUT|ENV|PATH)")

    def test_site_url_is_defined_once_at_workflow_level(self) -> None:
        self.assertEqual(len(re.findall(r"(?m)^\s*SITE_URL:", without_comments(WORKFLOW))), 1)
        self.assertRegex(WORKFLOW, r"(?m)^env:\n  SITE_URL: https://the-beper\.github\.io/Kinefin$")
        self.assertLess(WORKFLOW.index("\nenv:\n"), WORKFLOW.index("\njobs:\n"))

    def test_every_script_call_has_its_variables_and_arguments_in_usage_order(self) -> None:
        workflow_env = set(re.findall(r"^  ([A-Z_]+):", without_comments(WORKFLOW).split("\njobs:\n", 1)[0].split("\nenv:\n", 1)[1], flags=re.MULTILINE))
        found = []
        for name, job in self.jobs.items():
            download_paths = {options["path"] for options in artifact_steps(job, "download")}
            for script, mode, arguments, env, step in calls_in(job):
                found.append((name, script, mode))
                with self.subTest(job=name, script=script, mode=mode):
                    placeholders, variables = usage_for(script, mode)
                    # the variables
                    for variable in sorted(variables):
                        self.assertTrue(variable in env or variable in workflow_env or variable in job_env_of(job), f"{variable} is read by {script} {mode or ''} and not in the env of its step or job")
                    for variable, value in env.items():
                        if variable in EXPECT_SOURCES:
                            self.assertEqual(value, "${{ " + EXPECT_SOURCES[variable] + " }}", variable)
                    # the arguments, in the order of the usage text: a placeholder with a dot is a file, and the argument names it
                    required = [p for p in placeholders if not p.startswith("[")]
                    self.assertGreaterEqual(len(arguments), len(required))
                    self.assertLessEqual(len(arguments), len(placeholders))
                    for placeholder, argument in zip(placeholders, arguments):
                        wanted = placeholder.strip("[]<>")
                        if "." in wanted:
                            self.assertEqual(posixpath.basename(argument), wanted, f"{script}: {argument} is in the place of {placeholder}")
                            # a file comes from a download of the job
                            self.assertIn(posixpath.dirname(argument), download_paths, f"{script}: nothing puts {argument} there")
        self.assertEqual(set(found), set(SCRIPT_CALLS))
        self.assertEqual(len(found), len(SCRIPT_CALLS))

    def test_the_usage_of_the_sign_script_names_the_secret_of_its_signing_mode_only(self) -> None:
        for mode, expected in (("--check", set()), ("--unpack", set()), ("--sign", {"FLATPAK_GPG_PRIVATE_KEY"})):
            with self.subTest(mode=mode):
                variables = usage_for("sign-flatpak-repo.sh", mode)[1]
                self.assertEqual({v for v in variables if not v.startswith("EXPECT_")}, expected)

    def test_the_sign_steps_share_one_work_folder(self) -> None:
        folders = {mode: arguments[0] if mode == "--sign" else arguments[-1] for script, mode, arguments, _, _ in calls_in(self.jobs["sign-flatpak"]) if script == "sign-flatpak-repo.sh"}
        self.assertEqual(set(folders), {"--unpack", "--sign", "--cleanup"})
        self.assertEqual(len(set(folders.values())), 1)
        self.assertTrue(folders["--sign"].endswith("flatpak-sign-work"))
        unpack = next(arguments for script, mode, arguments, _, _ in calls_in(self.jobs["sign-flatpak"]) if mode == "--unpack")
        self.assertEqual(unpack[0], "flatpak-checked/checked-repo.tar")
        # the refs of every arch come as one folder
        self.assertEqual(unpack[2], "flatpak-refs")

    def test_every_output_that_is_read_is_declared_by_a_job_the_reader_needs(self) -> None:
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                for source in set(re.findall(r"\bneeds\.([a-z0-9_-]+)\.", job)):
                    self.assertIn(source, needs_of(job))
                for source, output in set(re.findall(r"\bneeds\.([a-z0-9_-]+)\.outputs\.(\w+)", job)):
                    self.assertIn(output, outputs_of(self.jobs[source]))

    def test_attest_checks_the_hashes_before_attesting_every_downloaded_artifact(self) -> None:
        job = self.jobs["attest"]
        self.assertEqual(set(needs_of(job)), {"finish-flatpak", "check-bundle", APPIMAGE_JOB})
        # The job with id-token runs no code of the repository: no checkout, no script of it, and the only scripts are the hash check
        self.assertNotIn("actions/checkout@", job)
        self.assertEqual(re.findall(r"build/\S+", job), [])
        self.assertNotIn("working-directory", job)
        self.assertEqual([run_of(step).strip().split()[0] for step in steps_of(job) if run_of(step)], ["printf"])
        self.assertEqual(artifact_names(job, "download"), sorted([*per_arch("asset-flatpak"), *APPIMAGE_IDS]))
        self.assertIn("sha256sum -c --strict -", job)
        check = job.index("sha256sum -c --strict -")
        self.assertLess(job.rindex("actions/download-artifact@"), check)
        self.assertLess(check, job.index("actions/attest@"))
        check_run = run_of(step_named(job, "Check the files against the hashes of finish-flatpak and build-appimage"))
        paths = [f"asset-flatpak/Kinefin-{arch}.flatpak" for arch in ARCHES]
        for arch in ARCHES:
            self.assertIn(f"needs.finish-flatpak.outputs.flatpak_sha256_{arch}", job)
        # Each AppImage file is downloaded by the id build-appimage reported, into a folder of its own that nothing else shares
        downloads = artifact_steps(job, "download")
        for kind, file_name in zip(("appimage", "zsync"), APPIMAGE_FILES):
            options = next(options for options in downloads if options.get("artifact-ids") == f"${{{{ needs.build-appimage.outputs.{kind}_artifact_id }}}}")
            self.assertEqual(set(options), {"artifact-ids", "merge-multiple", "path"})
            self.assertEqual((options["merge-multiple"], options["path"]), ("true", f"leg-appimage/{kind}"))
            self.assertIn(f"needs.build-appimage.outputs.{kind}_sha256", job)
            paths.append(f"{options['path']}/{file_name}")
        subjects = job.split("subject-path: |\n", 1)[1].split("\n\n", 1)[0].split()
        # The files that are hashed are the files that are attested, by the same paths
        self.assertEqual(subjects, paths)
        for path in paths:
            self.assertIn(path, check_run)
        self.assertEqual(len(subjects), len(ARCHES) + len(APPIMAGE_FILES))

    def test_the_appimage_files_are_taken_from_the_folder_of_their_own_artifact_by_every_consumer(self) -> None:
        destinations = {"verify": "release-assets", "publish": "release-assets"}
        for name, destination in destinations.items():
            steps = steps_of(self.jobs[name])
            for kind, file_name in zip(("appimage", "zsync"), APPIMAGE_FILES):
                with self.subTest(job=name, file=file_name):
                    downloads = [step for step in steps if with_of(step).get("artifact-ids") == f"${{{{ needs.build-appimage.outputs.{kind}_artifact_id }}}}"]
                    self.assertEqual(len(downloads), 1)
                    options = with_of(downloads[0])
                    self.assertEqual(set(options), {"artifact-ids", "merge-multiple", "path"})
                    self.assertEqual((options["merge-multiple"], options["path"]), ("true", f"leg-appimage/{kind}"))
                    call = f"build/release/place-leg-file.sh leg-appimage/{kind} {file_name} {destination}"
                    placing = [step for step in steps if call in (line.strip() for line in run_of(step).splitlines())]
                    self.assertEqual(len(placing), 1)
                    self.assertGreater(steps.index(placing[0]), steps.index(downloads[0]))
        # publish checks the bytes it took against the hashes of the build job before anything reads them, and the verified upload of verify has none of them
        publish = self.jobs["publish"]
        self.assertLess(publish.index("place-leg-file.sh"), publish.index("sha256sum -c --strict -"))
        self.assertLess(publish.index("sha256sum -c --strict -"), publish.index("verify_attestation.py"))
        for name in APPIMAGE_FILES:
            self.assertIn(f"!release-assets/{name}", self.jobs["verify"])

    def test_the_appimage_job_builds_in_the_pinned_image_and_reports_only_its_own_outputs(self) -> None:
        job = self.jobs[APPIMAGE_JOB]
        self.assertEqual(needs_of(job), ["validate"])
        self.assertEqual(re.findall(r"(?m)^    runs-on: (.*)$", job), ["ubuntu-24.04"])
        self.assertEqual(permissions_of(job), {"contents": "read", "packages": "read"})
        self.assertIsNone(SECRETS.search(job))
        self.assertNotIn("environment:", job)
        self.assertEqual(outputs_of(job), APPIMAGE_OUTPUTS)
        for output in ("image_digest", "appimage_sha256", "zsync_sha256"):
            self.assertIn(f"      {output}: ${{{{ steps.hash.outputs.{output} }}}}", job)
        for kind in ("appimage", "zsync"):
            self.assertIn(f"      {kind}_artifact_id: ${{{{ steps.upload-{kind}.outputs.artifact-id }}}}", job)
        names = {kind: with_of(step)["name"] for kind in ("appimage", "zsync") for step in steps_of(job) if re.search(rf"^        id: upload-{kind}$", normalised(step), flags=re.MULTILINE)}
        self.assertEqual(names, {"appimage": "asset-appimage", "zsync": "asset-appimage-zsync"})
        steps = steps_of(job)
        pull = next(step for step in steps if "pull-pinned-image.sh" in run_of(step))
        self.assertEqual(run_of(pull).strip(), "build/release/pull-pinned-image.sh kinefin-appimage")
        self.assertIn("id: pull", normalised(pull))
        self.assertEqual(env_of(pull), {"GHCR_TOKEN": "${{ github.token }}", "GHCR_USER": "${{ github.actor }}"})
        build = step_index_of(steps, "build/appimage/build-appimage.sh")
        smoke = step_index_of(steps, "build/appimage/test-appimage.sh dist/Kinefin-x86_64.AppImage")
        self.assertLess(steps.index(pull), build)
        self.assertLess(build, smoke)
        self.assertEqual(env_of(steps[smoke]), {"KINEFIN_EXPECT_VERSION": "${{ needs.validate.outputs.version }}"})
        hash_run = run_of(step_named(job, "Hash"))
        self.assertIn('echo "image_digest=$IMAGE_DIGEST"', hash_run)
        self.assertEqual(env_of(step_named(job, "Hash")), {"IMAGE_DIGEST": "${{ steps.pull.outputs.digest }}"})
        # No other way to an image, and no step starts podman by itself
        self.assertEqual(GHCR_IMAGE.findall(job), [])
        for step in steps:
            self.assertNotIn("podman", run_of(step))

    def test_the_update_information_is_checked_on_the_real_appimage_before_it_is_hashed_with_the_tag_of_the_run(self) -> None:
        job = self.jobs[APPIMAGE_JOB]
        steps = steps_of(job)
        check = step_named(job, APPIMAGE_CHECK_STEP)
        self.assertEqual(steps.index(check), step_index_of(steps, "build/appimage/test-appimage.sh dist/Kinefin-x86_64.AppImage") + 1)
        self.assertLess(steps.index(check), steps.index(step_named(job, "Hash")))
        self.assertIsNone(condition_of(check))
        # The tag comes from the job, whose expression reads the ref only in a tag push: the step itself names no ref
        self.assertEqual(env_of(check), {})
        script = run_of(check)
        self.assertIn('python3 -I - "$KINEFIN_APPIMAGE_TAG" <<\'EOF\'', script)
        self.assertIn('sys.path.insert(0, "build/release")', script)
        self.assertIn("import verify_release_assets as audit", script)
        self.assertIn("audit.check_zsync(", script)
        self.assertIn("audit.check_update_info(appimage, sys.argv[1])", script)
        # The tag of the run, and the channel the build gets, for every kind of run: the check passes for the AppImage the run builds
        tag, channel = job_env_of(job)["KINEFIN_APPIMAGE_TAG"], job_env_of(job)["KINEFIN_APPIMAGE_CHANNEL"]
        runs = (
            ("push", "beta", "v1.2.3-rc.4", "1.2.3", "v1.2.3-rc.4", "v1.2.3-rc.4"),
            ("push", "stable", "v1.2.3", "1.2.3", "v1.2.3", "latest"),
            ("workflow_dispatch", "beta", "main", "1.2.3", "v1.2.3", "latest"),
            ("workflow_dispatch", "stable", "main", "1.2.3", "v1.2.3", "latest"),
        )
        for event, branch, ref, version, want_tag, want_channel in runs:
            with self.subTest(event=event, ref=ref):
                names = {"github__event_name": event, "github__ref_name": ref, "needs__validate__outputs__branch": branch, "needs__validate__outputs__version": version}
                self.assertEqual(workflow_expression(tag, **names), want_tag)
                self.assertEqual(workflow_expression(channel, **names), want_channel)
                done = run_update_check(script, want_tag, want_channel)
                self.assertEqual(done.returncode, 0, done.stderr)
        # A candidate that was built as latest, a release that follows a candidate, and a .zsync file of another file are all refused
        for tag_of_run, built_as, fields in (("v1.2.3-rc.4", "latest", {}), ("v1.2.3", "v1.2.3-rc.4", {}), ("v1.2.3", "latest", {"Length": "1"}), ("v1.2.3", "latest", {"SHA_1": "0" * 40})):
            with self.subTest(tag=tag_of_run, built_as=built_as, fields=fields):
                self.assertNotEqual(run_update_check(script, tag_of_run, built_as, **fields).returncode, 0)

    def test_the_appimage_follows_its_own_tag_for_a_candidate_and_latest_otherwise(self) -> None:
        expression = job_env_of(self.jobs[APPIMAGE_JOB])["KINEFIN_APPIMAGE_CHANNEL"]
        match = re.fullmatch(r"\$\{\{ (.*) \}\}", expression)
        self.assertIsNotNone(match, expression)
        python = match.group(1).replace("github.event_name", "event").replace("needs.validate.outputs.branch", "branch").replace("github.ref_name", "ref")
        python = python.replace("&&", " and ").replace("||", " or ")
        self.assertNotIn("github.", python)

        # The same model of a workflow expression as concurrency_group: an expression of this file, evaluated with no builtins

        def channel(event: str, branch: str, ref: str) -> str:
            return eval(python, {"__builtins__": {}}, {"event": event, "branch": branch, "ref": ref})

        self.assertEqual(channel("push", "beta", "v1.2.3-rc.4"), "v1.2.3-rc.4")
        self.assertEqual(channel("push", "stable", "v1.2.3"), "latest")
        # A manual run never publishes: its ref is a branch name, which the build script would refuse as a channel
        self.assertEqual(channel("workflow_dispatch", "beta", "main"), "latest")
        self.assertEqual(channel("workflow_dispatch", "stable", "main"), "latest")
        # Set for the whole job and for no step: the build script gets it from the environment and no shell sees the expression
        self.assertNotIn("KINEFIN_APPIMAGE_CHANNEL", "".join(env_of(step).get("KINEFIN_APPIMAGE_CHANNEL", "") for step in steps_of(self.jobs[APPIMAGE_JOB])))
        script = (ROOT / "build/appimage/build-appimage.sh").read_text(encoding="utf-8")
        self.assertIn("KINEFIN_APPIMAGE_CHANNEL must be latest or a tag vX.Y.Z-rc.N", script)

    def test_the_appimage_job_is_one_of_the_builds_the_approval_waits_for_and_a_manual_run_still_builds_it(self) -> None:
        self.assertIn(APPIMAGE_JOB, needs_of(self.jobs["sign-flatpak"]))
        # It needs validate alone, so a manual run (which stops before signing) builds and smoke-tests the AppImage too, and keeps its files as run artifacts
        self.assertEqual(needs_of(self.jobs[APPIMAGE_JOB]), ["validate"])
        self.assertIsNone(re.search(r"(?m)^    if: ", self.jobs[APPIMAGE_JOB]))
        for job in ("attest", "verify", "publish"):
            self.assertIn(APPIMAGE_JOB, needs_of(self.jobs[job]))

    def test_attest_covers_every_artifact_of_the_release_and_verify_checks_them_all(self) -> None:
        names = publish_release.artifact_names("v1.2.3")
        subjects = {posixpath.basename(path) for path in self.jobs["attest"].split("subject-path: |\n", 1)[1].split("\n\n", 1)[0].split()}
        self.assertEqual(subjects, set(names))
        for job in ("verify", "publish"):
            run = run_of(step_named(self.jobs[job], "Verify signed build attestation" if job == "verify" else "Verify signed release attestation before publication"))
            self.assertEqual(set(re.findall(r"release-assets/(\S+?)(?: \\|\n)", run)), set(names), job)
        # the provenance describes the same set, one --artifact per entry
        provenance = run_of(step_named(self.jobs["verify"], "Record build provenance and verify the checksums"))
        self.assertEqual(set(re.findall(r"--artifact release-assets/(\S+)", provenance)), set(names))

    def test_finish_flatpak_uploads_the_signed_bundles_and_the_site(self) -> None:
        job = self.jobs["finish-flatpak"]
        for arch in ARCHES:
            self.assertIn(f"name: asset-flatpak-{arch}\n          path: flatpak-finished/Kinefin-{arch}.flatpak", job)
        self.assertIn("name: flatpak-site\n          path: flatpak-finished/site.tar", job)
        for name in BUILD_JOBS:
            self.assertNotIn("asset-flatpak", self.jobs[name])

    def test_verify_takes_the_bundle_hashes_from_finish_and_needs_the_attestation(self) -> None:
        job = self.jobs["verify"]
        self.assertEqual(set(needs_of(job)), {*BUILD_JOBS, APPIMAGE_JOB, "finish-flatpak", "attest"})
        for arch in ARCHES:
            upper = arch.upper()
            self.assertIn(f"EXPECT_SHA256_{upper}: ${{{{ needs.finish-flatpak.outputs.flatpak_sha256_{arch} }}}}", job)
            self.assertIn(f"RELEASE_IMAGE_DIGEST_{upper}: ${{{{ needs.build-flatpak-{arch}.outputs.image_digest }}}}", job)

    def test_one_native_job_per_release_arch_in_the_build_and_one_leg_per_arch_in_the_bundle_check(self) -> None:
        lib = (RELEASE_DIR / "flatpak-lib.sh").read_text(encoding="utf-8")
        self.assertEqual(tuple(re.search(r'(?m)^release_arches="([^"]*)"$', lib).group(1).split()), ARCHES)
        pins = (RELEASE_DIR / "verify_runtime_pins.py").read_text(encoding="utf-8")
        self.assertEqual(tuple(re.findall(r'"([a-z0-9_]+)"', re.search(r"(?m)^ARCHES = \((.*)\)$", pins).group(1))), ARCHES)
        for arch in ARCHES:
            job = self.jobs[f"build-flatpak-{arch}"]
            with self.subTest(job=f"build-flatpak-{arch}"):
                self.assertEqual(re.findall(r"(?m)^    runs-on: (.*)$", job), [BUILD_RUNNERS[arch]])
                self.assertEqual(job_env_of(job)["KINEFIN_FLATPAK_ARCH"], arch)
        # the CI build of the same arch runs on the same runner as the release build
        ci_rows = matrix_rows(split_jobs(CI)["flatpak"])
        self.assertEqual({row["arch"]: row["runner"] for row in ci_rows}, BUILD_RUNNERS)
        job = self.jobs["check-bundle"]
        rows = matrix_rows(job)
        self.assertEqual([row["arch"] for row in rows], list(ARCHES))
        self.assertEqual({row["arch"]: row["runner"] for row in rows}, CHECK_BUNDLE_RUNNERS)
        self.assertIn("runs-on: ${{ matrix.runner }}", job)
        # a failed leg must not cancel the other one
        self.assertRegex(job, r"(?m)^      fail-fast: false$")
        self.assertEqual(job_env_of(job)["KINEFIN_FLATPAK_ARCH"], "${{ matrix.arch }}")

    def test_the_build_jobs_are_no_matrix(self) -> None:
        # A matrix job has one outputs map: a leg of one arch could write the pins of the other, and the last leg to finish would win
        for name in BUILD_JOBS:
            with self.subTest(job=name):
                self.assertNotRegex(self.jobs[name], r"(?m)^    strategy:")
                self.assertNotIn("matrix", self.jobs[name])

    def test_the_build_jobs_are_identical_apart_from_the_arch_and_the_runner(self) -> None:
        shapes = []
        for arch in ARCHES:
            job = self.jobs[f"build-flatpak-{arch}"]
            self.assertEqual(job.count(BUILD_RUNNERS[arch]), 1)
            shapes.append(job.replace(BUILD_RUNNERS[arch], "RUNNER").replace(arch, "ARCH"))
        self.assertNotIn("x86_64", shapes[1])
        self.assertNotIn("aarch64", shapes[0])
        self.assertEqual(shapes[0], shapes[1])

    def test_every_build_job_exports_only_its_own_outputs(self) -> None:
        for arch in ARCHES:
            name = f"build-flatpak-{arch}"
            job = self.jobs[name]
            with self.subTest(job=name):
                # no name of an arch in the keys: a job has outputs of its own, and the other arch's job is the only one that has those
                self.assertEqual(outputs_of(job), BUILD_OUTPUTS)
                for output in ("image_digest", "commits_sha256", "refs_sha256"):
                    self.assertIn(f"      {output}: ${{{{ steps.hash.outputs.{output} }}}}", job)
                for kind in ("commits", "refs"):
                    self.assertIn(f"      {kind}_artifact_id: ${{{{ steps.upload-{kind}.outputs.artifact-id }}}}", job)
                    # the id is that of the upload of the file of this arch
                    uploads = [step for step in steps_of(job) if re.search(rf"^        id: upload-{kind}$", normalised(step), flags=re.MULTILINE)]
                    self.assertEqual(len(uploads), 1)
                    self.assertEqual(with_of(uploads[0])["name"], f"flatpak-{kind}-{arch}")
                # the Hash step writes the names of its own outputs from the job environment, with no arch in them
                run = run_of(step_named(job, "Hash"))
                for output in ("image_digest", "commits_sha256", "refs_sha256"):
                    self.assertIn(f'echo "{output}=', run)
                self.assertIn("$KINEFIN_FLATPAK_ARCH", run)
                self.assertNotIn("x86_64", run)
                self.assertNotIn("aarch64", run)

    def test_the_files_of_a_build_job_are_downloaded_by_artifact_id_from_that_job_into_a_folder_of_its_arch(self) -> None:
        for name, kinds in LEG_CONSUMERS.items():
            job = self.jobs[name]
            steps = steps_of(job)
            for kind in kinds:
                folder, file_name, destination = LEG_FILES[kind]
                places = []
                for arch in ARCHES:
                    with self.subTest(job=name, kind=kind, arch=arch):
                        wanted = f"${{{{ needs.build-flatpak-{arch}.outputs.{kind}_artifact_id }}}}"
                        downloads = [step for step in steps if with_of(step).get("artifact-ids") == wanted]
                        self.assertEqual(len(downloads), 1)
                        options = with_of(downloads[0])
                        # no name next to the id, and a folder of the arch that no other download shares
                        self.assertEqual(set(options), {"artifact-ids", "merge-multiple", "path"})
                        self.assertEqual(options["merge-multiple"], "true")
                        self.assertEqual(options["path"], f"{folder}/{arch}")
                        call = f"build/release/place-leg-file.sh {folder}/{arch} {file_name.format(arch=arch)} {destination}"
                        placing = [step for step in steps if call in (line.strip() for line in run_of(step).splitlines())]
                        self.assertEqual(len(placing), 1)
                        self.assertGreater(steps.index(placing[0]), steps.index(downloads[0]))
                        places.append(placing[0])
                # the script that reads the destination folder runs after both files were placed
                reader = next(i for i, step in enumerate(steps) if re.search(rf"\b{re.escape(destination)}\b", run_of(step)) and "place-leg-file.sh" not in run_of(step))
                self.assertLess(max(steps.index(step) for step in places), reader)
        # nothing else of the release path downloads what a build job uploaded: not by name, not by a pattern, and not into a folder two arches share
        for name, job in self.jobs.items():
            for options in artifact_steps(job, "download"):
                with self.subTest(job=name, options=options):
                    self.assertNotRegex(options.get("name", ""), r"flatpak-(commits|refs)")
                    self.assertNotIn(options.get("path", ""), {destination for _, _, destination in LEG_FILES.values()})
                    if "artifact-ids" in options:
                        self.assertEqual(options.get("merge-multiple"), "true")

    def test_every_pin_comes_from_the_build_job_of_its_arch(self) -> None:
        pin = re.compile(r"^\s+[A-Z][A-Z0-9_]*_(X86_64|AARCH64): \$\{\{ needs\.build-flatpak-([a-z0-9_]+)\.outputs\.\w+ \}\}$", flags=re.MULTILINE)
        by_id = re.compile(r"^          artifact-ids: \$\{\{ needs\.build-flatpak-[a-z0-9_]+\.outputs\.\w+_artifact_id \}\}$", flags=re.MULTILINE)
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                for variable_arch, source_arch in pin.findall(job):
                    self.assertEqual(variable_arch.lower(), source_arch)
                # every read of a build job is a pin of its arch or a download by the id of its artifact (whose arch the test above checks): no other form reads one
                reads = re.findall(r"needs\.build-flatpak-[a-z0-9_]+\.outputs\.", job)
                self.assertEqual(len(reads), len(pin.findall(job)) + len(by_id.findall(job)))

    def test_check_bundle_installs_the_bundle_of_its_own_leg_with_the_pins_of_every_arch(self) -> None:
        job = self.jobs["check-bundle"]
        step = step_named(job, "Install the bundle as a user and check what was installed")
        env = env_of(step)
        for arch in ARCHES:
            upper = arch.upper()
            self.assertEqual(env[f"EXPECT_FLATPAK_SHA256_{upper}"], "${{ needs.finish-flatpak.outputs.flatpak_sha256_" + arch + " }}")
            self.assertEqual(env[f"EXPECT_REFS_SHA256_{upper}"], "${{ needs.build-flatpak-" + arch + ".outputs.refs_sha256 }}")
        self.assertIn('build/release/check-flatpak-bundle.sh "asset-flatpak/Kinefin-$KINEFIN_FLATPAK_ARCH.flatpak" flatpak-refs', run_of(step))

    def test_publish_passes_the_site_inputs_of_finish_flatpak(self) -> None:
        job = self.jobs["publish"]
        self.assertEqual(set(needs_of(job)), {"validate", "ci-gate", *BUILD_JOBS, APPIMAGE_JOB, "finish-flatpak", "check-bundle", "verify"})
        self.assertEqual(env_of(step_named(job, "Publish only after verifying every uploaded asset"))["RELEASE_IMAGE_DIGEST_APPIMAGE"], "${{ needs.build-appimage.outputs.image_digest }}")
        self.assertIn("name: flatpak-site\n          path: flatpak-site", job)
        env = env_of(step_named(job, "Publish only after verifying every uploaded asset"))
        self.assertEqual(env["SITE_TAR"], "${{ " + STABLE + " && 'flatpak-site/site.tar' || '' }}")
        self.assertEqual(env["EXPECT_SITE_SHA256"], "${{ " + STABLE + " && needs.finish-flatpak.outputs.site_sha256 || '' }}")
        self.assertEqual(env["SITE_BASE_SHA"], "${{ " + STABLE + " && needs.finish-flatpak.outputs.base_sha || '' }}")
        self.assertIn("GH_TOKEN: ${{ github.token }}", job)
        self.assertIn('python3 -I build/release/publish_release.py "$RELEASE_TAG" release-assets', job)
        self.assertGreaterEqual(int(re.search(r"timeout-minutes: (\d+)", job).group(1)), 25)

    def test_publish_variable_table_matches_the_script(self) -> None:
        source = (RELEASE_DIR / "publish_release.py").read_text(encoding="utf-8")
        for variable in sorted(PUBLISH_ENV - {"GH_TOKEN", "RELEASE_TAG"}):
            self.assertRegex(source, rf"[\"']{variable}[\"']", variable)

    def test_validate_refuses_a_tag_older_than_the_newest(self) -> None:
        job = self.jobs["validate"]
        self.assertIn('python3 -I build/release/verify_release.py "$RELEASE_TAG" --require-newest --outputs >> "$GITHUB_OUTPUT"', job)
        self.assertIn("fetch-depth: 0", job)
        self.assertIn("fetch-tags: true", job)

    def test_build_flatpak_builds_on_the_published_repository_and_exports_the_commits(self) -> None:
        for name in BUILD_JOBS:
            job = self.jobs[name]
            with self.subTest(job=name):
                self.assertIn('git ls-remote --heads "$url" gh-pages', job)
                self.assertIn('git clone --quiet --depth 1 --branch gh-pages "$url" dist/pages', job)
                self.assertIn('KINEFIN_FLATPAK_REPO="$PWD/dist/pages/repo" build/flatpak/build-flatpak.sh', job)
                self.assertLess(job.index("test-flatpak.sh"), job.index("export-flatpak-commits.sh dist/pages dist/flatpak-commits"))
                self.assertIn('test-flatpak.sh "dist/Kinefin-$KINEFIN_FLATPAK_ARCH.flatpak"', job)
                self.assertNotIn("sign-flatpak-repo.sh", job)

    def test_validate_outputs_the_version_and_the_flatpak_branch_the_verifier_prints(self) -> None:
        validate = self.jobs["validate"]
        self.assertEqual(outputs_of(validate), {"version", "branch"})
        self.assertIn("branch: ${{ steps.check.outputs.branch || steps.current.outputs.branch }}", validate)
        run = run_of(step_named(validate, "Check tag, CMake, AppStream and main ancestry"))
        # The verifier owns the grammar: the version is the CMake core (X.Y.Z, also for a candidate), not the tag without its v, and the branch is stable or beta
        self.assertIn('python3 -I build/release/verify_release.py "$RELEASE_TAG" --require-newest --outputs >> "$GITHUB_OUTPUT"', run)
        self.assertNotIn("RELEASE_TAG#v", run)
        self.assertNotIn("echo \"version=", run)

    def test_every_job_that_runs_a_release_script_takes_the_branch_from_validate(self) -> None:
        # place-leg-file.sh moves a file and knows no branch: the jobs that only call it (the AppImage consumers) have no use for one
        running = {name for name, job in self.jobs.items() if any(script in SHELL_SCRIPTS - {"place-leg-file.sh"} or (script == "place-leg-file.sh" and name in BRANCH_JOBS) for script, *_ in calls_in(job))}
        self.assertEqual(running | set(BUILD_JOBS), set(BRANCH_JOBS))
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                if name in BRANCH_JOBS:
                    self.assertIn("validate", needs_of(job))
                    wanted = {"KINEFIN_FLATPAK_BRANCH": "${{ needs.validate.outputs.branch }}"}
                    if name in BUILD_JOBS:
                        wanted["KINEFIN_FLATPAK_ARCH"] = name.removeprefix("build-flatpak-")
                    elif name == "check-bundle":
                        wanted["KINEFIN_FLATPAK_ARCH"] = "${{ matrix.arch }}"
                    self.assertEqual(job_env_of(job), wanted)
                else:
                    self.assertNotIn("KINEFIN_FLATPAK_BRANCH", job)
        # a step of the job could override it, which would split the jobs of a run over two branches
        for name in BRANCH_JOBS:
            for step in steps_of(self.jobs[name]):
                self.assertNotIn("KINEFIN_FLATPAK_BRANCH", env_of(step), name)
                self.assertNotIn("KINEFIN_FLATPAK_ARCH", env_of(step), name)

    def test_a_candidate_is_built_on_an_empty_folder_and_never_reads_gh_pages(self) -> None:
        for name in BUILD_JOBS:
            with self.subTest(job=name):
                fetch = run_of(step_named(self.jobs[name], "Fetch the published repository"))
                beta = fetch.index('[ "$KINEFIN_FLATPAK_BRANCH" = beta ]')
                self.assertLess(beta, fetch.index("git ls-remote"))
                self.assertLess(beta, fetch.index("git clone"))
                candidate = fetch[beta:fetch.index("else")]
                self.assertIn("mkdir dist/pages", candidate)
                self.assertNotIn("git", candidate)
                # the build gets the folder either way, and the branch through the job environment
                self.assertIn('KINEFIN_FLATPAK_REPO="$PWD/dist/pages/repo" build/flatpak/build-flatpak.sh', self.jobs[name])

    def test_only_a_release_has_a_site_archive_to_upload_download_and_publish(self) -> None:
        uploads = [step for step in steps_of(self.jobs["finish-flatpak"]) if with_of(step).get("name") == "flatpak-site"]
        self.assertEqual([condition_of(step) for step in uploads], [STABLE])
        downloads = [step for step in steps_of(self.jobs["publish"]) if with_of(step).get("name") == "flatpak-site"]
        self.assertEqual([condition_of(step) for step in downloads], [STABLE])
        # the bundle and its assets are for every run
        for name, job in (("finish-flatpak", "asset-flatpak-x86_64"), ("finish-flatpak", "asset-flatpak-aarch64"), ("publish", "release-assets")):
            for step in steps_of(self.jobs[name]):
                if with_of(step).get("name") == job:
                    self.assertIsNone(condition_of(step), job)
        # a candidate's job gets no site input at all: each is empty unless the run is a release
        env = env_of(step_named(self.jobs["publish"], "Publish only after verifying every uploaded asset"))
        for variable in ("SITE_TAR", "EXPECT_SITE_SHA256", "SITE_BASE_SHA"):
            with self.subTest(variable=variable):
                self.assertTrue(env[variable].startswith("${{ " + STABLE + " && "), env[variable])
                self.assertTrue(env[variable].endswith(" || '' }}"), env[variable])

    def test_untrusted_context_never_reaches_a_shell(self) -> None:
        for name, job in self.jobs.items():
            for step in steps_of(job):
                with self.subTest(job=name):
                    self.assertNotIn("${{", run_of(step), f"{name}: an expression inside a run script")

    def test_run_blocks_are_seen_when_run_is_the_first_key_of_a_step(self) -> None:
        self.assertEqual(run_of("run: echo ${{ github.ref_name }}\n"), "echo ${{ github.ref_name }}")
        self.assertEqual(run_of("run: |\n          echo ${{ github.ref_name }}\n          echo two\n"), "          echo ${{ github.ref_name }}\n          echo two\n")
        self.assertEqual(run_of("name: x\n        run: echo ${{ github.ref_name }}\n"), "echo ${{ github.ref_name }}")
        self.assertEqual(run_of("uses: actions/checkout@abc\n"), "")
        self.assertEqual(env_of("env:\n          A: b\n        run: echo\n"), {"A": "b"})

    def test_the_ci_repo_update_job_runs_the_release_simulation_with_sh(self) -> None:
        job = split_jobs(CI)["repo-update"]
        runs = [line.strip() for step in steps_of(job) for line in run_of(step).splitlines()]
        self.assertIn("/bin/sh build/release/simulate.sh", runs)
        self.assertNotIn("build/release/simulate.sh", runs)


def source_lib(snippet: str, branch: str | None, directory: str = "/nonexistent", extra: dict[str, str] | None = None) -> subprocess.CompletedProcess[str]:
    """Runs a snippet of shell after sourcing flatpak-lib.sh, the way the release scripts do (set -eu, $me and $tmp set first); branch None leaves KINEFIN_FLATPAK_BRANCH unset."""
    environment = {"PATH": os.environ["PATH"], "LC_ALL": "C", **(extra or {})}
    if branch is not None:
        environment["KINEFIN_FLATPAK_BRANCH"] = branch
    script = f'set -eu; me=test; tmp={directory}; . "{RELEASE_DIR}/flatpak-lib.sh"; {snippet}'
    return subprocess.run(["sh", "-c", script], env=environment, capture_output=True, text=True, check=False)


class FlatpakBranchTest(unittest.TestCase):
    """flatpak-lib.sh derives the app refs of a run from KINEFIN_FLATPAK_BRANCH and the release arches, so a run of one branch refuses the ref of the other and an arch's refs file cannot carry another arch's ref."""

    APP = "app/io.github.the_beper.Kinefin/"

    def ref(self, arch: str, branch: str) -> str:
        return f"{self.APP}{arch}/{branch}"

    def test_the_refs_follow_the_branch_and_stable_is_the_default(self) -> None:
        for branch, wanted in ((None, "stable"), ("stable", "stable"), ("beta", "beta")):
            with self.subTest(branch=branch):
                result = source_lib('printf "%s\\n%s\\n%s\\n%s\\n" "$branch" "$(app_ref_of x86_64)" "$(app_ref_of aarch64)" "$app_ref_re"', branch)
                self.assertEqual(result.returncode, 0, result.stderr)
                found, x86, arm, pattern = result.stdout.splitlines()
                self.assertEqual((found, x86, arm), (wanted, self.ref("x86_64", wanted), self.ref("aarch64", wanted)))
                other = "beta" if wanted == "stable" else "stable"
                for arch in ARCHES:
                    # the pattern of the refs for grep -E matches the refs of each arch of that branch only
                    self.assertRegex(self.ref(arch, wanted), pattern)
                    self.assertIsNone(re.fullmatch(pattern, self.ref(arch, other)))
                    self.assertIsNone(re.fullmatch(pattern, self.ref(arch, wanted).replace(".", "x")))
                self.assertIsNone(re.fullmatch(pattern, self.ref("arm64", wanted)))

    def test_any_other_value_is_refused_and_so_is_an_empty_one(self) -> None:
        for branch in ("", "nightly", "Stable", "beta ", "stable/beta", "../stable"):
            with self.subTest(branch=branch):
                result = source_lib("echo reached", branch)
                self.assertEqual(result.returncode, 2)
                self.assertNotIn("reached", result.stdout)
                self.assertIn("KINEFIN_FLATPAK_BRANCH must be stable or beta", result.stderr)

    def test_the_arch_of_a_job_is_one_of_the_release_arches_and_never_defaulted(self) -> None:
        for arch, accepted in (("x86_64", True), ("aarch64", True), (None, False), ("", False), ("arm64", False), ("x86_64 aarch64", False), ("X86_64", False)):
            with self.subTest(arch=arch):
                result = source_lib('release_arch; printf "%s %s\\n" "$arch" "$app_ref"', "stable", extra={} if arch is None else {"KINEFIN_FLATPAK_ARCH": arch})
                if accepted:
                    self.assertEqual((result.returncode, result.stdout), (0, f"{arch} {self.ref(arch, 'stable')}\n"), result.stderr)
                else:
                    self.assertEqual(result.returncode, 2)
                    self.assertIn("KINEFIN_FLATPAK_ARCH", result.stderr)

    def test_the_smoke_test_refuses_an_empty_or_unknown_branch_before_it_starts_anything(self) -> None:
        script = ROOT / "build/flatpak/test-flatpak.sh"
        self.assertIn("${KINEFIN_FLATPAK_BRANCH-stable}", script.read_text(encoding="utf-8"))
        with tempfile.TemporaryDirectory() as directory:
            # A podman that always fails: a branch that passes the check stops at the rootless test, never at a container
            fake = Path(directory, "podman")
            fake.write_text("#!/bin/sh\nexit 1\n", encoding="ascii")
            fake.chmod(0o755)
            for branch, refused in (("", True), ("nightly", True), ("Stable", True), ("stable", False), ("beta", False)):
                with self.subTest(branch=branch):
                    environment = {"PATH": directory + os.pathsep + os.environ["PATH"], "LC_ALL": "C", "KINEFIN_FLATPAK_BRANCH": branch}
                    result = subprocess.run(["sh", str(script), "bundle.flatpak"], env=environment, capture_output=True, text=True, check=False, timeout=60)
                    self.assertNotEqual(result.returncode, 0)
                    if refused:
                        self.assertIn(f"KINEFIN_FLATPAK_BRANCH must be stable or beta, not '{branch}'", result.stderr)
                    else:
                        self.assertNotIn("must be stable or beta", result.stderr)

    def refs_dir(self, directory: str, branch: str = "stable", bases: tuple[str, str] = ("-", "-"), refs: tuple[str | None, str | None] | None = None,
                 lines: tuple[tuple[str, ...], tuple[str, ...]] | None = None) -> dict[str, str]:
        """Writes refs-<arch>.txt for each arch (None: the file is left out) and returns the pins of them as the environment the scripts get."""
        folder = Path(directory, "refs")
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir()
        wanted = refs or (self.ref("x86_64", branch), self.ref("aarch64", branch))
        environment = {}
        for arch, base, ref, extra in zip(ARCHES, bases, wanted, lines or ((), ())):
            if ref is None:
                continue
            body = [f"base\t{base}", f"{ref}\t{'a' * 64}\t-", *extra]
            path = folder / f"refs-{arch}.txt"
            path.write_text("\n".join(body) + "\n", encoding="utf-8")
            environment[f"EXPECT_REFS_SHA256_{arch.upper()}"] = hashlib.sha256(path.read_bytes()).hexdigest()
        return environment

    def read_refs_dir(self, directory: str, branch: str, environment: dict[str, str]) -> subprocess.CompletedProcess[str]:
        return source_lib(f'read_refs_dir "{directory}/refs"; echo "$base"; cat "$tmp/ref.names"; cat "$refs"', branch, directory, environment)

    def test_the_refs_of_the_builds_must_be_of_the_branch_of_the_run(self) -> None:
        base = "b" * 40
        with tempfile.TemporaryDirectory() as directory:
            for branch, ref_branch, base_line, accepted in (
                ("stable", "stable", "-", True), ("stable", "stable", base, True), ("stable", "beta", "-", False),
                ("beta", "beta", "-", True), ("beta", "stable", "-", False),
                # a candidate is built on no published repository
                ("beta", "beta", base, False),
            ):
                with self.subTest(branch=branch, ref=ref_branch, base=base_line):
                    environment = self.refs_dir(directory, ref_branch, (base_line, base_line))
                    result = self.read_refs_dir(directory, branch, environment)
                    if accepted:
                        self.assertEqual(result.returncode, 0, result.stderr)
                        lines = result.stdout.splitlines()
                        self.assertEqual(lines[0], base_line)
                        self.assertEqual(lines[1:3], [self.ref(arch, ref_branch) for arch in ARCHES])
                        # the merged file has one base line and the ref line of each arch
                        self.assertEqual(lines[3], f"base\t{base_line}")
                        self.assertEqual([line.split("\t")[0] for line in lines[4:]], [self.ref(arch, ref_branch) for arch in ARCHES])
                    else:
                        self.assertEqual(result.returncode, 2)
                        self.assertRegex(result.stderr, "bad ref|has a base")

    def test_the_builds_of_the_arches_must_agree_on_the_base_and_every_arch_must_be_there(self) -> None:
        one, two = "1" * 40, "2" * 40
        with tempfile.TemporaryDirectory() as directory:
            result = self.read_refs_dir(directory, "stable", self.refs_dir(directory, bases=(one, two)))
            self.assertEqual(result.returncode, 3, result.stderr)
            self.assertIn("stale base", result.stderr)
            # a build of gh-pages that was empty for one arch and not for the other is stale too
            result = self.read_refs_dir(directory, "stable", self.refs_dir(directory, bases=(one, "-")))
            self.assertEqual(result.returncode, 3, result.stderr)
            for missing in range(2):
                with self.subTest(missing=ARCHES[missing]):
                    wanted = [self.ref(arch, "stable") for arch in ARCHES]
                    wanted[missing] = None
                    result = self.read_refs_dir(directory, "stable", self.refs_dir(directory, refs=tuple(wanted)))
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertIn(f"refs-{ARCHES[missing]}.txt", result.stderr)

    def test_a_refs_file_cannot_carry_the_ref_of_another_arch_or_a_second_ref(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            # the aarch64 build reports the x86_64 ref, and the x86_64 build the aarch64 one
            swapped = (self.ref("aarch64", "stable"), self.ref("x86_64", "stable"))
            result = self.read_refs_dir(directory, "stable", self.refs_dir(directory, refs=swapped))
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn("bad ref", result.stderr)
            # the same ref in both files
            twice = (self.ref("x86_64", "stable"), self.ref("x86_64", "stable"))
            result = self.read_refs_dir(directory, "stable", self.refs_dir(directory, refs=twice))
            self.assertEqual(result.returncode, 2, result.stderr)
            # a second ref in one file, though it is the other arch's
            extra = ((f"{self.ref('aarch64', 'stable')}\t{'b' * 64}\t-",), ())
            result = self.read_refs_dir(directory, "stable", self.refs_dir(directory, lines=extra))
            self.assertEqual(result.returncode, 2, result.stderr)
            # something else in the folder
            environment = self.refs_dir(directory)
            Path(directory, "refs", "notes.txt").write_text("x\n", encoding="utf-8")
            result = self.read_refs_dir(directory, "stable", environment)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn("other entries", result.stderr)

    def test_each_refs_file_is_pinned_on_its_own(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            environment = self.refs_dir(directory)
            self.assertEqual(self.read_refs_dir(directory, "stable", environment).returncode, 0)
            for arch in ARCHES:
                key = f"EXPECT_REFS_SHA256_{arch.upper()}"
                other = "AARCH64" if arch == "x86_64" else "X86_64"
                for what, changed in (("a wrong hash", {**environment, key: "0" * 64}), ("the hash of the other arch", {**environment, key: environment[f"EXPECT_REFS_SHA256_{other}"]})):
                    with self.subTest(arch=arch, what=what):
                        result = self.read_refs_dir(directory, "stable", changed)
                        self.assertEqual(result.returncode, 1, result.stderr)
                        self.assertIn(f"refs-{arch}.txt is not the one the earlier job produced", result.stderr)
                for what, value in (("no pin", None), ("an empty pin", ""), ("a short pin", "abc")):
                    with self.subTest(arch=arch, what=what):
                        changed = {k: v for k, v in environment.items() if k != key}
                        if value is not None:
                            changed[key] = value
                        result = self.read_refs_dir(directory, "stable", changed)
                        self.assertEqual(result.returncode, 2, result.stderr)
                        self.assertIn(key, result.stderr)

    def read_signlist(self, directory: str, branch: str, *refs: str) -> subprocess.CompletedProcess[str]:
        path = Path(directory, "sign-list.txt")
        path.write_text("".join(f"{ref}\t{'c' * 64}\n" for ref in refs), encoding="utf-8")
        return source_lib(f'read_signlist "{path}"; cat "$tmp/sign.refs"', branch, directory)

    def test_the_sign_list_may_name_the_refs_of_the_branch_and_nothing_of_the_other(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            for branch, other in (("stable", "beta"), ("beta", "stable")):
                for arch in ARCHES:
                    with self.subTest(branch=branch, arch=arch):
                        result = self.read_signlist(directory, branch, self.ref(arch, branch))
                        self.assertEqual((result.returncode, result.stdout), (0, self.ref(arch, branch) + "\n"), result.stderr)
                    with self.subTest(branch=branch, ref=other, arch=arch):
                        result = self.read_signlist(directory, branch, self.ref(arch, other))
                        self.assertEqual(result.returncode, 2)
                        self.assertIn("sign list: bad ref", result.stderr)

    def test_a_release_may_sign_the_appstream_refs_of_every_arch_and_a_candidate_signs_its_app_refs_alone(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            for branch, appstream_refused in (("stable", False), ("beta", True)):
                apps = tuple(self.ref(arch, branch) for arch in ARCHES)
                for appstream in (("appstream/x86_64",), ("appstream2/aarch64",), ("appstream/aarch64", "appstream2/x86_64"),
                                  ("appstream/aarch64", "appstream/x86_64", "appstream2/aarch64", "appstream2/x86_64")):
                    with self.subTest(branch=branch, appstream=appstream):
                        result = self.read_signlist(directory, branch, *apps, *appstream)
                        if appstream_refused:
                            self.assertEqual(result.returncode, 2)
                            self.assertIn(f"sign list: bad ref '{appstream[0]}'", result.stderr)
                        else:
                            self.assertEqual((result.returncode, result.stdout), (0, "\n".join((*apps, *appstream)) + "\n"), result.stderr)
                # a pattern of the appstream refs that is not the exact name stays refused on either branch
                for ref in ("appstream3/x86_64", "appstream/arm64", "appstream/x86_64/extra", "xappstream/x86_64", "appstream/i386"):
                    with self.subTest(branch=branch, ref=ref):
                        result = self.read_signlist(directory, branch, *apps, ref)
                        self.assertEqual(result.returncode, 2)
                        self.assertIn(f"sign list: bad ref '{ref}'", result.stderr)

    def test_no_script_names_a_ref_of_an_arch_and_a_branch_by_itself(self) -> None:
        for script in ("flatpak-lib.sh", "export-flatpak-commits.sh", "prepare-flatpak-repo.sh", "sign-flatpak-repo.sh",
                       "finish-flatpak-repo.sh", "check-flatpak-bundle.sh"):
            with self.subTest(script=script):
                text = without_comments((RELEASE_DIR / script).read_text(encoding="utf-8"))
                self.assertNotRegex(text, r"(x86_64|aarch64)/(stable|beta)")
        build = (ROOT / "build/flatpak/build-flatpak.sh").read_text(encoding="utf-8")
        self.assertIn('--default-branch="$branch"', build)
        self.assertIn('"$id" "$branch"', build)
        self.assertIn("-e KINEFIN_FLATPAK_BRANCH", build)
        self.assertNotRegex(without_comments(build), r"--default-branch=stable|\"\$id\" stable")
        finish = (RELEASE_DIR / "finish-flatpak-repo.sh").read_text(encoding="utf-8")
        self.assertIn('"$app_id" "$branch" >', finish)
        # the site archive is made for the stable branch only
        self.assertRegex(finish, r'if \[ "\$branch" = stable \]; then\n    tar [^\n]*site\.tar')


if __name__ == "__main__":
    unittest.main()
