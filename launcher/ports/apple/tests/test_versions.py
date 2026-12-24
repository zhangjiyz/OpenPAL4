"""Offline bundle/manifest checks. No Xcode, compiler, or Apple services required."""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

APPLE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(APPLE))
import make_update


class AppleVersions(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.versions = self.root / "launcher" / "versions"
        self.versions.mkdir(parents=True)
        # Distinct fixtures are intentional: neither macOS architecture may
        # inherit the iOS build, and neither platform needs an Android file.
        for key, value in {"core": "0.1.28", "ios": "0.1.27", "ios-code": "28",
                           "macos": "1.2.3", "macos-code": "50"}.items():
            (self.versions / (key + ".txt")).write_text(value + "\n", encoding="utf-8")
        versions = patch.object(make_update, "VERSIONS", self.versions)
        versions.start()
        self.addCleanup(versions.stop)

    def package(self, channel, legacy=False):
        ios = channel == "ios"
        version, code = ("0.1.27", "28") if ios else ("1.2.3", "50")
        name = {"ios": "OpenPAL4-0.1.27-28-iOS-arm64-unsigned.ipa",
                "macos-arm64": "OpenPAL4-macOS-AppleSilicon.zip",
                "macos-x86_64": "OpenPAL4-macOS-Intel.zip"}[channel]
        package = self.root / name
        plist = "Payload/OpenPAL4.app/Info.plist" if ios else "OpenPAL4.app/Contents/Info.plist"
        values = dict(CFBundleShortVersionString=version, CFBundleVersion=code)
        if not legacy:
            values["CFBundleLongVersionString"] = f"OpenPAL4 {version} (core 0.1.28)"
        with zipfile.ZipFile(package, "w") as archive:
            archive.writestr(plist, plistlib.dumps(values, fmt=plistlib.FMT_BINARY))
        return package

    def test_independent_ports_and_architecture_channels(self):
        for channel in ("ios", "macos-arm64", "macos-x86_64"):
            version, code = ("0.1.27", 28) if channel == "ios" else ("1.2.3", 50)
            package = self.package(channel)
            fields = json.loads(make_update.generate(channel, package, "发布说明"))
            self.assertEqual(fields["versionName"], version)
            self.assertEqual(fields["portVersion"], version)
            self.assertEqual(fields["versionCode"], code)
            self.assertEqual(fields["coreVersion"], "0.1.28")
            self.assertEqual(fields["tag"], f"{channel}-v{version}-c{code}")
            self.assertEqual(fields["file"], package.name)
            self.assertEqual(fields["sha256"], hashlib.sha256(package.read_bytes()).hexdigest())
        with self.assertRaises(ValueError):
            make_update.generate("macos-arm64", self.package("macos-x86_64"), "")

    def test_cli_keeps_all_channels_under_one_updates_directory(self):
        script = self.root / "launcher/ports/apple/make_update.py"
        script.parent.mkdir(parents=True)
        shutil.copyfile(APPLE / "make_update.py", script)
        channels = ("ios", "macos-arm64", "macos-x86_64")
        for channel in channels:
            package = self.package(channel)
            notes = f"Notes for {channel}"
            subprocess.run([sys.executable, str(script), channel, str(package)], check=True,
                           env={**os.environ, "RELEASE_NOTES": notes}, capture_output=True)
            target = self.root / "updates" / (channel + ".json")
            self.assertEqual(target.read_bytes(), make_update.generate(channel, package, notes))
        self.assertEqual(sorted(p.name for p in (self.root / "updates").iterdir()),
                         [channel + ".json" for channel in channels])

    def test_legacy_bundle_and_stale_builds(self):
        old = self.package("ios", legacy=True)
        self.assertEqual(json.loads(make_update.generate("ios", old, ""))["versionCode"], 28)
        current = self.package("ios")
        for key, value in (("ios", "0.1.28"), ("ios-code", "29"), ("core", "0.1.29")):
            path = self.versions / (key + ".txt")
            original = path.read_bytes()
            path.write_text(value, encoding="utf-8")
            with self.assertRaises(ValueError):
                make_update.generate("ios", current, "")
            path.write_bytes(original)

    def test_cmake_and_packager_agree(self):
        src = self.root / "launcher" / "ports" / "apple"
        src.mkdir(parents=True)
        shutil.copyfile(APPLE / "version.cmake", src / "version.cmake")
        shutil.copyfile(APPLE.parents[2] / "launcher/build_info.cmake", self.root / "launcher/build_info.cmake")
        script = self.root / "read.cmake"
        script.write_text('''cmake_minimum_required(VERSION 3.26)
include(launcher/ports/apple/version.cmake)
foreach(port ios macos)
    pal4_read_apple_version("${port}")
    message(STATUS "${port}=${PAL4_CORE_VERSION}/${PAL4_APPLE_VERSION}/${PAL4_APPLE_BUILD}")
endforeach()
''', encoding="utf-8")
        def check():
            return subprocess.run(["cmake", "-P", str(script)], cwd=self.root, capture_output=True, text=True)
        run = check()
        self.assertEqual(run.returncode, 0, run.stderr)
        for channel in ("ios", "macos-arm64", "macos-x86_64"):
            self.assertIn(make_update.PORTS[channel] + "=" + "/".join(make_update.source_versions(channel)), run.stdout)
        for value in ("0", "01", "28.1", "2100000001"):
            (self.versions / "ios-code.txt").write_text(value, encoding="utf-8")
            self.assertNotEqual(check().returncode, 0)
            with self.assertRaises(ValueError):
                make_update.source_versions("ios")
            self.assertEqual(make_update.source_versions("macos-arm64"), ("0.1.28", "1.2.3", "50"))


if __name__ == "__main__":
    unittest.main()
