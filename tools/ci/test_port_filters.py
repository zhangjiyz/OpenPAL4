"""Keep port-only changes isolated without skipping shared runtime builds."""
from fnmatch import fnmatchcase
from pathlib import Path
import re
import unittest


class PortFilters(unittest.TestCase):
    desktop_mobile = ("android", "switch", "windows", "linux")
    apple = ("ios", "macos")
    ports = desktop_mobile + apple

    def setUp(self):
        workflows = Path(__file__).resolve().parents[2] / ".github/workflows"
        self.paths = {}
        for port in (*self.ports, "harmonyos"):
            workflow = (workflows / f"vk-{port}.yml").read_text(encoding="utf-8")
            # These path lists only use literals, filename globs and directory/**.
            paths = workflow.split("    paths:\n", 1)[1].split("  workflow_dispatch:", 1)[0]
            self.paths[port] = re.findall(r"^      - '([^']+)'$", paths, re.MULTILINE)

    def targets(self, path):
        result = set()
        for port, rules in self.paths.items():
            for rule in rules:
                if fnmatchcase(path, rule.lstrip("!")):
                    if rule.startswith("!"):
                        result.discard(port)
                    else:
                        result.add(port)
        return result

    def test_port_changes(self):
        for port in self.ports:
            directory = "windows_vulkan" if port == "windows" else port
            for path in (f"game/ports/{directory}/src/main.cpp",
                         f"launcher/versions/{port}.txt"):
                self.assertEqual(self.targets(path), {port}, path)
            self.assertEqual(self.targets(f".github/workflows/vk-{port}.yml"), {port})
        for port in self.ports:
            self.assertEqual(self.targets(f"launcher/ports/{port}/view"), {port})
        for port in ("android", *self.apple):
            self.assertEqual(self.targets(f"launcher/versions/{port}-code.txt"), {port})

    def test_harmonyos_changes(self):
        for path in ("game/ports/harmonyos/ci/native.sh", "launcher/versions/hd-ui.json",
                     "tools/portable/prepare_harmonyos_app.py", "tools/portable/stage_harmonyos_steam.py",
                     ".github/workflows/vk-harmonyos.yml"):
            self.assertEqual(self.targets(path), {"harmonyos"}, path)

    def test_platform_icons(self):
        for port, icon in {
            "windows": "assets/branding/openpal4-source.ico",
            "linux": "assets/branding/openpal4.png",
            "switch": "assets/branding/openpal4.jpg",
            "ios": "assets/branding/openpal4-ios.png",
            "macos": "assets/branding/openpal4.icns",
            "harmonyos": "game/ports/harmonyos/ohos-app/AppScope/resources/base/media/app_icon.png",
            "android": "launcher/ports/android/res/drawable-xxxhdpi/ic_launcher_foreground.png",
        }.items():
            self.assertEqual(self.targets(icon), {port}, icon)

    def test_apple_changes(self):
        for path in ("game/ports/apple/apple_reports.mm", "launcher/ports/apple/apple_update.mm", ".github/workflows/apple.yml"):
            self.assertEqual(self.targets(path), set(self.apple))
        self.assertEqual(self.targets("launcher/ui/home.json"), set(self.ports))
        self.assertEqual(self.targets("game/ports/windows_rw/entry.cpp"), set())

    def test_shared_changes(self):
        for path in ("game/core/runtime.cpp", "game/ports/cmake/common.cmake",
                     "game/ports/common/icon.png", "launcher/core/update/update_manifest.cpp",
                     "launcher/versions/core.txt", "launcher/build_info.cmake"):
            # HarmonyOS uses the ArkTS entry, not the shared launcher.
            expected = set(self.ports)
            if path.startswith("game/") or path == "launcher/versions/core.txt":
                expected.add("harmonyos")
            self.assertEqual(self.targets(path), expected, path)
