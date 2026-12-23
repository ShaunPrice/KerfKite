"""Build the public desktop installers on a macOS release workstation."""

import argparse
import os
import plistlib
import re
import shutil
import subprocess
import tempfile
import sys
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ICON = ROOT / "studio/static/app-icon.png"


def run(*cmd, **kwargs):
    subprocess.run(cmd, check=True, **kwargs)


# Every program the packages carry: the workstation server, the HTTPS editor, the MCP assistant server, the
# command-line CAM and the pendant's relay. The STEP add-on is optional, in step/.
NATIVE_PROGRAMS = ("kerfkite-studio", "kerfkite-web", "kerfkite-mcp", "kerfkite-cam", "kerfkite-pendant-tls")


def native_build(native, target):
    """The native programs of one target, <native>/<target>/: every program in NATIVE_PROGRAMS, and in step/
    the STEP add-on with Open CASCADE's libraries and notices where it was built. The
    .github/workflows/native-programs.yml workflow makes these folders."""
    folder = native / target
    if not folder.is_dir():
        folder = native / f"native-{target}"  # as gh run download names the workflow's artifacts
    suffix = ".exe" if target == "windows-amd64" else ""
    missing = [name + suffix for name in NATIVE_PROGRAMS if not (folder / (name + suffix)).is_file()]
    if missing:
        raise ValueError(f"{folder} lacks {', '.join(missing)}")
    return folder


# The desktop editor and its Qt, in desktop/, where native/desktop/package/install.cmake put them. A folder without
# them makes the packages of Studio alone.
EDITOR = "kerfkite-desktop"


def copy_native(folder, dest, parts=("step", "desktop")):
    """The server, its programs and the editor's files, with the parts the installer does not offer apart: the STEP
    add-on and the desktop editor. The assistant server (kerfkite-mcp) reads the template collection beside static/."""
    for item in folder.iterdir():
        if item.name in ("step", "desktop"):
            if item.name in parts:
                shutil.copytree(item, dest, dirs_exist_ok=True)
        elif item.is_dir():
            shutil.copytree(item, dest / item.name)
        else:
            shutil.copy2(item, dest)
    # A workflow's artifacts lose their file modes on the way down, so the programs are made executable again.
    for program in (*NATIVE_PROGRAMS, "kerfkite-step", EDITOR):
        if (dest / program).is_file():
            (dest / program).chmod(0o755)
    shutil.copytree(ROOT / "studio/static", dest / "static", ignore=shutil.ignore_patterns("__pycache__"))
    shutil.copy2(ROOT / "studio/builtin_templates.kkart", dest)


def go_notices(notices):
    """The licences of Go's standard library, for the launcher and the relay."""
    goroot = Path(subprocess.check_output(["go", "env", "GOROOT"], text=True).strip())
    notices.mkdir()
    shutil.copy(goroot / "LICENSE", notices / "Go-LICENSE")
    # The standard library includes vendored packages with additional notices.
    vendor = goroot / "src/vendor"
    for notice in vendor.rglob("*"):
        if notice.is_file() and notice.name.upper().startswith(("LICENSE", "COPYING", "PATENTS", "NOTICE")):
            target = notices / notice.relative_to(vendor)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(notice, target)


def payload(dest, native, goos, arch):
    """The launcher and what it starts: the workstation server and its programs."""
    dest.mkdir(parents=True)
    # Windows Setup has a component for each part, and on macOS the desktop editor is an application of its own.
    copy_native(native, dest, {"windows": (), "darwin": ("step",), "linux": ("step", "desktop")}[goos])
    shutil.copy(ROOT / "LICENSE", dest)
    go_notices(dest / "runtime-notices")
    exe = dest / ("KerfKite.exe" if goos == "windows" else "KerfKite")
    flags = "-s -w" + (" -H=windowsgui" if goos == "windows" else "")
    run(
        "go",
        "build",
        "-trimpath",
        "-buildvcs=false",
        "-ldflags",
        flags,
        "-o",
        exe,
        ".",
        cwd=HERE,
        env={**os.environ, "CGO_ENABLED": "0", "GO111MODULE": "off", "GOOS": goos, "GOARCH": arch},
    )
    return exe


