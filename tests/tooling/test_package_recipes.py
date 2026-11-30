# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contract tests for the native packages (build/package/): the recipes take the version and the mpvqt pin from CMakeLists.txt, list a package for every dependency of CMake and of the QML, hold Qt to its minor version, a package file list is judged as test-package.sh needs, and the Packages workflow stays read-only, outside the required checks and on the action pins of the other workflows."""

from __future__ import annotations

from datetime import datetime, timezone
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

from test_release_flatpak_workflow import matrix_rows, needs_of, permissions_of, run_of, split_jobs, steps_of, with_of, without_comments

ROOT = Path(__file__).resolve().parents[2]
PACKAGE = ROOT / "build/package"
sys.path.insert(0, str(PACKAGE))
import recipes  # noqa: E402
import verify_release  # noqa: E402

CMAKE = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
SPEC = (PACKAGE / "rpm/kinefin.spec").read_text(encoding="utf-8")
CONTROL = (PACKAGE / "deb/debian/control").read_text(encoding="utf-8")
RULES = (PACKAGE / "deb/debian/rules").read_text(encoding="utf-8")
PKGBUILD = (PACKAGE / "arch/PKGBUILD.in").read_text(encoding="utf-8")
BUILD_SCRIPT = (PACKAGE / "build-package.sh").read_text(encoding="utf-8")
TEST_SCRIPT = (PACKAGE / "test-package.sh").read_text(encoding="utf-8")
WORKFLOWS = ROOT / ".github/workflows"
WORKFLOW = (WORKFLOWS / "packages.yml").read_text(encoding="utf-8")
FORMATS = ("rpm", "deb", "arch")
QT_BASE = ("qt6-qtbase-devel", "qt6-base-dev", "qt6-base")
QT_DECLARATIVE = ("qt6-qtdeclarative-devel", "qt6-declarative-dev", "qt6-declarative")
QT_PRIVATE = ("qt6-qtbase-private-devel", "qt6-base-private-dev", "qt6-base")

# The package each find_package of the root CMakeLists.txt needs at build time, as rpm, deb and Arch name it (None: a tool the format's build environment always has). A new find_package or component fails the test until it is added here and to the recipes
BUILD_PACKAGES = {
    "ECM": ("extra-cmake-modules",) * 3,
    **{f"Qt6 {component}": QT_BASE for component in ("Core", "Gui", "Widgets", "DBus", "Network")},
    **{f"Qt6 {component}": QT_DECLARATIVE for component in ("Quick", "Qml", "QuickControls2")},
    "Qt6 WebSockets": ("qt6-qtwebsockets-devel", "qt6-websockets-dev", "qt6-websockets"),
    **{f"Qt6 {component}": QT_PRIVATE for component in ("WaylandClient", "WaylandClientPrivate")},
    "Qt6 WaylandScannerTools": ("qt6-qtbase-devel", "qt6-base-dev-tools", "qt6-base"),
    "OpenSSL": ("openssl-devel", "libssl-dev", "openssl"),
    "KF6 Config": ("kf6-kconfig-devel", "libkf6config-dev", "kconfig"),
    "KF6 ColorScheme": ("kf6-kcolorscheme-devel", "libkf6colorscheme-dev", "kcolorscheme"),
    "KF6 CoreAddons": ("kf6-kcoreaddons-devel", "libkf6coreaddons-dev", "kcoreaddons"),
    "KF6 I18n": ("kf6-ki18n-devel", "libkf6i18n-dev", "ki18n"),
    "KF6 DBusAddons": ("kf6-kdbusaddons-devel", "libkf6dbusaddons-dev", "kdbusaddons"),
    "KF6 WindowSystem": ("kf6-kwindowsystem-devel", "libkf6windowsystem-dev", "kwindowsystem"),
    "KF6 Kirigami": ("kf6-kirigami-devel", "libkirigami-dev", "kirigami"),
    "KF6 JobWidgets": ("kf6-kjobwidgets-devel", "libkf6jobwidgets-dev", "kjobwidgets"),
    "KF6 Notifications": ("kf6-knotifications-devel", "libkf6notifications-dev", "knotifications"),
    "Qt6Keychain": ("qtkeychain-qt6-devel", "qtkeychain-qt6-dev", "qtkeychain-qt6"),
    "SDL3": ("SDL3-devel", "libsdl3-dev", "sdl3"),
    "Python3": ("python3", "python3", "python"),
    "Gettext": ("gettext", "gettext", None),
    # mpvqt's own find_package, not one of the root CMakeLists.txt
    "Libmpv": ("mpv-devel", "libmpv-dev", "mpv"),
}

