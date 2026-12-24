"""Record what the web editor makes of the steps in native/tests/data/web-editor.json, for the desktop editor's tests.

Each entry holds steps (which field gets which value, which button is pressed) and the project the web editor saved after
them. This does the steps again in the editor itself, in Qt's Chromium, and writes the projects anew. An entry without
steps was made from files of other programs and is kept. The desktop editor does the same steps in
native/tests/desktop/whole.cpp and opens the same projects in tests/js/desktop-projects.test.cjs.

Needs PyQt6-WebEngine (Ubuntu: python3-pyqt6.qtwebengine) and a build of kerfkite-studio.
Run: python validation/record_web_editor.py
"""

import base64
import json
import os
import subprocess
import sys
import time

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from native_servers import ROOT, STATIC, program  # noqa: E402
from PyQt6.QtCore import QUrl  # noqa: E402
from PyQt6.QtWebEngineWidgets import QWebEngineView  # noqa: E402
from PyQt6.QtWidgets import QApplication  # noqa: E402

DATA = ROOT / 'native' / 'tests' / 'data' / 'web-editor.json'
PORT = 18771
# What a new project begins with here, in both editors.
FIRST = {
    'mode': 'router', 'protocol': 'grbl', 'operation': 'line', 'feed': 600, 'power': 1000, 'depth': 1, 'step': 0.5, 'width': 400, 'height': 300,
    'laser_pattern': 'continuous', 'lead_shape': 'straight', 'lead_in': 0, 'passes': 1, 'tool_diameter': 3.175, 'stepover': 1, 'safe': 5, 'plunge': 100,
    'pen_lift': 'z', 'pen_nib': 0, 'knife_offset': 0.25, 'interval': 0.2, 'kerf': 0.1, 'pen_up_power': 0,
}  # fmt: skip
HELPERS = """
window.prompts=[];window.prompt=(t,d)=>prompts.length?String(prompts.shift()):d;window.confirm=()=>true;window.download=()=>{};
window.pause=ms=>new Promise(r=>setTimeout(r,ms));
window.put=(id,v)=>{const e=$(id);if(!e)throw Error('no '+id);if(e.type==='checkbox')e.checked=!!v;else e.value=v;
  for(const t of ['input','change'])e.dispatchEvent(new Event(t,{bubbles:true}));};
window.settled=async()=>{let last='';for(let i=0;i<100;i++){const now=JSON.stringify(objects).length+$('message').textContent+$('solid-status').textContent;
  if(now===last&&!/\\u2026$/.test(now))return;last=now;await pause(80);}};
window.press=async e=>{(typeof e==='string'?$(e):e).click();await pause(60);await settled();};
window.give=async(id,name,bytes)=>{const d=new DataTransfer();d.items.add(new File([Uint8Array.from(atob(bytes),c=>c.charCodeAt(0))],name));
  $(id).files=d.files;$(id).dispatchEvent(new Event('change',{bubbles:true}));await pause(300);};
window.tick=async()=>{for(let i=0;i<2;i++){document.querySelectorAll('#layoutSelection input').forEach(e=>e.checked=true);await pause(60);}};1
"""


class Page:
    def __init__(self):
        self.app = QApplication(sys.argv[:1])
        self.view = QWebEngineView()
        self.view.resize(1280, 900)
        self.view.show()

    def until(self, done, seconds=120):
        end = time.time() + seconds
        while not done():
            if time.time() > end:
                raise TimeoutError
            self.app.processEvents()
            time.sleep(0.002)

    def open(self, url):
        loaded = []
        self.view.loadFinished.connect(loaded.append)
        self.view.load(QUrl(url))
        self.until(lambda: loaded)

    def value(self, script):
        got = []
        self.view.page().runJavaScript(script, got.append)
        self.until(lambda: got)
        return got[0]

    def run(self, body):
        self.value(
            'window.__done=null;(async()=>{'
            + body
            + '})().then(v=>{__done=JSON.stringify({value:v??null})},e=>{__done=JSON.stringify({error:String(e)})});1'
        )
        while not (done := self.value('window.__done')):
            pass
        done = json.loads(done)
        if 'error' in done:
            raise RuntimeError(done['error'])
        return done['value']


def script(step, projects):
    kind, rest, quote = step[0], step[1:], json.dumps
    if kind == 'set':
        return f'put({quote(rest[0])},{quote(rest[1])});'
    if kind == 'click':
        return f'await press({quote(rest[0])});'
    if kind == 'sel':
        return f'selected={rest[0][-1] if rest[0] else -1};draw();'
    if kind == 'wait':
        return f'await pause({rest[0]});await settled();'
    if kind == 'checkall':
        return 'await tick();'
    if kind == 'prompt':
        return f'prompts={quote([value for _, value in rest[1]])};await press({quote(rest[0])});'
    if kind == 'button':
        return (
            f"await press([...document.querySelectorAll('button')].find(b=>b.textContent.trim()==={quote(rest[0])}));"
        )
    if kind == 'tab':
        return f"await press('design-tab-{rest[0]}');"
    if kind == 'cmd':
        return f'await KerfKiteCAD.execute({quote(rest[0])});'
    if kind == 'load':
        return f"await CNCProjects.openConfirmed(new File([{quote(json.dumps(projects[rest[0]]))}],'x.cncstudio.json'));await pause(300);"
    if kind == 'file':
        content = base64.b64encode((ROOT / 'tests' / 'pcb' / rest[1]).read_bytes()).decode()
        return f'await give({quote(rest[0])},{quote(rest[1])},{quote(content)});'
    raise KeyError(kind)


def compact(value):
    """Five decimals are plenty here, and the job is made from the drawing each time."""
    if isinstance(value, dict):
        return {key: compact(each) for key, each in value.items()}
    if isinstance(value, list):
        return [compact(each) for each in value]
    if isinstance(value, float):
        value = round(value, 5)
        return int(value) if value == int(value) else value
    return value


def main():
    entries = json.loads(DATA.read_text(encoding='utf-8'))
    projects = {entry['name']: entry['project'] for entry in entries}
    server = subprocess.Popen(  # noqa: S603 - the program built here
        [program('kerfkite-studio', variable='KERFKITE_STUDIO'), '--port', str(PORT), '--static', str(STATIC)],
        stdout=subprocess.DEVNULL,
    )
    try:
        time.sleep(1)
        page = Page()
        page.open(f'http://127.0.0.1:{PORT}/')
        page.run('await window.studioReady;await new Promise(r=>setTimeout(r,500));')
        page.value(HELPERS)
        for entry in entries:
            if 'steps' not in entry:
                continue
            first = ''.join(f'put({json.dumps(key)},{json.dumps(value)});' for key, value in FIRST.items())
            steps = ''.join(script(step, projects) for step in entry['steps'])
            saved = page.run(
                "for(const d of document.querySelectorAll('dialog[open]'))d.close();CNCProjects.newProject();"
                + first + "await press('design-tab-shapes');" + steps + f"$('projectName').value={json.dumps(entry['name'])};return CNCProjects.document();"
            )  # fmt: skip
            for made in ('paths', 'operations', 'path_depths', 'path_powers'):
                saved['settings'].pop(made, None)
            entry['project'] = projects[entry['name']] = compact(saved)
            print(entry['name'], len(saved['objects']), 'objects')
    finally:
        server.terminate()
    lines = [json.dumps(entry, separators=(',', ':'), ensure_ascii=False) for entry in entries]
    DATA.write_text('[\n' + ',\n'.join(lines) + '\n]\n', encoding='utf-8')


if __name__ == '__main__':
    main()
