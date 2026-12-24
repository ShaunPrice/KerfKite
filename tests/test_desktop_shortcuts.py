"""The desktop packages put KerfKite Studio where a new user looks for it."""

import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import unittest.mock

ROOT = Path(__file__).resolve().parents[1]
DESKTOP = ROOT / "packaging/desktop"


def go(*args, **env):
    return subprocess.run(
        ["go", *args],
        cwd=DESKTOP,
        env={**os.environ, "GO111MODULE": "off", "CGO_ENABLED": "0", **env},
        capture_output=True,
        text=True,
        timeout=600,
    )


@unittest.skipIf(os.name == "nt", "a shell script")
class SourceInstallTests(unittest.TestCase):
    def test_a_failing_self_test_stops_the_install_with_the_oldest_cmake(self):
        # CMake 3.16's ctest does not know --test-dir: it takes no notice of it and finds no tests where it is run.
        with tempfile.TemporaryDirectory() as folder:
            tools = {
                "cmake": 'mkdir -p "$TREE"',
                "ctest": '[ "$PWD" = "$TREE" ] && echo "a self-test failed" && exit 8; echo "No tests were found!!!"',
            }
            root = Path(folder).resolve() / "checkout"
            shutil.copytree(ROOT / "scripts", root / "scripts")
            for name, script in tools.items():
                tool = Path(folder) / "bin" / name
                tool.parent.mkdir(exist_ok=True)
                tool.write_text("#!/bin/sh\n" + script + "\n")
                tool.chmod(0o755)
            path = f"{folder}/bin{os.pathsep}{os.environ['PATH']}"
            done = subprocess.run(
                ["sh", str(root / "scripts/install.sh")],
                env={**os.environ, "PATH": path, "TREE": str(root / "build/native")},
                capture_output=True,
                text=True,
            )
            self.assertEqual(done.returncode, 8, done.stdout + done.stderr)


