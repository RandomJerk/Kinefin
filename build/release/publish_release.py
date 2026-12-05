#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish only a fully verified Kinefin GitHub release, safely on retries.

GitHub's release creation, asset uploads and publication are separate requests.
Keep the release as a draft until every asset (asset_names) matches its local
SHA256 digest and Pages serves the new Flatpak repository (publish_site.py pushes it to
gh-pages first). A 0.x release is a pre-release and never the latest release;
from 1.0.0 on it is the latest. A release candidate (vX.Y.Z-rc.N) is always a
pre-release and never the latest, and it has no site step: it never reaches
gh-pages. This script can resume a draft after an interrupted upload or Pages
wait, and finishes the site and the flags of a release that was published by
hand, but never changes the assets of a published release. A tag that does not
pass the release order of verify_release.py against the published releases is
refused before anything is written, so a re-run of an old run cannot roll the
repository back. A site over the size limit of gh-pages is refused before the
first request, so no draft is left behind. The text of the release is the
description of its version in the AppStream metadata of the tagged checkout
(written by version-bump.sh); a tag whose release has none is refused before the
first request, and a resumed release keeps the notes it was created with. Check
the remote tag target against the exact workflow commit before any write and
again immediately before publication.

Exit status: 0 published; 1 failure (the release stays a draft, unless it was
already published or the failure came after the publication edit); 3 gh-pages
moved since the site was built (re-run all jobs).
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
from typing import Callable, Mapping, NamedTuple
import xml.etree.ElementTree as ET

# Python -I does not include the script's directory on sys.path
sys.path.append(str(Path(__file__).resolve().parent))
import publish_site  # noqa: E402
import verify_release  # noqa: E402


ROOT = Path(__file__).resolve().parents[2]
METAINFO = ROOT / "data/io.github.the_beper.Kinefin.metainfo.xml"
PROVENANCE = "PROVENANCE.json"
SUMS = "SHA256SUMS"


class Artifact(NamedTuple):
    name: str
    # The ghcr repository of the image it was built in
    image: str
    # The variable that carries the digest of that image
    image_variable: str
    # The first release version that carries it (X.Y.Z or X.Y.Z-rc.N, ordered as verify_release.py does), None for every release
    since: str | None = None


FLATPAK_IMAGE = "ghcr.io/the-beper/kinefin-flatpak"
APPIMAGE_IMAGE = "ghcr.io/the-beper/kinefin-appimage"
# The artifacts of a release, in the order of SHA256SUMS and PROVENANCE.json. The AppImage and its .zsync file come from one build, in one image
ARTIFACTS = (
    Artifact("Kinefin-x86_64.flatpak", FLATPAK_IMAGE, "RELEASE_IMAGE_DIGEST_X86_64"),
    Artifact("Kinefin-aarch64.flatpak", FLATPAK_IMAGE, "RELEASE_IMAGE_DIGEST_AARCH64", since="0.10.1-rc.1"),
    Artifact("Kinefin-x86_64.AppImage", APPIMAGE_IMAGE, "RELEASE_IMAGE_DIGEST_APPIMAGE", since="0.10.1-rc.1"),
    Artifact("Kinefin-x86_64.AppImage.zsync", APPIMAGE_IMAGE, "RELEASE_IMAGE_DIGEST_APPIMAGE", since="0.10.1-rc.1"),
)
# The newest version whose release is a legacy one: a schema 1 PROVENANCE.json and the x86_64 bundle only. Every later tag has a schema 2 provenance
LEGACY_LAST = "0.10.0"
TAG_RE = verify_release.TAG
REPO_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]*/[A-Za-z0-9][A-Za-z0-9_.-]*\Z")
SUMS_MAX_BYTES = 4096
IMAGE_RE = re.compile(r"ghcr\.io/the-beper/kinefin-(?:flatpak|appimage)@sha256:[0-9a-f]{64}\Z")
RUN_RE = re.compile(r"[1-9][0-9]*\Z")
COMMIT_RE = re.compile(r"[0-9a-f]{40}\Z")
SITE_URL_RE = re.compile(r"https://[A-Za-z0-9][A-Za-z0-9.-]*(?::[0-9]+)?(?:/[A-Za-z0-9._~-]+)*\Z")
MARKDOWN_SPECIALS = re.compile(r"([\\`*_<])")
LIST_WAIT_SECONDS = 60
LIST_POLL_SECONDS = 3


