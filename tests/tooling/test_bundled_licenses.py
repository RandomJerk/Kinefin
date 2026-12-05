# SPDX-FileCopyrightText: 2026 KuickShare contributors
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""build/appimage/bundled_licenses.py reads pacman's license fields, finds where an AppDir file came from, and explains every file no package installed."""

import importlib.util
import io
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("bundled_licenses", ROOT / "build/appimage/bundled_licenses.py")
bundled = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bundled)


class Expressions(unittest.TestCase):
    def test_lines_apply_together_unless_an_operator_stands_alone(self) -> None:
        self.assertEqual(bundled.expressions(["GPL-3.0-only", "LGPL-3.0-only"]), ["GPL-3.0-only", "LGPL-3.0-only"])
        self.assertEqual(bundled.expressions(["LGPL-2.1-only", "OR", "LGPL-3.0-only"]), ["LGPL-2.1-only OR LGPL-3.0-only"])
        self.assertEqual(bundled.expressions([]), [])

    def test_alternatives(self) -> None:
        self.assertEqual(bundled.alternatives("LGPL-2.1-only OR LGPL-3.0-only"), [["LGPL-2.1-only"], ["LGPL-3.0-only"]])
        self.assertEqual(bundled.alternatives("GPL-2.0-or-later AND 0BSD"), [["GPL-2.0-or-later", "0BSD"]])
        self.assertEqual(bundled.alternatives("GPL-3.0-or-later WITH GCC-exception-3.1"), [["GPL-3.0-or-later"]])

    def test_parentheses_are_refused(self) -> None:
        with self.assertRaises(bundled.BundleError):
            bundled.alternatives("(MIT OR Apache-2.0) AND Zlib")

    def test_arch_names_from_before_spdx(self) -> None:
        self.assertEqual(bundled.alternatives("GPL2"), [["GPL-2.0-only"]])
        self.assertEqual(bundled.alternatives("LGPL"), [["LGPL-2.1-or-later"]])
        self.assertEqual(bundled.alternatives("Apache"), [["Apache-2.0"]])
        self.assertEqual(bundled.alternatives("Apache OR MIT"), [["Apache-2.0"], ["MIT"]])

    def test_the_packaging_url_writes_the_epoch_with_a_dash(self) -> None:
        self.assertEqual(bundled.packaging_url("zlib", "1:1.4-1"), "https://gitlab.archlinux.org/archlinux/packaging/packages/zlib/-/tree/1-1.4-1")
        self.assertEqual(bundled.packaging_url("qt6-base", "6.12.0-5"), "https://gitlab.archlinux.org/archlinux/packaging/packages/qt6-base/-/tree/6.12.0-5")


class Paths(unittest.TestCase):
    def test_candidates(self) -> None:
        self.assertEqual(bundled.candidates("lib/libz.so.1"), ["/usr/lib/libz.so.1"])
        self.assertEqual(bundled.candidates("lib/qt6/plugins/x/y.so"), ["/usr/lib/qt6/plugins/x/y.so"])
        self.assertEqual(bundled.candidates("lib/qt6/translations/qt_it.qm"), ["/usr/share/qt6/translations/qt_it.qm"])
        self.assertEqual(bundled.candidates("share/X11/xkb/rules/evdev"), ["/usr/share/X11/xkb/rules/evdev"])
        self.assertEqual(bundled.candidates("etc/fonts/fonts.conf"), ["/etc/fonts/fonts.conf"])
        self.assertEqual(bundled.candidates("bin/kinefin"), ["/usr/bin/kinefin"])
        self.assertEqual(bundled.candidates("AppRun"), [])

    def test_known_files(self) -> None:
        self.assertEqual(bundled.known("shared/bin/kinefin"), "Kinefin")
        self.assertEqual(bundled.known("share/locale/it/LC_MESSAGES/kinefin.mo"), "Kinefin")
        self.assertEqual(bundled.known("share/knotifications6/Kinefin.notifyrc"), "Kinefin")
        self.assertEqual(bundled.known("share/krunner/dbusplugins/io.github.the_beper.Kinefin.desktop"), "Kinefin")
        self.assertEqual(bundled.known("lib/libmpv.so.2"), "mpv")
        self.assertEqual(bundled.known("lib/sharun-preload/anylinux.so"), "tools")
        self.assertEqual(bundled.known("share/mime/image/png.xml"), "mime")
        self.assertIsNone(bundled.known("lib/sharun-preload/other.so"))
        self.assertIsNone(bundled.known("lib/libsomething.so"))
        self.assertIsNone(bundled.known("share/locale/it/LC_MESSAGES/other.mo"))