class WindowsInstallerTests(unittest.TestCase):
    script = (DESKTOP / "windows.nsi").read_text()

    def test_start_menu_is_always_installed_and_desktop_is_a_choice(self):
        studio = self.script.split('Section "KerfKite Studio and its Start menu shortcut" SecStudio', 1)[1]
        studio = studio.split("SectionEnd", 1)[0]
        self.assertIn("SectionIn RO", studio)
        self.assertIn('CreateShortcut "$SMPROGRAMS\\KerfKite Studio.lnk"', studio)
        desktop = self.script.split('Section "Desktop shortcut" SecDesktop', 1)[1].split("SectionEnd", 1)[0]
        self.assertIn('CreateShortcut "$DESKTOP\\KerfKite Studio.lnk"', desktop)
        self.assertIn("!insertmacro MUI_PAGE_COMPONENTS", self.script)
        self.assertLess(self.script.index("MUI_PAGE_COMPONENTS"), self.script.index("MUI_PAGE_INSTFILES"))

    def test_uninstall_and_reinstall_remove_the_desktop_shortcut(self):
        uninstall = self.script.split('Section "Uninstall"', 1)[1]
        self.assertIn('Delete "$SMPROGRAMS\\KerfKite Studio.lnk"', uninstall)
        self.assertIn('Delete "$DESKTOP\\KerfKite Studio.lnk"', uninstall)
        studio = self.script.split("SecStudio", 1)[1].split("SectionEnd", 1)[0]
        self.assertIn('Delete "$DESKTOP\\KerfKite Studio.lnk"', studio)

    def test_the_desktop_editor_is_a_component_that_goes_as_it_came(self):
        editor = self.script.split('SecEditor\n', 1)[1].split("SectionEnd", 1)[0]
        self.assertIn('CreateShortcut "$SMPROGRAMS\\KerfKite Desktop.lnk"', editor)
        # Offered for .json files under Open with, never made the program that opens them.
        self.assertIn('WriteRegStr HKCU "${EDITOR_KEY}\\SupportedTypes" ".json"', editor)
        self.assertNotIn('"Software\\Classes\\.json"', self.script)
        gone = self.script.split("!macro ForgetEditor", 1)[1].split("!macroend", 1)[0]
        for what in (
            "RemoveEditor",
            "$SMPROGRAMS\\KerfKite Desktop.lnk",
            "$DESKTOP\\KerfKite Desktop.lnk",
            "${EDITOR_KEY}",
        ):
            self.assertIn(what, gone)
        self.assertIn("!insertmacro ForgetEditor", self.script.split('Section "Uninstall"', 1)[1])

    def test_setup_waits_for_every_program_that_may_be_running(self):
        # Windows does not replace the file of a running program: Setup would stop with half of it changed.
        check = self.script.split("Function ${un}StopWhileRunning", 1)[1].split("FunctionEnd", 1)[0]
        pushed = re.findall(r'Push "(.+?)"', check)
        programs = {name + ".exe" for name in packaging_script().NATIVE_PROGRAMS}
        programs |= {"KerfKite.exe", "KerfKiteNative.exe", "kerfkite-desktop.exe", "kerfkite-step.exe"}
        self.assertEqual(sorted(pushed), sorted(programs))
        self.assertIn(f"StrCpy $1 {len(pushed)}\n", check)

    def test_only_a_setup_for_the_checks_leaves_out_the_edition_of_windows(self):
        self.assertIn("!ifndef FOR_CHECKS\n  ClearErrors\n  InitPluginsDir", self.script)
        self.assertIn("--check-windows", self.script)
        workflows = {path.name: path.read_text() for path in (ROOT / ".github/workflows").glob("*.yml")}
        self.assertEqual(
            [name for name, text in workflows.items() if "--setup-for-checks" in text], ["desktop-editor.yml"]
        )

    @unittest.skipUnless(shutil.which("makensis"), "NSIS is not installed")
    def test_installer_compiles_with_the_desktop_editor(self):
        build = packaging_script()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            for name in (
                "payload/KerfKite.exe",
                "payload/LICENSE",
                "desktop/kerfkite-desktop.exe",
                "desktop/plugins/platforms/qwindows.dll",
            ):
                (work / name).parent.mkdir(parents=True, exist_ok=True)
                (work / name).write_text("stand-in\n")
            removal = build.deletions(work / "desktop")
            self.assertEqual(
                removal.splitlines(),
                [
                    '  Delete "$INSTDIR\\plugins\\platforms\\qwindows.dll"',
                    '  RMDir "$INSTDIR\\plugins\\platforms"',
                    '  RMDir "$INSTDIR\\plugins"',
                    '  Delete "$INSTDIR\\kerfkite-desktop.exe"',
                ],
            )
            (work / "installed.nsh").write_text(
                f"!macro RemoveLibraries\n!macroend\n!macro RemoveEditor\n{removal}\n!macroend\n"
            )
            build.Image.new("RGBA", (256, 256), (17, 99, 104, 255)).save(work / "app.ico", sizes=[(16, 16), (256, 256)])
            shutil.copy(DESKTOP / "windows.nsi", work)
            for extra, name in (
                ((), "KerfKite-Windows-x64-Setup.exe"),
                (("-DFOR_CHECKS",), "KerfKite-Setup-for-checks.exe"),
            ):
                command = ["makensis", "-V2", "-WX", "-DSTUDIO_VERSION=0.0.0", *extra, "windows.nsi"]
                run = subprocess.run(command, cwd=work, capture_output=True, text=True, timeout=300)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertTrue((work / name).is_file())

    @unittest.skipUnless(shutil.which("makensis"), "NSIS is not installed")
    def test_installer_compiles(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            (work / "payload").mkdir()
            for name in ("KerfKite.exe", "LICENSE"):
                (work / "payload" / name).write_text("stand-in\n")
            from PIL import Image

            Image.new("RGBA", (256, 256), (17, 99, 104, 255)).save(work / "app.ico", sizes=[(16, 16), (256, 256)])
            shutil.copy(DESKTOP / "windows.nsi", work)
            run = subprocess.run(
                ["makensis", "-V2", "-WX", "-DSTUDIO_VERSION=0.0.0", "windows.nsi"],
                cwd=work,
                capture_output=True,
                text=True,
                timeout=300,
            )
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertTrue((work / "KerfKite-Windows-x64-Setup.exe").is_file())


@unittest.skipUnless(shutil.which("go"), "Go is not installed")
class LauncherTests(unittest.TestCase):
    def test_launcher_shortcut_logic(self):
        for args in (["vet", "."], ["test", "-count=1", "."]):
            run = go(*args)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_launcher_builds_for_each_release_platform(self):
        with tempfile.TemporaryDirectory() as tmp:
            targets = (
                ("windows", "amd64"),
                ("darwin", "arm64"),
                ("darwin", "amd64"),
                ("linux", "arm64"),
                ("linux", "amd64"),
            )
            for goos, arch in targets:
                run = go("build", "-o", str(Path(tmp) / f"{goos}-{arch}"), ".", GOOS=goos, GOARCH=arch)
                self.assertEqual(run.returncode, 0, f"{goos}/{arch}: {run.stderr}")


def packaging_script():
    sys.path.insert(0, str(DESKTOP))
    try:
        import build
    finally:
        sys.path.pop(0)
    return build


@unittest.skipUnless(shutil.which("go") and importlib.util.find_spec("PIL"), "Go or Pillow is not installed")
class MacApplicationTests(unittest.TestCase):
    def test_programs_beside_the_program_the_rest_among_the_resources_and_all_of_it_signed(self):
        build = packaging_script()
        with tempfile.TemporaryDirectory() as tmp:
            native, app = Path(tmp) / "native", Path(tmp) / "KerfKite Desktop.app"
            bundle = "desktop/kerfkite-desktop.app/Contents"
            for name in (
                "kerfkite-pendant-tls",
                "step/kerfkite-step",
                "step/libTKernel.7.9.dylib",
                "step/open-cascade/LICENSE_LGPL_21.txt",
                "desktop/desktop-notices/NOTICE.txt",
                f"{bundle}/MacOS/kerfkite-desktop",
                f"{bundle}/Frameworks/QtCore.framework/Versions/A/QtCore",
                f"{bundle}/PlugIns/platforms/libqcocoa.dylib",
                f"{bundle}/Resources/qt.conf",
            ):
                (native / name).parent.mkdir(parents=True, exist_ok=True)
                (native / name).touch()
            with unittest.mock.patch.object(build, "run") as run:
                build.mac_editor(app, native)
            programs = sorted(path.name for path in (app / "Contents/MacOS").iterdir())
            self.assertEqual(
                programs, ["kerfkite-desktop", "kerfkite-pendant-tls", "kerfkite-step", "libTKernel.7.9.dylib"]
            )
            for name in (
                "static/monitor.html",
                "open-cascade/LICENSE_LGPL_21.txt",
                "desktop-notices/NOTICE.txt",
                "KerfKite.icns",
                "LICENSE",
            ):
                self.assertTrue((app / "Contents/Resources" / name).is_file(), name)
            signed = [call.args[-1].relative_to(app).as_posix() for call in run.call_args_list if "--sign" in call.args]
            self.assertEqual(signed[-1], ".")
            self.assertEqual(
                sorted(signed[:-1]),
                [
                    "Contents/Frameworks/QtCore.framework",
                    "Contents/MacOS/kerfkite-pendant-tls",
                    "Contents/MacOS/kerfkite-step",
                    "Contents/MacOS/libTKernel.7.9.dylib",
                    "Contents/PlugIns/platforms/libqcocoa.dylib",
                ],
            )


class LinuxPackageTests(unittest.TestCase):
    def test_portable_archive_carries_the_shortcut_icon(self):
        source = (DESKTOP / "build.py").read_text()
        linux = source.split("def linux(", 1)[1].split("\ndef ", 1)[0]
        self.assertIn('dest / "kerfkite-studio.png"', linux)
        self.assertLess(linux.index('dest / "kerfkite-studio.png"'), linux.index('"tar",'))


if __name__ == "__main__":
    unittest.main()
