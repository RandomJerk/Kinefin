# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contract tests for who holds which secret and permission in the release workflow, and for how it calls the release scripts."""

from __future__ import annotations

import os
from pathlib import Path
import posixpath
import re
import shlex
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
CI = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
RELEASE_DIR = ROOT / "build/release"
JOBS = ["validate", "ci-gate", "build-flatpak", "prepare-flatpak", "check-flatpak", "sign-flatpak",
        "finish-flatpak", "check-bundle", "attest-flatpak", "verify", "publish"]

SECRETS = re.compile(r"\bsecrets\b")
# Every way the workflow token (or the one of the environment) can be named; GHCR_TOKEN is what build-flatpak calls it for podman
TOKENS = re.compile(r"\bGH_TOKEN\b|\bGITHUB_TOKEN\b|\bgithub\.token\b|\bgithub\[\s*['\"]token['\"]\s*\]")
GH_TOKEN_JOBS = ("ci-gate", "prepare-flatpak", "sign-flatpak", "verify", "publish")
# The jobs that run a release script or the Flatpak build: each takes the Flatpak branch of the run from validate
BRANCH_JOBS = ("build-flatpak", "prepare-flatpak", "check-flatpak", "sign-flatpak", "finish-flatpak", "check-bundle")
STABLE = "needs.validate.outputs.branch == 'stable'"
FLATHUB_CONDITION = "github.event_name == 'push' && steps.check.outputs.branch == 'stable'"

# The jobs and the output each EXPECT_* variable of the scripts comes from: a pin read from the wrong job is a pin that does not pin
EXPECT_SOURCES = {
    "EXPECT_COMMITS_SHA256": "needs.build-flatpak.outputs.commits_sha256",
    "EXPECT_REFS_SHA256": "needs.build-flatpak.outputs.refs_sha256",
    "EXPECT_PREPARED_SHA256": "needs.prepare-flatpak.outputs.prepared_sha256",
    "EXPECT_SIGNLIST_SHA256": "needs.prepare-flatpak.outputs.signlist_sha256",
    "EXPECT_HEADS_SHA256": "needs.prepare-flatpak.outputs.heads_sha256",
    "EXPECT_BASE_SHA": "needs.prepare-flatpak.outputs.base_sha",
    "EXPECT_CHECKED_SHA256": "needs.check-flatpak.outputs.checked_sha256",
    "EXPECT_SIGNED_SHA256": "needs.sign-flatpak.outputs.signed_sha256",
    "EXPECT_FLATPAK_SHA256": "needs.finish-flatpak.outputs.flatpak_sha256",
}

# Every call of a release script in the workflow: (job, script, mode). The variables and the arguments come from the usage() of the script
SCRIPT_CALLS = [
    ("build-flatpak", "export-flatpak-commits.sh", None),
    ("prepare-flatpak", "prepare-flatpak-repo.sh", None),
    ("check-flatpak", "sign-flatpak-repo.sh", "--check"),
    ("sign-flatpak", "sign-flatpak-repo.sh", "--unpack"),
    ("sign-flatpak", "sign-flatpak-repo.sh", "--sign"),
    ("sign-flatpak", "sign-flatpak-repo.sh", "--cleanup"),
    ("finish-flatpak", "finish-flatpak-repo.sh", None),
    ("check-bundle", "check-flatpak-bundle.sh", None),
    ("publish", "publish_release.py", None),
]
SHELL_SCRIPTS = {script for _, script, _ in SCRIPT_CALLS if script.endswith(".sh")}
# publish_release.py has no usage() text: its arguments are those of its argparse parser and its variables are read in main() and site_step(); GH_TOKEN is read by gh, RELEASE_TAG by the shell for the first argument
PUBLISH_ARGS = ["<tag>", "<release-assets>"]
PUBLISH_ENV = {"GH_TOKEN", "RELEASE_TAG", "RELEASE_COMMIT", "RELEASE_IMAGE_DIGEST", "SITE_TAR", "EXPECT_SITE_SHA256", "SITE_BASE_SHA", "SITE_URL"}

