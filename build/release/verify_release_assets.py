#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline integrity audit of the files of a Kinefin GitHub release.

Reuse the publisher's strict local checks without invoking the GitHub CLI.
The artifacts, PROVENANCE.json and SHA256SUMS of a release are audited; the
releases up to v0.10.0, before the schema 2 provenance (a single Flatpak bundle),
are audited too, and only against schema 1: a tag above them takes schema 2 only.
These files are unsigned: the result is NOT proof of who built the bundle.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import sys
from typing import Sequence

# Python -I excludes the script directory from the import path. Add only the
# trusted directory containing this script, not the caller's working directory.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import publish_release as publisher  # noqa: E402

IMAGE_PREFIX = "ghcr.io/the-beper/kinefin-flatpak@"
SHA256_RE = re.compile(r"[0-9a-f]{64}\Z")
IMAGE_DIGEST_RE = re.compile(r"sha256:[0-9a-f]{64}\Z")
DEFAULT_REPOSITORY = "the-beper/Kinefin"
LEGACY_BUNDLE = "Kinefin-x86_64.flatpak"


def legacy_schema1_assets(
    directory: Path, tag: str, repo: str, commit: str, run_id: str, image_digest: str,
) -> dict[str, publisher.Asset]:
    """The files of a release up to v0.10.0 (before schema 2): the x86_64 bundle, PROVENANCE.json and SHA256SUMS, one artifact in the provenance"""
    names = (LEGACY_BUNDLE, publisher.PROVENANCE, publisher.SUMS)
    assets: dict[str, publisher.Asset] = {}
    for name in names:
        path = directory / name
        if path.is_symlink() or not path.is_file():
            raise publisher.ReleasePublishError(f"missing or symlinked release asset: {path}")
        size = path.stat().st_size
        if not size:
            raise publisher.ReleasePublishError(f"empty release asset: {path}")
        assets[name] = publisher.Asset(path=path, digest=publisher.hash_file(path), size=size)

    if assets[publisher.SUMS].size > 1024:
        raise publisher.ReleasePublishError("SHA256SUMS is unexpectedly large")
    try:
        text = assets[publisher.SUMS].path.read_text(encoding="ascii")
    except (UnicodeError, OSError) as error:
        raise publisher.ReleasePublishError(f"invalid SHA256SUMS: {error}") from error
    checksum = re.fullmatch(
        rf"([0-9a-f]{{64}})  {re.escape(LEGACY_BUNDLE)}\n([0-9a-f]{{64}})  {re.escape(publisher.PROVENANCE)}\n", text,
    )
    if checksum is None:
        raise publisher.ReleasePublishError("SHA256SUMS must contain the two canonical artifact checksums")
    if checksum.group(1) != assets[LEGACY_BUNDLE].digest or checksum.group(2) != assets[publisher.PROVENANCE].digest:
        raise publisher.ReleasePublishError("Flatpak bundle or provenance differs from SHA256SUMS")

    metadata = publisher.checked_object(
        publisher.strict_json(assets[publisher.PROVENANCE].path),
        {"schema_version", "repository", "source", "build", "artifact"}, "provenance",
    )
    if type(metadata["schema_version"]) is not int or metadata["schema_version"] != 1:
        raise publisher.ReleasePublishError("unsupported provenance schema version")
    if metadata["repository"] != repo:
        raise publisher.ReleasePublishError("provenance repository does not match release repository")
    source = publisher.checked_object(metadata["source"], {"tag", "commit"}, "provenance source")
    if source != {"tag": tag, "commit": commit}:
        raise publisher.ReleasePublishError("provenance tag or commit does not match release workflow")
    builder = publisher.checked_object(metadata["build"], {"github_run_id", "image"}, "provenance build")
    if builder["github_run_id"] != run_id or builder["image"] != IMAGE_PREFIX + image_digest:
        raise publisher.ReleasePublishError("provenance run ID or image differs from the build job")
    if (not isinstance(builder["github_run_id"], str)
            or not publisher.RUN_RE.fullmatch(builder["github_run_id"])
            or not isinstance(builder["image"], str)
            or not publisher.IMAGE_RE.fullmatch(builder["image"])
            or builder["image"].endswith("0" * 64)):
        raise publisher.ReleasePublishError("invalid build provenance run ID or pinned image")
    artifact = publisher.checked_object(metadata["artifact"], {"name", "sha256", "size"}, "provenance artifact")
    bundle = assets[LEGACY_BUNDLE]
    if (artifact["name"] != LEGACY_BUNDLE or artifact["sha256"] != bundle.digest
            or type(artifact["size"]) is not int or artifact["size"] != bundle.size):
        raise publisher.ReleasePublishError("provenance bundle identity, hash or size differs from uploaded bundle")
    return assets