# The package each QML module that the QML imports (and the Quick Controls style that main.cpp sets) needs at run time
RUNTIME_PACKAGES = {
    **{module: ("qt6-qtdeclarative", f"qml6-module-{module.lower().replace('.', '-')}", "qt6-declarative")
       for module in ("QtQuick", "QtQuick.Controls", "QtQuick.Dialogs", "QtQuick.Layouts", "QtQuick.Shapes", "QtQuick.Templates")},
    "org.kde.kirigami": ("kf6-kirigami", "qml6-module-org-kde-kirigami", "kirigami"),
    **{f"org.kde.kirigamiaddons.{part}": ("kf6-kirigami-addons", f"qml6-module-org-kde-kirigamiaddons-{part}", "kirigami-addons")
       for part in ("components", "delegates", "formcard")},
    "org.kde.coreaddons": ("kf6-kcoreaddons", "qml6-module-org-kde-coreaddons", "kcoreaddons"),
    "org.kde.desktop": ("kf6-qqc2-desktop-style", "qml6-module-org-kde-desktop", "qqc2-desktop-style"),
}


def cmake_dependencies() -> set[str]:
    """The packages, and the components of Qt6 and KF6, of the top-level find_package calls (the indented ones of the tests are left out)."""
    found = set()
    for name, rest in re.findall(r"^find_package\((\w+)([^)]*)\)", CMAKE, flags=re.MULTILINE):
        if name in ("Qt6", "KF6"):
            components = rest.split("COMPONENTS", 1)[1].split()
            found |= {f"{name} {component}" for component in components if component not in ("REQUIRED", "QUIET", "CONFIG")}
        else:
            found.add(name)
    return found


def qml_modules() -> set[str]:
    modules = set()
    for path in (ROOT / "src").rglob("*.qml"):
        modules |= set(re.findall(r"^import ([A-Za-z][\w.]*)", path.read_text(encoding="utf-8"), flags=re.MULTILINE))
    if re.search(r'QQuickStyle::setStyle\(QStringLiteral\("org\.kde\.desktop"\)\)', (ROOT / "src/main.cpp").read_text(encoding="utf-8")):
        modules.add("org.kde.desktop")
    return modules


def rpm_tags(tag: str) -> set[str]:
    return set(re.findall(rf"^{tag}:\s+(\S+)", SPEC, flags=re.MULTILINE))


def deb_field(paragraph_start: str, field: str) -> set[str]:
    """The package names of a relation field of the control paragraph that starts with `paragraph_start`, versions and alternatives dropped."""
    paragraph = next(text for text in re.split(r"\n\s*\n", CONTROL) if re.search(rf"^{paragraph_start}", text, flags=re.MULTILINE))
    value = re.search(rf"^{field}:(.*(?:\n[ \t].*)*)", paragraph, flags=re.MULTILINE).group(1)
    return {item.split()[0] for relation in value.split(",") for item in relation.split("|") if item.strip()}


def arch_array(name: str) -> set[str]:
    return {token.strip("'\"") for token in re.search(rf"^{name}=\(([^)]*)\)", PKGBUILD, flags=re.MULTILINE).group(1).split()}


BUILD_SETS = dict(zip(FORMATS, (rpm_tags("BuildRequires"), deb_field("Source:", "Build-Depends"), arch_array("depends") | arch_array("makedepends"))))
RUNTIME_SETS = dict(zip(FORMATS, (rpm_tags("Requires"), deb_field("Package:", "Depends"), arch_array("depends"))))


