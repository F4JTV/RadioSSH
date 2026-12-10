# App.cmake - the Qt Quick application, its packaging metadata and the
# Debian package (CPack).  Included from CMakeLists.txt.

find_package(Qt6 REQUIRED COMPONENTS Gui Quick QuickControls2)
if(QT_KNOWN_POLICY_QTP0002)
  qt_policy(SET QTP0002 NEW)
endif()

qt_add_executable(radiossh
  src/app/main.cpp
  src/app/AppController.h src/app/AppController.cpp
  src/app/LogModel.h src/app/LogModel.cpp
  src/app/TerminalView.h src/app/TerminalView.cpp
)
target_include_directories(radiossh PRIVATE src/app)

set(RADIOSSH_QML_FILES
  src/qml/Main.qml
  src/qml/TerminalPage.qml
  src/qml/ConnectionsPage.qml
  src/qml/ProfileDialog.qml
  src/qml/ServerPage.qml
  src/qml/AccountDialog.qml
  src/qml/KeysPage.qml
  src/qml/SettingsPage.qml
  src/qml/LogPage.qml
  src/qml/HostKeyDialog.qml
  src/qml/SecretDialog.qml
  src/qml/MessageDialog.qml
  src/qml/Card.qml
  src/qml/AccentButton.qml
  src/qml/WideButton.qml
  src/qml/WrapSwitch.qml
  src/qml/Field.qml
  src/qml/UpperField.qml
  src/qml/SectionTitle.qml
  src/qml/Led.qml
  src/qml/LineIcon.qml
  src/qml/KeyBar.qml
  src/qml/ChoiceBox.qml
)
foreach(_qml ${RADIOSSH_QML_FILES})
  get_filename_component(_name ${_qml} NAME)
  set_source_files_properties(${_qml} PROPERTIES QT_RESOURCE_ALIAS ${_name})
endforeach()
qt_add_qml_module(radiossh
  URI RadioSSH
  VERSION 1.0
  RESOURCE_PREFIX /qt/qml
  QML_FILES ${RADIOSSH_QML_FILES}
)
qt_add_resources(radiossh "assets" PREFIX "/" BASE assets FILES assets/radiossh.png)
qt_add_resources(radiossh "direwolf_data" PREFIX "/direwolf-data" BASE ${DIREWOLF_DIR}/data
  FILES ${RADIOSSH_DW_DATA})
if(WIN32)
  target_sources(radiossh PRIVATE assets/radiossh.rc)
endif()
set_target_properties(radiossh PROPERTIES WIN32_EXECUTABLE ON MACOSX_BUNDLE ON)
target_link_libraries(radiossh PRIVATE Qt6::Gui Qt6::Quick Qt6::QuickControls2 radiossh_core)

if(ANDROID)
  # android/ holds the Java side (USB PTT, the service that keeps the
  # session alive off screen, notifications) and the launcher icon; the
  # manifest is Qt's own template, completed by build_android.sh.
  set_target_properties(radiossh PROPERTIES
    QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_SOURCE_DIR}/android"
    QT_ANDROID_PACKAGE_NAME "org.radiossh"
    QT_ANDROID_APP_NAME "RadioSSH"
    QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
    QT_ANDROID_VERSION_CODE "${RADIOSSH_VERSION_CODE}"
    QT_ANDROID_APP_ICON "@mipmap/ic_launcher"
    QT_ANDROID_MIN_SDK_VERSION 28
    QT_ANDROID_TARGET_SDK_VERSION 35)
  if(COMMAND qt_add_android_permission)
    foreach(_perm RECORD_AUDIO MODIFY_AUDIO_SETTINGS WAKE_LOCK POST_NOTIFICATIONS ACCESS_WIFI_STATE
                  FOREGROUND_SERVICE FOREGROUND_SERVICE_MICROPHONE FOREGROUND_SERVICE_SPECIAL_USE
                  FOREGROUND_SERVICE_DATA_SYNC REQUEST_IGNORE_BATTERY_OPTIMIZATIONS INTERNET ACCESS_NETWORK_STATE)
      qt_add_android_permission(radiossh NAME android.permission.${_perm})
    endforeach()
  else()
    message(WARNING "This Qt has no qt_add_android_permission(); add RECORD_AUDIO, INTERNET and the foreground service permissions to the manifest by hand.")
  endif()
endif()

