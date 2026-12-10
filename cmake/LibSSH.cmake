# LibSSH.cmake - libssh for the SSH mode, from one of two places:
#
#   - a prefix built by scripts/build_libssh.cmake (libssh + mbedTLS,
#     static): what build_all.bat (Windows) and build_android.sh do, in
#     external/libssh-<platform>.  Or any prefix given as RADIOSSH_LIBSSH_PREFIX.
#   - the system's libssh, through pkg-config: Linux (libssh-dev).
#
# Defines the interface target radiossh_libssh and RADIOSSH_HAVE_LIBSSH.
# Without libssh the program still builds; the SSH mode says it is missing.

option(RADIOSSH_WITH_SSH "Build the SSH mode (needs libssh)" ON)
set(RADIOSSH_LIBSSH_PREFIX "" CACHE PATH "Prefix of a libssh built by scripts/build_libssh.cmake")
set(RADIOSSH_HAVE_LIBSSH OFF)

if(RADIOSSH_WITH_SSH)
  set(_ssh_prefix "${RADIOSSH_LIBSSH_PREFIX}")
  if(NOT _ssh_prefix)
    if(ANDROID)
      set(_ssh_guess "${CMAKE_SOURCE_DIR}/external/libssh-android-${ANDROID_ABI}")
    elseif(WIN32)
      set(_ssh_guess "${CMAKE_SOURCE_DIR}/external/libssh-windows-x64")
    else()
      set(_ssh_guess "")
    endif()
    if(_ssh_guess AND EXISTS "${_ssh_guess}/include/libssh/libssh.h")
      set(_ssh_prefix "${_ssh_guess}")
    endif()
  endif()

  if(_ssh_prefix)
    find_path(RADIOSSH_LIBSSH_INCLUDE libssh/libssh.h PATHS "${_ssh_prefix}/include" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    find_library(RADIOSSH_LIBSSH_LIB NAMES ssh libssh PATHS "${_ssh_prefix}/lib" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    find_library(RADIOSSH_MBEDTLS_LIB NAMES mbedtls PATHS "${_ssh_prefix}/lib" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    find_library(RADIOSSH_MBEDX509_LIB NAMES mbedx509 PATHS "${_ssh_prefix}/lib" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    find_library(RADIOSSH_MBEDCRYPTO_LIB NAMES mbedcrypto PATHS "${_ssh_prefix}/lib" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    # mbedTLS 3.6 builds these two beside the others; mbedcrypto needs them
    # only when its configuration enables them, linking them costs nothing.
    find_library(RADIOSSH_EVEREST_LIB NAMES everest PATHS "${_ssh_prefix}/lib" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    find_library(RADIOSSH_P256M_LIB NAMES p256m PATHS "${_ssh_prefix}/lib" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    if(RADIOSSH_LIBSSH_INCLUDE AND RADIOSSH_LIBSSH_LIB AND RADIOSSH_MBEDCRYPTO_LIB)
      add_library(radiossh_libssh INTERFACE)
      target_include_directories(radiossh_libssh INTERFACE "${RADIOSSH_LIBSSH_INCLUDE}")
      # Order matters for static libraries: libssh, then what it uses.
      target_link_libraries(radiossh_libssh INTERFACE "${RADIOSSH_LIBSSH_LIB}")
      foreach(_l RADIOSSH_MBEDTLS_LIB RADIOSSH_MBEDX509_LIB RADIOSSH_MBEDCRYPTO_LIB RADIOSSH_EVEREST_LIB RADIOSSH_P256M_LIB)
        if(${_l})
          target_link_libraries(radiossh_libssh INTERFACE "${${_l}}")
        endif()
      endforeach()
      target_compile_definitions(radiossh_libssh INTERFACE LIBSSH_STATIC=1)
      if(WIN32)
        target_link_libraries(radiossh_libssh INTERFACE ws2_32 iphlpapi bcrypt)
      endif()
      if(ANDROID OR (UNIX AND NOT APPLE))
        # libssh's compression (zlib@openssh.com); the NDK has zlib.
        target_link_libraries(radiossh_libssh INTERFACE z)
      endif()
      set(RADIOSSH_HAVE_LIBSSH ON)
      message(STATUS "libssh: ${RADIOSSH_LIBSSH_LIB} (mbedTLS, from ${_ssh_prefix})")
    else()
      message(WARNING "libssh prefix ${_ssh_prefix} is incomplete; SSH mode disabled")
    endif()
  else()
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
      pkg_check_modules(RADIOSSH_SYS_LIBSSH IMPORTED_TARGET libssh>=0.9)
    endif()
    if(RADIOSSH_SYS_LIBSSH_FOUND)
      add_library(radiossh_libssh INTERFACE)
      target_link_libraries(radiossh_libssh INTERFACE PkgConfig::RADIOSSH_SYS_LIBSSH)
      set(RADIOSSH_HAVE_LIBSSH ON)
      message(STATUS "libssh: system, version ${RADIOSSH_SYS_LIBSSH_VERSION}")
    endif()
  endif()

  if(NOT RADIOSSH_HAVE_LIBSSH)
    if(ANDROID OR WIN32)
      message(WARNING "libssh not found: the SSH mode is disabled in this build. "
                      "Build it first with: cmake -P scripts/build_libssh.cmake (see the build scripts).")
    else()
      message(WARNING "libssh not found: the SSH mode is disabled in this build (sudo apt install libssh-dev).")
    endif()
  endif()
endif()
