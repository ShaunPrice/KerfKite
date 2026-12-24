# Troubleshooting and fault finding

Use this guide with the [user guide](USER-GUIDE.md), [current acceptance status](STATUS.md) and [HTTPS setup](WEB.md). Simulator results, browser tests and successful file transfers do not establish physical machine behavior.

## Preserve evidence first

Download the current `.cncstudio.json` project before restarting, refreshing or changing browser storage. Save the exact error text and a screenshot of the relevant settings. If motion or powered output is unsafe, use the machine's physical emergency-stop procedure; a browser refresh or network disconnect is not a stop command.

When asking for help, include:

- Application version/revision, OS and browser version.
- Local server, HTTPS editor, phone monitor or direct `file://` mode.
- Selected protocol/head, simulator versus physical machine, and the steps that reproduce the issue.
- A minimal project, generated file if relevant, and a short controller/server log excerpt.
- Whether the fault happened before generating, while transmitting, during actual movement or only in the preview.

Do not include passwords, pairing/upload tokens, certificate private keys or complete unrelated private documents.

## App startup and tools

| Symptom | Check and next action |
| --- | --- |
| Connection refused at the app URL | Confirm the intended server is running and read its actual host/port from the terminal. A saved browser URL may point to an old development port. |
| The launcher says the workstation server is missing | Reinstall the package: `kerfkite-studio` belongs beside the launcher (in `Contents/Resources` on macOS). From a source checkout, build the native programs (`native/README.md`) and start `build/native/kerfkite-studio --static studio/static`. |
| Port already in use | Identify the existing Studio process or choose another explicit port. Do not terminate an unknown service simply to free the port. |
| Tools appear missing | Check the left and right tabs. Design/Text/Images/Templates/Projects/Objects are separate from CAM/3D relief/Rotary/Control/Quote. |
| Tabs are absent or scripts fail | Keep all static files together in filesystem mode. In server mode, save first, restart the updated service and reload. Inspect the first browser-console error for a missing script or stale/mixed build. |
| “Restart CNC Studio and reload” | The browser has newer controls than the running server supports. Save the project, restart the correct process, then reload its URL. |
| “Advanced operation requires the app server” | The direct-file build supports basic contour CAM but not all server operations. Open the saved project in the local/HTTPS server for area CAM, relief, extrusion, simulation or rotary export. |
| Browser warning about `--disable-blink-features=AutomationControlled` | This comes from how Chromium was launched, not from CNC Studio. Open the app URL in your normally launched browser. Studio does not require this flag. |

## Drawing, projects and templates

### Selection outline and artwork disagree

Cancel an active drag with Escape, select the object again and inspect the object list for another overlapping/open path. Save the project before refreshing. If a reload resolves the drawing but the issue recurs, capture the object geometry and exact move/resize sequence. Do not treat disappearance after refresh as proof that the underlying bug is fixed.

### My browser library disappeared

Check the browser profile, hostname, protocol and port. They affect storage identity. Hosted libraries are also separated by username. Private browsing, browser cleanup and site-data deletion can remove IndexedDB/localStorage records. Do not clear site data as a first repair step.

Use **Projects → Recover latest draft** if available, inspect saved revisions, or reopen a downloaded project. Drafts are delayed and there is only one latest draft per namespace; they are not a complete backup history. A template-library JSON export is separate from a project file.

### Saving or recovery fails

Download a portable project immediately. Check the browser's storage permissions/quota and whether private browsing restricts IndexedDB. Close other Studio tabs if a database upgrade is blocked. The portable project limit is 4 MB; split very large artwork rather than assuming a larger server upload limit guarantees it can be reopened as a project.

For edits made in several tabs, keep separate downloads before choosing which version to retain. The browser library does not merge concurrent project edits.

### An SVG or font will not import

Studio supports a restricted SVG geometry subset. Convert text, transforms/effects or unsupported compound structures to compatible plain paths in your source editor, then retry a small example. Full DXF/PDF/SVG document support is not implemented. Missing font glyphs and unsupported complex-script shaping are reported; import correctly shaped outlines rather than substituting arbitrary characters.

Custom font outlines travel with a project, but the font file must be imported again to regenerate the text. Check that you selected a supported TTF/OTF and that it is within the size limit.

### A gear refuses resize or tooth settings

Change module and regenerate instead of stretching a gear. Check the conservative minimum tooth count for the pressure angle, bore clearance and tooth thinning. Old decorative gear objects are not equivalent to new involute gears. A successful geometry preview is not a meshing/load test; cutter diameter, kerf, backlash and actual centre distance matter.