class ReleasePublishError(Exception):
    """The release must remain unpublished."""


class GitHubNotFound(ReleasePublishError):
    """GitHub answered HTTP 404."""


@dataclass(frozen=True)
class Asset:
    path: Path
    digest: str
    size: int


def is_legacy(tag: str) -> bool:
    """A release up to and including LEGACY_LAST, candidates of those versions too"""
    return release_version(tag).key <= verify_release.parse_version(LEGACY_LAST).key


def release_artifacts(tag: str) -> tuple[Artifact, ...]:
    """The table entries that the release of tag carries"""
    version = release_version(tag)
    return tuple(
        artifact for artifact in ARTIFACTS
        if artifact.since is None or version.key >= verify_release.parse_version(artifact.since).key
    )


def artifact_names(tag: str) -> tuple[str, ...]:
    """The files PROVENANCE.json describes, in order."""
    return tuple(artifact.name for artifact in release_artifacts(tag))


def asset_names(tag: str) -> tuple[str, ...]:
    """Every file of the release: the artifacts, PROVENANCE.json and SHA256SUMS."""
    return (*artifact_names(tag), PROVENANCE, SUMS)


def sums_re(tag: str) -> re.Pattern[str]:
    """SHA256SUMS: the artifacts and PROVENANCE.json, one line each in that order, and nothing else."""
    lines = "".join(rf"([0-9a-f]{{64}})  {re.escape(name)}\n" for name in (*artifact_names(tag), PROVENANCE))
    return re.compile(lines + r"\Z")


def hash_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def checked_object(value: object, keys: set[str], description: str) -> dict:
    if not isinstance(value, dict) or set(value) != keys:
        raise ReleasePublishError(f"invalid {description} fields")
    return value


def strict_json(path: Path) -> dict:
    def no_duplicates(pairs: list[tuple[str, object]]) -> dict:
        result: dict = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f"duplicate JSON key {key!r}")
            result[key] = value
        return result

    try:
        if path.stat().st_size > 16 * 1024:
            raise ReleasePublishError("PROVENANCE.json is unexpectedly large")
        data = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=no_duplicates)
    except (ValueError, UnicodeError, OSError) as error:
        raise ReleasePublishError(f"invalid PROVENANCE.json: {error}") from error
    if not isinstance(data, dict):
        raise ReleasePublishError("invalid provenance fields")
    return data


def check_image_digests(image_digests: Mapping[str, str], tag: str) -> None:
    """One well-formed, nonzero digest for every artifact and for nothing else."""
    names = artifact_names(tag)
    if set(image_digests) != set(names):
        raise ReleasePublishError("image digests must be given for exactly the release artifacts: " + ", ".join(names))
    for name in names:
        digest = image_digests[name]
        if (not isinstance(digest, str) or not re.fullmatch(r"sha256:[0-9a-f]{64}", digest)
                or digest == "sha256:" + "0" * 64):
            raise ReleasePublishError(f"the image digest of {name} must be an immutable SHA256 digest")


