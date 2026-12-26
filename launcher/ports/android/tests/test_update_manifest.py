import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from write_update_manifest import manifest_for


class AndroidManifestTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.apk = self.root / "OpenPAL4-Android-0.5.2-arm64-update.apk"
        with zipfile.ZipFile(self.apk, "w") as archive:
            archive.writestr("AndroidManifest.xml", "synthetic test APK")
        for filename, value in {"core.txt": "2.0.3", "android.txt": "0.5.2", "android-code.txt": "31"}.items():
            (self.root / filename).write_text(value + "\n", encoding="utf-8")
        self.badging = ("package: name='org.pal4.port' versionCode='31' versionName='0.5.2'\n"
                        "native-code: 'arm64-v8a'\n")

    def manifest(self, badging, notes="启动器更新"):
        with patch("write_update_manifest.subprocess.check_output", return_value=badging):
            return manifest_for(self.apk, "aapt", notes, self.root)

    def test_separate_versions_and_payload_identity(self):
        manifest = json.loads(self.manifest(self.badging))
        self.assertEqual(manifest["platform"], "android")
        self.assertEqual(manifest["tag"], "android-v0.5.2-c31")
        self.assertEqual(manifest["versionName"], "0.5.2")
        self.assertEqual(manifest["portVersion"], "0.5.2")
        self.assertEqual(manifest["coreVersion"], "2.0.3")
        self.assertEqual(manifest["versionCode"], 31)
        payload = self.apk.read_bytes()
        self.assertEqual(manifest["size"], len(payload))
        self.assertEqual(manifest["sha256"], hashlib.sha256(payload).hexdigest())

    def test_wrong_build_rejected(self):
        for badging in (self.badging.replace("versionCode='31'", "versionCode='30'"),
                        self.badging.replace("versionName='0.5.2'", "versionName='2.0.3'"),
                        self.badging.replace("org.pal4.port", "org.pal4.port.ci"),
                        self.badging.replace("'arm64-v8a'", "'arm64-v8a' 'x86_64'"),
                        self.badging + "application-debuggable\n"):
            with self.subTest(badging=badging), self.assertRaises(ValueError):
                self.manifest(badging)

    def test_history_preserves_whole_sections_and_rejects_stale_notes(self):
        path = self.root / "android-notes.txt"
        sections = "【0.5.2 · 31】\n启动器更新\n\n【0.5.1 · 29】\n上一版"
        path.write_text(sections + "\n\n【0.5.0 · 28】\n" + "旧" * 1180, encoding="utf-8")
        self.assertEqual(json.loads(self.manifest(self.badging))["releaseNotes"], sections)
        self.assertEqual(json.loads(self.manifest(self.badging, None))["releaseNotes"], sections)
        with self.assertRaises(ValueError):
            self.manifest(self.badging, "不一致")
        path.write_text(sections.replace("· 29", "· 31"), encoding="utf-8")
        with self.assertRaises(ValueError):
            self.manifest(self.badging)

    def test_offline_package_and_oversized_notes_rejected(self):
        with self.assertRaises(ValueError):
            self.manifest(self.badging, "🏔" * 601)
        with zipfile.ZipFile(self.apk, "a") as archive:
            archive.writestr("assets/pal4-offline/index.tsv", "synthetic offline index")
        with self.assertRaisesRegex(ValueError, "offline APK"):
            self.manifest(self.badging)
