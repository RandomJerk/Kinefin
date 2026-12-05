# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contract tests for place-leg-file.sh, which takes the one file of a build job's artifact out of the folder of that job."""

from __future__ import annotations

from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "build/release/place-leg-file.sh"
NAME = "refs-x86_64.txt"


class PlaceLegFileTest(unittest.TestCase):
    def setUp(self) -> None:
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.source = self.root / "leg-refs/x86_64"
        self.source.mkdir(parents=True)
        self.destination = self.root / "flatpak-refs"

    def place(self, name: str = NAME, source: Path | None = None) -> subprocess.CompletedProcess[str]:
        return subprocess.run([str(SCRIPT), str(source or self.source), name, str(self.destination)], capture_output=True, text=True, check=False, timeout=20)

    def refused(self, result: subprocess.CompletedProcess[str], code: int = 1) -> None:
        self.assertEqual(result.returncode, code, result.stderr)
        self.assertIn("place-leg-file:", result.stderr)
        # nothing is placed by a refusal
        self.assertFalse(self.destination.exists() and any(self.destination.iterdir()))

    def test_the_one_expected_file_is_moved_into_the_destination(self) -> None:
        (self.source / NAME).write_text("refs", encoding="utf-8")
        result = self.place()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.destination / NAME).read_text(encoding="utf-8"), "refs")
        self.assertEqual(list(self.source.iterdir()), [])

    def test_two_arches_share_the_destination_and_hold_their_own_file(self) -> None:
        other = self.root / "leg-refs/aarch64"
        other.mkdir()
        (self.source / NAME).write_text("x", encoding="utf-8")
        (other / "refs-aarch64.txt").write_text("a", encoding="utf-8")
        self.assertEqual(self.place().returncode, 0)
        self.assertEqual(self.place("refs-aarch64.txt", other).returncode, 0)
        self.assertEqual(sorted(path.name for path in self.destination.iterdir()), ["refs-aarch64.txt", "refs-x86_64.txt"])

    def test_the_file_of_the_other_arch_is_refused(self) -> None:
        # the artifact of the aarch64 job carries the name of the x86_64 file, or the other way round
        (self.source / "refs-aarch64.txt").write_text("a", encoding="utf-8")
        self.refused(self.place())

    def test_a_missing_file_is_refused(self) -> None:
        self.refused(self.place())

    def test_an_extra_file_is_refused_whatever_its_name(self) -> None:
        for extra in ("other.txt", ".hidden", "refs-aarch64.txt"):
            with self.subTest(extra=extra):
                (self.source / NAME).write_text("refs", encoding="utf-8")
                (self.source / extra).write_text("extra", encoding="utf-8")
                self.refused(self.place())
                (self.source / extra).unlink()

    def test_a_file_in_a_subfolder_is_refused(self) -> None:
        # artifact-ids without merge-multiple extracts below a folder named after the artifact
        (self.source / "flatpak-refs-x86_64").mkdir()
        (self.source / "flatpak-refs-x86_64" / NAME).write_text("refs", encoding="utf-8")
        self.refused(self.place())

    def test_a_link_and_a_folder_in_the_place_of_the_file_are_refused(self) -> None:
        target = self.root / "secret"
        target.write_text("secret", encoding="utf-8")
        (self.source / NAME).symlink_to(target)
        self.refused(self.place())
        (self.source / NAME).unlink()
        (self.source / NAME).mkdir()
        self.refused(self.place())

    def test_a_file_that_is_already_there_is_not_replaced(self) -> None:
        self.destination.mkdir()
        (self.destination / NAME).write_text("first", encoding="utf-8")
        (self.source / NAME).write_text("second", encoding="utf-8")
        result = self.place()
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual((self.destination / NAME).read_text(encoding="utf-8"), "first")

    def test_a_missing_download_folder_is_refused(self) -> None:
        self.refused(self.place(source=self.root / "nowhere"))

    def test_a_name_that_is_not_a_plain_file_name_is_refused(self) -> None:
        for name in ("../refs-x86_64.txt", "a/b", "", "-x", ".hidden", "a b"):
            with self.subTest(name=name):
                self.refused(self.place(name), code=2)

    def test_the_wrong_number_of_arguments_prints_the_usage(self) -> None:
        result = subprocess.run([str(SCRIPT), str(self.source)], capture_output=True, text=True, check=False, timeout=20)
        self.assertEqual(result.returncode, 2)
        self.assertIn("usage: place-leg-file.sh", result.stderr)


if __name__ == "__main__":
    unittest.main()