def mac(work, out, native, arch, version):
    stage = work / "image"
    contents = stage / "KerfKite Studio.app/Contents"
    res = contents / "Resources"
    exe = payload(res, native, "darwin", arch)
    (contents / "MacOS").mkdir()
    exe.rename(contents / "MacOS/KerfKite")
    helper = contents / "MacOS/KerfKiteNative"
    run(sys.executable, HERE / "macos/build.py", arch, helper)
    run("codesign", "--force", "--sign", "-", helper)
    with Image.open(ICON) as im:
        im.save(res / "KerfKite.icns")
    (contents / "Info.plist").write_bytes(
        plistlib.dumps(
            {
                "CFBundleName": "KerfKite Studio",
                "CFBundleIdentifier": "org.kerfkite.studio",
                "CFBundleExecutable": "KerfKite",
                "CFBundleIconFile": "KerfKite.icns",
                "CFBundlePackageType": "APPL",
                "CFBundleVersion": version,
                "CFBundleShortVersionString": version,
                "LSUIElement": True,
            }
        )
    )
    run("codesign", "--force", "--sign", "-", contents.parent)
    run("codesign", "--verify", "--strict", contents.parent)
    if (native / "desktop").is_dir():
        mac_editor(stage / "KerfKite Desktop.app", native)
    (stage / "Applications").symlink_to("/Applications")
    suffix = "Apple-Silicon" if arch == "arm64" else "Intel"
    run(
        "hdiutil",
        "create",
        "-ov",
        "-format",
        "UDZO",
        "-volname",
        "KerfKite Studio",
        "-srcfolder",
        stage,
        out / f"KerfKite-macOS-{suffix}.dmg",
    )


def mac_editor(app, native):
    """The desktop editor's application: the bundle CMake made, with Qt inside it, and what it starts or serves."""
    shutil.copytree(native / "desktop" / f"{EDITOR}.app", app, symlinks=True)
    programs, res = app / "Contents/MacOS", app / "Contents/Resources"
    # Programs and libraries beside the program; everything else among the resources, or the signature does not hold.
    shutil.copy2(native / "kerfkite-pendant-tls", programs)
    if (native / "step").is_dir():
        for item in (native / "step").iterdir():
            if item.is_dir():
                shutil.copytree(item, res / item.name)
            else:
                shutil.copy2(item, programs)
    shutil.copytree(native / "desktop/desktop-notices", res / "desktop-notices")
    shutil.copy(ROOT / "LICENSE", res)
    go_notices(res / "runtime-notices")
    (res / "static").mkdir()
    for name in ("monitor.html", "monitor.js", "monitor.css"):  # the page for a phone's browser
        shutil.copy2(ROOT / "studio/static" / name, res / "static")
    shutil.copy2(ROOT / "studio/builtin_templates.kkart", res)
    with Image.open(ICON) as im:
        im.save(res / "KerfKite.icns")
    for item in programs.iterdir():
        item.chmod(0o755)
    # Signed from the inside out: each library, framework and program, then the application.
    code = [item for item in app.rglob("*.dylib") if not item.is_symlink()]
    code += sorted((app / "Contents/Frameworks").glob("*.framework"))
    code += [item for item in programs.iterdir() if item.name != EDITOR and item.suffix != ".dylib"]
    for item in (*code, app):
        run("codesign", "--force", "--sign", "-", item)
    run("codesign", "--verify", "--deep", "--strict", app)


# The project files of either editor. Their name ends in two parts, which a MIME type can go by.
MIME = """<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
  <mime-type type="application/x-kerfkite-project">
    <comment>KerfKite project</comment>
    <sub-class-of type="application/json"/>
    <icon name="kerfkite-studio"/>
    <glob pattern="*.cncstudio.json" weight="80"/>
  </mime-type>
</mime-info>
"""