def validate_provenance(
    path: Path, artifacts: Mapping[str, Asset], tag: str, repo: str, commit: str, run_id: str,
    image_digests: Mapping[str, str],
) -> None:
    metadata = checked_object(
        strict_json(path), {"schema_version", "repository", "source", "build", "artifacts"}, "provenance",
    )
    if type(metadata["schema_version"]) is not int or metadata["schema_version"] != 2:
        raise ReleasePublishError("unsupported provenance schema version")
    if metadata["repository"] != repo:
        raise ReleasePublishError("provenance repository does not match release repository")
    source = checked_object(metadata["source"], {"tag", "commit"}, "provenance source")
    if source != {"tag": tag, "commit": commit}:
        raise ReleasePublishError("provenance tag or commit does not match release workflow")
    builder = checked_object(metadata["build"], {"github_run_id"}, "provenance build")
    if builder["github_run_id"] != run_id:
        raise ReleasePublishError("provenance run ID differs from the build job")
    if not isinstance(builder["github_run_id"], str) or not RUN_RE.fullmatch(builder["github_run_id"]):
        raise ReleasePublishError("invalid build provenance run ID")
    listed = metadata["artifacts"]
    names = artifact_names(tag)
    if not isinstance(listed, list) or len(listed) != len(names):
        raise ReleasePublishError("provenance must describe exactly the release artifacts, in order")
    for artifact, entry in zip(release_artifacts(tag), listed):
        name = artifact.name
        entry = checked_object(entry, {"name", "sha256", "size", "image"}, "provenance artifact")
        if entry["name"] != name:
            raise ReleasePublishError("provenance must describe exactly the release artifacts, in order")
        bundle = artifacts[name]
        if (entry["sha256"] != bundle.digest or type(entry["size"]) is not int or entry["size"] != bundle.size):
            raise ReleasePublishError(f"provenance identity, hash or size of {name} differs from the uploaded file")
        image = entry["image"]
        if image != f"{artifact.image}@{image_digests[name]}":
            raise ReleasePublishError(f"provenance image of {name} differs from the build job")
        if not isinstance(image, str) or not IMAGE_RE.fullmatch(image) or image.endswith("0" * 64):
            raise ReleasePublishError(f"invalid pinned image of {name} in the provenance")


def local_assets(
    directory: Path, tag: str, repo: str, commit: str, run_id: str, image_digests: Mapping[str, str],
) -> dict[str, Asset]:
    check_image_digests(image_digests, tag)
    assets: dict[str, Asset] = {}
    for name in asset_names(tag):
        path = directory / name
        if path.is_symlink() or not path.is_file():
            raise ReleasePublishError(f"missing or symlinked release asset: {path}")
        size = path.stat().st_size
        if not size:
            raise ReleasePublishError(f"empty release asset: {path}")
        assets[name] = Asset(path=path, digest=hash_file(path), size=size)

    if assets[SUMS].size > SUMS_MAX_BYTES:
        raise ReleasePublishError("SHA256SUMS is unexpectedly large")
    try:
        text = assets[SUMS].path.read_text(encoding="ascii")
    except (UnicodeError, OSError) as error:
        raise ReleasePublishError(f"invalid SHA256SUMS: {error}") from error
    checksum = sums_re(tag).fullmatch(text)
    if checksum is None:
        raise ReleasePublishError(f"SHA256SUMS must contain the {len(artifact_names(tag)) + 1} canonical checksums")
    for name, listed in zip((*artifact_names(tag), PROVENANCE), checksum.groups()):
        if listed != assets[name].digest:
            raise ReleasePublishError("an artifact or the provenance differs from SHA256SUMS")
    artifacts = {name: assets[name] for name in artifact_names(tag)}
    validate_provenance(assets[PROVENANCE].path, artifacts, tag, repo, commit, run_id, image_digests)
    return assets


def release_notes(metainfo: str, version: str) -> str:
    """The description of the AppStream release of version as Markdown: paragraphs, and lists as "- " items, with whitespace collapsed and the Markdown specials of the text escaped, so that the notes show as written."""
    try:
        component = ET.fromstring(metainfo)
    except ET.ParseError as error:
        raise ReleasePublishError(f"invalid AppStream XML: {error}") from error
    entries = [entry for entry in component.findall("releases/release") if entry.get("version") == version]
    if len(entries) != 1:
        raise ReleasePublishError(f"AppStream must have exactly one release {version}")

    def text(element: ET.Element) -> str:
        return MARKDOWN_SPECIALS.sub(r"\\\1", " ".join("".join(element.itertext()).split()))

    description = entries[0].find("description")
    blocks: list[str] = []
    for child in description if description is not None else ():
        if child.tag == "p":
            lines = [text(child)]
        elif child.tag in ("ul", "ol"):
            lines = [f"- {item}" for item in map(text, child.findall("li")) if item]
        else:
            continue
        if any(lines):
            blocks.append("\n".join(lines))
    if not blocks:
        raise ReleasePublishError(
            f"AppStream release {version} has no description: write the release notes with version-bump.sh --notes"
        )
    return "\n\n".join(blocks) + "\n"