def parse_pins(values: Sequence[str] | None, names: tuple[str, ...], what: str, *, bare: str) -> dict[str, str]:
    """The pins of the form [NAME=]VALUE as a mapping from artifact name to value. A bare value is for every artifact (bare "all") or only for a set of one (bare "single"), where it is not ambiguous"""
    pins: dict[str, str] = {}
    for value in values or ():
        name, separator, rest = value.partition("=")
        if separator:
            if name not in names:
                raise publisher.ReleasePublishError(f"{what} names {name!r}, which is not an artifact of this release")
            targets = [name]
            value = rest
        elif bare == "all" or len(names) == 1:
            targets = list(names)
        else:
            raise publisher.ReleasePublishError(
                f"{what} {value!r} is ambiguous: this release has {len(names)} artifacts, use NAME={value}"
            )
        for target in targets:
            if target in pins and pins[target] != value:
                raise publisher.ReleasePublishError(f"{what} for {target} is given twice with different values")
            pins[target] = value
    return pins


def claimed_images(metadata: dict) -> dict[str, str]:
    """The image digest each artifact of a schema 2 provenance claims, by file name"""
    artifacts = metadata.get("artifacts")
    if not isinstance(artifacts, list):
        raise publisher.ReleasePublishError("invalid provenance artifacts")
    claimed: dict[str, str] = {}
    for entry in artifacts:
        if (not isinstance(entry, dict) or not isinstance(entry.get("name"), str)
                or not isinstance(entry.get("image"), str) or not entry["image"].startswith(IMAGE_PREFIX)):
            raise publisher.ReleasePublishError("invalid provenance artifact image")
        claimed[entry["name"]] = entry["image"][len(IMAGE_PREFIX):]
    return claimed


