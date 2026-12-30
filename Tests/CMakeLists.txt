cmake_minimum_required(VERSION 3.16)
project(aerial_lock_tests LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(AERIAL_LOCK_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/.." CACHE PATH
    "aerial-lock source tree used by the test fixtures")
get_filename_component(AERIAL_LOCK_SOURCE "${AERIAL_LOCK_SOURCE}" ABSOLUTE)
set(PAM_MAX_RESP_SIZE "" CACHE STRING "Override the application PAM response buffer bound")
if(NOT "${PAM_MAX_RESP_SIZE}" STREQUAL "")
    if(NOT "${PAM_MAX_RESP_SIZE}" MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "PAM_MAX_RESP_SIZE must be a positive decimal integer without leading zeroes")
    endif()
    # auth-limits.h checks the actual target's integer representability.
    add_compile_definitions(AERIAL_AUTH_MAX_RESP_SIZE_OVERRIDE=${PAM_MAX_RESP_SIZE})
endif()
option(AERIAL_BUILD_SETTINGS "Build and test the Qt 6.12 settings application" ON)
if(AERIAL_BUILD_SETTINGS)
    set(aerial_settings_mode 1)
else()
    set(aerial_settings_mode 0)
endif()
find_package(Qt6 REQUIRED COMPONENTS Core Gui Qml Quick Test DBus Network Concurrent)
enable_testing()
add_subdirectory("${AERIAL_LOCK_SOURCE}/common/client" "${CMAKE_CURRENT_BINARY_DIR}/client")
if(AERIAL_BUILD_SETTINGS)
    set(AERIAL_INTERACTIVE_UNIT_TESTS ON)
    add_subdirectory("${AERIAL_LOCK_SOURCE}/settings" "${CMAKE_CURRENT_BINARY_DIR}/settings")
endif()

add_executable(native-input-probe native-input-probe.cpp)
target_link_libraries(native-input-probe PRIVATE
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test)

add_executable(auth-response-bytes auth-response-bytes.cpp)
set_target_properties(auth-response-bytes PROPERTIES AUTOMOC ON)
target_compile_definitions(auth-response-bytes PRIVATE AERIAL_TEST_BYTES_SOURCE="${AERIAL_LOCK_SOURCE}/Modules/Lock/AuthResponseBytes.js")
target_link_libraries(auth-response-bytes PRIVATE Qt6::Core Qt6::Qml Qt6::Test)
add_test(NAME auth-response-bytes COMMAND auth-response-bytes)
if(AERIAL_BUILD_SETTINGS)
    add_executable(auth-response-bytes-resource auth-response-bytes.cpp)
    set_target_properties(auth-response-bytes-resource PROPERTIES AUTOMOC ON)
    target_compile_definitions(auth-response-bytes-resource PRIVATE AERIAL_TEST_BYTES_SOURCE=":/Modules/Lock/AuthResponseBytes.js")
    target_link_libraries(auth-response-bytes-resource PRIVATE aerial-settings-resources Qt6::Core Qt6::Qml Qt6::Test)
    add_test(NAME auth-response-bytes-resource COMMAND auth-response-bytes-resource)
endif()
add_executable(auth-limits-metadata "${AERIAL_LOCK_SOURCE}/gen-pam-limits.c")
add_executable(auth-helper-test "${AERIAL_LOCK_SOURCE}/native/aerial-lock-auth.c")
target_link_libraries(auth-helper-test PRIVATE pam)
add_executable(output-power-test output-power-test.cpp
    "${AERIAL_LOCK_SOURCE}/native/output-power.cpp" "${AERIAL_LOCK_SOURCE}/native/output-power.h")
set_target_properties(output-power-test PROPERTIES AUTOMOC ON)
target_link_libraries(output-power-test PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME output-power COMMAND output-power-test)
add_executable(display-sleep-probe display-sleep-probe.cpp
    "${AERIAL_LOCK_SOURCE}/native/display-sleep.cpp" "${AERIAL_LOCK_SOURCE}/native/display-sleep.h")
set_target_properties(display-sleep-probe PROPERTIES AUTOMOC ON)
target_link_libraries(display-sleep-probe PRIVATE Qt6::Network Qt6::Test)
add_test(NAME display-sleep COMMAND display-sleep-probe)
add_executable(system-monitor-sleep-test system-monitor-sleep-test.cpp
    "${AERIAL_LOCK_SOURCE}/common/system-monitor-sleep.cpp" "${AERIAL_LOCK_SOURCE}/common/idle-tool-config.cpp")
set_target_properties(system-monitor-sleep-test PROPERTIES AUTOMOC ON)
target_link_libraries(system-monitor-sleep-test PRIVATE Qt6::Core Qt6::Test)
add_test(NAME system-monitor-sleep COMMAND system-monitor-sleep-test)
add_executable(system-monitor-sleep-reader-test system-monitor-sleep-reader-test.cpp
    "${AERIAL_LOCK_SOURCE}/native/system-monitor-sleep-reader.cpp"
    "${AERIAL_LOCK_SOURCE}/native/system-monitor-sleep-reader.h"
    "${AERIAL_LOCK_SOURCE}/common/system-monitor-sleep.cpp" "${AERIAL_LOCK_SOURCE}/common/idle-tool-config.cpp")
set_target_properties(system-monitor-sleep-reader-test PROPERTIES AUTOMOC ON)
target_link_libraries(system-monitor-sleep-reader-test PRIVATE Qt6::Core Qt6::Test)
add_test(NAME system-monitor-sleep-reader COMMAND system-monitor-sleep-reader-test)
add_executable(still-image-test still-image-test.cpp "${AERIAL_LOCK_SOURCE}/common/still-image.cpp"
    "${AERIAL_LOCK_SOURCE}/common/still-image-resolver.cpp" "${AERIAL_LOCK_SOURCE}/common/still-image-resolver.h")
set_target_properties(still-image-test PROPERTIES AUTOMOC ON)
target_link_libraries(still-image-test PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME wallpaper COMMAND still-image-test)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/local-config.moc"
    COMMAND Qt6::moc "${AERIAL_LOCK_SOURCE}/native/local-config.h" -o "${CMAKE_CURRENT_BINARY_DIR}/local-config.moc"
    DEPENDS "${AERIAL_LOCK_SOURCE}/native/local-config.h")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/config-repository.moc"
    COMMAND Qt6::moc "${AERIAL_LOCK_SOURCE}/companion/config-repository.h" -o "${CMAKE_CURRENT_BINARY_DIR}/config-repository.moc"
    DEPENDS "${AERIAL_LOCK_SOURCE}/companion/config-repository.h")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/companion-config-probe.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/companion-config-probe.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/companion-config-probe.moc"
    DEPENDS companion-config-probe.cpp)
add_executable(companion-config-probe companion-config-probe.cpp
    "${AERIAL_LOCK_SOURCE}/common/config-document.cpp" "${AERIAL_LOCK_SOURCE}/native/local-config.cpp"
    "${AERIAL_LOCK_SOURCE}/companion/config-repository.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/local-config.moc" "${CMAKE_CURRENT_BINARY_DIR}/config-repository.moc"
    "${CMAKE_CURRENT_BINARY_DIR}/companion-config-probe.moc")
target_include_directories(companion-config-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(companion-config-probe PRIVATE Qt6::Core Qt6::Qml Qt6::Test)
add_test(NAME companion-config COMMAND companion-config-probe "${AERIAL_LOCK_SOURCE}")
find_program(QDBUSXML2CPP qdbusxml2cpp PATHS /usr/lib/qt6/bin REQUIRED)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/companion-api-probe.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/companion-api-probe.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/companion-api-probe.moc"
    DEPENDS companion-api-probe.cpp)
