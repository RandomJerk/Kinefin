# SPDX-FileCopyrightText: 2026 KuickShare contributors
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Puts the license notices of what the AppImage bundles into the AppDir, inside the Arch build container (build/appimage/build-appimage.sh runs it after quick-sharun, with the AppDir as its argument and the components it compiled in the image as NAME=VERSION).

Every file of the AppDir is traced to the Arch Linux package that installed it (pacman -Qo on the path it came from), to a component the build compiled in the image (BUILT: libmpv and FFmpeg), or to a reviewed entry of KNOWN for the files quick-sharun or the build wrote. Into share/licenses/io.github.the_beper.Kinefin/bundled/ go PACKAGES.txt (each package with its version, licenses, upstream and the Arch packaging repository at that version, where its PKGBUILD and patches are, and the offer of the sources), the packages' own /usr/share/licenses/<name>/ files, the SPDX texts their licenses name, and the tools' notices (build/appimage/appimage-tools.txt). It fails on a file it cannot trace, on a license whose text it cannot find, and on a package notice that is a dangling link.
"""

import fnmatch
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

APP = "io.github.the_beper.Kinefin"
HERE = Path(__file__).resolve().parent
SPDX = Path("/usr/share/licenses/spdx")
LICENSES = Path("/usr/share/licenses")
PACMAN_DB = Path("/var/lib/pacman/local")
MIME_PACKAGES = Path("/usr/share/mime/packages")
PACKAGING = "https://gitlab.archlinux.org/archlinux/packaging/packages"
ISSUES = "https://github.com/the-beper/Kinefin/issues"

# The files no package installed at the same path, each reviewed, and who owns them. "mime" means the database update-mime-database builds from the definitions of every package in /usr/share/mime/packages
KNOWN = [
    ("shared/bin/kinefin", "Kinefin"),
    ("bin/00-kinefin.hook", "Kinefin"),
    ("bin/0[1-9]-*.hook", "tools"),  # what quick-sharun adds to AppRun.sh
    ("share/icons/hicolor/*/*/kinefin-*", "Kinefin"),
    ("share/locale/*/LC_MESSAGES/kinefin.mo", "Kinefin"),
    (f"share/licenses/{APP}/*", "Kinefin"),
    (f"share/metainfo/{APP}.metainfo.xml", "Kinefin"),
    (f"share/applications/{APP}.desktop", "Kinefin"),
    (f"share/krunner/dbusplugins/{APP}.desktop", "Kinefin"),
    ("share/knotifications6/Kinefin.notifyrc", "Kinefin"),
    (f"share/icons/hicolor/*/apps/{APP}*", "Kinefin"),
    (f"{APP}.desktop", "Kinefin"),
    (f"{APP}.svg", "Kinefin"),
    (".DirIcon", "Kinefin"),
    ("lib/libmpv.so*", "mpv"),
    ("lib/libavcodec.so*", "ffmpeg"),
    ("lib/libavdevice.so*", "ffmpeg"),
    ("lib/libavfilter.so*", "ffmpeg"),
    ("lib/libavformat.so*", "ffmpeg"),
    ("lib/libavutil.so*", "ffmpeg"),
    ("lib/libswresample.so*", "ffmpeg"),
    ("lib/libswscale.so*", "ffmpeg"),
    ("AppRun", "tools"),  # a copy of sharun
    ("lib/sharun-preload/anylinux.so", "tools"),
    ("lib/sharun-preload/cross-libc-dlopen.so", "tools"),
    ("lib/sharun-preload/egl-fwd.so", "tools"),
    ("lib/sharun-preload/gl-fwd.so", "tools"),
    ("lib/sharun-preload/gles-fwd.so", "tools"),
    ("AppRun.sh", "tools"),
    ("AppRun.lib", "tools"),
    (".env", "tools"),
    ("lib/lib.path", "tools"),
    ("bin/qt.conf", "tools"),
    ("dash", "tools"),
    ("share/licenses/dash-COPYING", "tools"),
    ("share/mime/*", "mime"),
    ("lib/locale/*", "glibc"),  # the locale localedef compiles from glibc's sources
    ("share/glib-2.0/schemas/gschemas.compiled", "glib2"),  # compiled from the schemas of the listed packages
]

# What the build compiles in the image instead of installing a package: its license, its upstream and where the source is, for the version build-appimage.sh passes. The notices are the files the build installs under /usr/share/licenses/<name>
BUILT = {
    "mpv": ("GPL-2.0-or-later", "https://mpv.io", "https://github.com/mpv-player/mpv/archive/refs/tags/v{version}.tar.gz"),
    "ffmpeg": ("GPL-3.0-or-later", "https://ffmpeg.org", "https://ffmpeg.org/releases/ffmpeg-{version}.tar.xz"),
}

# Older packages still use Arch's names from before SPDX: the texts those names stood for (Arch's old common licenses, from memory, not checked: GPL and LGPL were the GPL v2 and LGPL v2.1 texts)
LEGACY = {"Apache": "Apache-2.0", "GPL": "GPL-2.0-or-later", "GPL2": "GPL-2.0-only", "GPL3": "GPL-3.0-only", "LGPL": "LGPL-2.1-or-later", "LGPL2.1": "LGPL-2.1-only", "LGPL3": "LGPL-3.0-only"}
# Licenses whose terms ask for no text with a copy
NO_TEXT = {"0BSD", "LicenseRef-Public-Domain", "LicenseRef-PublicDomain", "Unlicense", "CC0-1.0", "MIT-0"}
# A package's license that needs no text in the bundle, with the patterns of the bundled files the reason applies to
REVIEWED = {
    ("e2fsprogs", "MIT"): ({"lib/libcom_err.so.*"}, "only libcom_err is bundled, whose permission notice (MIT Student Information Processing Board) asks for no notice in copies"),
}
# Licenses whose text is not in the image and that a package covers with its own notice files: the pairs (package, license) of the first build, and any other pair fails the build until its notice files are checked and it is added here
OWN_NOTICES_ONLY: set[tuple[str, str]] = {
    ("alsa-topology-conf", "BSD"),
    ("alsa-ucm-conf", "BSD-3-Clause"),
    ("aom", "BSD-3-Clause"),
    ("brotli", "MIT"),
    ("bzip2", "BSD"),
    ("cjson", "MIT"),
    ("cmake", "BSD-3-Clause"), ("cmake", "MIT"),
    ("curl", "curl"),
    ("dav1d", "BSD-2-Clause"),
    ("db5.3", "Sleepycat"),
    ("dbus", "AFL-2.1"),
    ("double-conversion", "BSD-3-Clause"),
    ("duktape", "MIT"),
    ("expat", "MIT"),
    ("fontconfig", "HPND"), ("fontconfig", "Unicode-DFS-2016"),
    ("freetype2", "FTL"),
    ("glslang", "BSD-3-Clause"),
    ("gsm", "custom"),
    ("harfbuzz", "MIT"),
    ("icu", "BSD-2-Clause"), ("icu", "BSD-3-Clause"), ("icu", "LicenseRef-Unicode-3.0"), ("icu", "NAIST-2003"),
    ("krb5", "custom"),
    ("lcms2", "MIT"),
    ("leancrypto", "LicenseRef-BSDvariant"), ("leancrypto", "LicenseRef-leancrypto"),
    ("libass", "BSD"),
    ("libbs2b", "MIT"),
    ("libbsd", "custom"),
    ("libdecor", "MIT"),
    ("libdisplay-info", "MIT"),
    ("libdovi", "MIT"),
    ("libdrm", "MIT"),
    ("libffi", "MIT"),
    ("libgcrypt", "BSD-3-Clause"), ("libgcrypt", "LicenseRef-OCB1"), ("libgcrypt", "LicenseRef-scancode-public-domain"), ("libgcrypt", "X11"),
    ("libglvnd", "custom:BSD-like"),
    ("libgpg-error", "BSD-3-Clause"), ("libgpg-error", "FSFULLR"),
    ("libice", "MIT-open-group"),
    ("libjpeg-turbo", "BSD-3-Clause"), ("libjpeg-turbo", "IJG"),
    ("libjxl", "BSD-3-Clause"),
    ("libmd", "BSD-2-Clause"), ("libmd", "BSD-3-Clause"), ("libmd", "Beerware"), ("libmd", "CC-PDM-1.0"), ("libmd", "ISC"),
    ("libmysofa", "BSD-3-Clause"),
    ("libnghttp2", "MIT"),
    ("libnghttp3", "MIT"),
    ("libngtcp2", "MIT"),
    ("libogg", "BSD"),
    ("libopenmpt", "BSD-3-Clause"),
    ("libp11-kit", "BSD-3-Clause"),
    ("libpng", "libpng-2.0"),
    ("libpsl", "MIT"),
    ("librist", "BSD-2-Clause"),
    ("libsamplerate", "BSD"),
    ("libsm", "MIT"), ("libsm", "MIT-open-group"),
    ("libsodium", "custom:ISC"),
    ("libsoxr", "LicenseRef-soxr"),
    ("libssh2", "BSD-3-Clause"),
    ("libtheora", "BSD-3-Clause"),
    ("libunibreak", "custom:zlib/libpng"),
    ("libunwind", "MIT"),
    ("liburing", "MIT"),
    ("libva", "MIT"),
    ("libvdpau", "MIT"),
    ("libvorbis", "BSD-3-Clause"),
    ("libvpl", "MIT"),
    ("libvpx", "custom:BSD"),
    ("libwebp", "BSD-3-Clause"),
    ("libx11", "MIT"), ("libx11", "X11"),
    ("libxau", "MIT-open-group"),
    ("libxcb", "X11"),
    ("libxcursor", "HPND-sell-variant"),
    ("libxdmcp", "MIT-open-group"),
    ("libxext", "LicenseRef-libxext"),
    ("libxfixes", "HPND-sell-variant"), ("libxfixes", "MIT"),
    ("libxi", "MIT"), ("libxi", "MIT-open-group"), ("libxi", "SMLNJ"),
    ("libxkbcommon", "MIT"),
    ("libxkbcommon-x11", "MIT"),
    ("libxml2", "MIT"),
    ("libxrandr", "HPND-sell-variant"),
    ("libxrender", "HPND-sell-variant"),
    ("libxtst", "HPND-doc"), ("libxtst", "HPND-doc-sell"), ("libxtst", "HPND-sell-variant"), ("libxtst", "MIT-open-group"), ("libxtst", "X11"),
    ("libxv", "HPND-sell-variant"), ("libxv", "SMLNJ"),
    ("md4c", "MIT"),
    ("mesa", "BSD-3-Clause"), ("mesa", "MIT"), ("mesa", "SGI-B-2.0"),
    ("ocl-icd", "BSD-2-Clause"),
    ("openjpeg2", "BSD-2-Clause"), ("openjpeg2", "MIT"),
    ("opus", "BSD-3-Clause"),
    ("pcre2", "BSD-2-Clause"), ("pcre2", "BSD-3-Clause"),
    ("pixman", "MIT"),
    ("qt6-base", "LicenseRef-Qt-Commercial"), ("qt6-base", "Qt-GPL-exception-1.0"),
    ("qt6-declarative", "LicenseRef-Qt-Commercial"), ("qt6-declarative", "Qt-GPL-exception-1.0"),
    ("qt6-svg", "LicenseRef-Qt-Commercial"), ("qt6-svg", "Qt-GPL-exception-1.0"),
    ("qt6-tools", "LicenseRef-Qt-Commercial"), ("qt6-tools", "Qt-GPL-exception-1.0"),
    ("qt6-translations", "LicenseRef-Qt-Commercial"), ("qt6-translations", "Qt-GPL-exception-1.0"),
    ("qt6-virtualkeyboard", "LicenseRef-Qt-Commercial"), ("qt6-virtualkeyboard", "Qt-GPL-exception-1.0"),
    ("qt6-wayland", "LicenseRef-Qt-Commercial"), ("qt6-wayland", "Qt-GPL-exception-1.0"),
    ("qt6-websockets", "LicenseRef-Qt-Commercial"), ("qt6-websockets", "Qt-GPL-exception-1.0"),
    ("qt6ct", "BSD-2-Clause"),
    ("qtkeychain-qt6", "BSD-3-Clause"),
    ("rav1e", "BSD-2-Clause"),
    ("sdl2-compat", "Zlib"),
    ("sdl3", "Zlib"),
    ("snappy", "BSD-3-Clause"),
    ("sndio", "ISC"),
    ("speex", "BSD-3-Clause"),
    ("svt-av1", "BSD-3-Clause"), ("svt-av1", "LicenseRef-AOMPL-1.0"),
    ("tpm2-tss", "BSD-2-Clause"),
    ("util-linux-libs", "BSD-2-Clause"), ("util-linux-libs", "BSD-3-Clause"), ("util-linux-libs", "BSD-4-Clause-UC"), ("util-linux-libs", "ISC"),
    ("vapoursynth", "OFL-1.1"),
    ("vmaf", "BSD-2-Clause-Patent"),
    ("wayland", "MIT"),
    ("xcb-util", "X11-distribute-modifications-variant"),
    ("xcb-util-cursor", "MIT"),
    ("xcb-util-image", "X11-distribute-modifications-variant"),
    ("xcb-util-keysyms", "X11-distribute-modifications-variant"),
    ("xcb-util-renderutil", "HPND-sell-variant"), ("xcb-util-renderutil", "X11-distribute-modifications-variant"),
    ("xcb-util-wm", "X11-distribute-modifications-variant"),
    ("xkeyboard-config", "LicenseRef-xkeyboard-config"),
    ("zlib", "Zlib"),
    ("zstd", "BSD-3-Clause"),
}
# A package's notice in /usr/share/licenses that is a link to a file the image does not extract (NoExtract usr/share/doc/*), with the patterns of the bundled files the reason applies to
DANGLING = {
    "xz": ({"lib/liblzma.so.*"}, "only liblzma is bundled, which is 0BSD and asks for no notice"),
    "systemd": ({"share/mime/*"}, "only its MIME definitions are bundled, in the database; the missing MIT-0 text asks for no notice"),
}


def uncovered(files: set[str], patterns: set[str]) -> set[str]:
    """The files no pattern matches."""
    return {f for f in files if not any(fnmatch.fnmatchcase(f, p) for p in patterns)}


class BundleError(Exception):
    pass


UNKNOWN_LIMIT = 100


def unreviewed(name: str, lacking: list[str]) -> list[str]:
    """The licenses without a text of their own that OWN_NOTICES_ONLY does not allow for the package."""
    return [license_id for license_id in lacking if (name, license_id) not in OWN_NOTICES_ONLY]


def candidates(relative: str) -> list[str]:
    """The system path an AppDir file was copied from."""
    if relative.startswith("lib/qt6/translations/"):
        return ["/usr/share/qt6/translations/" + relative.removeprefix("lib/qt6/translations/")]
    if relative.startswith(("lib/", "share/")):
        return ["/usr/" + relative]
    if relative.startswith("etc/"):
        return ["/" + relative]
    if relative.startswith("bin/"):
        return ["/usr/" + relative]
    return []


def known(relative: str) -> str | None:
    for pattern, owner in KNOWN:
        if fnmatch.fnmatchcase(relative, pattern):
            return owner
    return None


def expressions(field: list[str]) -> list[str]:
    """pacman's license field as expressions that all apply: one per line, unless a line is a bare operator (a PKGBUILD that wrote license=('A' 'OR' 'B')), which makes the lines one expression."""
    return [" ".join(field)] if any(line in ("AND", "OR") for line in field) else field


