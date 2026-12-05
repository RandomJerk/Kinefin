#!/bin/sh
# SPDX-FileCopyrightText: 2026 KuickShare contributors
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Smoke test of the AppImage in a throw-away container of each of five distributions: offscreen Qt, a private session bus, Mesa from the distribution (the bundle has no GPU driver)
# The app starts from the unpacked image with APPIMAGE set, as the runtime starts it, because extracting at every start would eat the grace period of tests/shell_smoke.py
set -eu

usage() {
    cat <<'EOF'
Usage: [KINEFIN_EXPECT_VERSION=X.Y.Z] build/appimage/test-appimage.sh dist/Kinefin-x86_64.AppImage [debian alpine nix fedora ubuntu]

Needs rootless Podman and installs nothing on the host.

KINEFIN_EXPECT_VERSION  the version `--version` must print (kinefin X.Y.Z); without it the newest release of the AppImage's metainfo is used, unless CI is set, which fails
EOF
}

if [ ! -e /run/.containerenv ]; then
    case ${1-} in -h | --help) usage; exit 0 ;; "") usage >&2; exit 2 ;; esac
    root=$(cd "$(dirname "$0")/../.." && pwd)
    appimage=$(readlink -f "$1")
    shift
    [ $# -gt 0 ] || set -- debian alpine nix fedora ubuntu
    failed=
    for target in "$@"; do
        case $target in
            debian) image=docker.io/library/debian:stable-slim
                setup='export DEBIAN_FRONTEND=noninteractive; apt-get update -qq >/dev/null 2>&1 && apt-get install -y -qq dbus python3 fonts-dejavu-core libgl1-mesa-dri libegl1 mesa-va-drivers >/dev/null 2>&1' ;;
            alpine) image=docker.io/library/alpine:latest
                setup='apk add --no-cache -q coreutils dbus python3 ttf-dejavu mesa-dri-gallium mesa-egl mesa-gl' ;;
            nix) image=docker.io/nixos/nix:latest
                setup='nix-env -iA nixpkgs.dbus nixpkgs.python3 nixpkgs.dejavu_fonts nixpkgs.gnused nixpkgs.gnugrep nixpkgs.findutils nixpkgs.mesa >/dev/null 2>&1' ;;
            fedora) image=registry.fedoraproject.org/fedora:latest
                setup='dnf install -y -q --setopt=install_weak_deps=False dbus-daemon dbus-tools python3 dejavu-sans-fonts mesa-dri-drivers mesa-libEGL mesa-libGL mesa-va-drivers >/dev/null 2>&1 && mkdir -p /usr/lib/dri && printf "\177ELF\001\001\001" > /usr/lib/dri/radeonsi_drv_video.so' ;;
            ubuntu) image=docker.io/library/ubuntu:22.04
                setup='export DEBIAN_FRONTEND=noninteractive; apt-get update -qq >/dev/null 2>&1 && apt-get install -y -qq dbus python3 fonts-dejavu-core libgl1-mesa-dri libegl1 mesa-va-drivers >/dev/null 2>&1' ;;
            *) echo "unknown target $target" >&2; exit 2 ;;
        esac
        echo "=== $target ($image)"
        podman run --rm --security-opt label=disable -e KINEFIN_EXPECT_VERSION -e CI -e KINEFIN_SMOKE_TARGET="$target" \
            -v "$appimage:/app.AppImage:ro" -v "$root/build/appimage/test-appimage.sh:/test.sh:ro" -v "$root/tests/shell_smoke.py:/shell_smoke.py:ro" \
            "$image" sh -c "$setup && exec sh /test.sh /app.AppImage" || failed="$failed $target"
    done
    [ -z "$failed" ] || { echo "FAILED:$failed" >&2; exit 1; }
    echo "all passed: $*"
    exit 0
fi

id=io.github.the_beper.Kinefin
fail() { echo "FAIL: $*" >&2; exit 1; }
ok() { echo "ok: $*"; }
export QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_TO_CONSOLE=1 LANG=C.UTF-8
[ -e /run/dbus ] || mkdir -p /run/dbus
export XDG_RUNTIME_DIR=/tmp/xdg-run
mkdir -p "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"

if [ "${KINEFIN_INNER:-}" != 1 ]; then
    # nix has no session.conf where dbus-run-session looks (which tests/shell_smoke.py also runs): a minimal one
    if [ ! -e /etc/dbus-1/session.conf ] && [ ! -e /usr/share/dbus-1/session.conf ]; then
        mkdir -p /etc/dbus-1
        cat >/etc/dbus-1/session.conf <<'EOF'
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <keep_umask/>
  <listen>unix:tmpdir=/tmp</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
