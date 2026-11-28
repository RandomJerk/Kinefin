#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Pull the exact GHCR Flatpak build image pinned as flatpak_image_sha256 in build/flatpak/runtime-pins.conf.
# The image is immutable by SHA-256 digest; never fall back to :fedora45.
set -euo pipefail

# The pin comes from the file alone: an inherited variable of the same name must not stand in for a missing key
unset flatpak_image_sha256
# shellcheck source=build/flatpak/runtime-pins.conf
. "$(dirname "$0")/../flatpak/runtime-pins.conf"

digest=${flatpak_image_sha256:-}
if [[ ! "$digest" =~ ^[0-9a-f]{64}$ ]]; then
    echo 'release-image: flatpak_image_sha256 in build/flatpak/runtime-pins.conf must be 64 lowercase hex digits' >&2
    exit 1
fi

if [[ -z "${GHCR_TOKEN:-}" || -z "${GHCR_USER:-}" ]]; then
    echo 'release-image: GHCR_TOKEN and GHCR_USER are required' >&2
    exit 1
fi

image="ghcr.io/the-beper/kinefin-flatpak@sha256:${digest}"
# The release build script expects the local name; only the digest reference is pulled, the mutable fedora45 tag is never looked up
printf '%s\n' "$GHCR_TOKEN" | podman login ghcr.io -u "$GHCR_USER" --password-stdin >/dev/null
podman pull "$image"
podman tag "$image" localhost/kinefin-flatpak:fedora45

if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
    # shellcheck disable=SC2016 # the backticks are Markdown code in the step summary, not a command substitution
    printf 'Flatpak release build image: `%s`\n' "$image" >> "$GITHUB_STEP_SUMMARY"
fi
# The digest the build used, as an output of the step: the verify job records it in the provenance
if [[ -n "${GITHUB_OUTPUT:-}" ]]; then
    printf 'digest=sha256:%s\n' "$digest" >> "$GITHUB_OUTPUT"
fi
printf 'Using Flatpak build image %s\n' "$image"