# What each job uploads and downloads, by artifact name; "id:" is a download by artifact id, whose expression follows
ARTIFACTS = {
    "validate": (["flathub-manifest"], []),
    "ci-gate": ([], []),
    "build-flatpak": (["flatpak-commits", "flatpak-refs"], []),
    "prepare-flatpak": (["flatpak-prepared"], ["flatpak-commits"]),
    "check-flatpak": (["flatpak-checked"], ["flatpak-prepared", "flatpak-refs"]),
    "sign-flatpak": (["flatpak-signed"], ["flatpak-refs", "id:needs.check-flatpak.outputs.artifact_id"]),
    "finish-flatpak": (["asset-flatpak", "flatpak-site"], ["flatpak-prepared", "flatpak-refs", "flatpak-signed"]),
    "check-bundle": ([], ["asset-flatpak", "flatpak-refs"]),
    "attest-flatpak": ([], ["asset-flatpak"]),
    "verify": (["release-assets"], ["asset-flatpak"]),
    "publish": ([], ["flatpak-site", "release-assets"]),
}


def without_comments(text: str) -> str:
    return "\n".join(line for line in text.splitlines() if not line.lstrip().startswith("#"))


def split_jobs(workflow: str) -> dict[str, str]:
    """The text of each job of the jobs: section, comments removed, keyed by job id."""
    section = without_comments(workflow.split("\njobs:\n", 1)[1])
    parts = re.split(r"^  ([a-z][a-z-]*):\n", section, flags=re.MULTILINE)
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
        else:
            names.append(options["name"])
    return sorted(names)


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
        self.assertRegex(header, r"(?m)^# verify +the attestation, PROVENANCE\.json and the exact SHA256SUMS$")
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
                if name == "build-flatpak":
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
        for name in ("validate", "ci-gate", "build-flatpak", "prepare-flatpak", "check-flatpak"):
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
        reached_before_signing = {"validate", "ci-gate", "build-flatpak", "prepare-flatpak", "check-flatpak"}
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
        for name in ("validate", "ci-gate", "build-flatpak", "prepare-flatpak", "check-flatpak"):
            for step in steps_of(self.jobs[name]):
                with self.subTest(job=name, step=step.splitlines()[0]):
                    if "ref_name" in step or "RELEASE_TAG" in step:
                        self.assertTrue(condition_of(step).startswith(push), condition_of(step))

    def test_sign_flatpak_takes_the_checked_repository_by_id_and_cleans_up_always(self) -> None:
        job = self.jobs["sign-flatpak"]
        downloads = artifact_steps(job, "download")
        by_id = [options for options in downloads if "artifact-ids" in options]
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

    def test_only_attest_flatpak_may_attest(self) -> None:
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                permissions = permissions_of(job)
                if name == "attest-flatpak":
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
        self.assertEqual(permissions_of(self.jobs["build-flatpak"]), {"contents": "read", "packages": "read"})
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
        self.assertIn("flatpak_sha256: ${{ steps.finish.outputs.flatpak_sha256 }}", job)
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
        self.assertEqual(set(needs_of(job)), {"validate", "build-flatpak", "finish-flatpak"})
        self.assertEqual(job.count("check-flatpak-bundle.sh"), 1)
        # nothing reads what it produces
        for name, other in self.jobs.items():
            self.assertNotIn("needs.check-bundle.", other, name)
        for name in ("attest-flatpak", "publish"):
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
                        self.assertTrue(variable in env or variable in workflow_env, f"{variable} is read by {script} {mode or ''} and not in the env of its step")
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
        self.assertEqual(calls_in(self.jobs["sign-flatpak"])[0][2][0], "flatpak-checked/checked-repo.tar")

    def test_every_output_that_is_read_is_declared_by_a_job_the_reader_needs(self) -> None:
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                for source in set(re.findall(r"\bneeds\.([a-z-]+)\.", job)):
                    self.assertIn(source, needs_of(job))
                for source, output in set(re.findall(r"\bneeds\.([a-z-]+)\.outputs\.(\w+)", job)):
                    self.assertIn(output, outputs_of(self.jobs[source]))

    def test_attest_flatpak_checks_the_hash_before_attesting_the_downloaded_bundle(self) -> None:
        job = self.jobs["attest-flatpak"]
        self.assertEqual(set(needs_of(job)), {"finish-flatpak", "check-bundle"})
        self.assertNotIn("actions/checkout@", job)
        self.assertNotIn("build/", job)
        self.assertEqual(artifact_names(job, "download"), ["asset-flatpak"])
        self.assertIn("EXPECT_SHA256_FLATPAK: ${{ needs.finish-flatpak.outputs.flatpak_sha256 }}", job)
        check = job.index('sha256sum -c -')
        self.assertLess(job.index("actions/download-artifact@"), check)
        self.assertLess(check, job.index("actions/attest@"))
        self.assertIn("subject-path: asset-flatpak/Kinefin-x86_64.flatpak", job)
        self.assertIn("asset-flatpak/Kinefin-x86_64.flatpak", job[check - 100:check + 100])

    def test_finish_flatpak_uploads_the_signed_bundle_and_the_site(self) -> None:
        job = self.jobs["finish-flatpak"]
        self.assertIn("name: asset-flatpak\n          path: flatpak-finished/Kinefin-x86_64.flatpak", job)
        self.assertIn("name: flatpak-site\n          path: flatpak-finished/site.tar", job)
        self.assertNotIn("asset-flatpak", self.jobs["build-flatpak"])

    def test_verify_takes_the_bundle_hash_from_finish_and_needs_the_attestation(self) -> None:
        job = self.jobs["verify"]
        self.assertEqual(set(needs_of(job)), {"build-flatpak", "finish-flatpak", "attest-flatpak"})
        self.assertIn("EXPECT_SHA256_FLATPAK: ${{ needs.finish-flatpak.outputs.flatpak_sha256 }}", job)
        self.assertIn("RELEASE_IMAGE_DIGEST: ${{ needs.build-flatpak.outputs.image_digest }}", job)

    def test_publish_passes_the_site_inputs_of_finish_flatpak(self) -> None:
        job = self.jobs["publish"]
        self.assertEqual(set(needs_of(job)), {"validate", "ci-gate", "build-flatpak", "finish-flatpak", "check-bundle", "verify"})
        self.assertIn("name: flatpak-site\n          path: flatpak-site", job)
        env = env_of(step_named(job, "Publish only after verifying both uploaded assets"))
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
        job = self.jobs["build-flatpak"]
        self.assertIn('git ls-remote --heads "$url" gh-pages', job)
        self.assertIn('git clone --quiet --depth 1 --branch gh-pages "$url" dist/pages', job)
        self.assertIn('KINEFIN_FLATPAK_REPO="$PWD/dist/pages/repo" build/flatpak/build-flatpak.sh', job)
        self.assertLess(job.index("test-flatpak.sh"), job.index("export-flatpak-commits.sh dist/pages dist/flatpak-commits"))
        for output in ("image_digest", "commits_sha256", "refs_sha256"):
            self.assertIn(f"      {output}: ${{{{ steps.", job)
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
        running = {name for name, job in self.jobs.items() if any(script in SHELL_SCRIPTS for script, *_ in calls_in(job))}
        self.assertEqual(running | {"build-flatpak"}, set(BRANCH_JOBS))
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                if name in BRANCH_JOBS:
                    self.assertIn("validate", needs_of(job))
                    self.assertEqual(job_env_of(job), {"KINEFIN_FLATPAK_BRANCH": "${{ needs.validate.outputs.branch }}"})
                else:
                    self.assertNotIn("KINEFIN_FLATPAK_BRANCH", job)
        # a step of the job could override it, which would split the jobs of a run over two branches
        for name in BRANCH_JOBS:
            for step in steps_of(self.jobs[name]):
                self.assertNotIn("KINEFIN_FLATPAK_BRANCH", env_of(step), name)

    def test_the_flathub_steps_run_only_for_a_release(self) -> None:
        validate = self.jobs["validate"]
        for name in ("Prepare commit-pinned Flathub manifest", "Verify generated Flathub sources", "Verify generated Flathub permissions"):
            with self.subTest(step=name):
                self.assertEqual(condition_of(step_named(validate, name)), FLATHUB_CONDITION)
        manifest = [step for step in steps_of(validate) if with_of(step).get("name") == "flathub-manifest"]
        self.assertEqual([condition_of(step) for step in manifest], [FLATHUB_CONDITION])
        # The tag checks and the version of the sources run for every kind of run
        self.assertEqual(condition_of(step_named(validate, "Check tag, CMake, AppStream and main ancestry")), "github.event_name == 'push'")

    def test_a_candidate_is_built_on_an_empty_folder_and_never_reads_gh_pages(self) -> None:
        fetch = run_of(step_named(self.jobs["build-flatpak"], "Fetch the published repository"))
        beta = fetch.index('[ "$KINEFIN_FLATPAK_BRANCH" = beta ]')
        self.assertLess(beta, fetch.index("git ls-remote"))
        self.assertLess(beta, fetch.index("git clone"))
        candidate = fetch[beta:fetch.index("else")]
        self.assertIn("mkdir dist/pages", candidate)
        self.assertNotIn("git", candidate)
        # the build gets the folder either way, and the branch through the job environment
        self.assertIn('KINEFIN_FLATPAK_REPO="$PWD/dist/pages/repo" build/flatpak/build-flatpak.sh', self.jobs["build-flatpak"])

    def test_only_a_release_has_a_site_archive_to_upload_download_and_publish(self) -> None:
        uploads = [step for step in steps_of(self.jobs["finish-flatpak"]) if with_of(step).get("name") == "flatpak-site"]
        self.assertEqual([condition_of(step) for step in uploads], [STABLE])
        downloads = [step for step in steps_of(self.jobs["publish"]) if with_of(step).get("name") == "flatpak-site"]
        self.assertEqual([condition_of(step) for step in downloads], [STABLE])
        # the bundle and its assets are for every run
        for name, job in (("finish-flatpak", "asset-flatpak"), ("publish", "release-assets")):
            for step in steps_of(self.jobs[name]):
                if with_of(step).get("name") == job:
                    self.assertIsNone(condition_of(step), job)
        # a candidate's job gets no site input at all: each is empty unless the run is a release
        env = env_of(step_named(self.jobs["publish"], "Publish only after verifying both uploaded assets"))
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