EOF
    fi
    exec env KINEFIN_INNER=1 dbus-run-session -- sh "$0" "$1"
fi

work=$(mktemp -d)
# A copy, because APPIMAGE must name an existing file the runtime could extract next to
cp "$1" "$work/app.AppImage"
app=$work/app.AppImage
export APPIMAGE="$app"

newhome() { HOME=$(mktemp -d); export HOME; unset XDG_DATA_HOME XDG_CONFIG_HOME XDG_CACHE_HOME; }
owned() {
    dbus-send --session --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus \
        org.freedesktop.DBus.NameHasOwner "string:$1" 2>/dev/null | grep -q 'boolean true'
}
welcome_of() {
    python3 -I -c 'import socket, sys
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.settimeout(5)
s.connect(sys.argv[1])
data = b""
while b"\n" not in data:
    chunk = s.recv(4096)
    if not chunk:
        break
    data += chunk
print(data.split(b"\n")[0].decode())' "$1"
}
# Everything under HOME that is not a folder, symlinks included
files() { (cd "$HOME" && find . ! -type d | sort); }
# The image unpacked once, to look inside it and to start its AppRun, which is what the runtime runs after it extracts itself
unpacked=$work/unpacked
mkdir "$unpacked"
(cd "$unpacked" && "$app" --appimage-extract >/dev/null) || fail "the AppImage does not extract"
root=$(readlink -f "$unpacked/squashfs-root")
[ -x "$root/AppRun" ] || fail "no AppRun in the extracted image"
run=$root/AppRun
export QT_QPA_PLATFORM=offscreen
newhome

licenses=$root/share/licenses/$id
for f in LICENSE THIRD_PARTY.md LICENSES/GPL-3.0-or-later.txt bundled/PACKAGES.txt bundled/TOOLS.txt bundled/spdx/LGPL-3.0-only.txt bundled/spdx/GPL-2.0-or-later.txt bundled/mpv/LICENSE.GPL; do
    [ -s "$licenses/${f#LICENSES/}" ] || [ -s "$licenses/$f" ] || fail "license file $f missing inside the AppImage"
done
for package in qt6-base ffmpeg mpv libplacebo; do
    grep -q "^$package " "$licenses/bundled/PACKAGES.txt" || fail "PACKAGES.txt does not list $package"
done
ok "license files and the package list"

# The Flatpak's mpv, less what only the AppImage has: no Lua, JavaScript, X11, rubberband, zimg or sndio; ffnvcodec, cuda-hwaccel and cuda-interop are in, for NVDEC through the host's driver (the wayland-protocols-N-M entries follow the image's package and are left out)
libmpv=$(find "$root" -name 'libmpv.so.*' -type f | head -n 1)
[ -n "$libmpv" ] || fail "libmpv is not in the AppImage"
features=$(grep -ao 'List of enabled features:[ -~]*' "$libmpv" | head -n 1 | sed 's/^List of enabled features: *//' | tr ' ' '\n' | grep -v '^wayland-protocols-' | LC_ALL=C sort | tr '\n' ' ')
expected=$(printf '%s\n' clone cplugins cuda-hwaccel cuda-interop dmabuf-interop-gl dmabuf-wayland drm dvbin dvda egl egl-drm egl-wayland ffmpeg ffnvcodec gbm gl glibc-thread-name glob glob-posix gpl iconv jpeg lcms2 libass libavdevice libcurl libdl libplacebo linux-fstatfs memfd-create memrchr pipe2 posix posix-shm ppoll pthread-condattr-setclock pulse uchardet vaapi vaapi-drm vaapi-wayland vector vt.h wayland zlib | LC_ALL=C sort | tr '\n' ' ')
[ "$features" = "$expected" ] || fail "libmpv's features are not the expected ones: got [$features] expected [$expected]"
ok "libmpv features"

binary=$root/shared/bin/kinefin
[ -f "$binary" ] || fail "the kinefin binary is not in the AppImage"
grep -aq wp_color_manager_v1 "$binary" || fail "kinefin was built without the HDR output path"
grep -aq xx_pip_v1 "$binary" || fail "kinefin was built without the picture-in-picture surface"
ok "the HDR output and picture-in-picture paths"