class RecipeSourcesTest(unittest.TestCase):
    def test_the_version_and_the_pin_are_those_of_cmake_and_the_flatpak(self) -> None:
        self.assertEqual(recipes.version(CMAKE), verify_release.project_version(CMAKE))
        manifest = (ROOT / "build/flatpak/io.github.the_beper.Kinefin.yml").read_text(encoding="utf-8")
        pinned = re.findall(r"url: (https://download\.kde\.org/stable/mpvqt/\S+)\n\s+sha256: ([0-9a-f]{64})", manifest)
        self.assertEqual(pinned, [recipes.mpvqt(CMAKE)])

    def test_the_mpvqt_pin_must_be_one(self) -> None:
        url, sha256 = recipes.mpvqt(CMAKE)
        line = f'set(KINEFIN_MPVQT_URL "{url}"'
        for cmake in (CMAKE.replace(line, "set(KINEFIN_MPVQT_URL"), CMAKE + f"\n{line}\n", CMAKE.replace(sha256, "f" * 64, 1) + f"\n    URL_HASH SHA256={sha256}\n"):
            with self.subTest(cmake=cmake[-80:]), self.assertRaises(recipes.RecipeError):
                recipes.mpvqt(cmake)

    def test_the_recipes_carry_no_copy_of_the_version_or_the_mpvqt_pin(self) -> None:
        url, sha256 = recipes.mpvqt(CMAKE)
        mpvqt_version = re.search(r"-([0-9.]+)\.tar\.xz$", url).group(1)
        copies = (recipes.version(CMAKE), sha256, url.rsplit("/", 1)[1], mpvqt_version)
        paths = [path for path in PACKAGE.rglob("*") if path.is_file() and path.suffix != ".pyc" and path.name != "recipes.py"] + [WORKFLOWS / "packages.yml"]
        for path in paths:
            text = path.read_text(encoding="utf-8")
            for copy in copies:
                with self.subTest(path=path.relative_to(ROOT).as_posix(), copy=copy):
                    self.assertNotIn(copy, text)

    def test_the_spec_takes_both_from_the_build_script(self) -> None:
        self.assertRegex(SPEC, r"(?m)^Version:\s+%\{kinefin_version\}$")
        self.assertRegex(SPEC, r"(?m)^Source0:\s+kinefin-%\{version\}\.tar\.gz$")
        self.assertRegex(SPEC, r"(?m)^Source1:\s+%\{mpvqt_url\}$")
        self.assertIn("-DKINEFIN_MPVQT_URL=file://%{SOURCE1}", SPEC)
        self.assertIn("version=$(recipes version)", BUILD_SCRIPT)
        self.assertIn('--define "kinefin_version $version" --define "mpvqt_url $(recipes mpvqt-url)"', BUILD_SCRIPT)

    def test_the_generated_pkgbuild_carries_the_pins_of_cmake(self) -> None:
        url, sha256 = recipes.mpvqt(CMAKE)
        name = url.rsplit("/", 1)[1]
        text = recipes.pkgbuild(CMAKE, PKGBUILD, "e" * 64)
        self.assertRegex(text, rf"(?m)^pkgver={re.escape(recipes.version(CMAKE))}$")
        self.assertIn(f'source=("kinefin-$pkgver.tar.gz" "{url}")', text)
        self.assertIn(f'noextract=("{name}")', text)
        self.assertIn(f"sha256sums=('{'e' * 64}' '{sha256}')", text)
        self.assertIn(f'-DKINEFIN_MPVQT_URL="file://$srcdir/{name}"', text)
        self.assertNotRegex(text, recipes.PLACEHOLDER)

    def test_a_placeholder_without_a_value_fails(self) -> None:
        with self.assertRaises(recipes.RecipeError):
            recipes.pkgbuild(CMAKE, PKGBUILD + "\n# @UNKNOWN@\n", "e" * 64)

    def test_the_debian_changelog_carries_the_version(self) -> None:
        when = datetime(2026, 11, 29, 12, 0, tzinfo=timezone.utc)
        text = recipes.deb_changelog(CMAKE, CONTROL, when)
        lines = text.splitlines()
        self.assertEqual(lines[0], f"kinefin ({recipes.version(CMAKE)}-1) unstable; urgency=medium")
        self.assertEqual(lines[-1], f" -- {recipes.maintainer(CONTROL)}  Sun, 29 Nov 2026 12:00:00 +0000")
        self.assertIn("Source: kinefin\n", CONTROL)

    def test_the_deb_build_passes_the_local_mpvqt_tarball(self) -> None:
        self.assertIn("KINEFIN_MPVQT_TARBALL=$mpvqt dpkg-buildpackage", BUILD_SCRIPT)
        self.assertIn("-DKINEFIN_MPVQT_URL=file://$(KINEFIN_MPVQT_TARBALL)", RULES)

    def test_every_recipe_unpacks_mpvqt_and_requires_the_wayland_features(self) -> None:
        # Debian's cmake build system turns FetchContent off, which would skip the unpack and the patch of the local tarball
        for name, text in (("spec", SPEC), ("rules", RULES), ("PKGBUILD", PKGBUILD)):
            for flag in ("-DBUILD_TESTING=OFF", "-DKINEFIN_REQUIRE_WAYLAND_FEATURES=ON", "-DFETCHCONTENT_FULLY_DISCONNECTED=OFF"):
                with self.subTest(recipe=name, flag=flag):
                    self.assertIn(flag, text)