# ---- install ------------------------------------------------------------------------
include(GNUInstallDirs)
if(NOT ANDROID)
  install(TARGETS radiossh RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} BUNDLE DESTINATION .)
  if(RADIOSSH_BUILD_SERVER)
    install(TARGETS radiossh-server RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  endif()
endif()

if(UNIX AND NOT APPLE AND NOT ANDROID)
  install(FILES README.md LICENSE.txt CHANGELOG.md docs/PROTOCOL.md
          DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/radiossh)
  set(BINDIR ${CMAKE_INSTALL_FULL_BINDIR})
  configure_file(packaging/desktop/radiossh.desktop.in ${CMAKE_BINARY_DIR}/radiossh.desktop @ONLY)
  install(FILES ${CMAKE_BINARY_DIR}/radiossh.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(DIRECTORY packaging/icons/hicolor DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)
  string(TIMESTAMP RADIOSSH_RELEASE_DATE "%Y-%m-%d" UTC)
  configure_file(packaging/appstream/io.github.radiossh.RadioSSH.metainfo.xml.in
                 ${CMAKE_BINARY_DIR}/io.github.radiossh.RadioSSH.metainfo.xml @ONLY)
  install(FILES ${CMAKE_BINARY_DIR}/io.github.radiossh.RadioSSH.metainfo.xml
          DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
  configure_file(packaging/systemd/radiossh-server.service.in ${CMAKE_BINARY_DIR}/radiossh-server.service @ONLY)
  install(FILES ${CMAKE_BINARY_DIR}/radiossh-server.service DESTINATION lib/systemd/system)
  find_program(GZIP gzip)
  if(GZIP)
    foreach(_man radiossh.1 radiossh-server.1)
      add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/${_man}.gz
        COMMAND ${GZIP} -9 -n -c ${CMAKE_SOURCE_DIR}/packaging/man/${_man} > ${CMAKE_BINARY_DIR}/${_man}.gz
        DEPENDS ${CMAKE_SOURCE_DIR}/packaging/man/${_man} VERBATIM)
      list(APPEND _man_gz ${CMAKE_BINARY_DIR}/${_man}.gz)
    endforeach()
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/changelog.gz
      COMMAND ${GZIP} -9 -n -c ${CMAKE_SOURCE_DIR}/packaging/deb/changelog > ${CMAKE_BINARY_DIR}/changelog.gz
      DEPENDS ${CMAKE_SOURCE_DIR}/packaging/deb/changelog VERBATIM)
    add_custom_target(compressed_docs ALL DEPENDS ${_man_gz} ${CMAKE_BINARY_DIR}/changelog.gz)
    install(FILES ${_man_gz} DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
    install(FILES ${CMAKE_BINARY_DIR}/changelog.gz DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/radiossh)
  endif()
  install(FILES packaging/deb/copyright DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/radiossh)
  install(FILES packaging/udev/99-radiossh-cm108.rules DESTINATION lib/udev/rules.d)

  # ---- Debian package ------------------------------------------------------------
  # dpkg-shlibdeps derives the dependencies from the libraries linked; the
  # QML modules are loaded at run time and linked by nothing, so they are
  # listed here.
  set(CPACK_PACKAGE_NAME "radiossh")
  set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
  set(CPACK_PACKAGE_CONTACT "RadioSSH Community <noreply@radiossh.invalid>")
  set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Remote shell over AX.25 packet radio with a built-in modem")
  set(CPACK_PACKAGE_DESCRIPTION
"Client and server for a remote shell between amateur radio stations over\n\
 AX.25 connected mode.  The modem is Dire Wolf, compiled into the program:\n\
 a sound card and a PTT line are all the hardware needed.  The default mode\n\
 is a clear-text shell with signature or challenge-response authentication,\n\
 as amateur radio rules require; a real SSH session can be carried instead\n\
 where encryption is allowed.  Includes radiossh-server, a headless server\n\
 run by systemd.")
  set(CPACK_STRIP_FILES ON)
  set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
  set(CPACK_GENERATOR "DEB")
  set(CPACK_DEBIAN_PACKAGE_SECTION "hamradio")
  set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
  set(CPACK_DEBIAN_PACKAGE_DEPENDS
      "qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, qml6-module-qtquick-templates, qml6-module-qtquick-window, qml6-module-qtqml-workerscript, qml6-module-qtquick-dialogs")
  set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "pipewire-alsa | pulseaudio-utils")
  set(CPACK_DEBIAN_PACKAGE_SUGGESTS "openssh-server")
  set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
      "${CMAKE_SOURCE_DIR}/packaging/deb/postinst;${CMAKE_SOURCE_DIR}/packaging/deb/postrm;${CMAKE_SOURCE_DIR}/packaging/deb/prerm")
  set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
  set(CPACK_DEBIAN_COMPRESSION_TYPE "xz")
  include(CPack)
endif()
