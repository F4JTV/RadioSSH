cmake_minimum_required(VERSION 3.21)

project(RadioSSH VERSION 1.0.0
        DESCRIPTION "Remote shell over AX.25 packet radio with an embedded Dire Wolf modem"
        LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Android's integer version, monotonic across releases: 1.0.0 -> 10000.
math(EXPR RADIOSSH_VERSION_CODE "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")

option(RADIOSSH_BUILD_APP "Build the application (Qt Quick)" ON)
option(RADIOSSH_BUILD_SERVER "Build radiossh-server, the headless server" ON)
option(RADIOSSH_BUILD_TESTS "Build the unit tests (needs Qt6::Test)" ON)
if(ANDROID)
  # A phone is a client: no shell to offer, no headless server.
  set(RADIOSSH_BUILD_SERVER OFF)
  set(RADIOSSH_BUILD_TESTS OFF)
endif()

# ---- Toolchain quirks (from AX25Chess) ---------------------------------------
if(MSVC)
  add_compile_definitions(_USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS NOMINMAX)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    # clang-cl + lld-link + Qt's manifest: see AX25Chess, error 14001.
    add_link_options(/MANIFESTUAC:NO)
  endif()
endif()

# ---- Embedded Dire Wolf core ----------------------------------------------------
include(cmake/DirewolfCore.cmake)

# Qt 6.4 is what Ubuntu 24.04 and Raspberry Pi OS bookworm ship; Android and
# Windows use a newer Qt from qt.io.
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Network)
qt_standard_project_setup()

include(cmake/LibSSH.cmake)

# ---- Third-party code compiled in: Monocypher (Ed25519), miniz (deflate) ----
add_library(radiossh_thirdparty STATIC
  third_party/monocypher/monocypher.c
  third_party/monocypher/monocypher-ed25519.c
  third_party/miniz/miniz.c)
target_include_directories(radiossh_thirdparty PUBLIC third_party/monocypher third_party/miniz)
target_compile_definitions(radiossh_thirdparty PUBLIC
  MINIZ_NO_ZLIB_COMPATIBLE_NAMES MINIZ_NO_ARCHIVE_APIS MINIZ_NO_STDIO MINIZ_NO_TIME)
if(NOT MSVC)
  target_compile_options(radiossh_thirdparty PRIVATE -w)
endif()

# ---- The core: modem, links, protocol, client and server sessions ------------
set(RADIOSSH_CORE_SOURCES
  src/engine/DirewolfEngine.h src/engine/DirewolfEngine.cpp
  src/engine/AndroidPtt.h src/engine/AndroidPtt.cpp
  src/engine/AndroidNotify.h src/engine/AndroidNotify.cpp
  src/engine/AndroidUi.h src/engine/AndroidUi.cpp
  src/radio/RadioConfig.h src/radio/RadioConfig.cpp
  src/radio/ModemConfigFile.h src/radio/ModemConfigFile.cpp
  src/radio/ModemRuntime.h src/radio/ModemRuntime.cpp
  src/radio/AudioDevices.h src/radio/AudioDevices.cpp
  src/link/Transport.h src/link/Callsign.h
  src/link/Ax25Link.h src/link/Ax25Link.cpp
  src/link/TcpTransport.h src/link/TcpTransport.cpp
  src/link/LoopbackTransport.h
  src/protocol/RshProtocol.h src/protocol/RshProtocol.cpp
  src/protocol/Crypto.h src/protocol/Crypto.cpp
  src/protocol/SessionCodec.h src/protocol/SessionCodec.cpp
  src/protocol/StreamTools.h src/protocol/StreamTools.cpp
  src/config/Settings.h src/config/Settings.cpp
  src/client/KnownServers.h src/client/KnownServers.cpp
  src/client/SshWorker.h src/client/SshWorker.cpp
  src/client/ClientSession.h src/client/ClientSession.cpp
  src/terminal/TerminalEmulator.h src/terminal/TerminalEmulator.cpp
)
if(NOT ANDROID)
  list(APPEND RADIOSSH_CORE_SOURCES
    src/server/ShellProcess.h
    src/server/AccountStore.h src/server/AccountStore.cpp
    src/server/RadioServer.h src/server/RadioServer.cpp)
  if(WIN32)
    list(APPEND RADIOSSH_CORE_SOURCES src/server/ShellProcess_win.cpp)
  else()
    list(APPEND RADIOSSH_CORE_SOURCES src/server/ShellProcess_unix.cpp)
  endif()
