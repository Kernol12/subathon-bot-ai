# SPDX-License-Identifier: GPL-3.0-or-later
# Desktop management client (DESKTOP-001A). The models need Qt Core only; the Qt Quick shell
# module Subathon.Desktop adds Gui, Qml and Quick, and the catalogs need LinguistTools. Added
# by the root CMakeLists.txt only when the desktop-client suite is selected.
add_library(subathon_desktop_client STATIC
    include/subathon/desktop/connection_state.hpp
    include/subathon/desktop/negotiate_client.hpp
    include/subathon/desktop/connection_model.hpp
    include/subathon/desktop/login_model.hpp
    include/subathon/desktop/provider_status_model.hpp
    include/subathon/desktop/guided_setup_model.hpp
    include/subathon/desktop/owner_setup_model.hpp
    include/subathon/desktop/overlay_links_model.hpp
    include/subathon/desktop/elements_setup_model.hpp
    include/subathon/desktop/twitch_setup_model.hpp
    include/subathon/desktop/contribution_list_model.hpp
    include/subathon/desktop/contribution_command_preview_model.hpp
    include/subathon/desktop/appearance_model.hpp
    include/subathon/desktop/language_model.hpp
    include/subathon/desktop/timer_view_model.hpp
    include/subathon/desktop/timer_status_model.hpp
    include/subathon/desktop/timer_command_preview_model.hpp
    include/subathon/desktop/milestone_view_model.hpp
    include/subathon/desktop/milestone_setup_model.hpp
    include/subathon/desktop/review_model.hpp
    include/subathon/desktop/credited_model.hpp
    include/subathon/desktop/rates_model.hpp
    include/subathon/desktop/restore_model.hpp
    include/subathon/desktop/time_setup_model.hpp
    include/subathon/desktop/rules_setup_model.hpp
    include/subathon/desktop/milestone_track_model.hpp
    include/subathon/desktop/milestone_command_preview_model.hpp
    include/subathon/desktop/milestone_action_queue_model.hpp
    include/subathon/desktop/modifier_definition_model.hpp
    include/subathon/desktop/modifier_instance_model.hpp
    include/subathon/desktop/rule_editor_model.hpp
    include/subathon/desktop/rule_command_preview_model.hpp
    include/subathon/desktop/rule_simulation_inspector_model.hpp
    include/subathon/desktop/integration_status_model.hpp
    include/subathon/desktop/integration_policy_preview_model.hpp
    include/subathon/desktop/rate_status_model.hpp
    include/subathon/desktop/rate_command_preview_model.hpp
    src/negotiate_client.cpp
    src/connection_model.cpp
    src/login_model.cpp
    src/guided_setup_model.cpp
    src/guided_setup_json.hpp
    src/guided_setup_json.cpp
    src/provider_status_model.cpp
    src/provider_status_json.hpp
    src/provider_status_json.cpp
    src/owner_setup_model.cpp
    src/overlay_links_model.cpp
    src/overlay_links_json.hpp
    src/overlay_links_json.cpp
    src/elements_setup_model.cpp
    src/elements_setup_json.hpp
    src/elements_setup_json.cpp
    src/twitch_setup_model.cpp
    src/twitch_setup_json.hpp
    src/twitch_setup_json.cpp
    src/contribution_list_model.cpp
    src/contribution_command_preview_model.cpp
    src/appearance_model.cpp
    src/language_model.cpp
    src/http_json.hpp
    src/timer_lifecycle_json.hpp
    src/timer_lifecycle_json.cpp
    src/timer_view_model.cpp
    src/timer_status_model.cpp
    src/milestone_progress_json.hpp
    src/milestone_progress_json.cpp
    src/milestone_view_model.cpp
    src/milestone_setup_model.cpp
    src/review_model.cpp
    src/support_lines.hpp
    src/credited_model.cpp
    src/rates_model.cpp
    src/restore_model.cpp
    src/time_setup_model.cpp
    src/rules_setup_model.cpp
    src/rules_setup_json.hpp
    src/rules_setup_json.cpp
    src/milestone_track_model.cpp
    src/milestone_command_preview_model.cpp
    src/milestone_action_queue_model.cpp
    src/modifier_definition_model.cpp
    src/modifier_instance_model.cpp
    src/rule_editor_model.cpp
    src/rule_command_preview_model.cpp
    src/rule_simulation_inspector_model.cpp
    src/integration_status_model.cpp
    src/integration_policy_preview_model.cpp
    src/rate_status_model.cpp
    src/rate_command_preview_model.cpp
    src/timer_command_preview_model.cpp)
