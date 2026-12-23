# Native desktop editor

`kerfkite-desktop` is a window of its own for Windows, macOS and Linux, written in C++ with Qt 6. The drawing, the machining core and the machine's driver are one program: it uses no browser, starts no server and opens no network port unless you turn on the phone pendant. It opens and saves the web editor's project files. [What each editor does](DESKTOP-PARITY.md) is set out feature by feature.

**It is not in a release yet.** The **Build and check the desktop editor** workflow makes packages with it for trying out ([installing them](INSTALL.md#kerfkite-desktop-the-native-editor), [how they are made](INSTALLER-BUILDS.md#the-desktop-editor)).

## What it does

| | |
| --- | --- |
| Drawing | Shapes, lines, polygons and gears; pick, drag, turn and size on the drawing or by numbers; edit nodes, join, weld, subtract, array, align and snap; layers and object settings; undo and redo |
| Text and images | Text outlined, raised or along a curve; production labels; laser engraving from an image; line tracing; SVG import and export; the template library and project wizards |
| Files | Projects, a library on this computer and a recovery draft; DXF, PDF, LightBurn, HPGL and G-code import; circuit boards |
| 3D CAD | Parts with named sizes, sketches with constraints, surfaces, STEP and STL, assemblies; a part's outline or relief stays linked to it |
| Machining | Router, laser, knife and pen; relief, rotary work, joinery, tiles, holding tabs and tool changes; the tool library and materials guide; preview on the drawing, in 3D and as cut stock; quotes; G-code export |
| Machine | Simulator, GRBL family and Marlin over USB: home, unlock, work zero, jog, run, hold, resume and stop, with the same checks and explanations as the web editor; set-up tools, probe levelling, camera bed registration and the phone pendant |
| Working faster | A command line, CAD scripts, macros, **Find a tool** (Ctrl+K), the help centre and lessons without an internet connection, and a [workshop for an AI assistant](MCP.md) |

**STOP** acts as the button goes down, and does not wait behind anything else the window has asked. **Esc** does the same while a job runs. Neither replaces the machine's own emergency stop.

Physical ports are listed only when the program is started with `--enable-hardware`, as for `kerfkite-studio`.

## The window

- **Small screens.** **View > Show the design tabs** (F9) hides the tabs on the left. Panels scroll, and dialogs are never larger than the screen. 1024 × 700 is enough.
- **Numbers.** Type 0.5 or 0,5 in any field; both are half, whatever the computer's language. Projects and G-code always have a point.
- **Dark appearance.** **View > Appearance** chooses light, dark or the computer's own setting.
- **Keyboard.** Tab goes through the design tabs, the drawing, the command line and the machine's side in turn. The arrow keys go from tab to tab. **Help > Keyboard shortcuts** lists the rest. While keyboard jogging is on, a key pressed on the drawing or a 3D view does not move the machine: click in the pendant panel first.
- **Closing.** The window asks about a project, a CAD script or a macro that is not saved, and never closes over a running job without stopping it.
- **Damaged files.** What cannot be read in the library or the settings is left out and the rest opens. A project that cannot be read says why.

What the program keeps is in your user account: the library, templates, tools, machine profiles and macros. The web editor keeps its own in the browser, so the two do not share them. Move work between them as project files.

## What it does not do

Signing in to a hosted Studio, and its file inbox, belong to the web service. STEP needs the add-on built with Open CASCADE ([surfaces and STEP](SURFACES-STEP.md)); without it the program says so and does everything else.

## Build and test

Qt 6.4 or later has to be installed (Core, Gui and Widgets only).

```sh
cmake -S native -B build/native -DCMAKE_BUILD_TYPE=Release -DKERFKITE_DESKTOP=ON
cmake --build build/native --parallel
ctest --test-dir build/native -R "document|window" --output-on-failure
build/native/kerfkite-desktop
```

`document` checks the drawing and the project file and needs no Qt. `window` works every part of the window as an operator would, against the simulator and an emulated GRBL controller that starts locked, homes, jogs, runs a job through a hold, and is stopped in the middle of a cut. It needs no screen. One part runs alone:

```sh
build/native/kerfkite_window_selftest - solid        # or drawing, files, machining, machine, whole ...
build/native/kerfkite_window_selftest pictures solid # and keeps pictures of the panels in the folder "pictures"
KERFKITE_BUILD=$PWD/build/native node --test tests/js/*.test.cjs
```

**Held against the web editor.** The `tests/js/desktop-*.test.cjs` files give the same work to the web editor's code and to the C++ code and compare the answers. `native/tests/data/web-editor.json` holds projects that the web editor made, with the steps that made them. The window test `whole` makes them again with the desktop window's own buttons, and `desktop-projects.test.cjs` opens and saves each and looks for any member lost or changed. After a change of the web editor, `validation/record_web_editor.py` records them again; it needs PyQt6-WebEngine.

Qt is linked as shared libraries so that they can be replaced, as the LGPL asks. See [Third-party components](SUPPLY-CHAIN.md).
