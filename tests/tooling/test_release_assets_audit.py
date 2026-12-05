# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline tests for independent Kinefin release asset verification."""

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
import verify_release_assets as sut  # noqa: E402
sys.path.insert(0, str(ROOT / "build" / "release" / "testdata"))
from fake_appimage import elf_with_sections, fake_appimage, update_info, upd_field, zsync_file  # noqa: E402

TAG = "v1.2.3"
LEGACY_TAG = "v0.10.0"
COMMIT = "a" * 40
REPO = "the-beper/Kinefin"
RUN = "123456"
DIGEST = "sha256:" + "b" * 64
OTHER_DIGEST = "sha256:" + "d" * 64
APP_DIGEST = "sha256:" + "e" * 64
X86, ARM, APPIMAGE, ZSYNC = (artifact.name for artifact in sut.publisher.ARTIFACTS)
Error = sut.publisher.ReleasePublishError


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


class AuditFixture(unittest.TestCase):
    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.provenance = self.root / "PROVENANCE.json"
        self.sums = self.root / "SHA256SUMS"
        self.bundle = self.root / X86
        self.bundle.write_bytes(b"pretend Flatpak data" * 100)

    def command(self, *extra: str, tag: str = TAG) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [sys.executable, "-I", str(ROOT / "build/release/verify_release_assets.py"),
             tag, str(self.root), "--commit", COMMIT, *extra],
            capture_output=True, text=True, cwd=self.root, timeout=10,
        )


