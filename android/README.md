# Studio Pocket for Android

Studio Pocket combines an offline vector sketch editor with a native CNC pendant for Android. Pocket supports Android 8.0 (API 26) or later with a minimum supported device RAM of 2 GB. It uses a touch canvas and numerical dimensions. Files saved from the app open in the desktop and Raspberry Pi workstation. The current template, solid modelling and machining workflows run on that workstation.

## Install and draw

Build the debug APK using Android Studio with JDK 17 or newer, Android SDK Platform 35 and Build Tools 35 installed. Open this directory as the project. Alternatively, from this directory run:

```sh
./gradlew assembleDebug
```

On Windows run `gradlew.bat assembleDebug`. The first build fetches the Gradle distribution, the plugin and the ZXing core library (QR decoding) from Maven Central; it uses the installed Build Tools 35.0.0. Subsequent builds can use `--offline` once the dependencies are cached. The installable debug APK appears at `app/build/outputs/apk/debug/app-debug.apk`. Transfer the APK to the phone and open it from Files, or choose Run in Android Studio with your development device selected.

1. Tap **Add shape** and choose Rectangle, Ellipse or Polygon. Enter **Width** and **Height** in millimetres. **X** and **Y** locate the lower-left corner on the project’s work area (680 × 240 mm for a new drawing). A polygon accepts 3–64 sides. Tap **Apply**.
2. Tap the drawing or its object row to select a shape. **Edit** reopens its dimensions. The preview fits all shapes automatically. A tap on or just outside an outline counts. Where shapes overlap, the smallest one under the tap is selected first; tap again to move to the next, or use the object list. Each new shape starts 5 mm up and to the right of the previous default position so it does not hide the last one. Each applied change saves the private draft on this device.
3. Choose **CNC router**, **Laser** or **Drag knife**. Tap **Studio project**, choose a destination in the system file picker and save. **SVG** writes a vector drawing with physical dimensions and preserves the placement on the work area.
4. Open the project in KerfKite Studio. The workstation reads the head selection and editable outline geometry. Set the intended tool, feed, depth or laser power, then generate the machining preview. The sketch workspace exports design files. Open the separate **CNC pendant** screen to pair with the receiver.

**Quick guide** inside the app walks through these same controls. Clearing app data deletes its private project library. Use the system file picker to keep a portable copy.

## Keep the display on

Turn on **Keep screen awake** above the drawing or above **Jog** on the pendant to keep Pocket visible during a long job. The switch starts off. Both screens share the choice and remember it after a restart. Leaving Pocket or turning the switch off restores the phone’s usual screen timeout. You can still lock the phone with its power button.

## Open and organise projects

Choose **My projects → New project** and give the drawing a name. Edits save to the active project in private storage. **My projects** also lets you switch projects, rename one, duplicate it or delete the local copy. Upgrading from Pocket 0.3.0 keeps the previous single draft as **Pocket design**. If a project cannot be opened, Pocket offers to delete its copy. Export important projects before uninstalling or clearing application data.

Choose **Open file**, select a Studio JSON document with the Android file picker, check the object count and work area, then tap **Open copy**. Your active project stays in the library. Opening or editing a copy leaves the source file untouched.

* **Pocket drawings** reopen with their machine head, dimensions and primitive controls. Compatible outlines from version 0.3.0 recover the original shape when its sampled points match. Other planar artwork supports moving and resizing, including open paths and objects with multiple contours.
* **Desktop references** show their XY outlines in a read-only view. Use **Studio project** to export the complete source document, including the original CAD history, layers, object metadata and machining settings. Renaming a reference changes its name in the Pocket library only.
* To edit the XY artwork separately, choose **My projects → Extract editable artwork** on a desktop reference. This makes a new drawing from all displayed outlines. SVG preserves open paths and separate contours. A Studio export from an artwork copy has output off for every object. Review and enable the intended objects in Studio before generating a toolpath.

Try opening a two-path desktop project containing an open line and a closed outline. Extract the artwork, edit an object's position, export it and reopen the original reference from **My projects**. Both drawings stay available.

## Pair the CNC pendant

Open **CNC pendant** in Pocket. Connect the phone and Studio receiver using Wi-Fi, a USB-tether IP link or Bluetooth tethering/PAN. The receiver continues to control the machine. See the [phone connection guide](../docs/PHONE-CONNECTIONS.md) for the transport setup.