# The seconds a request may take: an upload sends the assets still missing from the draft and the AppImage alone is 108 MB, which 180 s would ask for at 5 Mbit/s, while 480 s asks 2 Mbit/s and, with the other caps of the publish job (the gh-pages push 10 minutes, the Pages wait 10, the list wait 1), stays inside its 30 minutes
API_TIMEOUT = 180
UPLOAD_TIMEOUT = 480


def gh(*args: str) -> str:
    try:
        process = subprocess.run(
            ["gh", *args], check=False, capture_output=True, text=True,
            timeout=UPLOAD_TIMEOUT if args[:2] == ("release", "upload") else API_TIMEOUT,
        )
    except (OSError, subprocess.TimeoutExpired) as error:
        raise ReleasePublishError(f"could not run GitHub CLI: {error}") from error
    if process.returncode:
        message = process.stderr.strip() or f"exit status {process.returncode}"
        # gh prints "gh: Not Found (HTTP 404)" and exits 1
        error = GitHubNotFound if "(HTTP 404)" in message else ReleasePublishError
        raise error(f"gh {' '.join(args[:2])} failed: {message}")
    return process.stdout


GhRunner = Callable[..., str]


def github_json(runner: GhRunner, endpoint: str, description: str) -> dict:
    try:
        data = json.loads(runner("api", endpoint))
    except (ValueError, TypeError) as error:
        raise ReleasePublishError(f"GitHub returned invalid {description} JSON") from error
    if not isinstance(data, dict):
        raise ReleasePublishError(f"GitHub returned an invalid {description}")
    return data


def remote_tag_commit(tag: str, repo: str, runner: GhRunner) -> str:
    """Resolve lightweight and annotated GitHub tag refs, never branch names.

    git/ref/tags/<tag> returns the ref object; annotated tags have an object
    of type 'tag', which must be dereferenced via git/tags/<sha> until a
    commit is reached. GitHub release target_commitish is not authoritative
    for an existing tag, so it is intentionally not used here.
    """
    ref = github_json(runner, f"repos/{repo}/git/ref/tags/{tag}", "tag reference")
    if ref.get("ref") != f"refs/tags/{tag}":
        raise ReleasePublishError("GitHub tag reference does not match the release tag")

    target = ref.get("object")
    visited: set[str] = set()
    for _ in range(8):
        if not isinstance(target, dict):
            raise ReleasePublishError("GitHub tag reference is missing its object")
        kind = target.get("type")
        sha = target.get("sha")
        if not isinstance(sha, str) or not COMMIT_RE.fullmatch(sha) or sha == "0" * 40:
            raise ReleasePublishError("GitHub tag reference has an invalid object SHA")
        if kind == "commit":
            return sha
        if kind != "tag":
            raise ReleasePublishError(f"GitHub tag points to unsupported object type: {kind!r}")
        if sha in visited:
            raise ReleasePublishError("GitHub annotated tag contains a reference cycle")
        visited.add(sha)
        annotation = github_json(runner, f"repos/{repo}/git/tags/{sha}", "annotated tag")
        if annotation.get("sha") != sha:
            raise ReleasePublishError("GitHub annotated tag object SHA does not match the request")
        target = annotation.get("object")
    raise ReleasePublishError("GitHub annotated tag chain is too deep")


def require_release_commit(tag: str, repo: str, expected_commit: str, runner: GhRunner) -> None:
    actual = remote_tag_commit(tag, repo, runner)
    if actual != expected_commit:
        raise ReleasePublishError(
            f"remote release tag {tag} points to {actual}, "
            f"not the workflow commit {expected_commit}; refusing publication"
        )


def release_version(tag: str) -> verify_release.Version:
    """The version of a release tag, vX.Y.Z or vX.Y.Z-rc.N."""
    if not TAG_RE.fullmatch(tag):
        raise ReleasePublishError("release tag must be vX.Y.Z or vX.Y.Z-rc.N")
    return verify_release.parse_tag(tag)


def is_prerelease(tag: str) -> bool:
    """A 0.x release and every candidate is a pre-release, never the latest."""
    version = release_version(tag)
    return version.major == 0 or version.is_candidate


