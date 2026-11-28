# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline tests for the check of the release-signing environment; no network or GitHub account needed."""

from __future__ import annotations

import contextlib
import copy
import io
import json
import os
from pathlib import Path
import sys
import unittest
from unittest import mock


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "build" / "release"))
import check_signing_env as sut  # noqa: E402
import publish_release  # noqa: E402


REPO = "the-beper/Kinefin"
ENVIRONMENT_URL = f"repos/{REPO}/environments/release-signing"
POLICIES_URL = f"{ENVIRONMENT_URL}/deployment-branch-policies"

PROTECTED = {
    "name": "release-signing",
    "protection_rules": [
        {"id": 1, "type": "required_reviewers", "prevent_self_review": False,
         "reviewers": [{"type": "User", "reviewer": {"login": "maintainer", "id": 1}}]},
        {"id": 2, "type": "branch_policy"},
    ],
    "deployment_branch_policy": {"protected_branches": False, "custom_branch_policies": True},
}
TAGS_ONLY = {"total_count": 1, "branch_policies": [{"id": 5, "name": "v*", "type": "tag"}]}


def environment(**changes: object) -> dict:
    value = copy.deepcopy(PROTECTED)
    value.update(changes)
    return value


def policies(*entries: dict) -> dict:
    return {"total_count": len(entries), "branch_policies": list(entries)}


class FakeGh:
    """The gh runner: answers the two endpoints with the given documents, or raises what gh would."""

    def __init__(self, env: object = PROTECTED, listed: object = TAGS_ONLY, fail: Exception | None = None) -> None:
        self.answers = {ENVIRONMENT_URL: env, POLICIES_URL: listed}
        self.fail = fail
        self.calls: list[tuple[str, ...]] = []

    def __call__(self, *args: str) -> str:
        self.calls.append(args)
        if self.fail is not None:
            raise self.fail
        if args[0] != "api" or args[1] not in self.answers:
            raise AssertionError(f"unexpected gh call {args}")
        answer = self.answers[args[1]]
        return answer if isinstance(answer, str) else json.dumps(answer)


class CheckTest(unittest.TestCase):
    def rejects(self, env: dict, listed: dict, *expected: str) -> str:
        with self.assertRaises(sut.SigningEnvError) as caught:
            sut.check(env, listed)
        for text in expected:
            self.assertIn(text, str(caught.exception))
        return str(caught.exception)

    def test_the_protected_environment_passes(self) -> None:
        self.assertIsNone(sut.check(PROTECTED, TAGS_ONLY))

    def test_a_team_reviewer_counts(self) -> None:
        rules = [{"type": "required_reviewers", "reviewers": [{"type": "Team", "reviewer": {"slug": "maintainers"}}]}]
        self.assertIsNone(sut.check(environment(protection_rules=rules), TAGS_ONLY))

    def test_the_other_rules_are_free(self) -> None:
        rules = PROTECTED["protection_rules"] + [{"id": 3, "type": "wait_timer", "wait_timer": 30}]
        self.assertIsNone(sut.check(environment(protection_rules=rules), TAGS_ONLY))

    def test_no_reviewer_rule_is_refused(self) -> None:
        for rules in ([], [{"id": 2, "type": "branch_policy"}], [{"type": "wait_timer", "wait_timer": 5}], None, "required_reviewers"):
            with self.subTest(rules=rules):
                self.rejects(environment(protection_rules=rules), TAGS_ONLY, "required reviewers")
        broken = dict(PROTECTED)
        del broken["protection_rules"]
        self.rejects(broken, TAGS_ONLY, "required reviewers")

    def test_a_reviewer_rule_without_reviewers_is_refused(self) -> None:
        for reviewers in ([], None, "maintainer"):
            with self.subTest(reviewers=reviewers):
                rules = [{"id": 1, "type": "required_reviewers", "reviewers": reviewers}]
                self.rejects(environment(protection_rules=rules), TAGS_ONLY, "at least one reviewer")
        self.rejects(environment(protection_rules=[{"id": 1, "type": "required_reviewers"}]), TAGS_ONLY, "at least one reviewer")

    def test_protected_branches_only_is_refused(self) -> None:
        selected = {"protected_branches": True, "custom_branch_policies": False}
        self.rejects(environment(deployment_branch_policy=selected), TAGS_ONLY, "protected_branches false")

    def test_both_flags_set_is_refused(self) -> None:
        selected = {"protected_branches": True, "custom_branch_policies": True}
        self.rejects(environment(deployment_branch_policy=selected), TAGS_ONLY, "custom_branch_policies true")

    def test_custom_policies_off_is_refused(self) -> None:
        selected = {"protected_branches": False, "custom_branch_policies": False}
        self.rejects(environment(deployment_branch_policy=selected), TAGS_ONLY, "custom_branch_policies true")

    def test_any_branch_is_refused(self) -> None:
        # GitHub answers null when the environment deploys from every branch
        for selected in (None, {}, "custom", {"protected_branches": "false", "custom_branch_policies": "true"}):
            with self.subTest(selected=selected):
                self.rejects(environment(deployment_branch_policy=selected), TAGS_ONLY, "deployment_branch_policy")
        broken = dict(PROTECTED)
        del broken["deployment_branch_policy"]
        self.rejects(broken, TAGS_ONLY, "deployment_branch_policy")

    def test_an_extra_policy_is_refused(self) -> None:
        for extra in ({"id": 6, "name": "main", "type": "branch"}, {"id": 6, "name": "v1*", "type": "tag"}):
            with self.subTest(extra=extra):
                self.rejects(PROTECTED, policies(*TAGS_ONLY["branch_policies"], extra), "exactly one deployment policy")

    def test_a_branch_policy_is_refused(self) -> None:
        for name in ("v*", "main"):
            with self.subTest(name=name):
                self.rejects(PROTECTED, policies({"id": 5, "name": name, "type": "branch"}), "exactly one deployment policy")
        self.rejects(PROTECTED, policies({"id": 5, "name": "v*"}), "exactly one deployment policy")

    def test_another_pattern_is_refused(self) -> None:
        for name in ("*", "v1.*", "V*", "v*.*.*", "refs/tags/v*", "v* ", ""):
            with self.subTest(name=name):
                self.rejects(PROTECTED, policies({"id": 5, "name": name, "type": "tag"}), "the tag pattern v*")

    def test_no_policy_or_a_malformed_list_is_refused(self) -> None:
        for listed in ({"total_count": 0, "branch_policies": []}, {}, {"branch_policies": None}, {"branch_policies": "v*"},
                       {"branch_policies": ["v*"]}, {"branch_policies": [None]}):
            with self.subTest(listed=listed):
                self.rejects(PROTECTED, listed, "exactly one deployment policy")

    def test_every_missing_protection_is_named_at_once(self) -> None:
        message = self.rejects({"protection_rules": []}, {"branch_policies": []},
                               "required reviewers", "custom_branch_policies true", "exactly one deployment policy")
        self.assertTrue(message.startswith("release-signing lacks "))


