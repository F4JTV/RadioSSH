#!/usr/bin/env bash
# ============================================================================
#  RadioSSH - build an AppImage
#
#  One file that runs on most Linux distributions without installing: the
#  program, the Qt libraries and QML modules, libssh, all inside.  Built
#  with linuxdeploy and its Qt plugin, fetched the first time into
#  .appimage-tools/.  Run it on the oldest distribution you want the
#  AppImage to run on (Ubuntu 24.04 here): it carries that system's libraries.
#
#  The AppImage starts the application; with "server" as first argument it
#  runs the headless server instead:
#      ./RadioSSH-1.0.0-x86_64.AppImage server --help
#
#  Usage:
#    ./make_appimage.sh            build the AppImage
#    ./make_appimage.sh --deps     install the build dependencies first (sudo)
#    ./make_appimage.sh --no-deps  never check them
#    ./make_appimage.sh --clean    start from an empty build directory
#    ./make_appimage.sh --help
# ============================================================================
set -uo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$SRC_DIR/build-appimage"
APPDIR="$BUILD_DIR/AppDir"
TOOLS="$SRC_DIR/.appimage-tools"
DO_CLEAN=0
DO_DEPS=ask

# shellcheck source=packaging/build-deps.sh
. "$SRC_DIR/packaging/build-deps.sh"

while [ $# -gt 0 ]; do
    case "$1" in
        --clean)   DO_CLEAN=1 ;;
        --deps)    DO_DEPS=yes ;;
        --no-deps) DO_DEPS=no ;;
        -h|--help)
            sed -n '2,21p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *) die "Unknown option: $1  (try --help)" ;;
    esac
    shift
done

step "Checking prerequisites"
RS_DEPS_MODE="$DO_DEPS"
RS_EXTRA_DEPS="file curl qml6-module-qtquick-controls qml6-module-qt-labs-platform"
rs_install_deps || true
command -v curl >/dev/null 2>&1 || die "curl missing: sudo apt install curl"
rs_ensure_direwolf "$SRC_DIR"

case "$(uname -m)" in
    x86_64)  ARCH=x86_64 ;;
    aarch64) ARCH=aarch64 ;;
    *) die "No linuxdeploy for $(uname -m)" ;;
esac
VERSION="$(rs_version "$SRC_DIR")"
QMAKE_BIN="$(command -v qmake6 || true)"
[ -n "$QMAKE_BIN" ] || QMAKE_BIN=/usr/lib/qt6/bin/qmake
[ -x "$QMAKE_BIN" ] || die "qmake6 not found (qt6-base-dev)"
say "Version       $VERSION"
say "Architecture  $ARCH"
say "Qt            $("$QMAKE_BIN" -query QT_VERSION) ($QMAKE_BIN)"

# ---- linuxdeploy ---------------------------------------------------------------
step "linuxdeploy"
mkdir -p "$TOOLS"
fetch() {
    local name="$1" url="$2"
    if [ ! -x "$TOOLS/$name" ]; then
        say "Downloading $name"
        curl -fL --retry 3 -o "$TOOLS/$name" "$url" || die "Could not download $url"
        chmod +x "$TOOLS/$name"
    fi
}
fetch "linuxdeploy-$ARCH.AppImage" \
      "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-$ARCH.AppImage"
fetch "linuxdeploy-plugin-qt-$ARCH.AppImage" \
      "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-$ARCH.AppImage"
# Without FUSE (containers, some distributions) the tools unpack themselves.
export APPIMAGE_EXTRACT_AND_RUN=1

# ---- build and stage ----------------------------------------------------------------
if [ "$DO_CLEAN" -eq 1 ]; then rm -rf "$BUILD_DIR"; fi
rm -rf "$APPDIR"
step "Building"
cmake -S "$SRC_DIR" -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=/usr -DRADIOSSH_BUILD_TESTS=OFF >/dev/null || die "Configuration failed."
cmake --build "$BUILD_DIR" -j"$(rs_build_jobs)" || die "Compilation failed."
DESTDIR="$APPDIR" cmake --install "$BUILD_DIR" >/dev/null || die "Install into the AppDir failed."
# What an AppImage has no use for: the systemd unit, udev rules (a system
# matter), the manual pages.
rm -rf "$APPDIR/lib/systemd" "$APPDIR/lib/udev" "$APPDIR/usr/share/man"

# The desktop entry of an AppImage names the program, not a path.
sed -i 's|^Exec=.*|Exec=radiossh|' "$APPDIR/usr/share/applications/radiossh.desktop"

# AppRun: the application, or the server with "server" as first argument.
cat > "$BUILD_DIR/AppRun" <<'EOF'
#!/bin/sh
HERE="$(dirname "$(readlink -f "$0")")"
for hook in "$HERE"/apprun-hooks/*.sh; do
    [ -f "$hook" ] && . "$hook"
done
if [ "${1:-}" = "server" ]; then
    shift
    exec "$HERE/usr/bin/radiossh-server" "$@"
fi
exec "$HERE/usr/bin/radiossh" "$@"
EOF
chmod +x "$BUILD_DIR/AppRun"

# ---- package ---------------------------------------------------------------------------
step "Packaging"
export QMAKE="$QMAKE_BIN"
export QML_SOURCES_PATHS="$SRC_DIR/src/qml"
export LINUXDEPLOY_OUTPUT_VERSION="$VERSION"
# Wayland as well as X11, when the system has the plugins.
QT_PLUGINS_DIR="$("$QMAKE_BIN" -query QT_INSTALL_PLUGINS)"
if [ -f "$QT_PLUGINS_DIR/platforms/libqwayland-egl.so" ]; then
    export EXTRA_PLATFORM_PLUGINS="libqwayland-egl.so;libqwayland-generic.so"
    export EXTRA_QT_PLUGINS="waylandcompositor"
fi
(
    cd "$BUILD_DIR" || exit 1
    rm -f ./*.AppImage
    "$TOOLS/linuxdeploy-$ARCH.AppImage" --appdir "$APPDIR" \
        --executable "$APPDIR/usr/bin/radiossh" \
        --executable "$APPDIR/usr/bin/radiossh-server" \
        --desktop-file "$APPDIR/usr/share/applications/radiossh.desktop" \
        --icon-file "$SRC_DIR/packaging/icons/hicolor/256x256/apps/radiossh.png" \
        --custom-apprun "$BUILD_DIR/AppRun" \
        --plugin qt --output appimage
) || die "linuxdeploy failed."

OUT="$(ls -t "$BUILD_DIR"/*.AppImage 2>/dev/null | head -1)"
[ -n "$OUT" ] || die "No AppImage produced."
FINAL="$SRC_DIR/RadioSSH-$VERSION-$ARCH.AppImage"
mv -f "$OUT" "$FINAL"

step "Result"
say "$FINAL ($(du -h "$FINAL" | cut -f1))"
say "Run:    $FINAL"
say "Server: $FINAL server --help"
