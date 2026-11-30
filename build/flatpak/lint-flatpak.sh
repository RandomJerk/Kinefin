#!/bin/sh
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs Flathub's flatpak-builder-lint, in podman, on the AppStream metainfo and on the OSTree repository that build-flatpak.sh exported (dist/flatpak-repo, or $KINEFIN_FLATPAK_REPO). An error fails, and so does a warning that is not accepted below. The checked-in manifest is not linted: its type: dir source is an error that the linter grants no exception for
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
# The image of flatpak-builder-lint commit 46aac15c31e6290fc1b578ae9d40f93ae563336f (its tag on ghcr), an index of an amd64 and an arm64 image; bumped by hand, like the checker image of sources.yml
image=ghcr.io/flathub/flatpak-builder-lint@sha256:3b30c3271880f14c9ba2a057795861c9dcfcc3322ab6e45d4d491311b232d9e7
id=io.github.the_beper.Kinefin
repo=$(readlink -m "${KINEFIN_FLATPAK_REPO:-$root/dist/flatpak-repo}")
[ -f "$repo/config" ] || { echo "lint-flatpak.sh: no OSTree repository at $repo: run build/flatpak/build-flatpak.sh first" >&2; exit 1; }

# The accepted findings, with their reasons in CONTRIBUTING.md (Flatpak): Flathub's own build mirrors the screenshots, and Wayland is the tested platform
exceptions=$(mktemp)
trap 'rm -f "$exceptions"' EXIT
printf '{"%s": ["appstream-external-screenshot-url", "appstream-screenshots-not-mirrored-in-ostree", "finish-args-only-wayland"]}\n' "$id" > "$exceptions"

# Offline, as the metainfo check needs no network: an unreachable screenshot fails the repository check below, since appstreamcli compose drops it from the catalogue
podman run --rm --network=none --security-opt label=disable -e AS_VALIDATE_NONET=1 \
    -v "$root/data/$id.metainfo.xml:/lint/$id.metainfo.xml:ro" \
    "$image" appstream "/lint/$id.metainfo.xml"

# With network: the app id check opens the GitHub project and the runtime check reads Flathub's end-of-life data
status=0
report=$(podman run --rm --security-opt label=disable \
    -v "$repo:/lint/repo:ro" -v "$exceptions:/lint/exceptions.json:ro" \
    "$image" --exceptions --user-exceptions /lint/exceptions.json repo /lint/repo) || status=$?
printf '%s\n' "$report"
[ "$status" -eq 0 ] || { echo "lint-flatpak.sh: flatpak-builder-lint found errors in $repo" >&2; exit 1; }
case $report in
    *'"warnings"'*) echo "lint-flatpak.sh: a warning that is not accepted: fix it, or accept it here with its reason in CONTRIBUTING.md" >&2; exit 1 ;;
esac
echo "flatpak-builder-lint: no error and no unaccepted warning"
