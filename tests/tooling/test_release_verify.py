# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Release gate regression tests without GitHub, Qt or a Flatpak build."""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


SOURCE = Path(__file__).resolve().parents[2]
METAINFO = "data/io.github.the_beper.Kinefin.metainfo.xml"
sys.path.insert(0, str(SOURCE / "tests/tooling"))
sys.path.insert(0, str(SOURCE / "build/release"))
from release_skeleton import reset_to_skeleton  # noqa: E402
import verify_release as sut  # noqa: E402


class VersionOrderTest(unittest.TestCase):
    """The grammar and the order of the versions, in process."""

    def tags(self, *names: str) -> dict[str, sut.Version]:
        return {name: sut.parse_tag(name) for name in names}

    def accepted(self, version: str, *names: str) -> bool:
        try:
            sut.require_new(sut.parse_version(version), self.tags(*names), version)
        except sut.ReleaseError:
            return False
        return True

    def test_grammar_has_stable_and_candidate_forms_only(self) -> None:
        self.assertEqual(sut.parse_version("1.20.3"), sut.Version(1, 20, 3, 0))
        self.assertEqual(sut.parse_version("1.20.3-rc.12"), sut.Version(1, 20, 3, 12))
        self.assertEqual(sut.parse_tag("v0.0.1-rc.1"), sut.Version(0, 0, 1, 1))
        for raw in (
            "", "1.2", "1.2.3.4", "01.2.3", "1.02.3", "1.2.03", "v1.2.3", "1.2.3-rc", "1.2.3-rc1", "1.2.3-rc.0",
            "1.2.3-rc.01", "1.2.3-rc.-1", "1.2.3-RC.1", "1.2.3-beta.1", "1.2.3-rc.1-rc.2", "1.2.3\n", "1.2.3-rc.1\n",
            " 1.2.3", "1.2.3 ", "١.2.3", "1.2.3+build",
        ):
            with self.subTest(raw=raw), self.assertRaises(sut.ReleaseError):
                sut.parse_version(raw)
        for tag in ("1.2.3", "V1.2.3", "v1.2.3-rc.0", "vv1.2.3"):
            with self.subTest(tag=tag), self.assertRaises(sut.ReleaseError):
                sut.parse_tag(tag)

    def test_tag_pattern_is_the_tag_grammar(self) -> None:
        for tag in ("v0.0.0", "v1.2.3", "v1.2.3-rc.1", "v10.20.30-rc.40"):
            self.assertTrue(sut.TAG.fullmatch(tag), tag)
        for tag in ("1.2.3", "v1.2.3-rc1", "v1.2.3-rc.0", "v1.2.3\n", "v1.2.3-rc.1\n", "v01.2.3", "v1.2.3-beta"):
            self.assertFalse(sut.TAG.fullmatch(tag), tag)

    def test_properties(self) -> None:
        stable, candidate = sut.parse_version("1.2.3"), sut.parse_version("1.2.3-rc.4")
        self.assertEqual((stable.core, stable.is_candidate, str(stable), sut.flatpak_branch(stable)), ("1.2.3", False, "1.2.3", "stable"))
        self.assertEqual((candidate.core, candidate.is_candidate, str(candidate), sut.flatpak_branch(candidate)), ("1.2.3", True, "1.2.3-rc.4", "beta"))
        self.assertEqual(stable.key, (1, 2, 3, True, 0))
        self.assertEqual(candidate.key, (1, 2, 3, False, 4))

    def test_key_puts_a_candidate_below_its_release_and_above_the_previous_one(self) -> None:
        ascending = ["0.9.0", "0.10.0", "1.0.0-rc.1", "1.0.0-rc.2", "1.0.0-rc.10", "1.0.0", "1.0.1-rc.1", "1.0.1", "1.1.0-rc.1", "1.1.0", "2.0.0"]
        versions = [sut.parse_version(raw) for raw in ascending]
        self.assertEqual([str(v) for v in sorted(reversed(versions), key=lambda v: v.key)], ascending)
        # A tuple comparison would put the release below its candidates: only key orders versions
        self.assertLess(sut.parse_version("1.0.0"), sut.parse_version("1.0.0-rc.1"))
        self.assertGreater(sut.parse_version("1.0.0").key, sut.parse_version("1.0.0-rc.1").key)

    def test_local_tags_list_stable_and_candidate_tags_only(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            env = {**os.environ, "GIT_CEILING_DIRECTORIES": str(Path(directory).parent)}

            def git(*args: str) -> None:
                subprocess.run(
                    ["git", "-C", directory, "-c", "user.name=test", "-c", "user.email=test@example.com", *args],
                    check=True, capture_output=True, timeout=30, env=env,
                )

            git("init", "--quiet")
            git("commit", "--quiet", "--allow-empty", "-m", "base")
            for tag in ("v1.0.0", "v1.1.0-rc.1", "v1.1.0-rc.2", "v1.1.0-rc1", "v1.1.0-rc.0", "v01.0.0", "vfoo", "v1.0.0.1", "x1.0.0"):
                git("tag", tag)
            self.assertEqual(
                sut.local_tags(Path(directory)),
                {"v1.0.0": sut.Version(1, 0, 0), "v1.1.0-rc.1": sut.Version(1, 1, 0, 1), "v1.1.0-rc.2": sut.Version(1, 1, 0, 2)},
            )

    def test_a_stable_version_must_be_above_every_stable_release(self) -> None:
        self.assertTrue(self.accepted("1.0.1", "v1.0.0"))
        self.assertTrue(self.accepted("0.10.0", "v0.9.0"))
        self.assertTrue(self.accepted("1.0.0"))
        self.assertFalse(self.accepted("1.0.0", "v1.0.0"))
        self.assertFalse(self.accepted("0.9.9", "v0.9.9", "v1.0.0"))
        self.assertFalse(self.accepted("1.0.9", "v1.1.0"))

    def test_a_stable_fix_stays_possible_while_a_higher_candidate_is_out(self) -> None:
        names = ("v1.0.0", "v1.1.0-rc.1")
        self.assertTrue(self.accepted("1.0.1", *names))
        # The release of the candidate's own version follows its candidates
        self.assertTrue(self.accepted("1.1.0", *names, "v1.1.0-rc.2"))
        self.assertTrue(self.accepted("1.2.0", *names))
        self.assertFalse(self.accepted("1.0.0", *names))

    def test_a_candidate_core_must_be_above_every_stable_release(self) -> None:
        self.assertTrue(self.accepted("1.0.0-rc.1"))
        self.assertTrue(self.accepted("1.1.0-rc.1", "v1.0.0"))
        self.assertTrue(self.accepted("1.0.1-rc.1", "v1.0.0"))
        self.assertFalse(self.accepted("1.0.0-rc.1", "v1.0.0"))
        self.assertFalse(self.accepted("1.0.0-rc.9", "v1.0.0", "v0.9.0"))
        self.assertFalse(self.accepted("1.0.0-rc.1", "v1.0.1"))

    def test_a_candidate_number_must_be_above_the_candidates_of_its_core(self) -> None:
        names = ("v1.0.0", "v1.1.0-rc.1", "v1.1.0-rc.3")
        self.assertTrue(self.accepted("1.1.0-rc.4", *names))
        self.assertFalse(self.accepted("1.1.0-rc.3", *names))
        self.assertFalse(self.accepted("1.1.0-rc.2", *names))
        self.assertFalse(self.accepted("1.1.0-rc.1", *names))

    def test_the_candidates_of_other_cores_do_not_count(self) -> None:
        names = ("v1.0.0", "v1.1.0-rc.5", "v1.2.0-rc.5")
        self.assertTrue(self.accepted("1.1.1-rc.1", *names))
        self.assertTrue(self.accepted("1.3.0-rc.1", *names))
        self.assertTrue(self.accepted("1.1.1", *names))

    def test_the_message_names_the_release_that_is_in_the_way(self) -> None:
        with self.assertRaisesRegex(sut.ReleaseError, "tag v1.0.0-rc.1 is not above the newest release tag v1.0.0"):
            sut.require_new(sut.parse_tag("v1.0.0-rc.1"), self.tags("v0.9.0", "v1.0.0"), "tag v1.0.0-rc.1")
        with self.assertRaisesRegex(sut.ReleaseError, r"is not above the release candidate v1.1.0-rc.3 .*cut 1.1.0-rc.4 instead"):
            sut.require_new(sut.parse_tag("v1.1.0-rc.2"), self.tags("v1.1.0-rc.3"), "x")


class ReleaseVerifyTest(unittest.TestCase):
    def setUp(self) -> None:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "checkout"
        for name in (
            "CMakeLists.txt",
            METAINFO,
            "build/release/version-bump.sh",
            "build/release/version_bump.py",
            "build/release/verify_release.py",
        ):
            target = self.root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(SOURCE / name, target)
        reset_to_skeleton(self.root)
        self.cmake = self.root / "CMakeLists.txt"
        self.meta = self.root / METAINFO
        # The bump reads the local tags and links the screenshots at its commit, so the checkout is a repository that holds them from the start
        self.git("init", "--quiet")
        self.git("add", "--all")
        self.git("commit", "--quiet", "-m", "base")

    def run_script(self, *args: str) -> subprocess.CompletedProcess[str]:
        # A checkout without a repository of its own must not find one above it
        env = {**os.environ, "GIT_CEILING_DIRECTORIES": str(self.root.parent)}
        return subprocess.run(
            [sys.executable, "-I", str(self.root / "build/release/verify_release.py"), *args],
            cwd=self.root.parent, capture_output=True, text=True, timeout=10, check=False, env=env,
        )

    def run_verify(self, tag: str, *flags: str) -> subprocess.CompletedProcess[str]:
        return self.run_script(tag, *flags)

    def git(self, *args: str) -> None:
        subprocess.run(
            ["git", "-C", str(self.root), "-c", "user.name=test", "-c", "user.email=test@example.com", *args],
            check=True, capture_output=True, timeout=30,
        )

    def add_tags(self, *tags: str) -> None:
        for tag in tags:
            self.git("tag", tag)

    def bump(self, version: str) -> None:
        notes = self.root.parent / "notes.txt"
        notes.write_text(f"Notes of {version}.\n", encoding="utf-8")
        result = subprocess.run(
            [str(self.root / "build/release/version-bump.sh"), "--date", "2026-11-11", "--notes", str(notes), version],
            cwd=self.root.parent, capture_output=True, text=True, timeout=10, check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def replace_meta(self, old: str, new: str) -> None:
        data = self.meta.read_text(encoding="utf-8")
        self.assertIn(old, data)
        self.meta.write_text(data.replace(old, new), encoding="utf-8")

    def drop_description(self, version: str) -> None:
        """Turn the entry of version into one without notes, as the entries from before notes were required."""
        text = self.meta.read_text(encoding="utf-8")
        text, count = re.subn(
            rf'(<release version="{re.escape(version)}" date="[0-9-]+"(?: type="[a-z]+")?)>\s*<description>.*?</description>\s*</release>',
            r"\1 />", text, flags=re.DOTALL,
        )
        self.assertEqual(count, 1)
        self.meta.write_text(text, encoding="utf-8")

    def assert_rejected(self, tag: str, message: str) -> None:
        original = (self.cmake.read_bytes(), self.meta.read_bytes())
        result = self.run_verify(tag)
        self.assertNotEqual(result.returncode, 0, (tag, result.stdout, result.stderr))
        self.assertIn(message, result.stderr)
        self.assertEqual((self.cmake.read_bytes(), self.meta.read_bytes()), original)

    def test_the_checkout_version_is_its_newest_release(self) -> None:
        # The fixtures reset their copies to the skeleton, so only this test reads the real files: a mismatch would otherwise surface after the tag is pushed
        # --current reads the tag from the sources: the newest entry is a candidate while one is out, a release otherwise
        result = subprocess.run(
            [sys.executable, "-I", str(SOURCE / "build/release/verify_release.py"), "--current"],
            cwd=SOURCE, capture_output=True, text=True, timeout=10, check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        version = re.search(r"^project\(kinefin VERSION ([0-9.]+) ", (SOURCE / "CMakeLists.txt").read_text(encoding="utf-8"), re.MULTILINE)
        self.assertIsNotNone(version)
        self.assertEqual(result.stdout, f"{version.group(1)}\n")

    def test_skeleton_without_release_history_is_not_releasable(self) -> None:
        self.assert_rejected("v0.0.1", "exactly one releases block")

    def test_valid_bumped_release_from_a_different_directory(self) -> None:
        self.bump("0.0.2")
        original = (self.cmake.read_bytes(), self.meta.read_bytes())
        result = self.run_verify("v0.0.2")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Release v0.0.2 verified", result.stdout)
        self.assertIn("date 2026-11-11", result.stdout)
        self.assertEqual((self.cmake.read_bytes(), self.meta.read_bytes()), original)

    def test_multiple_release_entries_in_descending_order_are_supported(self) -> None:
        self.bump("0.0.2")
        self.bump("0.0.3")
        result = self.run_verify("v0.0.3")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_newest_release_without_description_refused(self) -> None:
        self.bump("0.0.2")
        self.drop_description("0.0.2")
        self.assert_rejected("v0.0.2", "newest AppStream release 0.0.2 has no <description>")
        self.assertIn("--notes", self.run_verify("v0.0.2").stderr)
        result = self.run_script("--current")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("has no <description>", result.stderr)

    def test_newest_release_with_an_empty_description_refused(self) -> None:
        self.bump("0.0.2")
        for empty in ("<description/>", "<description>\n      </description>", "<description><p> </p><ul><li>\n</li></ul></description>"):
            with self.subTest(description=empty):
                saved = self.meta.read_text(encoding="utf-8")
                # The component has a description of its own: only the one of the release entry changes
                self.meta.write_text(
                    re.sub(r'(<release version="0.0.2"[^>]*>\s*)<description>.*?</description>', lambda m: m.group(1) + empty, saved, flags=re.DOTALL),
                    encoding="utf-8",
                )
                self.assert_rejected("v0.0.2", "has no <description>")
                self.meta.write_text(saved, encoding="utf-8")

    def test_older_releases_without_description_accepted(self) -> None:
        self.bump("0.0.2")
        self.bump("0.0.3")
        self.drop_description("0.0.2")
        self.assertNotIn('<release version="0.0.2" date="2026-11-11">', self.meta.read_text(encoding="utf-8"))
        self.assertEqual(self.run_verify("v0.0.3").returncode, 0)
        self.assertEqual(self.run_script("--current").stdout, "0.0.3\n")

    def test_bad_tags_are_rejected(self) -> None:
        self.bump("0.0.2")
        for tag in (
            "0.0.2", "v0.0.02", "v01.0.0", "v0.0", "v0.0.2.1", "v0.0.2-rc1", "v0.0.2-rc.0", "v0.0.2-rc.01", "v0.0.2-rc.",
            "v0.0.2-beta.1", "v0.0.2\n", "v0.0.2-rc.1\n", "v0.0.a",
        ):
            with self.subTest(tag=tag):
                self.assert_rejected(tag, "tag must be" if not tag.startswith("v") else "invalid release version")

    def test_tag_different_from_cmake_is_rejected(self) -> None:
        self.bump("0.0.2")
        self.assert_rejected("v0.0.3", "does not match CMake version")

    def test_wrong_appstream_version_is_rejected(self) -> None:
        self.bump("0.0.2")
        self.replace_meta('release version="0.0.2"', 'release version="0.0.1"')
        self.assert_rejected("v0.0.2", "newest AppStream release")

    def test_duplicate_appstream_versions_are_rejected(self) -> None:
        self.bump("0.0.2")
        self.replace_meta("  </releases>", '    <release version="0.0.2" date="2026-11-10" />\n  </releases>')
        self.assert_rejected("v0.0.2", "duplicate AppStream release")

    def test_out_of_order_appstream_history_is_rejected(self) -> None:
        self.bump("0.0.2")
        self.replace_meta("  </releases>", '    <release version="0.0.3" date="2026-11-10" />\n  </releases>')
        self.assert_rejected("v0.0.2", "descending version order")

    def test_missing_or_invalid_appstream_dates_are_rejected(self) -> None:
        self.bump("0.0.2")
        for invalid in ("", "2026-11-99", "2026-2-1", "tomorrow"):
            with self.subTest(invalid=invalid):
                saved = self.meta.read_text(encoding="utf-8")
                self.replace_meta('date="2026-11-11"', f'date="{invalid}"')
                self.assert_rejected("v0.0.2", "invalid")
                self.meta.write_text(saved, encoding="utf-8")

    def test_malformed_or_wrong_component_is_rejected(self) -> None:
        self.bump("0.0.2")
        saved = self.meta.read_text(encoding="utf-8")
        self.replace_meta("</component>", "</wrong-component>")
        self.assert_rejected("v0.0.2", "invalid AppStream XML")
        self.meta.write_text(saved, encoding="utf-8")
        self.replace_meta("<id>io.github.the_beper.Kinefin</id>", "<id>com.example.Other</id>")
        self.assert_rejected("v0.0.2", "not the Kinefin desktop component")

    def test_duplicate_release_blocks_are_rejected(self) -> None:
        self.bump("0.0.2")
        self.replace_meta("  </releases>", "  </releases>\n  <releases></releases>")
        self.assert_rejected("v0.0.2", "exactly one releases block")

    def test_invalid_or_duplicate_cmake_project_line_is_rejected(self) -> None:
        self.bump("0.0.2")
        saved = self.cmake.read_text(encoding="utf-8")
        self.cmake.write_text(saved.replace("VERSION 0.0.2", "VERSION 0.00.2"), encoding="utf-8")
        self.assert_rejected("v0.0.2", "invalid release version")
        self.cmake.write_text(saved + "\nproject(kinefin VERSION 0.0.2 LANGUAGES CXX)\n", encoding="utf-8")
        self.assert_rejected("v0.0.2", "expected exactly one project")

    def test_cmake_takes_no_candidate_suffix(self) -> None:
        self.bump("0.0.2-rc.1")
        self.cmake.write_text(self.cmake.read_text(encoding="utf-8").replace("VERSION 0.0.2", "VERSION 0.0.2-rc.1"), encoding="utf-8")
        self.assert_rejected("v0.0.2-rc.1", "CMake takes no candidate suffix")

    def assert_newest_check(self, tag: str, accepted: bool, message: str = "") -> None:
        result = self.run_verify(tag, "--require-newest")
        if accepted:
            self.assertEqual(result.returncode, 0, result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn(message, result.stderr)

    def test_older_tag_than_newest_is_refused(self) -> None:
        self.bump("0.9.0")
        self.add_tags("v0.9.0", "v0.10.0", "v1.0.0")
        self.assert_newest_check("v0.9.0", False, "tag v0.9.0 is not above the newest release tag v1.0.0")

    def test_newest_tag_among_older_ones_passes(self) -> None:
        self.add_tags("v0.9.0", "v0.10.0")
        self.bump("1.0.0")
        self.add_tags("v1.0.0")
        self.assert_newest_check("v1.0.0", True)

    def test_prerelease_style_tags_do_not_count(self) -> None:
        self.bump("1.0.0")
        self.add_tags("v1.0.0", "v2.0.0-rc1", "v01.0.0", "vfoo", "v3.0", "v1.0.0.1", "v9.9.9-beta")
        self.assert_newest_check("v1.0.0", True)

    def test_zero_major_release_passes(self) -> None:
        self.bump("0.2.0")
        self.add_tags("v0.1.0", "v0.2.0")
        self.assert_newest_check("v0.2.0", True)

    def test_newest_is_compared_numerically(self) -> None:
        self.bump("0.10.0")
        self.add_tags("v0.9.0", "v0.10.0")
        self.assert_newest_check("v0.10.0", True)

    def test_tag_missing_from_local_tags_fails_closed(self) -> None:
        self.bump("0.2.0")
        self.add_tags("v0.1.0")
        self.assert_newest_check("v0.2.0", False, "not among the local tags")

    def test_checkout_without_git_fails_closed(self) -> None:
        self.bump("0.2.0")
        shutil.rmtree(self.root / ".git")
        self.assert_newest_check("v0.2.0", False, "could not list the Git tags")

    def test_newest_is_only_checked_when_asked(self) -> None:
        self.bump("0.2.0")
        self.assertEqual(self.run_verify("v0.2.0").returncode, 0)

    def test_current_prints_the_source_version(self) -> None:
        self.bump("0.0.2")
        original = (self.cmake.read_bytes(), self.meta.read_bytes())
        result = self.run_script("--current")
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, "0.0.2\n", ""))
        self.assertEqual((self.cmake.read_bytes(), self.meta.read_bytes()), original)
        # It reads no tag: a run that has none must not depend on Git
        shutil.rmtree(self.root / ".git")
        self.assertEqual(self.run_script("--current").stdout, "0.0.2\n")

    def test_current_fails_when_cmake_and_metainfo_differ(self) -> None:
        self.bump("0.0.2")
        self.replace_meta('release version="0.0.2"', 'release version="0.0.1"')
        result = self.run_script("--current")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "")
        self.assertIn("newest AppStream release 0.0.1 does not match version 0.0.2", result.stderr)
        self.cmake.write_text(self.cmake.read_text(encoding="utf-8").replace("VERSION 0.0.2", "VERSION 0.00.2"), encoding="utf-8")
        result = self.run_script("--current")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("invalid release version", result.stderr)

    def test_current_is_not_a_release_without_history(self) -> None:
        result = self.run_script("--current")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "")
        self.assertIn("exactly one releases block", result.stderr)

    def test_current_and_a_tag_exclude_each_other(self) -> None:
        self.bump("0.0.2")
        for args, message in (
            (("v0.0.2", "--current"), "give either a tag or --current"),
            ((), "give either a tag or --current"),
            (("--current", "--require-newest"), "--require-newest needs a tag"),
        ):
            with self.subTest(args=args):
                result = self.run_script(*args)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertIn(message, result.stderr)

    def add_entry_on_top(self, version: str, kind: str = ' type="development"') -> None:
        """A release entry written by hand above the history, the way a bump would not leave it."""
        self.replace_meta(
            "<releases>\n",
            f'<releases>\n    <release version="{version}" date="2026-11-12"{kind}><description><p>Notes of {version}.</p></description></release>\n',
        )

    def test_candidate_with_a_development_entry_accepted(self) -> None:
        self.bump("0.0.2")
        self.bump("0.0.3-rc.1")
        # CMake keeps the numeric core, the history gets the development entry above the release
        self.assertIn("VERSION 0.0.3 ", self.cmake.read_text(encoding="utf-8"))
        self.assertIn('<release version="0.0.3-rc.1" date="2026-11-11" type="development">', self.meta.read_text(encoding="utf-8"))
        original = (self.cmake.read_bytes(), self.meta.read_bytes())
        result = self.run_verify("v0.0.3-rc.1")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Release v0.0.3-rc.1 verified", result.stdout)
        self.assertEqual((self.cmake.read_bytes(), self.meta.read_bytes()), original)

    def test_later_candidates_stack_above_the_earlier_ones(self) -> None:
        self.bump("0.0.2")
        self.bump("0.0.3-rc.1")
        self.bump("0.0.3-rc.2")
        self.assertEqual(self.run_verify("v0.0.3-rc.2").returncode, 0)
        self.assert_rejected("v0.0.3-rc.1", "newest AppStream release 0.0.3-rc.2 does not match version 0.0.3-rc.1")

    def test_candidate_without_type_refused(self) -> None:
        self.bump("0.0.3-rc.1")
        self.replace_meta(' type="development"', "")
        self.assert_rejected("v0.0.3-rc.1", 'is a candidate and needs type="development"')

    def test_candidate_needs_notes_like_a_release(self) -> None:
        self.bump("0.0.3-rc.1")
        self.drop_description("0.0.3-rc.1")
        self.assert_rejected("v0.0.3-rc.1", "newest AppStream release 0.0.3-rc.1 has no <description>")

    def test_candidate_and_tag_must_share_the_cmake_core(self) -> None:
        self.bump("0.0.3-rc.1")
        self.assert_rejected("v0.0.4-rc.1", "does not match CMake version 0.0.3 (a candidate keeps 0.0.4 there)")
        # The release of that core is not the candidate: its entry has to replace the candidates first
        self.assert_rejected("v0.0.3", "newest AppStream release 0.0.3-rc.1 does not match version 0.0.3")

    def test_stable_tag_with_a_leftover_development_entry_refused(self) -> None:
        self.bump("0.0.3-rc.1")
        self.add_entry_on_top("0.0.3", kind="")
        self.assert_rejected("v0.0.3", "AppStream still has the development entry 0.0.3-rc.1")

    def test_release_entry_with_type_development_refused(self) -> None:
        self.bump("0.0.2")
        self.replace_meta('<release version="0.0.2" date="2026-11-11">', '<release version="0.0.2" date="2026-11-11" type="development">')
        self.assert_rejected("v0.0.2", 'has type="development" but is not a candidate version')

    def test_release_entry_type_stable_accepted_and_unknown_type_refused(self) -> None:
        self.bump("0.0.2")
        self.replace_meta('<release version="0.0.2" date="2026-11-11">', '<release version="0.0.2" date="2026-11-11" type="stable">')
        self.assertEqual(self.run_verify("v0.0.2").returncode, 0)
        self.replace_meta('type="stable"', 'type="beta"')
        self.assert_rejected("v0.0.2", "unknown type 'beta'")

    def test_candidate_history_is_its_own_candidates_then_releases(self) -> None:
        self.bump("0.0.2")
        self.bump("0.0.3-rc.1")
        self.bump("0.0.3-rc.2")
        self.assertEqual(self.run_verify("v0.0.3-rc.2").returncode, 0)
        # An entry of an abandoned candidate of another version is not allowed below the newest one
        self.cmake.write_text(self.cmake.read_text(encoding="utf-8").replace("VERSION 0.0.3", "VERSION 0.0.4"), encoding="utf-8")
        self.add_entry_on_top("0.0.4-rc.1")
        self.assert_rejected("v0.0.4-rc.1", "AppStream release 0.0.3-rc.2 is a candidate of another version than 0.0.4-rc.1")

    def test_candidate_entry_above_its_own_release_is_out_of_order(self) -> None:
        self.bump("0.0.2")
        self.add_entry_on_top("0.0.2-rc.1")
        self.assert_rejected("v0.0.2-rc.1", "descending version order")
        self.assert_rejected("v0.0.2", "descending version order")

    def test_outputs_print_the_version_and_the_flatpak_branch(self) -> None:
        self.bump("0.0.2")
        result = self.run_verify("v0.0.2", "--outputs")
        self.assertEqual((result.returncode, result.stdout), (0, "version=0.0.2\nbranch=stable\n"))
        self.assertIn("Release v0.0.2 verified", result.stderr)
        self.bump("0.0.3-rc.1")
        result = self.run_verify("v0.0.3-rc.1", "--outputs")
        self.assertEqual((result.returncode, result.stdout), (0, "version=0.0.3\nbranch=beta\n"))
        result = self.run_script("--current", "--outputs")
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, "version=0.0.3\nbranch=beta\n", ""))
        # A failed check prints no output line that a step could take for a result
        result = self.run_verify("v0.0.3", "--outputs")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "")

    def test_current_reads_a_candidate_from_the_newest_entry(self) -> None:
        self.bump("0.0.2")
        self.bump("0.0.3-rc.1")
        original = (self.cmake.read_bytes(), self.meta.read_bytes())
        result = self.run_script("--current")
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, "0.0.3\n", ""))
        self.assertEqual((self.cmake.read_bytes(), self.meta.read_bytes()), original)
        # A candidate of another version than CMake's is a mismatch, not a different tag
        self.cmake.write_text(self.cmake.read_text(encoding="utf-8").replace("VERSION 0.0.3", "VERSION 0.0.4"), encoding="utf-8")
        result = self.run_script("--current")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "")
        self.assertIn("newest AppStream release 0.0.3-rc.1 does not match version 0.0.4", result.stderr)

    def test_candidate_tags_follow_the_release_order(self) -> None:
        self.bump("0.0.3-rc.1")
        self.bump("0.0.3-rc.2")
        self.add_tags("v0.0.3-rc.1", "v0.0.3-rc.2")
        self.assert_newest_check("v0.0.3-rc.2", True)
        self.add_tags("v0.0.3-rc.3")
        self.assert_newest_check("v0.0.3-rc.2", False, "tag v0.0.3-rc.2 is not above the release candidate v0.0.3-rc.3")

    def test_candidate_below_a_release_tag_of_its_version_refused(self) -> None:
        self.bump("0.0.3-rc.1")
        self.add_tags("v0.0.3", "v0.0.3-rc.1")
        self.assert_newest_check("v0.0.3-rc.1", False, "tag v0.0.3-rc.1 is not above the newest release tag v0.0.3")

    def test_stable_fix_while_a_higher_candidate_is_out(self) -> None:
        self.bump("0.0.2")
        self.add_tags("v0.0.1", "v0.0.2", "v0.0.3-rc.1", "v0.1.0-rc.1")
        self.assert_newest_check("v0.0.2", True)

    def test_release_after_its_own_candidates(self) -> None:
        self.bump("0.0.2-rc.1")
        self.bump("0.0.2")
        self.add_tags("v0.0.2-rc.1", "v0.0.2")
        self.assertEqual(self.run_verify("v0.0.2").returncode, 0)
        self.assert_newest_check("v0.0.2", True)

    def test_github_workflow_runs_verifier_before_any_release_build(self) -> None:
        workflow = (SOURCE / ".github/workflows/release.yml").read_text(encoding="utf-8")
        check = workflow.index('python3 -I build/release/verify_release.py "$RELEASE_TAG" --require-newest')
        for name in ("build-flatpak-x86_64", "build-flatpak-aarch64"):
            self.assertLess(check, workflow.index(f"  {name}:"))
        self.assertIn('git merge-base --is-ancestor "$GITHUB_SHA" origin/main', workflow)


if __name__ == "__main__":
    unittest.main()