class LegacySchema1AuditTest(AuditFixture):
    """The set of the releases before the provenance had a list of artifacts: one x86_64 bundle"""

    def setUp(self) -> None:
        super().setUp()
        self.write_metadata()

    def write_sums(self) -> None:
        self.sums.write_text(
            f"{sha(self.bundle)}  {self.bundle.name}\n{sha(self.provenance)}  {self.provenance.name}\n",
            encoding="ascii",
        )

    def write_metadata(self, *, artifact_sha: str | None = None, tag: str = LEGACY_TAG) -> None:
        record = {
            "schema_version": 1,
            "repository": REPO,
            "source": {"tag": tag, "commit": COMMIT},
            "build": {"github_run_id": RUN, "image": "ghcr.io/the-beper/kinefin-flatpak@" + DIGEST},
            "artifact": {
                "name": self.bundle.name,
                "sha256": artifact_sha or sha(self.bundle),
                "size": self.bundle.stat().st_size,
            },
        }
        self.provenance.write_text(json.dumps(record, sort_keys=True) + "\n", encoding="utf-8")
        self.write_sums()

    def command(self, *extra: str, tag: str = LEGACY_TAG) -> subprocess.CompletedProcess[str]:
        return super().command(*extra, tag=tag)

    def audit(self, **kwargs: object) -> dict:
        return sut.verify(self.root, LEGACY_TAG, COMMIT, REPO, **kwargs)

    def test_every_legacy_tag_verifies_with_the_two_line_sums(self) -> None:
        for tag in ("v0.9.0", "v0.9.1", "v0.10.0-rc.1", "v0.10.0"):
            with self.subTest(tag=tag):
                self.write_metadata(tag=tag)
                self.assertEqual(self.sums.read_text(encoding="ascii").count("\n"), 2)
                result = sut.verify(self.root, tag, COMMIT, REPO)
                self.assertEqual((result["schema_version"], list(result["artifacts"]), result["files"]), (1, [X86], 3))

    def test_a_schema_1_set_under_a_tag_above_the_legacy_ones_fails(self) -> None:
        # the sums and the provenance agree with each other and with the tag: only the schema is wrong for it
        for tag in ("v0.10.1-rc.1", "v0.10.1", "v0.11.0", TAG):
            with self.subTest(tag=tag):
                self.write_metadata(tag=tag)
                with self.assertRaisesRegex(Error, "schema 1 provenance is not the one of"):
                    sut.verify(self.root, tag, COMMIT, REPO)
                self.assertEqual(self.command("--expected-sha256", sha(self.bundle), tag=tag).returncode, 1)

    def test_valid_release_is_verified_without_network(self) -> None:
        result = self.audit()
        self.assertEqual(result["commit"], COMMIT)
        self.assertEqual(result["schema_version"], 1)
        self.assertEqual(result["files"], 3)
        self.assertEqual(result["artifacts"], {X86: {"sha256": sha(self.bundle), "image_digest": DIGEST}})
        self.assertEqual(result["run_id"], RUN)

    def test_strong_expectations_can_be_supplied_independently(self) -> None:
        for sums in ([sha(self.bundle)], [f"{X86}={sha(self.bundle)}"]):
            with self.subTest(sums=sums):
                self.assertEqual(
                    self.audit(run_id=RUN, image_digests=[DIGEST], expected_sha256=sums)["tag"], LEGACY_TAG,
                )
        for values in (
            {"run_id": "123457"},
            {"image_digests": ["sha256:" + "c" * 64]},
            {"image_digests": [f"{X86}=sha256:" + "c" * 64]},
            {"expected_sha256": ["c" * 64]},
            {"expected_sha256": ["XYZ"]},
            {"image_digests": ["latest"]},
        ):
            with self.subTest(values=values), self.assertRaises(Error):
                self.audit(**values)

    def test_expected_source_identity_is_never_taken_from_assets(self) -> None:
        for tag, commit, repository in (
            ("v0.9.9", COMMIT, REPO),
            (LEGACY_TAG, "c" * 40, REPO),
            (LEGACY_TAG, COMMIT, "elsewhere/Kinefin"),
        ):
            with self.subTest(tag=tag, commit=commit, repo=repository):
                with self.assertRaises(Error):
                    sut.verify(self.root, tag, commit, repository)

    def test_release_candidate_tags_are_audited_like_releases(self) -> None:
        self.write_metadata(tag="v0.10.0-rc.1")
        result = sut.verify(self.root, "v0.10.0-rc.1", COMMIT, REPO)
        self.assertEqual((result["tag"], result["commit"]), ("v0.10.0-rc.1", COMMIT))
        # The tag is the expected reference, never taken from the assets: a candidate is not its release
        for tag in (LEGACY_TAG, "v0.10.0-rc.2"):
            with self.subTest(tag=tag), self.assertRaises(Error):
                sut.verify(self.root, tag, COMMIT, REPO)

    def test_invalid_identity_arguments_are_rejected(self) -> None:
        for tag, commit, repo in (
            ("v1.2.3-rc1", COMMIT, REPO),
            ("v1.2.3-rc.0", COMMIT, REPO),
            ("v1.2.3-rc.01", COMMIT, REPO),
            ("v1.2.3-rc.1\n", COMMIT, REPO),
            ("v01.2.3", COMMIT, REPO),
            (LEGACY_TAG, "0" * 40, REPO),
            (LEGACY_TAG, COMMIT.upper(), REPO),
            (LEGACY_TAG, COMMIT, "../other"),
        ):
            with self.subTest(tag=tag, commit=commit, repo=repo):
                with self.assertRaises(Error):
                    sut.verify(self.root, tag, commit, repo)

    def test_bundle_corruption_is_detected(self) -> None:
        self.bundle.write_bytes(b"modified bundle")
        with self.assertRaisesRegex(Error, "SHA256SUMS"):
            self.audit()

    def test_self_consistent_modified_files_need_a_trusted_bundle_hash(self) -> None:
        original_sha = sha(self.bundle)
        self.bundle.write_bytes(b"repacked, untrusted Flatpak" * 200)
        self.write_metadata()  # A malicious mirror can rewrite all three files.
        self.assertEqual(self.audit()["artifacts"][X86]["sha256"], sha(self.bundle))
        with self.assertRaisesRegex(Error, "independently supplied digest"):
            self.audit(expected_sha256=[original_sha])

    def test_symlinked_bundle_and_checksums_are_rejected(self) -> None:
        for name in (X86, "SHA256SUMS"):
            with self.subTest(asset=name):
                path = self.root / name
                original = path.read_bytes()
                external = self.root / (name + ".external")
                external.write_bytes(original)
                path.unlink()
                path.symlink_to(external)
                with self.assertRaisesRegex(Error, "missing or symlinked"):
                    self.audit()
                path.unlink()
                path.write_bytes(original)

    def test_corrupted_sums_is_detected(self) -> None:
        self.sums.write_text("not a checksum\n", encoding="utf-8")
        with self.assertRaisesRegex(Error, "SHA256SUMS"):
            self.audit()

    def test_changed_metadata_with_recalculated_checksums_still_fails(self) -> None:
        original = json.loads(self.provenance.read_text(encoding="utf-8"))
        for key, value in (("schema_version", 3), ("schema_version", True), ("repository", "someone/Kinefin")):
            with self.subTest(key=key, value=value):
                record = {**original, key: value}
                self.provenance.write_text(json.dumps(record) + "\n", encoding="utf-8")
                self.write_sums()
                with self.assertRaises(Error):
                    self.audit()
        self.write_metadata()

    def test_wrong_bundle_digest_inside_metadata_fails(self) -> None:
        self.write_metadata(artifact_sha="c" * 64)
        with self.assertRaisesRegex(Error, "provenance bundle identity"):
            self.audit()

    def test_missing_symlink_or_duplicate_key_provenance_fails(self) -> None:
        original = self.provenance.read_bytes()
        self.provenance.unlink()
        with self.assertRaisesRegex(Error, "missing or symlinked"):
            self.audit()
        outside = self.root / "outside.json"
        outside.write_bytes(original)
        self.provenance.symlink_to(outside)
        with self.assertRaisesRegex(Error, "missing or symlinked"):
            self.audit()
        self.provenance.unlink()
        self.provenance.write_text('{"schema_version":1,"schema_version":1}', encoding="utf-8")
        self.write_sums()
        with self.assertRaisesRegex(Error, "duplicate JSON key"):
            self.audit()

    def test_invalid_optional_claim_fields_fail(self) -> None:
        original = json.loads(self.provenance.read_text(encoding="utf-8"))
        for data in (None, True, "", "ghcr.io/the-beper/kinefin-flatpak:fedora45"):
            with self.subTest(value=data):
                original["build"]["image"] = data
                self.provenance.write_text(json.dumps(original) + "\n", encoding="utf-8")
                self.write_sums()
                with self.assertRaises(Error):
                    self.audit()
        original["build"]["image"] = "ghcr.io/the-beper/kinefin-flatpak@" + DIGEST
        original["build"]["github_run_id"] = 0
        self.provenance.write_text(json.dumps(original) + "\n", encoding="utf-8")
        self.write_sums()
        with self.assertRaises(Error):
            self.audit()

    def test_cli_in_isolated_mode_from_any_working_directory(self) -> None:
        result = self.command("--expected-sha256", sha(self.bundle), "--run-id", RUN, "--image-digest", DIGEST)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Verified 3 local release files", result.stdout)
        self.assertIn("unsigned", result.stdout)
        self.assertNotIn("Traceback", result.stderr)

    def test_cli_requires_trusted_commit_and_fails_closed(self) -> None:
        result = subprocess.run(
            [sys.executable, "-I", str(ROOT / "build/release/verify_release_assets.py"), LEGACY_TAG, str(self.root)],
            capture_output=True, text=True, cwd=self.root, timeout=10,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--commit", result.stderr)
        corrupted = self.command("--expected-sha256", "c" * 64)
        self.assertEqual(corrupted.returncode, 1)
        self.assertIn("independently supplied digest", corrupted.stderr)

    def test_the_schema_1_set_is_not_what_the_publisher_accepts(self) -> None:
        with self.assertRaises(Error):
            sut.publisher.local_assets(self.root, LEGACY_TAG, REPO, COMMIT, RUN, {X86: DIGEST})


class Schema2AuditTest(AuditFixture):
    def setUp(self) -> None:
        super().setUp()
        self.arm = self.root / ARM
        self.arm.write_bytes(b"pretend aarch64 Flatpak data" * 100)
        self.appimage = self.root / APPIMAGE
        self.zsync = self.root / ZSYNC
        # The tag of the provenance written last: writing the AppImage again keeps it
        self.tag = TAG
        self.write_appimage()
        self.images = {X86: DIGEST, ARM: OTHER_DIGEST, APPIMAGE: APP_DIGEST, ZSYNC: APP_DIGEST}
        self.write_metadata()

    def write_sums(self) -> None:
        self.sums.write_text("".join(
            f"{sha(path)}  {path.name}\n" for path in (*self.artifacts(), self.provenance)
        ), encoding="ascii")

    def artifacts(self) -> tuple[Path, ...]:
        return (self.bundle, self.arm, self.appimage, self.zsync)

    def write_appimage(self, *, info: str | bytes | None = None, zsync: bytes | None = None, appimage: bytes | None = None) -> None:
        """The AppImage of the release (a stable one by default) and the .zsync file that describes it; the sums and the provenance are written again when they exist"""
        data = fake_appimage(info) if appimage is None else appimage
        self.appimage.write_bytes(data)
        self.zsync.write_bytes(zsync_file(data) if zsync is None else zsync)
        if self.provenance.exists():
            self.write_metadata(tag=self.tag)

    @staticmethod
    def image_repository(name: str) -> str:
        return "ghcr.io/the-beper/kinefin-appimage" if name in (APPIMAGE, ZSYNC) else "ghcr.io/the-beper/kinefin-flatpak"

    def write_metadata(self, *, mutate=None, tag: str = TAG) -> None:
        self.tag = tag
        record = {
            "schema_version": 2,
            "repository": REPO,
            "source": {"tag": tag, "commit": COMMIT},
            "build": {"github_run_id": RUN},
            "artifacts": [{
                "name": path.name, "sha256": sha(path), "size": path.stat().st_size,
                "image": self.image_repository(path.name) + "@" + self.images[path.name],
            } for path in self.artifacts()],
        }
        if mutate is not None:
            mutate(record)
        self.provenance.write_text(json.dumps(record, sort_keys=True) + "\n", encoding="utf-8")
        self.write_sums()

    def audit(self, **kwargs: object) -> dict:
        return sut.verify(self.root, TAG, COMMIT, REPO, **kwargs)

    def test_valid_release_is_verified_without_network(self) -> None:
        result = self.audit()
        self.assertEqual(result["schema_version"], 2)
        self.assertEqual(result["files"], 6)
        self.assertEqual(result["run_id"], RUN)
        self.assertEqual(result["artifacts"], {
            X86: {"sha256": sha(self.bundle), "image_digest": DIGEST},
            ARM: {"sha256": sha(self.arm), "image_digest": OTHER_DIGEST},
            APPIMAGE: {"sha256": sha(self.appimage), "image_digest": APP_DIGEST},
            ZSYNC: {"sha256": sha(self.zsync), "image_digest": APP_DIGEST},
        })

    def test_every_artifact_can_be_pinned_by_name(self) -> None:
        result = self.audit(
            run_id=RUN,
            image_digests=[f"{X86}={DIGEST}", f"{ARM}={OTHER_DIGEST}", f"{APPIMAGE}={APP_DIGEST}", f"{ZSYNC}={APP_DIGEST}"],
            expected_sha256=[f"{name}={sha(self.root / name)}" for name in (X86, ARM, APPIMAGE, ZSYNC)],
        )
        self.assertEqual(result["tag"], TAG)
        # One artifact may be pinned and the other left as a claim
        self.audit(expected_sha256=[f"{ARM}={sha(self.arm)}"])

    def test_a_pin_that_differs_for_one_artifact_fails(self) -> None:
        for values in (
            {"image_digests": [f"{ARM}={DIGEST}"]},
            {"image_digests": [f"{X86}=sha256:" + "c" * 64]},
            {"image_digests": [f"{APPIMAGE}={DIGEST}"]},
            {"expected_sha256": [f"{ARM}=" + "c" * 64]},
            {"expected_sha256": [f"{ZSYNC}={sha(self.appimage)}"]},
            {"expected_sha256": [f"{X86}={sha(self.arm)}"]},
            {"expected_sha256": [f"{ARM}=XYZ"]},
            {"expected_sha256": [f"{X86}=" + "0" * 64]},
            {"image_digests": [f"{X86}=sha256:" + "0" * 64]},
            {"run_id": "123457"},
        ):
            with self.subTest(values=values), self.assertRaises(Error):
                self.audit(**values)

    def test_a_bare_digest_pins_every_artifact_and_a_bare_hash_is_ambiguous(self) -> None:
        with self.assertRaises(Error):
            self.audit(image_digests=[DIGEST])
        self.images = dict.fromkeys(self.images, DIGEST)
        self.write_metadata()
        self.assertEqual(self.audit(image_digests=[DIGEST])["artifacts"][ARM]["image_digest"], DIGEST)
        with self.assertRaisesRegex(Error, "ambiguous"):
            self.audit(expected_sha256=[sha(self.bundle)])

    def test_pins_for_a_file_that_is_not_an_artifact_are_refused(self) -> None:
        for option in ("image_digests", "expected_sha256"):
            value = DIGEST if option == "image_digests" else "a" * 64
            with self.subTest(option=option), self.assertRaisesRegex(Error, "not an artifact"):
                self.audit(**{option: [f"PROVENANCE.json={value}"]})

    def test_a_missing_artifact_file_fails(self) -> None:
        for path in self.artifacts():
            with self.subTest(path=path.name):
                original = path.read_bytes()
                path.unlink()
                with self.assertRaisesRegex(Error, "missing or symlinked"):
                    self.audit()
                path.write_bytes(original)

    def test_provenance_that_misses_or_reorders_an_artifact_fails(self) -> None:
        for label, mutate in (
            ("one artifact", lambda record: record.update(artifacts=record["artifacts"][:1])),
            ("no AppImage", lambda record: record.update(artifacts=record["artifacts"][:2])),
            ("no zsync", lambda record: record.update(artifacts=record["artifacts"][:3])),
            ("zsync first", lambda record: record["artifacts"].insert(2, record["artifacts"].pop(3))),
            ("swapped", lambda record: record.update(artifacts=record["artifacts"][::-1])),
            ("extra", lambda record: record["artifacts"].append(record["artifacts"][0])),
            ("not a list", lambda record: record.update(artifacts={})),
        ):
            with self.subTest(label):
                self.write_metadata(mutate=mutate)
                with self.assertRaises(Error):
                    self.audit()

    def test_a_wrong_hash_or_size_inside_the_provenance_fails(self) -> None:
        for field, value in (("sha256", "c" * 64), ("size", 1)):
            with self.subTest(field=field):
                self.write_metadata(mutate=lambda record: record["artifacts"][1].update({field: value}))
                with self.assertRaisesRegex(Error, "of Kinefin-aarch64.flatpak differs"):
                    self.audit()

    def test_a_schema_2_release_below_the_first_version_of_the_appimage_verifies_without_it(self) -> None:
        table = tuple(entry._replace(since="2.0.0") if entry.name in (APPIMAGE, ZSYNC) else entry for entry in sut.publisher.ARTIFACTS)
        with mock.patch.object(sut.publisher, "ARTIFACTS", table):
            self.appimage.unlink()
            self.zsync.unlink()
            record = json.loads(self.provenance.read_text(encoding="utf-8"))
            record["artifacts"] = record["artifacts"][:2]
            self.provenance.write_text(json.dumps(record) + "\n", encoding="utf-8")
            self.sums.write_text("".join(f"{sha(path)}  {path.name}\n" for path in (self.bundle, self.arm, self.provenance)), encoding="ascii")
            result = self.audit()
            self.assertEqual((result["files"], list(result["artifacts"])), (4, [X86, ARM]))
            # Files that are no part of the release are not looked at
            self.appimage.write_bytes(b"not an ELF file")
            self.zsync.write_bytes(b"not a zsync file")
            self.assertEqual(self.audit()["files"], 4)

    def test_a_zsync_header_that_does_not_describe_the_appimage_fails(self) -> None:
        data = self.appimage.read_bytes()
        good = zsync_file(data)
        for label, bad in (
            ("length", zsync_file(data, Length=str(len(data) + 1))),
            ("length with a sign", zsync_file(data, Length="+" + str(len(data)))),
            ("sha-1", zsync_file(data, SHA_1="0" * 40)),
            ("sha-1 in capitals", zsync_file(data, SHA_1=zsync_file(data).split(b"SHA-1: ")[1][:40].decode().upper())),
            ("file name", zsync_file(data, Filename="Kinefin-aarch64.AppImage")),
            ("url", zsync_file(data, URL="Kinefin-x86_64.AppImage.zsync")),
            ("absolute url", zsync_file(data, URL="https://example.invalid/Kinefin-x86_64.AppImage")),
            ("no url", zsync_file(data, URL=None)),
            ("no length", zsync_file(data, Length=None)),
            ("no sha-1", zsync_file(data, SHA_1=None)),
            ("no file name", zsync_file(data, Filename=None)),
            ("no zsync version", zsync_file(data, zsync=None)),
            ("describes another file", zsync_file(fake_appimage(payload=b"another image\n" * 50))),
            ("repeated field", good.replace(b"Blocksize: 4096\n", b"Blocksize: 4096\nLength: 1\n")),
            ("no colon", good.replace(b"Blocksize: 4096\n", b"Blocksize\n")),
            ("no end of header", good.split(b"\n\n")[0] + b"\n"),
            ("not ASCII", good.replace(b"Blocksize: 4096", "Blocksize: 40\u00e996".encode("utf-8"))),
            ("empty", b""),
        ):
            with self.subTest(label):
                self.write_appimage(zsync=bad)
                with self.assertRaisesRegex(Error, "Kinefin-x86_64.AppImage.zsync"):
                    self.audit()
        self.write_appimage(zsync=good)
        self.audit()

    def test_a_zsync_header_is_read_from_its_first_64_kib_only(self) -> None:
        data = self.appimage.read_bytes()
        self.write_appimage(zsync=zsync_file(data) + b"\n\nSHA-1: 0\n" * 5)
        self.audit()
        self.write_appimage(zsync=b"zsync: 0.6.2\n" + b"X: y\n" * 20000 + b"\n")
        with self.assertRaisesRegex(Error, "no end of header"):
            self.audit()

    def test_the_update_information_of_a_release_is_latest(self) -> None:
        self.audit()
        for label, info in (
            ("a candidate's tag", update_info("v1.2.3-rc.1")),
            ("the tag of the release", update_info(TAG)),
            ("another channel", update_info("latest-pre")),
            ("empty channel", update_info("")),
            ("another owner", update_info().replace("the-beper|Kinefin", "someone|Kinefin")),
            ("another repository", update_info().replace("|Kinefin|", "|Other|")),
            ("another zsync file", update_info().replace(".AppImage.zsync", ".AppImage.zsync.sig")),
            ("another transport", update_info().replace("gh-releases-zsync", "zsync")),
            ("a trailing space", update_info() + " "),
            ("nothing", ""),
        ):
            with self.subTest(label):
                self.write_appimage(info=info)
                with self.assertRaisesRegex(Error, "update information of Kinefin-x86_64.AppImage"):
                    self.audit()

    def test_the_update_information_of_a_candidate_is_its_own_tag(self) -> None:
        for tag in ("v1.2.3-rc.1", "v1.2.3-rc.12"):
            with self.subTest(tag=tag):
                self.write_appimage(info=update_info(tag))
                self.write_metadata(tag=tag)
                self.assertEqual(sut.verify(self.root, tag, COMMIT, REPO)["tag"], tag)
                for channel in ("latest", "v1.2.3-rc.2", "v1.2.3-rc.1" if tag.endswith("rc.12") else "v1.2.3-rc.12", "v1.2.3", "v1.2.2-rc.1"):
                    with self.subTest(tag=tag, channel=channel):
                        self.write_appimage(info=update_info(channel))
                        with self.assertRaisesRegex(Error, "update information of Kinefin-x86_64.AppImage"):
                            sut.verify(self.root, tag, COMMIT, REPO)

    def test_an_appimage_without_readable_update_information_fails(self) -> None:
        good = update_info()
        upd = ".upd_info"
        for label, data, pattern in (
            ("not an ELF file", b"#!/bin/sh\n" + b"x" * 200, "ELF file"),
            ("truncated", fake_appimage()[:40], "ELF file"),
            ("32-bit", b"\x7fELF\x01\x01\x01" + bytes(200), "ELF file"),
            ("big-endian", b"\x7fELF\x02\x02\x01" + bytes(200), "ELF file"),
            ("no section", elf_with_sections([("other", b"data")]), "0 ELF sections named"),
            ("two sections", elf_with_sections([(upd, upd_field(good)), (upd, upd_field(good))]), "2 ELF sections named"),
            ("a similar name", elf_with_sections([(".upd_info2", upd_field(good))]), "0 ELF sections named"),
            ("data after the end", elf_with_sections([(upd, upd_field(good + "\0" + "x"))]), "data after the end"),
            ("not ASCII", elf_with_sections([(upd, upd_field(good.replace("Kinefin", "Kinef\u00efn").encode("utf-8")))]), "not ASCII"),
            ("the table past the end", fake_appimage()[:-100], "section table"),
        ):
            with self.subTest(label):
                self.write_appimage(appimage=data)
                with self.assertRaisesRegex(Error, pattern):
                    self.audit()

    def test_update_information_with_no_padding_is_read_to_the_end_of_the_section(self) -> None:
        self.write_appimage(appimage=elf_with_sections([(".upd_info", update_info().encode("ascii"))]))
        self.audit()
        self.write_appimage(appimage=elf_with_sections([(".upd_info", upd_field(update_info(), 4096))]))
        self.audit()

    def test_cli_refuses_an_appimage_that_follows_the_wrong_release(self) -> None:
        self.write_appimage(info=update_info("v1.2.3-rc.1"))
        result = self.command()
        self.assertEqual(result.returncode, 1)
        self.assertIn("update information of Kinefin-x86_64.AppImage", result.stderr)
        self.write_appimage()
        self.assertEqual(self.command().returncode, 0)

    def test_the_appimage_set_is_in_every_release_from_the_first_candidate_that_has_it(self) -> None:
        for tag in ("v0.10.1-rc.1", "v0.11.0-rc.1", "v0.11.0", TAG):
            with self.subTest(tag=tag):
                self.write_appimage(info=update_info(tag if "-rc." in tag else "latest"))
                self.write_metadata(tag=tag)
                self.assertEqual(sut.verify(self.root, tag, COMMIT, REPO)["files"], 6)

    def test_a_malformed_image_claim_fails(self) -> None:
        for image in (None, True, "", "ghcr.io/the-beper/kinefin-flatpak:fedora45", "ghcr.io/other/image@" + DIGEST):
            with self.subTest(image=image):
                self.write_metadata(mutate=lambda record: record["artifacts"][0].update(image=image))
                with self.assertRaises(Error):
                    self.audit()

    def test_every_artifact_claims_the_image_repository_of_its_table_entry(self) -> None:
        flatpak, appimage = "ghcr.io/the-beper/kinefin-flatpak@", "ghcr.io/the-beper/kinefin-appimage@"
        for index, wrong in ((0, appimage + DIGEST), (1, appimage + OTHER_DIGEST), (2, flatpak + APP_DIGEST), (3, flatpak + APP_DIGEST)):
            with self.subTest(artifact=index):
                self.write_metadata(mutate=lambda record: record["artifacts"][index].update(image=wrong))
                with self.assertRaises(Error):
                    self.audit()
                # Also when the caller pins the digest the claim names
                with self.assertRaises(Error):
                    self.audit(image_digests=[f"{self.artifacts()[index].name}={wrong.split('@')[1]}"])

    def test_a_schema_2_set_under_a_legacy_tag_fails(self) -> None:
        for tag in ("v0.9.1", "v0.10.0-rc.1", "v0.10.0"):
            with self.subTest(tag=tag):
                self.write_metadata(tag=tag)
                with self.assertRaisesRegex(Error, "schema 2 provenance is not the one of"):
                    sut.verify(self.root, tag, COMMIT, REPO)

    def test_a_schema_1_provenance_in_a_two_artifact_set_fails(self) -> None:
        record = json.loads(self.provenance.read_text(encoding="utf-8"))
        record["schema_version"] = 1
        self.provenance.write_text(json.dumps(record) + "\n", encoding="utf-8")
        self.write_sums()
        with self.assertRaises(Error):
            self.audit()

    def test_the_tag_and_commit_are_the_trusted_ones(self) -> None:
        self.write_appimage(info=update_info("v1.2.3-rc.1"))
        self.write_metadata(tag="v1.2.3-rc.1")
        self.assertEqual(sut.verify(self.root, "v1.2.3-rc.1", COMMIT, REPO)["tag"], "v1.2.3-rc.1")
        for tag, commit in ((TAG, COMMIT), ("v1.2.3-rc.1", "c" * 40)):
            with self.subTest(tag=tag, commit=commit), self.assertRaises(Error):
                sut.verify(self.root, tag, commit, REPO)

    def test_a_new_table_entry_is_audited_without_other_changes(self) -> None:
        extra = self.root / "Kinefin-extra.bin"
        extra.write_bytes(b"another artifact\n" * 10)
        table = (*sut.publisher.ARTIFACTS, sut.publisher.Artifact(extra.name, sut.publisher.FLATPAK_IMAGE, "RELEASE_IMAGE_DIGEST_EXTRA"))
        with mock.patch.object(sut.publisher, "ARTIFACTS", table):
            self.images[extra.name] = DIGEST
            record = json.loads(self.provenance.read_text(encoding="utf-8"))
            record["artifacts"].append({
                "name": extra.name, "sha256": sha(extra), "size": extra.stat().st_size,
                "image": "ghcr.io/the-beper/kinefin-flatpak@" + DIGEST,
            })
            self.provenance.write_text(json.dumps(record) + "\n", encoding="utf-8")
            self.sums.write_text("".join(
                f"{sha(path)}  {path.name}\n" for path in (*self.artifacts(), extra, self.provenance)
            ), encoding="ascii")
            result = self.audit(expected_sha256=[f"{extra.name}={sha(extra)}"])
            self.assertEqual(result["files"], 7)
            self.assertEqual(list(result["artifacts"]), [X86, ARM, APPIMAGE, ZSYNC, extra.name])

    def test_cli_pins_each_artifact_and_prints_a_line_for_each(self) -> None:
        result = self.command(
            "--run-id", RUN,
            "--expected-sha256", f"{X86}={sha(self.bundle)}", "--expected-sha256", f"{ARM}={sha(self.arm)}",
            "--expected-sha256", f"{APPIMAGE}={sha(self.appimage)}", "--expected-sha256", f"{ZSYNC}={sha(self.zsync)}",
            "--image-digest", f"{X86}={DIGEST}", "--image-digest", f"{ARM}={OTHER_DIGEST}",
            "--image-digest", f"{APPIMAGE}={APP_DIGEST}", "--image-digest", f"{ZSYNC}={APP_DIGEST}",
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Verified 6 local release files", result.stdout)
        self.assertIn(f"{ZSYNC} SHA256: {sha(self.zsync)}", result.stdout)
        self.assertIn(f"{ARM} SHA256: {sha(self.arm)}", result.stdout)
        self.assertIn(f"{X86} build image (self-reported unless pinned): {DIGEST}", result.stdout)
        self.assertNotIn("three", result.stdout)

    def test_cli_refuses_an_ambiguous_hash_and_a_wrong_one(self) -> None:
        ambiguous = self.command("--expected-sha256", sha(self.bundle))
        self.assertEqual(ambiguous.returncode, 1)
        self.assertIn("ambiguous", ambiguous.stderr)
        wrong = self.command("--expected-sha256", f"{ARM}=" + "c" * 64)
        self.assertEqual(wrong.returncode, 1)
        self.assertIn("independently supplied digest", wrong.stderr)

    def test_workflow_audits_before_upload(self) -> None:
        workflow = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
        verification = workflow.split("  verify:\n", 1)[1].split("  publish:\n", 1)[0]
        self.assertIn("python3 -I build/release/verify_release_assets.py", verification)
        self.assertLess(verification.index("verify_release_assets.py"), verification.index("name: release-assets"))


if __name__ == "__main__":
    unittest.main()