class MainTest(unittest.TestCase):
    def run_main(self, fake: FakeGh, repo: str | None = REPO) -> tuple[int, str, str]:
        variables = {} if repo is None else {"GITHUB_REPOSITORY": repo}
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.dict(os.environ, variables), mock.patch.object(sut, "gh", fake):
            if repo is None:
                os.environ.pop("GITHUB_REPOSITORY", None)
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                code = sut.main()
        return code, out.getvalue(), err.getvalue()

    def test_a_protected_environment_exits_zero_after_reading_both_endpoints(self) -> None:
        fake = FakeGh()
        code, out, err = self.run_main(fake)
        self.assertEqual((code, err), (0, ""))
        self.assertIn("release-signing has a required reviewer", out)
        self.assertEqual(fake.calls, [("api", ENVIRONMENT_URL), ("api", POLICIES_URL)])

    def test_a_missing_environment_says_to_create_it_as_in_the_setup(self) -> None:
        fake = FakeGh(fail=publish_release.GitHubNotFound("gh api failed: gh: Not Found (HTTP 404)"))
        code, out, err = self.run_main(fake)
        self.assertEqual((code, out), (1, ""))
        self.assertIn("one-time setup of build/release/README.md", err)
        self.assertEqual(len(fake.calls), 1)

    def test_missing_policies_of_an_existing_environment_fail_the_same_way(self) -> None:
        class NotFoundOnPolicies(FakeGh):
            def __call__(self, *args: str) -> str:
                if args[1] == POLICIES_URL:
                    raise publish_release.GitHubNotFound("gh api failed: gh: Not Found (HTTP 404)")
                return super().__call__(*args)

        code, _, err = self.run_main(NotFoundOnPolicies())
        self.assertEqual(code, 1)
        self.assertIn("one-time setup", err)

    def test_a_weakened_environment_exits_one_and_names_what_is_missing(self) -> None:
        code, out, err = self.run_main(FakeGh(env=environment(protection_rules=[])))
        self.assertEqual((code, out), (1, ""))
        self.assertIn("check-signing-env: release-signing lacks a required reviewers rule", err)

    def test_any_other_gh_failure_fails_closed(self) -> None:
        for error in (publish_release.ReleasePublishError("gh api failed: gh: Resource not accessible by integration (HTTP 403)"),
                      publish_release.ReleasePublishError("could not run GitHub CLI: [Errno 2] No such file or directory: 'gh'"),
                      publish_release.ReleasePublishError("gh api failed: HTTP 502")):
            with self.subTest(error=str(error)):
                code, out, err = self.run_main(FakeGh(fail=error))
                self.assertEqual((code, out), (1, ""))
                self.assertIn(str(error), err)
                self.assertNotIn("one-time setup", err)

    def test_an_unreadable_reply_fails_closed(self) -> None:
        for reply in ("not json", "[]", "null", "", '"release-signing"'):
            with self.subTest(reply=reply):
                code, out, err = self.run_main(FakeGh(env=reply))
                self.assertEqual((code, out), (1, ""))
                self.assertIn("check-signing-env: GitHub returned", err)
        code, _, err = self.run_main(FakeGh(listed="[]"))
        self.assertEqual(code, 1)
        self.assertIn("deployment branch policies", err)

    def test_a_missing_or_malformed_repository_stops_before_any_request(self) -> None:
        for repo in (None, "", "Kinefin", "the-beper/Kinefin/extra", "the-beper/Kinefin --hostname evil", "../Kinefin"):
            with self.subTest(repo=repo):
                fake = FakeGh()
                code, out, err = self.run_main(fake, repo)
                self.assertEqual((code, out), (1, ""))
                self.assertIn("GITHUB_REPOSITORY", err)
                self.assertEqual(fake.calls, [])

    def test_the_one_time_setup_creates_what_the_check_requires(self) -> None:
        # The payload sits in a double-quoted shell string, so its quotes are escaped in the README
        readme = (ROOT / "build/release/README.md").read_text(encoding="utf-8").replace('\\"', '"')
        self.assertIn(f"environments/{sut.ENVIRONMENT} --input", readme)
        self.assertIn('"reviewers":[{"type":"User"', readme)
        self.assertIn('"deployment_branch_policy":{"protected_branches":false,"custom_branch_policies":true}', readme)
        self.assertIn(f"environments/{sut.ENVIRONMENT}/deployment-branch-policies -f name='{sut.TAG_PATTERN}' -f type=tag", readme)


if __name__ == "__main__":
    unittest.main()