1. Start the Studio receiver with the phone monitor and the desired remote control permissions enabled. Tap **Scan QR code** and hold the code shown under **Phone pendant** in Studio inside the square; Pocket asks for camera access the first time, and pairs as soon as the code is read. Or paste the monitor’s complete pairing link into **Monitor pairing link**, then tap **Pair**, including the token after the `#`. A link that ends in `&fp=` and a fingerprint is encrypted: Pocket 0.5.0 or later accepts only the certificate Studio created for that pairing. For an HTTPS link without a fingerprint, the certificate must match the address and chain to a system CA or a CA installed on the phone. An HTTP pairing requires explicit confirmation and a private IPv4 address or loopback.
2. Check the displayed receiver state, protocol and coordinate basis. **Work** identifies work coordinates and **Machine** identifies controller machine coordinates. Some controllers omit position. With a connected idle machine and manual controls enabled, select the increment and feed, then tap an X, Y or Z button for a single signed jog. **Home** moves the axes. **Zero XYZ** sets the current work origin. Both ask for confirmation.
3. For a job, prepare and arm the preview in Studio. Confirm **Start** in Pocket to run the armed job. **Pause** and **Resume** follow controller status. **Stop** aborts at once, without a question. If an acknowledgement is lost, check the receiver’s current state before issuing another action.
**Stop** can be tapped at any time while Pocket is paired: while a Start or jog waits for its response, and while the status is out of date. Each tap is sent at once, also when you leave the screen straight after it. If Pocket says that the machine may not have stopped, tap it again or use the machine’s own stop. A jog, **Home**, **Zero XYZ**, **Start** or **Resume** that a bad link holds up is not done: the receiver refuses one that arrives more than six seconds after the status it was chosen from, and Pocket says that it came too late. Read the status and choose it again. A controller that starts locked, or was stopped, shows what to do in red; **Home** is offered for it, and **Unlock** is at the workstation. A pending Start needs a current preview confirmation from the workstation. After a timeout, check the receiver state before arming again. If Pocket displays **Update the Studio receiver for motion controls**, update the receiver for motion commands; paired Stop and status remain available. If it says that the app is older than Studio, update Pocket: until then it can show the status, pause and stop, but not move the machine.

4. Backgrounding the pendant disables its controls. Returning to it requests fresh status. Turning or folding the phone keeps the pairing. **Forget pairing** clears the token. Closing the pendant or restarting the app also requires a new pairing. Restarting the receiver revokes its previous link.

## Scope

Portable imports accept Studio version 1 vector documents up to 4 MB, 128 objects and 100,000 XY points within the declared work area. Projects with only solid features, unsupported formats, invalid coordinates or larger geometry stay on the desktop. Pocket displays sampled planar outlines. The workstation owns 3D modelling, CAM, simulation and the controller connection. Portable import and export use Android’s system document picker; project files require no storage permission.

## Project acceptance on an emulator

With Android platform-tools on PATH, boot a disposable Android emulator and run the following from the repository root. The optional `--previous` APK must be signed by the same key as the new APK. Use a fresh emulator for the migration test.

```sh
python validation/android_projects_workflow.py --serial emulator-5554 --apk path/to/Pocket.apk --previous path/to/previous-Pocket.apk
```

The harness creates a synthetic project in the emulator’s Download folder and drives Android’s document picker. It checks a desktop reference round trip, a separate editable artwork copy, SVG open paths, named projects, invalid-file handling, and persistence across restart. Install the desktop validation dependencies for the shared emulator helpers. For phone controls, see the [pendant acceptance procedure](../docs/PHONE-CONNECTIONS.md).

To verify the display preference, run this on a disposable emulator. The check exercises both screens, preserves a drawing through the signed upgrade, checks that the pairing window stays protected and measures an idle screen timeout. It restores the emulator display settings afterward.

```sh
python validation/android_screen_awake_workflow.py --serial emulator-5554 --apk path/to/Pocket-0.4.1.apk --previous path/to/Pocket-0.4.0.apk
```

For integrated priority Stop validation, boot a disposable emulator, build the workstation server (`native/README.md`), install Playwright and Chromium, and run the following. The test opens the workstation, generates and arms a preview, then verifies that one phone can stop a pending Start or jog and recover fresh status.

```sh
python validation/android_priority_stop_workflow.py --serial emulator-5554 --apk path/to/Pocket.apk
```