### Vine stems, leaf gaps or cutout islands look wrong

Distinguish old/simple templates from the newer occlusion-aware botanical group. Inspect the actual exported paths at production size. Templates are engraving geometry, not automatically bridged stencils or unioned one-piece silhouettes. For a reproducible crossing, include the template name and a minimal exported project. Do not hide a line visually and assume it has been removed from G-code.

## Images and camera

| Symptom | Check and next action |
| --- | --- |
| Camera button reports unavailable/denied | Use a supported browser on HTTPS or localhost, allow camera permission and check whether another application owns the camera. Image upload remains available. |
| Camera is open but Capture is unavailable | Wait for a usable video frame. Stop and reopen if the device has disconnected. Closing the trace section or leaving the page releases its tracks. |
| A black stroke becomes two outlines | Choose **Stroke centrelines**, not **Closed shape outlines**. Outlining both edges of a thick stroke is expected in outline mode. |
| Centreline has spurs or missing short branches | Improve contrast/source quality and adjust the minimum stroke length. Thinning is pixel-based; it is not automatic reconstruction of an ideal pen stroke. Preview before adding. |
| Small holes disappear | Outline filtering uses minimum area and applies to holes too. Lower the minimum feature value and preview again. |
| “Too noisy” or complexity-limit error | Clean the image, adjust threshold/inversion, crop unrelated content externally or reduce small features. The trace is capped rather than producing an unbounded job. |
| Trace is stretched or wrong physical size | Width/height map the whole image rectangle. Match its aspect ratio and an independently measured size. The camera has not calibrated that measurement. |
| Picture is skewed relative to the stock | Correct perspective/lens effects externally or retake the picture square-on. Bed registration and lens calibration are not implemented. |
| Raster is outside the work area | Include the zero-power overscan on both sides in your placement. Reduce width/overscan or move the image inward. |
| Raster exceeds the pixel limit | Increase interval or reduce physical dimensions. Preview and generation have additional segment limits. |

## CAM and 3D geometry

### “Closed contours,” “self-crossing,” “tool does not fit” or empty output

Area operations need valid closed regions. An imported open centreline belongs in a line operation. Repair self-crossings, duplicate/canceling contours and zero-area shapes before using profiles, pockets, hatch fill or V-carving. Even-odd nesting creates holes; overlapping shapes can cancel in the filled region.

For a fit error, compare tool diameter with the actual feature width. Reducing the numeric diameter without changing the physical cutter creates an incorrect toolpath. Use a suitable tool or change the design. Internal corners narrower than the cutter cannot be machined sharp by that cutter.

### A solid rebuild reports “features too fine for the 1 nm grid”

Studio models solids on a grid of one nanometre and refuses a result it cannot represent validly there. This is rare. It happens where two faces almost coincide without coinciding, usually after both shapes were turned by an angle that is not a quarter turn: for example two blocks built to share a face and then rotated separately. The message names the feature or the script line. Move, turn or resize one of the two shapes by a small amount (a hundredth of a millimetre is plenty), or make them overlap properly instead of only touching. Studio does not fall back to another modelling library for one part, because the part would then change its facets between rebuilds. Setting `KERFKITE_SOLID_BACKEND=manifold` in the server's environment selects the earlier modelling library for the whole installation.

### A model with many spheres exceeds the triangle budget

A sphere has about twice the triangles it had before Studio's own solid kernel, for the same `$fn`. Reduce `$fn` on the spheres, or the number of pattern instances.

### A V-carve leaves thin strokes out

The cut stays one **V detail sampling** step short of every wall, so a stroke narrower than two steps is not cut: with the 0.5 mm the field starts at, anything thinner than 1 mm. When nothing is left the job is refused with **Operation produced no toolpaths**. Set a finer sampling, 0.1 or 0.2 mm, for small lettering and thin fonts.

### Pocket has residual material

Use a stepover no larger than half cutter diameter. Inspect inaccessible corners and narrow regions even when the stepover passes validation. Concentric pocketing is not adaptive clearing, and the tool must support the generated plunge entry. V-carving can also leave wide flat areas; it is not automatically a complete flat-clearing strategy.

### Text has depth outlines but no filled letter surface

