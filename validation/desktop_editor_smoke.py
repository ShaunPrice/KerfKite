"""Exercise an installed KerfKite Desktop (kerfkite-desktop) without connecting any machine.

    python validation/desktop_editor_smoke.py PROGRAM [--step] [--screen]

Runs the program's own check of its installation, then works its window as an assistant does (--assistant, in
simulation with a folder of its own): a drawing, a preview, the project saved and opened again, a STEP part with
--step, and the end. With --screen it also opens a project as a double-click does, on the display there is, and closes
its window; that needs Linux with xdotool, under xvfb-run where there is no screen.
"""

import argparse
import base64
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time


class Assistant:
    """The Model Context Protocol over the program's standard input and output: one request, one answer."""

    def __init__(self, program, folder, env):
        self.child = subprocess.Popen(
            [program, "--assistant", folder], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env
        )
        self.limit = threading.Timer(300, self.child.kill)
        self.limit.start()
        self.count = 0
        self.ask(
            "initialize",
            protocolVersion="2025-06-18",
            capabilities={},
            clientInfo={"name": "desktop_editor_smoke", "version": "1"},
        )
        self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def send(self, message):
        self.child.stdin.write(json.dumps(message).encode() + b"\n")
        self.child.stdin.flush()

    def ask(self, method, **params):
        self.count += 1
        self.send({"jsonrpc": "2.0", "id": self.count, "method": method, "params": params})
        for line in self.child.stdout:
            answer = json.loads(line)
            if answer.get("id") == self.count:
                if "error" in answer:
                    raise AssertionError(answer["error"])
                return answer["result"]
        raise AssertionError(f"The program ended during {method} (exit code {self.child.wait()})")

    def tool(self, name, /, **arguments):
        result = self.ask("tools/call", name=name, arguments=arguments)
        if result.get("isError"):
            raise AssertionError(f"{name}: {result['content']}")
        return result.get("structuredContent") or json.loads(result["content"][0]["text"])

    def quit(self):
        self.child.stdin.close()
        code = self.child.wait(60)
        assert code == 0, f"the program ended with {code}"

    def __enter__(self):
        return self

    def __exit__(self, *error):
        self.limit.cancel()
        if self.child.poll() is None:
            self.child.kill()


def self_check(program, step, env):
    run = subprocess.run([program, "--self-check"], stdout=subprocess.PIPE, env=env, timeout=300)
    text = run.stdout.decode("utf-8", "replace")
    print(text, end="")
    assert run.returncode == 0, f"--self-check ended with {run.returncode}"
    assert not step or "ok      STEP add-on" in text, "the STEP add-on is not installed"


def work(program, step, scratch, env):
    """Returns a project the program made."""
    folder = scratch / "assistant's files \u00e9"
    with Assistant(program, folder, env) as assistant:
        names = {tool["name"] for tool in assistant.ask("tools/list")["tools"]}
        assert {"workshop_command", "workshop_export", "workshop_upload", "design_call"} <= names, names
        assistant.tool("workshop_command", line="rect 60 40 10 10")
        code = (folder / assistant.tool("workshop_export", kind="gcode")["artifact"]).read_text()
        assert code.startswith("G21\nG90\n") and "G1" in code, code[:200]
        saved = (folder / assistant.tool("workshop_export", kind="project")["artifact"]).read_bytes()
        assert json.loads(saved)["objects"], "the project is empty"
        # A second object, then the project again: what is opened is what was saved.
        assistant.tool("workshop_command", line="rect 5 5 30 30")
        upload = assistant.tool(
            "workshop_upload", name="part.cncstudio.json", content_base64=base64.b64encode(saved).decode()
        )
        assistant.tool("workshop_action", action="upload", value=upload["artifact"], confirm="yes")
        again = (folder / assistant.tool("workshop_export", kind="gcode")["artifact"]).read_text()
        assert again == code, "the opened project makes another program than the saved one"
        if step:
            plate = [
                {"id": "base", "kind": "box", "size": [40, 30, 6]},
                {"id": "bore", "kind": "cylinder", "op": "cut", "radius": 4, "height": 8, "origin": [20, 15, -1]},
            ]
            model = {"version": 1, "features": plate}
            made = assistant.tool("design_call", action="solid-cad/step/export", payload={"model": model})
            document = (folder / made["artifact"]).read_bytes()
            assert document.startswith(b"ISO-10303-21;"), document[:80]
            content = base64.b64encode(document).decode()
            shape = assistant.tool("design_call", action="solid-cad/step/import", payload={"content": content})[
                "result"
            ]
            assert shape["solids"] == 1 and shape["faces"] == 7, shape
            print(f"STEP: a part written ({len(document)} bytes) and read again.")
        assistant.quit()
    print(f"Window: drawn, previewed ({len(code.splitlines())} lines), saved, opened again and closed.")
    return saved


def screen(program, project, scratch, env):
    file = scratch / "a project \u00e9.cncstudio.json"
    file.write_bytes(project)
    child = subprocess.Popen([program, file], env=env)
    try:
        for _ in range(120):
            time.sleep(0.5)
            assert child.poll() is None, f"the program ended with {child.returncode}"
            found = subprocess.run(
                ["xdotool", "search", "--onlyvisible", "--classname", "kerfkite-desktop"],
                capture_output=True,
                text=True,
            ).stdout.split()
            titles = [subprocess.check_output(["xdotool", "getwindowname", w], text=True).strip() for w in found]
            shown = [w for w, title in zip(found, titles) if title.startswith("a project")]
            if shown:
                break
        else:
            raise AssertionError(f"no window shows the project: {titles}")
        print("On the screen:", titles)
        # Ctrl+Q, as there may be no window manager to ask the window to close.
        subprocess.run(["xdotool", "windowfocus", "--sync", shown[0], "key", "ctrl+q"], check=True)
        assert child.wait(30) == 0, f"the program ended with {child.returncode}"
    finally:
        if child.poll() is None:
            child.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path)
    parser.add_argument("--step", action="store_true", help="the STEP add-on has to be there, and is used")
    parser.add_argument("--screen", action="store_true", help="also show the window on this display and close it")
    args = parser.parse_args()
    program = args.program.resolve()
    with tempfile.TemporaryDirectory(prefix="kerfkite desktop ", ignore_cleanup_errors=True) as tmp:
        scratch = Path(tmp)
        env = os.environ.copy()
        if sys.platform.startswith("linux"):
            for name in ("XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME"):
                env[name] = str(scratch / name)
        quiet = env if args.screen or not sys.platform.startswith("linux") else {**env, "QT_QPA_PLATFORM": "offscreen"}
        self_check(program, args.step, quiet)
        project = work(program, args.step, scratch, quiet)
        if args.screen:
            screen(program, project, scratch, env)
    print("KerfKite Desktop works.")


if __name__ == "__main__":
    main()
