"""Offline checks for shared code and the Apple app/launcher boundary."""
from pathlib import Path
import plistlib
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]


class LauncherLayers(unittest.TestCase):
    def test_shared_code_and_native_apple_hosts_are_game_independent(self):
        for module in ("core", "ui", "ports/apple", "ports/macos", "ports/ios"):
            shared = not module.startswith("ports/")
            for file in (ROOT / module).rglob("*"):
                if file.suffix not in {".h", ".cpp", ".mm"}:
                    continue
                for header in re.findall(r'^#(?:include|import)\s+[<"]([^>"]+)', file.read_text(encoding="utf8"), re.M):
                    with self.subTest(file=file, header=header):
                        self.assertFalse(header.startswith(("game/", "SDL", "vulkan/", "ui/rmlui/", "ports/")))
                        if shared:
                            self.assertFalse(header.startswith("launcher/ports/"))
                        if header.startswith("launcher/"):
                            self.assertTrue((ROOT.parent / header).is_file())
                        elif header.startswith("."):
                            self.assertTrue((file.parent / header).resolve().is_relative_to(ROOT))

    def test_ios_installer_schemes(self):
        plist = ROOT.parent / "game/ports/ios/Info.plist.in"
        if not plist.exists():
            self.skipTest("Standalone launcher checkout")
        queries = plistlib.loads(plist.read_bytes())["LSApplicationQueriesSchemes"]
        schemes = re.findall(r'scheme = @"([^"]+)";', (ROOT / "ports/apple/apple_update.mm").read_text(encoding="utf8"))
        self.assertCountEqual(schemes, ["sidestore", "altstore-classic"])
        self.assertTrue(set(schemes).issubset(queries))


if __name__ == "__main__":
    unittest.main()