def list_releases(repo: str, runner: GhRunner) -> list:
    """The paginated release list: the by-tag endpoint does not show drafts."""
    output = runner("api", "--paginate", f"repos/{repo}/releases?per_page=100")
    # gh prints one JSON array per page, back to back
    decoder = json.JSONDecoder()
    releases: list = []
    position = 0
    try:
        while True:
            while position < len(output) and output[position].isspace():
                position += 1
            if position >= len(output):
                break
            page, position = decoder.raw_decode(output, position)
            if not isinstance(page, list):
                raise ValueError("page is not a list")
            releases.extend(page)
    except (ValueError, TypeError) as error:
        raise ReleasePublishError("GitHub returned invalid release list JSON") from error
    return releases


def pick_release(tag: str, releases: list) -> dict | None:
    found = [release for release in releases if isinstance(release, dict) and release.get("tag_name") == tag]
    if len(found) > 1:
        raise ReleasePublishError(f"{len(found)} releases have the tag {tag}; manual review required")
    if not found:
        return None
    release = found[0]
    if type(release.get("draft")) is not bool or type(release.get("prerelease")) is not bool:
        raise ReleasePublishError("GitHub returned a release without a draft or pre-release state")
    if not isinstance(release.get("assets"), list):
        raise ReleasePublishError("GitHub release asset list is missing")
    return release


def find_release(tag: str, repo: str, runner: GhRunner) -> dict | None:
    return pick_release(tag, list_releases(repo, runner))


def require_newest(tag: str, releases: list) -> None:
    """Refuse a tag that is not above the published releases in the order of verify_release.require_new: a re-run of the failed jobs of an old run would put its version on top of the current repository and offer it to every client; a draft and the release of the tag itself do not count."""
    published = {
        release["tag_name"]: verify_release.parse_tag(release["tag_name"]) for release in releases
        if isinstance(release, dict) and release.get("draft") is not True
        and isinstance(release.get("tag_name"), str) and release["tag_name"] != tag and TAG_RE.fullmatch(release["tag_name"])
    }
    try:
        verify_release.require_new(release_version(tag), published, f"tag {tag}")
    except verify_release.ReleaseError as error:
        raise ReleasePublishError(str(error)) from error


def get_release(tag: str, repo: str, runner: GhRunner) -> dict:
    release = find_release(tag, repo, runner)
    if release is None:
        raise ReleasePublishError(f"release {tag} is not in the release list")
    return release


def wait_for_release(tag: str, repo: str, runner: GhRunner, sleep: Callable[[float], None]) -> dict:
    """A draft that was just created can take a moment to show up in the list."""
    polls = LIST_WAIT_SECONDS // LIST_POLL_SECONDS
    for poll in range(polls + 1):
        release = find_release(tag, repo, runner)
        if release is not None:
            return release
        if poll < polls:
            sleep(LIST_POLL_SECONDS)
    raise ReleasePublishError(f"the new draft {tag} is not in the release list after {LIST_WAIT_SECONDS}s")


def require_latest_state(tag: str, repo: str, prerelease: bool, runner: GhRunner) -> None:
    """A 0.x release must not be the latest release (none at all is fine); from 1.0.0 on it must be."""
    try:
        latest = github_json(runner, f"repos/{repo}/releases/latest", "latest release").get("tag_name")
    except GitHubNotFound:
        latest = None
    if prerelease and latest == tag:
        raise ReleasePublishError(f"pre-release {tag} is the latest release")
    if not prerelease and latest != tag:
        raise ReleasePublishError(f"the latest release is {latest}, not {tag}")


def missing_or_mismatched(release: dict, assets: dict[str, Asset]) -> list[str]:
    found: dict[str, dict] = {}
    for asset in release["assets"]:
        if not isinstance(asset, dict) or not isinstance(asset.get("name"), str):
            raise ReleasePublishError("GitHub returned an invalid asset entry")
        name = asset["name"]
        if name not in assets:
            raise ReleasePublishError(f"unexpected release asset {name!r}; manual review required")
        if name in found:
            raise ReleasePublishError(f"duplicate remote release asset {name!r}")
        found[name] = asset
    return [
        name for name, expected in assets.items()
        if name not in found
        or found[name].get("digest") != f"sha256:{expected.digest}"
        or type(found[name].get("size")) is not int
        or found[name]["size"] != expected.size
        or found[name].get("state") != "uploaded"
    ]