Text outline depth and filled relief are separate workflows. Select V-carving, raised/recessed relief or the relevant area operation for the desired result. The depth in the Text panel is for following the outline as a line; a V-carve, a pocket or a profile of the text has the depth on the CAM tab. Y tilt varies the depth across text; it does not automatically generate a solid or a pocket. Review whether the chosen operation uses a flat cutter or a V-bit, and keep tool changes in separate jobs.

### Relief is slow or leaves extra material

Reduce grid resolution or increase stepover while preserving the required feature detail. The contact calculation uses conservative cell envelopes, so coarse maps can leave extra material deliberately. Use appropriate resolution and allowance for roughing/finishing review. Smaller tools and more rows can increase contact checks sharply; complexity limits reject work beyond the bounded workload.

The UI says whether the relief's contact ran on the processor's threads or on a GPU as well. `kerfkite-cam calibrate` measures the contact on the threads and on any usable GPU and reports how a job would be shared between them. A native build is specific to its operating system and architecture; copying a macOS program to a Pi or a Windows installation will not work.

### Stock preview differs from a real cut

The preview samples the stock and can miss fine details. It does not check holders, clamps, the chuck, tool deflection or every swept-volume collision. The STL workflow is top-access height-field machining, not undercut/multi-axis machining. Record the resolution, tool shape, allowance and source model when reporting a mismatch.

### Ordered operations are rejected

Check that every enabled object uses the same head, protocol, work area and compatible cutter geometry. A continuous file cannot silently swap a flat cutter for a V-bit or a different diameter. Split those into separately reviewed jobs. Remember that an object's assigned settings can differ from the currently visible global controls; clear/reassign its operation if needed.

## Rotary faults

| Symptom | Check and next action |
| --- | --- |
| Rotary target rejects the job | Select a listed rotary postprocessor and supported head. Open the [rotary guide](ROTARY.md) for its axes, controller checks and export mode. |
| A job previews but the machine cannot start it | Check the selected serial protocol and the controller’s independent-axis readback. A dual-gantry firmware profile can report only XYZ. Generate a fresh rotary preview after editing the design or dimensions. |
| Seam endpoint check fails | Check the `π × diameter` design span and align opposite-edge endpoints in axial position and depth. The comparison tolerance is 0.01 mm. |
| Seam check passes but physical seam is wrong | Measure the real diameter and verify seam zero, axis direction and physical alignment. The endpoint check does not establish tangency or compensate an inaccurate stock diameter. |
| Rotary uses X instead of the other design axis | Read the axial and radial output axes for your selected rotation axis. Establish the corresponding axial origin, seam angle and surface zero on the machine. |
| Angles exceed 360° | Expected for a continuous unwrapped A axis. Do not apply modulo-360 rewriting: it can change the intended movement direction/path. |
| Cut crosses the cylinder centre | Reduce depth or use an appropriate cylinder; the exporter rejects Z at or beyond the centre radius. |

The cylindrical preview shows the programmed angular travel. Controller acceleration, chuck clearance and material removal still require physical verification.

## Controller and manual input

### Physical port is disabled or missing

The server defaults to simulator-only. Physical use requires explicit `--enable-hardware`; adding that flag is not calibration or commissioning. Check the selected protocol, OS serial permissions, cable and whether another sender has the port open. A power-only USB cable does not provide a serial connection. Disconnect before switching protocols.

### GRBL mode, power or travel mismatch

Wait for settings readback. Check `$32` against the actual head and `$30` against the intended S/RPM command range. A 25 W optical laser rating is not an S-value of 25. Check work-area dimensions against current controller travel and the physical setup. Do not blindly apply an old settings export from another machine.

After changing a head, verify its mounting and re-establish focus/Z and work zero. The confirmed head-mode command turns powered outputs off while applying the supported mode change; it does not determine the new tool length or stock surface automatically.

### GRBL says ready but Marlin behaves differently

Marlin uses different initialization, acknowledgements, homing and zero commands. It needs firmware configured for the intended CNC spindle functions. Studio waits for an acknowledged M400 before claiming job completion; ordinary `ok` responses are not proof that all buffered motion has finished. Live physical compatibility remains a commissioning task.

### The controller is locked, or a job was stopped

Many GRBL machines with homing switches start **locked**, and every machine locks after a limit switch, a failed probe or an alarm. The machine panel says which, in words beside the alarm's number. Choose **Home**; on a machine without homing switches check that it is clear and safe to move, choose **Unlock alarm**, and set work zero. There is no need to disconnect. **Reset / abort** works the same way: afterwards the state reads **Stopped** until you home or unlock.

