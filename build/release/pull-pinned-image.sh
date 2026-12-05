#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Pulls the GHCR build image of a package by the digest pinned in the repository, never by its mutable tag: kinefin-flatpak (the default) as flatpak_image_sha256 in build/flatpak/runtime-pins.conf, kinefin-appimage as appimage_image_sha256 in build/appimage/image.conf. The digest of kinefin-flatpak is that of an index with one image per arch (podman picks the host's, and an image of another arch is refused), kinefin-appimage is x86_64 only
set -euo pipefail

image_name=${1-kinefin-flatpak}
if [[ $# -gt 1 ]]; then
    echo 'usage: pull-pinned-image.sh [kinefin-flatpak|kinefin-appimage]' >&2
    exit 2
fi

# The pin comes from the file alone: an inherited variable of the same name must not stand in for a missing key
case $image_name in
    kinefin-flatpak)
        unset flatpak_image_sha256
        # shellcheck source=build/flatpak/runtime-pins.conf
        . "$(dirname "$0")/../flatpak/runtime-pins.conf"
        key=flatpak_image_sha256
        pin_file=build/flatpak/runtime-pins.conf
        digest=${flatpak_image_sha256:-}
        local_tag=fedora45
        label=Flatpak
        hosts='x86_64 aarch64'
        ;;
    kinefin-appimage)
        unset appimage_image_sha256
        # shellcheck source=build/appimage/image.conf
        . "$(dirname "$0")/../appimage/image.conf"
        key=appimage_image_sha256
        pin_file=build/appimage/image.conf
        digest=${appimage_image_sha256:-}
        local_tag=arch
        label=AppImage
        hosts=x86_64
        ;;
    *)
        echo 'usage: pull-pinned-image.sh [kinefin-flatpak|kinefin-appimage]' >&2
        exit 2
        ;;
esac

if [[ ! "$digest" =~ ^[0-9a-f]{64}$ ]]; then
    echo "release-image: $key in $pin_file must be 64 lowercase hex digits" >&2
    exit 1
fi

host=$(uname -m)
if [[ " $hosts " != *" $host "* ]]; then
    echo "release-image: no $image_name image for the arch $host of this host" >&2
    exit 1
fi
# Podman names the arches of an image as Go does
case $host in
    x86_64) want=amd64 ;;
    aarch64) want=arm64 ;;
esac

if [[ -z "${GHCR_TOKEN:-}" || -z "${GHCR_USER:-}" ]]; then
    echo 'release-image: GHCR_TOKEN and GHCR_USER are required' >&2
    exit 1
fi

image="ghcr.io/the-beper/${image_name}@sha256:${digest}"
# The build scripts expect the local name; only the digest reference is pulled, the mutable tag is never looked up
printf '%s\n' "$GHCR_TOKEN" | podman login ghcr.io -u "$GHCR_USER" --password-stdin >/dev/null
# The token stays in podman's auth file only while this script runs, whatever its outcome
trap 'podman logout ghcr.io >/dev/null' EXIT
podman pull "$image"
# A pin of a single-arch image, or an index without the host's arch, gives an image that runs only under emulation, if at all
arch=$(podman image inspect --format '{{.Architecture}}' "$image")
if [[ "$arch" != "$want" ]]; then
    echo "release-image: $image is $arch, this $host host needs $want" >&2
    exit 1
fi
podman tag "$image" "localhost/${image_name}:${local_tag}"

if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
    # shellcheck disable=SC2016 # the backticks are Markdown code in the step summary, not a command substitution
    printf '%s release build image: `%s`\n' "$label" "$image" >> "$GITHUB_STEP_SUMMARY"
fi
# The digest the build used, as an output of the step: the verify job records it in the provenance
if [[ -n "${GITHUB_OUTPUT:-}" ]]; then
    printf 'digest=sha256:%s\n' "$digest" >> "$GITHUB_OUTPUT"
fi
printf 'Using %s build image %s\n' "$label" "$image"
