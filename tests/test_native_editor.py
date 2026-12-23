"""The native editor's defaults follow the web editor's form, and an unchanged project is saved as it was read.

The editor is taken from KERFKITE_EDITOR or build/native/editor; without it those tests are skipped.
validation/native_editor_parity.py compares the native editor with the web editor itself in a browser.
"""

import os
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
FIXTURES = sorted((ROOT / "native/editor/tests/fixtures").glob("*.cncstudio.json"))


def editor():
    if os.environ.get("KERFKITE_EDITOR"):
        return os.environ["KERFKITE_EDITOR"]
    suffix = ".exe" if os.name == "nt" else ""
    for candidate in (
        ROOT / "build/native/editor" / ("kerfkite-editor" + suffix),
        ROOT / "build/native/editor/Release" / ("kerfkite-editor" + suffix),
        ROOT / "build/native/editor/kerfkite-editor.app/Contents/MacOS/kerfkite-editor",
    ):
        if candidate.is_file():
            return str(candidate)
    return None


EDITOR = editor()


def run(*args):
    return subprocess.run([EDITOR, *args], capture_output=True, check=False)  # noqa: S603


class DefaultsTest(unittest.TestCase):
    def test_defaults_follow_the_form(self):
        result = subprocess.run(  # noqa: S603
            [sys.executable, str(ROOT / "scripts/editor_defaults.py"), "--check"], capture_output=True, text=True
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


@unittest.skipUnless(EDITOR, "kerfkite-editor is not built: build native/ with Qt 6 into build/native")
class EditorTest(unittest.TestCase):
    def test_unchanged_projects_keep_their_bytes(self):
        for project in FIXTURES + sorted((ROOT / "examples").rglob("*.cncstudio.json")):
            with self.subTest(project=project.name):
                saved = run("--saved", str(project))
                self.assertEqual(saved.returncode, 0, saved.stderr)
                self.assertEqual(saved.stdout, project.read_bytes())

    def test_test_projects_are_as_derived(self):
        # The test projects are kept as both editors derive them, so their own settings are current.
        for project in FIXTURES:
            with self.subTest(project=project.name):
                derived = run("--derived", str(project))
                self.assertEqual(derived.returncode, 0, derived.stderr)
                self.assertEqual(derived.stdout, project.read_bytes())

    def test_programs(self):
        for project in FIXTURES:
            with self.subTest(project=project.name):
                program = run("--gcode", str(project))
                self.assertEqual(program.returncode, 0, program.stderr)
                lines = program.stdout.decode().splitlines()
                self.assertGreater(len(lines), 20)
                self.assertTrue(program.stdout.endswith(b"\n"))

    def test_refused_file(self):
        result = run("--saved", str(ROOT / "native/editor/default_settings.json"))
        self.assertEqual(result.returncode, 2)
        self.assertIn(b"Invalid project file", result.stderr)


if __name__ == "__main__":
    unittest.main()
