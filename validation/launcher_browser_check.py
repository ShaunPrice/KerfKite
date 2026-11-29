"""Press the desktop launcher's buttons in a real browser, as a person does.

    python validation/launcher_browser_check.py path/to/KerfKite --browser /usr/bin/google-chrome

The launcher accepts a button press only when the browser names the launcher as the page it came from.
validation/installer_smoke.py posts the form itself; this check lets Chromium send the request, so the
launcher's own response headers decide what the browser reports. It starts in simulation with the web
browser interface, waits for the workshop, checks Studio answers, then quits through the launcher. No
machine is connected and the launcher's data folder is temporary.
"""

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from urllib.error import URLError
from urllib.request import urlopen

from playwright.sync_api import sync_playwright

LAUNCH = "http://127.0.0.1:18764/"
STUDIO = "http://127.0.0.1:18765/"


def wait_for_launcher(proc):
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            raise SystemExit("FAIL the launcher exited before showing its page")
        try:
            with urlopen(LAUNCH, timeout=3) as response:
                if b"Choose your workshop" in response.read():
                    return
        except (OSError, URLError):
            pass
        time.sleep(0.3)
    raise SystemExit("FAIL the launcher page did not appear")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("launcher", type=Path, help="the KerfKite launcher executable")
    parser.add_argument("--browser", required=True, help="Chromium or Chrome executable")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        data = Path(temp)
        env = {**os.environ, "KERFKITE_DATA_DIR": str(data / "data")}
        if sys.platform.startswith("linux"):
            # Keep any shortcut the launcher offers out of the person's own folders.
            (data / "Desktop").mkdir()
            env.update(XDG_DATA_HOME=str(data / "share"), XDG_DESKTOP_DIR=str(data / "Desktop"))
        proc = subprocess.Popen([str(args.launcher)], env=env)
        try:
            wait_for_launcher(proc)
            with sync_playwright() as p:
                browser = p.chromium.launch(executable_path=args.browser, args=["--headless=new"])
                page = browser.new_page()
                origins = []
                page.on("request", lambda r: r.method == "POST" and origins.append(r.headers.get("origin")))
                page.goto(LAUNCH)
                page.select_option('select[name="interface"]', "browser")
                page.uncheck('input[name="remember"]')
                page.click('button[value="launch"]')
                try:
                    page.wait_for_selector("text=Your workshop is ready", timeout=60000)
                except Exception as error:
                    body = page.inner_text("body")[:200]
                    raise SystemExit(f"FAIL Start workshop was not accepted (Origin {origins!r}): {body}") from error
                print(f"PASS Start workshop accepted from the browser (Origin {origins[-1]})")
                with urlopen(STUDIO + "api/session", timeout=8) as response:
                    session = json.loads(response.read())
                if session.get("hardware_enabled") is not False:
                    raise SystemExit("FAIL Studio did not start in simulation")
                print("PASS Studio answers in simulation")
                page.click('button[value="quit"]')
                page.wait_for_selector("text=KerfKite is closing", timeout=15000)
                browser.close()
            proc.wait(timeout=20)
            print("PASS Quit KerfKite accepted from the browser and the launcher stopped")
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=10)


if __name__ == "__main__":
    main()
