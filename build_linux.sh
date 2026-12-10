#!/usr/bin/env bash
# ============================================================================
#  RadioSSH - Linux build for development
#
#  Installs the build dependencies when asked, fetches and patches the Dire
#  Wolf sources on the first run, configures, compiles, and runs the unit
#  tests. The result stays in build/; nothing is installed. For packages,
#  see make_deb.sh and make_appimage.sh.
#
#  Usage:
#    ./build_linux.sh              configure and compile
#    ./build_linux.sh --test       ... and run the tests (ctest)
#    ./build_linux.sh --e2e        ... and the two-modem end-to-end test
#    ./build_linux.sh --run        ... and start the program
#    ./build_linux.sh --deps       install the build dependencies first (sudo)
#    ./build_linux.sh --no-deps    never check them, and do not ask
#    ./build_linux.sh --debug      a Debug build instead of Release
#    ./build_linux.sh --clean      start from an empty build directory
#    ./build_linux.sh --help
# ============================================================================
set -uo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$SRC_DIR/build"
BUILD_TYPE=Release
DO_TEST=0
DO_E2E=0
DO_RUN=0
DO_CLEAN=0
DO_DEPS=ask

# shellcheck source=packaging/build-deps.sh
. "$SRC_DIR/packaging/build-deps.sh"

while [ $# -gt 0 ]; do
    case "$1" in
        --test)    DO_TEST=1 ;;
        --e2e)     DO_E2E=1 ;;
        --run)     DO_RUN=1 ;;
        --deps)    DO_DEPS=yes ;;
        --no-deps) DO_DEPS=no ;;
        --debug)   BUILD_TYPE=Debug ;;
        --clean)   DO_CLEAN=1 ;;
        -h|--help)
            sed -n '2,21p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *) die "Unknown option: $1  (try --help)" ;;
    esac
    shift
done

step "Checking prerequisites"
[ -f "$SRC_DIR/CMakeLists.txt" ] || die "Run this from the project directory."
RS_DEPS_MODE="$DO_DEPS"
rs_install_deps || true
command -v cmake >/dev/null 2>&1 || die "cmake missing: sudo apt install cmake"
command -v ninja >/dev/null 2>&1 || die "ninja missing: sudo apt install ninja-build"
rs_ensure_direwolf "$SRC_DIR"

if [ "$DO_CLEAN" -eq 1 ] && [ -d "$BUILD_DIR" ]; then
    step "Cleaning"
    rm -rf "$BUILD_DIR"
fi

step "Building ($BUILD_TYPE)"
cmake -S "$SRC_DIR" -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE="$BUILD_TYPE" >/dev/null \
    || die "Configuration failed."
cmake --build "$BUILD_DIR" -j"$(rs_build_jobs)" || die "Compilation failed."
say "Programs: $BUILD_DIR/radiossh and $BUILD_DIR/radiossh-server"

if [ "$DO_TEST" -eq 1 ]; then
    step "Tests"
    ( cd "$BUILD_DIR" && QT_QPA_PLATFORM=offscreen ctest --output-on-failure ) || die "A test failed."
fi

if [ "$DO_E2E" -eq 1 ]; then
    step "Two modems, end to end"
    "$SRC_DIR/scripts/run_radio_e2e.sh" "$BUILD_DIR" || die "The end-to-end test failed."
fi

if [ "$DO_RUN" -eq 1 ]; then
    step "Starting"
    exec "$BUILD_DIR/radiossh"
fi
