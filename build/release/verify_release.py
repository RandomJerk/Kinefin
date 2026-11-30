#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fail closed if a release tag, CMake version and AppStream history disagree.

The release workflow calls this before pulling a build image or uploading an
artifact. The check also runs locally with no GitHub API, Flatpak or Qt. This
module owns the version grammar and the release order: version_bump.py and
publish_release.py reuse them, with the local tag listing.

A release is vX.Y.Z or a candidate vX.Y.Z-rc.N (N from 1). CMake keeps X.Y.Z for
both, because its version is numeric. The AppStream history has the entry
X.Y.Z-rc.N with type="development" for a candidate, replaced by the entry X.Y.Z
when the release is made. A manual run of the workflow has no tag and asks for
the version of the sources with --current; --outputs prints the lines of a step
output (the version and the Flatpak branch). The newest AppStream entry must
carry release notes (a description), which publish_release.py uses as the text
of the GitHub release.
"""

from __future__ import annotations

import argparse
from collections.abc import Mapping
from datetime import date
from pathlib import Path
import re
import subprocess
import sys
from typing import NamedTuple
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parents[2]
APP_ID = "io.github.the_beper.Kinefin"
CMAKE = ROOT / "CMakeLists.txt"
METAINFO = ROOT / "data" / f"{APP_ID}.metainfo.xml"
_VERSION = (
    r"(?P<major>0|[1-9][0-9]*)\.(?P<minor>0|[1-9][0-9]*)\.(?P<patch>0|[1-9][0-9]*)"
    r"(?:-rc\.(?P<rc>[1-9][0-9]*))?\Z"
)
VERSION = re.compile(_VERSION)
TAG = re.compile("v" + _VERSION)
PROJECT = re.compile(r"^project\(kinefin VERSION ([^\s)]+) LANGUAGES CXX\)$", re.MULTILINE)
RELEASE_DATE = re.compile(r"[0-9]{4}-[0-9]{2}-[0-9]{2}\Z")
SCREENSHOT_BASE = "https://raw.githubusercontent.com/the-beper/Kinefin/"
# A metainfo screenshot is a file of docs/images at a commit (what version_bump.py writes) or at the tag of the newest release: Flathub wants the link of a tag or a commit, never of a branch. version_bump.py moves the links, verify_release_branding.py checks them
SCREENSHOT = re.compile(re.escape(SCREENSHOT_BASE) + r"(?P<ref>[^/<\s]+)/(?P<path>docs/images/[A-Za-z0-9_./-]+\.png)")
COMMIT = re.compile(r"[0-9a-f]{40}\Z")


class ReleaseError(Exception):
    """Invalid or incomplete release metadata."""


class Version(NamedTuple):
    """A release version; rc is the candidate number N of X.Y.Z-rc.N, 0 for the stable X.Y.Z. Order versions by key: comparing two Versions as tuples puts rc.N above the stable release."""

    major: int
    minor: int
    patch: int
    rc: int = 0

    @property
    def core(self) -> str:
        return f"{self.major}.{self.minor}.{self.patch}"

    @property
    def is_candidate(self) -> bool:
        return self.rc > 0

    @property
    def key(self) -> tuple[int, int, int, bool, int]:
        return (self.major, self.minor, self.patch, self.rc == 0, self.rc)

    def __str__(self) -> str:
        return f"{self.core}-rc.{self.rc}" if self.rc else self.core


def parse_version(raw: str) -> Version:
    match = VERSION.fullmatch(raw)
    if match is None:
        raise ReleaseError(
            f"invalid release version {raw!r}; expected X.Y.Z or X.Y.Z-rc.N (N from 1) without leading zeroes"
        )
    return Version(int(match["major"]), int(match["minor"]), int(match["patch"]), int(match["rc"] or 0))


def parse_tag(tag: str) -> Version:
    if not tag.startswith("v"):
        raise ReleaseError("tag must be vX.Y.Z or vX.Y.Z-rc.N")
    return parse_version(tag[1:])


def flatpak_branch(version: Version) -> str:
    """The Flatpak branch of a release: stable for X.Y.Z, beta for a candidate."""
    return "beta" if version.is_candidate else "stable"


def local_tags(root: Path = ROOT) -> dict[str, Version]:
    """The checkout's local vX.Y.Z and vX.Y.Z-rc.N tags with their versions; other tag names are ignored."""
    try:
        listing = subprocess.run(
            ["git", "-C", str(root), "tag", "-l", "v*"],
            capture_output=True, text=True, timeout=30, check=False,
        )
    except (OSError, subprocess.TimeoutExpired) as error:
        raise ReleaseError(f"could not list the Git tags: {error}") from error
    if listing.returncode:
        raise ReleaseError(f"could not list the Git tags: {listing.stderr.strip() or listing.returncode}")
    return {name: parse_tag(name) for name in listing.stdout.splitlines() if TAG.fullmatch(name)}


