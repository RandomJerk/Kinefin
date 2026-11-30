# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Portable release-script tests: no Qt, network, git tags or Flatpak required."""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
import xml.etree.ElementTree as ET


SOURCE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SOURCE / "tests/tooling"))
sys.path.insert(0, str(SOURCE / "build/release"))
from release_skeleton import reset_to_skeleton  # noqa: E402
import publish_release  # noqa: E402


class VersionBumpTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name) / "checkout"
        for name in (
            "CMakeLists.txt",
            "data/io.github.the_beper.Kinefin.metainfo.xml",
            "build/release/version-bump.sh",
            "build/release/version_bump.py",
            "build/release/verify_release.py",
        ):
            destination = self.root / name
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(SOURCE / name, destination)
        reset_to_skeleton(self.root)
        self.cmake = self.root / "CMakeLists.txt"
        self.meta = self.root / "data/io.github.the_beper.Kinefin.metainfo.xml"
        self.images = [self.root / re.sub(r"^.*?/(docs/images/)", r"\1", url) for url in self.screenshots()]
        self.git("init", "--quiet")
        self.git("add", "--all")
        self.git("commit", "--quiet", "-m", "base")
        self.script = self.root / "build/release/version-bump.sh"
        self.notes = Path(self.tmp.name) / "notes.txt"
        self.notes.write_text("Notes of the release.\n", encoding="utf-8")

    def git(self, *args: str) -> str:
        return subprocess.run(
            ["git", "-C", str(self.root), "-c", "user.name=test", "-c", "user.email=test@example.com", *args],
            check=True, capture_output=True, text=True, timeout=30,
        ).stdout.strip()

    def run_bump(self, *args: str) -> subprocess.CompletedProcess[str]:
        # Every bump needs notes: the tests that are not about them pass the default file
        if "--notes" not in args:
            args = (*args, "--notes", str(self.notes))
        # Relative paths must not depend on the caller's working directory, and a checkout without a repository of its own must not find one above it
        env = {**os.environ, "GIT_CEILING_DIRECTORIES": self.tmp.name}
        return subprocess.run(
            [str(self.script), *args],
            cwd=self.tmp.name,
            capture_output=True,
            text=True,
            timeout=10,
            check=False,
            env=env,
        )

    def contents(self) -> tuple[bytes, bytes]:
        return self.cmake.read_bytes(), self.meta.read_bytes()

    def releases(self) -> list[ET.Element]:
        root = ET.fromstring(self.meta.read_bytes())
        return root.findall("releases/release")

    def description(self, release: ET.Element) -> list[tuple[str, str | list[str]]]:
        return [
            ("p", child.text) if child.tag == "p" else (child.tag, [item.text for item in child.findall("li")])
            for child in release.find("description")
        ]

    def test_bump_changes_only_project_version_and_release_metadata(self) -> None:
        old_cmake, old_meta = self.contents()
        result = self.run_bump("--date", "2026-11-11", "0.0.2")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("v0.0.2", result.stdout)
        self.assertEqual(
            self.cmake.read_bytes(),
            old_cmake.replace(b"project(kinefin VERSION 0.0.1", b"project(kinefin VERSION 0.0.2"),
        )
        new_meta = self.meta.read_bytes()
        self.assertIn(b'    <release version="0.0.2" date="2026-11-11">\n      <description>\n        <p>Notes of the release.</p>\n', new_meta)
        self.assertIn(b"<content_rating", new_meta)
        self.assertIn(b"<project_license>GPL-3.0-or-later</project_license>", new_meta)
        self.assertEqual(len(self.releases()), 1)
        self.assertNotEqual(old_meta, new_meta)

    def screenshots(self) -> list[str]:
        return [image.text for image in ET.fromstring(self.meta.read_bytes()).findall("screenshots/screenshot/image")]

    def test_screenshots_move_to_the_commit_each_bump_sits_on(self) -> None:
        files = [re.sub(r"^.*?/(docs/images/)", r"\1", url) for url in self.screenshots()]
        self.assertTrue(files)
        for version in ("0.0.2", "0.1.0-rc.1"):
            with self.subTest(version=version):
                head = self.git("rev-parse", "HEAD")
                result = self.run_bump(version, "--date", "2026-11-11")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.screenshots(), [f"https://raw.githubusercontent.com/the-beper/Kinefin/{head}/{file}" for file in files])
                # The next bump sits on the commit of this one
                self.git("commit", "--quiet", "--all", "-m", f"bump {version}")

    def test_a_screenshot_the_commit_lacks_or_changes_refuses_the_bump_without_writing(self) -> None:
        self.images[0].write_bytes(b"other pixels")
        original = self.contents()
        for flags in ((), ("--dry-run",)):
            with self.subTest(flags=flags):
                result = self.run_bump(*flags, "0.0.2", "--date", "2026-11-11")
                self.assertEqual(result.returncode, 1)
                self.assertIn("the screenshots have uncommitted changes", result.stderr)
                self.assertEqual(self.contents(), original)
        self.git("rm", "--quiet", "--cached", str(self.images[0].relative_to(self.root)))
        self.git("commit", "--quiet", "-m", "drop a screenshot from the history")
        result = self.run_bump("0.0.2", "--date", "2026-11-11")
        self.assertEqual(result.returncode, 1)
        self.assertIn("is not committed", result.stderr)
        self.assertEqual(self.contents(), original)

    def test_a_screenshot_outside_docs_images_refuses_the_bump_without_writing(self) -> None:
        content = self.meta.read_text(encoding="utf-8")
        content = re.sub(r"https://raw\.githubusercontent\.com/the-beper/Kinefin/[^/]+/docs/images/library\.png", "https://example.com/library.png", content, count=1)
        self.assertIn("https://example.com/library.png", content)
        self.meta.write_text(content, encoding="utf-8")
        original = self.contents()
        result = self.run_bump("0.0.2", "--date", "2026-11-11")
        self.assertEqual(result.returncode, 1)
        self.assertIn("is not a file of docs/images", result.stderr)
        self.assertEqual(self.contents(), original)

    def test_second_bump_preserves_existing_releases_in_newest_first_order(self) -> None:
        self.assertEqual(self.run_bump("0.0.2", "--date", "2026-11-11").returncode, 0)
        first = self.releases()[0]
        self.assertEqual(first.attrib, {"version": "0.0.2", "date": "2026-11-11"})
        result = self.run_bump("0.1.0", "--date", "2026-11-18")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual([r.get("version") for r in self.releases()], ["0.1.0", "0.0.2"])
        self.assertEqual(self.releases()[1].get("date"), "2026-11-11")
        self.assertIn(b"project(kinefin VERSION 0.1.0", self.cmake.read_bytes())

    def test_dry_run_prints_both_diffs_without_editing_files(self) -> None:
        original = self.contents()
        result = self.run_bump("--dry-run", "--date", "2026-11-11", "0.0.2")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.contents(), original)
        self.assertIn("--- a/CMakeLists.txt", result.stdout)
        self.assertIn("+++ b/data/io.github.the_beper.Kinefin.metainfo.xml", result.stdout)
        self.assertIn('version="0.0.2"', result.stdout)
        self.assertIn("<p>Notes of the release.</p>", result.stdout)

    def test_notes_become_the_release_description(self) -> None:
        self.notes.write_text(
            "Plays <b>faster</b> & better.\n\n"
            "- First item\n"
            "-   Second & third > fourth\n"
            "\n\n"
            "Closing line\n"
            "  wrapped.\n"
            "- A list after text\n",
            encoding="utf-8",
        )
        result = self.run_bump("0.0.2", "--date", "2026-11-11")
        self.assertEqual(result.returncode, 0, result.stderr)
        raw = self.meta.read_text(encoding="utf-8")
        self.assertIn("        <p>Plays &lt;b&gt;faster&lt;/b&gt; &amp; better.</p>\n", raw)
        self.assertIn("          <li>Second &amp; third &gt; fourth</li>\n", raw)
        self.assertEqual(self.description(self.releases()[0]), [
            ("p", "Plays <b>faster</b> & better."),
            ("ul", ["First item", "Second & third > fourth"]),
            ("p", "Closing line wrapped."),
            ("ul", ["A list after text"]),
        ])

    def test_notes_reach_the_text_of_the_github_release(self) -> None:
        self.notes.write_text("First paragraph\nwrapped.\n\n- One & two\n- Three <four>\n", encoding="utf-8")
        self.assertEqual(self.run_bump("0.0.2", "--date", "2026-11-11").returncode, 0)
        self.assertEqual(
            publish_release.release_notes(self.meta.read_text(encoding="utf-8"), "0.0.2"),
            "First paragraph wrapped.\n\n- One & two\n- Three \\<four>\n",
        )

    def test_notes_are_read_as_utf8(self) -> None:
        self.notes.write_text("Sottotitoli più rapidi – “fine”\n", encoding="utf-8")
        self.assertEqual(self.run_bump("0.0.2", "--date", "2026-11-11").returncode, 0)
        self.assertEqual(self.description(self.releases()[0]), [("p", "Sottotitoli più rapidi – “fine”")])

    def test_missing_or_empty_notes_refused_without_writing(self) -> None:
        original = self.contents()
        missing = Path(self.tmp.name) / "missing.txt"
        for label, setup, message in (
            ("missing", lambda: None, "cannot read the release notes"),
            ("empty", lambda: self.notes.write_bytes(b""), "the release notes are empty"),
            ("blank", lambda: self.notes.write_text(" \n\t\n\n", encoding="utf-8"), "the release notes are empty"),
            ("not UTF-8", lambda: self.notes.write_bytes(b"caf\xe9\n"), "cannot read the release notes"),
            ("control character", lambda: self.notes.write_text("bad \x01 note\n", encoding="utf-8"), "generated AppStream XML is invalid"),
        ):
            for flags in ((), ("--dry-run",)):
                with self.subTest(notes=label, flags=flags):
                    setup()
                    path = missing if label == "missing" else self.notes
                    result = self.run_bump(*flags, "0.0.2", "--date", "2026-11-11", "--notes", str(path))
                    self.assertEqual(result.returncode, 1, result.stdout)
                    self.assertIn(message, result.stderr)
                    self.assertEqual(self.contents(), original)

    def test_notes_argument_is_required(self) -> None:
        original = self.contents()
        env = {**os.environ, "GIT_CEILING_DIRECTORIES": self.tmp.name}
        result = subprocess.run(
            [str(self.script), "--date", "2026-11-11", "0.0.2"],
            cwd=self.tmp.name, capture_output=True, text=True, timeout=10, check=False, env=env,
        )
        self.assertEqual(result.returncode, 2)
        self.assertIn("--notes", result.stderr)
        self.assertEqual(self.contents(), original)

    def test_rejects_invalid_and_non_increasing_versions_without_writing(self) -> None:
        original = self.contents()
        for version in (
            "0.0.1", "0.0.0", "v0.0.2", "0.0.2-rc1", "0.0.2-rc", "0.0.2-rc.0", "0.0.2-rc.01", "0.0.2-RC.1", "0.0.2-beta.1",
            "v0.0.2-rc.1", "0.00.2", "0.0.2.1", "0.0", "-1.0.0", "0.0.2\nproject(other VERSION 1.0.0)", "0.0.2-rc.1\n",
        ):
            with self.subTest(version=version):
                result = self.run_bump(version, "--date", "2026-11-11")
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(self.contents(), original)

    def test_rejects_bad_date_before_editing(self) -> None:
        original = self.contents()
        for bad in ("2026-02-30", "2026-2-1", "2026-11-11T12:00", "not-a-date"):
            with self.subTest(date=bad):
                result = self.run_bump("0.0.2", "--date", bad)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(self.contents(), original)

    def test_invalid_xml_never_partially_updates_cmake(self) -> None:
        self.meta.write_text("<component><invalid>", encoding="utf-8")
        original = self.contents()
        result = self.run_bump("0.0.2", "--date", "2026-11-11")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("invalid AppStream XML", result.stderr)
        self.assertEqual(self.contents(), original)

    def test_rejects_unsupported_layout_and_newer_prior_release(self) -> None:
        content = self.meta.read_text(encoding="utf-8")
        content = content.replace(
            '  <content_rating type="oars-1.1"/>',
            '  <releases><release version="0.0.9" date="2026-11-11" /></releases>\n'
            '  <content_rating type="oars-1.1"/>',
        )
        self.meta.write_text(content, encoding="utf-8")
        original = self.contents()
        self.assertNotEqual(self.run_bump("0.0.8", "--date", "2026-11-12").returncode, 0)
        self.assertNotEqual(self.run_bump("0.0.10", "--date", "2026-11-12").returncode, 0)
        self.assertEqual(self.contents(), original)

    def test_refuses_missing_file_and_malformed_project_line(self) -> None:
        original_meta = self.meta.read_bytes()
        self.cmake.write_text("project(kinefin VERSION broken LANGUAGES CXX)\n", encoding="utf-8")
        result = self.run_bump("0.0.2", "--date", "2026-11-11")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(self.meta.read_bytes(), original_meta)
        self.cmake.unlink()
        self.assertNotEqual(self.run_bump("0.0.2", "--date", "2026-11-11").returncode, 0)

    def test_refuses_a_version_not_above_the_newest_tag(self) -> None:
        for tag in ("v0.0.5", "v0.0.10"):
            self.git("tag", tag)
        original = self.contents()
        for version in ("0.0.2", "0.0.9"):
            with self.subTest(version=version):
                result = self.run_bump(version, "--date", "2026-11-11")
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("the newest release tag v0.0.10", result.stderr)
                self.assertIn("git fetch --tags", result.stderr)
                self.assertEqual(self.contents(), original)
        dry = self.run_bump("--dry-run", "0.0.3", "--date", "2026-11-11")
        self.assertNotEqual(dry.returncode, 0)
        self.assertEqual(dry.stdout, "")
        self.assertEqual(self.run_bump("0.0.11", "--date", "2026-11-11").returncode, 0)

    def test_refuses_an_existing_tag_without_writing(self) -> None:
        self.git("tag", "v0.0.2")
        original = self.contents()
        result = self.run_bump("0.0.2", "--date", "2026-11-11")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("tag v0.0.2 already exists", result.stderr)
        self.assertEqual(self.contents(), original)

    def test_ignores_tags_that_are_not_versions(self) -> None:
        for tag in ("v1.2", "vfoo", "x1.0.0", "v2.0.0-rc1", "v2.0.0-rc.0", "v2.0.0-beta.1", "v01.0.0"):
            self.git("tag", tag)
        result = self.run_bump("0.0.2", "--date", "2026-11-11")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"project(kinefin VERSION 0.0.2", self.cmake.read_bytes())

    def bump_all(self, *versions: str) -> None:
        for version in versions:
            result = self.run_bump(version, "--date", "2026-11-11")
            self.assertEqual(result.returncode, 0, (version, result.stderr))

    def verifies(self, tag: str) -> bool:
        """Whether the verifier of the copied checkout accepts the sources for tag."""
        env = {**os.environ, "GIT_CEILING_DIRECTORIES": self.tmp.name}
        result = subprocess.run(
            [sys.executable, "-I", str(self.root / "build/release/verify_release.py"), tag],
            cwd=self.tmp.name, capture_output=True, text=True, timeout=10, check=False, env=env,
        )
        return result.returncode == 0

    def test_first_candidate_sets_cmake_and_adds_a_development_entry(self) -> None:
        self.bump_all("0.0.2")
        old_cmake = self.cmake.read_bytes()
        result = self.run_bump("0.1.0-rc.1", "--date", "2026-11-18")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0.0.2 -> 0.1.0-rc.1", result.stdout)
        self.assertIn("v0.1.0-rc.1", result.stdout)
        # CMake takes the numeric core, never the suffix
        self.assertEqual(self.cmake.read_bytes(), old_cmake.replace(b"VERSION 0.0.2", b"VERSION 0.1.0"))
        releases = self.releases()
        self.assertEqual([(r.get("version"), r.get("type")) for r in releases], [("0.1.0-rc.1", "development"), ("0.0.2", None)])
        self.assertEqual(releases[0].get("date"), "2026-11-18")
        self.assertIn(b'    <release version="0.1.0-rc.1" date="2026-11-18" type="development">\n      <description>\n', self.meta.read_bytes())
        self.assertEqual(self.description(releases[0]), [("p", "Notes of the release.")])
        self.assertTrue(self.verifies("v0.1.0-rc.1"))

    def test_next_candidate_leaves_cmake_and_stacks_above_the_first(self) -> None:
        self.bump_all("0.0.2", "0.1.0-rc.1")
        cmake = self.cmake.read_bytes()
        result = self.run_bump("0.1.0-rc.2", "--date", "2026-11-12")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0.1.0-rc.1 -> 0.1.0-rc.2", result.stdout)
        self.assertEqual(self.cmake.read_bytes(), cmake)
        self.assertEqual([(r.get("version"), r.get("type")) for r in self.releases()], [
            ("0.1.0-rc.2", "development"), ("0.1.0-rc.1", "development"), ("0.0.2", None),
        ])
        self.assertTrue(self.verifies("v0.1.0-rc.2"))

    def test_dry_run_of_a_candidate_prints_the_development_entry_and_writes_nothing(self) -> None:
        original = self.contents()
        result = self.run_bump("--dry-run", "0.1.0-rc.1", "--date", "2026-11-18")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('+    <release version="0.1.0-rc.1" date="2026-11-18" type="development">', result.stdout)
        self.assertIn("+project(kinefin VERSION 0.1.0 LANGUAGES CXX)", result.stdout)
        self.assertEqual(self.contents(), original)

    def test_release_replaces_its_candidates_and_keeps_cmake(self) -> None:
        self.bump_all("0.0.2", "0.1.0-rc.1", "0.1.0-rc.2")
        cmake = self.cmake.read_bytes()
        self.notes.write_text("Notes of the release itself.\n\n- Final item\n", encoding="utf-8")
        result = self.run_bump("0.1.0", "--date", "2026-11-20")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0.1.0-rc.2 -> 0.1.0", result.stdout)
        self.assertEqual(self.cmake.read_bytes(), cmake)
        releases = self.releases()
        self.assertEqual([(r.get("version"), r.get("type"), r.get("date")) for r in releases], [
            ("0.1.0", None, "2026-11-20"), ("0.0.2", None, "2026-11-11"),
        ])
        self.assertEqual(self.description(releases[0]), [("p", "Notes of the release itself."), ("ul", ["Final item"])])
        raw = self.meta.read_bytes()
        self.assertNotIn(b"-rc.", raw)
        self.assertNotIn(b"development", raw)
        # The notes of the candidates went with them: only the entry of 0.0.2 has the default notes
        self.assertEqual(raw.count(b"<p>Notes of the release.</p>"), 1)
        self.assertTrue(self.verifies("v0.1.0"))

    def test_release_removes_candidate_entries_of_any_layout(self) -> None:
        self.bump_all("0.0.2", "0.1.0-rc.1")
        text = self.meta.read_text(encoding="utf-8")
        text, count = re.subn(
            r'    <release version="0.1.0-rc.1" [^>]*>.*?    </release>\n',
            '    <release version="0.1.0-rc.1" date="2026-11-11" type="development" />\n', text, flags=re.DOTALL,
        )
        self.assertEqual(count, 1)
        self.meta.write_text(text, encoding="utf-8")
        self.assertEqual(self.run_bump("0.1.0", "--date", "2026-11-20").returncode, 0)
        self.assertEqual([r.get("version") for r in self.releases()], ["0.1.0", "0.0.2"])
        self.assertTrue(self.verifies("v0.1.0"))

    def test_release_refuses_a_candidate_entry_it_cannot_remove(self) -> None:
        self.bump_all("0.1.0-rc.1")
        self.meta.write_text(
            self.meta.read_text(encoding="utf-8").replace('    <release version="0.1.0-rc.1"', '  <release version="0.1.0-rc.1"'),
            encoding="utf-8",
        )
        original = self.contents()
        result = self.run_bump("0.1.0", "--date", "2026-11-20")
        self.assertEqual(result.returncode, 1)
        self.assertIn("unsupported layout of the AppStream release 0.1.0-rc.1", result.stderr)
        self.assertEqual(self.contents(), original)

    def test_candidates_of_another_version_refuse_every_bump(self) -> None:
        self.bump_all("0.0.2", "0.1.0-rc.1")
        original = self.contents()
        # The two files agree on 0.1.0: a release of another version cannot take its place
        for version in ("0.2.0", "0.2.0-rc.1", "0.3.0"):
            with self.subTest(version=version):
                result = self.run_bump(version, "--date", "2026-11-20")
                self.assertEqual(result.returncode, 1)
                self.assertIn(f"AppStream has the candidates 0.1.0-rc.1 of another version than {version}", result.stderr)
                self.assertEqual(self.contents(), original)

    def test_candidates_above_a_lower_cmake_are_refused(self) -> None:
        self.bump_all("0.1.0-rc.1")
        self.cmake.write_text(self.cmake.read_text(encoding="utf-8").replace("VERSION 0.1.0", "VERSION 0.0.1"), encoding="utf-8")
        original = self.contents()
        for version in ("0.1.0-rc.2", "0.1.0"):
            with self.subTest(version=version):
                result = self.run_bump(version, "--date", "2026-11-20")
                self.assertEqual(result.returncode, 1)
                self.assertIn("CMake is 0.0.1, below 0.1.0, but AppStream already has the candidates 0.1.0-rc.1", result.stderr)
                self.assertEqual(self.contents(), original)

    def test_candidate_of_a_released_or_older_version_refused(self) -> None:
        self.bump_all("0.1.0")
        original = self.contents()
        for version in ("0.1.0-rc.1", "0.1.0-rc.2", "0.0.9-rc.1", "0.0.1-rc.1"):
            with self.subTest(version=version):
                result = self.run_bump(version, "--date", "2026-11-20")
                self.assertEqual(result.returncode, 1)
                self.assertIn("AppStream already has release 0.1.0 newer than or equal to", result.stderr)
                self.assertEqual(self.contents(), original)

    def test_candidate_of_the_cmake_version_without_a_candidate_on_top_refused(self) -> None:
        # The skeleton has CMake 0.0.1 and no history: 0.0.1 is the version the sources have, not one still to come
        original = self.contents()
        result = self.run_bump("0.0.1-rc.1", "--date", "2026-11-20")
        self.assertEqual(result.returncode, 1)
        self.assertIn("candidate 0.0.1-rc.1 cannot follow CMake 0.0.1", result.stderr)
        self.assertEqual(self.contents(), original)

    def test_candidate_not_above_the_candidates_on_top_refused(self) -> None:
        self.bump_all("0.1.0-rc.1", "0.1.0-rc.2")
        original = self.contents()
        for version in ("0.1.0-rc.2", "0.1.0-rc.1"):
            with self.subTest(version=version):
                result = self.run_bump(version, "--date", "2026-11-20")
                self.assertEqual(result.returncode, 1)
                self.assertIn("newer than or equal to", result.stderr)
                self.assertEqual(self.contents(), original)

    def test_refuses_an_existing_candidate_tag_without_writing(self) -> None:
        self.git("tag", "v0.1.0-rc.1")
        original = self.contents()
        for flags in ((), ("--dry-run",)):
            with self.subTest(flags=flags):
                result = self.run_bump(*flags, "0.1.0-rc.1", "--date", "2026-11-20")
                self.assertEqual(result.returncode, 1)
                self.assertIn("tag v0.1.0-rc.1 already exists", result.stderr)
                self.assertEqual(self.contents(), original)

    def test_candidate_tag_guard_follows_the_release_order(self) -> None:
        for tag in ("v0.0.5", "v0.2.0-rc.3"):
            self.git("tag", tag)
        original = self.contents()
        # The core must be above the newest release tag; the number above the candidates of its core
        for version, message in (
            ("0.0.4-rc.1", "is not above the newest release tag v0.0.5"),
            ("0.0.5-rc.1", "is not above the newest release tag v0.0.5"),
            ("0.2.0-rc.2", "is not above the release candidate v0.2.0-rc.3"),
        ):
            with self.subTest(version=version):
                result = self.run_bump(version, "--date", "2026-11-20")
                self.assertEqual(result.returncode, 1)
                self.assertIn(message, result.stderr)
                self.assertIn("git fetch --tags", result.stderr)
                self.assertEqual(self.contents(), original)
        self.assertEqual(self.run_bump("0.2.0-rc.4", "--date", "2026-11-20").returncode, 0)

    def test_a_release_ignores_the_candidate_tags_of_higher_versions(self) -> None:
        self.git("tag", "v0.5.0-rc.1")
        self.assertEqual(self.run_bump("0.0.2", "--date", "2026-11-11").returncode, 0)

    def test_release_after_its_candidates_passes_the_tag_guard_with_the_candidate_tags(self) -> None:
        self.bump_all("0.1.0-rc.1", "0.1.0-rc.2")
        self.git("tag", "v0.1.0-rc.1")
        self.git("tag", "v0.1.0-rc.2")
        self.assertEqual(self.run_bump("0.1.0", "--date", "2026-11-20").returncode, 0)

    def test_fails_outside_a_git_checkout(self) -> None:
        shutil.rmtree(self.root / ".git")
        original = self.contents()
        for flags in ((), ("--dry-run",)):
            with self.subTest(flags=flags):
                result = self.run_bump(*flags, "0.0.2", "--date", "2026-11-11")
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("could not read the commit the bump sits on", result.stderr)
                self.assertEqual(self.contents(), original)


if __name__ == "__main__":
    unittest.main()
