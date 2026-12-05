# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline regression tests for shared KDE Flatpak runtime pins."""

from __future__ import annotations

from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest


SOURCE = Path(__file__).resolve().parents[2]
FILES = (
    "build/flatpak/runtime-pins.conf",
    "build/flatpak/build-flatpak.sh",
    "build/flatpak/test-flatpak.sh",
    "build/flatpak/io.github.the_beper.Kinefin.yml",
    "build/release/verify_runtime_pins.py",
    "build/appimage/image.conf",
)
PIN_FILE, BUILD, SMOKE, MANIFEST, VERIFIER, IMAGE_FILE = FILES
ARCHES = ("x86_64", "aarch64")
COMMIT_KEYS = tuple(f"{name}_{arch}" for arch in ARCHES for name in ("sdk_commit", "platform_commit"))
# The lines of build-flatpak.sh and test-flatpak.sh that pick the commits of the host's arch, from the first to the last
SELECTION = re.compile(r"^arch=\$\(flatpak --default-arch\)\n.*?has no runtime commits for \$arch.*?\n", re.MULTILINE | re.DOTALL)


def selection_of(script: str) -> str:
    found = SELECTION.findall(script)
    if len(found) != 1:
        raise AssertionError(f"{len(found)} pin selections in the script")
    return found[0]


