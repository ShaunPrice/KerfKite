"""Pocket's code on this computer, with stand-ins for Android (validation/pocket_logic_check.py)."""

import importlib.util
from pathlib import Path
import shutil
import unittest
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "validation/pocket_logic_check.py"


@unittest.skipUnless(shutil.which("javac") and shutil.which("java"), "A JDK is not installed")
class PocketTests(unittest.TestCase):
    def test_rules_drawings_and_screens(self):
        spec = importlib.util.spec_from_file_location("pocket_logic_check", SCRIPT)
        check = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(check)
        self.assertEqual(len(check.run()), len(check.CHECKS))


class ManifestTests(unittest.TestCase):
    def test_turning_the_phone_keeps_the_pairing_and_what_is_typed(self):
        # Android starts an activity again for each of these unless the activity says that it handles it.
        android = "{http://schemas.android.com/apk/res/android}"
        manifest = ElementTree.parse(ROOT / "android/app/src/main/AndroidManifest.xml")  # noqa: S314
        for activity in manifest.iter("activity"):
            if activity.get(android + "name") in (".PendantActivity", ".WorkshopActivity"):
                handled = (activity.get(android + "configChanges") or "").split("|")
                for change in ("orientation", "screenSize", "smallestScreenSize", "screenLayout", "uiMode", "density",
                               "fontScale", "keyboard", "keyboardHidden", "navigation", "locale"):  # fmt: skip
                    self.assertIn(change, handled, activity.get(android + "name"))


if __name__ == "__main__":
    unittest.main()
