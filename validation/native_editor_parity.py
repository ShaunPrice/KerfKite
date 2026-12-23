"""The native editor saves and machines a project as the web editor does.

    python validation/native_editor_parity.py --browser /usr/bin/google-chrome [--editor PATH] [--server PATH]

For each project (the native editor's test projects and the examples), the web editor in a browser opens it and
produces the text it would save (projects.js artifact('project')), and `kerfkite-editor --derived` produces the
native editor's. The two must be the same bytes. The program from `kerfkite-editor --gcode`, made by the core in
the editor's own process, must also be the same lines as the program the Studio server generates for the web
editor's machining project. Everything runs in simulation on the loopback; no machine is connected.
"""

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

from playwright.sync_api import sync_playwright

sys.path.insert(0, str(Path(__file__).resolve().parent))
from native_servers import program, studio  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


def editor_path(given):
    if given:
        return str(Path(given).resolve())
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
    raise SystemExit("kerfkite-editor was not found: build native/ with Qt 6 (docs/NATIVE-EDITOR.md) or pass --editor")


# Edits made in both editors: the native editor's own, and the same change made to the web editor's model as its
# tools make it.
EDITS = {
    "native/editor/tests/fixtures/layers.cncstudio.json": [
        {"edit": "layer-output", "layer": "layer_profile", "on": False},
        {"edit": "layer-visible", "layer": "default", "on": False},
        {"edit": "move", "object": 0, "dx": 12.5, "dy": -3.25},
        {"edit": "rename", "object": 1, "name": "Renamed groove"},
        {"edit": "delete", "object": 3},
    ],
    "native/editor/tests/fixtures/laser.cncstudio.json": [{"edit": "move", "object": 1, "dx": 0.1, "dy": 0.2}],
}

WEB_EDITS = """(edits) => {
    for (const e of edits) {
        if (e.edit === 'layer-output') CNCDesignLayers.update(e.layer, {output: e.on});
        else if (e.edit === 'layer-visible') CNCDesignLayers.update(e.layer, {visible: e.on});
        else if (e.edit === 'move') objects[e.object].paths = objects[e.object].paths.map(path => path.map(([x, y]) => [x + e.dx, y + e.dy]));
        else if (e.edit === 'rename') objects[e.object].name = e.name;
        else if (e.edit === 'delete') objects.splice(e.object, 1);
    }
    invalidate(); draw();
    return artifact('project').content;
}"""


def native(editor, mode, project, *extra):
    result = subprocess.run([editor, mode, *extra, str(project)], capture_output=True, check=False)  # noqa: S603
    if result.returncode:
        raise SystemExit(f"FAIL kerfkite-editor {mode} {project.name}: {result.stderr.decode(errors='replace')}")
    return result.stdout


def first_difference(a, b, where="$"):
    """Where two JSON values first differ, for the report."""
    if type(a) is not type(b):
        return f"{where}: {type(a).__name__} against {type(b).__name__}"
    if isinstance(a, dict):
        if list(a) != list(b):
            return f"{where}: members {list(a)[:8]} against {list(b)[:8]}"
        for key in a:
            found = first_difference(a[key], b[key], f"{where}.{key}")
            if found:
                return found
        return None
    if isinstance(a, list):
        if len(a) != len(b):
            return f"{where}: {len(a)} items against {len(b)}"
        for i, (x, y) in enumerate(zip(a, b, strict=True)):
            found = first_difference(x, y, f"{where}[{i}]")
            if found:
                return found
        return None
    return None if a == b else f"{where}: {a!r} against {b!r}"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--browser", required=True, help="Chromium or Chrome executable")
    parser.add_argument("--editor", help="kerfkite-editor (default: KERFKITE_EDITOR or build/native/editor)")
    parser.add_argument("--server", help="kerfkite-studio (default: KERFKITE_STUDIO or build/native)")
    args = parser.parse_args()
    editor = editor_path(args.editor)
    projects = sorted((ROOT / "native/editor/tests/fixtures").glob("*.cncstudio.json"))
    projects += sorted((ROOT / "examples").rglob("*.cncstudio.json"))
    failures = 0
    with studio(program("kerfkite-studio", args.server, "KERFKITE_STUDIO")) as server, sync_playwright() as p:
        browser = p.chromium.launch(executable_path=args.browser, args=["--headless=new"])
        page = browser.new_page(viewport={"width": 1440, "height": 980})
        page.on("dialog", lambda dialog: dialog.accept())
        page.goto(server.url)
        page.evaluate("() => window.studioReady")
        for project in projects:
            name = project.relative_to(ROOT).as_posix()
            web = page.evaluate(
                """async ({name, text}) => {
                    await loadFile(new File([text], name, {type: 'application/json'}), 'project');
                    const saved = artifact('project').content;
                    const job = await api('generate', machiningProject());
                    return {saved, lines: job.lines};
                }""",
                {"name": project.name, "text": project.read_text(encoding="utf-8")},
            )
            derived = native(editor, "--derived", project).decode("utf-8")
            if derived == web["saved"]:
                print(f"PASS {name}: the same text as the web editor saves ({len(derived)} bytes)")
            else:
                failures += 1
                where = first_difference(json.loads(web["saved"]), json.loads(derived))
                print(f"FAIL {name}: the saved text differs ({where or 'formatting only'})")
            if name in EDITS:
                web_edited = page.evaluate(WEB_EDITS, EDITS[name])
                edited = native(editor, "--derived-after", project, json.dumps(EDITS[name])).decode("utf-8")
                if edited == web_edited:
                    print(f"PASS {name}: the same text after {len(EDITS[name])} edit(s)")
                else:
                    failures += 1
                    where = first_difference(json.loads(web_edited), json.loads(edited))
                    print(f"FAIL {name}: the text after editing differs ({where or 'formatting only'})")
            program_lines = native(editor, "--gcode", project).decode("utf-8").split("\n")[:-1]
            if program_lines == web["lines"]:
                print(f"PASS {name}: the same program as the Studio server ({len(program_lines)} lines)")
            else:
                failures += 1
                at = next((i for i, (a, b) in enumerate(zip(program_lines, web["lines"])) if a != b), None)
                print(
                    f"FAIL {name}: the program differs at line {at} ({len(program_lines)} against {len(web['lines'])})"
                )
        browser.close()
    if failures:
        raise SystemExit(f"{failures} check(s) failed")


if __name__ == "__main__":
    main()
