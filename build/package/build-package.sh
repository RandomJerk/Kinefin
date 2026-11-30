#!/bin/sh
# Builds the native package of one format into dist/packages/<format>/, in a throw-away rootless podman container of its distribution: rpm on Fedora 45, deb on Ubuntu 26.04, arch on the current Arch Linux. The source is the tracked and unignored files of this checkout (recipes.py source) plus the mpvqt tarball pinned in CMakeLists.txt, and the recipe's build dependencies are installed from the distribution at every build, so one that the recipe lacks fails it
set -eu
usage() { echo "usage: build/package/build-package.sh rpm|deb|arch" >&2; exit 2; }
[ "$#" -eq 1 ] || usage
format=$1
case $format in rpm | deb | arch) ;; *) usage ;; esac
root=$(cd "$(dirname "$0")/../.." && pwd)

if [ ! -e /run/.containerenv ]; then
    [ "$(podman info --format '{{.Host.Security.Rootless}}')" = true ] || { echo "build-package.sh needs rootless podman" >&2; exit 1; }
    image=localhost/kinefin-package:$format
    podman build -t "$image" -f "$root/build/package/$format/Containerfile" "$root/build/package/$format"
    out=$root/dist/packages/$format
    rm -rf "$out"
    mkdir -p "$out"
    exec podman run --rm --security-opt label=disable -v "$root:/src:ro" -v "$out:/out" "$image" /src/build/package/build-package.sh "$format"
fi

recipes() { python3 -I "$root/build/package/recipes.py" "$@"; }
version=$(recipes version)
work=$(mktemp -d)
source=$(recipes source "$work")
mpvqt=$(recipes fetch-mpvqt "$work")
echo "Building the $format package of Kinefin $version from $(basename "$source") and $(basename "$mpvqt")"

case $format in
    rpm)
        spec=$root/build/package/rpm/kinefin.spec
        set -- --define "kinefin_version $version" --define "mpvqt_url $(recipes mpvqt-url)"
        rpmspec --query --buildrequires "$@" "$spec" | xargs -d '\n' dnf install -y --setopt=install_weak_deps=False
        mkdir "$work/SOURCES"
        mv "$source" "$mpvqt" "$work/SOURCES/"
        rpmbuild -bb --define "_topdir $work" "$@" "$spec"
        cp "$work"/RPMS/*/"kinefin-$version-"*.rpm /out/
        ;;
    deb)
        tar -xzf "$source" -C "$work"
        tree=$work/kinefin-$version
        cp -R "$tree/build/package/deb/debian" "$tree/debian"
        recipes deb-changelog > "$tree/debian/changelog"
        apt-get update
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y --no-install-recommends "$tree"
        (cd "$tree" && KINEFIN_MPVQT_TARBALL=$mpvqt dpkg-buildpackage --build=binary --no-sign)
        cp "$work/kinefin_$version-"*.deb /out/
        ;;
    arch)
        # makepkg refuses to run as root: the unprivileged user of the image builds in a directory it owns
        chmod 755 "$work"
        build=$work/arch
        mkdir "$build"
        recipes pkgbuild "$source" > "$build/PKGBUILD"
        mv "$source" "$mpvqt" "$build/"
        # A full upgrade with the dependencies, never a partial one; word splitting is the point, one dependency per argument
        # shellcheck disable=SC2046
        pacman -Syu --noconfirm --needed $(bash -c '. "$1" && printf "%s\n" "${depends[@]}" "${makedepends[@]}"' sh "$build/PKGBUILD")
        chown -R builder "$build"
        (cd "$build" && runuser -u builder -- makepkg --noconfirm)
        cp "$build/kinefin-$version-"*.pkg.tar.zst /out/
        ;;
esac
echo "Built $(ls /out)"
