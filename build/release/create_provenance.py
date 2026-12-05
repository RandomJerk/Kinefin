#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Create a deterministic, self-reported build record for a Kinefin release.

This is an auditable manifest, NOT a signed provenance attestation. It records
inputs selected by the release workflow and the hash of every finished artifact.
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

# Python -I does not include the script's directory on sys.path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import publish_release as publisher  # noqa: E402
import verify_release  # noqa: E402


TAG_RE = verify_release.TAG
COMMIT_RE = re.compile(r"[0-9a-f]{40}\Z")
SHA_RE = re.compile(r"[0-9a-f]{64}\Z")
RUN_RE = re.compile(r"[1-9][0-9]*\Z")
REPO_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]*/[A-Za-z0-9][A-Za-z0-9_.-]*\Z")


class ProvenanceError(Exception):
    """The metadata should not be created."""


def describe(path: Path, expected_sha256: str, image_digest: str, image: str) -> dict:
    """image: the ghcr repository of the image the artifact was built in"""
    if path.is_symlink() or not path.is_file():
        raise ProvenanceError(f"missing, symlinked or not a regular file: {path}")
    if not SHA_RE.fullmatch(expected_sha256) or expected_sha256 == "0" * 64:
        raise ProvenanceError(f"invalid expected SHA256 for {path.name}")
    if not image_digest.startswith("sha256:") or not SHA_RE.fullmatch(image_digest[7:]) or image_digest[7:] == "0" * 64:
        raise ProvenanceError(f"invalid pinned build image digest for {path.name}")
    size = 0
    hasher = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            size += len(chunk)
            hasher.update(chunk)
    if size == 0 or hasher.hexdigest() != expected_sha256:
        raise ProvenanceError(f"{path.name} is empty or differs from the build job SHA256")
    return {"name": path.name, "sha256": expected_sha256, "size": size, "image": f"{image}@{image_digest}"}


def create(
    tag: str, commit: str, repository: str, run_id: str,
    artifacts: list[tuple[Path, str, str]], output: Path,
) -> dict:
    """artifacts: (path, expected SHA256, image digest) of every artifact of the release"""
    if not TAG_RE.fullmatch(tag):
        raise ProvenanceError("invalid release tag (expected vX.Y.Z or vX.Y.Z-rc.N)")
    if not COMMIT_RE.fullmatch(commit) or commit == "0" * 40:
        raise ProvenanceError("invalid release commit")
    if not REPO_RE.fullmatch(repository) or ".." in repository or repository.endswith("."):
        raise ProvenanceError("invalid GitHub repository")
    if not RUN_RE.fullmatch(run_id):
        raise ProvenanceError("invalid GitHub run ID")
    given = [path.name for path, _, _ in artifacts]
    wanted = publisher.artifact_names(tag)
    if len(set(given)) != len(given) or set(given) != set(wanted):
        raise ProvenanceError("the artifacts must be exactly " + ", ".join(wanted) + ", each once")
    if output.is_symlink() or output.exists() and not output.is_file():
        raise ProvenanceError("provenance output must be a regular file")

    by_name = {path.name: (path, sha256, image) for path, sha256, image in artifacts}
    repositories = {artifact.name: artifact.image for artifact in publisher.release_artifacts(tag)}
    record = {
        "schema_version": 2,
        "repository": repository,
        "source": {"tag": tag, "commit": commit},
        "build": {"github_run_id": run_id},
        "artifacts": [describe(*by_name[name], repositories[name]) for name in wanted],
    }
    encoded = (json.dumps(record, sort_keys=True, indent=2) + "\n").encode("ascii")
    if output.exists():
        if output.read_bytes() != encoded:
            raise ProvenanceError("refusing to replace different provenance output")
    else:
        output.write_bytes(encoded)
    return record


def main() -> int:
    parser = argparse.ArgumentParser(description="Write verified, self-reported release metadata")
    parser.add_argument("--tag", required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--repository", required=True)
    parser.add_argument("--run-id", required=True)
    parser.add_argument(
        "--artifact", nargs=3, action="append", required=True,
        metavar=("PATH", "EXPECTED_SHA256", "IMAGE_DIGEST"),
        help="an artifact, its SHA256 from the job that made it and the sha256:... digest of the image it was built in; once per artifact of the release",
    )
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        record = create(
            args.tag, args.commit, args.repository, args.run_id,
            [(Path(path), sha256, image) for path, sha256, image in args.artifact], args.output,
        )
    except (ProvenanceError, publisher.ReleasePublishError, OSError, UnicodeError) as error:
        print(f"release-provenance: {error}", file=sys.stderr)
        return 1
    print(f"Release {record['source']['tag']} provenance written: {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
