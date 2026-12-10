# build_libssh.cmake - libssh with mbedTLS, static, for the SSH mode on the
# platforms that have no libssh package: Windows and Android.
#
# Run by build_all.bat and build_android.sh; by hand:
#
#   cmake -DPLATFORM=windows-x64 -P scripts/build_libssh.cmake
#   cmake -DPLATFORM=android-arm64-v8a -DANDROID_NDK=<ndk> -DANDROID_PLATFORM=28 -P scripts/build_libssh.cmake
#
# Sources are cloned once into external/src (git needed), each target is
# built in external/build/<target> and installed in external/libssh-<target>,
# where cmake/LibSSH.cmake finds it.  An installed target is left alone
# unless FORCE=ON.
#
# Variables:
#   PLATFORM          windows-x64 | android-<abi> | linux-x64 (a test of this script)
#   ANDROID_NDK       NDK root (android targets)
#   ANDROID_PLATFORM  API level, default 28
#   GENERATOR         default Ninja
#   MBEDTLS_TAG       default v3.6.4
#   LIBSSH_TAG        default libssh-0.11.4
#   LIBSSH_REPO       default https://github.com/libssh/libssh-mirror.git
#   FORCE             ON to rebuild
#
# This file is part of RadioSSH.
# SPDX-License-Identifier: GPL-2.0-or-later

cmake_minimum_required(VERSION 3.21)

get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT PLATFORM)
  message(FATAL_ERROR "Give -DPLATFORM=windows-x64, android-<abi> or linux-x64")
endif()
if(NOT GENERATOR)
  set(GENERATOR Ninja)
endif()
if(NOT MBEDTLS_TAG)
  set(MBEDTLS_TAG v3.6.4)
endif()
if(NOT LIBSSH_TAG)
  set(LIBSSH_TAG libssh-0.11.4)
