# Controller compatibility

The CAM selector lists the implemented profiles. A G-code postprocessor is not a live machine driver. None of these profiles has been physically commissioned in this project.

| Profile | Studio connection | File operations |
| --- | --- | --- |
| GRBL / GRBL-ESP32 | USB serial, 115200 | Router, dynamic laser, passive drag knife |
| xPRO V5 independent A | GRBL-ESP32 serial, 115200 | Router and dynamic laser, including a commissioned independent rotary A setup. Confirm the firmware and machine readback in the [rotary guide](ROTARY.md). |
| FluidNC | Experimental GRBL-compatible USB serial, 115200 | Router, dynamic laser, passive drag knife |
| grblHAL | Experimental GRBL-compatible USB serial, 115200 | Router, dynamic laser, passive drag knife and supported independent rotary axes |
| Marlin CNC | Experimental USB serial, checksum/resend and M400 | Router, passive drag knife; CNC spindle configuration required |
| LinuxCNC | Export only | XYZ router/relief and passive drag knife; continuous A/B/C cylindrical router export |
| Mach3 Mill | Export only | XYZ router/relief and passive drag knife |
| Mach4 Mill / Router | Export only | XYZ router/relief and passive drag knife |
| UCCNC | Export only | XYZ router/relief and passive drag knife |

## Mach3, Mach4, LinuxCNC and UCCNC

Select the controller in CAM, select router or knife, generate a preview, and export the .nc file. Load it in the controller's own software. Connect, jog, head changes, phone arming and Run are unavailable for export-only selections. Server dispatch rejects these profiles too. Uploading to the Pi inbox only stores a file for review; it does not add a machine driver.

Mach3 and UCCNC require a **configured dwell units** choice matching the actual machine application. The choice is saved in the project and operation settings. Seconds emits G4 P2; milliseconds emits G4 P2000. Mixed dwell settings within a job or tool-change plan are rejected. Mach4 and LinuxCNC use seconds.

Desktop exports establish G21/G90/G17/G94/G54, cancel cutter and tool-length compensation and canned cycles (G40/G49/G80), and use G61 exact-stop motion. Establish G54 Z zero for the current tool tip **with tool-length compensation off**. Clear existing scaling, coordinate rotation and local offsets before loading. G61 protects corners but may leave witness marks or slow dense relief paths; cutting-time estimates do not model this overhead. Every manual tool stage needs fresh tool-tip Z setup; do not rely on an offset that G49 cancels.

All operation cuts precede one final M30. Each separately exported tool stage has its own end. Knife jobs do not enable spindle output. Laser exports to these desktop profiles are rejected because their ordinary M4 command does not mean GRBL dynamic laser power.

## FluidNC and grblHAL

These profiles reuse the conservative XYZ GRBL serial transport; they are not TCP, WebSocket or HTTP drivers. They retain head-mode, maximum power, travel and job completion checks. Firmware identification is recorded when supplied by $I. FluidNC explicitly queries $30, $32 and $I in acknowledgement order, so older firmware that omits $32 from $$ can report it separately. Missing required readback keeps the driver unready. Nonfinite settings and unexpected reboot banners invalidate readiness.

FluidNC YAML must be configured separately for the mounted spindle or laser. Studio refuses automatic FluidNC head-setting writes. Neither profile enables extra axes, firmware plugins, automatic tool changes or unverified status extensions. grblHAL compatibility settings must provide the GRBL 1.1 response format used by this driver. On a grblHAL that waits for the operator at a tool change, an M6 in a macro holds the machine until **Resume**. Test connection, homing, work zero, motion, hold, abort and completion on the actual configured machine before cutting.

## How a job is sent

A GRBL-family controller has a small buffer for lines it has received and one for moves it has planned. Studio sends a job ahead as far as the first has room for, by counting characters: 127, or what the controller reports for itself in `[OPT:…]`. The machine then blends short moves into each other instead of stopping after each. Lines that change the state the driver has to check, such as probing, homing and settings, still go one at a time. Marlin is sent one numbered line at a time, so very short moves can still make it pause.

On the simulated controllers of the self-tests, a circle of 3,000 moves of 0.2 mm at 3,000 mm/min took 35.4 seconds one line at a time, 14.9 of them standing still, and 15.7 seconds this way without a stop. This is not a measurement of a machine.

When a line of a job is refused, the lines after it may already be in the controller. Studio resets it at once, which stops the machine and empties both buffers.

When the cable comes out, the job ends. Connecting again waits for the moves the controller still holds and sends nothing more of the job.

## What is sent at disconnect

Disconnecting, or closing the program, stops what is at work. During a job the stop is sent: a reset, or M112 on Marlin. For a spindle or laser that a macro left on, M5 is sent, or the stop when the machine is not idle. The port stays open until the controller has confirmed, for two and a half seconds at most, and a stop that is not confirmed is sent again in that time. With nothing running nothing is sent.

## Positions in inches

A GRBL-family controller with `$13=1` reports its position, work offset and probe contacts in inches. Studio converts them and shows millimetres. Programs are in millimetres (G21) either way.

## Remaining integrations

Duet/RepRapFirmware, Smoothieware, TinyG/g2core, Klipper/Moonraker, ShopBot, Ruida, Trocen, TopWisdom and galvo controller families still need specific adapters/postprocessors and validation. Live Mach plugins and LinuxCNC bridges are also unimplemented. They are not presented as working choices. The project does **not** yet support every protocol or full LightBurn parity.

## Contributor extension points

The catalog is `studio/static/protocols.json`; the offline mirror in `protocols.js` is checked for parity. Add explicit backend/offline postprocessing, supported modes, a driver only when implemented, dispatch guards and regression tests. Never route an unknown ID through a default firmware conversion. `/api/protocols` exposes implemented capabilities to editor clients.

## Primary references

- [LinuxCNC G-code reference](https://www.linuxcnc.org/docs/stable/html/gcode/g-code.html)
- [Mach4 Mill programming manual](https://www.machsupport.com/wp-content/uploads/2014/05/Mach4%20Mill%20GCode%20Manual.pdf)
- [Mach3 Mill usage manual](https://www.machsupport.com/ftp/Docs/Mach3Mill_1.84.pdf)
- [UCCNC user manual](https://www.cncdrive.com/UCCNC/UCCNC_usersmanual.pdf)
- [FluidNC project](https://github.com/bdring/FluidNC) and [older $32 readback issue](https://github.com/bdring/FluidNC/issues/1319)
- [grblHAL compatibility levels](https://github.com/grblHAL/core/wiki/Compatibility-level)

Validation: 108 Python tests, 76 JavaScript tests; local browser exercise of selector, required Mach3 dwell and generated output. These are software checks, not controller or physical cutting acceptance.