add_executable(companion-api-probe companion-api-probe.cpp "${CMAKE_CURRENT_BINARY_DIR}/companion-api-probe.moc")
target_include_directories(companion-api-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${AERIAL_LOCK_SOURCE}")
target_link_libraries(companion-api-probe PRIVATE aerial-client Qt6::Test)
add_test(NAME companion-api COMMAND dbus-run-session -- "$<TARGET_FILE:companion-api-probe>"
    "${AERIAL_LOCK_SOURCE}/companion/aerial" "${AERIAL_LOCK_SOURCE}")
foreach(stem IN ITEMS companion-client companion-hint-probe)
    if(stem STREQUAL "companion-client")
        set(input "${AERIAL_LOCK_SOURCE}/native/companion-client.h")
    else()
        set(input "${CMAKE_CURRENT_SOURCE_DIR}/companion-hint-probe.cpp")
    endif()
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${stem}.moc"
        COMMAND Qt6::moc "${input}" -o "${CMAKE_CURRENT_BINARY_DIR}/${stem}.moc" DEPENDS "${input}")
endforeach()
add_executable(companion-hint-probe companion-hint-probe.cpp "${AERIAL_LOCK_SOURCE}/native/companion-client.cpp"
    "${AERIAL_LOCK_SOURCE}/common/config-document.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/companion-client.moc" "${CMAKE_CURRENT_BINARY_DIR}/companion-hint-probe.moc")
target_include_directories(companion-hint-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
find_package(PkgConfig REQUIRED)
pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET dbus-1)
target_link_libraries(companion-hint-probe PRIVATE Qt6::Core Qt6::DBus Qt6::Test PkgConfig::DBUS)
add_test(NAME companion-hint COMMAND dbus-run-session -- "$<TARGET_FILE:companion-hint-probe>")
add_executable(auth-client-probe auth-client-probe.c "${AERIAL_LOCK_SOURCE}/native/auth-client.c")
set_property(TARGET auth-client-probe PROPERTY C_STANDARD 11)
target_link_options(auth-client-probe PRIVATE "-Wl,--wrap=send")
add_test(NAME auth-client COMMAND auth-client-probe "${CMAKE_CURRENT_SOURCE_DIR}/auth-fake-helper.py")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/power-actions.moc"
    COMMAND Qt6::moc "${AERIAL_LOCK_SOURCE}/native/power-actions.h" -o "${CMAKE_CURRENT_BINARY_DIR}/power-actions.moc"
    DEPENDS "${AERIAL_LOCK_SOURCE}/native/power-actions.h")
add_executable(power-actions-probe power-actions-probe.cpp "${AERIAL_LOCK_SOURCE}/native/power-actions.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/power-actions.moc")
target_include_directories(power-actions-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(power-actions-probe PRIVATE Qt6::Core Qt6::DBus Qt6::Test)
add_executable(power-actions-bus-fixture power-actions-bus-fixture.cpp)
target_link_libraries(power-actions-bus-fixture PRIVATE Qt6::Core Qt6::DBus)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/power-actions-controller.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/power-actions-controller.cpp"
        -o "${CMAKE_CURRENT_BINARY_DIR}/power-actions-controller.moc"
    DEPENDS power-actions-controller.cpp)
add_library(power-actions-controller MODULE power-actions-controller.cpp
    "${AERIAL_LOCK_SOURCE}/native/power-actions.cpp" "${CMAKE_CURRENT_BINARY_DIR}/power-actions.moc"
    "${CMAKE_CURRENT_BINARY_DIR}/power-actions-controller.moc")
set_target_properties(power-actions-controller PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/power-test/AerialLock/PowerTest")
target_include_directories(power-actions-controller PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(power-actions-controller PRIVATE Qt6::Qml Qt6::DBus)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/power-test/AerialLock/PowerTest")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/power-test/AerialLock/PowerTest/qmldir"
    "module AerialLock.PowerTest\nplugin power-actions-controller\n")
add_library(auth-pam-fixture MODULE auth-pam-fixture.c)
add_library(auth-timezone-hammer SHARED auth-timezone-hammer.c)
target_link_libraries(auth-timezone-hammer PRIVATE pthread)
target_link_libraries(auth-pam-fixture PRIVATE pam)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/auth-context.moc"
    COMMAND Qt6::moc "${AERIAL_LOCK_SOURCE}/native/auth-context.h" -o "${CMAKE_CURRENT_BINARY_DIR}/auth-context.moc"
    DEPENDS "${AERIAL_LOCK_SOURCE}/native/auth-context.h")
add_executable(auth-context-probe auth-context-probe.cpp "${AERIAL_LOCK_SOURCE}/native/auth-context.cpp"
    "${AERIAL_LOCK_SOURCE}/native/auth-client.c"
    "${CMAKE_CURRENT_BINARY_DIR}/auth-context.moc")
