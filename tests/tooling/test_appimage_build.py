# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contract tests for the AppImage build: what the image and the scripts pin, the libmpv and FFmpeg options, the QML modules the bundle carries and the AppRun hook."""

from __future__ import annotations

import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
APPIMAGE = ROOT / "build/appimage"
CONTAINERFILE = (APPIMAGE / "Containerfile").read_text(encoding="utf-8")
BUILD_SCRIPT = APPIMAGE / "build-appimage.sh"
MANIFEST_PATH = ROOT / "build/flatpak/io.github.the_beper.Kinefin.yml"
MANIFEST = MANIFEST_PATH.read_text(encoding="utf-8")
HOOK = APPIMAGE / "anylinux.hook"
CHECK_FFMPEG = APPIMAGE / "check-ffmpeg.sh"
CHECK_TLS = APPIMAGE / "check-tls.sh"
IN_CONTAINER = os.path.exists("/run/.containerenv")

def code(path: Path) -> str:
    """The file without its comment lines, so a string check does not pass on a comment"""
    return "\n".join(line for line in path.read_text(encoding="utf-8").splitlines() if not line.lstrip().startswith("#"))


def shell_function(name: str) -> str:
    """The text of a function of the build script, from its first line to the closing brace at the start of a line"""
    match = re.search(rf"(?ms)^{name}\(\) \{{\n.*?^\}}\n", BUILD_SCRIPT.read_text(encoding="utf-8"))
    assert match, name
    return match.group(0)


def mpv_options() -> list[str]:
    return subprocess.run(["sh", str(BUILD_SCRIPT), "--mpv-options"], capture_output=True, text=True, check=True).stdout.split()


def ffmpeg_options() -> list[str]:
    return subprocess.run(["sh", str(BUILD_SCRIPT), "--ffmpeg-options"], capture_output=True, text=True, check=True).stdout.split()


def manifest_mpv_module() -> str:
    """The text of the libmpv module of the Flatpak manifest, up to its nested modules"""
    return MANIFEST.split("\n  - name: libmpv\n", 1)[1].split("\n    modules:\n", 1)[0]


class Image(unittest.TestCase):
    def test_quick_sharun_is_pinned_by_commit_and_checked_by_hash(self) -> None:
        self.assertRegex(CONTAINERFILE, r"(?m)^ARG QUICK_SHARUN_REV=[0-9a-f]{40}$")
        self.assertRegex(CONTAINERFILE, r"(?m)^ARG QUICK_SHARUN_SHA256=[0-9a-f]{64}$")
        self.assertIn("Anylinux-AppImages/$QUICK_SHARUN_REV/useful-tools/quick-sharun.sh", CONTAINERFILE)
        self.assertIn('echo "$QUICK_SHARUN_SHA256  /usr/local/bin/quick-sharun" | sha256sum -c -', CONTAINERFILE)

    def test_the_integrity_checks_of_quick_sharun_are_never_skipped(self) -> None:
        for path in sorted(APPIMAGE.iterdir()):
            if path.is_file():
                with self.subTest(file=path.name):
                    self.assertNotIn("SKIP_INTEGRITY_CHECKS", code(path))

    def test_the_image_is_arch_and_links_its_package_to_the_repository(self) -> None:
        self.assertRegex(CONTAINERFILE, r"(?m)^FROM docker\.io/library/archlinux:latest$")
        self.assertRegex(CONTAINERFILE, r'(?m)^LABEL org\.opencontainers\.image\.source="https://github\.com/the-beper/Kinefin"$')

    def test_the_image_has_what_the_build_runs(self) -> None:
        packages = set(re.search(r"pacman -Syu --noconfirm --needed\s*\\\n((?:.*\\\n)+.*)", CONTAINERFILE).group(1).replace("\\", " ").split()) - {"&&", "pacman", "-Scc", "--noconfirm"}
        for name in ("meson", "ninja", "cmake", "extra-cmake-modules", "strace", "patchelf", "zsync", "squashfs-tools", "libsecret",
                     "qtkeychain-qt6", "qt6-wayland", "wayland-protocols", "nasm", "libdvdread", "dav1d", "libvpx", "opus", "x264", "openssl", "libplacebo", "libass", "uchardet", "libdisplay-info", "libdrm", "libva", "libpulse"):
            with self.subTest(package=name):
                self.assertIn(name, packages)

    def test_the_image_has_qt6ct_and_no_other_theme_plugin(self) -> None:
        listed = re.search(r"pacman -Syu --noconfirm --needed\s*\\\n((?:.*\\\n)+.*)", CONTAINERFILE).group(1).replace("\\", " ").split()
        self.assertIn("qt6ct", listed)
        self.assertIn("plasma-integration", listed)
        for name in ("kvantum", "lxqt-qtplugin", "qt5ct"):
            self.assertNotIn(name, listed)

    def test_the_image_has_no_mpv_package(self) -> None:
        # libmpv is built from the manifest's source: an installed mpv would hide what the build compiled
        self.assertNotRegex(CONTAINERFILE, r"(?m)^\s+.*\bmpv\b.*\\$")

    def test_the_image_has_no_ffmpeg_package_and_nothing_pulls_one_in_again(self) -> None:
        # Arch's ffmpeg links GnuTLS, which brings p11-kit: the FFmpeg that is built is the only one
        listed = re.search(r"pacman -Syu --noconfirm --needed\s*\\\n((?:.*\\\n)+.*)", CONTAINERFILE).group(1)
        self.assertNotRegex(listed, r"\bffmpeg\b")
        self.assertRegex(CONTAINERFILE, r"(?m)^RUN pacman -Rdd --noconfirm ffmpeg \\\n\s+&& .*pacman -Qdtq.*\\\n\s+&& ! pacman -Qi ffmpeg ")