endif()
if(NOT LIBSSH_REPO)
  set(LIBSSH_REPO https://github.com/libssh/libssh-mirror.git)
endif()
if(NOT ANDROID_PLATFORM)
  set(ANDROID_PLATFORM 28)
endif()

set(SRC "${ROOT}/external/src")
set(BUILD "${ROOT}/external/build/${PLATFORM}")
set(PREFIX "${ROOT}/external/libssh-${PLATFORM}")

if(EXISTS "${PREFIX}/include/libssh/libssh.h" AND NOT FORCE)
  message(STATUS "libssh for ${PLATFORM} already in ${PREFIX} (FORCE=ON to rebuild)")
  return()
endif()

find_program(GIT git)
if(NOT GIT)
  message(FATAL_ERROR "git is needed to fetch mbedTLS and libssh")
endif()

function(run)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    string(REPLACE ";" " " _cmd "${ARGN}")
    message(FATAL_ERROR "Failed (${rc}): ${_cmd}")
  endif()
endfunction()

function(fetch name repo tag)
  set(dir "${SRC}/${name}-${tag}")
  if(NOT EXISTS "${dir}/CMakeLists.txt")
    message(STATUS "Cloning ${name} ${tag}")
    file(REMOVE_RECURSE "${dir}")
    run(${GIT} clone --depth 1 --branch ${tag} --recurse-submodules --shallow-submodules ${repo} "${dir}")
  endif()
  set(${name}_DIR "${dir}" PARENT_SCOPE)
endfunction()

fetch(mbedtls https://github.com/Mbed-TLS/mbedtls.git ${MBEDTLS_TAG})
fetch(libssh ${LIBSSH_REPO} ${LIBSSH_TAG})

# ---- Threading -----------------------------------------------------------------------
# libssh refuses to start on an mbedTLS built without threading support
# ("Error in auto_init()", then a crash in the random generator): its
# library constructor installs pthread locks, and the mbedTLS glue answers
# SSH_ERROR when mbedTLS cannot take them.
#  - POSIX (Android, Linux): mbedTLS gets its pthread threading.  The
#    header installed is the one libssh compiles against, so the change is
#    made in the source tree, from a pristine copy each time.
#  - Every platform: the glue answers SSH_OK instead, which is right for
#    RadioSSH (one thread uses libssh at a time) and is what Windows needs.
set(_cfg "${mbedtls_DIR}/include/mbedtls/mbedtls_config.h")
if(NOT EXISTS "${_cfg}.orig")
  file(COPY_FILE "${_cfg}" "${_cfg}.orig")
endif()
file(READ "${_cfg}.orig" _text)
if(NOT PLATFORM MATCHES "^windows")
  string(REPLACE "//#define MBEDTLS_THREADING_C" "#define MBEDTLS_THREADING_C" _text "${_text}")
  string(REPLACE "//#define MBEDTLS_THREADING_PTHREAD" "#define MBEDTLS_THREADING_PTHREAD" _text "${_text}")
endif()
file(WRITE "${_cfg}" "${_text}")

set(_glue "${libssh_DIR}/src/threads/mbedtls.c")
file(READ "${_glue}" _text)
string(REPLACE "#else\n    return SSH_ERROR;\n#endif" "#else\n    return SSH_OK; /* RadioSSH: libssh is used by one thread at a time */\n#endif" _text "${_text}")
file(WRITE "${_glue}" "${_text}")

# S_IWRITE is the old BSD name of S_IWUSR: glibc still has it, Android's
# bionic does not (misc.c, ssh_dir_writeable, POSIX branch only).
set(_misc "${libssh_DIR}/src/misc.c")
file(READ "${_misc}" _text)
string(REPLACE "(buffer.st_mode & S_IWRITE)" "(buffer.st_mode & S_IWUSR)" _text "${_text}")
file(WRITE "${_misc}" "${_text}")

# ---- What every configure gets ----------------------------------------------------
set(COMMON
  -G ${GENERATOR}
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_INSTALL_PREFIX=${PREFIX}
  -DCMAKE_INSTALL_LIBDIR=lib
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DBUILD_SHARED_LIBS=OFF)
set(ZLIB ON)
set(LIBSSH_EXTRA)
if(PLATFORM MATCHES "^android-(.+)$")
  set(ABI "${CMAKE_MATCH_1}")
  if(NOT ANDROID_NDK)
    message(FATAL_ERROR "Give -DANDROID_NDK=<path to the NDK>")
  endif()
  list(APPEND COMMON
    -DCMAKE_TOOLCHAIN_FILE=${ANDROID_NDK}/build/cmake/android.toolchain.cmake
    -DANDROID_ABI=${ABI}
    -DANDROID_PLATFORM=android-${ANDROID_PLATFORM}
    # The toolchain searches the sysroot only: let it see our prefix too.
    -DCMAKE_FIND_ROOT_PATH=${PREFIX})
  # Bionic has glob() and glob_t.gl_flags, so libssh's checks say yes, but
  # not the GNU flag GLOB_TILDE that src/config.c passes to it: answer the
  # check ourselves.  libssh then reads "Include" lines without wildcards,
  # and RadioSSH does not read ssh_config files anyway.
  set(LIBSSH_EXTRA -DHAVE_GLOB=OFF)
elseif(PLATFORM MATCHES "^windows")
  # No zlib on Windows: SSH compression stays off there.  The Microsoft
  # compiler, whatever CC says: libssh and mbedTLS are tested with it.
  set(ZLIB OFF)
  list(APPEND COMMON -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL -DCMAKE_C_COMPILER=cl)
endif()

# ---- mbedTLS ------------------------------------------------------------------------
message(STATUS "Building mbedTLS ${MBEDTLS_TAG} for ${PLATFORM}")
run(${CMAKE_COMMAND} -S "${mbedtls_DIR}" -B "${BUILD}/mbedtls" ${COMMON}
    -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DMBEDTLS_FATAL_WARNINGS=OFF
    -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DUSE_STATIC_MBEDTLS_LIBRARY=ON
    -DGEN_FILES=OFF)
run(${CMAKE_COMMAND} --build "${BUILD}/mbedtls" --config Release)
run(${CMAKE_COMMAND} --install "${BUILD}/mbedtls" --config Release)

# ---- libssh -------------------------------------------------------------------------------
message(STATUS "Building ${LIBSSH_TAG} for ${PLATFORM}")
run(${CMAKE_COMMAND} -S "${libssh_DIR}" -B "${BUILD}/libssh" ${COMMON}
    -DWITH_MBEDTLS=ON -DMBEDTLS_ROOT_DIR=${PREFIX}
    -DWITH_ZLIB=${ZLIB} -DWITH_GSSAPI=OFF -DWITH_SERVER=OFF -DWITH_SFTP=OFF -DWITH_PCAP=OFF
    -DWITH_EXAMPLES=OFF -DWITH_NACL=OFF -DUNIT_TESTING=OFF -DCLIENT_TESTING=OFF -DSERVER_TESTING=OFF
    -DWITH_SYMBOL_VERSIONING=OFF -DWITH_INTERNAL_DOC=OFF -DWITH_GEX=ON -DPICKY_DEVELOPER=OFF
    -DWITH_PKCS11_URI=OFF -DWITH_FIDO2=OFF ${LIBSSH_EXTRA})
run(${CMAKE_COMMAND} --build "${BUILD}/libssh" --config Release)
run(${CMAKE_COMMAND} --install "${BUILD}/libssh" --config Release)

if(NOT EXISTS "${PREFIX}/include/libssh/libssh.h")
  message(FATAL_ERROR "libssh did not install into ${PREFIX}")
endif()
message(STATUS "libssh for ${PLATFORM} ready in ${PREFIX}")