def linux_editor(pkg):
    """The desktop editor's menu entry and file type, and what its Debian package depends on."""
    (pkg / "usr/share/applications/org.kerfkite.Desktop.desktop").write_text(
        "[Desktop Entry]\nType=Application\nName=KerfKite Desktop\nComment=Design, simulate and run CNC jobs\n"
        f"Exec=/opt/kerfkite/{EDITOR} %f\nIcon=kerfkite-studio\nTerminal=false\nCategories=Graphics;Engineering;\n"
        f"MimeType=application/x-kerfkite-project;\nStartupWMClass=KerfKite\n"
    )
    mime = pkg / "usr/share/mime/packages/org.kerfkite.Desktop.xml"
    mime.parent.mkdir(parents=True)
    mime.write_text(MIME)
    # The distribution's own Qt and C++ libraries, at the versions the program was built for.
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / "debian").mkdir()
        (Path(tmp) / "debian/control").touch()
        line = subprocess.check_output(["dpkg-shlibdeps", "-O", pkg / "opt/kerfkite" / EDITOR], cwd=tmp, text=True)
    needs = line.strip().removeprefix("shlibs:Depends=").split(", ")
    # Ubuntu 24.04 and Debian 13 renamed some libraries with t64; either name does.
    return [f"{need} | {need.replace('t64', '', 1)}" if "t64" in need else need for need in needs]


# What a Linux desktop has: the C and C++ libraries, the graphics drivers, X11, and what GTK 3 and WebKitGTK bring, which
# Studio's window needs too. Without sound (pulse) or GStreamer only the live camera is missing. The rest of what Qt uses goes with a portable archive.
SYSTEM_LIBRARIES = re.compile(
    r"^(ld-linux.*|lib(c|m|dl|rt|pthread|resolv|stdc\+\+|gcc_s|GL|GLX|EGL|GLdispatch|gbm|drm|X11|X11-xcb|xcb"
    r"|wayland-client|glib-2\.0|gobject-2\.0|gio-2\.0|gmodule-2\.0|gthread-2\.0|fontconfig|freetype|harfbuzz|graphite2"
    r"|expat|z|cups|dbus-1|xkbcommon|systemd|pulse|gst\w+-1\.0)\.so.*)$"
)
QT_PLUGINS = (
    "platforms/libqxcb.so",
    "platforms/libqoffscreen.so",
    "platforminputcontexts/libcomposeplatforminputcontextplugin.so",
    "platforminputcontexts/libibusplatforminputcontextplugin.so",
    "imageformats/libqjpeg.so",
    "imageformats/libqgif.so",
    "imageformats/libqico.so",
    "printsupport/libcupsprintersupport.so",
)


CAMERA = "kerfkite-camera.so"
CAMERA_PLUGIN = "multimedia/libgstreamermediaplugin.so"


