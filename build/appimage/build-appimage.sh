#!/bin/sh
# SPDX-FileCopyrightText: 2026 KuickShare contributors
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds dist/Kinefin-x86_64.AppImage (no version in the name, so releases/latest/download/ stays a stable link) and its .zsync file with quick-sharun, the Anylinux way
# Everything runs in the image of build/appimage/Containerfile, in rootless Podman, and nothing is installed on the host
set -eu

usage() {
    cat <<'EOF'
Usage: build/appimage/build-appimage.sh [--mpv-options | --ffmpeg-options]

Builds dist/Kinefin-x86_64.AppImage and dist/Kinefin-x86_64.AppImage.zsync in rootless Podman. The volume kinefin-appimage keeps the mpv and FFmpeg sources, the build trees, ccache and the build's HOME; "podman volume rm kinefin-appimage" clears it.

  --mpv-options     print the meson options libmpv is built with, one per line, and exit
  --ffmpeg-options  print the configure options FFmpeg is built with, one per line, and exit

Environment:
  KINEFIN_APPIMAGE_CHANNEL  the release the embedded update information follows: latest (the default, for CI and the stable releases) or the tag vX.Y.Z-rc.N of a release candidate, whose AppImage is then never offered an update (an updater looks at its own tag, and the stable release is not a newer version of it)
  KINEFIN_APPIMAGE_JOBS     compile jobs (default: half of the cores, at least 1)
EOF
}

root=$(cd "$(dirname "$0")/../.." && pwd)
manifest=$root/build/flatpak/io.github.the_beper.Kinefin.yml
# On top of the Flatpak's options: mpv looks these features up on its own, and Arch's packages bring the libraries of most of them
# rubberband, zimg and sndio are the ones the KDE runtime of the Flatpak has no library for
extra_mpv_options="-Dpipewire=disabled -Djavascript=disabled -Dvapoursynth=disabled -Dlibarchive=disabled -Dlibbluray=disabled -Ddvdnav=disabled -Dcdda=disabled -Djack=disabled -Dopenal=disabled -Dsdl2-audio=disabled -Dsdl2-gamepad=disabled -Dsdl2-video=disabled -Dsixel=disabled -Dx11-clipboard=disabled -Drubberband=disabled -Dzimg=disabled -Dsndio=disabled"

# The FFmpeg release that libmpv 0.42.0 was built and smoke-tested against (the series Arch ships), by a SHA-256 taken from a tarball whose signature was checked against the FFmpeg release key when it was pinned: the build checks the hash, not the signature
ffmpeg_version=9.1
ffmpeg_sha256=1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433
ffmpeg_url=https://ffmpeg.org/releases/ffmpeg-$ffmpeg_version.tar.xz
# GPL 3 or later: configure accepts OpenSSL 3 (Apache-2.0) with --enable-gpl only together with --enable-version3, and --enable-nonfree is never given
# --disable-autodetect, so a library that is not named here is never linked whatever the image has; every native decoder, demuxer, parser and protocol stays on; ffnvcodec, nvdec and cuvid (no nvenc) dlopen libcuda and libnvcuvid from the host driver, which the bundle never carries
ffmpeg_options="--disable-autodetect --enable-gpl --enable-version3 --enable-openssl --enable-libx264 --enable-libdav1d --enable-libaom --enable-libvpx --enable-libopus --enable-libvorbis --enable-libtheora --enable-libspeex --enable-libmp3lame --enable-libwebp --enable-libopenjpeg --enable-libjxl --enable-libxml2 --enable-libfreetype --enable-libfontconfig --enable-libfribidi --enable-libmysofa --enable-lcms2 --enable-libpulse --enable-vaapi --enable-libdrm --enable-ffnvcodec --enable-nvdec --enable-cuvid --enable-zlib --enable-bzlib --enable-lzma --enable-iconv --disable-doc --disable-ffplay --disable-ffprobe"

# A field of the libmpv module of the Flatpak manifest: options, or the url or sha256 of its archive
libmpv_field() {
    awk -v want="$1" '
        /^  - name: / { inmod = ($0 == "  - name: libmpv"); opts = 0; src = 0; next }
        !inmod { next }
        /^    [a-z-]+:/ { opts = ($1 == "config-opts:"); src = ($1 == "sources:"); next }
        opts && /^      - -D/ { sub(/^      - /, ""); if (want == "options") print; next }
        src && /^        url: / { if (want == "url") print $2; next }
        src && /^        sha256: / { if (want == "sha256") print $2; next }
    ' "$manifest"
}