set_target_properties(subathon_desktop_client PROPERTIES AUTOMOC ON)
target_include_directories(subathon_desktop_client PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_desktop_client PUBLIC Qt6::Core)
subathon_target_options(subathon_desktop_client)
# Lets the QML type registrar see the client enums and their namespace.
qt_extract_metatypes(subathon_desktop_client)

# Catalogs: lrelease (Qt6::lrelease, build time only) compiles the tracked generated text of
# localization/messages.json, and the .qm files are embedded under :/i18n for LanguageModel.
# The tracked text itself is regenerated only by the translation-catalog-debug preset.
qt_add_lrelease(
    TS_FILES
        "${PROJECT_SOURCE_DIR}/localization/generated/qt/messages_en.ts"
        "${PROJECT_SOURCE_DIR}/localization/generated/qt/messages_de.ts"
    OPTIONS -fail-on-unfinished
    LRELEASE_TARGET subathon_desktop_catalogs
    QM_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/i18n"
    QM_FILES_OUTPUT_VARIABLE sbt_desktop_qm_files
    NO_GLOBAL_TARGET)
qt_add_resources(subathon_desktop_client subathon_desktop_catalogs
    PREFIX /i18n
    BASE "${CMAKE_CURRENT_BINARY_DIR}/i18n"
    FILES ${sbt_desktop_qm_files})

# Static QML module; consumers link subathon_desktop_shellplugin and import the plugin. The QML
# files are aliased to the module root so they see the module's C++ types (Connection).
foreach(sbt_qml ShellWindow ConnectionStatus AppearanceSelector LoginView ProviderView ProviderSteps
        RestoreView CreditsView RatesView
        OverlayLinksView TwitchSetupView ElementsView PasswordQuestion SideMenu
        NextMilestone MilestoneBar MilestoneList MilestoneSetupView ReviewView TimeSetupView RulesSetupView ServiceLines OrbitButton OrbitCard OrbitDial OrbitField OrbitGlow OrbitTones)
    set_source_files_properties(qml/${sbt_qml}.qml PROPERTIES QT_RESOURCE_ALIAS ${sbt_qml}.qml)
endforeach()
set_source_files_properties(qml/GuidedSetup.qml PROPERTIES QT_RESOURCE_ALIAS GuidedSetup.qml)
set_source_files_properties(qml/MilestoneView.qml PROPERTIES QT_RESOURCE_ALIAS MilestoneView.qml)
set_source_files_properties(qml/TimerView.qml PROPERTIES QT_RESOURCE_ALIAS TimerView.qml)
qt_add_library(subathon_desktop_shell STATIC)
set_target_properties(subathon_desktop_shell PROPERTIES AUTOMOC ON)
qt_add_qml_module(subathon_desktop_shell
    URI Subathon.Desktop
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES qml/ShellWindow.qml qml/ConnectionStatus.qml qml/AppearanceSelector.qml qml/LoginView.qml
              qml/GuidedSetup.qml
              qml/TimerView.qml
              qml/MilestoneView.qml qml/ProviderView.qml qml/ProviderSteps.qml
              qml/OverlayLinksView.qml qml/TwitchSetupView.qml qml/ElementsView.qml qml/SideMenu.qml
              qml/PasswordQuestion.qml
              qml/RestoreView.qml qml/CreditsView.qml qml/RatesView.qml
              qml/NextMilestone.qml qml/MilestoneBar.qml qml/MilestoneList.qml qml/ServiceLines.qml
              qml/TimeSetupView.qml qml/RulesSetupView.qml qml/MilestoneSetupView.qml qml/ReviewView.qml
              qml/OrbitButton.qml qml/OrbitCard.qml qml/OrbitDial.qml qml/OrbitField.qml
              qml/OrbitGlow.qml qml/OrbitTones.qml
    SOURCES src/qml_registration.hpp src/retranslation.hpp src/retranslation.cpp
            src/orbit_clipboard.hpp)