keychain=$(find "$root" -name 'libqt6keychain.so.*' -type f | head -n 1)
[ -n "$keychain" ] || fail "libqt6keychain is not in the AppImage"
grep -aq secret_password_lookup "$keychain" || fail "libqt6keychain has no libsecret backend"
find "$root" -name 'libsecret-1.so.0' | grep -q . || fail "libsecret-1.so.0 is not in the AppImage, where QtKeychain opens it by name"
ok "QtKeychain with its libsecret backend, and libsecret"

[ -s "$root/share/knotifications6/Kinefin.notifyrc" ] || fail "the notifyrc is not in the AppImage"
[ -s "$root/share/krunner/dbusplugins/$id.desktop" ] || fail "the KRunner plugin file is not in the AppImage"
ok "the notification events and the KRunner file"

[ ! -e "$root/bin/bwrap" ] && [ ! -e "$root/bin/gio-launch-desktop" ] || fail "a sharun stub (bwrap or gio-launch-desktop) is in the AppImage"
[ -z "$(find "$root" -name xcbglintegrations)" ] || fail "an empty xcbglintegrations folder is in the AppImage"
grep -Fq '"${USE_HOST_XDG_CACHE_HOME:-1}" != 1' "$root/AppRun.lib" || fail "AppRun.lib moves the cache to AppImage-Cache by default"
ok "no sharun stubs, and the host cache is the default"

find "$root" -name 'libqxcb*' | grep -q . && fail "an xcb platform plugin is in the AppImage"
find "$root" -name 'libqwayland*' | grep -q . || fail "the Wayland platform plugin is not in the AppImage"
status=0
out=$(QT_QPA_PLATFORM=xcb timeout 30 "$run" 2>&1) || status=$?
[ "$status" -ne 0 ] || fail "QT_QPA_PLATFORM=xcb started the app"
printf '%s\n' "$out" | grep -qi 'platform plugin' || fail "QT_QPA_PLATFORM=xcb failed without Qt's message: $out"
ok "no xcb platform plugin, and xcb is refused"

