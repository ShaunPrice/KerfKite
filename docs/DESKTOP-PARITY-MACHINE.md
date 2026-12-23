# The desktop editor beside the web editor: machining and the machine

One row for each thing the web editor does on its CAM, Relief, Rotary, Quote and Control tabs. **Yes** means that the desktop window does it, and does the same.

"The same job" was measured: over 700 generated projects, the example projects, the wizards and the joinery were opened, prepared and exported in both editors. The G-code was the same to the letter, also after each editor had opened the other's file.

## Settings and tool paths

| Feature | In the desktop window |
| --- | --- |
| Heads: router, laser, knife, pen | Yes |
| Operations: along the line, outside, inside, pocket, V-carve, drill, hatch, image engraving | Yes |
| Router entry: plunge, ramp, helix | Yes |
| Drilling with pecks, and the drilling pattern | Yes |
| Laser cut patterns, leads, power ramps, crosshatch, overscan | Yes |
| Knife offset and alignment; pen lift, broad nib and typical settings | Yes. A pen's "Times over each line" is the same number as the passes, as it is in a saved project |
| Layers with settings of their own, and objects with settings of their own | Yes |
| Order of the operations, materials and presets | Yes |
| Tool library, feeds and speeds, material guide | Yes |
| Holding tabs, automatic and placed by hand | Yes |
| Laser cut order | Yes |
| Tool changes by hand, one file for each stage | Yes |
| Fixture clearance and the clamp lesson | Yes |
| Tiles for a job larger than the machine | Yes |
| Machine cycle time and calibration from a sample | Yes |
| Costs, quote and printing | Different: the computer's own print dialog opens, and can also save a PDF where the computer offers that |
| Export of G-code | Different: you choose the folder and the name each time; nothing goes to a download folder |

## Relief, rotary, joinery and wizards

| Feature | In the desktop window |
| --- | --- |
| Relief from an image or an STL file | Yes, to the same limit of 1024 by 1024 points |
| Relief from a solid drawn in the program | Yes |
| Roughing before the relief | Yes. A very fine roughing is refused in both editors when it needs more than 100,000 points: use a larger cutter or step |
| Wrapping a flat job around a cylinder, and its own confirmation | Yes |
| Joinery and nesting | Yes |
| Project wizards | Yes |

## Preview

| Feature | In the desktop window |
| --- | --- |
| Tool path on the drawing, with the position slider | Yes |
| Tool path in 3D, turned with the mouse | Yes |
| Simulated removal of the stock | Yes |
| G-code list, and what the program says about the job | Yes |
| A preview that no longer fits the drawing cannot be run | Yes, checked in the window and again by the part that talks to the machine |

## The machine

| Feature | In the desktop window |
| --- | --- |
| Simulator, Grbl family and Marlin over USB | Yes |
| Real USB ports | Different: they are listed only when the program is started with `--enable-hardware`. Without it there is only the simulator |
| Connect and disconnect | Different: one button does both |
| Home, unlock, set work zero | Yes |
| Jog | Different: steps of 0.01, 0.1, 1 and 10 mm to choose from, instead of any distance up to 10 mm |
| Jog with the arrow keys and the pendant buttons on the screen, one step a press | Yes |
| Jog with a gamepad | No: not in this version of the window when this table was made. It is being added separately |
| Confirm, then run the previewed job | Yes. The tick is taken away when the job, the machine or its work zero changes |
| Hold, resume, stop | Yes. They do not wait for a calculation, a probe or a question on the screen |
| STOP while another window is open | Different, and more: while the machine moves a STOP button shows above any dialog of the program |
| Esc stops the machine | Yes, while a job runs or is being sent |
| Closing the program while a job runs | Different, and more: it asks, stops the machine, then closes. A web page cannot do that. If the program is killed outright, it cannot send a stop |
| The computer goes to sleep during a job | Yes: on waking, the job is ended as lost and is not carried on |
| A second copy of the program | Different, and more: a port that one copy uses is refused to another |
| The USB cable is pulled out | Yes: the job ends, and connecting again does not carry it on |
| Machine profiles, and mounted head mode | Yes |
| First set-up from what the controller reports | Yes |
| Touch plate, axis calibration, macros, controller settings, spoilboard surfacing | Yes |
| New work zero asked for after the steps or directions were changed | Yes, in both editors |
| Probe levelling: probe, run levelled, export levelled | Yes |
| Phone pendant: pairing, QR code, arming a job for the phone | Yes |
| Camera bed registration from a picture or a camera's web address | Yes |
| Camera bed registration from a camera plugged into the computer | No: not in this version of the window when this table was made. It is being added separately |
| Upload to a receiver | Yes |
| Signing in to a hosted Studio, and its file inbox | No: that is a part of the web service |

## Two things to know

- **A decimal comma.** The desktop window takes 0.5 and 0,5 for the same number, whatever the computer's language. Files and G-code always have a point.
- **Very large drawings.** A drawing of 100,000 points opens, previews and runs, but neither editor can save it: a project file may be 4 MB at most.
