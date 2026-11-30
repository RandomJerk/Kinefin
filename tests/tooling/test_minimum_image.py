# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The minimum image checks the Qt and KDE Frameworks versions that the root CMakeLists.txt declares as minimums."""

from __future__ import annotations

from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[2]
CMAKE = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
CONTAINERFILE = (ROOT / "build/minimum/Containerfile").read_text(encoding="utf-8")


def declared(pattern: str) -> str:
    """The major.minor that the one line of CMakeLists.txt matching `pattern` declares."""
    found = re.findall(pattern, CMAKE, flags=re.MULTILINE)
    if len(found) != 1:
        raise AssertionError(f"{pattern!r} matches {len(found)} lines of CMakeLists.txt")
    return found[0]


def checked(qt: bool) -> dict[str, str]:
    """The package and major.minor of each version check of the Containerfile (`&& floor <package> <major.minor>`), for the Qt packages or for the others."""
    floors = re.findall(r"^\s+&& floor (\S+) (\d+\.\d+)(?: \\)?$", CONTAINERFILE, flags=re.MULTILINE)
    return {package: version for package, version in floors if package.startswith("qt6-") == qt}


class MinimumImageTest(unittest.TestCase):
    def test_the_image_checks_the_declared_qt(self) -> None:
        qt = declared(r"^find_package\(Qt6 (\d+\.\d+) REQUIRED ")
        self.assertEqual(declared(r"^qt_standard_project_setup\(REQUIRES (\d+\.\d+)\)$"), qt)
        floors = checked(qt=True)
        self.assertIn("qt6-base-dev", floors)
        self.assertEqual(set(floors.values()), {qt})

    def test_the_image_checks_the_declared_frameworks(self) -> None:
        kf = declared(r"^find_package\(KF6 (\d+\.\d+) REQUIRED ")
        self.assertEqual(declared(r"^find_package\(ECM (\d+\.\d+)(?:\.\d+)? REQUIRED "), kf)
        floors = checked(qt=False)
        self.assertLessEqual({"extra-cmake-modules", "libkirigami-dev"}, set(floors))
        self.assertEqual(set(floors.values()), {kf})

    def test_the_checks_run_after_the_install(self) -> None:
        # The function is defined in the RUN that calls it, and a failed check fails the build
        self.assertLess(CONTAINERFILE.index("apt-get install"), CONTAINERFILE.index("RUN floor() {"))
        self.assertIn('return 1 ;; esac; }', CONTAINERFILE)


if __name__ == "__main__":
    unittest.main()
