# The desktop editor beside the web editor

One row for each thing the web editor does. **Yes** means that the desktop window does it, and does the same. **Different** says how and why. **No** says why not.

"The same" was measured, not only looked at. About a hundred drawings were made step by step in both editors and the project files compared, number by number. Projects made in each editor were opened and saved again in the other, and nothing was lost or changed. Where a number differs, the row says by how much.

## Drawing

| Feature | In the desktop window |
| --- | --- |
| Rectangles, ellipses, lines, polygons and gears, with their sizes | Yes |
| Pick, drag, resize and turn with the handles | Yes |
| Rotate about a point you place | Yes. The project also notes the middle as the point when you placed none, which changes nothing |
| Size, move, scale and rotate by numbers | Yes |
| Mirror, offset, weld, subtract, group, rectangular array | Yes |
| Edit nodes; draw a Bézier curve | Yes |
| Draw a line from point to point; trim and join two lines at their corner | Yes |
| Align and distribute; snap to the grid and to other objects | Yes |
| Undo and redo | Different: raised text is one step, where the web editor needs two. Undo ends at the project you opened, where the web editor can go on into the one before it |
| Zoom, pan and fit, by mouse and keys | Yes |
| Work area of a new project | Different: 750 × 400 mm until you choose a machine profile. The web editor takes the first profile at once |

## Properties, layers and objects

| Feature | In the desktop window |
| --- | --- |
| Object properties, and settings of their own for an object | Yes |
| Layers: name, colour, order, show, output, and settings of their own | Yes |
| Object list: choose, order, leave out of the job, delete | Yes |
| A shape linked to a parametric part or a CAD script, and brought up to date from it | Yes |

## Text and labels

| Feature | In the desktop window |
| --- | --- |
| Text in the fonts supplied, outlined or single line, straight, downwards or along a curve | Yes, with the same letters and the same font licences |
| Raised and recessed letters as a relief, and as an STL file | Yes |
| Your own font file | Yes |
| Numbered production labels, as text, QR code or Code 39 | Yes |

## Images and vectors

| Feature | In the desktop window |
| --- | --- |
| Laser engraving from an image: crop, mask, threshold, dither and depth slices | Yes. The grey levels can differ by one part in 255, because the two programs make a picture smaller in slightly different ways |
| Laser material test | Yes |
| Trace the lines of a picture | Yes |
| Trace a picture from a camera plugged into the computer | No: not in this version of the window when this table was made. It is being added separately |
| Import SVG: text, clips, masks, styles, size and position | Yes. Curves lie within 0.0005 mm of the web editor's |

## Templates and wizards

| Feature | In the desktop window |
| --- | --- |
| Template library, with categories, search and favourites | Yes, the same 1,768 templates |
| Your own templates: save, insert, rename, delete | Yes, kept on this computer |
| Insert on the layer in use | Yes |
| Project wizards | Yes |

## Projects and files

| Feature | In the desktop window |
| --- | --- |
| Open and save project files | Yes, the same files. Also **File > Open recent**, and a double click or a file dropped on the window |
| Library of projects, with search, copies and deletion | Different: it is kept in your user account on this computer, not in the browser. The two libraries do not share projects: move them as files |
| Recovery draft | Yes. The draft of the session before is also put into the library |
| Ask before unsaved work is closed | Different, and more: it also asks about a CAD script or macro you have not saved |
| Import DXF, PDF, LightBurn projects and settings, HPGL and G-code | Yes |
| Export the drawing as SVG and its paths as XYZ points | Yes |
| Save files | Different: you choose the folder and the name each time; nothing goes to a download folder |
| A damaged library | Yes: what cannot be read is left out, and the rest opens |
| Upload to a receiver | Yes |
| Hosted Studio: signing in, accounts and the file inbox | No: that is a part of the web service |

## Circuit boards

| Feature | In the desktop window |
| --- | --- |
| Copper, outline and drill files, with their number format | Yes |
| Places the cutter cannot reach, marked on the drawing | Yes |
| One stage for each tool, chosen one at a time | Yes |
| The underside, mirrored and set to the top | Yes |
| All stages as one file for each tool | Yes |

## Solid modelling

| Feature | In the desktop window |
| --- | --- |
| Part from boxes, cylinders, spheres, extrusions, revolutions and lofts, with named sizes | Yes |
| Sketches: trim, constraints, fillets, curved edges | Yes |
| The 3D view, its standard views and its keys | Yes |
| Outline, pocket or slice of a part as a linked drawing | Yes. When the part changes, its drawing is not cut until it is brought up to date |
| The part as a relief, linked | Yes |
| Surfaces: control points, joined patches, trim outlines and holes | Yes |
| Import and export STEP | Yes, where the STEP add-on is installed. Without it the program says so |
| Export STL | Yes |
| Assemblies: mates, solving and interference | Yes |
| Guided lessons for a plate, a surface and an assembly | Yes |

## Command line, scripts and macros

| Feature | In the desktop window |
| --- | --- |
| Command line with help, history and completion | Yes |
| CAD script with a preview before it is applied | Yes |
| Change the script of a shape already in the project | Yes. Everything cut from it follows |
| Macros: save, run with values, import and export | Yes, kept on this computer |
| Pick a point on the drawing for a command | Yes |

## Finding things and help

| Feature | In the desktop window |
| --- | --- |
| Find a tool (Ctrl+K) | Yes. It finds the menus too |
| Help centre, installation and fault finding | Yes, without an internet connection. A link to a web page opens in your browser |
| Interactive machining lessons | Yes |
| Materials guide | Yes |
| Light and dark appearance | Yes |
| Keyboard only | Yes. Tab goes through every control, the arrow keys go from tab to tab, and **Help > Keyboard shortcuts** lists the rest |

## AI assistant

| Feature | In the desktop window |
| --- | --- |
| Assistant server with the workshop tools | Yes, the same 21 tools |
| What the assistant can reach | Yes: a window of its own in simulation. It reaches no machine, port, phone or web page |
| Connecting over the internet | No: that is a part of the hosted Studio |

## Machining and the machine

**The rows for CAM, relief, rotary, quote and control go here.** They are in [the desktop editor beside the web editor: machining and the machine](DESKTOP-PARITY-MACHINE.md).

## Only in the desktop window

- System file dialogs, a print dialog, and files opened from the desktop.
- 0.5 and 0,5 are the same number in every field, whatever the computer's language.
- **F9** hides the design tabs, which gives the drawing room on a small screen. Every panel and dialog can be used on a screen of 1024 × 700.
- The size of the window and the tabs in front are as you left them.