class RuntimePinsTest(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "test checkout"
        for file in FILES:
            output = self.root / file
            output.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(SOURCE / file, output)

    def run_verify(self) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [sys.executable, "-I", str(self.root / VERIFIER)],
            cwd=self.root.parent, capture_output=True, text=True, timeout=10, check=False,
        )

    def change(self, file: str, old: str, new: str) -> None:
        target = self.root / file
        text = target.read_text(encoding="utf-8")
        self.assertIn(old, text)
        target.write_text(text.replace(old, new), encoding="utf-8")

    def assert_fails(self, message: str) -> None:
        result = self.run_verify()
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn(message, result.stderr)

    def test_shared_pins_validate_from_another_directory(self) -> None:
        result = self.run_verify()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("org.kde.Sdk//6.11", result.stdout)
        self.assertIn("org.kde.Platform//6.11", result.stdout)

    def test_shell_loads_the_shared_immutable_pins(self) -> None:
        script = '. "$1"; printf "%s\\n" "$sdk" "$platform"' + "".join(f' "${key}"' for key in COMMIT_KEYS) + ' "$flatpak_image_sha256"'
        result = subprocess.run(
            ["sh", "-eu", "-c", script, "sh", str(self.root / PIN_FILE)],
            capture_output=True, text=True, timeout=10, check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        refs = result.stdout.splitlines()
        self.assertEqual(refs[:2], ["org.kde.Sdk//6.11", "org.kde.Platform//6.11"])
        self.assertEqual(len(refs), 2 + len(COMMIT_KEYS) + 1)
        for commit in refs[2:]:
            self.assertEqual(len(commit), 64)
            self.assertEqual(commit, commit.lower())
        # OSTree commits are per arch: a pin copied to the other arch is a mistake
        self.assertEqual(len(set(refs[2:])), len(refs) - 2)

    def test_every_arch_has_its_two_runtime_commits(self) -> None:
        original = (self.root / PIN_FILE).read_text(encoding="utf-8")
        for key in COMMIT_KEYS:
            with self.subTest(key=key):
                line = next(line for line in original.splitlines(keepends=True) if line.startswith(f"{key}="))
                (self.root / PIN_FILE).write_text(original.replace(line, ""), encoding="utf-8")
                self.assert_fails(f"missing keys: {key}")

    def test_the_single_arch_keys_and_unknown_arches_are_rejected(self) -> None:
        original = (self.root / PIN_FILE).read_text(encoding="utf-8")
        for key in ("sdk_commit", "platform_commit", "sdk_commit_riscv64", "platform_commit_i386", "flatpak_image_sha256_aarch64"):
            with self.subTest(key=key):
                (self.root / PIN_FILE).write_text(original + f"{key}=" + "c" * 64 + "\n", encoding="utf-8")
                self.assert_fails(f"unknown runtime-pins.conf key: {key}")

    def test_invalid_sha256s_fail_closed(self) -> None:
        original = (self.root / PIN_FILE).read_text(encoding="utf-8")
        for key in (*COMMIT_KEYS, "flatpak_image_sha256"):
            old = next(line for line in original.splitlines() if line.startswith(f"{key}="))
            for bad in ("fedora45", "a" * 63, "a" * 65, "A" * 64, "0" * 64, "z" * 64):
                with self.subTest(key=key, bad=bad):
                    (self.root / PIN_FILE).write_text(original.replace(old, f"{key}=" + bad), encoding="utf-8")
                    self.assert_fails(f"{key} must be a nonzero lowercase SHA-256")

    def test_image_digest_is_a_bare_hex_pin(self) -> None:
        original = (self.root / PIN_FILE).read_text(encoding="utf-8")
        old = "flatpak_image_sha256=" + original.split("flatpak_image_sha256=", 1)[1].splitlines()[0]
        digest = old.split("=", 1)[1]
        for bad in ("sha256:" + digest, "ghcr.io/the-beper/kinefin-flatpak@sha256:" + digest, f'"{digest}"'):
            with self.subTest(bad=bad):
                (self.root / PIN_FILE).write_text(original.replace(old, "flatpak_image_sha256=" + bad), encoding="utf-8")
                self.assert_fails("invalid runtime-pins.conf assignment")

    def test_missing_or_duplicate_image_digest_fails_closed(self) -> None:
        original = (self.root / PIN_FILE).read_text(encoding="utf-8")
        line = next(line for line in original.splitlines(keepends=True) if line.startswith("flatpak_image_sha256="))
        (self.root / PIN_FILE).write_text(original.replace(line, ""), encoding="utf-8")
        self.assert_fails("missing keys: flatpak_image_sha256")
        (self.root / PIN_FILE).write_text(original + "flatpak_image_sha256=" + "b" * 64 + "\n", encoding="utf-8")
        self.assert_fails("duplicate runtime-pins.conf key: flatpak_image_sha256")

    def test_the_appimage_image_pin_is_one_nonzero_digest_and_nothing_else(self) -> None:
        original = (self.root / IMAGE_FILE).read_text(encoding="utf-8")
        digest = re.search(r"(?m)^appimage_image_sha256=([0-9a-f]{64})$", original).group(1)
        # What pull-pinned-image.sh sources: nothing but comments, blank lines and the one assignment
        for text, message in (
            (original.replace(digest, "0" * 64), "must be a nonzero lowercase SHA-256"),
            (original.replace(digest, "A" * 64), "must be a nonzero lowercase SHA-256"),
            (original.replace(digest, digest[:63]), "must be a nonzero lowercase SHA-256"),
            (original.replace(digest, "arch"), "must be a nonzero lowercase SHA-256"),
            (original.replace(digest, "sha256:" + digest), "invalid image.conf assignment"),
            (original.replace(digest, f'"{digest}"'), "invalid image.conf assignment"),
            (original.replace(digest, f"{digest} --tls-verify=false"), "invalid image.conf assignment"),
            (original.replace(digest, "$(rm -rf anything)"), "invalid image.conf assignment"),
            (original + f"appimage_image_sha256={'b' * 64}\n", "duplicate image.conf key: appimage_image_sha256"),
            (original + "flatpak_image_sha256=" + "b" * 64 + "\n", "unknown image.conf key: flatpak_image_sha256"),
            (original + "other=anything\n", "unknown image.conf key: other"),
            (original + "export appimage_image_sha256=" + "b" * 64 + "\n", "invalid image.conf assignment"),
            (original + "; echo dangerous\n", "invalid image.conf assignment"),
            (original.replace(f"appimage_image_sha256={digest}\n", ""), "image.conf is missing the key appimage_image_sha256"),
        ):
            with self.subTest(message=message, text=text.splitlines()[-1]):
                (self.root / IMAGE_FILE).write_text(text, encoding="utf-8")
                self.assert_fails(message)
        (self.root / IMAGE_FILE).write_text(original, encoding="utf-8")
        self.assertEqual(self.run_verify().returncode, 0)

    def test_duplicate_unknown_and_unsafe_shell_assignments_are_rejected(self) -> None:
        original = (self.root / PIN_FILE).read_text(encoding="utf-8")
        for extra, message in (
            ("sdk=org.kde.Sdk//6.11\n", "duplicate"),
            ("other=anything\n", "unknown"),
            ("sdk=$(rm -rf anything)\n", "invalid"),
            ("export sdk=org.kde.Sdk//6.11\n", "invalid"),
            ("# extra harmless comment\n; echo dangerous\n", "invalid"),
        ):
            with self.subTest(extra=extra):
                (self.root / PIN_FILE).write_text(original + extra, encoding="utf-8")
                self.assert_fails(message)

    def test_missing_pin_fails_closed(self) -> None:
        original = (self.root / PIN_FILE).read_text(encoding="utf-8")
        removed = next(line for line in original.splitlines(keepends=True) if line.startswith("platform_commit_aarch64="))
        (self.root / PIN_FILE).write_text(original.replace(removed, ""), encoding="utf-8")
        self.assert_fails("missing keys: platform_commit_aarch64")

    def test_sdk_and_platform_refs_must_match_manifest(self) -> None:
        for key in ("sdk", "platform"):
            with self.subTest(key=key):
                original = (self.root / PIN_FILE).read_text(encoding="utf-8")
                (self.root / PIN_FILE).write_text(original.replace(f"{key}=org.kde.", f"{key}=org.gnome."), encoding="utf-8")
                self.assert_fails(f"{key} pin")
                (self.root / PIN_FILE).write_text(original, encoding="utf-8")

    def test_manifest_runtime_upgrade_requires_corresponding_pin_upgrade(self) -> None:
        self.change(MANIFEST, 'runtime-version: "6.11"', 'runtime-version: "6.12"')
        self.assert_fails("does not match manifest")

    def test_missing_duplicate_or_wrong_manifest_fields_are_rejected(self) -> None:
        original = (self.root / MANIFEST).read_text(encoding="utf-8")
        for old, new, message in (
            ("runtime: org.kde.Platform\n", "", "exactly one top-level runtime"),
            ("sdk: org.kde.Sdk\n", "sdk: org.kde.Sdk\nsdk: org.kde.Sdk\n", "exactly one top-level sdk"),
            ("sdk: org.kde.Sdk\n", "sdk: org.gnome.Sdk\n", "must use the KDE Platform and SDK"),
            ('runtime-version: "6.11"\n', 'runtime-version: "latest"\n', "invalid Flatpak runtime-version"),
        ):
            with self.subTest(old=old, new=new):
                (self.root / MANIFEST).write_text(original.replace(old, new), encoding="utf-8")
                self.assert_fails(message)

    def test_build_and_smoke_must_source_shared_pins(self) -> None:
        source = '. "$(dirname "$0")/runtime-pins.conf"'
        for file, name in ((BUILD, "build-flatpak.sh"), (SMOKE, "test-flatpak.sh")):
            with self.subTest(file=file):
                original = (self.root / file).read_text(encoding="utf-8")
                self.change(file, source, "# runtime pins accidentally removed")
                self.assert_fails(f"{name} must source")
                (self.root / file).write_text(original, encoding="utf-8")
                self.change(file, source, source + "\n" + source)
                self.assert_fails(f"{name} must source")
                (self.root / file).write_text(original, encoding="utf-8")

    def test_smoke_must_read_only_mount_the_pins(self) -> None:
        mount = '-v "$root/build/flatpak/runtime-pins.conf:/runtime-pins.conf:ro"'
        self.change(SMOKE, mount, '-v "$root/build/flatpak/runtime-pins.conf:/runtime-pins.conf"')
        self.assert_fails("read-only")

    def test_no_script_may_shadow_the_shared_pins(self) -> None:
        for file, anchor in ((BUILD, "pin() {"), (SMOKE, "assert_pin() {")):
            for key in ("sdk_commit", "sdk_commit_x86_64", "platform_commit_aarch64", "flatpak_image_sha256"):
                for prefix in ("", "    ", "export "):
                    with self.subTest(file=file, key=key, prefix=prefix):
                        original = (self.root / file).read_text(encoding="utf-8")
                        self.change(file, anchor, f"{prefix}{key}=" + "1" * 64 + "\n" + anchor)
                        self.assert_fails("duplicate hard-coded")
                        (self.root / file).write_text(original, encoding="utf-8")

    def test_all_shell_files_are_valid_posix_syntax(self) -> None:
        result = subprocess.run(
            ["sh", "-n", *(str(self.root / path) for path in (PIN_FILE, BUILD, SMOKE))],
            capture_output=True, text=True, timeout=10, check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_build_and_smoke_source_the_shared_pins(self) -> None:
        self.assertIn('pinned "$sdk" "$sdk_pin"', (SOURCE / BUILD).read_text(encoding="utf-8"))
        self.assertIn('pinned "$platform" "$platform_pin"', (SOURCE / BUILD).read_text(encoding="utf-8"))
        self.assertIn('assert_pin "$sdk" "$sdk_pin"', (SOURCE / SMOKE).read_text(encoding="utf-8"))
        self.assertIn('assert_pin "$platform" "$platform_pin"', (SOURCE / SMOKE).read_text(encoding="utf-8"))

    def test_build_and_smoke_select_the_pins_alike_after_sourcing_them(self) -> None:
        build, smoke = ((SOURCE / file).read_text(encoding="utf-8") for file in (BUILD, SMOKE))
        self.assertEqual(selection_of(build), selection_of(smoke))
        source = '. "$(dirname "$0")/runtime-pins.conf"'
        for script in (build, smoke):
            self.assertLess(script.index(source), script.index(selection_of(script)))
        self.assertIn('flatpak build-bundle --arch="$arch" "$repo" "dist/Kinefin-$arch.flatpak"', build)
        self.assertIn('--arch "$arch"', smoke)

    def select(self, arch: str) -> subprocess.CompletedProcess[str]:
        """Runs the selection of build-flatpak.sh after the pin file under a flatpak that reports this arch; the container branch of the script plays no part"""
        bin_dir = self.root.parent / "bin"
        bin_dir.mkdir(exist_ok=True)
        fake = bin_dir / "flatpak"
        fake.write_text('#!/bin/sh\n[ "$1" = --default-arch ] || exit 64\nprintf "%s\\n" "$FLATPAK_TEST_ARCH"\n', encoding="ascii")
        fake.chmod(0o755)
        script = '. "$1"\n' + selection_of((SOURCE / BUILD).read_text(encoding="utf-8")) + 'printf "%s %s\\n" "$sdk_pin" "$platform_pin"\n'
        return subprocess.run(
            ["sh", "-eu", "-c", script, "sh", str(self.root / PIN_FILE)],
            env={"PATH": f"{bin_dir}:/usr/bin:/bin", "FLATPAK_TEST_ARCH": arch},
            capture_output=True, text=True, timeout=10, check=False,
        )

    def test_the_pins_of_the_detected_arch_are_selected(self) -> None:
        pins = (self.root / PIN_FILE).read_text(encoding="utf-8")
        for arch in ARCHES:
            with self.subTest(arch=arch):
                result = self.select(arch)
                self.assertEqual(result.returncode, 0, result.stderr)
                wanted = [re.search(rf"^{name}_{arch}=(\S+)$", pins, re.MULTILINE).group(1) for name in ("sdk_commit", "platform_commit")]
                self.assertEqual(result.stdout.split(), wanted)

    def test_an_arch_without_pins_or_an_odd_name_stops_the_script(self) -> None:
        for arch, message in (("riscv64", "has no runtime commits for riscv64"), ("", "unexpected Flatpak arch"),
                              ("x86_64; touch pwned", "unexpected Flatpak arch"), ("X86_64", "unexpected Flatpak arch"),
                              ("x86_64}", "unexpected Flatpak arch")):
            with self.subTest(arch=arch):
                result = self.select(arch)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)
                self.assertEqual(result.stdout, "")


if __name__ == "__main__":
    unittest.main()