def verify(
    directory: Path, tag: str, commit: str, repository: str,
    run_id: str | None = None, image_digests: Sequence[str] | None = None,
    expected_sha256: Sequence[str] | None = None,
) -> dict:
    """Verify local files and optional independently supplied expectations.

    The tag, repository and exact commit are mandatory reference values, not
    values learned from the potentially modified release assets themselves.
    image_digests and expected_sha256 are pins of the form [NAME=]VALUE.
    """
    if not publisher.TAG_RE.fullmatch(tag):
        raise publisher.ReleasePublishError("expected tag must be vX.Y.Z or vX.Y.Z-rc.N")
    if not publisher.REPO_RE.fullmatch(repository) or ".." in repository or repository.endswith("."):
        raise publisher.ReleasePublishError("invalid expected GitHub repository")
    if not publisher.COMMIT_RE.fullmatch(commit) or commit == "0" * 40:
        raise publisher.ReleasePublishError("expected commit must be a full lowercase Git SHA")

    provenance = directory / publisher.PROVENANCE
    if provenance.is_symlink() or not provenance.is_file():
        raise publisher.ReleasePublishError(f"missing or symlinked release asset: {provenance}")
    metadata = publisher.strict_json(provenance)
    schema = metadata.get("schema_version")
    if type(schema) is not int or schema not in (1, 2):
        raise publisher.ReleasePublishError("unsupported provenance schema version")
    if schema != (1 if publisher.is_legacy(tag) else 2):
        raise publisher.ReleasePublishError(f"a schema {schema} provenance is not the one of a {tag} release")
    builder = metadata.get("build")
    if not isinstance(builder, dict) or "github_run_id" not in builder:
        raise publisher.ReleasePublishError("invalid provenance build fields")

    names = (LEGACY_BUNDLE,) if schema == 1 else publisher.artifact_names(tag)
    pinned_images = parse_pins(image_digests, names, "image digest", bare="all")
    pinned_sums = parse_pins(expected_sha256, names, "expected SHA256", bare="single")
    for name, value in pinned_images.items():
        if not IMAGE_DIGEST_RE.fullmatch(value) or value == "sha256:" + "0" * 64:
            raise publisher.ReleasePublishError(f"the image digest given for {name} must be sha256: and 64 lowercase hex digits")
    for name, value in pinned_sums.items():
        if not SHA256_RE.fullmatch(value) or value == "0" * 64:
            raise publisher.ReleasePublishError(f"the expected SHA256 given for {name} must be 64 lowercase hex digits")

    # The caller may also pin the run and the images to known values (e.g. from the
    # trusted workflow run); otherwise they are checked for syntax and internal
    # consistency, but remain claims made by the unsigned manifest.
    expected_run_id = builder["github_run_id"] if run_id is None else run_id
    if schema == 1:
        image = builder.get("image")
        if not isinstance(image, str) or not image.startswith(IMAGE_PREFIX):
            raise publisher.ReleasePublishError("invalid provenance build image")
        digests = {LEGACY_BUNDLE: pinned_images.get(LEGACY_BUNDLE, image[len(IMAGE_PREFIX):])}
        assets = legacy_schema1_assets(directory, tag, repository, commit, expected_run_id, digests[LEGACY_BUNDLE])
    else:
        digests = {**claimed_images(metadata), **pinned_images}
        assets = publisher.local_assets(directory, tag, repository, commit, expected_run_id, digests)
    # Reuse the already computed hashes; re-hashing a large Flatpak is expensive.
    artifacts = {}
    for name in names:
        actual = assets[name].digest
        if name in pinned_sums and actual != pinned_sums[name]:
            raise publisher.ReleasePublishError(f"{name} differs from the independently supplied digest")
        artifacts[name] = {"sha256": actual, "image_digest": digests[name]}

    return {
        "tag": tag,
        "repository": repository,
        "commit": commit,
        "schema_version": schema,
        "run_id": expected_run_id,
        "artifacts": artifacts,
        "files": len(assets),
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Verify the artifacts, SHA256SUMS and unsigned PROVENANCE.json of a Kinefin release offline",
    )
    parser.add_argument("tag", help="trusted release tag, e.g. v1.2.3 or v1.3.0-rc.1")
    parser.add_argument("directory", type=Path, help="directory containing the release files")
    parser.add_argument("--commit", required=True, help="expected full Git commit SHA, from a trusted source")
    parser.add_argument("--repository", default=DEFAULT_REPOSITORY, help="expected GitHub owner/repo")
    parser.add_argument("--run-id", help="optional independently known GitHub Actions run ID")
    parser.add_argument(
        "--image-digest", action="append", metavar="[NAME=]DIGEST",
        help="optional independently known sha256:... build-image digest of one artifact, or of every artifact without NAME=; repeatable",
    )
    parser.add_argument(
        "--expected-sha256", action="append", metavar="[NAME=]SHA256",
        help="optional trusted SHA256 of one artifact; without NAME= only for a release with a single artifact; repeatable",
    )
    args = parser.parse_args()
    try:
        result = verify(
            args.directory, args.tag, args.commit, args.repository,
            args.run_id, args.image_digest, args.expected_sha256,
        )
    except (publisher.ReleasePublishError, OSError, TypeError, ValueError) as error:
        print(f"release-audit: {error}", file=sys.stderr)
        return 1
    print(f"Verified {result['files']} local release files for {result['repository']} {result['tag']}")
    print(f"Source commit: {result['commit']}")
    print(f"Run ID (self-reported unless pinned): {result['run_id']}")
    for name, artifact in result["artifacts"].items():
        print(f"{name} SHA256: {artifact['sha256']}")
        print(f"{name} build image (self-reported unless pinned): {artifact['image_digest']}")
    print("Integrity check only: PROVENANCE.json and SHA256SUMS are unsigned; "
          "this does not authenticate the publisher or the build.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