target_include_directories(auth-context-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(auth-context-probe PRIVATE Qt6::Core Qt6::Test)
add_test(NAME auth-context COMMAND auth-context-probe "${CMAKE_CURRENT_SOURCE_DIR}/auth-fake-helper.py")
add_test(NAME native-input-probe
    COMMAND native-input-probe "${AERIAL_LOCK_SOURCE}/Tests/auth-input-fixture.qml")
add_test(NAME native-input-migration
    COMMAND native-input-probe --migration "${AERIAL_LOCK_SOURCE}/Tests/auth-input-fixture.qml")
add_test(NAME native-input-sink-panel
    COMMAND native-input-probe --sink-panel "${AERIAL_LOCK_SOURCE}/Tests/auth-input-fixture.qml")
add_executable(cross-window-authority cross-window-authority.cpp)
target_link_libraries(cross-window-authority PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test)
foreach(mode IN ITEMS natural empty-state same-window focus-out handoff same-writer-recovery)
    add_test(NAME native-authority-${mode}
        COMMAND cross-window-authority "${mode}" "${AERIAL_LOCK_SOURCE}/Tests/cross-window-authority.qml")
    list(APPEND checkout_import_tests native-authority-${mode})
endforeach()
# These probes supply the checkout's modules themselves. CI's own import path
# must not hide a probe that stopped doing so.
target_compile_definitions(native-input-probe PRIVATE AERIAL_TEST_SOURCE="${AERIAL_LOCK_SOURCE}")
target_compile_definitions(cross-window-authority PRIVATE AERIAL_TEST_SOURCE="${AERIAL_LOCK_SOURCE}")
set_tests_properties(native-input-probe native-input-migration native-input-sink-panel ${checkout_import_tests}
    PROPERTIES ENVIRONMENT_MODIFICATION "QML_IMPORT_PATH=unset:;QML2_IMPORT_PATH=unset:")
add_executable(surface-input-filter-probe surface-input-filter-probe.cpp)
target_link_libraries(surface-input-filter-probe PRIVATE Qt6::Core Qt6::Gui Qt6::Quick Qt6::Test)
add_test(NAME surface-input-filter COMMAND surface-input-filter-probe)
set_tests_properties(surface-input-filter PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(connection-loss-probe connection-loss-probe.cpp)
target_link_libraries(connection-loss-probe PRIVATE Qt6::Core pthread)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
if(AERIAL_BUILD_SETTINGS)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/settings-qt-version.txt" CONTENT "${Qt6Core_VERSION}\n")
set(settings_test_wrapper "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/run-settings-test.py"
    --qt-version "${Qt6Core_VERSION}" --)
add_test(NAME interactive-vendor COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-update-interactive.py")
add_test(NAME interactive-unit-inventory COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/test-interactive-inventory.py" "${CMAKE_CURRENT_BINARY_DIR}")
add_executable(settings-portal-settings-peer settings-portal-settings-peer.cpp)
target_link_libraries(settings-portal-settings-peer PRIVATE Qt6::Core Qt6::DBus)
add_test(NAME interactive-metadata COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/interactive-metadata.py"
    "${AERIAL_LOCK_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME interactive-lint COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-interactive-lint.py"
    "${AERIAL_LOCK_SOURCE}")
add_test(NAME interactive-packaging COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-settings-package.py")
add_executable(interactive-runtime-probe interactive-runtime-probe.cpp)
target_include_directories(interactive-runtime-probe PRIVATE "${AERIAL_LOCK_SOURCE}/settings")
get_target_property(interactive_definitions aerial-settings-core INTERFACE_COMPILE_DEFINITIONS)
target_compile_definitions(interactive-runtime-probe PRIVATE ${interactive_definitions})
target_link_libraries(interactive-runtime-probe PRIVATE Qt6::Quick Qt6::Test)
foreach(module IN ITEMS interactive_foundation interactive_controls interactive_components)
    qt_query_qml_module(${module} PLUGIN_TARGET plugin)
    add_dependencies(interactive-runtime-probe ${plugin})
endforeach()
add_test(NAME interactive-runtime COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-interactive-runtime.py"
    "${AERIAL_LOCK_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}" "$<TARGET_FILE:interactive-runtime-probe>")
set_tests_properties(interactive-runtime PROPERTIES RUN_SERIAL TRUE)
add_executable(settings-client-probe settings-client-probe.cpp)
set_target_properties(settings-client-probe PROPERTIES AUTOMOC ON)
target_link_libraries(settings-client-probe PRIVATE aerial-client Qt6::Test)
add_test(NAME settings-client COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-settings-client.py"
    "$<TARGET_FILE:settings-client-probe>" "${AERIAL_LOCK_SOURCE}/companion/aerial" "${AERIAL_LOCK_SOURCE}")
find_package(Qt6 REQUIRED COMPONENTS QuickTest)
foreach(probe IN ITEMS model quick pages desktop)
    add_executable(settings-${probe}-probe "${AERIAL_LOCK_SOURCE}/settings/tests/${probe}.cpp")
    set_target_properties(settings-${probe}-probe PROPERTIES AUTOMOC ON)
    target_link_libraries(settings-${probe}-probe PRIVATE aerial-settings-core Qt6::Test)
    target_compile_definitions(settings-${probe}-probe PRIVATE AERIAL_SETTINGS_TEST_SOURCE="${AERIAL_LOCK_SOURCE}")
endforeach()
target_link_libraries(settings-quick-probe PRIVATE Qt6::QuickTest aerial-settings-resources)
target_link_libraries(settings-desktop-probe PRIVATE aerial-settings-resources)
target_compile_definitions(settings-desktop-probe PRIVATE AERIAL_SETTINGS_LOCK_COMMAND="${AERIAL_SETTINGS_BINDIR}/aerial-lock")
# Relink the real settings entry point with offscreen input/desktop test seams.
# Neither seam is linked into the installed application.
add_executable(settings-close-app-probe "${AERIAL_LOCK_SOURCE}/settings/main.cpp" "${AERIAL_LOCK_SOURCE}/settings/tests/close-app.cpp")
set_target_properties(settings-close-app-probe PROPERTIES AUTOMOC ON CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_link_libraries(settings-close-app-probe PRIVATE aerial-settings-core aerial-settings-resources Qt6::Test)
target_compile_definitions(settings-close-app-probe PRIVATE AERIAL_COMPANION_DATADIR="${AERIAL_LOCK_SOURCE}")
add_dependencies(settings-desktop-probe settings-client-probe settings-close-app-probe)
add_executable(settings-visual-probe "${AERIAL_LOCK_SOURCE}/settings/tests/visual.cpp")
target_link_libraries(settings-visual-probe PRIVATE aerial-settings-core aerial-settings-resources Qt6::Test Qt6::QuickTest)
target_compile_definitions(settings-visual-probe PRIVATE AERIAL_SETTINGS_TEST_SOURCE="${AERIAL_LOCK_SOURCE}")
add_test(NAME settings-model COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-model-probe>")
add_executable(settings-color-session-probe "${AERIAL_LOCK_SOURCE}/settings/tests/color-session.cpp")
set_target_properties(settings-color-session-probe PROPERTIES AUTOMOC ON)
target_link_libraries(settings-color-session-probe PRIVATE aerial-settings-core Qt6::Test)
add_test(NAME settings-color-session COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-color-session-probe>")
add_executable(settings-user-theme-probe "${AERIAL_LOCK_SOURCE}/settings/tests/user-theme.cpp")
set_target_properties(settings-user-theme-probe PROPERTIES AUTOMOC ON)
target_link_libraries(settings-user-theme-probe PRIVATE aerial-settings-core Qt6::Test)
target_compile_definitions(settings-user-theme-probe PRIVATE AERIAL_SETTINGS_TEST_SOURCE="${AERIAL_LOCK_SOURCE}")
add_test(NAME settings-user-theme COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-user-theme-probe>")
set_tests_properties(settings-user-theme PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
add_executable(settings-appearance-probe "${AERIAL_LOCK_SOURCE}/settings/tests/appearance.cpp"
    "${AERIAL_LOCK_SOURCE}/native/desktop-appearance.cpp" "${AERIAL_LOCK_SOURCE}/native/desktop-appearance.h")
set_target_properties(settings-appearance-probe PROPERTIES AUTOMOC ON)
target_link_libraries(settings-appearance-probe PRIVATE aerial-settings-core Qt6::Test)
add_test(NAME settings-appearance COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-appearance-probe>")
add_dependencies(settings-model-probe settings-client-probe)
add_test(NAME settings-pages COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-pages-probe>")
add_test(NAME settings-portals COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-desktop-probe>"
     portals missingPortal cancelledPortalClosesLateAlternateHandleOnce sourceSaveWaitsForTheChooser portalFeedbackSurvivesPanelChanges connectionRetryWithoutSystemd failedOpenDoesNotNotifyWindowClosed fallbackImageChooser imageChooserAfterLocalWallpaperEdit imageChooserKeepsExternalPathAfterModeConfirmation savedDesktopWallpaper)
add_test(NAME settings-systemd COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-desktop-probe>"
    systemd lockNowUsesTransientUnit enablingRunningIdleDoesNotConfirmSettings missingManager disablingDoesNotRequireRuntimeProperties
    disablingCannotBeConfirmedByFailedFileRead enableStartRequiresPersistentEnablement delayedIdleSampleDoesNotConfirmSettings
    subscriptionRetriesWithoutOwnerChange alreadySubscribedIsReady idleRestartCannotConfirmAnUnknownUnitProfile
    failedFileStateReadRecoversWithoutAnOwnerChange missingIdleFileIsUnavailable failedPropertiesCannotClaimCachedActivity
    idleLifecycleCannotOvertakeSettingsWrites jobDeadlineFencesLateSignalsAndReplies timedOutRestartErrorRequiresNewInvocation
    disableBothStartupScopes failedOperationKeepsDisplayReason trayStartupPersistenceIsNotSessionEnablement
    disconnectedInstalledServiceShowsStopped)
add_test(NAME settings-window-close COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-desktop-probe>" inAppWindowClose)
set_tests_properties(settings-window-close PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
add_test(NAME settings-single-instance COMMAND dbus-run-session -- "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-settings-single-instance.py" "$<TARGET_FILE:aerial-settings>" "${AERIAL_LOCK_SOURCE}" "$<TARGET_FILE:settings-units-probe>")
add_test(NAME settings-discovery COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-settings-discovery.py" "$<TARGET_FILE:settings-desktop-probe>")
add_executable(settings-tray-probe "${AERIAL_LOCK_SOURCE}/settings/tests/tray.cpp")
set_target_properties(settings-tray-probe PROPERTIES AUTOMOC ON)
target_link_libraries(settings-tray-probe PRIVATE aerial-settings-core aerial-settings-resources Qt6::Test)
target_compile_definitions(settings-tray-probe PRIVATE AERIAL_SETTINGS_TEST_SOURCE="${AERIAL_LOCK_SOURCE}")
add_dependencies(settings-desktop-probe settings-tray-probe settings-client-probe)
add_test(NAME settings-tray COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-tray-probe>")
add_test(NAME settings-tray-discovery COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-settings-discovery.py" "$<TARGET_FILE:settings-tray-probe>" --discovery)
add_executable(settings-units-probe "${AERIAL_LOCK_SOURCE}/settings/tests/units.cpp")
target_link_libraries(settings-units-probe PRIVATE aerial-settings-core aerial-settings-resources Qt6::Test)
add_test(NAME settings-recent-colors COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-units-probe>" --recent-colors)
add_test(NAME settings-qml COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-quick-probe>" -input "${AERIAL_LOCK_SOURCE}/settings/tests" -import "${AERIAL_LOCK_SOURCE}")
# The staged pages mutate durable history. Give this suite a separate bus and
# profile so prior QuickTest scenarios cannot contribute terminal receipts.
add_test(NAME settings-viewfinder-qml COMMAND ${settings_test_wrapper} "$<TARGET_FILE:settings-quick-probe>" -input "${AERIAL_LOCK_SOURCE}/settings/viewfinder-tests" -import "${AERIAL_LOCK_SOURCE}")
add_test(NAME settings-fixture-cleanup COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-settings-fixture-cleanup.py")
endif()
add_test(NAME auth-handoff-driver
    COMMAND "${Python3_EXECUTABLE}" "${AERIAL_LOCK_SOURCE}/Tests/test-auth-handoff-driver.py")
add_test(NAME power-actions COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-power-actions.py"
    "$<TARGET_FILE:power-actions-probe>" "$<TARGET_FILE:power-actions-bus-fixture>")
add_test(NAME power-vm-discovery COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-power-vm.py")
add_test(NAME shadow-fixture COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-shadow-fixture.py")
add_test(NAME auth-helper COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-auth-helper.py"
    "$<TARGET_FILE:auth-helper-test>" "$<TARGET_FILE:auth-pam-fixture>" "$<TARGET_FILE:auth-limits-metadata>")
add_test(NAME surface-input-teardown
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-surface-input-teardown.py")
# VM integration drivers validate an operator-supplied owned-instance manifest
# (Tests/README.md "Owned manifest"); its regression runs only when one is given.
set(AERIAL_LOCK_VM_RECORD "" CACHE FILEPATH "Operator-supplied owned VM/session manifest")
if(AERIAL_LOCK_VM_RECORD)
    add_test(NAME owned-instance
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-owned-instance.py"
                --vm-record "${AERIAL_LOCK_VM_RECORD}")
endif()
add_test(NAME panel-output-paths
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-panel-output-paths.py")
add_test(NAME driver-wait-order
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-driver-wait-order.py")
add_test(NAME process-state
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-process-state.py")
add_test(NAME logged-process
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-logged-process.py")
add_test(NAME blocked-latch
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-blocked-latch.py"
            "$<TARGET_FILE:connection-loss-probe>")
find_package(PkgConfig REQUIRED)
pkg_check_modules(ARCHIVE REQUIRED IMPORTED_TARGET libarchive)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/format-settings-probe.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/format-settings-probe.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/format-settings-probe.moc"
    DEPENDS format-settings-probe.cpp)
add_executable(format-settings-probe format-settings-probe.cpp
    "${AERIAL_LOCK_SOURCE}/common/format-settings.cpp" "${CMAKE_CURRENT_BINARY_DIR}/format-settings-probe.moc")
target_include_directories(format-settings-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(format-settings-probe PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME format-settings COMMAND format-settings-probe)
set_tests_properties(format-settings PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
set(snapshot_sources "${AERIAL_LOCK_SOURCE}/common/owned-directory.cpp"
    "${AERIAL_LOCK_SOURCE}/common/content-snapshot.cpp" "${AERIAL_LOCK_SOURCE}/common/clip-details.cpp")
set(resolver_sources "${AERIAL_LOCK_SOURCE}/companion/source-resolver.cpp"
    "${AERIAL_LOCK_SOURCE}/companion/catalogue-strings.cpp")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/companion-catalogue-probe.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/companion-catalogue-probe.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/companion-catalogue-probe.moc"
    DEPENDS companion-catalogue-probe.cpp)
add_executable(companion-catalogue-probe companion-catalogue-probe.cpp
    ${resolver_sources} ${snapshot_sources} "${AERIAL_LOCK_SOURCE}/common/config-document.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/companion-catalogue-probe.moc")
target_include_directories(companion-catalogue-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(companion-catalogue-probe PRIVATE Qt6::Core Qt6::Test PkgConfig::ARCHIVE)
add_test(NAME companion-catalogue COMMAND companion-catalogue-probe)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/companion-content-probe.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/companion-content-probe.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/companion-content-probe.moc"
    DEPENDS companion-content-probe.cpp)
add_executable(companion-content-probe companion-content-probe.cpp
    ${snapshot_sources} ${resolver_sources} "${AERIAL_LOCK_SOURCE}/companion/cache-store.cpp"
    "${AERIAL_LOCK_SOURCE}/common/playable-videos.cpp"
    "${AERIAL_LOCK_SOURCE}/companion/planner-state.cpp" "${AERIAL_LOCK_SOURCE}/companion/acquisition-planner.cpp"
    "${AERIAL_LOCK_SOURCE}/native/local-content.cpp" "${CMAKE_CURRENT_BINARY_DIR}/local-content.moc"
    "${CMAKE_CURRENT_BINARY_DIR}/companion-content-probe.moc")
target_include_directories(companion-content-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(companion-content-probe PRIVATE AERIAL_TEST_SOURCE="${AERIAL_LOCK_SOURCE}")
target_link_libraries(companion-content-probe PRIVATE Qt6::Core Qt6::Gui Qt6::Test PkgConfig::ARCHIVE)
add_test(NAME companion-provider COMMAND companion-content-probe resolver selectedTarMember)
add_test(NAME companion-prune-report COMMAND companion-content-probe pruneReportsRemovedMediaWhenReceiptCleanupFails
    reserveAdmissionCountsTemporaryBytes reserveAdmissionRoundsMetadata allocationByteBoundaries
    pruneProtectionAndFailures evictionRetainsCleanupFailure pruneUsesProjectedRecencyAndKeyOrder)
add_test(NAME companion-cache COMMAND companion-content-probe incrementalAccounting queuedLedgerReconciliation transientInotifySetupFailureRecovers absentPublishedObjectCanBeAcquiredAgain evictionReportsDiskPressureWithoutAReader reserveAdmissionKeepsPublicationAtomic refusedTransactionNamesTheSpaceItNeeds failedSpaceQueryNeverAsksForUnlimitedSpace detachedAncestorBlocksMetadata invalidEventFilenameBlocksMetadata directoryDurability uncertainCacheCommit cacheAccountingAndOwnership loweredCapReclamation corruptPointerRecovery crashTransactions reconciliationOwnership recoveryReaderProtection persistedIdentitySurvivesMountDeviceChange metadataReadWriteLimit)
add_test(NAME companion-snapshot COMMAND companion-content-probe snapshotPinningAndRestart nonblockingAndCorruption nativeEpisodeGeneration nativeEpisodeTheme localFallbackInventory sharedPlayableInventory)
add_test(NAME decode-receipt COMMAND companion-content-probe decoderReceiptIsClaimedOnce failedDecoderReceiptCanBeRetried)
add_test(NAME companion-clip-details COMMAND companion-content-probe localizedGenerationDetails)
add_test(NAME companion-poster-storage COMMAND companion-content-probe posterAccountingAndReclamation
    sidecarsRespectReserveWithoutManagedQuota completedMediaSurvivesSidecarReserveRefusal
    stillReceiptHasIndependentReserveAdmission reserveAdmissionRoundsPoster)
add_test(NAME companion-planner COMMAND companion-content-probe plannerStorageRecovery plannerDurability plannerReceiptRetention plannerSelectionAndCadence plannerReadWriteLimit)
# Explicit VM acceptance only: needs a dedicated small loop-mounted filesystem.
# It must not fill the caller's normal workspace or the CI container filesystem.
add_executable(companion-disk-probe companion-disk-probe.cpp
    ${snapshot_sources} ${resolver_sources} "${AERIAL_LOCK_SOURCE}/companion/cache-store.cpp")
target_include_directories(companion-disk-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(companion-disk-probe PRIVATE Qt6::Core Qt6::Gui PkgConfig::ARCHIVE)
target_link_options(companion-disk-probe PRIVATE "-Wl,--wrap=write")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/local-content.moc"
    COMMAND Qt6::moc "${AERIAL_LOCK_SOURCE}/native/local-content.h" -o "${CMAKE_CURRENT_BINARY_DIR}/local-content.moc"
    DEPENDS "${AERIAL_LOCK_SOURCE}/native/local-content.h")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/theme-host-url.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/theme-host-url.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/theme-host-url.moc"
    DEPENDS theme-host-url.cpp)
add_executable(theme-host-url-probe theme-host-url.cpp "${CMAKE_CURRENT_BINARY_DIR}/theme-host-url.moc" ${snapshot_sources}
    "${AERIAL_LOCK_SOURCE}/common/playable-videos.cpp"
    "${AERIAL_LOCK_SOURCE}/native/local-content.cpp" "${CMAKE_CURRENT_BINARY_DIR}/local-content.moc")
target_include_directories(theme-host-url-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(theme-host-url-probe PRIVATE AERIAL_TEST_SOURCE="${AERIAL_LOCK_SOURCE}")
target_link_libraries(theme-host-url-probe PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test)
add_test(NAME theme-host-url COMMAND theme-host-url-probe)
set_tests_properties(theme-host-url PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
foreach(stem IN ITEMS cache-store http-operation local-probe transfer manifest-store transfer-queue policy-monitor service job-object)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${stem}.moc"
        COMMAND Qt6::moc "${AERIAL_LOCK_SOURCE}/companion/${stem}.h" -o "${CMAKE_CURRENT_BINARY_DIR}/${stem}.moc"
        DEPENDS "${AERIAL_LOCK_SOURCE}/companion/${stem}.h")
endforeach()
add_custom_target(companion-cache-moc DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/cache-store.moc")
add_dependencies(companion-content-probe companion-cache-moc)
add_dependencies(companion-disk-probe companion-cache-moc)
foreach(kind IN ITEMS companion job)
    if(kind STREQUAL "companion")
        set(api Aerial1)
        set(owner CompanionService)
        set(header service)
    else()
        set(api Aerial1.Job1)
        set(owner JobObject)
        set(header job-object)
    endif()
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${kind}_adaptor.cpp" "${CMAKE_CURRENT_BINARY_DIR}/${kind}_adaptor.h"
        COMMAND "${QDBUSXML2CPP}" -m -a "${CMAKE_CURRENT_BINARY_DIR}/${kind}_adaptor" -l "Aerial::${owner}"
            -i "companion/${header}.h" "${AERIAL_LOCK_SOURCE}/dbus/org.aeriallock.${api}.xml"
        DEPENDS "${AERIAL_LOCK_SOURCE}/dbus/org.aeriallock.${api}.xml")
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/moc_${kind}_adaptor.cpp"
        COMMAND Qt6::moc "${CMAKE_CURRENT_BINARY_DIR}/${kind}_adaptor.h" -o "${CMAKE_CURRENT_BINARY_DIR}/moc_${kind}_adaptor.cpp"
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${kind}_adaptor.h")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/moc_${kind}_adaptor.cpp" PROPERTIES HEADER_FILE_ONLY TRUE)
endforeach()
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/companion-transfer-probe.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/companion-transfer-probe.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/companion-transfer-probe.moc"
    DEPENDS companion-transfer-probe.cpp)
add_executable(companion-transfer-probe companion-transfer-probe.cpp
    "${AERIAL_LOCK_SOURCE}/common/acquisition-outcome.cpp"
    "${AERIAL_LOCK_SOURCE}/companion/activity-log.cpp"
    "${AERIAL_LOCK_SOURCE}/companion/service.cpp" "${CMAKE_CURRENT_BINARY_DIR}/service.moc"
    "${AERIAL_LOCK_SOURCE}/companion/job-object.cpp" "${CMAKE_CURRENT_BINARY_DIR}/job-object.moc"
    "${CMAKE_CURRENT_BINARY_DIR}/companion_adaptor.cpp" "${CMAKE_CURRENT_BINARY_DIR}/moc_companion_adaptor.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/job_adaptor.cpp" "${CMAKE_CURRENT_BINARY_DIR}/moc_job_adaptor.cpp"
    ${snapshot_sources} ${resolver_sources} "${AERIAL_LOCK_SOURCE}/companion/cache-store.cpp"
    "${AERIAL_LOCK_SOURCE}/companion/http-operation.cpp" "${AERIAL_LOCK_SOURCE}/companion/local-probe.cpp"
    "${AERIAL_LOCK_SOURCE}/companion/transfer.cpp"
    "${AERIAL_LOCK_SOURCE}/companion/manifest-store.cpp" "${CMAKE_CURRENT_BINARY_DIR}/manifest-store.moc"
    "${AERIAL_LOCK_SOURCE}/companion/planner-state.cpp" "${AERIAL_LOCK_SOURCE}/companion/acquisition-planner.cpp"
    "${AERIAL_LOCK_SOURCE}/companion/transfer-queue.cpp" "${CMAKE_CURRENT_BINARY_DIR}/transfer-queue.moc"
    "${AERIAL_LOCK_SOURCE}/companion/policy-monitor.cpp" "${CMAKE_CURRENT_BINARY_DIR}/policy-monitor.moc"
    "${AERIAL_LOCK_SOURCE}/companion/config-repository.cpp" "${CMAKE_CURRENT_BINARY_DIR}/config-repository.moc"
    "${AERIAL_LOCK_SOURCE}/common/config-document.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/local-probe.moc" "${CMAKE_CURRENT_BINARY_DIR}/transfer.moc"
    "${CMAKE_CURRENT_BINARY_DIR}/companion-transfer-probe.moc")
add_dependencies(companion-transfer-probe companion-cache-moc)
target_include_directories(companion-transfer-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${AERIAL_LOCK_SOURCE}")
target_compile_definitions(companion-transfer-probe PRIVATE AERIAL_TEST_SOURCE="${AERIAL_LOCK_SOURCE}")
target_link_libraries(companion-transfer-probe PRIVATE aerial-client Qt6::Core Qt6::Gui Qt6::DBus Qt6::Network Qt6::Test PkgConfig::ARCHIVE)
target_link_options(companion-transfer-probe PRIVATE "-Wl,--wrap=fdopendir" "-Wl,--wrap=fstatvfs")
# Discover every Qt slot, but give it one suite owner. Running the unfiltered
# probe here would repeat the policy/control matrix before those suites run.
foreach(suite IN ITEMS transfer policy control)
    add_test(NAME companion-${suite} COMMAND dbus-run-session -- "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/run-companion-suite.py" "${suite}"
        "$<TARGET_FILE:companion-transfer-probe>" "${AERIAL_LOCK_SOURCE}/companion/aerial-media-probe")
endforeach()
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/media-probe-frame-probe.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/media-probe-frame-probe.cpp"
        -o "${CMAKE_CURRENT_BINARY_DIR}/media-probe-frame-probe.moc"
    DEPENDS media-probe-frame-probe.cpp)
add_executable(media-probe-frame-probe media-probe-frame-probe.cpp
    "${AERIAL_LOCK_SOURCE}/companion/local-probe.cpp" "${CMAKE_CURRENT_BINARY_DIR}/local-probe.moc"
    "${CMAKE_CURRENT_BINARY_DIR}/media-probe-frame-probe.moc")
target_include_directories(media-probe-frame-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(media-probe-frame-probe PRIVATE
    AERIAL_TEST_MEDIA_PROBE="${AERIAL_LOCK_SOURCE}/companion/aerial-media-probe")
target_link_libraries(media-probe-frame-probe PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME media-probe-frame-probe COMMAND media-probe-frame-probe)
set_source_files_properties("${AERIAL_LOCK_SOURCE}/companion/local-probe.cpp" PROPERTIES SKIP_AUTOMOC ON)
add_executable(segment-still-probe segment-still-probe.cpp
    "${AERIAL_LOCK_SOURCE}/native/segment-still.cpp" "${AERIAL_LOCK_SOURCE}/native/segment-still.h"
    "${AERIAL_LOCK_SOURCE}/companion/local-probe.cpp" "${CMAKE_CURRENT_BINARY_DIR}/local-probe.moc")
set_target_properties(segment-still-probe PROPERTIES AUTOMOC ON)
target_include_directories(segment-still-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(segment-still-probe PRIVATE
    AERIAL_MEDIA_PROBE_PATH="${AERIAL_LOCK_SOURCE}/companion/aerial-media-probe")
target_link_libraries(segment-still-probe PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test Qt6::Concurrent)
add_test(NAME segment-still-probe COMMAND segment-still-probe)
add_test(NAME companion-queue COMMAND dbus-run-session -- "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-companion-queue.py"
    "${AERIAL_LOCK_SOURCE}/companion/aerial" "${AERIAL_LOCK_SOURCE}")
add_test(NAME companion-owner COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-companion-owner.py"
    "${AERIAL_LOCK_SOURCE}/companion/aerial" "${AERIAL_LOCK_SOURCE}")
add_test(NAME companion-install COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-companion-install.py"
    "${AERIAL_LOCK_SOURCE}" "--build-settings=${aerial_settings_mode}")
add_test(NAME package-version-install COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test-package-version.sh"
    "${AERIAL_LOCK_SOURCE}" "${aerial_settings_mode}")
set_tests_properties(package-version-install PROPERTIES RUN_SERIAL TRUE)
add_custom_target(companion-http-moc DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/http-operation.moc")
add_dependencies(companion-transfer-probe companion-http-moc)
add_executable(companion-http-probe companion-http-probe.cpp
    "${AERIAL_LOCK_SOURCE}/companion/http-operation.cpp"
    ${resolver_sources} ${snapshot_sources})
add_dependencies(companion-http-probe companion-http-moc)
target_include_directories(companion-http-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(companion-http-probe PRIVATE Qt6::Core Qt6::Network PkgConfig::ARCHIVE)
add_test(NAME companion-http COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-companion-http.py"
    "$<TARGET_FILE:companion-http-probe>")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/december-tls-probe.moc"
    COMMAND Qt6::moc "${CMAKE_CURRENT_SOURCE_DIR}/december-tls-probe.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/december-tls-probe.moc"
    DEPENDS december-tls-probe.cpp)
add_executable(december-tls-probe december-tls-probe.cpp "${CMAKE_CURRENT_BINARY_DIR}/december-tls-probe.moc"
    "${AERIAL_LOCK_SOURCE}/companion/http-operation.cpp"
    ${resolver_sources} ${snapshot_sources})
add_dependencies(december-tls-probe companion-http-moc)
target_include_directories(december-tls-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(december-tls-probe PRIVATE Qt6::Core Qt6::Network Qt6::Test PkgConfig::ARCHIVE)
add_test(NAME december-tls-unit COMMAND december-tls-probe)
add_test(NAME december-tls-driver COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/december-tls.py" --self-test)
add_test(NAME december-tls-smoke COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/december-tls.py"
    --binary "$<TARGET_FILE:december-tls-probe>" --output "${CMAKE_CURRENT_BINARY_DIR}/tls-smoke"
    --rounds 10)
set_tests_properties(december-tls-smoke PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(XKBCOMMON REQUIRED IMPORTED_TARGET xkbcommon)
add_executable(emergency-unit emergency-unit.c "${AERIAL_LOCK_SOURCE}/emergency/input.c" "${AERIAL_LOCK_SOURCE}/emergency/render.c")
target_link_libraries(emergency-unit PRIVATE PkgConfig::WAYLAND PkgConfig::XKBCOMMON)
add_test(NAME emergency-unit COMMAND emergency-unit)
add_executable(emergency-settings-probe emergency-settings-probe.cpp "${AERIAL_LOCK_SOURCE}/common/config-document.cpp")
target_link_libraries(emergency-settings-probe PRIVATE Qt6::Core Qt6::Qml)
add_test(NAME emergency-settings COMMAND emergency-settings-probe "${AERIAL_LOCK_SOURCE}")
add_test(NAME emergency-integration-contract COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-emergency-integration.py")
target_link_libraries(connection-loss-probe PRIVATE Qt6::Gui PkgConfig::WAYLAND)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/aerial-lock-supervisor.moc"
    COMMAND Qt6::moc "${AERIAL_LOCK_SOURCE}/supervisor/aerial-lock-supervisor.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/aerial-lock-supervisor.moc"
    DEPENDS "${AERIAL_LOCK_SOURCE}/supervisor/aerial-lock-supervisor.cpp")
set(SUPERVISOR_LOCAL_SOURCES "${AERIAL_LOCK_SOURCE}/common/config-document.cpp"
    ${snapshot_sources})
add_executable(supervisor-test "${AERIAL_LOCK_SOURCE}/supervisor/aerial-lock-supervisor.cpp" "${CMAKE_CURRENT_BINARY_DIR}/aerial-lock-supervisor.moc" ${SUPERVISOR_LOCAL_SOURCES})
target_include_directories(supervisor-test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(supervisor-test PRIVATE AERIAL_LOCK_DEFAULT_EMERGENCY="${CMAKE_CURRENT_SOURCE_DIR}/supervisor-emergency-stub.py")
target_link_libraries(supervisor-test PRIVATE Qt6::Core Qt6::DBus PkgConfig::WAYLAND)
add_library(guard-logger-trap SHARED guard-logger-trap.cpp)
target_link_libraries(guard-logger-trap PRIVATE Qt6::Core ${CMAKE_DL_LIBS})
add_test(NAME supervisor-session
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-supervisor-session.py"
            "$<TARGET_FILE:supervisor-test>")
add_test(NAME companion-episode COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-companion-episode.py"
    "$<TARGET_FILE:supervisor-test>")
add_test(NAME supervisor-emergency COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-supervisor-emergency.py" "$<TARGET_FILE:supervisor-test>")
add_test(NAME supervisor-output
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-supervisor-output.py"
            "$<TARGET_FILE:supervisor-test>")
add_test(NAME supervisor-hyprland
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-supervisor-hyprland.py"
            "$<TARGET_FILE:supervisor-test>")
add_executable(supervisor-terminal-probe supervisor-terminal-probe.cpp ${SUPERVISOR_LOCAL_SOURCES})
target_link_libraries(supervisor-terminal-probe PRIVATE Qt6::Core Qt6::DBus PkgConfig::WAYLAND)
target_compile_definitions(supervisor-terminal-probe PRIVATE AERIAL_LOCK_DEFAULT_EMERGENCY="${CMAKE_CURRENT_SOURCE_DIR}/supervisor-emergency-stub.py")
add_test(NAME supervisor-release
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-supervisor-release.py"
            "$<TARGET_FILE:supervisor-test>"
            "$<TARGET_FILE:supervisor-terminal-probe>")
add_test(NAME supervisor-failures
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-supervisor-failures.py"
            "$<TARGET_FILE:supervisor-test>"
            "${AERIAL_LOCK_SOURCE}/Scripts/aerial-lock-run")
add_test(NAME script-arguments
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-script-arguments.py"
            "${AERIAL_LOCK_SOURCE}")
add_test(NAME installed-wrappers
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-installed-wrappers.py"
            "${AERIAL_LOCK_SOURCE}")
add_test(NAME source-tree COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-source-tree.py")
add_test(NAME driver-config COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-driver-config.py")
add_test(NAME harness-descriptor COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-harness-descriptor.py")
add_test(NAME build-config-workspace-reuse
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-build-config-workspace.py")
# Preserve the original incremental sequence without placing every full rebuild
# under one CTest deadline. Fixture prerequisites also support focused -R runs.
set(build_config_workspace "${CMAKE_CURRENT_BINARY_DIR}/build-config-workspace")
set(build_config_fixtures)
set(build_config_previous)
foreach(phase IN ITEMS paths dev flags auth install lto)
    add_test(NAME build-config-${phase}
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-build-config.py"
                "${AERIAL_LOCK_SOURCE}" --case "${phase}" --workspace "${build_config_workspace}"
                "--build-settings=${aerial_settings_mode}")
    set_tests_properties(build-config-${phase} PROPERTIES FIXTURES_SETUP build-config-${phase})
    if(AERIAL_BUILD_SETTINGS AND phase MATCHES "^(paths|flags|auth|install)$")
        # Full clean Make now includes the measured 73-second IA/settings build.
        # These phases own several full rebuilds; core-only budgets are unchanged.
        set_tests_properties(build-config-${phase} PROPERTIES TIMEOUT 600)
    endif()
    if(build_config_previous)
        set_tests_properties(build-config-${phase} PROPERTIES FIXTURES_REQUIRED "${build_config_previous}")
    endif()
    list(APPEND build_config_fixtures build-config-${phase})
    set(build_config_previous build-config-${phase})
endforeach()
add_test(NAME build-config-cleanup
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-build-config.py"
            "${AERIAL_LOCK_SOURCE}" --case cleanup --workspace "${build_config_workspace}"
            "--build-settings=${aerial_settings_mode}")
set_tests_properties(build-config-cleanup PROPERTIES FIXTURES_CLEANUP "${build_config_fixtures}")
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
add_library(full-caller-faults SHARED full-caller-faults.c)
target_link_libraries(full-caller-faults PRIVATE PkgConfig::MPV pthread ${CMAKE_DL_LIBS})
find_program(QMLTESTRUNNER qmltestrunner PATHS /usr/lib/qt6/bin /usr/lib64/qt6/bin REQUIRED)
add_test(NAME still-slideshow
    COMMAND "${QMLTESTRUNNER}" -input "${AERIAL_LOCK_SOURCE}/Tests/tst_still_slideshow.qml")
set_tests_properties(still-slideshow PROPERTIES FAIL_REGULAR_EXPRESSION "QWARN[ \t]*:")
add_test(NAME media-fallback
    COMMAND "${QMLTESTRUNNER}" -input "${AERIAL_LOCK_SOURCE}/Tests/media-fallback-fault.qml"
            MediaFallbackFault::test_core_failure_keeps_solid_scenery_and_reports_once)
set_tests_properties(media-fallback PROPERTIES ENVIRONMENT
    "LD_PRELOAD=$<TARGET_FILE:full-caller-faults>;AERIAL_TEST_FULL_CALLER_FAULT=core-create;QT_QPA_PLATFORM=offscreen")
# Needs a platform that renders video (e.g. inside a Wayland session). On a
# headless QPA plugin or a non-OpenGL Qt Quick backend the case skips, and CTest
# reports it as skipped rather than passed.
add_test(NAME media-fallback-render
    COMMAND "${QMLTESTRUNNER}" -input "${AERIAL_LOCK_SOURCE}/Tests/media-fallback-fault.qml"
            MediaFallbackFault::test_render_failure_stops_hidden_playback)
set_tests_properties(media-fallback-render PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP +: ")
# Native desktop input and pointer probes used by the VM output-failover drivers.
add_executable(desktop-input-probe desktop-input-probe.cpp)
target_link_libraries(desktop-input-probe PRIVATE Qt6::Gui Qt6::Quick)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
pkg_check_modules(WAYLAND_SERVER REQUIRED IMPORTED_TARGET wayland-server)
pkg_get_variable(EMERGENCY_PROTOCOLS_DIR wayland-protocols pkgdatadir)
set(EMERGENCY_XML "${EMERGENCY_PROTOCOLS_DIR}/staging/ext-session-lock/ext-session-lock-v1.xml")
foreach(kind IN ITEMS client server)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/emergency-${kind}.h"
        COMMAND "${WAYLAND_SCANNER}" ${kind}-header "${EMERGENCY_XML}" "${CMAKE_CURRENT_BINARY_DIR}/emergency-${kind}.h"
        DEPENDS "${EMERGENCY_XML}")
endforeach()
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/emergency-protocol.c"
    COMMAND "${WAYLAND_SCANNER}" private-code "${EMERGENCY_XML}" "${CMAKE_CURRENT_BINARY_DIR}/emergency-protocol.c"
    DEPENDS "${EMERGENCY_XML}")
add_executable(emergency-peer emergency-peer.c "${CMAKE_CURRENT_BINARY_DIR}/emergency-server.h" "${CMAKE_CURRENT_BINARY_DIR}/emergency-protocol.c")
target_include_directories(emergency-peer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(emergency-peer PRIVATE PkgConfig::WAYLAND_SERVER PkgConfig::XKBCOMMON)
add_executable(emergency-test-client "${AERIAL_LOCK_SOURCE}/emergency/aerial-lock-emergency.c"
    "${AERIAL_LOCK_SOURCE}/emergency/wayland.c" "${AERIAL_LOCK_SOURCE}/emergency/render.c" "${AERIAL_LOCK_SOURCE}/emergency/input.c"
    "${AERIAL_LOCK_SOURCE}/native/auth-client.c" "${CMAKE_CURRENT_BINARY_DIR}/emergency-client.h" "${CMAKE_CURRENT_BINARY_DIR}/emergency-protocol.c")
# The production include name stays identical; only this build's helper path differs.
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ext-session-lock-v1-client.h"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_BINARY_DIR}/emergency-client.h" "${CMAKE_CURRENT_BINARY_DIR}/ext-session-lock-v1-client.h"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/emergency-client.h")
target_sources(emergency-test-client PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/ext-session-lock-v1-client.h")
target_include_directories(emergency-test-client PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(emergency-test-client PRIVATE AERIAL_LOCK_AUTH_HELPER="${CMAKE_CURRENT_SOURCE_DIR}/emergency-fake-helper.py")
target_link_libraries(emergency-test-client PRIVATE PkgConfig::WAYLAND PkgConfig::XKBCOMMON)
add_library(emergency-peer-report-send OBJECT emergency-peer.c)
target_compile_definitions(emergency-peer-report-send PRIVATE AERIAL_TEST_EMERGENCY_REPORT_SEND)
target_link_libraries(emergency-test-client PRIVATE emergency-peer-report-send)
target_link_options(emergency-test-client PRIVATE "LINKER:--wrap=send")
add_test(NAME emergency-peer COMMAND emergency-peer "$<TARGET_FILE:emergency-test-client>")
set_tests_properties(emergency-peer PROPERTIES TIMEOUT 90)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/virtual-pointer-client.h"
    COMMAND "${WAYLAND_SCANNER}" client-header "${CMAKE_CURRENT_SOURCE_DIR}/virtual-pointer.xml"
            "${CMAKE_CURRENT_BINARY_DIR}/virtual-pointer-client.h"
    DEPENDS virtual-pointer.xml)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/virtual-pointer-protocol.c"
    COMMAND "${WAYLAND_SCANNER}" private-code "${CMAKE_CURRENT_SOURCE_DIR}/virtual-pointer.xml"
            "${CMAKE_CURRENT_BINARY_DIR}/virtual-pointer-protocol.c"
    DEPENDS virtual-pointer.xml)
add_executable(virtual-pointer-probe virtual-pointer-probe.c
    "${CMAKE_CURRENT_BINARY_DIR}/virtual-pointer-client.h"
    "${CMAKE_CURRENT_BINARY_DIR}/virtual-pointer-protocol.c")
target_include_directories(virtual-pointer-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(virtual-pointer-probe PRIVATE PkgConfig::WAYLAND)

# Fake services run only on caller-created private buses.
add_executable(lock-launcher-probe lock-launcher-probe.cpp "${AERIAL_LOCK_SOURCE}/common/lock-launcher.cpp")
set_target_properties(lock-launcher-probe PROPERTIES AUTOMOC ON)
target_link_libraries(lock-launcher-probe PRIVATE Qt6::Core Qt6::DBus Qt6::Test)
target_link_options(lock-launcher-probe PRIVATE "-Wl,--wrap=execve")
add_test(NAME lock-launcher COMMAND dbus-run-session -- "$<TARGET_FILE:lock-launcher-probe>")
add_executable(locker1-state-probe locker1-state-probe.cpp "${AERIAL_LOCK_SOURCE}/common/locker1-state.cpp")
set_target_properties(locker1-state-probe PROPERTIES AUTOMOC ON)
target_link_libraries(locker1-state-probe PRIVATE Qt6::Core Qt6::Test)
add_test(NAME locker1-state-probe COMMAND locker1-state-probe)
add_executable(supervisor-query-probe supervisor-query-probe.cpp "${AERIAL_LOCK_SOURCE}/common/supervisor-query.cpp")
set_target_properties(supervisor-query-probe PROPERTIES AUTOMOC ON)
target_link_libraries(supervisor-query-probe PRIVATE Qt6::Core Qt6::DBus Qt6::Test)
add_test(NAME locker1-supervisor-query COMMAND supervisor-query-probe)
add_executable(locker1-service-probe locker1-service-probe.cpp)
set_target_properties(locker1-service-probe PROPERTIES AUTOMOC ON)
target_link_libraries(locker1-service-probe PRIVATE Qt6::Core Qt6::DBus Qt6::Network Qt6::Test)
add_executable(aerial-locker-test "${AERIAL_LOCK_SOURCE}/locker/aerial-locker.cpp"
    "${AERIAL_LOCK_SOURCE}/common/locker1-state.cpp" "${AERIAL_LOCK_SOURCE}/common/supervisor-query.cpp"
    "${AERIAL_LOCK_SOURCE}/common/lock-launcher.cpp")
set_target_properties(aerial-locker-test PROPERTIES AUTOMOC ON)
target_compile_definitions(aerial-locker-test PRIVATE AERIAL_LOCKER_COMMAND="$<TARGET_FILE:locker1-service-probe>")
target_link_libraries(aerial-locker-test PRIVATE Qt6::Core Qt6::DBus PkgConfig::WAYLAND)
add_test(NAME locker1-service-probe COMMAND dbus-run-session -- "$<TARGET_FILE:locker1-service-probe>")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/aerial-locker.moc"
    COMMAND Qt6::moc "${AERIAL_LOCK_SOURCE}/locker/aerial-locker.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/aerial-locker.moc"
    DEPENDS "${AERIAL_LOCK_SOURCE}/locker/aerial-locker.cpp")
add_executable(locker1-launch-probe locker1-launch-probe.cpp "${CMAKE_CURRENT_BINARY_DIR}/aerial-locker.moc"
    "${AERIAL_LOCK_SOURCE}/common/locker1-state.cpp" "${AERIAL_LOCK_SOURCE}/common/supervisor-query.cpp")
set_target_properties(locker1-launch-probe PROPERTIES AUTOMOC ON)
target_include_directories(locker1-launch-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(locker1-launch-probe PRIVATE Qt6::Core Qt6::DBus Qt6::Network Qt6::Test PkgConfig::WAYLAND)
add_test(NAME locker1-launch COMMAND dbus-run-session -- "$<TARGET_FILE:locker1-launch-probe>")
add_executable(idle-bus-fixture idle-bus-fixture.cpp "${AERIAL_LOCK_SOURCE}/common/config-document.cpp")
target_link_libraries(idle-bus-fixture PRIVATE Qt6::Core Qt6::DBus)
add_test(NAME idle-config
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-idle-config.py"
            "${AERIAL_LOCK_SOURCE}/idle/aerial-idle" "$<TARGET_FILE:companion-config-probe>")
add_test(NAME idle-shell-dir
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-idle-shell-dir.py"
            "${AERIAL_LOCK_SOURCE}")
add_test(NAME idle-logind
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-idle-logind.py"
            "${AERIAL_LOCK_SOURCE}/idle/aerial-idle"
            "$<TARGET_FILE:supervisor-test>"
            "$<TARGET_FILE:idle-bus-fixture>")
add_test(NAME fixture-publication
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test-fixture-publication.py")

pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
set(IDLE_INHIBIT_XML "${WAYLAND_PROTOCOLS_DIR}/unstable/idle-inhibit/idle-inhibit-unstable-v1.xml")
set(IDLE_XDG_XML "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml")
foreach(protocol IN ITEMS idle-inhibit idle-xdg-shell)
    if(protocol STREQUAL "idle-inhibit")
        set(xml "${IDLE_INHIBIT_XML}")
    else()
        set(xml "${IDLE_XDG_XML}")
    endif()
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${protocol}-client.h"
        COMMAND "${WAYLAND_SCANNER}" client-header "${xml}" "${CMAKE_CURRENT_BINARY_DIR}/${protocol}-client.h"
        DEPENDS "${xml}")
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${protocol}-protocol.c"
        COMMAND "${WAYLAND_SCANNER}" private-code "${xml}" "${CMAKE_CURRENT_BINARY_DIR}/${protocol}-protocol.c"
        DEPENDS "${xml}")
endforeach()
add_executable(idle-inhibit-probe idle-inhibit-probe.c
    "${CMAKE_CURRENT_BINARY_DIR}/idle-inhibit-client.h"
    "${CMAKE_CURRENT_BINARY_DIR}/idle-inhibit-protocol.c"
    "${CMAKE_CURRENT_BINARY_DIR}/idle-xdg-shell-client.h"
    "${CMAKE_CURRENT_BINARY_DIR}/idle-xdg-shell-protocol.c")
target_include_directories(idle-inhibit-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(idle-inhibit-probe PRIVATE PkgConfig::WAYLAND)
add_executable(emergency-render-preview emergency-render-preview.c "${AERIAL_LOCK_SOURCE}/emergency/render.c"
    "${CMAKE_CURRENT_BINARY_DIR}/idle-xdg-shell-client.h" "${CMAKE_CURRENT_BINARY_DIR}/idle-xdg-shell-protocol.c")
target_include_directories(emergency-render-preview PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(emergency-render-preview PRIVATE PkgConfig::WAYLAND PkgConfig::XKBCOMMON)
