"""Write the notices of the third-party code inside the Qt libraries KerfKite's packages carry.

    python scripts/build_qt_notices.py <qtbase source folder>

Qt records each piece of other people's code in a qt_attribution.json beside it. This gathers those of Qt Core, Gui,
Widgets, PrintSupport and Network on Windows, macOS and Linux into native/desktop/package/notices/QT-THIRD-PARTY.txt. Qt
Multimedia, for the live camera, has other people's code only in its FFmpeg plugin, which no package carries. Run it
again when desktop-editor.yml moves to another release of Qt.
"""

import json
from pathlib import Path
import re
import sys

OUTPUT = Path(__file__).resolve().parents[1] / "native/desktop/package/notices/QT-THIRD-PARTY.txt"
MODULES = {"qtcore", "qtgui", "qtwidgets", "qtprintsupport", "qtnetwork"}
OTHER_PLATFORMS = {"dejayvu", "wasm", "android"}  # beginnings of the Ids that only Android and WebAssembly have
RULE = "=" * 100


def attributions(source):
    for file in sorted(source.glob("src/**/qt_attribution.json")):
        found = json.loads(file.read_text(encoding="utf-8"), strict=False)
        for entry in found if isinstance(found, list) else [found]:
            if entry.get("QDocModule") in MODULES and not entry["Id"].startswith(tuple(OTHER_PLATFORMS)):
                yield file.parent, entry


def main():
    source = Path(sys.argv[1])
    version = re.search(r'QT_REPO_MODULE_VERSION "([\d.]+)"', (source / ".cmake.conf").read_text()).group(1)
    out = [
        f"Third-party code in Qt {version}'s Core, Gui, Widgets, PrintSupport and Network libraries and their plugins,",
        "from the attributions in Qt's own source. Some of it is on one platform only.",
        "",
    ]
    for folder, entry in attributions(source):
        out += [RULE, f"{entry['Name']}{' ' + entry['Version'] if entry.get('Version') else ''}: {entry['License']}"]
        out += [entry["Homepage"]] if entry.get("Homepage") else []
        written = entry.get("Copyright") or ""
        out += [written] if isinstance(written, str) else written
        files = entry.get("LicenseFiles") or ([entry["LicenseFile"]] if entry.get("LicenseFile") else [])
        for name in files:
            out += ["", (folder / name).read_text(encoding="utf-8", errors="replace").strip()]
        out.append("")
    text = "\n".join(line.rstrip() for line in "\n".join(out).splitlines())
    OUTPUT.write_text(text.strip() + "\n", encoding="utf-8", newline="\n")
    print(f"{OUTPUT}: {text.count(RULE)} notices")


if __name__ == "__main__":
    main()