@unittest.skipUnless(shutil.which("git"), "needs git")
class SourceTarballTest(unittest.TestCase):
    def test_the_tarball_has_the_tracked_and_unignored_files_only(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / "checkout"
            root.mkdir()

            def git(*args: str) -> None:
                subprocess.run(["git", "-c", "init.defaultBranch=main", "-c", "user.name=test", "-c", "user.email=test@example.invalid", *args],
                               cwd=root, check=True, capture_output=True)

            git("init", "-q")
            (root / ".gitignore").write_text(".env\nbuild/\n", encoding="utf-8")
            (root / "kept.txt").write_text("kept\n", encoding="utf-8")
            (root / "deleted.txt").write_text("deleted\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-q", "-m", "first")
            (root / "deleted.txt").unlink()
            (root / "new.txt").write_text("new\n", encoding="utf-8")
            (root / ".env").write_text("KINEFIN_DEV_PASSWORD=secret\n", encoding="utf-8")
            (root / "build").mkdir()
            (root / "build/output.o").write_text("object\n", encoding="utf-8")

            out = Path(temp) / "out"
            out.mkdir()
            target = recipes.write_source(root, out, "1.2.3")
            self.assertEqual(target, out / "kinefin-1.2.3.tar.gz")
            with tarfile.open(target) as archive:
                members = archive.getmembers()
            self.assertEqual(sorted(member.name for member in members),
                             ["kinefin-1.2.3/.gitignore", "kinefin-1.2.3/kept.txt", "kinefin-1.2.3/new.txt"])
            self.assertEqual({(member.uname, member.uid) for member in members}, {("root", 0)})


class PackageFilesTest(unittest.TestCase):
    LANGS = ("en", "it")

    def complete(self) -> list[str]:
        catalogs = [f"/usr/share/locale/{lang}/LC_MESSAGES/kinefin.mo" for lang in self.LANGS]
        return ["/usr/", "/usr/bin/", *recipes.REQUIRED_FILES, *catalogs, "/usr/lib/.build-id/ab/cdef0123"]

    def test_the_install_set_passes_in_every_listing_form(self) -> None:
        self.assertEqual(recipes.package_problems(self.complete(), self.LANGS), [])
        dpkg = ["." + path for path in self.complete()]
        self.assertEqual(recipes.package_problems(dpkg, self.LANGS), [])

    def test_a_missing_file_or_catalog_fails(self) -> None:
        listing = [path for path in self.complete() if "/it/" not in path and not path.endswith(".notifyrc")]
        self.assertEqual(recipes.package_problems(listing, self.LANGS),
                         ["missing: /usr/share/knotifications6/Kinefin.notifyrc", "missing: /usr/share/locale/it/LC_MESSAGES/kinefin.mo"])

    def test_what_mpvqt_install_rules_would_add_fails(self) -> None:
        leaks = ("/usr/include/MpvQt/mpvabstractitem.h", "/usr/lib64/cmake/MpvQt/MpvQtConfig.cmake",
                 "/usr/lib/x86_64-linux-gnu/cmake/MpvQt/MpvQtTargets.cmake", "/usr/lib/cmake/MpvQt/MpvQtConfig.cmake",
                 "/usr/lib64/libMpvQt.a", "/usr/lib/libMpvQt.so.1", "/usr/lib64/pkgconfig/mpvqt.pc", "/usr/lib64/qt6/metatypes/mpvqt_metatypes.json")
        for leak in leaks:
            with self.subTest(path=leak):
                self.assertEqual(recipes.package_problems([*self.complete(), leak], self.LANGS), [f"forbidden: {leak}"])

    def test_the_smoke_test_checks_the_file_list_with_it(self) -> None:
        self.assertIn("python3 -I /src/build/package/recipes.py check-files || fail", TEST_SCRIPT)


class DependencyTest(unittest.TestCase):
    def test_every_find_package_has_a_build_dependency_in_each_recipe(self) -> None:
        for dependency in sorted(cmake_dependencies() | {"Libmpv"}):
            with self.subTest(dependency=dependency):
                self.assertIn(dependency, BUILD_PACKAGES, "new in CMakeLists.txt: add it to BUILD_PACKAGES and to the three recipes")
                for format_, package in zip(FORMATS, BUILD_PACKAGES[dependency]):
                    if package is not None:
                        self.assertIn(package, BUILD_SETS[format_], f"the {format_} recipe lacks {package}")

    def test_every_qml_module_has_a_runtime_dependency_in_each_recipe(self) -> None:
        modules = qml_modules()
        self.assertIn("org.kde.desktop", modules, "main.cpp no longer sets the org.kde.desktop style: update RUNTIME_PACKAGES")
        for module in sorted(modules):
            with self.subTest(module=module):
                self.assertIn(module, RUNTIME_PACKAGES, "a new QML import: add it to RUNTIME_PACKAGES and to the three recipes")
                for format_, package in zip(FORMATS, RUNTIME_PACKAGES[module]):
                    self.assertIn(package, RUNTIME_SETS[format_], f"the {format_} recipe lacks {package}")

    def test_the_language_names_catalog_is_a_runtime_dependency_of_each_recipe(self) -> None:
        uses = any('i18nd("iso_639-3"' in path.read_text(encoding="utf-8") for path in (ROOT / "src").rglob("*.cpp"))
        self.assertTrue(uses, "no code reads the iso_639-3 catalog any more: drop iso-codes from the three recipes and this test")
        for format_ in FORMATS:
            with self.subTest(format=format_):
                self.assertIn("iso-codes", RUNTIME_SETS[format_], f"the {format_} recipe lacks iso-codes")


class QtMinorTest(unittest.TestCase):
    def test_the_rpm_keeps_the_automatic_private_api_requires(self) -> None:
        self.assertNotRegex(SPEC, r"(?mi)^(AutoReq|AutoReqProv):\s*(no|0)")
        self.assertNotIn("__requires_exclude", SPEC)
        self.assertIn("grep -q '(Qt_[0-9]*\\.[0-9]*_PRIVATE_API)'", TEST_SCRIPT)

    def test_the_deb_bounds_the_qt_libraries_it_uses_privately(self) -> None:
        self.assertIn("${kinefin:QtMinor}", deb_field("Package:", "Depends"))
        self.assertIn("for lib in Gui Qml WaylandClient; do", RULES)
        self.assertIn('dh_gencontrol -- "-Vkinefin:QtMinor=$(qt_depends)"', RULES)
        self.assertIn("grep -q '(<< [0-9]*\\.[0-9]*~)'", TEST_SCRIPT)

    def test_the_arch_package_bounds_qt_base_and_declarative(self) -> None:
        function = PKGBUILD.split("\npackage_kinefin() {\n", 1)[1]
        self.assertIn("for qt in qt6-base qt6-declarative; do", function)
        self.assertIn('pins+=("$qt>=$minor" "$qt<${minor%.*}.$((${minor##*.} + 1))")', function)
        self.assertIn('depends+=("${pins[@]}")', function)
        self.assertNotRegex(PKGBUILD, r"(?m)^package\(\)")
        self.assertIn("grep -q 'qt6-base<'", TEST_SCRIPT)


class PackagesWorkflowTest(unittest.TestCase):
    def setUp(self) -> None:
        self.jobs = split_jobs(WORKFLOW)

    def test_it_reads_only(self) -> None:
        self.assertRegex(WORKFLOW, r"(?m)^permissions: \{\}$")
        self.assertEqual(set(self.jobs), {"package"})
        self.assertEqual(permissions_of(self.jobs["package"]), {"contents": "read"})
        text = without_comments(WORKFLOW)
        for needle in ("ghcr.io", "docker/login-action", "pull-pinned-image", "secrets.", "packages:", "id-token"):
            with self.subTest(needle=needle):
                self.assertNotIn(needle, text)

    def test_the_triggers(self) -> None:
        triggers = WORKFLOW.split("\non:\n", 1)[1].split("\npermissions:", 1)[0]
        self.assertEqual(set(re.findall(r"^  ([a-z_]+):", triggers, flags=re.MULTILINE)), {"pull_request", "push", "schedule", "workflow_dispatch"})
        self.assertRegex(triggers, r"(?m)^  push:\n    branches: \[main\]\n")
        paths = re.findall(r"^    paths:\n((?:      - .*\n)+)", triggers, flags=re.MULTILINE)
        self.assertEqual(len(paths), 2)
        self.assertEqual(paths[0], paths[1], "pull requests and pushes watch the same paths")
        for path in ("build/package/**", "CMakeLists.txt", "data/**", "po/**", "third_party/**", ".github/workflows/packages.yml"):
            with self.subTest(path=path):
                self.assertIn(f'      - "{path}"\n', paths[0])

    def test_each_format_is_built_tested_and_uploaded(self) -> None:
        job = self.jobs["package"]
        self.assertEqual(tuple(row["format"] for row in matrix_rows(job)), FORMATS)
        self.assertRegex(job, r"(?m)^      fail-fast: false$")
        steps = steps_of(job)
        runs = [run_of(step).strip() for step in steps]
        build = runs.index('build/package/build-package.sh "$FORMAT"')
        test = runs.index('build/package/test-package.sh dist/packages/"$FORMAT"/*')
        upload = next(index for index, step in enumerate(steps) if "uses: actions/upload-artifact@" in step)
        self.assertLess(build, test)
        self.assertLess(test, upload)
        self.assertEqual(with_of(steps[upload])["name"], "kinefin-${{ matrix.format }}")
        self.assertEqual(with_of(steps[upload])["path"], "dist/packages/${{ matrix.format }}/")
        self.assertEqual(with_of(steps[upload])["if-no-files-found"], "error")
        self.assertEqual(job.count("actions/checkout@"), job.count("persist-credentials: false"))

    def test_it_uses_only_action_pins_of_the_other_workflows(self) -> None:
        others = "".join(path.read_text(encoding="utf-8") for path in WORKFLOWS.glob("*.yml") if path.name != "packages.yml")
        uses = re.findall(r"uses: (\S+@[0-9a-f]{40})", WORKFLOW)
        self.assertTrue(uses)
        for reference in uses:
            with self.subTest(uses=reference):
                self.assertIn(f"uses: {reference}", others)

    def test_no_required_check_waits_for_it(self) -> None:
        ci = (WORKFLOWS / "ci.yml").read_text(encoding="utf-8")
        self.assertNotIn("packages.yml", ci)
        self.assertNotIn("package", needs_of(split_jobs(ci)["required"]))


if __name__ == "__main__":
    unittest.main()