def publish(
    tag: str, directory: Path, repo: str, expected_commit: str,
    expected_run_id: str, expected_image_digests: Mapping[str, str], runner: GhRunner = gh,
    *, site: Callable[[], None] | None, sleep: Callable[[float], None] = time.sleep,
) -> str:
    """Verify the assets, run site() (push gh-pages, wait for Pages), then publish; until then the release is a draft. A candidate never runs site, so it may be None for it and for nothing else."""
    candidate = release_version(tag).is_candidate
    if site is None and not candidate:
        raise ReleasePublishError("a stable release needs the site step")
    if not REPO_RE.fullmatch(repo) or ".." in repo or repo.endswith("."):
        raise ReleasePublishError("GITHUB_REPOSITORY must be a valid owner/repository")
    if not isinstance(expected_commit, str) or not COMMIT_RE.fullmatch(expected_commit) or expected_commit == "0" * 40:
        raise ReleasePublishError("RELEASE_COMMIT must be a full, nonzero lowercase Git commit SHA")
    if not isinstance(expected_run_id, str) or not RUN_RE.fullmatch(expected_run_id):
        raise ReleasePublishError("GITHUB_RUN_ID must be a positive decimal run ID")
    assets = local_assets(directory, tag, repo, expected_commit, expected_run_id, expected_image_digests)
    try:
        metainfo = METAINFO.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as error:
        raise ReleasePublishError(f"cannot read the AppStream metadata: {error}") from error
    notes = release_notes(metainfo, tag[1:])
    # The server's tag ref may have changed since the workflow was triggered.
    # Refuse even creating a draft if the released tag is not the built commit.
    require_release_commit(tag, repo, expected_commit, runner)

    prerelease = is_prerelease(tag)
    # A re-run resumes the release it finds; GitHub may accept a second draft for the same tag, so create only when there is none
    releases = list_releases(repo, runner)
    require_newest(tag, releases)
    release = pick_release(tag, releases)
    if release is None:
        try:
            with tempfile.TemporaryDirectory(prefix="kinefin-notes.") as scratch:
                notes_file = Path(scratch) / "notes.md"
                notes_file.write_text(notes, encoding="utf-8")
                # The title is the bare version (0.9.1, 1.0.0-rc.2), without the product name, like every release of the repository
                runner(
                    "release", "create", tag, "--draft", "--verify-tag", "--notes-file", str(notes_file),
                    *(["--prerelease"] if prerelease else []),
                    "--title", tag[1:], "--repo", repo,
                )
        except ReleasePublishError as error:
            raise ReleasePublishError(f"could not create draft: {error}") from error
        release = wait_for_release(tag, repo, runner, sleep)

    differences = missing_or_mismatched(release, assets)
    if release["draft"] is False:
        if differences:
            raise ReleasePublishError(
                "published release assets differ from local artifacts; refusing to change published assets"
            )
        outcome = f"Release {tag} was already published; all {len(assets)} assets verified"
    else:
        if differences:
            runner(
                "release", "upload", tag,
                *(str(assets[name].path) for name in differences),
                "--clobber", "--repo", repo,
            )

        # GitHub computes immutable SHA256 digests for uploaded release assets.
        # Do not publish if any digest is missing, differs or is still processing.
        checked = get_release(tag, repo, runner)
        if checked["draft"] is not True:
            raise ReleasePublishError("release became published before asset verification")
        unverified = missing_or_mismatched(checked, assets)
        if unverified:
            raise ReleasePublishError(f"release remains draft: unverified assets: {', '.join(unverified)}")
        outcome = f"Published release {tag}; all {len(assets)} assets match local SHA256 digests"

    # Nothing goes to gh-pages for a tag that moved during the uploads
    require_release_commit(tag, repo, expected_commit, runner)
    # A release that was published by hand gets its site too; a candidate never reaches gh-pages
    if not candidate:
        site()

    # Re-check after uploads and the Pages wait: a force-pushed tag must not cause publishing a valid bundle against a different revision; tag protection is still required to avoid a race between this query and the release edit
    require_release_commit(tag, repo, expected_commit, runner)
    # The wait is long: an asset replaced meanwhile must not go public
    before_edit = get_release(tag, repo, runner)
    if before_edit["draft"] is not release["draft"] or missing_or_mismatched(before_edit, assets):
        raise ReleasePublishError("the release changed while the repository was being published; refusing publication")
    runner(
        "release", "edit", tag, "--draft=false",
        f"--prerelease={str(prerelease).lower()}", f"--latest={str(not prerelease).lower()}", "--repo", repo,
    )
    final = get_release(tag, repo, runner)
    if final["draft"] is not False or final["prerelease"] is not prerelease or missing_or_mismatched(final, assets):
        raise ReleasePublishError("release publication state or asset digests could not be confirmed")
    require_latest_state(tag, repo, prerelease, runner)
    kind = "a pre-release, not the latest release" if prerelease else "the latest release"
    served = "" if candidate else "Pages serves the repository; "
    return f"{outcome}; {served}{tag} is {kind}"


