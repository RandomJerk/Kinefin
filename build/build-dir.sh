#!/bin/sh
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu

usage() {
    cat <<'USAGE'
Usage: build/build-dir.sh [check|dev|asan]

Prints the CMake build tree of this checkout on the build volume (/buildtmp/<checkout folder>-<hash of its path>/<kind>, check by default): build/check.sh, build/dev-run.sh and build/stress.sh use it, so two checkouts or worktrees never build over each other. The compiler cache stays shared. The path is the same on the host and in the build container, which mounts the checkout at its own path.
USAGE
}

case ${1:-check} in
    -h | --help) usage; exit 0 ;;
    check | dev | asan) kind=${1:-check} ;;
    *) usage >&2; exit 2 ;;
esac
root=$(cd "$(dirname "$0")/.." && pwd -P)
hash=$(printf '%s' "$root" | cksum | cut -d ' ' -f 1)
printf '/buildtmp/%s-%x/%s\n' "$(basename "$root")" "$hash" "$kind"