def require_new(version: Version, others: Mapping[str, Version], what: str) -> None:
    """Fail unless version may be released after the releases of others (tag name to version); what names it in the message.

    The core X.Y.Z must be above every stable release of others, for a candidate too, so a stable fix such as 1.0.1 stays possible while 1.1.0-rc.1 is out. A candidate also needs a number above every candidate of its core; the candidates of other cores do not count.
    """
    stable = {name: other for name, other in others.items() if not other.is_candidate}
    if stable:
        newest = max(stable, key=lambda name: stable[name][:3])
        if version[:3] <= stable[newest][:3]:
            raise ReleaseError(
                f"{what} is not above the newest release tag {newest}: a release is never made below an existing one "
                "(cut the next version instead)"
            )
    if version.is_candidate:
        siblings = {name: other for name, other in others.items() if other.is_candidate and other[:3] == version[:3]}
        if siblings:
            latest = max(siblings, key=lambda name: siblings[name].rc)
            if version.rc <= siblings[latest].rc:
                raise ReleaseError(
                    f"{what} is not above the release candidate {latest} of the same version "
                    f"(cut {version.core}-rc.{siblings[latest].rc + 1} instead)"
                )


def require_newest(tag: str, root: Path = ROOT) -> None:
    """Fail unless tag is among the checkout's local release tags and may be released after the others."""
    tags = local_tags(root)
    if tag not in tags:
        raise ReleaseError(f"tag {tag} is not among the local tags; the checkout must fetch the tags")
    require_new(tags[tag], {name: version for name, version in tags.items() if name != tag}, f"tag {tag}")


def project_version(cmake: str) -> str:
    """The X.Y.Z of the single project(kinefin VERSION ...) line of CMakeLists.txt."""
    matches = PROJECT.findall(cmake)
    if len(matches) != 1:
        raise ReleaseError("expected exactly one project(kinefin VERSION X.Y.Z LANGUAGES CXX) in CMakeLists.txt")
    if parse_version(matches[0]).is_candidate:
        raise ReleaseError(f"CMake version {matches[0]} must be X.Y.Z: CMake takes no candidate suffix")
    return matches[0]


