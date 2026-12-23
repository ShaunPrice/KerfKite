# The native editor

`kerfkite-editor` is KerfKite Studio's editor as a native desktop program: Qt 6 Widgets in C++ over the KerfKite core, with no web page and no browser engine. It is being built in stages until it matches the web editor; the web editor stays until then.

**Status: stage 1.** The editor is in the source (`native/editor/`) and is built and tested on Windows, macOS (Apple silicon and Intel) and Linux (x64 and Arm). It is not yet in the installers: they still install the desktop window around the web editor described in the [desktop guide](DESKTOP.md).

## What stage 1 does

- **Opens and saves Studio projects** (`.cncstudio.json`, format `pi-cnc-studio/1`), with the web editor's checks on opening. A project that has not been changed is saved as exactly the bytes that were read. A changed project is saved as the same text the web editor saves for the same design, so the two editors can be used on one project.
- **Shows the design** on the work area in millimetres, with Y upward as on the machine. Each object is drawn in its layer's colour; a dashed outline is an object or layer that is not output. The wheel zooms about the cursor; the middle or right button, or the left button with Space held, pans; **View → Fit to window** (Ctrl+0) shows everything.
- **Layers and cutting order:** each design layer's visibility and output can be switched. The order is the cutting order, as in the web editor.
- **Objects and properties:** select an object in the list or by clicking near its line, then see its layer, output, paths, points, position and size.
- **Edits:** rename (F2), move by a distance (Ctrl+M), delete (Delete) and the project name, with undo and redo of up to 100 steps.
- **Machine → Generate toolpath** (F5) runs the core in the editor's own process, on a thread of its own, and draws the cutting moves over the design. The status bar gives the program's lines, cut length and time; hold the pointer over it for the warnings.
- **File → Export G-code** (Ctrl+E) is available once the preview is current. It writes the program as Studio exports it, each line ended by a newline.

## Not in stage 1

Drawing and importing artwork, editing CAM settings, connecting to a machine and sending programs, and the web editor's other workshops (solid CAD, joinery, relief, PCB, rotary and the rest) are still done in the web editor.

Laser cut-order planning (**Layers & cutting order** in the web editor) is not in the native editor yet. A laser project with planning on can be opened, viewed and saved, and machined while unchanged, using the machining project it was saved with. After a change it cannot be machined here until planning is turned off, so that the native editor never produces a different cut order without saying so.

## How a project's machining settings are derived

A project file holds the editable design (objects, design layers, metadata and other extras) and `settings`, the machining project the core turns into a program. The web editor derives `settings` from the design each time it saves, and the native editor derives it in the same way and in the same member order:

1. **The base settings:** each field of the web editor's form, from the project or else the form's default. The defaults are in `native/editor/default_settings.json`, which `scripts/editor_defaults.py` writes from `studio/static/index.html` and `app.js`; `--check` reports when the page has changed.
2. **One operation for each object that is output**, in layer order. Each takes the base, then its layer's settings, then the object's own (`design-layers.js`).
3. **Laser cut-order planning**, when it is on (`laser-order.js`), as described above.

`validation/native_editor_parity.py` checks this against the web editor itself: it opens each test project and example in the web editor in a browser, makes the same edits in both editors, and requires the same saved bytes and the same program as the Studio server generates.

## Build

The editor needs Qt 6.2 or later (Qt Base only) and is built with the rest of `native/` when CMake finds Qt; without Qt the other programs build as before.

- **Linux:** install the distribution's Qt, for example `sudo apt install qt6-base-dev libgl1-mesa-dev` on Ubuntu, then build as the [native guide](NATIVE.md) describes. The editor is `build/native/editor/kerfkite-editor`.
- **macOS:** install Qt 6.8 for macOS and pass its prefix: `cmake -S native -B build/native -DCMAKE_PREFIX_PATH=<Qt>/6.8.3/macos`. The editor is the app bundle `build/native/editor/kerfkite-editor.app`.
- **Windows:** with Visual Studio 2022 and Qt 6.8 for MSVC 2022 64-bit, configure with `-DCMAKE_PREFIX_PATH=<Qt>\6.8.3\msvc2022_64`. Run Qt's `windeployqt` on `kerfkite-editor.exe` to put the Qt libraries beside it before starting it outside the build.

The checks use Qt from the distribution on Linux and from Qt's servers through [aqtinstall](https://github.com/miurahr/aqtinstall), a build-machine tool that is not shipped, on macOS and Windows.

## Command line

For tests and scripts, without a window:

| Command | Writes |
| --- | --- |
| `kerfkite-editor --saved PROJECT` | the file as the editor saves it unchanged |
| `kerfkite-editor --derived PROJECT` | the file as the editor saves it after a change |
| `kerfkite-editor --derived-after EDITS PROJECT` | the same after a JSON list of edits (`move`, `rename`, `delete`, `layer-visible`, `layer-output`) |
| `kerfkite-editor --machining PROJECT` | the machining project the core receives |
| `kerfkite-editor --gcode PROJECT` | the program, as Export G-code writes it |
| `kerfkite-editor --render PROJECT OUT.png [WIDTH HEIGHT]` | the window drawn off screen after Generate |

Each exits 0 on success, 1 for a usage or file error and 2 when the project or its program is refused, with the message on standard error.

## Checks

- `ctest -R editor` in the build: `kerfkite-editor-tests` (the document and its JSON, no display needed) and the off-screen render.
- `python -m unittest tests.test_native_editor`: the defaults follow the page, unchanged projects keep their bytes, and the test projects give programs.
- `python validation/native_editor_parity.py --browser <Chrome>`: the comparison with the web editor described above.
- The **Build and check the native editor** workflow runs all of these on every platform for changes to the editor or to what it follows.

## Licence

The editor's code is KerfKite's own and MIT. Qt is used through its shared libraries under the LGPL 3 (see the [supply chain](SUPPLY-CHAIN.md)); the packages that carry the editor will include Qt's notice, licence text and source offer.

## Next stages

The plan, in order:

1. **Stage 2:** drawing and importing artwork, and the CAM settings of the project, its layers and objects.
2. **Stage 3:** machine control (connection, jogging and sending with the web editor's confirmations) and laser cut-order planning.
3. **Stage 4:** the installers carry the editor, with the Qt libraries and their notices.

The web editor's workshops follow one by one after that.
