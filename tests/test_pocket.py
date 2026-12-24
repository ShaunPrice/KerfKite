"""Pocket's code on this computer, with stand-ins for Android (validation/pocket_logic_check.py)."""

import importlib.util
from pathlib import Path
import shutil
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / "validation/pocket_logic_check.py"


@unittest.skipUnless(shutil.which("javac") and shutil.which("java"), "A JDK is not installed")
class PocketTests(unittest.TestCase):
    def test_rules_drawings_and_screens(self):
        spec = importlib.util.spec_from_file_location("pocket_logic_check", SCRIPT)
        check = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(check)
        self.assertEqual(len(check.run()), len(check.CHECKS))


if __name__ == "__main__":
    unittest.main()
