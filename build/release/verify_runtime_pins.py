#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fail closed when the Flatpak KDE runtime pins drift from the manifest or the AppImage image pin is malformed.

This is an offline consistency gate, not an online check that the pinned OSTree
commits still exist on Flathub or that the pinned image digests still exist on
ghcr. The build performs that check by installing and pulling them.
"""

from __future__ import annotations

from pathlib import Path
import re
import sys


ROOT = Path(__file__).resolve().parents[2]
PIN_FILE = ROOT / "build/flatpak/runtime-pins.conf"
IMAGE_PIN_FILE = ROOT / "build/appimage/image.conf"
IMAGE_PIN_KEY = "appimage_image_sha256"
MANIFEST = ROOT / "build/flatpak/io.github.the_beper.Kinefin.yml"
BUILD = ROOT / "build/flatpak/build-flatpak.sh"
SMOKE = ROOT / "build/flatpak/test-flatpak.sh"
# The arches the Flatpak is built for: the OSTree commits of a runtime differ per arch, so each has its own pair
ARCHES = ("x86_64", "aarch64")
COMMIT_KEYS = tuple(f"{name}_{arch}" for arch in ARCHES for name in ("sdk_commit", "platform_commit"))
PIN_KEYS = frozenset({"sdk", "platform", *COMMIT_KEYS, "flatpak_image_sha256"})
# A script assigning one of these copies a pin; the unsuffixed names are those of the single-arch file
ASSIGNED = re.compile(r"^\s*(?:export\s+)?(?:" + "|".join(sorted(PIN_KEYS | {"sdk_commit", "platform_commit"})) + r")=", re.MULTILINE)
PIN_LINE = re.compile(r"([a-z0-9_]+)=([A-Za-z0-9./]+)\Z")
SHA256 = re.compile(r"[a-f0-9]{64}\Z")
VERSION = re.compile(r"[1-9][0-9]*(?:\.[0-9]+)+\Z")


class PinError(ValueError):
    """Invalid, inconsistent or unconsumed runtime pins."""


def read_assignments(contents: str, label: str, allowed: frozenset[str]) -> dict[str, str]:
    """Read only the permitted plain shell assignments of a pin file, each key once; no shell execution."""
    values: dict[str, str] = {}
    for line_number, line in enumerate(contents.splitlines(), 1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        match = PIN_LINE.fullmatch(line)
        if not match:
            raise PinError(f"invalid {label} assignment at line {line_number}")
        key, value = match.groups()
        if key not in allowed:
            raise PinError(f"unknown {label} key: {key}")
        if key in values:
            raise PinError(f"duplicate {label} key: {key}")
        values[key] = value
    return values


def read_image_pin(contents: str) -> str:
    """The digest of build/appimage/image.conf, which pull-pinned-image.sh sources: one assignment of one key, a nonzero lowercase SHA-256, nothing else."""
    values = read_assignments(contents, "image.conf", frozenset({IMAGE_PIN_KEY}))
    if IMAGE_PIN_KEY not in values:
        raise PinError(f"image.conf is missing the key {IMAGE_PIN_KEY}")
    if not SHA256.fullmatch(values[IMAGE_PIN_KEY]) or values[IMAGE_PIN_KEY] == "0" * 64:
        raise PinError(f"{IMAGE_PIN_KEY} must be a nonzero lowercase SHA-256 image digest")
    return values[IMAGE_PIN_KEY]


def read_pins(contents: str) -> dict[str, str]:
    """Read only the permitted plain shell assignments; no shell execution."""
    values = read_assignments(contents, "runtime-pins.conf", PIN_KEYS)
    if values.keys() != PIN_KEYS:
        raise PinError(f"runtime-pins.conf is missing keys: {', '.join(sorted(PIN_KEYS - values.keys()))}")
    for key, what in (*((key, "OSTree commit") for key in COMMIT_KEYS), ("flatpak_image_sha256", "image digest")):
        if not SHA256.fullmatch(values[key]) or values[key] == "0" * 64:
            raise PinError(f"{key} must be a nonzero lowercase SHA-256 {what}")
    return values


def read_top_level(manifest: str, key: str) -> str:
    """Require exactly one unambiguous top-level scalar in this YAML manifest."""
    matches = re.findall(rf"^{re.escape(key)}:[ \t]*([^\n#]+?)[ \t]*(?:#.*)?$", manifest, re.MULTILINE)
    if len(matches) != 1:
        raise PinError(f"Flatpak manifest requires exactly one top-level {key}")
    value = matches[0].strip()
    if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
        value = value[1:-1]
    return value


def check(pins: str, manifest: str, build_script: str, smoke_script: str) -> dict[str, str]:
    """Validate the shared pins and confirm both scripts consume the same file."""
    values = read_pins(pins)
    runtime = read_top_level(manifest, "runtime")
    sdk = read_top_level(manifest, "sdk")
    version = read_top_level(manifest, "runtime-version")
    if runtime != "org.kde.Platform" or sdk != "org.kde.Sdk":
        raise PinError("Flatpak manifest must use the KDE Platform and SDK")
    if not VERSION.fullmatch(version):
        raise PinError("invalid Flatpak runtime-version")
    for key, name in (("sdk", sdk), ("platform", runtime)):
        expected = f"{name}//{version}"
        if values[key] != expected:
            raise PinError(f"{key} pin {values[key]!r} does not match manifest {expected!r}")
    source = '. "$(dirname "$0")/runtime-pins.conf"'
    for script, label in ((build_script, "build-flatpak.sh"), (smoke_script, "test-flatpak.sh")):
        if script.count(source) != 1:
            raise PinError(f"{label} must source the shared runtime-pins.conf exactly once")
        if ASSIGNED.search(script):
            raise PinError(f"{label} contains duplicate hard-coded runtime pins")
    mount = '-v "$root/build/flatpak/runtime-pins.conf:/runtime-pins.conf:ro"'
    if smoke_script.count(mount) != 1:
        raise PinError("test-flatpak.sh must mount runtime-pins.conf read-only into the smoke container")
    return values


def main() -> int:
    try:
        pins = check(
            PIN_FILE.read_text(encoding="utf-8"),
            MANIFEST.read_text(encoding="utf-8"),
            BUILD.read_text(encoding="utf-8"),
            SMOKE.read_text(encoding="utf-8"),
        )
        read_image_pin(IMAGE_PIN_FILE.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, PinError) as error:
        print(f"runtime-pin-verify: {error}", file=sys.stderr)
        return 1
    print(f"KDE runtime pins verified: {pins['sdk']} and {pins['platform']}; AppImage image pin verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