class BuildScript(unittest.TestCase):
    def run_script(self, channel: str) -> tuple[subprocess.CompletedProcess[str], list[str]]:
        """Runs the script with a fake podman first on PATH; the second value is what the fake saw"""
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "calls"
            fake = Path(folder) / "podman"
            fake.write_text('#!/bin/sh\necho "$*" >>"$FAKE_PODMAN_LOG"\ncase $1 in info) echo true ;; esac\nexit 0\n', encoding="utf-8")
            fake.chmod(0o755)
            env = {**os.environ, "PATH": f"{folder}:{os.environ['PATH']}", "KINEFIN_APPIMAGE_CHANNEL": channel, "FAKE_PODMAN_LOG": str(log)}
            result = subprocess.run(["sh", str(BUILD_SCRIPT)], env=env, capture_output=True, text=True, timeout=60)
            return result, (log.read_text(encoding="utf-8").splitlines() if log.exists() else [])

    def test_a_bad_update_channel_is_refused_before_podman(self) -> None:
        for channel in ("", "bad", "v1.2.3", "v1.2.3-rc.0", "v1.2.3-rc.1 ", "stable", "latest-pre", "../latest"):
            with self.subTest(channel=channel):
                result, calls = self.run_script(channel)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertIn("KINEFIN_APPIMAGE_CHANNEL must be latest or a tag vX.Y.Z-rc.N", result.stderr)
                self.assertEqual(calls, [])

    # The script tells the build container by /run/.containerenv, so inside one it takes the in-container path and builds: no fake podman can stand in for the host
    @unittest.skipIf(IN_CONTAINER, "inside a container the script runs its in-container path (it checks /run/.containerenv)")
    def test_a_good_channel_runs_the_build_in_the_image_with_the_volume(self) -> None:
        for channel in ("latest", "v0.11.0-rc.1"):
            with self.subTest(channel=channel):
                result, calls = self.run_script(channel)
                self.assertEqual(result.returncode, 0, result.stderr)
                run = next(call for call in calls if call.startswith("run "))
                self.assertIn("-e KINEFIN_APPIMAGE_CHANNEL", run)
                self.assertIn("-v kinefin-appimage:/cache", run)
                # The checkout is read-only and dist/ is the one writable folder of it: a compromised image cannot rewrite what a later job runs
                self.assertIn(f"-v {ROOT}:{ROOT}:ro ", run)
                self.assertIn(f"-v {ROOT}/dist:{ROOT}/dist ", run)
                self.assertNotRegex(run, rf"-v {re.escape(str(ROOT))}:{re.escape(str(ROOT))}(?::rw)?(?: |$)")
                self.assertIn("localhost/kinefin-appimage:arch", run)
                self.assertNotIn("--privileged", run)
                self.assertNotIn("--network", run)

    def test_the_wayland_features_are_required_and_the_drivers_come_from_the_host(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertIn("-DKINEFIN_REQUIRE_WAYLAND_FEATURES=ON", script)
        self.assertIn("-DBUILD_TESTING=OFF", script)
        self.assertRegex(script, r"(?m)^export USE_HOST_DRIVERS=1$")
        # No X11: the xcb platform plugin and its integrations are taken out of the bundle
        self.assertRegex(script, r"libqxcb\*\.so")
        self.assertIn("xcbglintegrations", script)

    def test_update_information_follows_the_channel_and_names_the_zsync_file(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertIn('UPINFO="gh-releases-zsync|the-beper|Kinefin|$channel|$out.zsync"', script)
        self.assertIn("out=Kinefin-$arch.AppImage", script)

    def test_the_build_runs_offline_and_does_not_share_the_host_network(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertIn("--wrap-mode=nodownload", script)
        self.assertNotIn("--network", script)

    def test_the_build_checks_what_it_reads_and_caches(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertIn('mpv_options=$("$0" --mpv-options) ||', script)
        self.assertIn("-Dlibmpv=true", script)
        self.assertIn('rm -rf "$fetched.part"', script)
        self.assertRegex(script, r'sha256sum -c - \|\| \{ rm -f "\$archive";')

    def test_old_artifacts_go_first_and_the_cleanup_is_set_right_after_the_stage(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertLess(script.index('rm -f "dist/$out" "dist/$out.zsync"'), script.index("meson setup"))
        self.assertIn('stage=$(mktemp -d)\ntrap \'rm -rf "$stage"\' EXIT\n', script)
        self.assertIn("$(($(nproc) / 2))", script)
        self.assertIn('[ "$jobs" -ge 1 ] || jobs=1', script)

    def test_the_stubs_and_the_empty_integration_folder_leave_the_bundle(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertIn('rm -f "$APPDIR/bin/bwrap" "$APPDIR/bin/gio-launch-desktop"', script)
        self.assertIn('find "$APPDIR" -type d -name xcbglintegrations -empty -delete', script)

    def test_the_host_cache_is_the_default_and_the_build_checks_the_edit(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertIn('[ "${USE_HOST_XDG_CACHE_HOME:-1}" != 1 ]', script)
        self.assertRegex(script, r'grep -Fq \'"\$\{USE_HOST_XDG_CACHE_HOME:-1\}" != 1\' "\$APPDIR/AppRun\.lib" \|\|')

    def test_the_hook_is_installed_and_a_path_mapping_hook_fails_the_build(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertIn('install -m755 build/appimage/anylinux.hook "$APPDIR/bin/00-kinefin.hook"', script)
        self.assertNotIn("tmp-links", script)
        self.assertRegex(script, r'\[ ! -e "\$APPDIR/bin/01-path-mapping-hardcoded\.hook" \] \|\| \{[^\n]*exit 1; \}')
        # AppRun.lib's fixed names in ${TMPDIR:-/tmp} move to the runtime folder, and grep's status 2 (not only a match) fails the build
        self.assertIn("""sed -i 's|\\${TMPDIR:-/tmp}|${XDG_RUNTIME_DIR:-$HOME}|g' "$APPDIR/AppRun.lib\"""", script)
        self.assertRegex(script, r"""grep -nE '/tmp\(\[/"\}\]\|\$\)' "\$APPDIR"/bin/\*\.hook "\$APPDIR/AppRun\.sh" "\$APPDIR/AppRun\.lib"\) \|\| status=\$\?""")
        self.assertRegex(script, r'\[ "\$status" -eq 1 \][^\n]*exit 1')
        self.assertFalse((APPIMAGE / "tmp-links.hook").exists())

    def test_the_app_version_goes_to_appimagetool_from_the_single_source(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertIn("^project(kinefin VERSION", script)
        self.assertRegex(script, r"OUTPATH=\$root/dist OUTNAME=\$out VERSION=\$version")
        self.assertRegex((ROOT / "CMakeLists.txt").read_text(encoding="utf-8"), r"(?m)^project\(kinefin VERSION \d+\.\d+\.\d+ ")

    def run_function(self, name: str, *arguments: str, **env: str) -> subprocess.CompletedProcess[str]:
        script = shell_function(name) + f'\n{name} "$@"\n'
        return subprocess.run(["sh", "-c", script, "sh", *arguments], env={**os.environ, **env}, capture_output=True, text=True)

    def test_the_manifest_fields_the_script_reads(self) -> None:
        sources = manifest_mpv_module().split("\n    sources:\n", 1)[1]
        url = re.search(r"(?m)^        url: (\S+)$", sources).group(1)
        sha256 = re.search(r"(?m)^        sha256: (\S+)$", sources).group(1)
        for field, expected in (("url", url), ("sha256", sha256)):
            with self.subTest(field=field):
                result = self.run_function("libmpv_field", field, manifest=str(MANIFEST_PATH))
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stdout.split(), [expected])
        self.assertRegex(url, r"^https://github\.com/mpv-player/mpv/archive/refs/tags/v\d+\.\d+\.\d+\.tar\.gz$")
        self.assertRegex(sha256, r"^[0-9a-f]{64}$")


class Ffmpeg(unittest.TestCase):
    def test_the_release_is_pinned_by_url_and_sha256_and_checked_like_libmpv(self) -> None:
        text = BUILD_SCRIPT.read_text(encoding="utf-8")
        version = re.search(r"(?m)^ffmpeg_version=(\d+\.\d+(?:\.\d+)?)$", text).group(1)
        self.assertRegex(text, r"(?m)^ffmpeg_sha256=[0-9a-f]{64}$")
        self.assertIn("ffmpeg_url=https://ffmpeg.org/releases/ffmpeg-$ffmpeg_version.tar.xz", text)
        self.assertGreaterEqual(tuple(map(int, version.split("."))), (9, 1))
        script = code(BUILD_SCRIPT)
        self.assertIn('fetch_source ffmpeg "$ffmpeg_version" "$ffmpeg_url" "$ffmpeg_sha256"', script)
        self.assertRegex(script, r'sha256sum -c - \|\| \{ rm -f "\$archive";')
        self.assertIn('"ffmpeg=$ffmpeg_version"', script)

    def test_it_is_gpl_3_with_openssl_and_never_nonfree(self) -> None:
        options = ffmpeg_options()
        for option in ("--enable-gpl", "--enable-version3", "--enable-openssl"):
            with self.subTest(option=option):
                self.assertIn(option, options)
        for option in options:
            with self.subTest(option=option):
                self.assertNotIn("nonfree", option)
                self.assertNotIn("gnutls", option)
                self.assertNotIn("libx265", option)
        self.assertIn("--enable-nonfree", code(CHECK_FFMPEG))

    def test_nothing_is_autodetected_and_every_option_is_unique(self) -> None:
        options = ffmpeg_options()
        self.assertEqual(options[0], "--disable-autodetect")
        self.assertEqual(len(options), len(set(options)))
        self.assertFalse([option for option in options if option.startswith("--enable-decoder") or option.startswith("--disable-decoder") or option.startswith("--disable-demuxer") or option.startswith("--disable-protocol") or option == "--disable-everything"], "a native decoder, demuxer or protocol is turned off")

    def test_the_libraries_of_the_flatpak_player_and_of_clip_export_are_in(self) -> None:
        options = ffmpeg_options()
        # Clip export (ClipExporter.cpp): libx264, libvpx-vp9 and libopus encoders; VA-API and DRM for hardware decoding; AV1 through dav1d as in the Flatpak
        for library in ("libx264", "libvpx", "libopus", "libdav1d", "vaapi", "libdrm"):
            with self.subTest(library=library):
                self.assertIn(f"--enable-{library}", options)
        # What freedesktop-sdk 25.08's ffmpeg element enables and the Flatpak's player gets
        for library in ("libaom", "libvorbis", "libtheora", "libspeex", "libmp3lame", "libwebp", "libopenjpeg", "libjxl", "libxml2", "libfreetype", "libfontconfig", "libfribidi", "libmysofa", "lcms2", "libpulse", "zlib"):
            with self.subTest(library=library):
                self.assertIn(f"--enable-{library}", options)

    def test_the_libraries_of_the_image_that_must_stay_out_are_not_named(self) -> None:
        text = " ".join(ffmpeg_options())
        for library in ("gnutls", "gcrypt", "zmq", "x265", "vapoursynth", "librsvg", "libopenmpt", "libsvtav1", "librav1e", "frei0r", "libssh", "libbluray", "libass", "libvidstab"):
            with self.subTest(library=library):
                self.assertNotIn(library, text)

    def test_nvdec_is_built_for_the_host_driver_and_nvenc_is_not(self) -> None:
        options = ffmpeg_options()
        for option in ("--enable-ffnvcodec", "--enable-nvdec", "--enable-cuvid"):
            with self.subTest(option=option):
                self.assertIn(option, options)
        self.assertNotIn("--enable-nvenc", options)
        self.assertIn("ffnvcodec-headers", CONTAINERFILE)
        script = code(CHECK_FFMPEG)
        for needle in ("'cuda'", "_nvdec", "h264_cuvid", "h264_nvenc"):
            with self.subTest(needle=needle):
                self.assertIn(needle, script)

    def test_the_check_builds_a_local_https_server_and_tries_both_outcomes(self) -> None:
        script = code(CHECK_TLS)
        for needle in ("-tls_verify 1 -ca_file ca.pem", "-tls_verify 1 -ca_file other.pem", "-tls_verify 0", "SSL_CERT_FILE=$work/ca.pem", "--tls-ca-file=ca.pem", "--tls-ca-file=other.pem", "--tls-verify=no", "DNS:localhost", "127.0.0.1"):
            with self.subTest(needle=needle):
                self.assertIn(needle, script)
        self.assertIn("*gnutls*", code(CHECK_FFMPEG))

    def test_a_host_name_mismatch_is_refused_between_two_fetches_that_work_for_ffmpeg_and_mpv(self) -> None:
        lines = code(CHECK_TLS).splitlines()
        for tool, good, bad in (("FFmpeg", 'fetch "$url" -tls_verify 1 -ca_file ca.pem', 'fetch "$ip_url"'), ("mpv", 'play "$url" --tls-ca-file=ca.pem', 'play "$ip_url"')):
            with self.subTest(tool=tool):
                refused = next(i for i, line in enumerate(lines) if line.startswith(f"! {bad}"))
                self.assertTrue(lines[refused - 1].startswith(good))
                self.assertTrue(lines[refused + 1].startswith(good))

    def test_the_build_runs_the_tls_check_through_the_mpv_it_built(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertIn("build/appimage/check-tls.sh /cache/build/mpv/mpv", script)
        self.assertLess(script.index("meson compile"), script.index("check-tls.sh /cache/build/mpv/mpv"))
        self.assertIn('"$(dirname "$0")/check-tls.sh"', code(CHECK_FFMPEG))

    def test_the_downloads_are_https_only_with_time_limits_and_are_unpacked_without_owners_or_modes(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertRegex(script, r"curl -fsSL --proto =https --proto-redir =https --connect-timeout \d+ --max-time \d+ ")
        self.assertIn("--no-same-owner --no-same-permissions", script)

    def test_the_build_runs_the_check_after_installing_ffmpeg(self) -> None:
        script = code(BUILD_SCRIPT)
        self.assertLess(script.index("make -C /cache/build/ffmpeg install"), script.index("build/appimage/check-ffmpeg.sh"))
        self.assertLess(script.index("build/appimage/check-ffmpeg.sh"), script.index("meson setup"))


class Libmpv(unittest.TestCase):
    def test_the_options_are_the_manifests_plus_features_turned_off(self) -> None:
        manifest = re.findall(r"(?m)^      - (-D\S+)$", manifest_mpv_module().split("\n    sources:\n", 1)[0])
        self.assertTrue(manifest)
        options = mpv_options()
        self.assertEqual(options[: len(manifest)], manifest)
        extra = options[len(manifest):]
        self.assertTrue(extra)
        names = [option.split("=", 1)[0] for option in options]
        self.assertEqual(len(names), len(set(names)), "an option is given twice")
        for option in extra:
            with self.subTest(option=option):
                self.assertRegex(option, r"^-D[a-z0-9-]+=disabled$")

    def test_the_player_the_flatpak_ships_is_the_one_built(self) -> None:
        options = mpv_options()
        for option in ("-Dwayland=enabled", "-Dx11=disabled", "-Dlua=disabled", "-Ddrm=enabled", "-Dvaapi-drm=enabled", "-Dlibmpv=true"):
            with self.subTest(option=option):
                self.assertIn(option, options)

    def test_what_the_kde_runtime_has_no_library_for_is_turned_off(self) -> None:
        options = mpv_options()
        for option in ("-Drubberband=disabled", "-Dzimg=disabled", "-Dsndio=disabled"):
            with self.subTest(option=option):
                self.assertIn(option, options)

    def test_the_manifest_pins_the_archive_the_script_reads(self) -> None:
        sources = manifest_mpv_module().split("\n    sources:\n", 1)[1]
        self.assertRegex(sources, r"\A      - type: archive\n        url: https://github\.com/mpv-player/mpv/archive/refs/tags/v\d+\.\d+\.\d+\.tar\.gz\n        sha256: [0-9a-f]{64}\n")


class QmlModules(unittest.TestCase):
    def test_every_import_of_the_interface_is_in_a_folder_the_bundle_carries(self) -> None:
        script = BUILD_SCRIPT.read_text(encoding="utf-8")
        added = re.search(r'(?ms)^ADD_DIR="\n(.*?)^"$', script).group(1).split()
        folders = [line.removeprefix("$q/") for line in added]
        self.assertTrue(folders)
        modules = set()
        for path in sorted((ROOT / "src/qml").rglob("*.qml")):
            for module in re.findall(r"(?m)^import ([A-Za-z][\w.]*)", path.read_text(encoding="utf-8")):
                modules.add(module)
        self.assertIn("org.kde.kirigami", modules)
        for module in sorted(modules):
            with self.subTest(module=module):
                folder = module.replace(".", "/")
                self.assertTrue(any(folder == name or folder.startswith(name + "/") for name in folders), f"{module} is in no ADD_DIR folder")


class Hook(unittest.TestCase):
    def source(self, **env: str) -> dict[str, str]:
        script = '. "$HOOK"; printf "%s\\n" "theme=${QT_QPA_PLATFORMTHEME-unset}" "portal=${PLASMA_INTEGRATION_USE_PORTAL-unset}" "qml=${QML_IMPORT_PATH-unset}" "qml2=${QML2_IMPORT_PATH-unset}" "va=${LIBVA_DRIVERS_PATH-unset}"'
        base = {name: value for name, value in os.environ.items() if name not in ("QT_QPA_PLATFORMTHEME", "PLASMA_INTEGRATION_USE_PORTAL", "QML_IMPORT_PATH", "QML2_IMPORT_PATH", "LIBVA_DRIVERS_PATH")}
        result = subprocess.run(["sh", "-c", script], env={**base, "HOOK": str(HOOK), **env}, capture_output=True, text=True, check=True)
        return dict(line.split("=", 1) for line in result.stdout.splitlines())

    def test_theme_and_portal_are_set_when_unset(self) -> None:
        values = self.source()
        self.assertEqual(values["theme"], "kde")
        self.assertEqual(values["portal"], "1")

    def test_the_user_s_choice_wins(self) -> None:
        values = self.source(QT_QPA_PLATFORMTHEME="gtk3", PLASMA_INTEGRATION_USE_PORTAL="0")
        self.assertEqual(values["theme"], "gtk3")
        self.assertEqual(values["portal"], "0")

    def test_a_platform_theme_the_bundle_carries_is_kept(self) -> None:
        for theme in ("kde", "qt6ct", "gtk3", "xdgdesktopportal"):
            with self.subTest(theme=theme):
                self.assertEqual(self.source(QT_QPA_PLATFORMTHEME=theme)["theme"], theme)

    def test_a_platform_theme_the_bundle_lacks_becomes_kde(self) -> None:
        for theme in ("lxqt", "qt5ct", "kvantum", "", "kde:gtk3"):
            with self.subTest(theme=theme):
                self.assertEqual(self.source(QT_QPA_PLATFORMTHEME=theme)["theme"], "kde")

    def test_the_qml_import_paths_of_the_host_are_dropped(self) -> None:
        values = self.source(QML_IMPORT_PATH="/nix/store/x/qml", QML2_IMPORT_PATH="/nix/store/y/qml")
        self.assertEqual(values["qml"], "unset")
        self.assertEqual(values["qml2"], "unset")

    def test_va_drivers_come_from_the_host_s_64_bit_folders_first(self) -> None:
        candidates = ["/usr/lib64/dri-nonfree", "/usr/lib64/dri-freeworld", "/usr/lib64/dri", "/usr/lib/x86_64-linux-gnu/dri", "/run/opengl-driver/lib/dri", "/usr/lib/dri"]
        values = self.source()
        listed = [] if values["va"] == "unset" else values["va"].split(":")
        self.assertEqual(listed, [folder for folder in candidates if os.path.isdir(folder)])

    def test_a_va_driver_path_of_the_user_is_kept(self) -> None:
        self.assertEqual(self.source(LIBVA_DRIVERS_PATH="/opt/va")["va"], "/opt/va")

    def test_no_keychain_backend_is_forced(self) -> None:
        # QtKeychain's own detection picks KWallet on Plasma 6 and the Secret Service elsewhere
        self.assertNotIn("QTKEYCHAIN_BACKEND", code(HOOK))

    def test_shellcheck_reads_the_hooks_as_sh(self) -> None:
        lines = HOOK.read_text(encoding="utf-8").splitlines()
        header = [line for line in lines[:5] if line.startswith("# SPDX-")]
        self.assertEqual(lines[len(header)], "# shellcheck shell=sh")


class PendingChecks(unittest.TestCase):
    # The image pinned when the smoke test started skipping the checks its build image cannot pass yet: a new pin must come with an empty list
    PINNED_WHEN_PENDING = "f06082af2d7bd5ce3be538ca838fc9f3f5de02c48288676861c38f1188787429"

    def test_the_skipped_smoke_checks_end_with_the_image_pin_bump(self) -> None:
        conf = (APPIMAGE / "image.conf").read_text(encoding="utf-8")
        pin = re.search(r"^appimage_image_sha256=([0-9a-f]{64})$", conf, re.M)
        self.assertIsNotNone(pin)
        pending = re.search(r'^pending="([^"]*)"$', (APPIMAGE / "test-appimage.sh").read_text(encoding="utf-8"), re.M)
        self.assertIsNotNone(pending, "test-appimage.sh has no pending list")
        if pin.group(1) != self.PINNED_WHEN_PENDING:
            self.assertEqual(pending.group(1), "", "the image pin changed: empty the pending list of test-appimage.sh, which makes its checks strict")


class Comments(unittest.TestCase):
    def test_comments_have_no_final_period_and_two_lines_at_most(self) -> None:
        for name in ("Containerfile", "build-appimage.sh", "test-appimage.sh", "check-ffmpeg.sh", "check-tls.sh", "anylinux.hook", "bundled_licenses.py"):
            lines = (APPIMAGE / name).read_text(encoding="utf-8").splitlines()
            run = 0
            for number, line in enumerate(lines, 1):
                stripped = line.strip()
                standalone = stripped.startswith("#")
                with self.subTest(file=name, line=number):
                    if standalone and not stripped.startswith("# SPDX-") and not stripped.startswith("# shellcheck"):
                        self.assertFalse(stripped.endswith("."), stripped)
                        run += 1
                        self.assertLessEqual(run, 2, stripped)
                    else:
                        run = 0


if __name__ == "__main__":
    unittest.main()