On a Marlin that was stopped, reset or switch the board off and on before you connect again: it answers nothing until then, and a connection ends in **The firmware did not answer**.

**Work zero is not set** appears when the controller has restarted, was switched off since the last connection, or was stopped while it was moving. It no longer knows for certain where the work is, so Studio refuses a job until you set work zero on X, Y and Z, or home the machine. Marlin forgets work zero when it homes, so there set it after homing. It also appears when an axis's steps per millimetre or direction has been changed ($100 and up, $3, or M92), also by restoring the controller's settings ($RST=, M502) or from another program: the controller counts its position in steps, so work zero is then somewhere else, and homing does not bring it back. The same goes for a machine that has homed after its switch side, pull-off or travel was changed ($22, $23, $27, $130 and up). Set it again. If it was a rotary axis, turn it to its start angle first: **Set work zero** then sets it with X, Y and Z. Jogging still works. Homing brings back the zero kept in a controller's memory: check it with the tool clear of the work. It does not bring back one that was set while the machine was unlocked and not homed: home first, then set work zero. A reset, which **Stop** is, also takes away what a macro set with `G92`, and a Z zero that was set while a macro's tool length (`G43.1`) was in use. Studio asks for those again.

A single command the controller refuses, such as a jog beyond its soft limits, is reported once and stops nothing.

If a stop is not confirmed, Studio sends it again, up to three times, and then says so. Use the machine's own emergency stop; do not wait for the software.

### A timeout/reset occurs

Treat motion and output state as uncertain until checked locally. Record the last accepted command and controller log. Resolve the underlying connection/firmware issue, home or unlock, reconnect when that is not offered, and re-establish the necessary origin/setup before generating or starting another job. Do not automatically replay an ambiguous job from the beginning: part of it may already have executed.

For a GRBL feed hold requested from Studio or the pendant, fresh `Hold:0` (or legacy `Hold`) reports confirm that movement has stopped. During **Decelerating**, wait for **Hold** before selecting Resume. On resume, Studio waits for the controller to report Run or Idle before transmitting further lines. A machine whose own hold button is still pressed, or was pressed again, stays where it is: the state goes back to **Hold** after about 15 seconds, or sooner when its safety door was opened, and the job is kept. Release the button or close the door and choose **Resume** again. During the stationary hold, Studio pauses the acknowledgement and completion timers until resume. The controller must keep reporting its status throughout the hold. A missing hold confirmation or lost status can still abort the job.

**Not answering** means that a GRBL controller which was idle has said nothing for three seconds, as when its power is off and its USB chip still has power. Check the machine's power and cable. The state changes back when it speaks. **Unknown** means that the workstation server itself does not answer the page; only **Feed hold** and **Reset / abort** are offered until it does.

A long cut is not a timeout. While a GRBL controller reports that it is moving, or a Marlin controller that it is busy, Studio waits. It stops the job when the controller falls silent.

For Marlin, homing, probing, dwelling and spindle commands may take up to five minutes; a firmware built without its busy messages can still exceed the ordinary acknowledgement timeout on another long blocking command. Its fault handler requests M112, but immediate processing depends on firmware emergency-parser behavior. Do not repeatedly increase timeouts to hide a failing connection.

### Connecting to a machine that is still moving or held

A controller with its own power goes on with the moves it holds when the USB cable comes out. Connect again: Studio waits until they are finished before it asks for the settings, and does not carry on the job. **Stop** is there all the time. If the controller was held, or its safety door is open, choose **Resume** to let it finish what it holds, after closing the door, or **Stop** to end it. A spindle or laser that the lost job left on is turned off when you disconnect, unless the controller has restarted since.

Set work zero again when Studio asks for it, and check how far the cut came before you run anything else.

### Keyboard/gamepad will not jog

Use a local server session, enable manual input and confirm the controller is connected, idle and not running a job. The page must have focus, and text inputs must not have focus. Key-repeat is ignored. OS/browser shortcuts may reserve some keys.

Use a gamepad with browser-standard mapping. Press a button, refresh the device list and select it. After enabling or changing mapping, release the hold-to-jog button, centre the stick, then hold it and deflect for one increment. Centre again before the next increment. Gamepad steps are capped at 1 mm, one axis at a time. Focus loss/disconnection disables input. Dedicated XHC pendants are not supported by this browser-gamepad adapter.

If the feed is rejected, use a feed accepted by the selected controller's jog guard. The manual panel's upper bound does not override a stricter driver limit. Test direction/mapping with the simulator and then a commissioned, supervised setup.

