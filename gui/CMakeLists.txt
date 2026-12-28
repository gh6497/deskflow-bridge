find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Network LinguistTools)
qt_standard_project_setup()

add_library(otg_gui_support STATIC
  device_info.cpp device_info.h
  process_utils.cpp process_utils.h
  phone_clipboard.cpp phone_clipboard.h
  phone_screenshot.cpp phone_screenshot.h
  session.cpp session.h
  deskflow_server.cpp deskflow_server.h
  connection_manager.cpp connection_manager.h
  companion_app.cpp companion_app.h
  companion_status_sync.cpp companion_status_sync.h
  companion_transfer.cpp companion_transfer.h
  file_drop_widget.cpp file_drop_widget.h
  wireless_adb_dialog.cpp wireless_adb_dialog.h
  transfer_dialog.cpp transfer_dialog.h
  usb_auto_connect.cpp usb_auto_connect.h
  tls_certificate.cpp tls_certificate.h
  i18n.cpp i18n.h
  system_theme.cpp system_theme.h
  ../src/android_compat.c ../src/android_compat.h
)
target_include_directories(otg_gui_support PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(otg_gui_support PUBLIC "${PROJECT_BINARY_DIR}/generated")
target_include_directories(otg_gui_support PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(otg_gui_support PUBLIC Qt6::Network Qt6::Widgets)
if(MSVC AND VCPKG_TARGET_TRIPLET MATCHES "-windows-static$")
  # The bridge uses /MT with static libusb, while Qt uses /MD. Link the GUI
  # against a static OpenSSL built with /MD rather than mixing both CRTs.
  set(gui_openssl_root "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}-md")
  find_library(OTG_GUI_CRYPTO_RELEASE NAMES libcrypto PATHS "${gui_openssl_root}/lib" NO_DEFAULT_PATH)
  find_library(OTG_GUI_CRYPTO_DEBUG NAMES libcrypto PATHS "${gui_openssl_root}/debug/lib" NO_DEFAULT_PATH)
  if(NOT OTG_GUI_CRYPTO_RELEASE OR NOT OTG_GUI_CRYPTO_DEBUG)
    message(FATAL_ERROR "GUI certificate generation requires: vcpkg install openssl:${VCPKG_TARGET_TRIPLET}-md")
  endif()
  target_include_directories(otg_gui_support PUBLIC "${gui_openssl_root}/include")
  target_link_libraries(otg_gui_support PUBLIC
    optimized "${OTG_GUI_CRYPTO_RELEASE}" debug "${OTG_GUI_CRYPTO_DEBUG}" crypt32 ws2_32)
else()
  target_link_libraries(otg_gui_support PUBLIC OpenSSL::Crypto)
endif()
if(BUILD_BLE)
  target_compile_definitions(otg_gui_support PUBLIC OTG_GUI_HAVE_BLE=1)
endif()
if(BUILD_BLE_WIN)
  target_compile_definitions(otg_gui_support PUBLIC OTG_GUI_HAVE_BLE_WIN=1)
  target_sources(otg_gui_support PRIVATE ../platform/windows/ble_win_profile.cpp)
  target_include_directories(otg_gui_support PUBLIC "${PROJECT_SOURCE_DIR}/platform/windows")
  target_link_libraries(otg_gui_support PRIVATE cfgmgr32)
endif()
if(BUILD_UHID)
  target_compile_definitions(otg_gui_support PUBLIC OTG_GUI_HAVE_UHID=1)
endif()
# Keep all display text in the two catalogs; code references stable IDs only.
# Catalogs are maintained explicitly, not regenerated from source literals.
qt_add_lrelease(otg_gui_support
  TS_FILES translations/deskflow_bridge_en.xml translations/deskflow_bridge_zh_CN.xml
  OPTIONS -idbased -nounfinished
  QM_FILES_OUTPUT_VARIABLE otg_qm_files
)
qt_add_resources(otg_gui_support otg_translations
  PREFIX /i18n
  BASE "${CMAKE_CURRENT_BINARY_DIR}"
  FILES ${otg_qm_files}
)

qt_add_executable(deskflow-bridge-gui WIN32 MACOSX_BUNDLE
  main.cpp main_window.cpp main_window.h
)
target_link_libraries(deskflow-bridge-gui PRIVATE otg_gui_support Qt6::Widgets)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # Platform themes are not imported by default. Deploy plugins from this Qt
  # installation (never from an unrelated system Qt), but let Qt/the desktop
  # select the theme at runtime. Missing optional plugins retain Qt's fallback.
  foreach(theme_plugin QGtk3ThemePlugin QXdgDesktopPortalThemePlugin)
    if(TARGET Qt6::${theme_plugin})
      qt_import_plugins(deskflow-bridge-gui INCLUDE Qt6::${theme_plugin})
    endif()
  endforeach()
endif()
set_target_properties(deskflow-bridge-gui PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
  MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.gh6497.deskflow-bridge"
  MACOSX_BUNDLE_BUNDLE_NAME "Deskflow Bridge"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
  MACOSX_BUNDLE_BUNDLE_VERSION "${OTG_BUILD_VERSION}"
)
add_dependencies(deskflow-bridge-gui deskflow-bridge)
qt_add_resources(deskflow-bridge-gui otg_app_icon
  PREFIX /icons
  BASE "${PROJECT_SOURCE_DIR}/packaging"
  FILES "${PROJECT_SOURCE_DIR}/packaging/deskflow-bridge.svg"
)
if(MSVC)
  target_compile_options(otg_gui_support PRIVATE /utf-8)
  target_compile_options(deskflow-bridge-gui PRIVATE /utf-8)
  set_property(TARGET otg_gui_support deskflow-bridge-gui PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()
if(APPLE)
  add_custom_command(TARGET deskflow-bridge-gui POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:deskflow-bridge>"
      "$<TARGET_FILE_DIR:deskflow-bridge-gui>/deskflow-bridge")
  set(OTG_GUI_RUNTIME_DIR "deskflow-bridge-gui.app/Contents/MacOS")
  install(PROGRAMS "$<TARGET_FILE:deskflow-bridge>" DESTINATION "${OTG_GUI_RUNTIME_DIR}")
else()
  set(OTG_GUI_RUNTIME_DIR bin)
endif()

install(TARGETS deskflow-bridge-gui BUNDLE DESTINATION . RUNTIME DESTINATION bin)
# A build-tree GUI must find the same matching runtime pair as an installed
# GUI. Keep the copy target incremental-build safe when only the server changes.
if(APPLE)
  set(OTG_GUI_BUILD_DATA_DIR "$<TARGET_FILE_DIR:deskflow-bridge-gui>/../Resources/deskflow-bridge")
else()
  set(OTG_GUI_BUILD_DATA_DIR "$<TARGET_FILE_DIR:deskflow-bridge-gui>/share/deskflow-bridge")
endif()
if(BUILD_AUDIO OR BUILD_CLIPBOARD OR BUILD_UHID)
  target_compile_definitions(otg_gui_support PUBLIC OTG_GUI_HAVE_SCRCPY=1)
  add_custom_target(otg_gui_scrcpy_runtime ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${OTG_GUI_BUILD_DATA_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SCRCPY_SERVER}"
      "${OTG_GUI_BUILD_DATA_DIR}/scrcpy-server"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_BINARY_DIR}/SCRCPY_VERSION.txt"
      "${OTG_GUI_BUILD_DATA_DIR}/SCRCPY_VERSION.txt"
    DEPENDS deskflow-bridge-gui "${SCRCPY_SERVER}" "${PROJECT_BINARY_DIR}/SCRCPY_VERSION.txt"
    VERBATIM)
endif()
# Supply an explicitly signed APK; desktop builds never require an Android SDK
# or silently ship an unsigned release/debug APK from a developer's build tree.
set(COMPANION_APK "" CACHE FILEPATH "Signed Android companion APK to bundle with the GUI")
if(COMPANION_APK)
  get_filename_component(companion_apk "${COMPANION_APK}" ABSOLUTE BASE_DIR "${PROJECT_SOURCE_DIR}")
  if(NOT EXISTS "${companion_apk}" OR IS_DIRECTORY "${companion_apk}" OR NOT companion_apk MATCHES "\\.[aA][pP][kK]$")
    message(FATAL_ERROR "COMPANION_APK must point to a signed .apk file")
  endif()
  add_custom_target(otg_companion_apk ALL
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${companion_apk}"
      "$<TARGET_FILE_DIR:deskflow-bridge-gui>/deskflow-bridge-companion.apk"
    DEPENDS deskflow-bridge-gui "${companion_apk}"
    VERBATIM)
  install(FILES "${companion_apk}" DESTINATION "${OTG_GUI_RUNTIME_DIR}" RENAME deskflow-bridge-companion.apk)
endif()
if(APPLE)
  set(gui_deploy_path "$<TARGET_FILE_NAME:deskflow-bridge-gui>.app")
  set(bridge_deploy_path "${OTG_GUI_RUNTIME_DIR}/$<TARGET_FILE_NAME:deskflow-bridge>")
elseif(UNIX)
  # Inspect the build binary with its Qt RPATH. An installed binary can resolve
  # a different system Qt before the bundled libraries have been copied.
  set(gui_deploy_path "$<TARGET_FILE:deskflow-bridge-gui>")
  set(bridge_deploy_path "$<TARGET_FILE:deskflow-bridge>")
else()
  set(gui_deploy_path "bin/$<TARGET_FILE_NAME:deskflow-bridge-gui>")
  set(bridge_deploy_path "bin/$<TARGET_FILE_NAME:deskflow-bridge>")
endif()
qt_generate_deploy_script(TARGET deskflow-bridge-gui OUTPUT_SCRIPT deploy_script
  CONTENT "
qt_deploy_runtime_dependencies(
  EXECUTABLE \"${gui_deploy_path}\"
  ADDITIONAL_EXECUTABLES \"${bridge_deploy_path}\"
  GENERATE_QT_CONF
  NO_TRANSLATIONS
)")
install(SCRIPT ${deploy_script})

if(WIN32 AND QT6_IS_SHARED_LIBS_BUILD)
  # Run the same Qt deployment for the build-tree GUI and its bridge executable.
  qt_generate_deploy_script(TARGET deskflow-bridge-gui OUTPUT_SCRIPT build_deploy_script
    CONTENT "
set(QT_DEPLOY_PREFIX \"$<TARGET_FILE_DIR:deskflow-bridge-gui>\")
set(QT_DEPLOY_BIN_DIR \".\")
set(QT_DEPLOY_LIB_DIR \".\")
qt_deploy_runtime_dependencies(
  EXECUTABLE \"$<TARGET_FILE:deskflow-bridge-gui>\"
  ADDITIONAL_EXECUTABLES \"$<TARGET_FILE:deskflow-bridge>\"
  GENERATE_QT_CONF
  NO_TRANSLATIONS
)")
  add_custom_command(TARGET deskflow-bridge-gui POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -P "${build_deploy_script}"
    VERBATIM)
endif()

set(ADB_BUNDLE_DIR "" CACHE PATH "Extracted Android platform-tools directory to include in packages")
if(ADB_BUNDLE_DIR)
  if(NOT EXISTS "${ADB_BUNDLE_DIR}/adb${CMAKE_EXECUTABLE_SUFFIX}")
    message(FATAL_ERROR "ADB_BUNDLE_DIR must contain adb${CMAKE_EXECUTABLE_SUFFIX}")
  endif()
  add_custom_target(otg_gui_adb_runtime ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${ADB_BUNDLE_DIR}"
      "$<TARGET_FILE_DIR:deskflow-bridge-gui>/platform-tools"
    DEPENDS deskflow-bridge-gui
    VERBATIM)
  install(DIRECTORY "${ADB_BUNDLE_DIR}/" DESTINATION "${OTG_GUI_RUNTIME_DIR}/platform-tools"
    USE_SOURCE_PERMISSIONS)
endif()
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/README.md"
  "${PROJECT_SOURCE_DIR}/THIRD_PARTY.md"
  DESTINATION share/deskflow-bridge)

if(BUILD_TESTING)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  find_package(Threads REQUIRED)
  qt_add_executable(test_peer ../tests/test_peer.cpp)
  target_link_libraries(test_peer PRIVATE Qt6::Network Threads::Threads)
  qt_add_executable(test_gui ../tests/test_gui.cpp)
  qt_add_executable(test_companion_status ../tests/test_companion_status.cpp)
  qt_add_executable(test_transfer_peer ../tests/test_transfer_peer.cpp)
  target_link_libraries(test_transfer_peer PRIVATE Qt6::Core)
  qt_add_executable(test_companion_transfer ../tests/test_companion_transfer.cpp)
  target_link_libraries(test_companion_transfer PRIVATE otg_gui_support Qt6::Test)
  add_dependencies(test_companion_transfer test_transfer_peer)
  target_link_libraries(test_companion_status PRIVATE otg_gui_support Qt6::Test)
  add_dependencies(test_companion_status test_peer)
  qt_add_executable(test_usb_auto_connect ../tests/test_usb_auto_connect.cpp)
  target_link_libraries(test_usb_auto_connect PRIVATE otg_gui_support Qt6::Test)
  add_dependencies(test_usb_auto_connect test_peer)
  target_link_libraries(test_gui PRIVATE otg_gui_support Qt6::Test)
  qt_add_resources(test_gui i18n_test_inputs
    PREFIX /i18n-test
    BASE "${PROJECT_SOURCE_DIR}"
    FILES translations/deskflow_bridge_en.xml translations/deskflow_bridge_zh_CN.xml
  )
  # Copy reference inputs as text: adding .cpp directly to a resource would mark
  # those shared sources HEADER_FILE_ONLY and remove them from other targets.
  set(i18n_test_sources)
  foreach(name main_window.cpp session.cpp process_utils.cpp deskflow_server.cpp connection_manager.cpp companion_app.cpp companion_transfer.cpp wireless_adb_dialog.cpp transfer_dialog.cpp phone_clipboard.cpp phone_screenshot.cpp)
    set(input "${CMAKE_CURRENT_BINARY_DIR}/i18n-test/${name}.txt")
    configure_file("${name}" "${input}" COPYONLY)
    list(APPEND i18n_test_sources "${input}")
  endforeach()
  qt_add_resources(test_gui i18n_test_sources
    PREFIX /i18n-test/gui
    BASE "${CMAKE_CURRENT_BINARY_DIR}/i18n-test"
    FILES ${i18n_test_sources}
  )
  qt_add_executable(test_window ../tests/test_window.cpp main_window.cpp main_window.h)
  if(BUILD_AUDIO OR BUILD_CLIPBOARD OR BUILD_UHID)
    # Multi-config and app-bundle layouts need the runtime pair next to the
    # window fixture too, so it can exercise the real GUI session start path.
    set(test_window_data "$<TARGET_FILE_DIR:test_window>/share/deskflow-bridge")
    add_custom_command(TARGET test_window POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "${test_window_data}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SCRCPY_SERVER}" "${test_window_data}/scrcpy-server"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_BINARY_DIR}/SCRCPY_VERSION.txt" "${test_window_data}"
      VERBATIM)
  endif()
  qt_add_resources(test_window otg_app_icon
    PREFIX /icons
    BASE "${PROJECT_SOURCE_DIR}/packaging"
    FILES "${PROJECT_SOURCE_DIR}/packaging/deskflow-bridge.svg"
  )
  target_link_libraries(test_window PRIVATE otg_gui_support Qt6::Widgets Qt6::Test)
  add_dependencies(test_gui test_peer)
  if(BUILD_BLE_WIN)
    qt_add_executable(test_ble_win_multi ../tests/test_ble_win_multi.cpp ../src/bridge.c ../src/relative_pointer.c ../src/keymap.c)
    target_include_directories(test_ble_win_multi PRIVATE ../src ../platform/windows ${LIBUSB_INCLUDE_DIR})
    target_compile_features(test_ble_win_multi PRIVATE cxx_std_20)
    target_compile_definitions(test_ble_win_multi PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(test_ble_win_multi PRIVATE /utf-8)
    target_link_libraries(test_ble_win_multi PRIVATE Qt6::Core Qt6::Test windowsapp advapi32)
    add_test(NAME ble_win_multi COMMAND test_ble_win_multi)
    set_tests_properties(ble_win_multi PROPERTIES TIMEOUT 45 ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
    add_dependencies(test_gui test_ble_win_control_peer)
    target_compile_definitions(test_gui PRIVATE
      OTG_TEST_NATIVE_BLE_PEER="$<TARGET_FILE:test_ble_win_control_peer>")
  endif()
  add_dependencies(test_window test_peer test_transfer_peer)
  if(MSVC)
    target_compile_options(test_gui PRIVATE /utf-8)
    target_compile_options(test_window PRIVATE /utf-8)
    target_compile_options(test_transfer_peer PRIVATE /utf-8)
    target_compile_options(test_companion_transfer PRIVATE /utf-8)
    set_property(TARGET test_gui test_window test_peer test_usb_auto_connect test_companion_status test_transfer_peer test_companion_transfer PROPERTY
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
  endif()
  add_test(NAME gui_logic COMMAND test_gui)
  add_test(NAME companion_status COMMAND test_companion_status)
  add_test(NAME companion_transfer COMMAND test_companion_transfer)
  set_tests_properties(companion_transfer PROPERTIES TIMEOUT 60)
  add_test(NAME usb_auto_connect COMMAND test_usb_auto_connect)
  add_test(NAME gui_window COMMAND test_window)
  add_test(NAME gui_version COMMAND deskflow-bridge-gui --version)
  if(WIN32 AND QT6_IS_SHARED_LIBS_BUILD)
    set(gui_qt_files qt.conf "$<TARGET_FILE_NAME:Qt6::Core>" "$<TARGET_FILE_NAME:Qt6::Gui>"
      "$<TARGET_FILE_NAME:Qt6::Widgets>" "$<TARGET_FILE_NAME:Qt6::Network>")
    if(TARGET Qt6::QWindowsIntegrationPlugin)
      list(APPEND gui_qt_files "plugins/platforms/$<TARGET_FILE_NAME:Qt6::QWindowsIntegrationPlugin>")
    endif()
  endif()
  add_test(NAME gui_runtime_files COMMAND "${CMAKE_COMMAND}"
    "-DDATA_DIR=${OTG_GUI_BUILD_DATA_DIR}"
    "-DGUI_DIR=$<TARGET_FILE_DIR:deskflow-bridge-gui>"
    "-DHAVE_SCRCPY=$<OR:$<BOOL:${BUILD_AUDIO}>,$<BOOL:${BUILD_CLIPBOARD}>,$<BOOL:${BUILD_UHID}>>"
    "-DSERVER=${SCRCPY_SERVER}" "-DVERSION=${SCRCPY_VERSION}"
    "-DADB_DIR=${ADB_BUNDLE_DIR}" "-DEXE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
    "-DCOMPANION_APK=${companion_apk}" "-DQT_RUNTIME_FILES=${gui_qt_files}"
    -P "${PROJECT_SOURCE_DIR}/tests/test_gui_runtime.cmake")
  set_tests_properties(gui_version PROPERTIES
    PASS_REGULAR_EXPRESSION "deskflow-bridge-gui ${PROJECT_VERSION}")
  # QtTest otherwise sends plain-text diagnostics to the Windows debugger when
  # there is no console, leaving CTest/CI with an empty failure report.
  set_tests_properties(gui_logic companion_status companion_transfer usb_auto_connect gui_window PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
endif()