def alternatives(expression: str) -> list[list[str]]:
    """The license ids one may comply with instead of each other, for one expression: the operands of an OR, each the ids it joins with AND. An exception (WITH) only adds a permission and needs no text. Parentheses are refused: no bundled package uses them, and reading them as plain operators would choose wrongly."""
    if "(" in expression or ")" in expression:
        raise BundleError(f"a license expression with parentheses, which bundled_licenses.py does not read: {expression}")
    result: list[list[str]] = [[]]
    skip = False
    for token in expression.split():
        if skip:
            skip = False
        elif token == "WITH":
            skip = True
        elif token == "OR":
            result.append([])
        elif token != "AND":
            result[-1].append(LEGACY.get(token, token))
    return [ids for ids in result if ids]


def text_of(license_id: str) -> Path | None:
    for path in (SPDX / f"{license_id}.txt", SPDX / "exceptions" / f"{license_id}.txt"):
        if path.is_file():
            return path
    return None


def packaging_url(base: str, version: str) -> str:
    # Arch tags the packaging repositories with the version, the epoch's colon written as a dash
    return f"{PACKAGING}/{base}/-/tree/{version.replace(':', '-')}"


def read_desc(name: str, version: str) -> dict[str, list[str]]:
    fields: dict[str, list[str]] = {}
    key = None
    for line in (PACMAN_DB / f"{name}-{version}" / "desc").read_text(encoding="utf-8").splitlines():
        if re.fullmatch(r"%[A-Z]+%", line):
            key = line.strip("%")
            fields[key] = []
        elif line and key:
            fields[key].append(line)
    return fields


