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

        # The terminal belongs to a shell, here this one process, which outlives the program. Without one a Mac takes the
        # terminal away from everybody as the program ends, and nobody could say how it was left.
        def shell(terminal, data, tell):
            os.setsid()
            fcntl.ioctl(terminal, termios.TIOCSCTTY, 0)
            program = os.fork()
            if program == 0:
                for standard in range(3):
                    os.dup2(terminal, standard)
                os.execv(WEB, [str(WEB), "--data-dir", data, "create-user", "ann"])  # noqa: S606
            os.write(tell, f"{program}\n".encode())
            signaled = os.WIFSIGNALED(os.waitpid(program, 0)[1])
            echo = bool(termios.tcgetattr(terminal)[3] & termios.ECHO)
            os.write(tell, f"{int(signaled)} {int(echo)}\n".encode())

        with tempfile.TemporaryDirectory() as data:
            for ending in ("Ctrl+C", signal.SIGTERM):
                keyboard, terminal = pty.openpty()
                told, tell = os.pipe()
                child = os.fork()
                if child == 0:
                    try:
                        signal.signal(
                            signal.SIGINT, lambda *_: None
                        )  # Ctrl+C is for the program; it gets the default again
                        shell(terminal, data, tell)
                    finally:
                        os._exit(0)
                os.close(tell)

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

                with os.fdopen(told) as said:
                    program = int(said.readline())
                    until = time.monotonic() + 20
                    while echo() and time.monotonic() < until:
                        time.sleep(0.02)
                    self.assertFalse(echo(), "the password is shown as it is typed")
                    if ending == "Ctrl+C":
                        os.write(keyboard, b"half a pass\x03")
                    else:
                        os.kill(program, ending)
                    signaled, echoes = said.readline().split()
                self.assertEqual(signaled, "1", "it goes on after " + str(ending))
                self.assertEqual(echoes, "1", "the terminal shows nothing that is typed after " + str(ending))
                os.waitpid(child, 0)
                os.close(terminal)
                shown.join(5)
                os.close(keyboard)


if __name__ == "__main__":
    unittest.main()
