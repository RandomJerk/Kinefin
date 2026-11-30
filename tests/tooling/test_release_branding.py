# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Portable release-branding tests: do not require Qt, Inkscape or Flatpak."""

from __future__ import annotations

from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "build/release"))
import verify_release_branding as branding  # noqa: E402
import verify_release  # noqa: E402


class BrandingTest(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.svg = self.root / branding.ICON / "scalable/apps" / (branding.APP_ID + ".svg")
        self.desktop = self.root / branding.DESKTOP
        self.metainfo = self.root / branding.METAINFO
        self.rasters = [
            self.root / branding.ICON / f"{size}x{size}/apps" / (branding.APP_ID + ".png")
            for size in (128, 256)
        ]
        for path in [self.svg, self.desktop, self.metainfo, *self.rasters]:
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / path.relative_to(self.root), path)
        # The links at the tag of the newest release, whatever the checkout names: the commit form is tested on a repository of its own
        meta = self.metainfo.read_text(encoding="utf-8")
        tag = "v" + ET.fromstring(meta).find("releases/release").get("version")
        self.metainfo.write_text(re.sub(r"(Kinefin/)[^/<\s]+(/docs/images/)", rf"\g<1>{tag}\g<2>", meta), encoding="utf-8")
        # The screenshot check needs the files, not their pixels
        self.screenshots = []
        for image in ET.fromstring(self.metainfo.read_bytes()).findall("screenshots/screenshot/image"):
            path = self.root / verify_release.SCREENSHOT.fullmatch(image.text.strip())["path"]
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
            self.screenshots.append(path)

    def test_valid_release_assets(self) -> None:
        branding.verify(self.root)
        for size, path in zip((128, 256), self.rasters):
            self.assertEqual(branding.png_pixels(path.read_bytes(), size)[:2], (size, size))

    def test_icon_is_missing(self) -> None:
        self.svg.unlink()
        with self.assertRaises(FileNotFoundError):
            branding.verify(self.root)

    def test_external_resource_in_svg_is_rejected(self) -> None:
        svg = self.svg.read_text()
        self.svg.write_text(svg.replace('fill="url(#fin)"', 'fill="url(https://evil.example/paint)"'))
        with self.assertRaisesRegex(branding.BrandingError, "non-local paint"):
            branding.verify(self.root)

    def test_svg_scripts_and_event_handlers_are_rejected(self) -> None:
        original = self.svg.read_text()
        for xml in (
            original.replace("<defs>", "<script>bad()</script><defs>"),
            original.replace('<svg xmlns=', '<svg onload="bad()" xmlns='),
            original.replace("<defs>", '<!DOCTYPE svg [<!ENTITY foo SYSTEM "file:///etc/passwd">]><defs>'),
        ):
            with self.subTest(xml=xml[:60]):
                self.svg.write_text(xml)
                with self.assertRaises(branding.BrandingError):
                    branding.verify(self.root)
        self.svg.write_text(original)

    def test_wrong_svg_geometry_is_rejected(self) -> None:
        self.svg.write_text(self.svg.read_text().replace('viewBox="0 0 48 48"', 'viewBox="0 0 64 64"'))
        with self.assertRaisesRegex(branding.BrandingError, "48px"):
            branding.verify(self.root)

    def test_png_corruption_is_rejected(self) -> None:
        contents = bytearray(self.rasters[0].read_bytes())
        contents[44] ^= 0xff
        self.rasters[0].write_bytes(contents)
        with self.assertRaisesRegex(branding.BrandingError, "CRC"):
            branding.verify(self.root)

    def test_png_trailing_data_is_rejected(self) -> None:
        self.rasters[1].write_bytes(self.rasters[1].read_bytes() + b"unexpected")
        with self.assertRaisesRegex(branding.BrandingError, "end marker"):
            branding.verify(self.root)

    def test_png_dimensions_are_checked(self) -> None:
        self.rasters[1].write_bytes(self.rasters[0].read_bytes())
        with self.assertRaisesRegex(branding.BrandingError, "256x256"):
            branding.verify(self.root)

    def test_png_must_be_rgba_and_visible(self) -> None:
        self.rasters[0].write_bytes(b"not a PNG")
        with self.assertRaisesRegex(branding.BrandingError, "signature"):
            branding.verify(self.root)

    def test_wrong_desktop_icon_and_link_handler_are_rejected(self) -> None:
        original = self.desktop.read_text()
        for before, after in (
            (f"Icon={branding.APP_ID}", "Icon=wrong"),
            ("Exec=kinefin %u", "Exec=kinefin"),
            ("MimeType=x-scheme-handler/jellyfin;", "MimeType=text/plain;"),
        ):
            with self.subTest(before=before):
                self.desktop.write_text(original.replace(before, after))
                with self.assertRaisesRegex(branding.BrandingError, "desktop entry"):
                    branding.verify(self.root)
        self.desktop.write_text(original)

    def test_scope_is_movie_and_tv_only(self) -> None:
        self.desktop.write_text(self.desktop.read_text().replace("Video;Qt;", "Video;Music;Qt;"))
        with self.assertRaisesRegex(branding.BrandingError, "not music"):
            branding.verify(self.root)

    def test_appstream_identity_must_match_desktop_entry(self) -> None:
        self.metainfo.write_text(self.metainfo.read_text().replace(
            "<binary>kinefin</binary>", "<binary>other</binary>"))
        with self.assertRaisesRegex(branding.BrandingError, "AppStream identity"):
            branding.verify(self.root)

    def test_screenshots_link_their_files_at_the_tag_of_the_newest_release(self) -> None:
        text = self.metainfo.read_text(encoding="utf-8")
        tag = "v" + ET.fromstring(text).find("releases/release").get("version")
        for old, new in ((f"/{tag}/docs/images/", "/main/docs/images/"), (f"/{tag}/docs/images/", "/v0.0.1/docs/images/"),
                         ("https://raw.githubusercontent.com/the-beper/Kinefin/", "https://example.com/Kinefin/")):
            with self.subTest(new=new):
                self.metainfo.write_text(text.replace(old, new, 1), encoding="utf-8")
                with self.assertRaisesRegex(branding.BrandingError, "must be a file of docs/images at a full commit id or at the tag"):
                    branding.verify(self.root)
        self.metainfo.write_text(text, encoding="utf-8")
        self.screenshots[0].unlink()
        with self.assertRaisesRegex(branding.BrandingError, "names no file of the checkout"):
            branding.verify(self.root)

    def git(self, *args: str) -> str:
        return subprocess.run(
            ["git", "-C", str(self.root), "-c", "user.name=test", "-c", "user.email=test@example.com", *args],
            check=True, capture_output=True, text=True, timeout=30,
        ).stdout.strip()

    def link_at(self, ref: str) -> None:
        text = self.metainfo.read_text(encoding="utf-8")
        self.metainfo.write_text(re.sub(r"(Kinefin/)[^/<\s]+(/docs/images/)", rf"\g<1>{ref}\g<2>", text), encoding="utf-8")

    def test_screenshots_link_their_files_at_a_commit_of_the_history(self) -> None:
        self.git("init", "--quiet")
        self.git("commit", "--quiet", "--allow-empty", "-m", "before the screenshots")
        before = self.git("rev-parse", "HEAD")
        self.git("add", "--all")
        self.git("commit", "--quiet", "-m", "screenshots")
        pinned = self.git("rev-parse", "HEAD")
        self.git("commit", "--quiet", "--allow-empty", "-m", "later work")
        self.link_at(pinned)
        branding.verify(self.root)
        self.git("checkout", "--quiet", "-b", "side")
        self.git("commit", "--quiet", "--allow-empty", "-m", "elsewhere")
        side = self.git("rev-parse", "HEAD")
        self.git("checkout", "--quiet", "-")
        for ref, error in ((side, "not an ancestor of HEAD"), ("0123456789abcdef" * 2 + "01234567", "cannot follow to HEAD"),
                           (before, "has no docs/images/"), (pinned[:12], "must be a file of docs/images at a full commit id")):
            with self.subTest(ref=ref):
                self.link_at(ref)
                with self.assertRaisesRegex(branding.BrandingError, error):
                    branding.verify(self.root)
        # A shallow clone, which CI's default checkout is, lacks the commit
        self.link_at(pinned)
        self.git("add", "--all")
        self.git("commit", "--quiet", "-m", "links at the screenshot commit")
        self.git("commit", "--quiet", "--allow-empty", "-m", "one more")
        clones = tempfile.TemporaryDirectory()
        self.addCleanup(clones.cleanup)
        shallow = Path(clones.name) / "shallow"
        subprocess.run(["git", "clone", "--quiet", "--depth", "1", f"file://{self.root}", str(shallow)], check=True, capture_output=True, timeout=30)
        branding.verify(self.root)
        with self.assertRaisesRegex(branding.BrandingError, "cannot follow to HEAD"):
            branding.verify(shallow)

    def test_cli_passes_on_the_checkout(self) -> None:
        result = subprocess.run(
            [sys.executable, "-I", str(ROOT / "build/release/verify_release_branding.py")],
            cwd=self.root, capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("verified", result.stdout)


if __name__ == "__main__":
    unittest.main()
