#!/bin/sh
# Builds an OSTree repository (dist/flatpak-repo, or $KINEFIN_FLATPAK_REPO) and dist/Kinefin-<arch>.flatpak, for the host's arch (x86_64 or aarch64), inside a throw-away rootless podman container. The runtimes live in the podman volume "kinefin-flatpak" and the flatpak-builder state (module cache, sources, ccache) in the volume "kinefin-flatpak-state", or in the host directory $KINEFIN_FLATPAK_STATE_DIR that CI caches between runs; nothing lands on the host otherwise.
# Usage: [KINEFIN_FLATPAK_BRANCH=stable|beta] build/flatpak/build-flatpak.sh [flatpak-builder options...]
# KINEFIN_FLATPAK_BRANCH is the branch the app is built and bundled as: stable (the default, and what every local and CI build uses) or beta, which the release workflow sets for a release candidate
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
image=localhost/kinefin-flatpak:fedora45
branch=${KINEFIN_FLATPAK_BRANCH-stable}
case $branch in
    stable | beta) ;;
    *) echo "KINEFIN_FLATPAK_BRANCH must be stable or beta, not '$branch'" >&2; exit 1 ;;
esac
export KINEFIN_FLATPAK_BRANCH="$branch"

# A real CMake project is required: missing source must fail rather than silently reporting success and skipping the artifact/smoke-test gates
[ -f "$root/CMakeLists.txt" ] || { echo "missing required CMakeLists.txt" >&2; exit 1; }

# TODO (first release): drop the build id. Until then About names a local build after its build time, taken once on the host (the container runs in UTC); CI and release builds (CI set) keep the version, and an id passed in, even empty, is kept
if [ -z "${KINEFIN_BUILD_ID+set}" ]; then
    if [ -n "${CI:-}" ]; then KINEFIN_BUILD_ID=; else KINEFIN_BUILD_ID=$(date +%Y.%m.%d.%H%M); fi
fi
export KINEFIN_BUILD_ID

if [ ! -e /run/.containerenv ]; then
    # Rootless podman only: root in the container is then the calling user on the host. No --privileged: bubblewrap, the sandbox of flatpak-builder (and of its icon validation), needs /proc unmasked to mount its own (unmask=ALL) and SYS_ADMIN and NET_ADMIN to create namespaces as container root. Without NET_ADMIN, "loopback: Failed RTM_NEWADDR". The capabilities hold inside the container's user namespace only.
    [ "$(podman info --format '{{.Host.Security.Rootless}}')" = true ] || { echo "build-flatpak.sh needs rootless podman" >&2; exit 1; }
    podman image exists "$image" || podman build -t "$image" -f "$root/build/flatpak/Containerfile" "$root/build/flatpak"
    # A leading slash makes podman bind the host directory, otherwise it is the name of a volume
    state=kinefin-flatpak-state
    if [ -n "${KINEFIN_FLATPAK_STATE_DIR:-}" ]; then
        state=$(readlink -m "$KINEFIN_FLATPAK_STATE_DIR")
        mkdir -p "$state"
    fi
    exec podman run --rm --security-opt unmask=ALL --cap-add SYS_ADMIN --cap-add NET_ADMIN --security-opt label=disable --network=host -e KINEFIN_FLATPAK_REPO -e KINEFIN_BUILD_ID -e KINEFIN_FLATPAK_BRANCH \
        -v kinefin-flatpak:/var/lib/flatpak -v "$state:/var/lib/flatpak/builder/state" -v "$root:$root" -w "$root" \
        "$image" "$root/build/flatpak/build-flatpak.sh" "$@"
fi

cd "$root"
# flatpak-builder runs `git init` for its sources: this names the initial branch and silences git's hint
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=init.defaultBranch GIT_CONFIG_VALUE_0=main
# The version is the single source in the root CMakeLists.txt (project(kinefin VERSION X.Y.Z)).
version=$(sed -n 's/^project(kinefin VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
[ -n "$version" ] || { echo "version not found in CMakeLists.txt" >&2; exit 1; }
id=io.github.the_beper.Kinefin
# The build tree holds symlinks to /run, which on the host leads into the document portal and makes file scanners (VS Code, clangd) walk the whole home through it: keep it in the volume, not in the workspace.
builder=/var/lib/flatpak/builder
repo=$(readlink -m "${KINEFIN_FLATPAK_REPO:-dist/flatpak-repo}")
# A repository cloned from gh-pages lacks its empty directories (git keeps none).
if [ -d "$repo" ]; then mkdir -p "$repo/refs/heads" "$repo/refs/mirrors" "$repo/refs/remotes" "$repo/tmp"; fi

flatpak remote-add --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
# Runtime refs and commits are shared with the smoke test. A release gate
# checks them against the manifest before the Flatpak build starts.
# shellcheck source=build/flatpak/runtime-pins.conf
. "$(dirname "$0")/runtime-pins.conf"
# The OSTree commits differ per arch: the host's are picked, and an arch without pins stops here
arch=$(flatpak --default-arch)
case $arch in "" | *[!a-z0-9_]*) echo "unexpected Flatpak arch '$arch'" >&2; exit 1 ;; esac
sdk_pin=$(eval "printf %s \"\${sdk_commit_$arch-}\"")
platform_pin=$(eval "printf %s \"\${platform_commit_$arch-}\"")
[ -n "$sdk_pin" ] && [ -n "$platform_pin" ] || { echo "build/flatpak/runtime-pins.conf has no runtime commits for $arch" >&2; exit 1; }
pin() { # pin REF COMMIT: installs nothing, moves the installed ref to the commit and checks it
    flatpak update -y --noninteractive --commit="$2" "$1"
    pinned "$1" "$2"
}
pinned() { [ "$(flatpak info --show-commit "$1")" = "$2" ] || { echo "$1 is not at the pinned commit $2" >&2; exit 1; }; }
flatpak install -y --noninteractive flathub "$sdk" "$platform"
pin "$sdk" "$sdk_pin"
pin "$platform" "$platform_pin"
mkdir -p dist/tmp

cd build/flatpak
# Read by the root CMakeLists.txt from the copied checkout; removed again so that no other build sees it, and a file a killed build left is never reused
trap 'rm -f "$root/build/flatpak/build-id"' EXIT
rm -f build-id
if [ -n "$KINEFIN_BUILD_ID" ]; then printf '%s\n' "$KINEFIN_BUILD_ID" > build-id; fi
# --ccache: the SDK ships /usr/bin/ccache and flatpak-builder keeps the cache in the state directory, which CI restores
flatpak-builder --force-clean --disable-rofiles-fuse --ccache --default-branch="$branch" \
    --state-dir="$builder/state" --repo="$repo" "$@" \
    "$builder/build" "$id.yml"
cd "$root"
# No --install-deps-from: flatpak-builder would update every installed dependency to the Flathub head.
pinned "$sdk" "$sdk_pin"
pinned "$platform" "$platform_pin"
flatpak build-bundle --arch="$arch" "$repo" "dist/Kinefin-$arch.flatpak" "$id" "$branch"
echo "Built dist/Kinefin-$arch.flatpak"
