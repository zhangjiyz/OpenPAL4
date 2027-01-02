"""Offline unit tests for collect_ports.py."""
import hashlib
import io
import json
from pathlib import Path
import stat
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import collect_ports as collector


class CollectPortsTests(unittest.TestCase):
    def test_artifact_files_reads_only_safe_plain_files(self):
        raw = io.BytesIO()
        with zipfile.ZipFile(raw, "w") as archive:
            archive.writestr("payload.bin", b"payload")
        self.assertEqual(collector.artifact_files(raw.getvalue()), {"payload.bin": b"payload"})

    def test_artifact_files_rejects_path_traversal_and_duplicate_case(self):
        for names in (("../escape",), ("One.bin", "one.bin")):
            raw = io.BytesIO()
            with zipfile.ZipFile(raw, "w") as archive:
                for name in names:
                    archive.writestr(name, b"x")
            with self.assertRaises(ValueError):
                collector.artifact_files(raw.getvalue())

    def test_artifact_files_rejects_symlink(self):
        raw = io.BytesIO()
        info = zipfile.ZipInfo("link")
        info.create_system = 3
        info.external_attr = (stat.S_IFLNK | 0o777) << 16
        with zipfile.ZipFile(raw, "w") as archive:
            archive.writestr(info, b"target")
        with self.assertRaises(ValueError):
            collector.artifact_files(raw.getvalue())

    def test_checksum_manifest_requires_exact_inventory(self):
        payload = b"release"
        sums = f"{hashlib.sha256(payload).hexdigest()}  package.zip\n".encode("ascii")
        collector.verify_sums({"package.zip": payload, "SHA256SUMS.txt": sums})
        with self.assertRaises(ValueError):
            collector.verify_sums({"package.zip": payload, "extra": b"x",
                                   "SHA256SUMS.txt": sums})

    def test_apple_no_archive_download_is_already_the_file(self):
        sha = "b"*40
        run = {"id": 123, "path": collector.CHANNELS["ios"]}
        for name, raw in (("ios.json", b'{"tag":"R1"}'), ("test.ipa", b"PK-content")):
            item = {"id": 5, "name": name, "digest": "sha256:" + hashlib.sha256(raw).hexdigest(),
                    "size_in_bytes": len(raw), "workflow_run": {"head_sha": sha, "id": 123}}
            def fetch(command, **kwargs):
                kwargs["stdout"].write(raw)
                return collector.subprocess.CompletedProcess(command, 0)
            with tempfile.TemporaryDirectory() as tmp, patch.object(collector.subprocess, "run", side_effect=fetch):
                self.assertEqual(collector.download_artifact(item, run, sha, Path(tmp)), {name: raw})

    def test_workflow_and_artifact_provenance_are_sha_bound(self):
        sha = "a" * 40
        run = {"path": ".github/workflows/vk-windows.yml", "head_sha": sha,
               "head_branch": "main", "head_repository": {"full_name": collector.REPO},
               "event": "push", "status": "completed", "conclusion": "success", "id": 17}
        self.assertTrue(collector.valid_run(run, sha, collector.CHANNELS["windows"]))
        run["head_sha"] = "b" * 40
        self.assertFalse(collector.valid_run(run, sha, collector.CHANNELS["windows"]))
        artifact = {"expired": False, "digest": "sha256:" + "c" * 64,
                    "size_in_bytes": 100,
                    "workflow_run": {"id": 17, "head_sha": sha}}
        run["head_sha"] = sha
        self.assertTrue(collector.verify_artifact_provenance(artifact, run, sha))
        artifact["digest"] = "sha256:" + "C" * 64
        self.assertFalse(collector.verify_artifact_provenance(artifact, run, sha))

    def test_architecture_checks_reject_wrong_machine(self):
        pe = bytearray(80)
        pe[:2] = b"MZ"
        pe[60:64] = (64).to_bytes(4, "little")
        pe[64:68] = b"PE\0\0"
        pe[68:70] = (0x8664).to_bytes(2, "little")
        collector.validate_pe(bytes(pe))
        with self.assertRaises(ValueError):
            collector.validate_pe(bytes(pe), 0xAA64)
        elf = b"\x7fELF\x02\x01" + b"\0" * 12 + (62).to_bytes(2, "little")
        collector.validate_elf(elf, 62)
        with self.assertRaises(ValueError):
            collector.validate_elf(elf, 183)

    def test_port_expansion_preserves_channel_order_without_duplicates(self):
        self.assertEqual(collector.expand_ports(["windows", "linux", "macos", "linux"]),
                         ["windows", "windows-arm64", "linux", "linux-arm64",
                          "macos-arm64", "macos-x86_64"])

    def test_legacy_manifest_captures_package_bytes_and_version(self):
        with tempfile.TemporaryDirectory() as temp:
            package = Path(temp) / "OpenPAL4-test.zip"
            package.write_bytes(b"binary")
            info = collector.legacy_manifest("test", package, "1.2.3", "4.5.6", "notes")
        self.assertEqual(info["tag"], "test-v1.2.3")
        self.assertEqual(info["coreVersion"], "4.5.6")
        self.assertEqual(info["sha256"], hashlib.sha256(b"binary").hexdigest())
        self.assertEqual(info["size"], 6)


if __name__ == "__main__":
    unittest.main()
