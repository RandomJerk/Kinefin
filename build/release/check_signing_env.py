#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fail when the environment that holds the Flatpak signing key is not protected.

A job that names a missing environment makes GitHub create it without any protection, and a run that nobody approved can then read the key. The environment release-signing must keep a required reviewer, deployments limited to selected branches and tags, and exactly one deployment policy: the tag pattern v*. release.yml runs this first in ci-gate, before the CI wait and before an approval is asked, and again as the first step of sign-flatpak, after the approval and before the key is loaded. Any answer that is not a clear yes fails: a missing environment, a weakened rule, an API error or an unexpected reply.

Usage: GH_TOKEN=<token> GITHUB_REPOSITORY=<owner>/<name> check_signing_env.py

Exit status: 0 protected; 1 missing, weakened or unreadable.
"""

from __future__ import annotations

import os
from pathlib import Path
import sys

# Python -I does not include the script's directory on sys.path
sys.path.append(str(Path(__file__).resolve().parent))
from publish_release import REPO_RE, GhRunner, GitHubNotFound, ReleasePublishError, gh, github_json  # noqa: E402


ENVIRONMENT = "release-signing"
TAG_PATTERN = "v*"


class SigningEnvError(Exception):
    """The signing environment lacks a protection the release needs."""


def nonempty_list(value: object) -> bool:
    return isinstance(value, list) and bool(value)


def check(environment: dict, policies: dict) -> None:
    """Raise SigningEnvError naming every protection that is missing."""
    missing: list[str] = []

    # can_admins_bypass is not checked on purpose: the maintainer accepts that a repository administrator can deploy without the reviewer
    rules = environment.get("protection_rules")
    if not (isinstance(rules, list) and any(
        isinstance(rule, dict) and rule.get("type") == "required_reviewers" and nonempty_list(rule.get("reviewers"))
        for rule in rules
    )):
        missing.append("a required reviewers rule with at least one reviewer")

    selected = environment.get("deployment_branch_policy")
    if not (isinstance(selected, dict) and selected.get("protected_branches") is False and selected.get("custom_branch_policies") is True):
        missing.append("deployment_branch_policy with protected_branches false and custom_branch_policies true")

    listed = policies.get("branch_policies")
    if not (isinstance(listed, list) and len(listed) == 1 and isinstance(listed[0], dict)
            and listed[0].get("name") == TAG_PATTERN and listed[0].get("type") == "tag"):
        missing.append(f"exactly one deployment policy, the tag pattern {TAG_PATTERN}")

    if missing:
        raise SigningEnvError(f"{ENVIRONMENT} lacks " + "; ".join(missing))


def verify(repo: str, runner: GhRunner) -> None:
    base = f"repos/{repo}/environments/{ENVIRONMENT}"
    environment = github_json(runner, base, "environment")
    policies = github_json(runner, f"{base}/deployment-branch-policies", "deployment branch policies")
    check(environment, policies)


def main() -> int:
    repo = os.environ.get("GITHUB_REPOSITORY", "")
    if not REPO_RE.fullmatch(repo):
        print("check-signing-env: GITHUB_REPOSITORY must be <owner>/<name>", file=sys.stderr)
        return 1
    try:
        verify(repo, gh)
    except GitHubNotFound:
        print(
            f"check-signing-env: {ENVIRONMENT} or its deployment policies do not exist: "
            "create the environment as in the one-time setup of build/release/README.md",
            file=sys.stderr,
        )
        return 1
    except (ReleasePublishError, SigningEnvError) as error:
        print(f"check-signing-env: {error}", file=sys.stderr)
        return 1
    print(f"check-signing-env: {ENVIRONMENT} has a required reviewer and deploys only from the tags {TAG_PATTERN}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