def parse_owners(output: str) -> dict[str, tuple[str, str]]:
    """pacman -Qo's lines as the package name and version owning each path, by the path with its links resolved (the same file can be named through a linked folder)."""
    found: dict[str, tuple[str, str]] = {}
    for line in output.splitlines():
        match = re.fullmatch(r"(.+) is owned by (\S+) (\S+)", line)
        if match:
            found[os.path.realpath(match.group(1))] = (match.group(2), match.group(3))
    return found


def owners(paths: list[str]) -> dict[str, tuple[str, str]]:
    found: dict[str, tuple[str, str]] = {}
    for start in range(0, len(paths), 500):
        # pacman's messages are parsed: keep them in English
        result = subprocess.run(["pacman", "-Qo", *paths[start:start + 500]], capture_output=True, text=True, env={**os.environ, "LC_ALL": "C"})
        found |= parse_owners(result.stdout)
    return found


def installed(name: str) -> str:
    result = subprocess.run(["pacman", "-Q", name], capture_output=True, text=True, env={**os.environ, "LC_ALL": "C"})
    if result.returncode:
        raise BundleError(f"pacman -Q {name}: {result.stderr.strip()}")
    return result.stdout.split()[1]


def trace(appdir: Path, built: dict[str, str]) -> dict[str, dict[str, set[str]]]:
    """For each package the AppDir's files come from, its version and those files; "tools" and "Kinefin" hold the files traced to KNOWN, and a component of BUILT has the version the build passed."""
    sharun = os.stat(appdir / "sharun")
    files = sorted(p.relative_to(appdir).as_posix() for p in appdir.rglob("*") if p.is_file() and not p.is_symlink())
    by_package: dict[str, dict[str, set[str]]] = {}

    def add(name: str, version: str, relative: str) -> None:
        by_package.setdefault(name, {"version": {version}, "files": set()})["files"].add(relative)

    pending = []
    for relative in files:
        info = os.stat(appdir / relative)
        if (info.st_dev, info.st_ino) == (sharun.st_dev, sharun.st_ino):
            add("tools", "", relative)  # sharun, linked under the name of every binary it starts
        else:
            pending.append(relative)
    paths = {relative: [c for c in candidates(relative) if os.path.lexists(c)] for relative in pending}
    found = owners(sorted({c for cands in paths.values() for c in cands}))
    unknown = []
    for relative in pending:
        owner = next((found[os.path.realpath(c)] for c in paths[relative] if os.path.realpath(c) in found), None)
        if owner:
            add(owner[0], owner[1], relative)
            continue
        kind = known(relative)
        if kind is None:
            unknown.append(relative)
        elif kind == "mime":
            for name, version in sorted(set(owners(sorted(str(p) for p in MIME_PACKAGES.glob("*.xml"))).values())):
                add(name, version, relative)
        elif kind in ("Kinefin", "tools"):
            add(kind, "", relative)
        elif kind in BUILT:
            if kind not in built:
                raise BundleError(f"{relative} is part of {kind}, whose version the build did not pass")
            add(kind, built[kind], relative)
        else:
            add(kind, installed(kind), relative)
    if unknown:
        raise BundleError("files no package installed and KNOWN does not explain: " + ", ".join(unknown[:UNKNOWN_LIMIT]) + (" ..." if len(unknown) > UNKNOWN_LIMIT else ""))
    return by_package


