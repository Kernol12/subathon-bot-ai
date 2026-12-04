# SPDX-License-Identifier: GPL-3.0-or-later
# Desktop management client (DESKTOP-001A). The models need Qt Core only; the Qt Quick shell
# module Subathon.Desktop adds Gui, Qml and Quick. Added by the root CMakeLists.txt only when
# the desktop-client suite is selected.
add_library(subathon_desktop_client STATIC
    include/subathon/desktop/connection_state.hpp
    include/subathon/desktop/negotiate_client.hpp
    include/subathon/desktop/connection_model.hpp
    include/subathon/desktop/appearance_model.hpp
    include/subathon/desktop/language_model.hpp
    src/negotiate_client.cpp
    src/connection_model.cpp
    src/appearance_model.cpp
    src/language_model.cpp)
set_target_properties(subathon_desktop_client PROPERTIES AUTOMOC ON)
target_include_directories(subathon_desktop_client PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_desktop_client PUBLIC Qt6::Core)
subathon_target_options(subathon_desktop_client)
# Lets the QML type registrar see the client enums and their namespace.
qt_extract_metatypes(subathon_desktop_client)

# Static QML module; consumers link subathon_desktop_shellplugin and import the plugin.
qt_add_library(subathon_desktop_shell STATIC)
set_target_properties(subathon_desktop_shell PROPERTIES AUTOMOC ON)
qt_add_qml_module(subathon_desktop_shell
    URI Subathon.Desktop
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES qml/ShellWindow.qml qml/ConnectionStatus.qml qml/AppearanceSelector.qml
    SOURCES src/qml_registration.hpp)
target_include_directories(subathon_desktop_shell PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(subathon_desktop_shell PUBLIC subathon_desktop_client Qt6::Gui Qt6::Qml Qt6::Quick)
subathon_target_options(subathon_desktop_shell)
