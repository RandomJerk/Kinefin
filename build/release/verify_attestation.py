#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify GitHub's signed SLSA attestation for the exact artifacts of a Kinefin release.

Unlike SHA256SUMS or PROVENANCE.json, this validates the attestation's
signature, subject digest and signer/source identity through GitHub CLI.
GitHub CLI fetches attestations over the network unless configured otherwise.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import sys
from typing import Callable

# Python -I does not include the script's directory on sys.path.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import publish_release as publisher  # noqa: E402

WORKFLOW = ".github/workflows/release.yml"
DEFAULT_REPOSITORY = "the-beper/Kinefin"


class AttestationError(ValueError):
    """The signed attestation could not be trusted or verified."""


def verify(
    artifact: Path, repository: str, commit: str, tag: str,
    *, runner: Callable[..., subprocess.CompletedProcess[str]] = subprocess.run,
) -> None:
    """Fail closed unless a signed attestation matches independently known inputs. The file must be an artifact of the release."""
    if (not publisher.REPO_RE.fullmatch(repository) or ".." in repository
            or repository.endswith(".")):
        raise AttestationError("repository must be a valid trusted owner/name")
    if not publisher.COMMIT_RE.fullmatch(commit) or commit == "0" * 40:
        raise AttestationError("commit must be an independently trusted full lowercase Git SHA")
    if not publisher.TAG_RE.fullmatch(tag):
        raise AttestationError("tag must be vX.Y.Z or vX.Y.Z-rc.N")
    if artifact.name not in publisher.artifact_names(tag):
        raise AttestationError(f"{artifact.name} is not an artifact of the release")
    if artifact.is_symlink() or not artifact.is_file():
        raise AttestationError(f"missing or symlinked artifact: {artifact}")
    if artifact.stat().st_size <= 0:
        raise AttestationError(f"empty artifact: {artifact}")

    # All three expectations must come from the caller, never the downloaded
    # unsigned PROVENANCE.json. The CLI checks the subject bytes, Sigstore
    # certificate, source SHA, release ref and signer workflow together.
    args = [
        "gh", "attestation", "verify", str(artifact.resolve()),
        "--repo", repository,
        "--signer-workflow", f"{repository}/{WORKFLOW}",
        "--source-digest", commit,
        "--source-ref", f"refs/tags/{tag}",
    ]
    try:
        process = runner(args, capture_output=True, text=True, timeout=120, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise AttestationError(f"unable to verify GitHub attestation: {error}") from error
    if process.returncode:
        detail = (process.stderr or process.stdout or "verification failed").strip()
        raise AttestationError(f"GitHub attestation rejected: {detail[:1000]}")


def verify_all(
    files: list[Path], repository: str, commit: str, tag: str,
    *, complete: bool = True, runner: Callable[..., subprocess.CompletedProcess[str]] = subprocess.run,
) -> None:
    """Artifacts of the release of tag, each once, and no other file. With complete, every artifact of the release"""
    names = [file.name for file in files]
    try:
        wanted = publisher.artifact_names(tag)
    except publisher.ReleasePublishError as error:
        raise AttestationError(str(error)) from error
    if not names or len(set(names)) != len(names) or not set(names) <= set(wanted) or (complete and set(names) != set(wanted)):
        raise AttestationError(
            ("the files must be exactly " if complete else "the files must be some of ") + ", ".join(wanted) + ", each once"
        )
    for file in files:
        verify(file, repository, commit, tag, runner=runner)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Verify the signed GitHub Actions attestation of every artifact of a Kinefin release (requires gh and network)",
    )
    parser.add_argument("files", type=Path, nargs="+", help="downloaded artifacts of the release, e.g. Kinefin-x86_64.flatpak and Kinefin-aarch64.flatpak")
    parser.add_argument("--complete", action="store_true", help="require every artifact of the release, as the release workflow does")
    parser.add_argument("--repository", default=DEFAULT_REPOSITORY, help="trusted GitHub owner/repo")
    parser.add_argument("--commit", required=True, help="trusted full source commit SHA")
    parser.add_argument("--tag", required=True, help="trusted release tag, e.g. v1.2.3 or v1.3.0-rc.1")
    args = parser.parse_args()
    try:
        verify_all(args.files, args.repository, args.commit, args.tag, complete=args.complete)
    except (AttestationError, OSError) as error:
        print(f"release-attestation: {error}", file=sys.stderr)
        return 1
    # A subset check by hand must not read as the whole release
    total = len(publisher.artifact_names(args.tag))
    print(f"Verified signed attestations of {len(args.files)} of {total} artifacts: {args.repository} {args.tag} ({args.commit})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