target_include_directories(subathon_desktop_shell PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(subathon_desktop_shell PUBLIC subathon_desktop_client Qt6::Gui Qt6::Qml Qt6::Quick)
subathon_target_options(subathon_desktop_shell)

# DESKTOP-001 keeps Qt Network and application composition outside the Core models.
find_package(Qt6 6.12 REQUIRED COMPONENTS Network)
add_library(subathon_desktop_runtime STATIC
    include/subathon/desktop/desktop_application.hpp
    include/subathon/desktop/http_transport.hpp
    src/desktop_application.cpp
    src/guided_setup_http.hpp
    src/milestone_http.hpp
    src/time_setup_http.hpp
    src/rules_setup_http.hpp
    src/provider_http.hpp
    src/overlay_links_http.hpp
    src/elements_setup_http.hpp
    src/twitch_setup_http.hpp
    src/sign_out_http.hpp
    src/http_transport.cpp)
set_target_properties(subathon_desktop_runtime PROPERTIES AUTOMOC ON)
target_link_libraries(subathon_desktop_runtime PUBLIC subathon_desktop_shell Qt6::Network)
subathon_target_options(subathon_desktop_runtime)

# The built-in font (#2049) with its licence: exactly these files, embedded under :/fonts. The sums
# are our own; THIRD_PARTY_NOTICES.md names the origin.
set(sbt_font_files)
foreach(sbt_pin IN ITEMS
        "NotoSans-Regular.ttf 621572 478c558ea716033cd60c03438f628dfa75694dcf6b5f6d505a2f05fd2b4f3823"
        "NotoSans-Bold.ttf 631484 1df075a380fc7cb898acf64c1f7b3b4dd780de3caa860178bf929de35817a913"
        "OFL.txt 4396 cee9892f9f0cc8fe882c9e9537ee6a89621d86ee7ceaf70b02e2b2b1c25c061a")
    separate_arguments(sbt_pin)
    list(GET sbt_pin 0 sbt_font)
    set(sbt_path "${PROJECT_SOURCE_DIR}/assets/fonts/noto-sans/${sbt_font}")
    file(SIZE "${sbt_path}" sbt_size)
    file(SHA256 "${sbt_path}" sbt_sum)
    if(NOT "${sbt_font};${sbt_size};${sbt_sum}" STREQUAL "${sbt_pin}")
        message(FATAL_ERROR "assets/fonts/noto-sans/${sbt_font} is not the pinned file")
    endif()
    list(APPEND sbt_font_files "${sbt_path}")
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${sbt_font_files})
qt_add_resources(subathon_desktop_runtime subathon_desktop_fonts
    PREFIX /fonts
    BASE "${PROJECT_SOURCE_DIR}/assets/fonts/noto-sans"
    FILES ${sbt_font_files})

# WIN32: no console window opens on Windows (#2055). It changes nothing on Linux.
add_executable(subathon_desktop WIN32 src/main.cpp)
set_target_properties(subathon_desktop PROPERTIES EXCLUDE_FROM_ALL FALSE)
target_link_libraries(subathon_desktop PRIVATE subathon_desktop_runtime subathon_desktop_shellplugin)
subathon_target_options(subathon_desktop)