# No TLS stack of the p11-kit kind: FFmpeg and libcurl speak https through OpenSSL, so nothing loads a PKCS#11 module, and quick-sharun has no hardcoded path to move to /tmp
bad=$(find "$root" \( -name 'libgnutls*' -o -name 'libp11-kit*' -o -name 'libzmq*' -o -name 'libx265*' -o -name pkcs11 \) -print)
[ -z "$bad" ] || fail "GnuTLS, p11-kit, PKCS#11 modules, zmq or x265 are in the AppImage: $bad"
[ ! -e "$root/bin/01-path-mapping-hardcoded.hook" ] || fail "quick-sharun wrote a path-mapping hook"
# grep exits 1 when nothing matches, which is the pass here; 2 (a missing file included) is a failure
status=0
mentions=$(grep -nE '/tmp([/"}]|$)' "$root"/bin/*.hook "$root/AppRun.sh" "$root/AppRun.lib") || status=$?
[ "$status" -eq 1 ] || fail "a hook, AppRun.sh or AppRun.lib mentions /tmp, or grep failed ($status): $mentions"
ls "$root"/lib/libavcodec.so.* "$root"/lib/libavformat.so.* >/dev/null 2>&1 || fail "the FFmpeg libraries are not in lib/"
grep -aq -e '--enable-openssl' "$root"/lib/libavutil.so.* || fail "libavutil was not configured with OpenSSL"
! grep -aq -e '--enable-nonfree' "$root"/lib/libavutil.so.* || fail "FFmpeg was built with --enable-nonfree"
grep -aq -e '--enable-version3' "$root"/lib/libavutil.so.* || fail "FFmpeg was not configured with --enable-version3"
grep -q '^ffmpeg 9\.' "$licenses/bundled/PACKAGES.txt" || fail "PACKAGES.txt lists no built FFmpeg 9"
ok "no GnuTLS, p11-kit, PKCS#11 modules, zmq or x265, no path-mapping hook, and the FFmpeg that was built (OpenSSL, GPL 3, not nonfree)"

# The bundled libva searches only Arch's /usr/lib/dri, which on a multilib Fedora holds the 32-bit drivers (the Fedora leg puts a 32-bit stub there): the hook must list the host's 64-bit folders first and keep a path the user set
hook=$root/bin/00-kinefin.hook
kept=$(LIBVA_DRIVERS_PATH=/kept sh -c '. "$1"; printf %s "$LIBVA_DRIVERS_PATH"' sh "$hook")
[ "$kept" = /kept ] || fail "the hook replaced a LIBVA_DRIVERS_PATH set by the user: $kept"
vapath=$(env -u LIBVA_DRIVERS_PATH sh -c '. "$1"; printf %s "${LIBVA_DRIVERS_PATH-}"' sh "$hook")
driver=
oldifs=$IFS
IFS=:
for dir in $vapath; do
    if [ -z "$driver" ] && [ -e "$dir/radeonsi_drv_video.so" ]; then driver=$dir/radeonsi_drv_video.so; fi
done
IFS=$oldifs
case ${KINEFIN_SMOKE_TARGET-} in
    debian | fedora | ubuntu) [ -n "$driver" ] || fail "no VA driver in the hook's LIBVA_DRIVERS_PATH ($vapath)" ;;
esac
if [ -n "$driver" ]; then
    [ "$(od -An -tu1 -j4 -N1 "$driver" | tr -d ' ')" = 2 ] || fail "the first VA driver libva would open is not 64-bit: $driver ($vapath)"
fi
ok "VA drivers from the host's 64-bit folders (${vapath:-none here}), a user's LIBVA_DRIVERS_PATH kept"

# The image that image.conf pins predates the qt6ct package and the quoted hook loop of quick-sharun's AppRun.sh: until the pin bump empties this list (tests/tooling/test_appimage_build.py fails otherwise), those two checks are skipped
pending="qt6ct quoted-hooks"
is_pending() { case " ${pending-} " in *" $1 "*) return 0 ;; esac; return 1; }

# Each QT_QPA_PLATFORMTHEME value the hook accepts selects a plugin of the bundle (Qt finds it by key in platformthemes/), and any other value, lxqt and qt5ct included, becomes kde
skipped=
accepted=$(sed -n 's/^    \([a-z0-9 |]*\)) ;;$/\1/p' "$hook" | tr -d ' ' | tr '|' ' ')
[ -n "$accepted" ] || fail "no accepted platform theme names in the hook"
for theme in $accepted; do
    case $theme in
        kde) plugin=KDEPlasmaPlatformTheme6.so ;;
        qt6ct) plugin=libqt6ct.so ;;
        gtk3) plugin=libqgtk3.so ;;
        xdgdesktopportal) plugin=libqxdgdesktopportal.so ;;
        *) fail "the hook accepts the platform theme $theme and this test does not know its plugin" ;;
    esac
    if [ -z "$(find "$root" -path '*/platformthemes/*' -name "$plugin" -type f)" ]; then
        is_pending "$theme" || fail "the hook accepts QT_QPA_PLATFORMTHEME=$theme and $plugin is not in the AppImage"
        echo "skipped: the plugin of the platform theme $theme ($plugin) is not in this bundle yet"
        skipped="$skipped $theme"
    fi
    [ "$(QT_QPA_PLATFORMTHEME=$theme sh -c '. "$1"; printf %s "$QT_QPA_PLATFORMTHEME"' sh "$hook")" = "$theme" ] || fail "the hook did not keep QT_QPA_PLATFORMTHEME=$theme"
done
for theme in lxqt qt5ct kvantum; do
    [ "$(QT_QPA_PLATFORMTHEME=$theme sh -c '. "$1"; printf %s "$QT_QPA_PLATFORMTHEME"' sh "$hook")" = kde ] || fail "the hook kept QT_QPA_PLATFORMTHEME=$theme, whose plugin the bundle does not carry"
done
[ "$(env -u QT_QPA_PLATFORMTHEME sh -c '. "$1"; printf %s "$QT_QPA_PLATFORMTHEME"' sh "$hook")" = kde ] || fail "the hook does not default QT_QPA_PLATFORMTHEME to kde"
ok "the platform themes the hook accepts ($accepted) have their plugins${skipped:+, except the pending$skipped}, any other becomes kde"

# NVDEC: FFmpeg dlopens libcuda and libnvcuvid from the host's NVIDIA driver, which no bundle carries (a machine with that driver is needed to see it decode)
bad=$(find "$root" \( -name 'libcuda*' -o -name 'libnvcuvid*' -o -name 'libnvidia*' \) -print)
[ -z "$bad" ] || fail "an NVIDIA driver library is in the AppImage: $bad"
for option in --enable-ffnvcodec --enable-nvdec --enable-cuvid; do
    grep -aq -e "$option" "$root"/lib/libavutil.so.* || fail "FFmpeg was not configured with $option"
done
! grep -aq -e '--enable-nvenc' "$root"/lib/libavutil.so.* || fail "FFmpeg was configured with NVENC"
grep -aq 'h264_nvdec' "$root"/lib/libavcodec.so.* || fail "libavcodec has no NVDEC hwaccel"
grep -aq 'libcuda\.so\.1' "$root"/lib/libavutil.so.* || fail "libavutil does not name libcuda.so.1 for dlopen"
grep -aq 'libnvcuvid\.so\.1' "$root"/lib/libavcodec.so.* || fail "libavcodec does not name libnvcuvid.so.1 for dlopen"
ok "NVDEC and CUVID in FFmpeg, and no libcuda or libnvcuvid in the bundle"

expect=${KINEFIN_EXPECT_VERSION:-}
if [ -z "$expect" ]; then
    [ -z "${CI:-}" ] || fail "KINEFIN_EXPECT_VERSION is not set"
    expect=$(sed -n 's/.*<release version="\([^"]*\)".*/\1/p' "$root/share/metainfo/$id.metainfo.xml" | head -n 1)
    [ -n "$expect" ] || fail "no release in the metainfo of the AppImage"
fi
out=$(APPIMAGE_EXTRACT_AND_RUN=1 APPIMAGE=$app timeout 120 "$app" --version 2>&1) || fail "--version failed: $out"
printf '%s\n' "$out" | grep -qxF -e "Kinefin $expect" -e "Kinefin: $expect" -e "kinefin $expect" -e "kinefin: $expect" \
    || fail "--version is not $expect: $out"
ok "version $expect"
desktop=$root/$id.desktop
grep -qxF "X-AppImage-Version=$expect" "$desktop" || fail "the desktop entry does not say X-AppImage-Version=$expect: $(grep X-AppImage "$desktop")"
ok "desktop entry says X-AppImage-Version=$expect"
grep -qxF "StartupWMClass=$id" "$desktop" || fail "the desktop entry does not say StartupWMClass=$id: $(grep StartupWMClass "$desktop" || echo none)"
[ "$(grep -c '^StartupWMClass=' "$desktop")" -eq 1 ] || fail "the desktop entry has more than one StartupWMClass"
ok "desktop entry says StartupWMClass=$id"

# quick-sharun's AppRun.sh looped over $APPDIR/bin/*.hook unquoted until its 600763c: with a space in the folder no hook ran, ours included; APPRUN_DEBUG=1 traces AppRun.sh, so the hook's assignment shows when it was sourced
if grep -qF 'for hook in "$APPDIR"/bin/*.hook' "$root/AppRun.sh"; then
    mkdir "$work/with space"
    cp -a "$root" "$work/with space/squashfs-root"
    trace=$(APPRUN_DEBUG=1 QT_QPA_PLATFORMTHEME=lxqt timeout 120 "$work/with space/squashfs-root/AppRun" --version 2>&1) || fail "AppRun in a folder with a space failed: $trace"
    printf '%s\n' "$trace" | grep -qxF -e "kinefin $expect" -e "kinefin: $expect" -e "Kinefin $expect" -e "Kinefin: $expect" || fail "AppRun in a folder with a space did not print the version: $trace"
    printf '%s\n' "$trace" | grep -qF 'QT_QPA_PLATFORMTHEME=kde' || fail "the hook did not run from a folder with a space in its name: $trace"
    rm -rf "$work/with space"
    ok "the hooks run when the AppImage is extracted into a folder with a space in its name"
elif is_pending quoted-hooks; then
    echo "skipped: this bundle's AppRun.sh loops over the hooks unquoted (quick-sharun before 600763c)"
else
    fail "AppRun.sh loops over the hooks unquoted, so none runs from a folder with a space in its name"
fi

"$run" >"$work/app.log" 2>&1 &
pid=$!
for _ in $(seq 40); do owned $id && break; sleep 1; done
owned $id || { cat "$work/app.log"; fail "the app did not own $id"; }
ok "single instance owns $id"
for _ in $(seq 20); do owned org.mpris.MediaPlayer2.Kinefin.profile_default && break; sleep 1; done
owned org.mpris.MediaPlayer2.Kinefin.profile_default || { cat "$work/app.log"; fail "the app did not own org.mpris.MediaPlayer2.Kinefin.profile_default"; }
ok "MPRIS name org.mpris.MediaPlayer2.Kinefin.profile_default"

socket=$XDG_RUNTIME_DIR/app/$id/kinefin-default
for _ in $(seq 20); do [ -S "$socket" ] && break; sleep 1; done
[ -S "$socket" ] || { cat "$work/app.log"; fail "no remote-control socket at $socket"; }
[ "$(stat -c %a "$socket")" = 600 ] || fail "the remote-control socket is not private: $(stat -c %a "$socket")"
[ "$(stat -c %a "$XDG_RUNTIME_DIR/app/$id")" = 700 ] || fail "the folder of the remote-control socket is not private"
welcome_of "$socket" | grep -q '"version"' || fail "the remote-control socket sent no welcome"
ok "remote-control socket, private, with its welcome"

[ -f "$HOME/.config/kinefin/profiles.json" ] || fail "no profiles.json in ~/.config/kinefin"
! grep -q 'QQmlApplicationEngine failed to load component' "$work/app.log" || { cat "$work/app.log"; fail "a QML file failed to load"; }
ok "profile bootstrap in ~/.config/kinefin, no fatal QML error"

timeout 30 "$run" >/dev/null 2>&1 || fail "the second launch did not hand over"
ok "second launch hands over"

# Qt writes its compiled QML under the application name as written, ~/.cache/Kinefin
[ ! -e "$HOME/.cache/AppImage-Cache" ] && [ ! -e "$HOME/.cache/thumbnails" ] || fail "the runtime created ~/.cache/AppImage-Cache or ~/.cache/thumbnails"
bad=$(files | grep -v -E '^\./\.(local/share|config|cache)/kinefin/|^\./\.cache/Kinefin/qmlcache/' || true)
[ -z "$bad" ] || fail "files outside the app's own folders: $bad"
ok "wrote only under ~/.config/kinefin, ~/.local/share/kinefin, ~/.cache/kinefin and Qt's QML cache: $(files | wc -l) files"

# A killed instance leaves its socket behind and the next start replaces it: the old one must be gone first, or its own welcome would pass for the new one's
kill -9 "$pid" 2>/dev/null || true
wait "$pid" 2>/dev/null || true
for _ in $(seq 20); do owned $id || break; sleep 1; done
! owned $id || fail "the killed instance still owns $id"
"$run" >"$work/app2.log" 2>&1 &
pid=$!
for _ in $(seq 20); do welcome_of "$socket" >/dev/null 2>&1 && break; sleep 1; done
welcome_of "$socket" 2>/dev/null | grep -q '"version"' || { cat "$work/app2.log"; fail "a restart did not take the socket back"; }
ok "a restart takes the socket back"
kill "$pid" 2>/dev/null || true
wait "$pid" 2>/dev/null || true
for _ in $(seq 20); do owned $id || break; sleep 1; done
! owned $id || fail "the stopped instance still owns $id"

# Without a Secret Service the token removal fails at once instead of waiting for the 30 s limit, names the keyring and creates no keyring file
"$run" --create-profile keyringgate >/dev/null 2>&1 || fail "could not create the keyring gate profile"
gate_data=$HOME/.local/share/kinefin/profiles/keyringgate
mkdir -p "$gate_data"
printf '%s\n' '{"servers": [{"serverId": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "url": "https://jellyfin.invalid", "userId": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "deviceId": "gate", "deviceName": "gate", "username": "gate", "remembered": true}]}' >"$gate_data/servers.json"
started=$(date +%s)
status=0
out=$(timeout 40 "$run" --delete-profile keyringgate 2>&1) || status=$?
elapsed=$(($(date +%s) - started))
[ "$status" -eq 1 ] || fail "deleting a profile with a saved session exited $status, not 1: $out"
[ "$elapsed" -lt 20 ] || fail "deleting a profile with a saved session took $elapsed s"
printf '%s\n' "$out" | grep -qi keyring || fail "the deletion failure does not name the keyring: $out"
[ ! -e "$gate_data" ] || fail "the profile files of the keyring gate are still there"
[ ! -e "$HOME/.local/share/keyrings" ] || fail "a keyrings folder was created without a Secret Service"
ok "deleting a profile with a saved session fails within $elapsed s, names the keyring and creates no keyring"

timeout 300 python3 -I /shell_smoke.py "$run" || fail "tests/shell_smoke.py"
ok "shell_smoke.py"
echo "all checks passed"