endif()

add_library(radiossh_core STATIC ${RADIOSSH_CORE_SOURCES})
target_include_directories(radiossh_core PUBLIC
  src/engine src/radio src/link src/protocol src/config src/client src/server src/terminal)
target_link_libraries(radiossh_core PUBLIC Qt6::Core Qt6::Network direwolf_core radiossh_thirdparty)
target_compile_definitions(radiossh_core PUBLIC RADIOSSH_VERSION="${PROJECT_VERSION}")
if(NOT ANDROID)
  target_compile_definitions(radiossh_core PUBLIC RADIOSSH_HAS_SERVER=1)
endif()
if(RADIOSSH_HAVE_LIBSSH)
  target_link_libraries(radiossh_core PUBLIC radiossh_libssh)
  target_compile_definitions(radiossh_core PUBLIC RADIOSSH_HAVE_LIBSSH=1)
endif()
if(WIN32)
  target_link_libraries(radiossh_core PRIVATE winmm)
elseif(NOT ANDROID)
  # forkpty(): in libc since glibc 2.34, in libutil before.
  include(CheckSymbolExists)
  set(CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
  check_symbol_exists(forkpty "pty.h" RADIOSSH_FORKPTY_IN_LIBC)
  unset(CMAKE_REQUIRED_DEFINITIONS)
  if(NOT RADIOSSH_FORKPTY_IN_LIBC)
    target_link_libraries(radiossh_core PRIVATE util)
  endif()
endif()

# Dire Wolf's tables, written to the data folder at start-up.
set(RADIOSSH_DW_DATA ${DIREWOLF_DIR}/data/tocalls.yaml ${DIREWOLF_DIR}/data/symbols-new.txt)

# ---- Headless server ------------------------------------------------------------
if(RADIOSSH_BUILD_SERVER)
  qt_add_executable(radiossh-server src/headless/main_server.cpp)
  qt_add_resources(radiossh-server "direwolf_data_server" PREFIX "/direwolf-data" BASE ${DIREWOLF_DIR}/data
    FILES ${RADIOSSH_DW_DATA})
  target_link_libraries(radiossh-server PRIVATE radiossh_core)
  set_target_properties(radiossh-server PROPERTIES WIN32_EXECUTABLE OFF MACOSX_BUNDLE OFF)
  if(WIN32)
    target_sources(radiossh-server PRIVATE assets/radiossh.rc)
  endif()
endif()

# ---- Tests ---------------------------------------------------------------------------
if(RADIOSSH_BUILD_TESTS)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  enable_testing()
  set(_tests protocol terminal modem ssh)
  if(NOT WIN32)
    list(APPEND _tests session)      # a Unix shell behind a pty
  endif()
  foreach(_t ${_tests})
    add_executable(tst_${_t} tests/tst_${_t}.cpp)
    target_link_libraries(tst_${_t} PRIVATE Qt6::Test radiossh_core)
    add_test(NAME ${_t} COMMAND tst_${_t})
  endforeach()
  target_compile_definitions(tst_modem PRIVATE TEST_DW_DATA_DIR="${DIREWOLF_DIR}/data")
  # Two modems in two processes joined by audio pipes (Linux, ALSA):
  # scripts/run_radio_e2e.sh, not part of ctest (it takes a minute).
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND RADIOSSH_BUILD_SERVER)
    add_executable(radio_e2e_client tests/radio_e2e_client.cpp)
    target_link_libraries(radio_e2e_client PRIVATE radiossh_core)
    qt_add_resources(radio_e2e_client "direwolf_data_e2e" PREFIX "/direwolf-data" BASE ${DIREWOLF_DIR}/data
      FILES ${RADIOSSH_DW_DATA})
    add_executable(radio_e2e_keygen tests/radio_e2e_keygen.cpp)
    target_link_libraries(radio_e2e_keygen PRIVATE radiossh_core)
  endif()
endif()

# ---- The application ------------------------------------------------------------------
if(RADIOSSH_BUILD_APP)
  include(cmake/App.cmake)
endif()