class Built(unittest.TestCase):
    def test_a_built_component_is_described_by_its_table_entry_and_the_version_passed(self) -> None:
        field, upstream, source, base = bundled.describe("mpv", "0.42.0")
        self.assertEqual(field, ["GPL-2.0-or-later"])
        self.assertEqual(upstream, "https://mpv.io")
        self.assertEqual(source, "https://github.com/mpv-player/mpv/archive/refs/tags/v0.42.0.tar.gz")
        self.assertEqual(base, "mpv")

    def test_ffmpeg_is_built_gpl_3_and_its_libraries_are_known(self) -> None:
        field, upstream, source, base = bundled.describe("ffmpeg", "9.1")
        self.assertEqual(field, ["GPL-3.0-or-later"])
        self.assertEqual(source, "https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz")
        self.assertEqual(base, "ffmpeg")
        for library in ("lib/libavcodec.so.62", "lib/libavutil.so.60", "lib/libswscale.so.9", "lib/libswresample.so.6"):
            with self.subTest(library=library):
                self.assertEqual(bundled.known(library), "ffmpeg")
        self.assertIsNone(bundled.known("lib/libavahi-client.so.3"))

    def test_the_ca_hook_of_quick_sharun_is_a_tool_file(self) -> None:
        self.assertEqual(bundled.known("bin/01-check-ca-certs.hook"), "tools")

    def test_every_built_component_owns_files_in_known(self) -> None:
        for name in bundled.BUILT:
            with self.subTest(name=name):
                self.assertIn(name, {owner for _, owner in bundled.KNOWN})

    def test_the_arguments_are_the_appdir_and_names_of_built_components(self) -> None:
        for arguments in ([], ["appdir", "mpv"], ["appdir", "unknown=1"], ["appdir", "ffmpeg"]):
            with self.subTest(arguments=arguments), mock.patch.object(sys, "argv", ["bundled_licenses.py", *arguments]), mock.patch("sys.stderr", io.StringIO()):
                self.assertEqual(bundled.main(), 2)


class Owners(unittest.TestCase):
    def test_pacman_lines_are_keyed_by_the_resolved_path(self) -> None:
        output = "/usr/lib/libz.so.1 is owned by zlib 1:1.4-1\nerror: No package owns /x\n/usr/share/a b/c is owned by pkg 2.0-1\n"
        found = bundled.parse_owners(output)
        self.assertEqual(found["/usr/share/a b/c"], ("pkg", "2.0-1"))
        self.assertIn(("zlib", "1:1.4-1"), found.values())
        self.assertEqual(len(found), 2)

    def test_uncovered(self) -> None:
        self.assertEqual(bundled.uncovered({"lib/liblzma.so.5", "lib/other.so"}, {"lib/liblzma.so.*"}), {"lib/other.so"})
        self.assertEqual(bundled.uncovered({"lib/liblzma.so.5"}, {"lib/liblzma.so.*"}), set())


class Trace(unittest.TestCase):
    def appdir(self, folder: str, files: list[str]) -> Path:
        appdir = Path(folder)
        (appdir / "sharun").write_text("sharun", encoding="utf-8")
        for relative in files:
            target = appdir / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(relative, encoding="utf-8")
        return appdir

    def test_a_built_component_needs_the_version_the_build_passed(self) -> None:
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(bundled, "owners", return_value={}):
            appdir = self.appdir(folder, ["lib/libmpv.so.2"])
            with self.assertRaisesRegex(bundled.BundleError, "libmpv.so.2 is part of mpv, whose version the build did not pass"):
                bundled.trace(appdir, {})
            traced = bundled.trace(appdir, {"mpv": "0.42.0"})
            self.assertEqual(traced["mpv"]["version"], {"0.42.0"})
            self.assertEqual(traced["mpv"]["files"], {"lib/libmpv.so.2"})

    def test_unexplained_files_are_listed_up_to_the_limit_and_the_cut_is_marked(self) -> None:
        for count, cut in ((bundled.UNKNOWN_LIMIT, False), (bundled.UNKNOWN_LIMIT + 1, True), (21, False)):
            with self.subTest(count=count), tempfile.TemporaryDirectory() as folder, mock.patch.object(bundled, "owners", return_value={}):
                appdir = self.appdir(folder, [f"lib/unknown{n:03}.so" for n in range(count)])
                with self.assertRaises(bundled.BundleError) as raised:
                    bundled.trace(appdir, {})
                message = str(raised.exception)
                self.assertEqual(message.endswith(" ..."), cut)
                self.assertEqual(message.count(".so"), min(count, bundled.UNKNOWN_LIMIT))


class OwnNoticesOnly(unittest.TestCase):
    def test_only_the_allowed_pairs_pass(self) -> None:
        with mock.patch.object(bundled, "OWN_NOTICES_ONLY", {("pkg", "MIT")}):
            self.assertEqual(bundled.unreviewed("pkg", ["MIT"]), [])
            self.assertEqual(bundled.unreviewed("pkg", ["MIT", "BSD-3-Clause"]), ["BSD-3-Clause"])
            self.assertEqual(bundled.unreviewed("other", ["MIT"]), ["MIT"])

    def test_the_allowlist_holds_pairs_of_package_and_license(self) -> None:
        self.assertTrue(bundled.OWN_NOTICES_ONLY)
        for entry in bundled.OWN_NOTICES_ONLY:
            with self.subTest(entry=entry):
                self.assertEqual(len(entry), 2)
                self.assertNotIn(entry[1], bundled.NO_TEXT)


if __name__ == "__main__":
    unittest.main()
