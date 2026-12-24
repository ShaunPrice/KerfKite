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


def run():
    """Every check's last line, or an AssertionError with what a check printed."""
    environment = {name: value for name, value in os.environ.items() if name != 'JAVA_TOOL_OPTIONS'}
    files = sorted((SOURCES / 'test/standins').rglob('*.java'))
    for part in ('main', 'test'):
        files += [f for f in sorted((SOURCES / part / 'java').rglob('*.java')) if f.stem not in CAMERA]
    results = []
    with tempfile.TemporaryDirectory() as classes:
        subprocess.run(['javac', '-encoding', 'UTF-8', '-d', classes, *map(str, files)], check=True, env=environment)
        for check in CHECKS:
            command = ['java', '-cp', classes, 'au.cncstudio.pocket.' + check]
            done = subprocess.run(command, capture_output=True, text=True, timeout=120, env=environment, cwd=classes)
            assert done.returncode == 0, f'{check}:\n{done.stdout}{done.stderr}'
            results.append(done.stdout.strip().splitlines()[-1])
    return results


if __name__ == '__main__':
    if not shutil.which('javac') or not shutil.which('java'):
        raise SystemExit('A JDK (javac and java) is required.')
    print('\n'.join(run()))
