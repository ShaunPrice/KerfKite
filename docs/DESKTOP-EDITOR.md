# Native desktop editor

`kerfkite-desktop` is a window of its own for Windows, macOS and Linux, written in C++ with Qt 6. The drawing, the machining core and the machine's driver are one program: it uses no browser, starts no server and opens no network port. It is being built in stages. The web editor stays until this one can do everything it does, and both open and save the same project files.

**This is the first stage, built from source only.** No installer contains it yet. It has been built and tested on Linux with Qt 6.4, without a screen; Windows and macOS builds have not been tried.

## What it does

| | |
| --- | --- |
| Drawing | Rectangles, ellipses and polygons; pick, drag, place and size by numbers; order, delete, leave out of the job; undo and redo |
| Projects | Opens and saves the web editor's projects. Layers, object settings and everything it does not know are kept as they are |
| Machining | The head, the operation and the main settings; toolpath preview; G-code export. The request it makes for a job is the web editor's |
| Machine | Simulator, GRBL family and Marlin over USB: home, unlock, work zero, jog, run, hold, resume and stop, with the same checks and explanations as the web editor |

**STOP** acts as the button goes down, and does not wait behind anything else the window has asked. **Esc** does the same while a job runs, also with a dialog, a menu or a drawing tool open; only a file dialog of the operating system keeps the key to itself. Neither replaces the machine's own emergency stop.

Physical ports are listed only when the program is started with `--enable-hardware`, as for `kerfkite-studio`.

## Gamepad

**Manual and pendant control**, under **Control**, jogs with the arrow keys or a gamepad by the web editor's rules. Choose the gamepad, look at the mapping, then enable jogging. Release the hold-to-jog button once, hold it with the stick centred, then push the stick for one step of at most 1 mm. The stick has to come back to the centre before the next. Losing the gamepad or the window's focus, or leaving the panel, switches jogging off.

While jogging is enabled, the right face button (B, or circle) is **STOP** and Start or Menu is feed hold. They work only while the box is ticked and are no emergency stop. A step the controller has accepted is finished when the gamepad is lost.

Gamepads with the standard layout are read, without any added library: through evdev on Linux, XInput on Windows (Xbox pads and those that act as one) and the GameController framework on macOS. Try the mapping in the simulator first, and with the tool clear of the work the first time.

## Camera

**Image and camera line tracing**, under **Images**, opens a camera when you press **Open camera**, and never by itself. **Capture frame** freezes one picture for tracing and for [camera registration](CAMERA-REGISTER.md), and releases the camera. Stopping it, folding the panel, going to another tab, minimising or closing the window releases it too. The picture stays in the program: nothing is stored or sent, and only paths you add are saved with the project.

This needs Qt Multimedia when the program is built. Without it the panel says how to use a picture's file or a network camera instead.

## What it does not do yet

SVG, DXF, image and PCB import, text, templates, layers and tabs as controls, solid modelling, rotary work, tool library, set-up tools, probe levelling, the phone pendant and the stock simulation are in the web editor only. A project that depends on a solid model or a planned laser order opens here, and is refused for machining rather than cut differently.

## Build and test

Qt 6.4 or later has to be installed (Core, Gui, Widgets and PrintSupport). Qt Multimedia is used for the live camera when it is there too (`qt6-multimedia-dev` on Ubuntu); `-DCMAKE_DISABLE_FIND_PACKAGE_Qt6Multimedia=ON` leaves it out.

```sh
cmake -S native -B build/native -DCMAKE_BUILD_TYPE=Release -DKERFKITE_DESKTOP=ON
cmake --build build/native --parallel
ctest --test-dir build/native -R "document|window" --output-on-failure
build/native/kerfkite-desktop
```

`document` checks the drawing and the project file and needs no Qt; `tests/js/desktop-document.test.cjs` compares its job requests with the web editor's. `window` works the window as an operator would, against the simulator and an emulated GRBL controller that starts locked, homes, jogs, runs a job through a hold, and is stopped in the middle of a cut.

Qt is linked as shared libraries so that they can be replaced, as the LGPL asks. See [Third-party components](SUPPLY-CHAIN.md).
