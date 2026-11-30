#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare a release or a release candidate version without changing unrelated build pins.

Usage: build/release/version-bump.sh [--date YYYY-MM-DD] [--dry-run] --notes FILE X.Y.Z[-rc.N]

CMake's project version is the single source for the binary, Flatpak bundle and
release.yml tag check. AppStream keeps the release history for software centers,
and its screenshot links move to the commit the bump sits on, which GitHub serves
as soon as the bump commit is pushed, before its tag exists.
The version and its order are the grammar of verify_release.py: the version must
have no tag yet and pass its ordering rule against the local tags, so run
git fetch --tags first: only the local tags are read, nothing is fetched.

A candidate X.Y.Z-rc.N has CMake at X.Y.Z, so the first one sets CMake and the
next ones leave it; its AppStream entry has type="development". The release
X.Y.Z that follows removes the candidate entries on top of the history and adds
its own. Any other starting point is refused, as is a result that
verify_release.py would not accept.

The notes file (UTF-8) becomes the <description> of the new release, shown by
software centers and used as the text of the GitHub release. Paragraphs are
separated by blank lines and consecutive lines that start with "- " form one
list. A missing or empty file refuses the bump before anything is written.
"""

from __future__ import annotations

import argparse
from datetime import date, datetime, timezone
import difflib
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape

# Python -I does not include the script's directory on sys.path
sys.path.append(str(Path(__file__).resolve().parent))
import verify_release  # noqa: E402


ROOT = Path(__file__).resolve().parents[2]
CMAKE = ROOT / "CMakeLists.txt"
METAINFO = ROOT / "data/io.github.the_beper.Kinefin.metainfo.xml"
PROJECT_RE = re.compile(r"^project\(kinefin VERSION ([0-9.]+) LANGUAGES CXX\)$", re.MULTILINE)
RELEASE_OPEN = "  <releases>\n"
# The metainfo has <image> elements in its screenshots only
SCREENSHOT_IMAGE = re.compile(r"(?P<open><image\b[^>]*>)(?P<url>[^<]*)</image>")

# ("p", text) or ("ul", [item, ...])
Block = tuple[str, str | list[str]]


class BumpError(Exception):
    """Invalid release request or unsupported source file layout."""


def parse_version(version: str) -> verify_release.Version:
    try:
        return verify_release.parse_version(version)
    except verify_release.ReleaseError as error:
        raise BumpError("version must be X.Y.Z or X.Y.Z-rc.N (non-negative integers, N from 1, no leading zeros or v prefix)") from error


def parse_date(value: str) -> str:
    if not re.fullmatch(r"[0-9]{4}-[0-9]{2}-[0-9]{2}", value):
        raise BumpError("date must be YYYY-MM-DD")
    try:
        date.fromisoformat(value)
    except ValueError as error:
        raise BumpError("date is not a valid calendar date") from error
    return value


def parse_notes(text: str) -> list[Block]:
    """Paragraphs between blank lines, lists from consecutive "- " lines; whitespace is collapsed and a notes text without words is refused."""
    blocks: list[Block] = []
    run: list[str] = []
    in_list = False

    def flush() -> None:
        if run:
            blocks.append(("ul", run.copy()) if in_list else ("p", " ".join(run)))
            run.clear()

    for raw in text.splitlines():
        line = " ".join(raw.split())
        if not line:
            flush()
            continue
        item = line.startswith("- ")
        if run and item != in_list:
            flush()
        in_list = item
        run.append(line[2:] if item else line)
    flush()
    if not blocks:
        raise BumpError("the release notes are empty")
    return blocks


def read_notes(path: Path) -> list[Block]:
    try:
        return parse_notes(path.read_text(encoding="utf-8-sig"))
    except (OSError, UnicodeError) as error:
        raise BumpError(f"cannot read the release notes {path}: {error}") from error


def release_entry(version: str, released: str, notes: list[Block]) -> str:
    kind = ' type="development"' if parse_version(version).is_candidate else ""
    lines = [f'    <release version="{version}" date="{released}"{kind}>', "      <description>"]
    for kind, content in notes:
        if kind == "p":
            lines.append(f"        <p>{escape(content)}</p>")
        else:
            lines.append("        <ul>")
            lines.extend(f"          <li>{escape(item)}</li>" for item in content)
            lines.append("        </ul>")
    lines.extend(["      </description>", "    </release>"])
    return "\n".join(lines) + "\n"


def drop_entry(metainfo: str, version: str) -> str:
    """The metainfo without the <release> element of version, which must start on a line of its own at the indentation that release_entry writes."""
    pattern = re.compile(
        rf'^    <release version="{re.escape(version)}"[^>]*?(?:/>|>.*?^    </release>)\n', re.MULTILINE | re.DOTALL,
    )
    result, count = pattern.subn("", metainfo, count=1)
    if count != 1:
        raise BumpError(f"unsupported layout of the AppStream release {version}; remove its entry by hand")
    return result


def pin_screenshots(metainfo: str, commit: str) -> str:
    """The metainfo with every screenshot linked to its file of docs/images at commit."""
    def pin(image: re.Match[str]) -> str:
        url = image["url"].strip()
        match = verify_release.SCREENSHOT.fullmatch(url)
        if match is None:
            raise BumpError(f"the screenshot {url!r} is not a file of docs/images in the repository; fix its link by hand")
        return f"{image['open']}{verify_release.SCREENSHOT_BASE}{commit}/{match['path']}</image>"
    return SCREENSHOT_IMAGE.sub(pin, metainfo)


def description_blocks(release: ET.Element) -> list[Block]:
    """The notes of a parsed release entry, in the shape of parse_notes."""
    description = release.find("description")
    if description is None:
        return []
    return [
        ("p", child.text or "") if child.tag == "p" else (child.tag, [item.text or "" for item in child.findall("li")])
        for child in description
    ]


def updated_contents(cmake: str, metainfo: str, version: str, released: str, notes: list[Block], commit: str) -> tuple[str, str, str]:
    """The version before the bump and the new CMake and AppStream texts; the notes become the description of the new entry."""
    new_number = parse_version(version)
    parse_date(released)

    project_lines = list(PROJECT_RE.finditer(cmake))
    if len(project_lines) != 1:
        raise BumpError("expected exactly one project(kinefin VERSION X.Y.Z LANGUAGES CXX) line")
    current = project_lines[0].group(1)
    current_number = parse_version(current)
    if current_number.is_candidate:
        raise BumpError(f"CMake version {current} must be X.Y.Z: CMake takes no candidate suffix")

    try:
        root = ET.fromstring(metainfo)
    except ET.ParseError as error:
        raise BumpError(f"invalid AppStream XML: {error}") from error
    if root.tag != "component" or root.findtext("id") != "io.github.the_beper.Kinefin":
        raise BumpError("AppStream XML is not the Kinefin component")
    sections = root.findall("releases")
    if len(sections) > 1:
        raise BumpError("AppStream XML has more than one releases section")
    history: list[str] = []
    if sections:
        for entry in sections[0].findall("release"):
            existing = entry.get("version", "")
            if existing in history:
                raise BumpError(f"duplicate AppStream release {existing}")
            history.append(existing)
            if parse_version(existing).key >= new_number.key:
                raise BumpError(f"AppStream already has release {existing} newer than or equal to {version}")

    # The candidates of this version at the top of the history: a candidate continues them, the release replaces them
    candidates: list[str] = []
    for existing in history:
        number = parse_version(existing)
        if not number.is_candidate or number.core != new_number.core:
            break
        candidates.append(existing)
    stale = [existing for existing in history if parse_version(existing).is_candidate and existing not in candidates]
    if stale:
        raise BumpError(f"AppStream has the candidates {', '.join(stale)} of another version than {version}: remove their entries first")
    if current_number[:3] < new_number[:3]:
        if candidates:
            raise BumpError(
                f"CMake is {current}, below {new_number.core}, but AppStream already has the candidates {', '.join(candidates)}: "
                "the two files disagree"
            )
        new_cmake = cmake[: project_lines[0].start(1)] + new_number.core + cmake[project_lines[0].end(1) :]
        before = current
    elif current_number[:3] == new_number[:3] and candidates:
        new_cmake = cmake
        before = candidates[0]
    elif new_number.is_candidate:
        raise BumpError(
            f"candidate {version} cannot follow CMake {current}: its version must be above CMake, "
            f"or CMake must already be {new_number.core} with a candidate of it newest in AppStream"
        )
    else:
        raise BumpError(f"new version {version} must be greater than current version {current}")

    new_meta = metainfo
    dropped = [] if new_number.is_candidate else candidates
    for existing in dropped:
        new_meta = drop_entry(new_meta, existing)
    entry = release_entry(version, released, notes)
    if sections:
        if new_meta.count(RELEASE_OPEN) != 1:
            raise BumpError("unsupported AppStream releases layout; expected a two-space indented <releases> line")
        new_meta = new_meta.replace(RELEASE_OPEN, RELEASE_OPEN + entry, 1)
    else:
        anchor = "  <content_rating type=\"oars-1.1\"/>\n"
        if new_meta.count(anchor) != 1:
            raise BumpError("cannot insert AppStream releases: content_rating anchor not found")
        block = RELEASE_OPEN + entry + "  </releases>\n"
        new_meta = new_meta.replace(anchor, block + anchor, 1)
    new_meta = pin_screenshots(new_meta, commit)
    try:
        verify = ET.fromstring(new_meta)
    except ET.ParseError as error:
        raise BumpError(f"generated AppStream XML is invalid: {error}") from error
    after = verify.findall("releases/release")
    expected_type = "development" if new_number.is_candidate else None
    if (
        [element.get("version") for element in after] != [version, *(old for old in history if old not in dropped)]
        or after[0].get("date") != released or after[0].get("type") != expected_type or description_blocks(after[0]) != notes
    ):
        raise BumpError("generated AppStream release history was not preserved")
    try:
        verify_release.validate(f"v{version}", new_cmake, new_meta)
    except verify_release.ReleaseError as error:
        raise BumpError(f"the result would not pass verify_release.py: {error}") from error
    return before, new_cmake, new_meta


def require_new_tag(version: str, root: Path) -> None:
    """Refuse a version that already has a tag or breaks the release order of the local tags; a Git failure refuses too."""
    try:
        tags = verify_release.local_tags(root)
    except verify_release.ReleaseError as error:
        raise BumpError(str(error)) from error
    if f"v{version}" in tags:
        raise BumpError(f"tag v{version} already exists")
    try:
        verify_release.require_new(parse_version(version), tags, f"version {version}")
    except verify_release.ReleaseError as error:
        raise BumpError(f"{error}; only the local tags are read, so run git fetch --tags before bumping") from error


def git(root: Path, *args: str) -> subprocess.CompletedProcess[str]:
    try:
        return subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True, timeout=30, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise BumpError(f"could not run git: {error}") from error


def head_commit(root: Path) -> str:
    """The commit the bump sits on, which the screenshot links name: GitHub serves it once the bump commit, its child, is pushed."""
    result = git(root, "rev-parse", "--verify", "HEAD^{commit}")
    commit = result.stdout.strip()
    if result.returncode != 0 or not verify_release.COMMIT.fullmatch(commit):
        raise BumpError(f"could not read the commit the bump sits on: run it in a Git checkout with a commit ({result.stderr.strip()})")
    return commit


def require_committed_screenshots(metainfo: str, root: Path) -> None:
    """Refuse a linked screenshot that the commit the bump sits on lacks or that differs from it, as the link would show other pixels than the checkout."""
    paths = [verify_release.SCREENSHOT.fullmatch(image["url"].strip())["path"] for image in SCREENSHOT_IMAGE.finditer(metainfo)]
    for path in paths:
        if git(root, "cat-file", "-e", f"HEAD:{path}").returncode != 0:
            raise BumpError(f"the screenshot {path} is not committed: commit it before the bump")
    changed = git(root, "--no-optional-locks", "status", "--porcelain", "--", *paths)
    if changed.returncode != 0 or changed.stdout.strip():
        raise BumpError(f"the screenshots have uncommitted changes, commit them before the bump: {changed.stdout.strip() or changed.stderr.strip()}")


def stage_file(path: Path, data: bytes) -> Path:
    """Write a complete replacement beside the original, keeping its permissions."""
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix=f".{path.name}.", delete=False) as output:
        staged = Path(output.name)
        os.fchmod(output.fileno(), stat.S_IMODE(path.stat().st_mode))
        output.write(data)
    return staged


def replace_files(updates: list[tuple[Path, str]]) -> None:
    """Validate/stage both files before replacing either; restore on an I/O error."""
    original = {path: path.read_bytes() for path, _ in updates}
    staged: list[tuple[Path, Path]] = []
    replaced: list[Path] = []
    try:
        for path, content in updates:
            staged.append((path, stage_file(path, content.encode("utf-8"))))
        for path, replacement in staged:
            os.replace(replacement, path)
            replaced.append(path)
    except OSError:
        for path in reversed(replaced):
            backup = stage_file(path, original[path])
            try:
                os.replace(backup, path)
            finally:
                backup.unlink(missing_ok=True)
        raise
    finally:
        for _, replacement in staged:
            replacement.unlink(missing_ok=True)


def main() -> int:
    parser = argparse.ArgumentParser(description="Bump Kinefin's CMake version and AppStream release metadata")
    parser.add_argument(
        "version", metavar="VERSION",
        help="new release X.Y.Z or release candidate X.Y.Z-rc.N (tag it as vX.Y.Z or vX.Y.Z-rc.N), with no tag yet and in the release order of the local tags",
    )
    parser.add_argument("--date", default=datetime.now(timezone.utc).date().isoformat(), help="release date YYYY-MM-DD (default: today UTC)")
    parser.add_argument("--dry-run", action="store_true", help="print a unified diff without writing any file")
    parser.add_argument(
        "--notes", required=True, type=Path, metavar="FILE",
        help="release notes (UTF-8): paragraphs separated by blank lines, consecutive lines starting with '- ' form one list; they become the <description> of the release",
    )
    args = parser.parse_args()
    try:
        # Read everything before computing or writing updates. Invalid XML or an
        # existing release never leaves CMake half-bumped.
        old_cmake = CMAKE.read_text(encoding="utf-8")
        old_meta = METAINFO.read_text(encoding="utf-8")
        notes = read_notes(args.notes)
        commit = head_commit(ROOT)
        before, new_cmake, new_meta = updated_contents(old_cmake, old_meta, args.version, args.date, notes, commit)
        require_new_tag(args.version, ROOT)
        require_committed_screenshots(new_meta, ROOT)
        updates = [(CMAKE, new_cmake), (METAINFO, new_meta)]
        if args.dry_run:
            for path, content in updates:
                source = old_cmake if path == CMAKE else old_meta
                diff = difflib.unified_diff(
                    source.splitlines(keepends=True), content.splitlines(keepends=True),
                    fromfile=f"a/{path.relative_to(ROOT)}", tofile=f"b/{path.relative_to(ROOT)}",
                )
                sys.stdout.writelines(diff)
        else:
            replace_files(updates)
            print(f"Kinefin {before} -> {args.version} ({args.date}); release tag: v{args.version}")
    except (BumpError, OSError, UnicodeError) as error:
        print(f"version-bump: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
