#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run source-only release checks together; never publish or modify sources.

This is not a substitute for the GitHub CI gate, real-tag release, Flatpak smoke
or Jellyfin/Plasma host acceptance. It can be run before release credentials
are available. Optional --tag verifies release metadata and, for a stable tag, a
clean tagged checkout suitable for a Flathub manifest (a release candidate never
goes to Flathub). The Flatpak build image digest is the
flatpak_image_sha256 pin of build/flatpak/runtime-pins.conf, which
verify_runtime_pins.py checks with the other source gates.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import sys

# Python -I does not include the script's directory on sys.path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import verify_release  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
COMMANDS = (
    "verify_action_pins.py",
    "verify_runtime_pins.py",
    "verify_flatpak_sources.py",
    "verify_flatpak_permissions.py",
    "verify_release_branding.py",
)
TAG = verify_release.TAG


class PreflightError(Exception):
    """A source-only release preparation gate failed."""


def verify(tag: str | None = None, *, runner=subprocess.run) -> None:
    if tag is not None and not TAG.fullmatch(tag):
        raise PreflightError("tag must be vX.Y.Z or vX.Y.Z-rc.N")
    commands = [[sys.executable, "-I", str(ROOT / "build/release" / script)] for script in COMMANDS]
    if tag:
        commands.append([sys.executable, "-I", str(ROOT / "build/release/verify_release.py"), tag])
        # Flathub gets stable versions only
        if not verify_release.parse_tag(tag).is_candidate:
            commands.append([sys.executable, "-I", str(ROOT / "build/release/prepare_flathub.py"), "--dry-run", tag])
    for command in commands:
        try:
            result = runner(command, cwd=ROOT, check=False, stdout=subprocess.DEVNULL, timeout=120)
        except (OSError, subprocess.TimeoutExpired) as error:
            raise PreflightError(f"cannot finish {Path(command[2]).name}: {error}") from error
        if result.returncode != 0:
            raise PreflightError(f"{Path(command[2]).name} failed (exit {result.returncode})")


def main() -> int:
    parser = argparse.ArgumentParser(description="Check Kinefin release sources without modifying or publishing")
    parser.add_argument("--tag", help="existing, checked-out Git release tag, vX.Y.Z or vX.Y.Z-rc.N")
    args = parser.parse_args()
    try:
        verify(args.tag)
    except PreflightError as error:
        print(f"release-preflight: {error}", file=sys.stderr)
        return 1
    print("Offline release-source checks passed; this does not verify a build, live server or desktop session.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
