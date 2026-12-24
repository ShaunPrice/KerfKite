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

**STOP** acts as the button goes down, and does not wait behind anything else the window has asked. **Esc** does the same while a job runs, also with a dialog, a menu or a drawing tool open; only a file dialog of the operating system keeps the key to itself. Neither replaces the machine's own emergency stop.

The computer's USB ports are listed only after **Machine > Use a real machine...**. The program then starts again with them, until you close it; it asks every time, as the launcher of KerfKite Studio does. `kerfkite-desktop --enable-hardware` does the same.

## The window

- **Small screens.** **View > Show the design tabs** (F9) hides the tabs on the left. Panels scroll, and dialogs are never larger than the screen. 1024 × 700 is enough.
- **Numbers.** Type 0.5 or 0,5 in any field; both are half, whatever the computer's language. Projects and G-code always have a point.
- **Dark appearance.** **View > Appearance** chooses light, dark or the computer's own setting.
- **Keyboard.** Tab goes through the design tabs, the drawing, the command line and the machine's side in turn. The arrow keys go from tab to tab. **Help > Keyboard shortcuts** lists the rest. While keyboard jogging is on, a key pressed on the drawing or a 3D view does not move the machine: click in the pendant panel first.
- **Closing.** The window asks about a project, a CAD script or a macro that is not saved, and never closes over a running job without stopping it.
- **The same file twice.** **Save** asks before it replaces a project file that another window, or a folder kept the same on two computers, has changed since you opened or saved it.
- **A log-out or a shutdown.** Changes that were not saved are offered as a recovery draft at the next start.
- **Damaged files.** What cannot be read in the library or the settings is left out and the rest opens. A project that cannot be read says why.

What the program keeps is in your user account: the library, templates, tools, machine profiles and macros. The web editor keeps its own in the browser, so the two do not share them. Move work between them as project files.

## Gamepad

**Manual and pendant control**, under **Control**, jogs with the arrow keys or a gamepad by the web editor's rules. Choose the gamepad, look at the mapping, then enable jogging. Release the hold-to-jog button once, hold it with the stick centred, then push the stick for one step of at most 1 mm. The stick has to come back to the centre before the next. Losing the gamepad or the window's focus, or leaving the panel, switches jogging off.

While jogging is enabled, the right face button (B, or circle) is **STOP** and Start or Menu is feed hold. They work only while the box is ticked and are no emergency stop. A step the controller has accepted is finished when the gamepad is lost.

Gamepads with the standard layout are read, without any added library: through evdev on Linux, XInput on Windows (Xbox pads and those that act as one) and the GameController framework on macOS. Try the mapping in the simulator first, and with the tool clear of the work the first time.

## Camera

**Image and camera line tracing**, under **Images**, opens a camera when you press **Open camera**, and never by itself. **Capture frame** freezes one picture for tracing and for [camera registration](CAMERA-REGISTER.md), and releases the camera. Stopping it, folding the panel, going to another tab, minimising or closing the window releases it too. The picture stays in the program: nothing is stored or sent, and only paths you add are saved with the project.

It uses Qt Multimedia, which the packages for Windows and macOS carry. On Linux it also needs the system's GStreamer and sound libraries; the Debian package recommends `libqt6multimedia6`. `kerfkite-desktop --self-check` says whether a camera can be opened. Without all that the panel says how to use a picture's file or a network camera instead.

## What it does not do

Signing in to a hosted Studio, and its file inbox, belong to the web service. STEP needs the add-on built with Open CASCADE ([surfaces and STEP](SURFACES-STEP.md)); without it the program says so and does everything else.

## Build and test

Qt 6.4 or later has to be installed (Core, Gui, Widgets and PrintSupport). Qt Multimedia is used for the live camera when it is there too (`qt6-multimedia-dev` on Ubuntu); `-DCMAKE_DISABLE_FIND_PACKAGE_Qt6Multimedia=ON` leaves it out.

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