def own_notices(name: str, files: set[str]) -> tuple[Path | None, list[Path]]:
    """The package's notice folder (resolved, so packages that link it to another's share one) and its files; a dangling link fails unless DANGLING covers it."""
    own = LICENSES / name
    if not own.exists() and not own.is_symlink():
        return None, []
    folder = own.resolve()
    entries = sorted(folder.rglob("*")) if folder.is_dir() else []
    dangling = [p for p in entries if p.is_symlink() and not p.exists()]
    if dangling:
        allowed, _ = DANGLING.get(name, (set(), ""))
        if not allowed or uncovered(files, allowed):
            raise BundleError(f"{name}: its notices {', '.join(p.name for p in dangling)} are links to files the image does not have: review them and add the package to DANGLING")
    return folder, [p for p in entries if p.is_file()]


def describe(name: str, version: str) -> tuple[list[str], str, str, str]:
    """The licenses (as pacman's field would list them), upstream, source address and base package name of a package or of a component of BUILT."""
    if name in BUILT:
        license_id, upstream, source = BUILT[name]
        return [license_id], upstream, source.format(version=version), name
    desc = read_desc(name, version)
    base = desc.get("BASE", [name])[0]
    return expressions(desc.get("LICENSE", [])), desc.get("URL", ["-"])[0], packaging_url(base, version), base


