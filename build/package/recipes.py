#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""What the native package recipes take from the repository, so that none of them carries a copy of the version or of the mpvqt pin.

The version is the project(kinefin VERSION ...) line of CMakeLists.txt, read through verify_release.py, and the mpvqt tarball is the URL and SHA256 that its FetchContent_Declare pins. build-package.sh runs it in the build container of each format, and test-package.sh checks a package's file list with it.
"""

from __future__ import annotations

import argparse
from collections.abc import Iterable
from datetime import datetime, timezone
import email.utils
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "build/release"))
import verify_release  # noqa: E402

APP_ID = verify_release.APP_ID
PKGBUILD_TEMPLATE = ROOT / "build/package/arch/PKGBUILD.in"
DEB_CONTROL = ROOT / "build/package/deb/debian/control"
MPVQT_URL = re.compile(r'^set\(KINEFIN_MPVQT_URL "(https://[^"\s]+\.tar\.xz)"$', re.MULTILINE)
MPVQT_SHA256 = re.compile(r"^\s+URL_HASH SHA256=([0-9a-f]{64})$", re.MULTILINE)
PLACEHOLDER = re.compile(r"@[A-Z0-9_]+@")
# The CMake install set (CMakeLists.txt, install rules), without the catalogs, which follow po/LINGUAS
REQUIRED_FILES = (
    "/usr/bin/kinefin",
    f"/usr/share/applications/{APP_ID}.desktop",
    f"/usr/share/krunner/dbusplugins/{APP_ID}.desktop",
    f"/usr/share/metainfo/{APP_ID}.metainfo.xml",
    "/usr/share/knotifications6/Kinefin.notifyrc",
    f"/usr/share/icons/hicolor/scalable/apps/{APP_ID}.svg",
    f"/usr/share/icons/hicolor/128x128/apps/{APP_ID}.png",
    f"/usr/share/icons/hicolor/256x256/apps/{APP_ID}.png",
)
# What a leak of mpvqt's install rules (or of an internal library built shared) would add, and what collides with a distribution's own mpvqt package
FORBIDDEN_FILE = re.compile(r"^/usr/include/|^/usr/(lib[^/]*/([^/]+/)?|share/)cmake/|/pkgconfig/|/qt6/metatypes/|\.a$|\.so(\.[0-9]+)*$")


class RecipeError(Exception):
    pass


def cmake_text(root: Path = ROOT) -> str:
    return (root / "CMakeLists.txt").read_text(encoding="utf-8")


def version(cmake: str) -> str:
    try:
        return verify_release.project_version(cmake)
    except verify_release.ReleaseError as error:
        raise RecipeError(str(error)) from error


def mpvqt(cmake: str) -> tuple[str, str]:
    """The URL and SHA256 of the mpvqt tarball that CMakeLists.txt pins."""
    urls, hashes = MPVQT_URL.findall(cmake), MPVQT_SHA256.findall(cmake)
    if len(urls) != 1 or len(hashes) != 1:
        raise RecipeError("expected one set(KINEFIN_MPVQT_URL \"https://...tar.xz\") and one URL_HASH SHA256 in CMakeLists.txt")
    return urls[0], hashes[0]


def source_files(root: Path) -> list[str]:
    """The tracked and the untracked but not ignored files of the checkout, so that an ignored file (.env, build output) never enters a source tarball."""
    listed = subprocess.run(
        ["git", "-c", f"safe.directory={root}", "-C", str(root), "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
        capture_output=True, check=True,
    ).stdout.decode("utf-8").split("\0")
    # A tracked file deleted in the working tree is still listed
    return sorted({name for name in listed if name and os.path.lexists(root / name)})


def write_source(root: Path, out_dir: Path, version: str) -> Path:
    """kinefin-<version>.tar.gz of the checkout's source files, under the kinefin-<version>/ prefix of a GitHub tag archive."""
    prefix = f"kinefin-{version}"
    target = out_dir / f"{prefix}.tar.gz"

    def owned_by_root(info: tarfile.TarInfo) -> tarfile.TarInfo:
        info.uid = info.gid = 0
        info.uname = info.gname = "root"
        return info

    with tarfile.open(target, "w:gz") as archive:
        for name in source_files(root):
            archive.add(root / name, arcname=f"{prefix}/{name}", recursive=False, filter=owned_by_root)
    return target


def sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def fetch_mpvqt(url: str, sha256: str, out_dir: Path) -> Path:
    """Downloads the pinned tarball into out_dir under its own name, and keeps it only when its SHA256 is the pinned one."""
    target = out_dir / url.rsplit("/", 1)[1]
    with tempfile.NamedTemporaryFile(dir=out_dir, delete=False) as partial:
        try:
            with urllib.request.urlopen(url, timeout=60) as response:
                for block in iter(lambda: response.read(1 << 20), b""):
                    partial.write(block)
            partial.close()
            actual = sha256_of(Path(partial.name))
            if actual != sha256:
                raise RecipeError(f"{url} has SHA256 {actual}, not the pinned {sha256}")
            os.replace(partial.name, target)
        finally:
            if os.path.exists(partial.name):
                os.unlink(partial.name)
    return target


def render(template: str, values: dict[str, str]) -> str:
    text = template
    for key, value in values.items():
        text = text.replace(f"@{key}@", value)
    left = sorted(set(PLACEHOLDER.findall(text)))
    if left:
        raise RecipeError(f"the template has placeholders without a value: {', '.join(left)}")
    return text


def pkgbuild(cmake: str, template: str, source_sha256: str) -> str:
    url, sha256 = mpvqt(cmake)
    return render(template, {
        "VERSION": version(cmake),
        "SOURCE_SHA256": source_sha256,
        "MPVQT_URL": url,
        "MPVQT_FILE": url.rsplit("/", 1)[1],
        "MPVQT_SHA256": sha256,
    })


def maintainer(control: str) -> str:
    found = re.findall(r"^Maintainer: (.+)$", control, flags=re.MULTILINE)
    if len(found) != 1:
        raise RecipeError("expected one Maintainer field in debian/control")
    return found[0]


def deb_changelog(cmake: str, control: str, when: datetime) -> str:
    """The one entry of the generated debian/changelog, which only carries the version to dpkg-buildpackage."""
    v = version(cmake)
    return (f"kinefin ({v}-1) unstable; urgency=medium\n\n"
            f"  * Kinefin {v}, built from the release source\n\n"
            f" -- {maintainer(control)}  {email.utils.format_datetime(when)}\n")


def languages(root: Path = ROOT) -> list[str]:
    return [line.strip() for line in (root / "po/LINGUAS").read_text(encoding="utf-8").splitlines() if line.strip()]


def package_problems(paths: Iterable[str], langs: Iterable[str]) -> list[str]:
    """What is wrong with a package's file list: a file of the install set it lacks, or a path that only a leaked install rule adds."""
    listed = set()
    problems = []
    for raw in paths:
        path = raw.strip()
        if not path:
            continue
        # dpkg-deb lists ./usr/..., and every format lists directories, some with a trailing slash
        path = "/" + path.removeprefix("./").lstrip("/")
        if FORBIDDEN_FILE.search(path):
            problems.append(f"forbidden: {path}")
        listed.add(path.rstrip("/"))
    required = [*REQUIRED_FILES, *(f"/usr/share/locale/{lang}/LC_MESSAGES/kinefin.mo" for lang in langs)]
    problems += [f"missing: {path}" for path in required if path not in listed]
    return problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("version", help="print the version of CMakeLists.txt")
    commands.add_parser("mpvqt-url", help="print the URL of the pinned mpvqt tarball")
    command = commands.add_parser("source", help="write kinefin-<version>.tar.gz of the tracked and unignored files into DIR and print its path")
    command.add_argument("dir", type=Path)
    command = commands.add_parser("fetch-mpvqt", help="download the pinned mpvqt tarball into DIR, check its SHA256 and print its path")
    command.add_argument("dir", type=Path)
    command = commands.add_parser("pkgbuild", help="print the Arch PKGBUILD for the source tarball SOURCE")
    command.add_argument("source", type=Path)
    commands.add_parser("deb-changelog", help="print the debian/changelog of this version")
    commands.add_parser("check-files", help="read a package's file list on standard input and fail on a missing or a forbidden path")
    args = parser.parse_args(argv)

    try:
        cmake = cmake_text()
        if args.command == "version":
            print(version(cmake))
        elif args.command == "mpvqt-url":
            print(mpvqt(cmake)[0])
        elif args.command == "source":
            print(write_source(ROOT, args.dir, version(cmake)))
        elif args.command == "fetch-mpvqt":
            print(fetch_mpvqt(*mpvqt(cmake), args.dir))
        elif args.command == "pkgbuild":
            sys.stdout.write(pkgbuild(cmake, PKGBUILD_TEMPLATE.read_text(encoding="utf-8"), sha256_of(args.source)))
        elif args.command == "deb-changelog":
            sys.stdout.write(deb_changelog(cmake, DEB_CONTROL.read_text(encoding="utf-8"), datetime.now(timezone.utc)))
        elif args.command == "check-files":
            problems = package_problems(sys.stdin, languages())
            for problem in problems:
                print(problem, file=sys.stderr)
            return 1 if problems else 0
    except (RecipeError, OSError, subprocess.CalledProcessError) as error:
        print(f"recipes.py: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