## HTTPS login, receiver uploads and phone controls

| Symptom | Check and next action |
| --- | --- |
| No login/password works on a new install | There are no default credentials. Create a user with the setup CLI, choosing a password or using its secure generator. |
| Forgotten password | Use the operator `reset-password` command from [WEB.md](WEB.md). It revokes that account's sessions/upload tokens; issue replacement upload tokens where needed. |
| Certificate warning or rejected HTTPS connection | Check certificate expiry, hostname/IP SAN, matching key and client trust. Trust the intended self-signed certificate explicitly or install a trusted certificate. Do not disable verification as the fix. |
| HTTPS request rejected for host/origin | Open the configured public HTTPS URL exactly. The service expects that origin and direct TLS/TCP passthrough; forwarded proxy headers are not implicitly trusted. |
| Session expired or CSRF/reload error | Download unsaved artwork first, then log in/reload. A session has idle and absolute expiry. |
| Login throttled | Stop repeated attempts, confirm the account details and allow the throttle window of 15 minutes to expire. A password reset by the operator ends the wait for the account, but not for an address that failed ten times itself. |
| No receiver destination appears | Configure it on the hosted server with the receiver-issued upload token, then restart to load the destination configuration. |
| File upload receipt missing/timeout | Inspect the Pi receiver inbox before retrying. A failed response can occur after the file was stored. Successful receipt confirms file checksum/size, not execution. |
| `file://` upload blocked | The receiver needs `--allow-file-upload`, the browser must trust its HTTPS certificate and the upload token must be valid. Browser private-network/CORS policies may still restrict the flow. |
| Receiver storage full | Download needed files, then delete unwanted server copies. Quotas apply per account; never assume deletion creates a separate backup. |
| Phone Start is unavailable | Generate and confirm a job at the local workstation, then arm it. The one-use arm must still be valid and the controller ready. An upload does not arm a job. |
| Phone displays stale/disconnected data | Check connectivity and the running monitor; do not infer a successful pause/stop from missing updates. Check the machine locally. |
| Phone pairing fails after restart | Restarting generates a new pairing token. Use the new pairing link. |
| **The phone listener could not start** | Another program, perhaps a second KerfKite, holds the port that the message names. Close it and enable pairing again. |
| A phone action **came too late and was not done** | The network held it up for more than six seconds. Nothing moved. Read the status and choose the action again. |
| The phone says that its **app or page is older than Studio** | Update Pocket, or load the monitor page again. Until then the phone can show the status, pause and stop. |

The account-based HTTPS editor and bearer-token phone monitor have different purposes. With the TLS relay `kerfkite-pendant-tls` beside the server, as the packages install it, the monitor is encrypted by default, using a certificate created for each pairing and identified in the pairing link; Pocket 0.5.0 or later accepts only that certificate. It uses plain HTTP when that program is missing, when **Unencrypted pairing** or `--monitor-plaintext` is chosen for an older phone, and it uses your own certificate with both certificate/key options. If Pocket reports that the receiver's certificate does not match the pairing link, pairing was re-enabled since the link was copied: copy a fresh link. Do not expose the monitor through public port forwarding. The hosted receiver's upload tokens only store files, while the paired monitor can act on an explicitly armed job.

## Quotes and printed templates

Check quantity, per-unit versus per-order fields, time multiplier, travel/startup allowance, currency and tax. Margin is not markup: a 20% gross margin means cost divided by 0.8, not cost multiplied by 1.2. Preview cutting time excludes several real production costs.

If a quote/design does not print, allow the print popup and use the browser's PDF/printer dialog. For 1:1 designs choose tiled A4 landscape, set the final print to 100%/actual size and measure the 50 mm reference. Disable driver/PDF fit-to-page scaling. A correctly sized SVG/PDF does not guarantee the printer used the same scale.

## Known acceptance limits

Full LightBurn workflow parity, robust general DXF/PDF import, complete SVG semantics, camera calibration, arbitrary complex-script text shaping, dedicated XHC pendant integration and additional live controller ecosystems are not complete. Advanced CAM does not have full filesystem-mode parity. Tool changes/probing, production-grade clamp/holder collision checking and optimized industrial toolpath strategies remain separate gaps.

Cross-platform builds, independent internet-service security acceptance and physical machine/gear/laser/knife/phone-stop testing must be tracked as their own evidence. Consult [STATUS.md](STATUS.md) for the current record rather than treating the existence of a button or a passed unit test as deployment acceptance.
