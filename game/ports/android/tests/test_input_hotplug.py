"""An input configuration change must not destroy the SDL session."""
from pathlib import Path
import unittest
import xml.etree.ElementTree as ET


class InputHotplugTest(unittest.TestCase):
    def test_input_changes_keep_existing_activity(self):
        manifest = Path(__file__).resolve().parents[1] / "app/src/main/AndroidManifest.xml"
        android = "{http://schemas.android.com/apk/res/android}"
        activities = {
            item.attrib[android + "name"]: set(item.get(android + "configChanges", "").split("|"))
            for item in ET.parse(manifest).findall("application/activity")
        }
        for name in (".VulkanActivity", ".AndroidLauncherActivity", ".OfflineInstallActivity"):
            with self.subTest(activity=name):
                # Bluetooth media controls on SM-G9810 changed both bits (0x60).
                required = {"keyboardHidden", "navigation", "keyboard"}
                self.assertFalse(required - activities[name], required - activities[name])


if __name__ == "__main__":
    unittest.main()
