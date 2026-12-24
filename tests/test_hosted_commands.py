"""The commands of the hosted editor's program, kerfkite-web, in a terminal. Skipped where it is not built."""

import os
from pathlib import Path
import signal
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
WEB = Path(os.environ.get("KERFKITE_WEB") or ROOT / "build/native/kerfkite-web")


@unittest.skipIf(sys.platform == "win32" or not WEB.is_file(), "needs a built kerfkite-web and a terminal")
class PasswordPromptTests(unittest.TestCase):
    def test_an_interrupted_prompt_gives_the_terminal_its_echo_back(self):
        import fcntl
        import pty
        import termios

        with tempfile.TemporaryDirectory() as data:
            for ending in ("Ctrl+C", signal.SIGTERM):
                keyboard, terminal = pty.openpty()
                child = os.fork()
                if child == 0:
                    os.setsid()
                    fcntl.ioctl(terminal, termios.TIOCSCTTY, 0)
                    for standard in range(3):
                        os.dup2(terminal, standard)
                    os.execv(WEB, [str(WEB), "--data-dir", data, "create-user", "ann"])  # noqa: S606

                # As a terminal does, or a Mac holds the program back until what it wrote has been read.
                def show(keyboard=keyboard):
                    try:
                        while os.read(keyboard, 256):
                            pass
                    except OSError:
                        pass

                shown = threading.Thread(target=show, daemon=True)
                shown.start()

                def echo(terminal=terminal):
                    return bool(termios.tcgetattr(terminal)[3] & termios.ECHO)

                until = time.monotonic() + 20
                while echo() and time.monotonic() < until:
                    time.sleep(0.02)
                self.assertFalse(echo(), "the password is shown as it is typed")
                if ending == "Ctrl+C":
                    os.write(keyboard, b"half a pass\x03")
                else:
                    os.kill(child, ending)
                status = os.waitpid(child, 0)[1]
                self.assertTrue(os.WIFSIGNALED(status), "it goes on after " + str(ending))
                self.assertTrue(echo(), "the terminal shows nothing that is typed after " + str(ending))
                os.close(terminal)
                shown.join(5)
                os.close(keyboard)


if __name__ == "__main__":
    unittest.main()
