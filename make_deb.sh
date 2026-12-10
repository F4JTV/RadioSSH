#!/usr/bin/env bash
# ============================================================================
#  RadioSSH - build a Debian package
#
#  Compiles and packages the program on the machine this runs on: Ubuntu
#  24.04 (amd64), or a Raspberry Pi under Raspberry Pi OS (arm64 or armhf,
#  bookworm or trixie) for a server at a high point. A .deb carries
#  compiled code, so one architecture equals one package: run it on the
#  kind of machine the package is for.
#
#  The package holds both programs: radiossh (the application) and
#  radiossh-server (headless, with a systemd unit that is installed but not
#  enabled).  Dependencies are worked out by dpkg-shlibdeps from the
#  libraries actually linked; the QML modules are declared in cmake/App.cmake.
#
#  Usage:
#    ./make_deb.sh             build the package
#    ./make_deb.sh --check     run lintian on the result
#    ./make_deb.sh --deps      install the build dependencies first (sudo)
#    ./make_deb.sh --no-deps   never check them, and do not ask
#    ./make_deb.sh --clean     start from an empty build directory
#    ./make_deb.sh --help
# ============================================================================
set -uo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$SRC_DIR/build-deb"
DO_CHECK=0
DO_CLEAN=0
DO_DEPS=ask

# shellcheck source=packaging/build-deps.sh
. "$SRC_DIR/packaging/build-deps.sh"

while [ $# -gt 0 ]; do
    case "$1" in
        --check)   DO_CHECK=1 ;;
        --clean)   DO_CLEAN=1 ;;
        --deps)    DO_DEPS=yes ;;
        --no-deps) DO_DEPS=no ;;
        -h|--help)
            sed -n '2,24p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *) die "Unknown option: $1  (try --help)" ;;
    esac
    shift
done

step "Checking prerequisites"
[ -f "$SRC_DIR/CMakeLists.txt" ] || die "Run this from the project directory."
RS_DEPS_MODE="$DO_DEPS"
RS_EXTRA_DEPS="dpkg-dev"
[ "$DO_CHECK" -eq 1 ] && RS_EXTRA_DEPS="$RS_EXTRA_DEPS lintian"
rs_install_deps || true

command -v cmake >/dev/null 2>&1 || die "cmake missing: sudo apt install cmake"
command -v ninja >/dev/null 2>&1 || die "ninja missing: sudo apt install ninja-build"
command -v cpack >/dev/null 2>&1 || die "cpack missing: it ships with cmake"
command -v dpkg-shlibdeps >/dev/null 2>&1 || die "dpkg-shlibdeps missing: sudo apt install dpkg-dev"
command -v gzip >/dev/null 2>&1 || die "gzip missing: sudo apt install gzip"
rs_ensure_direwolf "$SRC_DIR"

VERSION="$(rs_version "$SRC_DIR")"
ARCH="$(dpkg --print-architecture)"
say "Version       ${VERSION:-unknown}"
say "Architecture  $ARCH"
if [ -r /etc/os-release ]; then
    # shellcheck disable=SC1091
    . /etc/os-release
    say "System        ${PRETTY_NAME:-unknown}"
fi

# The maintainer scripts must be executable inside the package.
chmod 755 "$SRC_DIR"/packaging/deb/postinst "$SRC_DIR"/packaging/deb/postrm "$SRC_DIR"/packaging/deb/prerm 2>/dev/null || true

if [ "$DO_CLEAN" -eq 1 ] && [ -d "$BUILD_DIR" ]; then
    step "Cleaning"
    rm -rf "$BUILD_DIR"
fi
rm -f "$BUILD_DIR"/*.deb 2>/dev/null

step "Building"
cmake -S "$SRC_DIR" -B "$BUILD_DIR" -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=/usr \
      -DRADIOSSH_BUILD_TESTS=OFF >/dev/null || die "Configuration failed."
cmake --build "$BUILD_DIR" -j"$(rs_build_jobs)" || die "Compilation failed."

step "Packaging"
( cd "$BUILD_DIR" && cpack -G DEB ) || die "Packaging failed."

DEB="$(ls -t "$BUILD_DIR"/*.deb 2>/dev/null | head -1)"
[ -n "$DEB" ] || die "No .deb produced."
cp -f "$DEB" "$SRC_DIR/" && DEB="$SRC_DIR/$(basename "$DEB")"

step "Result"
say "File          $DEB"
say "Size          $(du -h "$DEB" | cut -f1)"
say "Dependencies:"
dpkg-deb -f "$DEB" Depends | tr ',' '\n' | sed 's/^ */    /'

if [ "$DO_CHECK" -eq 1 ]; then
    step "lintian"
    if command -v lintian >/dev/null 2>&1; then
        lintian --tag-display-limit 0 "$DEB" || true
    else
        say "lintian missing: sudo apt install lintian"
    fi
fi

step "Install with"
say "sudo apt install $DEB"
say "(apt, not dpkg -i: it pulls the dependencies on its own)"
say ""
say "Headless server (Raspberry Pi): see 'man radiossh-server', then"
say "  sudo systemctl enable --now radiossh-server"
