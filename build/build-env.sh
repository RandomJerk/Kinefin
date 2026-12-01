#!/bin/sh
# Usage: build/build-env.sh [command...] (default: interactive shell)
# The build image is fedora45 (build/Containerfile); CI runs it from ghcr (images.yml).
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
image=${KINEFIN_BUILD_IMAGE:-localhost/kinefin-build:fedora45}
containerfile=${KINEFIN_BUILD_CONTAINERFILE:-$root/build/Containerfile}

podman image exists "$image" || podman build -t "$image" -f "$containerfile" "$(dirname "$containerfile")"

tty=; [ -t 0 ] && tty=-t

[ "$#" -eq 0 ] && set -- bash
set -- "$image" "$@"
for name in KINEFIN_LIVE_BASE_URL KINEFIN_LIVE_USER KINEFIN_LIVE_PASSWORD KINEFIN_LIVE_ADMIN_USER KINEFIN_LIVE_ADMIN_PASSWORD KINEFIN_LIVE_VERSIONS_ITEM KINEFIN_LIVE_PARTS_ITEM KINEFIN_LIVE_FONTS_ITEM KINEFIN_LIVE_THEME_ITEM KINEFIN_LIVE_ACCOUNT_WRITES KINEFIN_LIVE_MPV_LOG KINEFIN_SHOTS QT_LOGGING_RULES; do
    eval "present=\${$name+x}"
    if [ -n "$present" ]; then set -- "--env=$name" "$@"; fi
done

exec podman run --rm -i $tty --userns=keep-id --network=host --security-opt label=disable \
    -e QT_QPA_PLATFORM=offscreen \
    -e LANG=C.UTF-8 \
    -e XDG_CACHE_HOME=/buildtmp/cache \
    -e PYTHONDONTWRITEBYTECODE=1 \
    -v "$root:$root" -w "$root" \
    -v kinefin-buildtmp:/buildtmp \
    "$@"
# Caches go to the build volume (XDG_CACHE_HOME) and no bytecode is written, so neither lands in the checkout, which is HOME inside (podman gives the keep-id user the working directory as its home)
