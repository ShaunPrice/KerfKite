#!/bin/sh
# Installs the Linux packages as a user does, on a system that has nothing of KerfKite's, as root and only in a container
# or a clean root: the previous release first, the new package over it, the installed desktop editor worked without a
# screen and on one, the package removed, then the portable archive. The user's own files must stay as they were.
#
#   linux_package_check.sh NEW.deb NEW.tar.gz OLD.deb SOURCE
#
# SOURCE is the repository's checkout. Needs a network that reaches the distribution's packages.
set -eu
new=$1 archive=$2 old=$3 source=$4
export DEBIAN_FRONTEND=noninteractive HOME=/root
apt-get update -q
apt-get install -y -q --no-install-recommends "$old"
test -x /opt/kerfkite/kerfkite-studio
test ! -e /opt/kerfkite/kerfkite-desktop

# What a user of the previous release has: the launcher's settings and a project, and drafts of the desktop editor.
user=/root
mkdir -p "$user/.config/KerfKite Studio" "$user/.local/share/KerfKite/editor" "$user/Documents"
echo '{"kept":"settings"}' > "$user/.config/KerfKite Studio/settings.json"
echo '{"kept":"draft"}' > "$user/.local/share/KerfKite/editor/kept.json"
echo '{"kept":"project"}' > "$user/Documents/kept.cncstudio.json"
kept() { find "$user/.config/KerfKite Studio" "$user/.local/share/KerfKite" "$user/Documents" -type f -exec sha256sum {} + | sort -k2; }
kept > /tmp/before

echo "== The new package over the previous release"
apt-get install -y -q --no-install-recommends "$new"
dpkg --verify kerfkite-studio
test "$(dpkg -S /opt/kerfkite/kerfkite-desktop)" = "kerfkite-studio: /opt/kerfkite/kerfkite-desktop"
# The programs with all they load; Open CASCADE's libraries are found from kerfkite-step.
missing=$(find /opt/kerfkite -maxdepth 1 -type f -perm -u+x ! -name '*.so*' -exec ldd {} \; 2> /dev/null | grep 'not found' || true)
test -z "$missing" || { echo "$missing"; exit 1; }
echo "No library is missing."

apt-get install -y -q --no-install-recommends python3 xvfb xauth xdotool xdg-utils shared-mime-info desktop-file-utils libglib2.0-bin
desktop-file-validate /usr/share/applications/org.kerfkite.Desktop.desktop
gio info -a standard::content-type "$user/Documents/kept.cncstudio.json" | grep -q 'content-type: application/x-kerfkite-project$'
test "$(xdg-mime query default application/x-kerfkite-project)" = org.kerfkite.Desktop.desktop
claims=$(grep -l kerfkite-project /usr/share/applications/*.desktop)
test "$claims" = /usr/share/applications/org.kerfkite.Desktop.desktop
exercise() { xvfb-run -a -s "-screen 0 1280x900x24" python3 "$source/validation/desktop_editor_smoke.py" "$@"; }
exercise /opt/kerfkite/kerfkite-desktop --step --screen
kept | cmp - /tmp/before
echo "== Removed"
apt-get remove -y -q kerfkite-studio
for left in /opt/kerfkite /usr/share/applications/org.kerfkite.* /usr/share/mime/packages/org.kerfkite.*; do
  test ! -e "$left" || { echo "$left is left behind"; exit 1; }
done
kept | cmp - /tmp/before
# With the package went its Qt: the archive has to bring its own.
apt-get autoremove -y -q
if ldconfig -p | grep libQt6; then echo "Qt is still installed"; exit 1; fi

echo "== The portable archive, with what its guide asks for: GTK 3 and WebKitGTK"
apt-get install -y -q --no-install-recommends libgtk-3-0 libwebkit2gtk-4.1-0 libgl1 xvfb xauth xdotool python3
mkdir -p "$user/my programs"
tar -C "$user/my programs" -xzf "$archive"
exercise "$user/my programs/kerfkite/kerfkite-desktop" --step --screen
"$user/my programs/kerfkite/kerfkite-desktop" --self-check | grep "^ok .*live camera"
"$user/my programs/kerfkite/kerfkite-desktop" --self-check | grep -F "$user/my programs/kerfkite/qt/plugins/platforms/libqxcb.so"
kept | cmp - /tmp/before
echo "The packages install, upgrade, work and go."
