"""Run Pocket's own code on this computer: its rules, its drawings and its two screens, without a phone or an SDK.

The screens run against small stand-ins for the parts of Android they use (android/app/src/test/standins), and the
pendant against a receiver on the loopback interface. The camera is not part of it: see pairing_qr_check.py. Needs a
JDK (`javac` and `java`) on PATH.

    python validation/pocket_logic_check.py
"""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile

SOURCES = Path(__file__).resolve().parents[1] / 'android/app/src'
CHECKS = ('PickingCheck', 'PendantRulesCheck', 'PinnedTlsCheck', 'PendantActivityCheck', 'WorkshopActivityCheck')
CAMERA = ('ScanActivity', 'QrFrames', 'QrFramesCheck')  # these need Android's camera and the QR library


def tool(name):
    """java or javac: of a newer JDK that a build computer has beside the one on its PATH, or that one."""
    for version in (21, 17):
        home = os.environ.get(f'JAVA_HOME_{version}_X64') or os.environ.get(f'JAVA_HOME_{version}_arm64')
        found = home and shutil.which(name, path=str(Path(home) / 'bin'))
        if found:
            return found
    return name


def run():
    """Every check's last line, or an AssertionError with what a check printed."""
    environment = {name: value for name, value in os.environ.items() if name != 'JAVA_TOOL_OPTIONS'}
    files = sorted((SOURCES / 'test/standins').rglob('*.java'))
    for part in ('main', 'test'):
        files += [f for f in sorted((SOURCES / part / 'java').rglob('*.java')) if f.stem not in CAMERA]
    results = []
    with tempfile.TemporaryDirectory() as classes:
        subprocess.run(
            [tool('javac'), '-encoding', 'UTF-8', '-d', classes, *map(str, files)], check=True, env=environment
        )
        for check in CHECKS:
            command = [tool('java'), '-cp', classes, 'au.cncstudio.pocket.' + check]
            done = subprocess.run(command, capture_output=True, text=True, timeout=120, env=environment, cwd=classes)
            assert done.returncode == 0, f'{check}:\n{done.stdout}{done.stderr}'
            results.append(done.stdout.strip().splitlines()[-1])
    return results


if __name__ == '__main__':
    if not shutil.which('javac') or not shutil.which('java'):
        raise SystemExit('A JDK (javac and java) is required.')
    print('\n'.join(run()))
