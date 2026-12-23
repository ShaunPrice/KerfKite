"""Write the native editor's default project settings from the web editor's form.

    python scripts/editor_defaults.py           rewrite native/editor/default_settings.json
    python scripts/editor_defaults.py --check   exit 1 if the file differs from the page

A new project in the web editor takes its settings from the fields of studio/static/index.html, in the order of
`fields` in studio/static/app.js, typed as editorSettings() types them: the text fields keep their value and every
other field is a number. An input's value is its value attribute; a select's is its selected option, or else its
first. The native editor starts a new project from the file this writes, so the two start the same.
"""

import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
TARGET = ROOT / "native" / "editor" / "default_settings.json"


def js_number(text):
    """Number(text) for the plain decimal values the form uses."""
    text = text.strip()
    if not text:
        return 0
    value = float(text)
    return int(value) if value.is_integer() else value


def settings():
    html = (ROOT / "studio/static/index.html").read_text(encoding="utf-8")
    app = (ROOT / "studio/static/app.js").read_text(encoding="utf-8")
    fields = re.findall(r"'([^']+)'", re.search(r"const fields=\[([^\]]*)\]", app).group(1))
    text_fields = re.findall(
        r"'([^']+)'", re.search(r"function editorSettings\(\)\{.*?\[([^\]]*)\]\.includes", app).group(1)
    )
    result = {}
    for name in fields:
        select = re.search(r'<select[^>]*\bid="%s"[^>]*>(.*?)</select>' % re.escape(name), html, re.S)
        if select:
            options = re.findall(r"<option([^>]*)>", select.group(1))
            if not options:
                raise SystemExit(f"{name}: the select has no options in the page")
            chosen = next((o for o in options if re.search(r"\bselected\b", o)), options[0])
            value = re.search(r'value="([^"]*)"', chosen).group(1)
        else:
            field = re.search(r'<input[^>]*\bid="%s"[^>]*>' % re.escape(name), html)
            if not field:
                raise SystemExit(f"{name}: no field in the page")
            found = re.search(r'\bvalue="([^"]*)"', field.group(0))
            value = found.group(1) if found else ""
        result[name] = value if name in text_fields else js_number(value)
    return result


def main():
    text = json.dumps(settings(), indent=2) + "\n"
    if "--check" in sys.argv[1:]:
        if TARGET.read_text(encoding="utf-8") != text:
            print(f"{TARGET.relative_to(ROOT)} is out of date: run python scripts/editor_defaults.py")
            return 1
        return 0
    TARGET.write_text(text, encoding="utf-8")
    print(f"wrote {TARGET.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