case ${1-} in
    --mpv-options)
        libmpv_field options
        for option in $extra_mpv_options; do echo "$option"; done
        exit 0 ;;
    --ffmpeg-options)
        for option in $ffmpeg_options; do echo "$option"; done
        exit 0 ;;
    "") ;;
    -h | --help) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
esac

cd "$root"
channel=${KINEFIN_APPIMAGE_CHANNEL-latest}
printf '%s\n' "$channel" | grep -Eq '^(latest|v[0-9]+\.[0-9]+\.[0-9]+-rc\.[1-9][0-9]*)$' || { echo "KINEFIN_APPIMAGE_CHANNEL must be latest or a tag vX.Y.Z-rc.N, not '$channel'" >&2; exit 2; }

if [ ! -e /run/.containerenv ]; then
    # Rootless only: root in the container is then the calling user, so dist/ stays the caller's
    [ "$(podman info --format '{{.Host.Security.Rootless}}')" = true ] || { echo "build-appimage.sh needs rootless podman" >&2; exit 1; }
    image=localhost/kinefin-appimage:arch
    podman image exists "$image" || podman build -t "$image" -f "$root/build/appimage/Containerfile" "$root/build/appimage"
    podman volume exists kinefin-appimage || podman volume create kinefin-appimage >/dev/null
    # The checkout is read-only and only dist/ is writable, so that a compromised image cannot rewrite a script that a later job of a release runs from the same checkout
    mkdir -p "$root/dist"
    exec podman run --rm -i --security-opt label=disable \
        -e HOME=/cache/home -e CCACHE_DIR=/cache/ccache -e KINEFIN_APPIMAGE_CHANNEL -e KINEFIN_APPIMAGE_JOBS \
        -v kinefin-appimage:/cache -v "$root:$root:ro" -v "$root/dist:$root/dist" -w "$root" \
        "$image" "$root/build/appimage/build-appimage.sh"
fi

arch=x86_64
app=io.github.the_beper.Kinefin
out=Kinefin-$arch.AppImage
rm -f "dist/$out" "dist/$out.zsync"
jobs=${KINEFIN_APPIMAGE_JOBS:-$(($(nproc) / 2))}
[ "$jobs" -ge 1 ] || jobs=1
mkdir -p /cache/home /cache/src /cache/build "$CCACHE_DIR"

