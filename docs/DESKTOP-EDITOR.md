# Native desktop editor

`kerfkite-desktop` is a window of its own for Windows, macOS and Linux, written in C++ with Qt 6. The drawing, the machining core and the machine's driver are one program: it uses no browser, starts no server and opens no network port. It is being built in stages. The web editor stays until this one can do everything it does, and both open and save the same project files.

**It is not in a release yet.** The **Build and check the desktop editor** workflow makes packages with it for trying out ([installing them](INSTALL.md#kerfkite-desktop-the-native-editor), [how they are made](INSTALLER-BUILDS.md#the-desktop-editor)).

## What it does

| | |
| --- | --- |
| Drawing | Rectangles, ellipses and polygons; pick, drag, place and size by numbers; order, delete, leave out of the job; undo and redo |
| Projects | Opens and saves the web editor's projects. Layers, object settings and everything it does not know are kept as they are |
| Machining | The head, the operation and the main settings; toolpath preview; G-code export. The request it makes for a job is the web editor's |
| Machine | Simulator, GRBL family and Marlin over USB: home, unlock, work zero, jog, run, hold, resume and stop, with the same checks and explanations as the web editor |

**STOP** acts as the button goes down, and does not wait behind anything else the window has asked. **Esc** does the same while a job runs. Neither replaces the machine's own emergency stop.

Physical ports are listed only when the program is started with `--enable-hardware`, as for `kerfkite-studio`.

## What it does not do yet

SVG, DXF, image and PCB import, text, templates, layers and tabs as controls, solid modelling, rotary work, tool library, set-up tools, probe levelling, the phone pendant and the stock simulation are in the web editor only. A project that depends on a solid model or a planned laser order opens here, and is refused for machining rather than cut differently.

## Build and test

Qt 6.4 or later has to be installed (Core, Gui and Widgets only).

```sh
cmake -S native -B build/native -DCMAKE_BUILD_TYPE=Release -DKERFKITE_DESKTOP=ON
cmake --build build/native --parallel
ctest --test-dir build/native -R "document|window" --output-on-failure
build/native/kerfkite-desktop
```

`document` checks the drawing and the project file and needs no Qt; `tests/js/desktop-document.test.cjs` compares its job requests with the web editor's. `window` works the window as an operator would, against the simulator and an emulated GRBL controller that starts locked, homes, jogs, runs a job through a hold, and is stopped in the middle of a cut.

Qt is linked as shared libraries so that they can be replaced, as the LGPL asks. See [Third-party components](SUPPLY-CHAIN.md).