def validate(tag: str, cmake: str, metainfo: str) -> tuple[Version, str]:
    """Validate source contents; return (version, release date) on success."""
    version = parse_tag(tag)

    cmake_version = project_version(cmake)
    if cmake_version != version.core:
        hint = f" (a candidate keeps {version.core} there)" if version.is_candidate else ""
        raise ReleaseError(f"tag {tag} does not match CMake version {cmake_version}{hint}")

    try:
        component = ET.fromstring(metainfo)
    except ET.ParseError as error:
        raise ReleaseError(f"invalid AppStream XML: {error}") from error
    if (component.tag != "component" or component.get("type") != "desktop-application"
            or len(component.findall("id")) != 1 or component.findtext("id") != APP_ID):
        raise ReleaseError("AppStream XML is not the Kinefin desktop component")
    blocks = component.findall("releases")
    if len(blocks) != 1:
        raise ReleaseError("AppStream must have exactly one releases block")
    releases = blocks[0].findall("release")
    if not releases:
        raise ReleaseError("AppStream has no release entries; run version-bump.sh first")

    seen: set[str] = set()
    numbers: list[Version] = []
    for release in releases:
        entry_version = release.get("version", "")
        number = parse_version(entry_version)
        if entry_version in seen:
            raise ReleaseError(f"duplicate AppStream release {entry_version}")
        seen.add(entry_version)
        kind = release.get("type")
        if kind not in (None, "stable", "development"):
            raise ReleaseError(f"AppStream release {entry_version} has the unknown type {kind!r}")
        if number.is_candidate and kind != "development":
            raise ReleaseError(f'AppStream release {entry_version} is a candidate and needs type="development"')
        if kind == "development" and not number.is_candidate:
            raise ReleaseError(f'AppStream release {entry_version} has type="development" but is not a candidate version')
        if numbers and number.key >= numbers[-1].key:
            raise ReleaseError("AppStream release history must be in descending version order")
        numbers.append(number)
        released = release.get("date", "")
        if not RELEASE_DATE.fullmatch(released):
            raise ReleaseError(f"AppStream release {entry_version} has an invalid date: {released!r}")
        try:
            date.fromisoformat(released)
        except ValueError as error:
            raise ReleaseError(f"AppStream release {entry_version} has an invalid calendar date") from error

    newest = releases[0]
    if newest.get("version") != str(version):
        raise ReleaseError(
            f"newest AppStream release {newest.get('version')} does not match version {version}; "
            "run version-bump.sh and commit both files"
        )
    if version.is_candidate:
        # The order already puts the releases below the core: what is left to refuse is a candidate of another version
        stray = [number for number in numbers[1:] if number.is_candidate and number.core != version.core]
        if stray:
            raise ReleaseError(
                f"AppStream release {stray[0]} is a candidate of another version than {version}: "
                "remove the entries of earlier candidates"
            )
    else:
        leftover = [number for number in numbers if number.is_candidate]
        if leftover:
            raise ReleaseError(
                f"AppStream still has the development entry {leftover[0]}: the release replaces its candidates "
                "(version-bump.sh does it)"
            )
    # Only the newest entry: the releases before notes were required have none
    description = newest.find("description")
    if description is None or not "".join(description.itertext()).strip():
        raise ReleaseError(
            f"newest AppStream release {version} has no <description>; "
            "run version-bump.sh with --notes (the text of the release notes)"
        )
    return version, newest.attrib["date"]


def current_tag(cmake: str, metainfo: str) -> str:
    """The tag of the sources: vX.Y.Z-rc.N when the newest AppStream entry is a candidate of the CMake version, otherwise vX.Y.Z; validate() checks the rest."""
    core = project_version(cmake)
    try:
        entry = ET.fromstring(metainfo).find("releases/release")
        newest = parse_version(entry.get("version", "")) if entry is not None else None
    except (ET.ParseError, ReleaseError):
        newest = None
    if newest is not None and newest.is_candidate and newest.core == core:
        return f"v{newest}"
    return f"v{core}"


def current_version(cmake: str, metainfo: str) -> Version:
    """The version of the sources, once CMake and the newest AppStream entry agree; for a run that has no tag."""
    return validate(current_tag(cmake, metainfo), cmake, metainfo)[0]


def main() -> int:
    parser = argparse.ArgumentParser(description="Check release tag against CMake and AppStream metadata")
    parser.add_argument("tag", nargs="?", help="release Git tag, vX.Y.Z or vX.Y.Z-rc.N")
    parser.add_argument("--require-newest", action="store_true", help="also require the tag to be above the other local release tags")
    parser.add_argument("--current", action="store_true", help="instead of a tag: check CMake against the newest AppStream entry and print X.Y.Z")
    parser.add_argument(
        "--outputs", action="store_true",
        help="print version=X.Y.Z and branch=stable|beta (the lines of a step output) instead of the success message, which goes to stderr",
    )
    args = parser.parse_args()
    if args.current == (args.tag is not None):
        parser.error("give either a tag or --current")
    if args.current and args.require_newest:
        parser.error("--require-newest needs a tag")
    message = None
    try:
        cmake = CMAKE.read_text(encoding="utf-8")
        metainfo = METAINFO.read_text(encoding="utf-8")
        if args.current:
            version = current_version(cmake, metainfo)
        else:
            version, released = validate(args.tag, cmake, metainfo)
            if args.require_newest:
                require_newest(args.tag)
            message = f"Release v{version} verified: CMake and AppStream match (date {released})"
    except (ReleaseError, OSError, UnicodeError) as error:
        print(f"release-verify: {error}", file=sys.stderr)
        return 1
    if args.outputs:
        if message:
            print(message, file=sys.stderr)
        print(f"version={version.core}")
        print(f"branch={flatpak_branch(version)}")
    else:
        print(message or version.core)
    return 0


if __name__ == "__main__":
    sys.exit(main())
