from datetime import date
import json
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import make_update


class AltSourceTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        for field, value in {"core": "0.2.0", "ios": "0.1.27", "ios-code": "28"}.items():
            (root / f"{field}.txt").write_text(value + "\n", encoding="utf-8")
        versions = patch.object(make_update, "VERSIONS", root)
        versions.start()
        self.addCleanup(versions.stop)
        self.file = root / "OpenPAL4-0.1.27-28-iOS-arm64-unsigned.ipa"
        info = {
            "CFBundleIdentifier": "org.openpal4.ios",
            "CFBundleShortVersionString": "0.1.27",
            "CFBundleVersion": "28",
            "MinimumOSVersion": "15.0",
            "NSMotionUsageDescription": "Switch targets with device tilt.",
        }
        with zipfile.ZipFile(self.file, "w") as ipa:
            ipa.writestr("Payload/OpenPAL4.app/Info.plist", plistlib.dumps(info))
        self.update = make_update.generate("ios", self.file, "更新说明")
        self.day = date(2026, 12, 23)

    def test_matching_release_url_bundle_build_and_permissions(self):
        source = json.loads(make_update.generate_alt_source(self.file, self.update, "owner/OpenPAL4", self.day))
        app, = source["apps"]
        build, = app["versions"]
        self.assertEqual(app["bundleIdentifier"], "org.openpal4.ios")
        self.assertEqual((build["version"], build["buildVersion"]), ("0.1.27", "28"))
        self.assertEqual(build["date"], "2026-12-23")
        self.assertEqual(build["minOSVersion"], "15.0")
        self.assertEqual(build["size"], self.file.stat().st_size)
        self.assertEqual(build["localizedDescription"], "更新说明")
        self.assertEqual(build["downloadURL"],
                         f"https://gitee.com/owner/OpenPAL4/releases/download/ios-v0.1.27-c28/{self.file.name}")
        self.assertEqual(app["appPermissions"], {"entitlements": [],
            "privacy": {"NSMotionUsageDescription": "Switch targets with device tilt."}})
        self.assertNotIn("marketplaceID", app)
        self.assertEqual(source["news"], [])

    def test_rejects_untrusted_repository_and_wrong_release(self):
        for repo in ("https://example.com/repo", "owner/repo?url=bad", "owner/../repo"):
            with self.subTest(repo=repo), self.assertRaises(ValueError):
                make_update.generate_alt_source(self.file, self.update, repo, self.day)
        wrong = self.update.replace(b"ios-v0.1.27-c28", b"macos-arm64-v0.1.27-c28")
        with self.assertRaises(ValueError):
            make_update.generate_alt_source(self.file, wrong, "owner/OpenPAL4", self.day)
