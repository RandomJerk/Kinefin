#!/bin/sh
# Smoke test of a native package in a clean container of the image its build container starts from (the FROM line of build/package/<format>/Containerfile): installs it with the distribution's package manager, checks its file list (recipes.py check-files), that it holds Qt to the minor version it was built against and the version it reports, and starts it offscreen with tests/shell_smoke.py. Playback, hardware decoding, the keyring, portals and the desktop need a real session and are untested here
set -eu
usage() { echo "usage: build/package/test-package.sh dist/packages/<format>/<package file>" >&2; exit 2; }
[ "$#" -eq 1 ] || usage
case $1 in
    *.rpm) format=rpm ;;
    *.deb) format=deb ;;
    *.pkg.tar.zst) format=arch ;;
    *) usage ;;
esac

if [ ! -e /run/.containerenv ]; then
    root=$(cd "$(dirname "$0")/../.." && pwd)
    package=$(readlink -f "$1")
    [ -f "$package" ] || { echo "no package at $1" >&2; exit 1; }
    [ "$(podman info --format '{{.Host.Security.Rootless}}')" = true ] || { echo "test-package.sh needs rootless podman" >&2; exit 1; }
    base=$(sed -n 's/^FROM //p' "$root/build/package/$format/Containerfile")
    [ -n "$base" ] || { echo "no FROM line in build/package/$format/Containerfile" >&2; exit 1; }
    name=$(basename "$package")
    exec podman run --rm --security-opt label=disable -e LANG=C.UTF-8 \
        -v "$root:/src:ro" -v "$package:/packages/$name:ro" \
        "$base" sh /src/build/package/test-package.sh "/packages/$name"
fi

fail() { echo "FAIL: $*" >&2; exit 1; }
package=$1
# Besides the package: Python and a session bus for shell_smoke.py, and a font, which every desktop has and a bare container lacks
case $format in
    rpm)
        dnf install -y "$package" python3 dbus-daemon coreutils dejavu-sans-fonts || fail "install"
        files=$(rpm -qlp "$package")
        rpm -qpR "$package" | grep -q '(Qt_[0-9]*\.[0-9]*_PRIVATE_API)' || fail "the package does not require the Qt private API of its minor version"
        ;;
    deb)
        apt-get update
        DEBIAN_FRONTEND=noninteractive apt-get install -y "$package" python3 dbus-daemon dbus-session-bus-common coreutils fonts-dejavu-core || fail "install"
        files=$(dpkg-deb --contents "$package" | awk '{ print $6 }')
        dpkg-deb --field "$package" Depends | grep -q '(<< [0-9]*\.[0-9]*~)' || fail "the package does not hold Qt below its next minor version"
        ;;
    arch)
        pacman -Syu --noconfirm --needed python dbus coreutils ttf-dejavu || fail "system upgrade"
        pacman -U --noconfirm "$package" || fail "install"
        files=$(pacman -Qlpq "$package")
        pacman -Qip "$package" | grep -q 'qt6-base<' || fail "the package does not hold Qt below its next minor version"
        ;;
esac
echo "ok: installed with the distribution's package manager, Qt held to its minor version"

printf '%s\n' "$files" | python3 -I /src/build/package/recipes.py check-files || fail "the file list"
echo "ok: the file list has the install set and no development file"

version=$(python3 -I /src/build/package/recipes.py version)
out=$(QT_QPA_PLATFORM=offscreen kinefin --version 2>&1) || fail "--version failed: $out"
printf '%s\n' "$out" | grep -qxF -e "Kinefin $version" -e "Kinefin: $version" -e "kinefin $version" -e "kinefin: $version" ||
    fail "--version is not $version: $out"
echo "ok: version $version"

# libdbus reads the machine id, which a bare container may lack
[ -s /etc/machine-id ] || python3 -c 'import uuid; print(uuid.uuid4().hex)' > /etc/machine-id
python3 -I /src/tests/shell_smoke.py /usr/bin/kinefin || fail "start-up"
echo "ok: the package passed its smoke test"