# Unpacks the pinned archive into /cache/src, named by version and SHA-256, and sets $fetched to its folder: a download that does not match is deleted
fetch_source() {
    archive=/cache/src/$1-$2-$4.tar.${3##*.}
    if [ ! -f "$archive" ]; then
        curl -fsSL --proto =https --proto-redir =https --connect-timeout 30 --max-time 900 --retry 3 -o "$archive.part" "$3"
        mv "$archive.part" "$archive"
    fi
    echo "$4  $archive" | sha256sum -c - || { rm -f "$archive"; echo "the $1 archive does not match its pinned SHA-256 and was deleted" >&2; exit 1; }
    fetched=/cache/src/$1-$2-$4
    if [ ! -d "$fetched" ]; then
        rm -rf "$fetched.part"
        mkdir "$fetched.part"
        tar -xf "$archive" --no-same-owner --no-same-permissions --strip-components=1 -C "$fetched.part"
        mv "$fetched.part" "$fetched"
    fi
}

url=$(libmpv_field url)
sha256=$(libmpv_field sha256)
printf '%s\n' "$url" | grep -Eq '^https://github\.com/mpv-player/mpv/archive/refs/tags/v[0-9]+\.[0-9]+\.[0-9]+\.tar\.gz$' || { echo "no mpv archive URL in the Flatpak manifest: '$url'" >&2; exit 1; }
printf '%s\n' "$sha256" | grep -Eq '^[0-9a-f]{64}$' || { echo "no mpv archive SHA-256 in the Flatpak manifest: '$sha256'" >&2; exit 1; }
mpv_version=${url##*/v}
mpv_version=${mpv_version%.tar.gz}
fetch_source mpv "$mpv_version" "$url" "$sha256"
mpv_src=$fetched
fetch_source ffmpeg "$ffmpeg_version" "$ffmpeg_url" "$ffmpeg_sha256"
ffmpeg_src=$fetched

# FFmpeg goes to /usr first, where libmpv, Qt's multimedia plugin and quick-sharun find it like a package (the image has none)
ffmpeg_flags=$("$0" --ffmpeg-options) || { echo "could not read the FFmpeg options" >&2; exit 1; }
printf '%s\n' "$ffmpeg_flags" | grep -qxF -e --enable-openssl || { echo "the FFmpeg options do not enable OpenSSL: '$ffmpeg_flags'" >&2; exit 1; }
! printf '%s\n' "$ffmpeg_flags" | grep -qxF -e --enable-nonfree || { echo "the FFmpeg options enable nonfree code: '$ffmpeg_flags'" >&2; exit 1; }
set --
for option in $ffmpeg_flags; do set -- "$@" "$option"; done
rm -rf /cache/build/ffmpeg
mkdir /cache/build/ffmpeg
(cd /cache/build/ffmpeg && "$ffmpeg_src/configure" --prefix=/usr --libdir=/usr/lib --enable-shared --disable-static --cc="ccache gcc" "$@")
make -C /cache/build/ffmpeg -j "$jobs"
make -C /cache/build/ffmpeg install
install -D -m644 -t /usr/share/licenses/ffmpeg "$ffmpeg_src"/COPYING.* "$ffmpeg_src/LICENSE.md"
echo "FFmpeg $ffmpeg_version: $(ffmpeg -hide_banner -version | sed -n 's/^configuration: //p')"
build/appimage/check-ffmpeg.sh

# libmpv goes to /usr of this throw-away container, where quick-sharun and the license script find it like a package
mpv_options=$("$0" --mpv-options) || { echo "could not read the libmpv options" >&2; exit 1; }
printf '%s\n' "$mpv_options" | grep -qxF -e -Dlibmpv=true || { echo "the libmpv options do not build the library: '$mpv_options'" >&2; exit 1; }
set --
for option in $mpv_options; do set -- "$@" "$option"; done
rm -rf /cache/build/mpv
CC="ccache gcc" meson setup /cache/build/mpv "$mpv_src" --prefix=/usr --libdir=lib --buildtype=release --wrap-mode=nodownload "$@"
meson compile -C /cache/build/mpv -j "$jobs"
meson install -C /cache/build/mpv
# mpv plays https through its libcurl stream, not FFmpeg's TLS: the same cases as for FFmpeg, through the mpv binary of this build
build/appimage/check-tls.sh /cache/build/mpv/mpv
# Only the library goes into the bundle, not mpv's own icons
rm -f /usr/bin/mpv /usr/share/applications/mpv.desktop /usr/share/icons/hicolor/*/apps/mpv*
install -D -m644 -t /usr/share/licenses/mpv "$mpv_src/LICENSE.GPL" "$mpv_src/Copyright"
mpv_features=$(strings /usr/lib/libmpv.so | sed -n 's/^List of enabled features: //p')
echo "libmpv $mpv_version features: $mpv_features"

# The build tree is keyed by the checkout, which CMake records in its cache
build=/cache/build/kinefin-$(printf '%s' "$root" | cksum | cut -d' ' -f1)
cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DKINEFIN_REQUIRE_WAYLAND_FEATURES=ON \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
cmake --build "$build" -j "$jobs"

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
export APPDIR="$stage/appdir"
DESTDIR=$stage/root cmake --install "$build"

# Only what src/qml imports, with its dependencies: DEPLOY_QML=1 would copy the whole system QML tree
# Add a directory when the smoke test reports "module ... is not installed" (test_appimage_build.py keeps this list covering every import of src/qml)
q=/usr/lib/qt6/qml
export DEPLOY_QML=0
ADD_DIR="
$q/QtCore
$q/QtQml
$q/QtQuick
$q/Qt
$q/org/kde/kirigami
$q/org/kde/kirigamiaddons
$q/org/kde/desktop
$q/org/kde/qqc2desktopstyle
$q/org/kde/iconthemes
$q/org/kde/coreaddons
$q/org/kde/i18n
$q/org/kde/ki18n
$q/org/kde/ksvg
$q/org/kde/config
$q/org/kde/guiaddons
$q/org/kde/kquickcontrols
$q/org/kde/kquickcontrolsaddons
$q/org/kde/private
$q/org/kde/sonnet
"
export ADD_DIR
# No GPU drivers in the bundle: Qt Quick and mpv use the host's
export USE_HOST_DRIVERS=1
# strace mode starts kinefin for a few seconds, offscreen and with an empty profile, to see which libraries it dlopens
export STRACE_BINARY=kinefin QT_QPA_PLATFORM=offscreen
export DESKTOP="$root/data/$app.desktop" ICON="$root/data/icons/hicolor/scalable/apps/$app.svg"
export TMPDIR="$stage/tmp"
mkdir -p "$TMPDIR" "$stage/xdg-run"
chmod 700 "$stage/xdg-run"

# libsecret is named: QtKeychain opens it with QLibrary("secret-1") at run time, where strace may not see it
XDG_DATA_HOME=$stage/xdg-data XDG_CONFIG_HOME=$stage/xdg-config XDG_CACHE_HOME=$stage/xdg-cache XDG_RUNTIME_DIR=$stage/xdg-run \
    dbus-run-session -- quick-sharun "$stage/root/usr/bin/kinefin" /usr/lib/libsecret-1.so.0

[ -e "$APPDIR/bin/kinefin" ] || { echo "binary missing in $APPDIR" >&2; exit 1; }

# No X11 at all, as in the Flatpak: Qt then stops with its own "no Qt platform plugin" message without Wayland
# The offscreen and minimal plugins stay for the smoke test
find "$APPDIR" \( -name 'libqxcb*.so' -o -path '*/xcbglintegrations/*' \) -delete
find "$APPDIR" -type d -name xcbglintegrations -empty -delete
# Stubs of sharun that nothing here starts
rm -f "$APPDIR/bin/bwrap" "$APPDIR/bin/gio-launch-desktop"

# App data where Qt and KDE look: XDG_DATA_DIRS includes $APPDIR/share
share=$APPDIR/share
cp -R "$stage/root/usr/share/." "$share/"
mkdir -p "$share/licenses/$app"
cp LICENSE THIRD_PARTY.md LICENSES/*.txt "$share/licenses/$app/"
# Breeze icons (compiled resource) and colour schemes for hosts without KDE, a host's own Breeze is found as well
mkdir -p "$share/icons/breeze" "$share/icons/breeze-dark"
cp /usr/share/icons/breeze/breeze-icons.rcc /usr/share/icons/breeze/index.theme "$share/icons/breeze/"
cp /usr/share/icons/breeze-dark/index.theme "$share/icons/breeze-dark/"
cp -R /usr/share/color-schemes "$share/"

install -m755 build/appimage/anylinux.hook "$APPDIR/bin/00-kinefin.hook"
# No library of the bundle has a hardcoded /usr path that quick-sharun would move to /tmp, so it writes no path-mapping hook and no hook refers to /tmp
[ ! -e "$APPDIR/bin/01-path-mapping-hardcoded.hook" ] || { echo "quick-sharun wrote a path-mapping hook: a library with hardcoded paths is in the bundle" >&2; exit 1; }
# AppRun.lib has two fixed names in ${TMPDIR:-/tmp} (a download log and a no-GUI fallback file) in functions that no hook calls: they go to the user's private runtime folder
sed -i 's|\${TMPDIR:-/tmp}|${XDG_RUNTIME_DIR:-$HOME}|g' "$APPDIR/AppRun.lib"
# grep exits 1 when nothing matches, which is the pass here; 2 (a missing file included) is a failure
status=0
mentions=$(grep -nE '/tmp([/"}]|$)' "$APPDIR"/bin/*.hook "$APPDIR/AppRun.sh" "$APPDIR/AppRun.lib") || status=$?
[ "$status" -eq 1 ] || { echo "a hook, AppRun.sh or AppRun.lib mentions /tmp, or grep failed ($status): $mentions" >&2; exit 1; }
# AppRun.lib moves XDG_CACHE_HOME to ~/.cache/AppImage-Cache unless USE_HOST_XDG_CACHE_HOME is 1, and Kinefin keeps ~/.cache/kinefin
sed -i 's/\[ "\$USE_HOST_XDG_CACHE_HOME" != 1 \]/[ "${USE_HOST_XDG_CACHE_HOME:-1}" != 1 ]/' "$APPDIR/AppRun.lib"
grep -Fq '"${USE_HOST_XDG_CACHE_HOME:-1}" != 1' "$APPDIR/AppRun.lib" || { echo "AppRun.lib does not look the way the cache edit expects" >&2; exit 1; }
python3 -I build/appimage/bundled_licenses.py "$APPDIR" "mpv=$mpv_version" "ffmpeg=$ffmpeg_version"

# appimagetool writes the version into appinfo and the desktop entry
version=$(sed -n 's/^project(kinefin VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
printf '%s\n' "$version" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$' || { echo "no version in the root CMakeLists.txt: '$version'" >&2; exit 1; }
mkdir -p dist
OUTPATH=$root/dist OUTNAME=$out VERSION=$version \
    UPINFO="gh-releases-zsync|the-beper|Kinefin|$channel|$out.zsync" \
    quick-sharun --make-appimage
[ -f "dist/$out.zsync" ] || { echo "no .zsync file was written" >&2; exit 1; }
"dist/$out" --appimage-updateinfo | grep -qx "gh-releases-zsync|the-beper|Kinefin|$channel|$out.zsync" || { echo "wrong update information" >&2; exit 1; }
echo "Built dist/$out ($(du -h "dist/$out" | cut -f1))"