def source_lib(snippet: str, branch: str | None, directory: str = "/nonexistent") -> subprocess.CompletedProcess[str]:
    """Runs a snippet of shell after sourcing flatpak-lib.sh, the way the release scripts do (set -eu, $me and $tmp set first); branch None leaves KINEFIN_FLATPAK_BRANCH unset."""
    environment = {"PATH": os.environ["PATH"], "LC_ALL": "C"}
    if branch is not None:
        environment["KINEFIN_FLATPAK_BRANCH"] = branch
    script = f'set -eu; me=test; tmp={directory}; . "{RELEASE_DIR}/flatpak-lib.sh"; {snippet}'
    return subprocess.run(["sh", "-c", script], env=environment, capture_output=True, text=True, check=False)


class FlatpakBranchTest(unittest.TestCase):
    """flatpak-lib.sh derives the app ref of a run from KINEFIN_FLATPAK_BRANCH, so a run of one branch refuses the ref of the other."""

    APP = "app/io.github.the_beper.Kinefin/x86_64/"

    def test_the_ref_follows_the_branch_and_stable_is_the_default(self) -> None:
        for branch, wanted in ((None, "stable"), ("stable", "stable"), ("beta", "beta")):
            with self.subTest(branch=branch):
                result = source_lib('printf "%s\\n%s\\n%s\\n" "$branch" "$app_ref" "$app_ref_re"', branch)
                self.assertEqual(result.returncode, 0, result.stderr)
                found, ref, pattern = result.stdout.splitlines()
                self.assertEqual((found, ref), (wanted, self.APP + wanted))
                # the pattern of the ref for grep -E matches that ref only
                self.assertRegex(ref, pattern)
                self.assertIsNone(re.fullmatch(pattern, self.APP + ("beta" if wanted == "stable" else "stable")))
                self.assertIsNone(re.fullmatch(pattern, ref.replace(".", "x")))

    def test_any_other_value_is_refused_and_so_is_an_empty_one(self) -> None:
        for branch in ("", "nightly", "Stable", "beta ", "stable/beta", "../stable"):
            with self.subTest(branch=branch):
                result = source_lib("echo reached", branch)
                self.assertEqual(result.returncode, 2)
                self.assertNotIn("reached", result.stdout)
                self.assertIn("KINEFIN_FLATPAK_BRANCH must be stable or beta", result.stderr)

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

    def refs_file(self, directory: str, base: str, *refs: str) -> str:
        path = Path(directory, "refs.txt")
        lines = [f"base\t{base}"] + [f"{ref}\t{'a' * 64}\t-" for ref in refs]
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return str(path)

    def test_the_refs_of_the_build_must_be_of_the_branch_of_the_run(self) -> None:
        base = "b" * 40
        with tempfile.TemporaryDirectory() as directory:
            for branch, ref, base_line, accepted in (
                ("stable", "stable", "-", True), ("stable", "stable", base, True), ("stable", "beta", "-", False),
                ("beta", "beta", "-", True), ("beta", "stable", "-", False),
                # a candidate is built on no published repository
                ("beta", "beta", base, False),
            ):
                with self.subTest(branch=branch, ref=ref, base=base_line):
                    refs = self.refs_file(directory, base_line, self.APP + ref)
                    result = source_lib(f'read_refs "{refs}"; cat "$tmp/ref.names"', branch, directory)
                    if accepted:
                        self.assertEqual((result.returncode, result.stdout), (0, self.APP + ref + "\n"), result.stderr)
                    else:
                        self.assertEqual(result.returncode, 2)
                        self.assertRegex(result.stderr, "bad ref|has a base")

    def read_signlist(self, directory: str, branch: str, *refs: str) -> subprocess.CompletedProcess[str]:
        path = Path(directory, "sign-list.txt")
        path.write_text("".join(f"{ref}\t{'c' * 64}\n" for ref in refs), encoding="utf-8")
        return source_lib(f'read_signlist "{path}"; cat "$tmp/sign.refs"', branch, directory)

    def test_the_sign_list_may_name_the_ref_of_the_branch_and_nothing_of_the_other(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            for branch, other in (("stable", "beta"), ("beta", "stable")):
                with self.subTest(branch=branch):
                    result = self.read_signlist(directory, branch, self.APP + branch)
                    self.assertEqual((result.returncode, result.stdout), (0, self.APP + branch + "\n"), result.stderr)
                with self.subTest(branch=branch, ref=other):
                    result = self.read_signlist(directory, branch, self.APP + other)
                    self.assertEqual(result.returncode, 2)
                    self.assertIn("sign list: bad ref", result.stderr)

    def test_a_release_may_sign_the_appstream_refs_and_a_candidate_signs_its_app_ref_alone(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            for branch, appstream_refused in (("stable", False), ("beta", True)):
                app = self.APP + branch
                for appstream in (("appstream/x86_64",), ("appstream2/x86_64",), ("appstream/x86_64", "appstream2/x86_64")):
                    with self.subTest(branch=branch, appstream=appstream):
                        result = self.read_signlist(directory, branch, app, *appstream)
                        if appstream_refused:
                            self.assertEqual(result.returncode, 2)
                            self.assertIn(f"sign list: bad ref '{appstream[0]}'", result.stderr)
                        else:
                            self.assertEqual((result.returncode, result.stdout), (0, "\n".join((app, *appstream)) + "\n"), result.stderr)
                # a pattern of the appstream refs that is not the exact name stays refused on either branch
                for ref in ("appstream3/x86_64", "appstream/aarch64", "appstream/x86_64/extra", "xappstream/x86_64"):
                    with self.subTest(branch=branch, ref=ref):
                        result = self.read_signlist(directory, branch, app, ref)
                        self.assertEqual(result.returncode, 2)
                        self.assertIn(f"sign list: bad ref '{ref}'", result.stderr)

    def test_no_script_names_the_stable_ref_by_itself(self) -> None:
        for script in ("flatpak-lib.sh", "export-flatpak-commits.sh", "prepare-flatpak-repo.sh", "sign-flatpak-repo.sh",
                       "finish-flatpak-repo.sh", "check-flatpak-bundle.sh"):
            with self.subTest(script=script):
                text = without_comments((RELEASE_DIR / script).read_text(encoding="utf-8"))
                self.assertNotRegex(text, r"x86_64/stable|x86_64/beta")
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