def linux_qt(dest):
    """For the portable archive: this computer's Qt in qt/ beside the desktop editor, unmodified and as separate files,
    with the libraries it uses and the notice of each package they come from."""
    qt = dest / "qt"
    (qt / "lib").mkdir(parents=True)
    libraries = {}

    def needed(file):
        """What a file asks for itself, and then what those ask for; not what is behind a library of the system."""
        places = dict(re.findall(r"(\S+) => (/\S+)", subprocess.check_output(["ldd", file], text=True)))
        for name in re.findall(r"NEEDED\s+(\S+)", subprocess.check_output(["objdump", "-p", file], text=True)):
            if name not in libraries and not SYSTEM_LIBRARIES.match(name):
                libraries[name] = Path(places[name])
                needed(places[name])

    needed(dest / EDITOR)
    core = libraries["libQt6Core.so.6"]
    plugins = next(p for p in (core.parent / "qt6/plugins", core.parent.parent / "plugins") if p.is_dir())
    carried = QT_PLUGINS
    if (dest / CAMERA).is_file():  # through GStreamer, not through FFmpeg and all that it brings
        needed(dest / CAMERA)
        carried += (CAMERA_PLUGIN,)
    for name in carried:
        (qt / "plugins" / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(plugins / name, qt / "plugins" / name)
        needed(plugins / name)
    for name, file in sorted(libraries.items()):
        shutil.copy(file, qt / "lib" / name)
    (dest / "qt.conf").write_text("[Paths]\nPrefix = qt\nPlugins = plugins\n")
    owners = {}
    for file in (*libraries.values(), *(plugins / name for name in carried)):
        for place in (file, file.resolve(), Path("/usr") / file.relative_to("/")):
            answer = subprocess.run(["dpkg", "-S", place], capture_output=True, text=True)
            if answer.returncode == 0:
                owners.setdefault(answer.stdout.split(": ")[0].split(":")[0], []).append(file.name)
                break
        else:
            raise RuntimeError(f"No package owns {file}: its notice cannot be carried")
    notices = qt / "notices"
    notices.mkdir()
    listing = [
        "The libraries of this folder, unmodified, from these packages. The source of each is where its version is",
        "",
    ]
    for package, files in sorted(owners.items()):
        shutil.copy(Path("/usr/share/doc") / package / "copyright", notices / f"{package}.txt")
        source, version = (
            subprocess.check_output(
                ["dpkg-query", "-W", "-f=${source:Package} ${source:Version}\n", package], text=True
            )
            .splitlines()[0]
            .split()
        )
        listing.append(f"{package}: {', '.join(sorted(files))}")
        listing.append(f"    https://launchpad.net/ubuntu/+source/{source}/{version}")
    (notices / "PACKAGES.txt").write_text("\n".join(listing) + "\n")


def linux(work, out, native, arch, version, trial=None):
    pkg = work / "package"
    dest = pkg / "opt/kerfkite"
    payload(dest, native, "linux", arch)
    # The GTK window, in C; it finds WebKitGTK when it starts. native-programs.yml builds it with the programs, for
    # the same C library; a folder without it has it built here, which needs the GTK 3 headers.
    helper = dest / "kerfkite-native"
    if not helper.is_file():
        window = work / "window"
        run("cmake", "-S", HERE / "linux", "-B", window, "-DCMAKE_BUILD_TYPE=Release")
        run("cmake", "--build", window, "--target", "kerfkite-native")
        shutil.copyfile(window / "kerfkite-native", helper)
    helper.chmod(0o755)
    # The launcher points the menu entry and desktop shortcut of a portable copy at this icon.
    with Image.open(ICON) as im:
        im.resize((256, 256), Image.Resampling.LANCZOS).save(dest / "kerfkite-studio.png")
    desktop = pkg / "usr/share/applications/org.kerfkite.Studio.desktop"
    desktop.parent.mkdir(parents=True)
    desktop.write_text(
        "[Desktop Entry]\nType=Application\nName=KerfKite Studio\nComment=Design and simulate CNC jobs\n"
        "Exec=/opt/kerfkite/KerfKite\nIcon=kerfkite-studio\nTerminal=false\nCategories=Graphics;Engineering;\n"
    )
    icon = pkg / "usr/share/icons/hicolor/256x256/apps/kerfkite-studio.png"
    icon.parent.mkdir(parents=True)
    with Image.open(ICON) as im:
        im.resize((256, 256), Image.Resampling.LANCZOS).save(icon)
    editor = (dest / EDITOR).is_file()
    needs = ["xdg-utils", "ca-certificates", "libgl1", "libgtk-3-0", "libwebkit2gtk-4.1-0 | libwebkit2gtk-4.0-37"]
    # Wayland without X11 between, WebP pictures, and the live camera.
    recommends = "Recommends: qt6-wayland, qt6-image-formats-plugins, libqt6multimedia6\n" if editor else ""
    if editor:
        needs += linux_editor(pkg)
    meta = pkg / "DEBIAN/control"
    meta.parent.mkdir()
    revision = 2 if version == "0.2.1" else 1
    if trial:  # after the release of this version, and before the next
        revision = f"{revision}+trial{trial}"
    meta.write_text(
        f"Package: kerfkite-studio\nVersion: {version}-{revision}\nArchitecture: {arch}\nSection: graphics\n"
        "Priority: optional\nMaintainer: KerfKite Studio contributors <maintainers@users.noreply.github.com>\n"
        f"Depends: {', '.join(needs)}\n{recommends}"
        "Description: KerfKite CAD and machining simulator\n"
    )
    run("dpkg-deb", "--root-owner-group", "-Zxz", "--build", pkg, out / f"KerfKite-Linux-{arch}.deb")
    if editor:
        linux_qt(dest)
    run(
        "tar",
        "-C",
        dest.parent,
        "-czf",
        out / f"KerfKite-Linux-{arch}.tar.gz",
        dest.name,
        env={**os.environ, "COPYFILE_DISABLE": "1"},
    )


def deletions(folder, inside=True):
    """NSIS's commands to take out exactly the files of a folder Setup put in, and the folders that leaves empty."""
    lines = []
    for item in sorted(folder.rglob("*") if inside else folder.glob("*.dll"), reverse=True):
        lines.append(
            f'  {"RMDir" if item.is_dir() else "Delete"} "$INSTDIR\\{str(item.relative_to(folder)).replace("/", chr(92))}"'
        )
    return "\n".join(lines)


def windows(work, out, native, version, for_checks=False):
    payload(work / "payload", native, "windows", "amd64")
    # The compiler's own libraries, which every program here uses.
    installed = [f"!macro RemoveLibraries\n{deletions(native, inside=False)}\n!macroend"]
    if (native / "step").is_dir():
        # STEP import and export is a component the person chooses in Setup.
        shutil.copytree(native / "step", work / "step")
        installed.append(f"!macro RemoveStep\n{deletions(work / 'step')}\n!macroend")
    if (native / "desktop").is_dir():
        # The desktop editor with its Qt is a component too.
        shutil.copytree(native / "desktop", work / "desktop")
        installed.append(f"!macro RemoveEditor\n{deletions(work / 'desktop')}\n!macroend")
    (work / "installed.nsh").write_text("\n".join(installed) + "\n")
    run(sys.executable, HERE / "windows/build.py", work / "payload")
    with Image.open(ICON) as im:
        im.save(work / "app.ico", sizes=[(16, 16), (32, 32), (48, 48), (256, 256)])
    shutil.copy(HERE / "windows.nsi", work)
    setup = "KerfKite-Windows-x64-Setup.exe"
    nsis_args = [f"-DSTUDIO_VERSION={version}", "windows.nsi"]
    if for_checks:
        setup = "KerfKite-Setup-for-checks.exe"
        nsis_args.insert(0, "-DFOR_CHECKS")
    if shutil.which("makensis"):
        run("makensis", *nsis_args, cwd=work)
    else:
        run(
            "docker",
            "run",
            "--rm",
            "-v",
            f"{work}:/build",
            "-w",
            "/build",
            "kerfkite-installer-nsis",
            "makensis",
            *nsis_args,
        )
    (work / setup).replace(out / setup)


def studio_version():
    return (ROOT / "VERSION").read_text(encoding="utf-8").strip()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "programs",
        type=Path,
        help="Folder of the native programs, one folder per target as native-programs.yml uploads them",
    )
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "targets", nargs="+", choices=["mac-arm64", "mac-amd64", "linux-arm64", "linux-amd64", "windows-amd64"]
    )
    parser.add_argument(
        "--setup-for-checks",
        action="store_true",
        help="make a Windows Setup that installs on any Windows, as GitHub's Windows Server; for the checks only",
    )
    parser.add_argument(
        "--trial", type=int, help="number a Debian package made between releases, to install over the last"
    )
    args = parser.parse_args()
    try:
        builds = {target: native_build(args.programs.resolve(), target) for target in args.targets}
    except ValueError as exc:
        parser.error(str(exc))
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    version = studio_version()
    for target, native in builds.items():
        with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
            work = Path(tmp)
            platform, arch = target.split("-")
            if platform == "windows":
                windows(work, out, native, version, args.setup_for_checks)
            elif platform == "linux":
                linux(work, out, native, arch, version, args.trial)
            else:
                mac(work, out, native, arch, version)
