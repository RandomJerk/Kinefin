# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline regression tests for the self-reported release build record."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "build" / "release"))
import create_provenance as sut  # noqa: E402

X86, ARM, APPIMAGE, ZSYNC = (artifact.name for artifact in sut.publisher.ARTIFACTS)
IMAGE_X86 = "sha256:" + "b" * 64
IMAGE_ARM = "sha256:" + "d" * 64
IMAGE_APP = "sha256:" + "e" * 64
FLATPAK_REPOSITORY = "ghcr.io/the-beper/kinefin-flatpak"
APPIMAGE_REPOSITORY = "ghcr.io/the-beper/kinefin-appimage"


class ReleaseProvenanceTest(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.x86 = self.root / X86
        self.arm = self.root / ARM
        self.x86.write_bytes(b"test flatpak\n" * 100)
        self.arm.write_bytes(b"test arm flatpak\n" * 100)
        self.appimage = self.root / APPIMAGE
        self.zsync = self.root / ZSYNC
        self.appimage.write_bytes(b"test appimage\n" * 100)
        self.zsync.write_bytes(b"test zsync\n" * 10)
        self.output = self.root / "PROVENANCE.json"
        self.kwargs = {
            "tag": "v1.2.3",
            "commit": "a" * 40,
            "repository": "the-beper/Kinefin",
            "run_id": "12345",
            "artifacts": [self.entry(self.x86, IMAGE_X86), self.entry(self.arm, IMAGE_ARM),
                          self.entry(self.appimage, IMAGE_APP), self.entry(self.zsync, IMAGE_APP)],
            "output": self.output,
        }

    @staticmethod
    def entry(path: Path, image: str, sha: str | None = None) -> tuple[Path, str, str]:
        return path, sha or hashlib.sha256(path.read_bytes()).hexdigest(), image

    def sha(self, path: Path) -> str:
        return hashlib.sha256(path.read_bytes()).hexdigest()

    def create(self, **overrides: object) -> dict:
        return sut.create(**(self.kwargs | overrides))

    def test_generates_deterministic_and_reproducible_record(self) -> None:
        result = self.create()
        self.assertEqual(result["source"], {"tag": "v1.2.3", "commit": "a" * 40})
        self.assertEqual(result["artifacts"], [
            {"name": X86, "sha256": self.sha(self.x86), "size": self.x86.stat().st_size,
             "image": FLATPAK_REPOSITORY + "@" + IMAGE_X86},
            {"name": ARM, "sha256": self.sha(self.arm), "size": self.arm.stat().st_size,
             "image": FLATPAK_REPOSITORY + "@" + IMAGE_ARM},
            {"name": APPIMAGE, "sha256": self.sha(self.appimage), "size": self.appimage.stat().st_size,
             "image": APPIMAGE_REPOSITORY + "@" + IMAGE_APP},
            {"name": ZSYNC, "sha256": self.sha(self.zsync), "size": self.zsync.stat().st_size,
             "image": APPIMAGE_REPOSITORY + "@" + IMAGE_APP},
        ])
        self.assertEqual(result["build"], {"github_run_id": "12345"})
        self.assertEqual(result["repository"], "the-beper/Kinefin")
        self.assertEqual(result["schema_version"], 2)
        contents = self.output.read_bytes()
        self.assertTrue(contents.endswith(b"\n"))
        self.assertEqual(json.loads(contents), result)
        self.assertEqual(self.create(), result)
        self.assertEqual(contents, self.output.read_bytes())

    def test_the_order_of_the_arguments_does_not_change_the_record(self) -> None:
        first = self.create()
        contents = self.output.read_bytes()
        self.output.unlink()
        self.assertEqual(self.create(artifacts=self.kwargs["artifacts"][::-1]), first)
        self.assertEqual(self.output.read_bytes(), contents)

    def test_records_release_candidate_tags(self) -> None:
        for tag in ("v1.2.3-rc.1", "v10.0.0-rc.12"):
            with self.subTest(tag=tag):
                self.output.unlink(missing_ok=True)
                result = self.create(tag=tag)
                self.assertEqual(result["source"], {"tag": tag, "commit": "a" * 40})
                self.assertEqual(json.loads(self.output.read_bytes())["source"]["tag"], tag)
        self.assertIs(sut.TAG_RE, sut.verify_release.TAG)

    def test_rejects_invalid_source_metadata(self) -> None:
        invalid = (
            ("tag", "v1.2.03"), ("tag", "v1.2.3-rc1"), ("tag", "v1.2.3-rc.0"), ("tag", "v1.2.3-rc.01"),
            ("tag", "v1.2.3-rc.1\n"), ("tag", "v1.2.3-beta.1"),
            ("commit", "abc"), ("commit", "0" * 40),
            ("repository", "a/b/other"), ("repository", "../other"),
            ("run_id", "0"), ("run_id", "../123"),
        )
        for key, value in invalid:
            with self.subTest(key=key, value=value):
                with self.assertRaises(sut.ProvenanceError):
                    self.create(**{key: value})
                self.assertFalse(self.output.exists())

    def test_rejects_unpinned_images_per_artifact(self) -> None:
        for value in ("", "sha256:" + "a" * 63, "sha256:" + "0" * 64, "sha256:" + "A" * 64, "fedora45"):
            for position in range(4):
                with self.subTest(image_digest=value, artifact=position):
                    artifacts = list(self.kwargs["artifacts"])
                    artifacts[position] = (*artifacts[position][:2], value)
                    with self.assertRaisesRegex(sut.ProvenanceError, "image digest"):
                        self.create(artifacts=artifacts)
        self.assertFalse(self.output.exists())

    def test_rejects_a_wrong_hash_of_either_artifact(self) -> None:
        for value in ("", "0" * 64, "f" * 64, "not-a-sha"):
            for position, path in enumerate((self.x86, self.arm, self.appimage, self.zsync)):
                with self.subTest(expected_sha256=value, artifact=position):
                    artifacts = list(self.kwargs["artifacts"])
                    artifacts[position] = (path, value, artifacts[position][2])
                    with self.assertRaises(sut.ProvenanceError):
                        self.create(artifacts=artifacts)
        self.assertFalse(self.output.exists())

    def test_the_artifacts_must_be_exactly_the_release_set(self) -> None:
        extra = self.root / "Kinefin-extra.flatpak"
        extra.write_bytes(b"extra")
        first, second, third, fourth = self.kwargs["artifacts"]
        for label, artifacts in (
            ("missing", [first]),
            ("no AppImage", [first, second]),
            ("no zsync", [first, second, third]),
            ("none", []),
            ("extra", [first, second, third, fourth, self.entry(extra, IMAGE_X86)]),
            ("duplicate", [first, first, third, fourth]),
            ("renamed", [first, second, self.entry(extra, IMAGE_APP), fourth]),
        ):
            with self.subTest(label):
                with self.assertRaisesRegex(sut.ProvenanceError, "must be exactly"):
                    self.create(artifacts=artifacts)
        self.assertFalse(self.output.exists())

    def test_a_new_table_entry_is_recorded_without_other_changes(self) -> None:
        extra = self.root / "Kinefin-extra.bin"
        extra.write_bytes(b"another artifact\n")
        table = (*sut.publisher.ARTIFACTS, sut.publisher.Artifact(extra.name, sut.publisher.FLATPAK_IMAGE, "RELEASE_IMAGE_DIGEST_EXTRA"))
        with mock.patch.object(sut.publisher, "ARTIFACTS", table):
            result = self.create(artifacts=[*self.kwargs["artifacts"], self.entry(extra, IMAGE_X86)])
        self.assertEqual([entry["name"] for entry in result["artifacts"]], [X86, ARM, APPIMAGE, ZSYNC, extra.name])
        self.assertEqual(result["artifacts"][-1]["image"], FLATPAK_REPOSITORY + "@" + IMAGE_X86)

    def test_rejects_missing_empty_and_symlink_artifacts(self) -> None:
        for path in (self.x86, self.arm, self.appimage, self.zsync):
            with self.subTest(path=path.name):
                original = path.read_bytes()
                entry = self.entry(path, IMAGE_X86)
                artifacts = [entry if item[0] == path else item for item in self.kwargs["artifacts"]]
                path.unlink()
                with self.assertRaisesRegex(sut.ProvenanceError, "missing"):
                    self.create(artifacts=artifacts)
                path.write_bytes(b"")
                with self.assertRaisesRegex(sut.ProvenanceError, "empty or differs"):
                    self.create(artifacts=artifacts)
                path.unlink()
                outside = self.root / "outside.flatpak"
                outside.write_bytes(original)
                path.symlink_to(outside)
                with self.assertRaisesRegex(sut.ProvenanceError, "symlinked"):
                    self.create(artifacts=artifacts)
                path.unlink()
                outside.unlink()
                path.write_bytes(original)
        self.assertFalse(self.output.exists())

    def test_existing_record_may_only_be_reused_verbatim(self) -> None:
        self.create()
        original = self.output.read_bytes()
        with self.assertRaisesRegex(sut.ProvenanceError, "refusing to replace"):
            self.create(run_id="54321")
        self.assertEqual(self.output.read_bytes(), original)
        self.output.unlink()
        self.output.symlink_to(self.x86)
        with self.assertRaisesRegex(sut.ProvenanceError, "regular file"):
            self.create()

    def cli(self, *, arm_sha: str | None = None, only_x86: bool = False) -> subprocess.CompletedProcess[str]:
        args = [
            sys.executable, "-I", str(ROOT / "build" / "release" / "create_provenance.py"),
            "--tag", "v1.2.3", "--commit", "a" * 40,
            "--repository", "the-beper/Kinefin", "--run-id", "12345",
            "--artifact", str(self.x86), self.sha(self.x86), IMAGE_X86,
            "--output", str(self.output),
        ]
        if not only_x86:
            args += ["--artifact", str(self.arm), arm_sha or self.sha(self.arm), IMAGE_ARM,
                     "--artifact", str(self.appimage), self.sha(self.appimage), IMAGE_APP,
                     "--artifact", str(self.zsync), self.sha(self.zsync), IMAGE_APP]
        return subprocess.run(args, capture_output=True, text=True, cwd=self.root, check=False, timeout=10)

    def test_cli_isolated_from_cwd_and_rejects_corrupt_sha(self) -> None:
        completed = self.cli()
        self.assertEqual(completed.returncode, 0, completed.stderr)
        record = json.loads(self.output.read_bytes())
        self.assertEqual(record["schema_version"], 2)
        self.assertEqual([entry["image"] for entry in record["artifacts"]], [
            FLATPAK_REPOSITORY + "@" + IMAGE_X86, FLATPAK_REPOSITORY + "@" + IMAGE_ARM,
            APPIMAGE_REPOSITORY + "@" + IMAGE_APP, APPIMAGE_REPOSITORY + "@" + IMAGE_APP,
        ])
        self.output.unlink()
        completed = self.cli(arm_sha="c" * 64)
        self.assertNotEqual(completed.returncode, 0)
        self.assertIn("differs from the build job SHA256", completed.stderr)
        self.assertFalse(self.output.exists())

    def test_cli_refuses_an_incomplete_set(self) -> None:
        completed = self.cli(only_x86=True)
        self.assertEqual(completed.returncode, 1)
        self.assertIn("must be exactly", completed.stderr)
        self.assertFalse(self.output.exists())

    def test_workflow_gives_the_provenance_every_artifact_with_its_hash_and_image(self) -> None:
        workflow = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
        verify = workflow.split("  verify:\n", 1)[1].split("  publish:\n", 1)[0]
        for name in (X86, ARM, APPIMAGE, ZSYNC):
            self.assertIn(f"--artifact release-assets/{name}", verify)
        # Each file with the digest of the image of its own table entry
        self.assertIn('--artifact release-assets/Kinefin-x86_64.AppImage "$EXPECT_SHA256_APPIMAGE" "$RELEASE_IMAGE_DIGEST_APPIMAGE"', verify)
        self.assertIn('--artifact release-assets/Kinefin-x86_64.AppImage.zsync "$EXPECT_SHA256_ZSYNC" "$RELEASE_IMAGE_DIGEST_APPIMAGE"', verify)
        self.assertIn("python3 -I build/release/create_provenance.py", verify)
        self.assertIn("--commit \"$RELEASE_COMMIT\"", verify)
        self.assertIn("--run-id \"$RELEASE_RUN_ID\"", verify)
        self.assertIn("--output release-assets/PROVENANCE.json", verify)
        self.assertIn("sha256sum Kinefin-x86_64.flatpak Kinefin-aarch64.flatpak Kinefin-x86_64.AppImage Kinefin-x86_64.AppImage.zsync PROVENANCE.json > SHA256SUMS", verify)
        self.assertIn("sha256sum -c --strict SHA256SUMS", verify)
        # The digest output is the one the pull step's script writes after it pulled, not a value of the workflow
        script = (ROOT / "build/release/pull-pinned-image.sh").read_text(encoding="utf-8")
        self.assertIn("digest=sha256:%s", script)
        self.assertIn('>> "$GITHUB_OUTPUT"', script)


if __name__ == "__main__":
    unittest.main()