def site_step(tag: str, environ: Mapping[str, str], repo: str, scratch: Path) -> Callable[[], None]:
    """Validate the site inputs now, before any request, and return the step that pushes gh-pages and waits for Pages."""
    archive = Path(environ.get("SITE_TAR", ""))
    expected = environ.get("EXPECT_SITE_SHA256", "")
    base = environ.get("SITE_BASE_SHA", "")
    url = environ.get("SITE_URL", "")
    remote = environ.get("REPO_REMOTE") or f"https://github.com/{repo}.git"
    if not environ.get("SITE_TAR") or archive.is_symlink() or not archive.is_file():
        raise ReleasePublishError("SITE_TAR must be the site archive of the finish job")
    if not publish_site.DIGEST_RE.fullmatch(expected):
        raise ReleasePublishError("EXPECT_SITE_SHA256 must be a lowercase SHA-256 digest")
    if hash_file(archive) != expected:
        raise ReleasePublishError("the site archive is not the one the finish job produced")
    # Before any request: a site over the limit of gh-pages must not leave a draft behind
    publish_site.require_site_fits(archive)
    if base != "-" and not COMMIT_RE.fullmatch(base):
        raise ReleasePublishError("SITE_BASE_SHA must be - or a full commit id")
    if not SITE_URL_RE.fullmatch(url):
        raise ReleasePublishError("SITE_URL must be an https URL without a trailing slash")
    if not publish_site.REMOTE_RE.fullmatch(remote):
        raise ReleasePublishError("REPO_REMOTE must be an https or file URL")
    site_dir = scratch / "site"

    def step() -> None:
        publish_site.publish(archive, expected, None if base == "-" else base, remote, tag, site_dir)
        publish_site.wait_served(site_dir, url)

    return step


def image_digests_from(environ: Mapping[str, str], tag: str) -> dict[str, str]:
    """The build image digest of every artifact of the release of tag, from the variable of its table entry"""
    artifacts = release_artifacts(tag)
    missing = sorted({artifact.image_variable for artifact in artifacts if not environ.get(artifact.image_variable)})
    if missing:
        raise ReleasePublishError(f"{', '.join(missing)} must be the immutable SHA256 digest of the build image")
    return {artifact.name: environ[artifact.image_variable] for artifact in artifacts}


def main() -> int:
    parser = argparse.ArgumentParser(description="Safely publish a verified GitHub release")
    parser.add_argument("tag", help="tag vX.Y.Z or vX.Y.Z-rc.N, already pushed and validated by the release workflow")
    parser.add_argument("assets_dir", type=Path, help="directory containing the artifacts, PROVENANCE.json and SHA256SUMS")
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory(prefix="kinefin-release.") as scratch:
            repo = os.environ.get("GITHUB_REPOSITORY", "")
            # A candidate has no site archive: its job gets none of the site inputs
            candidate = release_version(args.tag).is_candidate
            message = publish(
                args.tag, args.assets_dir, repo,
                os.environ.get("RELEASE_COMMIT", ""),
                os.environ.get("GITHUB_RUN_ID", ""),
                image_digests_from(os.environ, args.tag),
                site=None if candidate else site_step(args.tag, os.environ, repo, Path(scratch)),
            )
    except publish_site.StaleBase as error:
        print(f"release-publish: {error}", file=sys.stderr)
        return 3
    except (ReleasePublishError, publish_site.SitePublishError, OSError) as error:
        print(f"release-publish: {error}", file=sys.stderr)
        return 1
    print(message)
    return 0


if __name__ == "__main__":
    sys.exit(main())
