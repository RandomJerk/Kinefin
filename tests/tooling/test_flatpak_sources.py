# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fail-closed, network-free regression tests for Flatpak source pinning."""

from __future__ import annotations

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


SOURCE = Path(__file__).resolve().parents[2]
MANIFEST = "build/flatpak/io.github.the_beper.Kinefin.yml"
VERIFIER = "build/release/verify_flatpak_sources.py"


class FlatpakSourcesTest(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "checkout with spaces"
        for file in (MANIFEST, VERIFIER):
            dest = self.root / file
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(SOURCE / file, dest)
        self.manifest = self.root / MANIFEST

    def run_verify(self, *args: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [sys.executable, "-I", str(self.root / VERIFIER), *args],
            cwd=self.root.parent, capture_output=True, text=True,
            check=False, timeout=10,
        )

    def replace(self, old: str, new: str) -> None:
        contents = self.manifest.read_text(encoding="utf-8")
        self.assertIn(old, contents)
        self.manifest.write_text(contents.replace(old, new, 1), encoding="utf-8")

    def fails(self, message: str, *args: str) -> None:
        process = self.run_verify(*args)
        self.assertNotEqual(process.returncode, 0, process.stdout)
        self.assertIn(message, process.stderr)

    def test_local_sources_valid_from_any_directory_and_read_only(self) -> None:
        original = self.manifest.read_bytes()
        result = self.run_verify()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("8 immutable or approved local sources", result.stdout)
        self.assertEqual(self.manifest.read_bytes(), original)

    def test_the_kinefin_module_builds_the_checkout_not_a_git_source(self) -> None:
        self.replace(
            "      - type: dir\n        path: ../..\n        skip: [.git, dist]",
            "      - type: git\n        url: https://github.com/the-beper/Kinefin.git\n        tag: v0.0.2\n        commit: " + "a" * 40,
        )
        self.fails("the Kinefin module builds the checked-out tree")

    def test_local_directory_source_is_not_allowed_in_dependencies(self) -> None:
        self.replace("          - type: git\n            url: https://github.com/haasn/libplacebo.git", "          - type: dir\n            path: ../..\n            skip: [.git, dist]\n          - type: git\n            url: https://github.com/haasn/libplacebo.git")
        self.fails("local directory sources are permitted only")

    def test_directory_path_and_skip_must_match_exact_local_checkout(self) -> None:
        self.replace("        path: ../..", "        path: ../../..")
        self.fails("local directory sources are permitted only")

    def test_missing_and_mutable_git_commits_rejected_even_with_tag(self) -> None:
        original = self.manifest.read_text(encoding="utf-8")
        old = "commit: 275f7dea27924cdd34ab2e6c20e448b6bc4fab65"
        self.assertIn(old, original)
        for bad in ("", "main", "a" * 39, "A" * 40, "0" * 40):
            with self.subTest(commit=bad):
                self.manifest.write_text(original.replace(old, "commit: " + bad), encoding="utf-8")
                self.fails("missing value for commit" if not bad else "Git sources need a full, nonzero lowercase commit ID")

    def test_nested_modules_are_audited(self) -> None:
        self.replace("commit: 275f7dea27924cdd34ab2e6c20e448b6bc4fab65", "commit: master")
        self.fails("Git sources need a full, nonzero lowercase commit ID")

    def test_missing_invalid_or_uppercase_sha256_rejected(self) -> None:
        original = self.manifest.read_text(encoding="utf-8")
        old = "sha256: bcfebbfa2b65a6d88dc97ea18117831072373e38b5785a2afb874ed4df5070dd"
        self.assertIn(old, original)
        for bad in ("", "latest", "a" * 63, "A" * 64, "0" * 64):
            with self.subTest(sha=bad):
                self.manifest.write_text(original.replace(old, "sha256: " + bad), encoding="utf-8")
                self.fails("missing value for sha256" if not bad else "downloaded sources require a nonzero lowercase SHA-256")

    def test_file_sources_are_audited_not_just_archives(self) -> None:
        self.replace("sha256: 6ff5f56a0edd8248073446e5cc038f47d4b17c46b6af43cf438123d0ac911189", "sha256: absent")
        self.fails("downloaded sources require a nonzero lowercase SHA-256")

    def test_non_https_or_ambiguous_source_url_rejected(self) -> None:
        original = self.manifest.read_text(encoding="utf-8")
        old = "https://github.com/haasn/libplacebo.git"
        for new in (
            "http://github.com/haasn/libplacebo.git", "https://user:password@github.com/haasn/libplacebo.git",
            "https://github.com/haasn/libplacebo.git?branch=main", "https://github.com:443/haasn/libplacebo.git",
            "file:///tmp/checkout",
        ):
            with self.subTest(url=new):
                self.manifest.write_text(original.replace(old, new), encoding="utf-8")
                self.fails("source URL must be an unambiguous HTTPS URL")

    def test_mutable_branch_and_unknown_options_fail_closed(self) -> None:
        self.replace("        commit: 275f7dea27924cdd34ab2e6c20e448b6bc4fab65", "        branch: main")
        self.fails("unreviewed source property branch")

    def test_unknown_source_type_fails_closed(self) -> None:
        self.replace("      - type: archive", "      - type: extra-data")
        self.fails("unsupported source entry")

    def test_unsupported_sources_mapping_fails_closed(self) -> None:
        self.replace("    sources:\n", "    sources: *remote\n")
        self.fails("YAML anchors, aliases and merges are not supported")

    def test_yaml_merge_anchors_outside_sources_are_rejected(self) -> None:
        self.replace("  - name: qtkeychain\n", "  - name: qtkeychain\n    <<: *unknown")
        self.fails("YAML anchors, aliases and merges are not supported")

    def test_duplicate_source_keys_fail_closed(self) -> None:
        self.replace("            commit: 275f7dea27924cdd34ab2e6c20e448b6bc4fab65", "            commit: 275f7dea27924cdd34ab2e6c20e448b6bc4fab65\n            commit: " + "b" * 40)
        self.fails("duplicate commit")

    def test_missing_application_source_is_rejected(self) -> None:
        self.replace("      - type: dir\n        path: ../..\n        skip: [.git, dist]", "      # application source missing")
        self.fails("expected exactly one approved Kinefin application source")


if __name__ == "__main__":
    unittest.main()