def bundle(appdir: Path, built: dict[str, str]) -> int:
    by_package = trace(appdir, built)
    out = appdir / "share/licenses" / APP / "bundled"
    if out.exists():
        shutil.rmtree(out)
    (out / "spdx").mkdir(parents=True)
    shutil.copy(HERE / "appimage-tools.txt", out / "TOOLS.txt")
    rows, missing, only_own = [], [], []
    copied: dict[Path, str] = {}
    for name in sorted(set(by_package) - {"Kinefin", "tools"}):
        version = min(by_package[name]["version"])
        files = by_package[name]["files"]
        field, upstream, source, _ = describe(name, version)
        folder, own_files = own_notices(name, files)
        notices = None
        if own_files:
            if folder in copied:
                notices = copied[folder]
            else:
                notices = copied[folder] = name
                for path in own_files:
                    target = out / name / path.relative_to(folder)
                    target.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(path, target)
        if not field:
            missing.append(f"{name} (no license declared)")
        for expression in field:
            for ids in alternatives(expression):
                texts = [text_of(i) for i in ids]
                lacking = [i for i, t in zip(ids, texts) if t is None and i not in NO_TEXT and not (name, i) in REVIEWED]
                for license_id in ids:
                    if (name, license_id) in REVIEWED and uncovered(files, REVIEWED[(name, license_id)][0]):
                        raise BundleError(f"{name}: REVIEWED covers {license_id} for {sorted(REVIEWED[(name, license_id)][0])}, but the AppImage also bundles {sorted(uncovered(files, REVIEWED[(name, license_id)][0]))[:5]}")
                for text in texts:
                    if text:
                        shutil.copyfile(text, out / "spdx" / text.name)
                if not lacking:
                    break
                if own_files and not unreviewed(name, lacking):
                    only_own.extend(f"{name} ({license_id})" for license_id in lacking)
                    break
            else:
                missing.append(f"{name} ({expression})")
        rows.append(f"{name} {version}\n  licenses: {' | '.join(field) or '(none declared)'}\n  upstream: {upstream}\n  source: {source}" + (f"\n  notices: {notices}/" if notices else ""))
    if missing:
        raise BundleError("no license text for: " + ", ".join(missing))
    head = [
        "Libraries, plugins and data that the Kinefin AppImage bundles, taken from Arch Linux packages when the AppImage was built, libmpv, which the build compiles from the mpv source that the Flatpak manifest pins, and FFmpeg, which it compiles from the release tarball it pins (configured with OpenSSL, x264 and the libraries listed in build-appimage.sh, GPL version 3 or later, never nonfree). The libraries are separate files inside the AppImage (--appimage-extract) and can be replaced.",
        "",
        "Each entry has: the package and its version; licenses: as the Arch packager declared them, the lines of that field separated by | (the field does not say whether separate lines mean AND or OR, so Kinefin ships the text of each); upstream: the project's address; source: the Arch Linux packaging repository at that version, whose PKGBUILD names the upstream source and holds the patches applied (makepkg builds the package from it; https://archive.archlinux.org/ keeps the built package), or for libmpv the source archive that was built, unpatched; notices: the folder next to this file with the package's own notices. The texts of the GPL, LGPL, MPL and Apache licenses named are in spdx/; the MIT, BSD and other notices, with their copyright lines, are in the packages' folders.",
        "",
        f"Written offer: for three years from the date of the Kinefin release this AppImage belongs to, its maintainer will give anyone who asks the complete corresponding source code of the GPL and LGPL parts listed here, at no charge beyond the cost of the medium. Ask at {ISSUES}. The source of Kinefin itself, with the mpvqt renderer compiled into it, is the tagged release at https://github.com/the-beper/Kinefin.",
        "",
        "TOOLS.txt lists what quick-sharun adds besides the packages.",
        "",
    ]
    (out / "PACKAGES.txt").write_text("\n".join(head) + "\n" + "\n\n".join(rows) + "\n", encoding="utf-8")
    print(f"bundled_licenses: {len(rows)} packages, {len(list((out / 'spdx').iterdir()))} license texts in {out.relative_to(appdir)}")
    if only_own:
        print("bundled_licenses: covered by the package's own notices, as OWN_NOTICES_ONLY allows: " + "; ".join(only_own))
    return 0


def main() -> int:
    built = dict(argument.split("=", 1) for argument in sys.argv[2:] if "=" in argument)
    if len(sys.argv) < 2 or len(built) != len(sys.argv) - 2 or not set(built) <= set(BUILT):
        print("usage: bundled_licenses.py APPDIR [NAME=VERSION ...] (a NAME of BUILT)", file=sys.stderr)
        return 2
    try:
        return bundle(Path(sys.argv[1]), built)
    except (BundleError, OSError) as error:
        print(f"bundled_licenses: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
