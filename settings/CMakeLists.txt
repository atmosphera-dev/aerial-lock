cmake_minimum_required(VERSION 3.21)
project(aerial_settings LANGUAGES CXX)
# GNU linker's depfile splits archive paths containing spaces. CMake already
# tracks these targets and the imported client archive as link prerequisites.
if(CMAKE_CURRENT_SOURCE_DIR MATCHES " " OR CMAKE_CURRENT_BINARY_DIR MATCHES " "
        OR AERIAL_CLIENT_ARCHIVE MATCHES " ")
    set(CMAKE_LINK_DEPENDS_USE_LINKER OFF)
endif()
find_package(Qt6 6.12.0 REQUIRED COMPONENTS Core Gui Widgets DBus Network Qml Quick QuickControls2)
get_filename_component(AERIAL_SETTINGS_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(AERIAL_SETTINGS_BINDIR "${CMAKE_INSTALL_PREFIX}/bin" CACHE PATH "Settings executable directory")
set(AERIAL_INTERACTIVE_ROOT "${CMAKE_INSTALL_PREFIX}/lib/aerial-lock/interactive" CACHE PATH "Private InterActive root")
option(AERIAL_INTERACTIVE_UNIT_TESTS "Build the vendored InterActive unit tests" OFF)
include(interactive-runtime.cmake)
aerial_add_interactive()
if(NOT TARGET aerial-client)
    if(AERIAL_CLIENT_ARCHIVE)
        add_library(aerial-client STATIC IMPORTED)
        set_target_properties(aerial-client PROPERTIES IMPORTED_LOCATION "${AERIAL_CLIENT_ARCHIVE}"
            INTERFACE_INCLUDE_DIRECTORIES "${AERIAL_SETTINGS_SOURCE}" INTERFACE_LINK_LIBRARIES "Qt6::Core;Qt6::DBus")
    else()
        add_subdirectory("${AERIAL_SETTINGS_SOURCE}/common/client" "${CMAKE_CURRENT_BINARY_DIR}/client")
    endif()
endif()
add_library(aerial-settings-core STATIC settings-controller.cpp settings-controller.h window-controller.cpp window-controller.h
    ../common/still-image.cpp ../common/still-image-resolver.cpp ../common/still-image-resolver.h
    ../common/playable-videos.cpp ../common/content-snapshot.cpp ../common/clip-details.cpp
    ../common/system-monitor-sleep.cpp ../common/idle-tool-config.cpp ../common/system-monitor-sleep.h ../common/sleep-target.h
    ../common/appearance-portal.cpp ../common/appearance-portal.h
    sources-controller.cpp sources-controller.h cache-controller.cpp cache-controller.h theme-catalog.cpp theme-catalog.h
    viewfinder-fonts.cpp viewfinder-fonts.h
    activity-model.cpp activity-model.h clips-model.cpp clips-model.h poster-provider.cpp poster-provider.h
    transfer-rate.cpp transfer-rate.h theme-preview.cpp theme-preview.h theme-runtime.cpp theme-runtime.h
    user-theme-component.cpp user-theme-component.h ../common/owned-directory.cpp
    portal-client.cpp portal-client.h systemd-controller.cpp systemd-controller.h
    status-model.cpp status-model.h notices-model.cpp notices-model.h appearance-bridge.cpp appearance-bridge.h
    decode-warning.cpp decode-warning.h recent-colors.cpp recent-colors.h
    color-session.cpp color-session.h merge-patch.h
    tray-types.cpp tray-types.h menu-exporter.cpp menu-exporter.h tray-controller.cpp tray-controller.h)
set_target_properties(aerial-settings-core PROPERTIES AUTOMOC ON CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
target_link_libraries(aerial-settings-core PUBLIC aerial-client Qt6::Widgets Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2
    InterActive::Foundation InterActive::Controls InterActive::Components)
target_include_directories(aerial-settings-core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
qt_add_resources(settings_resources ui.qrc)
add_library(aerial-settings-resources OBJECT ${settings_resources})
file(GLOB lucide_icons CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/qml/icons/lucide/*.svg")
qt_add_resources(aerial-settings-resources "lucide" PREFIX "/settings" FILES ${lucide_icons} qml/icons/LICENSE-lucide.txt)
set_target_properties(aerial-settings-resources PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
target_link_libraries(aerial-settings-resources PRIVATE Qt6::Core)
add_executable(aerial-settings main.cpp)
set_target_properties(aerial-settings PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_link_libraries(aerial-settings PRIVATE aerial-settings-core aerial-settings-resources)
file(RELATIVE_PATH settings_to_lib "${AERIAL_SETTINGS_BINDIR}" "${AERIAL_INTERACTIVE_ROOT}/lib")
file(RELATIVE_PATH settings_to_qml "${AERIAL_SETTINGS_BINDIR}" "${AERIAL_INTERACTIVE_ROOT}/qml")
set_target_properties(aerial-settings PROPERTIES INSTALL_RPATH "$ORIGIN/${settings_to_lib}")
target_compile_definitions(aerial-settings-core PUBLIC AERIAL_INTERACTIVE_INSTALLED_QML="${settings_to_qml}")
target_compile_definitions(aerial-settings-core PRIVATE AERIAL_SETTINGS_LOCK_COMMAND="${AERIAL_SETTINGS_BINDIR}/aerial-lock")
install(TARGETS aerial-settings RUNTIME DESTINATION "${AERIAL_SETTINGS_BINDIR}" COMPONENT aerial-settings)
# Persist the exact component payload outside the build tree. Install rules
# above have already appended their actual destinations, including module links.
install(CODE "
    list(JOIN CMAKE_INSTALL_MANIFEST_FILES \"\\n\" payload)
    set(receipt \"\$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/share/licenses/aerial-lock/interactive/install-manifest.txt\")
    file(WRITE \"\${receipt}.new\" \"\${payload}\\n\")
    file(RENAME \"\${receipt}.new\" \"\${receipt}\")
" COMPONENT aerial-settings)
if(AERIAL_COMPANION_DATADIR)
    target_compile_definitions(aerial-settings PRIVATE AERIAL_COMPANION_DATADIR="${AERIAL_COMPANION_DATADIR}")
endif()
