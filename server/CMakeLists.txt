# Framework-free services and their optional Qt SQL and network consumers.
add_library(subathon_receipt_intake STATIC src/receipt_intake.cpp)
target_include_directories(subathon_receipt_intake PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_receipt_intake PUBLIC subathon_core)
subathon_target_options(subathon_receipt_intake)

# #433: std-only scene content model, structural validator and draft service.
add_library(subathon_scene STATIC src/scene_document.cpp src/scene_drafts.cpp)
target_include_directories(subathon_scene PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_scene PUBLIC subathon_core)
subathon_target_options(subathon_scene)

add_library(subathon_contribution_evidence STATIC src/contribution_evidence.cpp)
target_include_directories(subathon_contribution_evidence PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_contribution_evidence PUBLIC subathon_contribution)
subathon_target_options(subathon_contribution_evidence)

# #832: the event announcement producer and its durable management owner above the storage port.
add_library(subathon_event_announcements STATIC
    src/event_announcement_producer.cpp src/event_announcement_service.cpp)
target_include_directories(subathon_event_announcements PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_event_announcements PUBLIC subathon_core)
subathon_target_options(subathon_event_announcements)

add_library(subathon_connector_lifecycle STATIC src/connector_lifecycle.cpp)
target_include_directories(subathon_connector_lifecycle PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_connector_lifecycle PUBLIC subathon_contribution)
subathon_target_options(subathon_connector_lifecycle)

# #1452: the pure login and owner-setup body decoders (std only; private headers in src).
add_library(subathon_auth_body_decoders STATIC
    src/auth_json_scan.cpp src/login_body_decoder.cpp src/owner_setup_body_decoder.cpp)
subathon_target_options(subathon_auth_body_decoders)

# #1280 (API-013-REG): the EG A1 server-private secret carrier (auth_secret_reply.hpp; std only).
add_library(subathon_auth_secret_reply STATIC src/auth_secret_reply.cpp)
subathon_target_options(subathon_auth_secret_reply)

if(TARGET subathon_exact_numeric)
    # STREAMELEMENTS-001/-002 (#369, #371): pure Astro adapter and payment capture; no Qt.
    add_library(subathon_streamelements_astro STATIC EXCLUDE_FROM_ALL src/streamelements_astro.cpp
        src/streamelements_payment.cpp)
    target_include_directories(subathon_streamelements_astro PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_streamelements_astro PUBLIC subathon_core PRIVATE subathon_exact_numeric)
    subathon_target_options(subathon_streamelements_astro)

    # STREAMELEMENTS-004 (#374): pure Astro session, reconnect and health; no Qt, no network.
    add_library(subathon_streamelements_astro_session STATIC EXCLUDE_FROM_ALL
        src/streamelements_astro_session.cpp)
    target_include_directories(subathon_streamelements_astro_session PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_streamelements_astro_session PUBLIC subathon_streamelements_astro)
    subathon_target_options(subathon_streamelements_astro_session)
endif()

# TWITCH-002 (#335): pure EventSub notification normalizer; no Qt, no network.
add_library(subathon_twitch_eventsub STATIC EXCLUDE_FROM_ALL src/twitch/eventsub.cpp)
target_include_directories(subathon_twitch_eventsub PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_twitch_eventsub PUBLIC subathon_core)
subathon_target_options(subathon_twitch_eventsub)

# TWITCH-005 (#341): pure EventSub session state machine and Helix create; no Qt, no network.
add_library(subathon_twitch_eventsub_session STATIC EXCLUDE_FROM_ALL src/twitch/eventsub_session.cpp)
target_include_directories(subathon_twitch_eventsub_session PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_twitch_eventsub_session PUBLIC subathon_twitch_eventsub)
subathon_target_options(subathon_twitch_eventsub_session)

# The explicit acceptance suite requires dependencies that ordinary builds may omit.
if(BUILD_TESTING AND SUBATHON_BUILD_FRANKFURTER_RATES_TESTS)
    if(NOT TARGET subathon_rate_overrides)
        message(FATAL_ERROR "Frankfurter acceptance requires Boost >= 1.83 for the Core rate model")
    endif()
    find_package(Qt6 6.12 REQUIRED COMPONENTS Core)
endif()

if(TARGET subathon_rate_overrides AND TARGET Qt6::Core)
    add_library(subathon_frankfurter_rates STATIC EXCLUDE_FROM_ALL src/frankfurter_rates.cpp)
    target_link_libraries(subathon_frankfurter_rates PUBLIC
        subathon_connector_lifecycle subathon_rate_overrides Qt6::Core
        PRIVATE subathon_valuation_snapshot_codec)
    subathon_target_options(subathon_frankfurter_rates)
endif()

if(TARGET subathon_rate_snapshots)
    add_library(subathon_exchange_rate_api STATIC EXCLUDE_FROM_ALL src/exchange_rate_api.cpp)
    target_include_directories(subathon_exchange_rate_api PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_exchange_rate_api PUBLIC subathon_rate_snapshots)
    subathon_target_options(subathon_exchange_rate_api)
endif()

if(TARGET subathon_rate_snapshots)
    add_library(subathon_open_exchange_rates STATIC EXCLUDE_FROM_ALL src/open_exchange_rates.cpp)
    target_include_directories(subathon_open_exchange_rates PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_open_exchange_rates PUBLIC subathon_rate_snapshots)
    subathon_target_options(subathon_open_exchange_rates)
endif()

add_library(subathon_scheduled_pause STATIC EXCLUDE_FROM_ALL src/scheduled_pause.cpp src/schedule_command.cpp)
target_include_directories(subathon_scheduled_pause PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(subathon_scheduled_pause PUBLIC
    subathon_recurring_schedule subathon_timer_lifecycle)
subathon_target_options(subathon_scheduled_pause)

if(TARGET subathon_modifier_stacking)
    add_library(subathon_modifier_stacking_handoff STATIC EXCLUDE_FROM_ALL src/modifier_stacking.cpp)
    target_include_directories(subathon_modifier_stacking_handoff
        PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include" PRIVATE "${PROJECT_SOURCE_DIR}/core/src")
    target_link_libraries(subathon_modifier_stacking_handoff PUBLIC subathon_modifier_stacking)
    subathon_target_options(subathon_modifier_stacking_handoff)
endif()

if(TARGET subathon_milestone_progression)
    add_library(subathon_milestone_timeline STATIC src/milestone_timeline.cpp)
    target_include_directories(subathon_milestone_timeline PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_milestone_timeline PUBLIC subathon_milestone_progression)
    subathon_target_options(subathon_milestone_timeline)
endif()

if(TARGET subathon_modifier_clock AND TARGET subathon_milestone_timeline)
    add_library(subathon_rule_simulator STATIC EXCLUDE_FROM_ALL src/rule_simulator.cpp)
    target_include_directories(subathon_rule_simulator PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_rule_simulator PUBLIC
        subathon_rule_actions subathon_application_plan subathon_modifier_stacking_handoff
        subathon_modifier_clock subathon_contribution subathon_refund_entitlement
        subathon_milestone_timeline subathon_timer_lifecycle subathon_time_debt
        subathon_pause_policy subathon_connector_lifecycle subathon_downtime_recovery
        subathon_core subathon_rule_selection subathon_milestone_progression subathon_rule_chain)
    subathon_target_options(subathon_rule_simulator)
endif()

# RATES-009: pure EVK1 retained codec helpers over the core pipeline (core/src).
if(TARGET subathon_exact_valuation)
    add_library(subathon_retained_exact_valuation STATIC EXCLUDE_FROM_ALL src/retained_exact_valuation.cpp)
    target_include_directories(subathon_retained_exact_valuation
        PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include" PRIVATE "${PROJECT_SOURCE_DIR}/core/src")
    target_link_libraries(subathon_retained_exact_valuation PUBLIC subathon_exact_valuation)
    subathon_target_options(subathon_retained_exact_valuation)
endif()

if(TARGET Sodium::Sodium)
    add_library(subathon_session_resolution STATIC
        src/session_resolution.cpp src/session_transport.cpp src/session_policy.cpp
        src/session_egress.cpp)
    target_include_directories(subathon_session_resolution PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_session_resolution PRIVATE Sodium::Sodium)
    subathon_target_options(subathon_session_resolution)

    add_library(subathon_password_hashing STATIC src/password_hashing.cpp)
    target_include_directories(subathon_password_hashing PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_password_hashing PRIVATE Sodium::Sodium)
    subathon_target_options(subathon_password_hashing)

    add_library(subathon_credential_record STATIC src/credential_record.cpp)
    target_include_directories(subathon_credential_record PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_credential_record PUBLIC subathon_connector_lifecycle PRIVATE Sodium::Sodium)
    subathon_target_options(subathon_credential_record)

    # #1593: writes and opens the encrypted backup file. No Qt, SQL or path. #1831 calls it.
    add_library(subathon_backup_envelope STATIC EXCLUDE_FROM_ALL src/backup_envelope.cpp)
    target_include_directories(subathon_backup_envelope PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_backup_envelope PRIVATE subathon_connector_lifecycle Sodium::Sodium)
    subathon_target_options(subathon_backup_envelope)

    # TWITCH-001 (#333): the Authorization service, its private wire layer (strict JSON reader,
    # validation classifier, codecs), guarded secret bytes and the TWA1 codec; no Qt, SQL or
    # network code.
    add_library(subathon_twitch_authorization STATIC EXCLUDE_FROM_ALL
        src/twitch_secret_bytes.cpp src/twitch_authorization_records.cpp
        src/twitch/wire.cpp src/twitch_authorization.cpp)
    target_include_directories(subathon_twitch_authorization PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_twitch_authorization PUBLIC subathon_connector_lifecycle PRIVATE Sodium::Sodium)
    subathon_target_options(subathon_twitch_authorization)

    # TWITCH-001c (#1118): the production twitch::HttpPort on Qt Network (QSslSocket, TLS through
    # the system OpenSSL backend) with a first-party HTTP/1.1 codec (advisor decision 1118.1).
    if(TARGET Qt6::Network)
        add_library(subathon_twitch_http STATIC EXCLUDE_FROM_ALL src/twitch/http_adapter.cpp)
        target_link_libraries(subathon_twitch_http PUBLIC subathon_twitch_authorization
            PRIVATE Qt6::Core Qt6::Network)
        subathon_target_options(subathon_twitch_http)
    endif()
endif()

# TWITCH-WS (#1347): the outbound TLS WebSocket client port on Qt WebSockets (owner decision
# DG = A), TLS through Qt Network's OpenSSL backend. No Sodium, SQL or session code.
if(TARGET Qt6::WebSockets AND TARGET Qt6::Network)
    add_library(subathon_websocket_client STATIC EXCLUDE_FROM_ALL src/websocket_client.cpp)
    target_include_directories(subathon_websocket_client PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_websocket_client PRIVATE Qt6::Core Qt6::Network Qt6::WebSockets)
    subathon_target_options(subathon_websocket_client)
endif()

if(TARGET Qt6::Core AND TARGET Qt6::Sql)
    add_library(subathon_sqlite_v22_catalog STATIC src/sqlite_v22_catalog.cpp)
    subathon_target_options(subathon_sqlite_v22_catalog)

    # Sealed v23 step data. The writer recognizes the v23 head from this leaf;
    # only the private rebuild owner applies it.
    add_library(subathon_sqlite_v23_step STATIC src/v23_executor/step_data.cpp)
    subathon_target_options(subathon_sqlite_v23_step)

    add_library(subathon_sqlite_catalog_inspection STATIC src/sqlite_catalog_inspection.cpp)
    target_include_directories(subathon_sqlite_catalog_inspection PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_catalog_inspection PRIVATE Qt6::Sql)
    subathon_target_options(subathon_sqlite_catalog_inspection)

    # Sealed successor literals (STORAGE-035, contract r5 §8 B1). Its only external
    # definitions are sqlite_successor_catalog() and check_successor_literals(); only
    # the test executable server_storage_035_fixture compiles it with the fixture macro.
    add_library(subathon_sqlite_successor_entries STATIC src/sqlite_successor_entries.cpp)
    target_include_directories(subathon_sqlite_successor_entries PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_successor_entries PRIVATE subathon_sqlite_v22_catalog
        subathon_sqlite_v23_step subathon_sqlite_catalog_inspection Qt6::Core)
    subathon_target_options(subathon_sqlite_successor_entries)

    add_library(subathon_sqlite_writer STATIC src/sqlite_writer.cpp)
    target_include_directories(subathon_sqlite_writer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_writer PUBLIC Qt6::Core Qt6::Sql
        PRIVATE subathon_sqlite_successor_entries subathon_sqlite_v22_catalog
            subathon_sqlite_v23_step subathon_sqlite_catalog_inspection)
    subathon_target_options(subathon_sqlite_writer)

    add_library(subathon_sqlite_scene_drafts STATIC src/sqlite_scene_drafts.cpp src/scene_draft_codec.cpp)
    target_link_libraries(subathon_sqlite_scene_drafts PUBLIC subathon_scene subathon_sqlite_writer)
    subathon_target_options(subathon_sqlite_scene_drafts)

    if(TARGET subathon_credential_record)
        add_library(subathon_credential_storage STATIC src/credential_storage.cpp)
        target_link_libraries(subathon_credential_storage PUBLIC
            subathon_credential_record subathon_sqlite_writer PRIVATE Sodium::Sodium)
        subathon_target_options(subathon_credential_storage)
    endif()

    # TWITCH-001 (#333): the #270-backed GrantStore (SqliteGrantStore) and its writer-outcome
    # mapping.
    if(TARGET subathon_twitch_authorization AND TARGET subathon_credential_storage)
        add_library(subathon_twitch_grant_store STATIC EXCLUDE_FROM_ALL
            src/twitch_store_outcome.cpp src/twitch_sqlite_grant_store.cpp)
        target_link_libraries(subathon_twitch_grant_store PUBLIC
            subathon_twitch_authorization subathon_credential_storage subathon_sqlite_writer)
        subathon_target_options(subathon_twitch_grant_store)
    endif()

    if(TARGET subathon_credential_storage AND TARGET subathon_rate_snapshots)
        add_library(subathon_rate_credentials STATIC src/rate_credentials.cpp)
        target_link_libraries(subathon_rate_credentials PUBLIC subathon_credential_storage
            PRIVATE Sodium::Sodium subathon_rate_snapshots)
        subathon_target_options(subathon_rate_credentials)
    endif()

    add_library(subathon_sqlite_migrations STATIC src/sqlite_migrations.cpp)
    target_include_directories(subathon_sqlite_migrations PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_migrations PUBLIC subathon_sqlite_writer Qt6::Core
        PRIVATE subathon_sqlite_v22_catalog subathon_sqlite_catalog_inspection)
    subathon_target_options(subathon_sqlite_migrations)

    add_library(subathon_sqlite_retained_context STATIC src/sqlite_retained_context.cpp)
    target_include_directories(subathon_sqlite_retained_context PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_retained_context PUBLIC subathon_sqlite_migrations Qt6::Core)
    subathon_target_options(subathon_sqlite_retained_context)

    add_library(subathon_sqlite_receipts STATIC src/sqlite_receipts.cpp)
    target_include_directories(subathon_sqlite_receipts PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_receipts PUBLIC subathon_sqlite_retained_context subathon_receipt_intake Qt6::Core)
    subathon_target_options(subathon_sqlite_receipts)

    add_library(subathon_sqlite_contributions STATIC
        src/sqlite_contributions.cpp
        src/sqlite_row_values.cpp)
    target_include_directories(subathon_sqlite_contributions PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_contributions PUBLIC subathon_sqlite_receipts subathon_contribution_evidence Qt6::Core)
    subathon_target_options(subathon_sqlite_contributions)
endif()

if(TARGET subathon_sqlite_contributions AND TARGET subathon_application_plan)
    add_library(subathon_sqlite_application_plans STATIC
        src/sqlite_application_plans.cpp src/sqlite_plan_valuation.cpp)
    target_include_directories(subathon_sqlite_application_plans PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_application_plans PUBLIC subathon_sqlite_contributions subathon_application_plan Qt6::Core
        PRIVATE subathon_retained_exact_valuation)
    subathon_target_options(subathon_sqlite_application_plans)

    add_library(subathon_sqlite_application_bundle STATIC
        src/sqlite_application_bundle.cpp
        src/sqlite_application_bundle_access.cpp
        src/sqlite_clock_follow.cpp)
    target_include_directories(subathon_sqlite_application_bundle PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_application_bundle PUBLIC subathon_sqlite_application_plans Qt6::Core
        PRIVATE subathon_retained_exact_valuation)
    subathon_target_options(subathon_sqlite_application_bundle)

    add_library(subathon_sqlite_application_holds STATIC src/sqlite_application_holds.cpp)
    target_include_directories(subathon_sqlite_application_holds PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_application_holds PUBLIC subathon_sqlite_application_bundle Qt6::Core)
    subathon_target_options(subathon_sqlite_application_holds)

    add_library(subathon_original_application_service STATIC
        src/application_service.cpp
        src/application_service_command.cpp)
    target_include_directories(subathon_original_application_service PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_original_application_service PUBLIC subathon_sqlite_application_holds subathon_exact_numeric subathon_time_debt subathon_timer_lifecycle Qt6::Core)
    subathon_target_options(subathon_original_application_service)

    # The initial-capture baseline supplies only reviewed inert declarations/markers.
    add_library(subathon_reference_capture_values STATIC src/reference_capture_values.cpp)
    target_include_directories(subathon_reference_capture_values PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_reference_capture_values PUBLIC subathon_original_application_service)
    subathon_target_options(subathon_reference_capture_values)

    add_library(subathon_sqlite_reference_capture STATIC src/sqlite_reference_capture.cpp)
    target_include_directories(subathon_sqlite_reference_capture PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_reference_capture PUBLIC
        subathon_reference_capture_values subathon_sqlite_application_holds)
    subathon_target_options(subathon_sqlite_reference_capture)

    # Physical account/session storage reuses the compiled additive migration prefix.
    add_library(subathon_sqlite_account_sessions STATIC src/sqlite_account_sessions.cpp)
    target_include_directories(subathon_sqlite_account_sessions PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_account_sessions PUBLIC subathon_sqlite_reference_capture)
    subathon_target_options(subathon_sqlite_account_sessions)

    if(TARGET subathon_session_resolution)
        add_library(subathon_session_lifecycle STATIC EXCLUDE_FROM_ALL src/session_lifecycle.cpp)
        target_link_libraries(subathon_session_lifecycle PUBLIC
            subathon_sqlite_account_sessions subathon_session_resolution subathon_core
            PRIVATE Sodium::Sodium)
        subathon_target_options(subathon_session_lifecycle)
    endif()

    add_library(subathon_current_catalog STATIC src/sqlite_permission_catalog.cpp src/sqlite_reference_catalog.cpp)
    target_link_libraries(subathon_current_catalog PUBLIC subathon_sqlite_account_sessions)
    subathon_target_options(subathon_current_catalog)

    add_library(subathon_sqlite_delivery_jobs STATIC src/delivery_jobs.cpp)
    target_include_directories(subathon_sqlite_delivery_jobs PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_delivery_jobs PUBLIC subathon_sqlite_application_bundle)
    subathon_target_options(subathon_sqlite_delivery_jobs)

    add_library(subathon_delivery_catalog STATIC src/sqlite_delivery_catalog.cpp)
    target_link_libraries(subathon_delivery_catalog PUBLIC subathon_current_catalog)
    subathon_target_options(subathon_delivery_catalog)

    if(TARGET subathon_milestone_timeline)
        add_library(subathon_sqlite_milestone_groups STATIC
            src/sqlite_milestone_groups.cpp src/milestone_group_decisions.cpp)
        target_include_directories(subathon_sqlite_milestone_groups PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
        target_link_libraries(subathon_sqlite_milestone_groups PUBLIC
            subathon_milestone_timeline subathon_sqlite_delivery_jobs subathon_delivery_catalog)
        subathon_target_options(subathon_sqlite_milestone_groups)

        if(TARGET subathon_modifier_activation)
            add_library(subathon_sqlite_modifier_activations STATIC EXCLUDE_FROM_ALL
                src/sqlite_modifier_activations.cpp)
            target_link_libraries(subathon_sqlite_modifier_activations PUBLIC
                subathon_sqlite_milestone_groups subathon_modifier_activation)
            subathon_target_options(subathon_sqlite_modifier_activations)

            if(TARGET subathon_modifier_stacking_handoff)
                add_library(subathon_modifier_capture STATIC EXCLUDE_FROM_ALL
                    src/modifier_capture.cpp src/modifier_capture_codec.cpp
                    src/modifier_recovery.cpp)
                target_include_directories(subathon_modifier_capture
                    PRIVATE "${PROJECT_SOURCE_DIR}/core/src")
                target_link_libraries(subathon_modifier_capture PUBLIC
                    subathon_modifier_stacking_handoff subathon_sqlite_modifier_activations
                    subathon_sqlite_application_plans subathon_modifier_clock)
                subathon_target_options(subathon_modifier_capture)
            endif()

            add_library(subathon_sqlite_financial_refunds STATIC
                src/sqlite_financial_refunds.cpp
                src/financial_refund_application.cpp)
            target_link_libraries(subathon_sqlite_financial_refunds
                PUBLIC subathon_sqlite_milestone_groups subathon_original_application_service
                PRIVATE subathon_refund_entitlement subathon_sqlite_modifier_activations)
            subathon_target_options(subathon_sqlite_financial_refunds)

            add_library(subathon_sqlite_credential_catalog STATIC src/sqlite_credential_catalog.cpp)
            target_link_libraries(subathon_sqlite_credential_catalog PUBLIC subathon_sqlite_financial_refunds)
            subathon_target_options(subathon_sqlite_credential_catalog)
        endif()
    endif()

    # Authoritative graph storage reuses the account prefix and pure permission validation.
    add_library(subathon_sqlite_permission_graph STATIC src/sqlite_permission_graph.cpp)
    target_include_directories(subathon_sqlite_permission_graph PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_permission_graph PUBLIC subathon_sqlite_account_sessions subathon_effective_permissions subathon_current_catalog)
    subathon_target_options(subathon_sqlite_permission_graph)
endif()

if(TARGET subathon_sqlite_credential_catalog AND TARGET subathon_sqlite_permission_graph
        AND TARGET subathon_valuation_snapshot_codec AND TARGET subathon_rate_overrides)
    add_library(subathon_sqlite_rate_overrides STATIC EXCLUDE_FROM_ALL src/sqlite_rate_overrides.cpp
        src/sqlite_history_day.cpp src/sqlite_rate_sync.cpp src/rate_sync.cpp)
    target_link_libraries(subathon_sqlite_rate_overrides PUBLIC
        subathon_sqlite_credential_catalog subathon_sqlite_permission_graph
        subathon_valuation_snapshot_codec subathon_rate_overrides
        PRIVATE subathon_frankfurter_rates)
    subathon_target_options(subathon_sqlite_rate_overrides)

    add_library(subathon_sqlite_milestone_target_edits STATIC EXCLUDE_FROM_ALL
        src/sqlite_milestone_target_edits.cpp)
    target_link_libraries(subathon_sqlite_milestone_target_edits
        PUBLIC subathon_sqlite_rate_overrides subathon_milestone_target_edits
            subathon_sqlite_modifier_activations)
    subathon_target_options(subathon_sqlite_milestone_target_edits)

    # API-036 (#944): the RCF1 arrival rule configuration codec and resolver live
    # with the intake entry points that record and check it.
    add_library(subathon_contribution_review STATIC EXCLUDE_FROM_ALL
        src/arrival_rule_configuration.cpp
        src/arrival_rule_configuration_resolve.cpp
        src/connector_intake_start.cpp
        src/connector_history_profile.cpp
        src/connector_intake_capture.cpp
        src/connector_intake_history.cpp
        src/connector_intake_live.cpp
        src/connector_intake_owner.cpp
        src/contribution_review.cpp
        src/sqlite_milestone_interruption.cpp
        src/sqlite_milestone_playback.cpp
        src/sqlite_connector_intake.cpp
        src/sqlite_connector_intake_read.cpp
        src/sqlite_connector_intake_history.cpp
        src/sqlite_connector_intake_page.cpp
        src/sqlite_connector_intake_receipt.cpp
        src/sqlite_connector_intake_holds.cpp
        src/sqlite_connector_intake_recovery.cpp
        src/intake_recovery_codec.cpp)
    target_link_libraries(subathon_contribution_review PUBLIC subathon_sqlite_milestone_target_edits
        subathon_rule_definition
        PRIVATE subathon_reference_capture_values subathon_modifier_capture)
    subathon_target_options(subathon_contribution_review)

    # TWITCH-005b (#1348): the Twitch EventSub intake profile, disjointness validator and
    # Event -> Item mapping; Qt intake types.
    add_library(subathon_twitch_intake STATIC EXCLUDE_FROM_ALL src/twitch/intake_profile.cpp)
    target_link_libraries(subathon_twitch_intake PUBLIC
        subathon_contribution_review subathon_twitch_eventsub)
    subathon_target_options(subathon_twitch_intake)

    # STREAMELEMENTS-004 (#374): the cut import and catch-up refuse (#1303); Qt intake types.
    add_library(subathon_streamelements_history_refusal STATIC EXCLUDE_FROM_ALL
        src/streamelements_history_refusal.cpp)
    target_link_libraries(subathon_streamelements_history_refusal PUBLIC subathon_contribution_review)
    subathon_target_options(subathon_streamelements_history_refusal)

    # #1078: the StreamElements Astro intake profile and Attempt -> Item mapping, fail closed
    # (1078.1-1078.3); Qt intake types.
    add_library(subathon_streamelements_intake STATIC EXCLUDE_FROM_ALL
        src/streamelements/intake_profile.cpp)
    # #1392: delivery and capture at the connector intake boundary.
    target_sources(subathon_streamelements_intake PRIVATE src/streamelements/hold_owner.cpp)
    target_link_libraries(subathon_streamelements_intake PUBLIC
        subathon_contribution_review subathon_streamelements_astro)
    subathon_target_options(subathon_streamelements_intake)

    add_library(subathon_sqlite_v23_rebuild_support STATIC EXCLUDE_FROM_ALL
        src/sqlite_clock_checkpoint.cpp
        src/v23_executor/fixture_bounds.cpp src/v23_executor/copy_comparison.cpp)
    target_link_libraries(subathon_sqlite_v23_rebuild_support PUBLIC
        subathon_contribution_review subathon_sqlite_v22_catalog subathon_sqlite_v23_step
        subathon_sqlite_catalog_inspection)
    subathon_target_options(subathon_sqlite_v23_rebuild_support)

    add_library(subathon_sqlite_v23_rebuild STATIC EXCLUDE_FROM_ALL src/sqlite_v23_rebuild.cpp)
    target_link_libraries(subathon_sqlite_v23_rebuild PRIVATE subathon_sqlite_v23_rebuild_support)
    subathon_target_options(subathon_sqlite_v23_rebuild)

    # The successor compiler and its private entry points (STORAGE-035, contract r5 §8 B1).
    add_library(subathon_sqlite_successor_advance STATIC EXCLUDE_FROM_ALL
        src/sqlite_successor_catalog.cpp)
    target_link_libraries(subathon_sqlite_successor_advance PUBLIC subathon_sqlite_v23_rebuild
        subathon_sqlite_migrations PRIVATE subathon_sqlite_successor_entries
            subathon_sqlite_v23_rebuild_support subathon_sqlite_catalog_inspection)
    subathon_target_options(subathon_sqlite_successor_advance)

    # RULES-007 (#776) part (a) and RULES-008 (#1026) part (b): the rule-chain host (advance,
    # startup, the §5 unit protocol and read-backs), its vN rows and documents, and the
    # acceptance-only ChainStoreAccess seam. The RCF1 codec is API-036's (contribution_review).
    add_library(subathon_rule_chain_state STATIC EXCLUDE_FROM_ALL src/rule_chain_host.cpp
        src/rule_chain_store.cpp src/rule_chain_codec.cpp src/rule_chain_store_access.cpp)
    target_include_directories(subathon_rule_chain_state PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_rule_chain_state PUBLIC subathon_rule_chain
        subathon_sqlite_writer subathon_sqlite_successor_advance subathon_contribution_review
        subathon_sqlite_receipts subathon_sqlite_retained_context subathon_sqlite_application_plans
        subathon_sqlite_delivery_jobs subathon_modifier_capture)
    subathon_target_options(subathon_rule_chain_state)
endif()

# RULES (#1113): the permission-graph AuthorityPort of the rule-chain host. It only reads the
# graph; the port is the header-only interface in rule_chain_state.hpp over the core rule chain.
if(TARGET subathon_sqlite_permission_graph AND TARGET subathon_rule_chain)
    add_library(subathon_rule_action_authority STATIC EXCLUDE_FROM_ALL src/rule_action_authority.cpp)
    target_link_libraries(subathon_rule_action_authority PUBLIC subathon_sqlite_permission_graph
        subathon_rule_chain)
    subathon_target_options(subathon_rule_action_authority)
endif()

# Current reference authority and finite selected historical reads.
if(TARGET subathon_sqlite_permission_graph AND TARGET subathon_session_resolution)
    add_library(subathon_sqlite_reference_authority STATIC src/sqlite_reference_authority.cpp)
    target_include_directories(subathon_sqlite_reference_authority PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_sqlite_reference_authority PUBLIC
        subathon_sqlite_permission_graph subathon_current_catalog subathon_session_resolution
        subathon_sqlite_reference_capture subathon_sqlite_application_bundle
        subathon_sqlite_application_holds subathon_original_application_service)
    subathon_target_options(subathon_sqlite_reference_authority)

    add_library(subathon_reference_application STATIC src/reference_application.cpp)
    target_include_directories(subathon_reference_application PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_reference_application PUBLIC
        subathon_reference_rule subathon_sqlite_reference_authority)
    subathon_target_options(subathon_reference_application)

    add_library(subathon_reference_intake STATIC
        src/reference_configuration.cpp src/reference_runtime.cpp src/reference_intake.cpp)
    target_link_libraries(subathon_reference_intake PUBLIC subathon_reference_application)
    subathon_target_options(subathon_reference_intake)
    # API-010 (#560): the reference.v1 negotiate processor, snapshot encoder and reply mapping;
    # pure, no host or network. The protected_route codec is defined with the API-004 libraries.
    add_library(subathon_reference_http STATIC EXCLUDE_FROM_ALL
        src/reference_negotiation.cpp src/reference_snapshot_http.cpp)
    target_link_libraries(subathon_reference_http PUBLIC subathon_reference_intake
        subathon_api_negotiation)
    target_link_libraries(subathon_reference_http PRIVATE subathon_server_file_json)
    subathon_target_options(subathon_reference_http)
endif()

# SESSION-018 (#1297): the admitted timer Start producer and the keyed recovery review
# authority echo. Both run read-only inside a caller-owned writer work.
if(TARGET subathon_sqlite_account_sessions AND TARGET subathon_session_resolution)
    add_library(subathon_timer_command_authority STATIC src/timer_command_authority.cpp)
    target_include_directories(subathon_timer_command_authority PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_timer_command_authority PUBLIC
        subathon_original_application_service subathon_sqlite_account_sessions
        subathon_session_resolution subathon_downtime_recovery)
    subathon_target_options(subathon_timer_command_authority)
endif()

# CONFIG (#1305): the MVP server file. Decode and validation, retention inside a caller-owned
# writer work and the production TimerStartSource. The RCF1 codec is API-036's.
if(TARGET subathon_timer_command_authority AND TARGET subathon_contribution_review)
    add_library(subathon_server_file_configuration STATIC EXCLUDE_FROM_ALL
        src/server_file_configuration.cpp)
    target_include_directories(subathon_server_file_configuration PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_server_file_configuration PUBLIC
        subathon_timer_command_authority subathon_contribution_review
        subathon_sqlite_retained_context subathon_rule_definition subathon_exact_numeric
        PRIVATE subathon_server_file_json subathon_rule_selection)
    subathon_target_options(subathon_server_file_configuration)
endif()

if(TARGET subathon_server_file_configuration AND TARGET subathon_sqlite_successor_advance)
    add_library(subathon_sqlite_snapshot STATIC EXCLUDE_FROM_ALL src/sqlite_snapshot.cpp)
    target_link_libraries(subathon_sqlite_snapshot PRIVATE subathon_sqlite_writer
        subathon_sqlite_successor_advance subathon_sqlite_catalog_inspection
        subathon_server_file_configuration)
    subathon_target_options(subathon_sqlite_snapshot)
endif()

if(TARGET subathon_rule_action_authority AND TARGET subathon_server_file_configuration
        AND TARGET subathon_sqlite_rate_overrides)
    add_library(subathon_combined_permissions STATIC EXCLUDE_FROM_ALL src/combined_permissions.cpp)
    target_link_libraries(subathon_combined_permissions PUBLIC subathon_rule_action_authority
        subathon_server_file_configuration PRIVATE subathon_sqlite_rate_overrides)
    subathon_target_options(subathon_combined_permissions)
endif()

# STORAGE-041 (#835): the keyed recovery store (admission, reload, wait write and resolution
# on the v22 slot), run as keyed-recovery works on the controlled writer.
if(TARGET subathon_sqlite_v23_rebuild_support AND TARGET subathon_original_application_service)
    add_library(subathon_keyed_recovery_store STATIC EXCLUDE_FROM_ALL src/keyed_recovery_store.cpp
        src/clock_head_move_p.cpp)
    target_include_directories(subathon_keyed_recovery_store PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_keyed_recovery_store PUBLIC
        subathon_sqlite_writer subathon_sqlite_application_bundle subathon_downtime_recovery
        PRIVATE subathon_original_application_service)
    subathon_target_options(subathon_keyed_recovery_store)

    # #836 STORAGE-003: the live clock store (heartbeat, Manual pause and normal-entry anchor
    # writes on the v22 slot), run as ordinary works on the controlled writer.
    add_library(subathon_live_clock_store STATIC EXCLUDE_FROM_ALL src/live_clock_store.cpp)
    target_include_directories(subathon_live_clock_store PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_live_clock_store PUBLIC
        subathon_keyed_recovery_store subathon_sqlite_writer subathon_sqlite_application_bundle
        subathon_downtime_recovery subathon_pause_policy subathon_timer_lifecycle
        PRIVATE subathon_original_application_service)
    subathon_target_options(subathon_live_clock_store)
endif()

# RULES-008c (#1121): the production ActionOwner of the rule-chain host for the server file's
# fixed deltas. It reads the application head inside the unit's work and writes nothing itself.
# #1336: it rebuilds the after-state's SAS1 with #836's codec in the keyed recovery store, so
# its block follows that store's.
if(TARGET subathon_rule_chain_state AND TARGET subathon_server_file_configuration
   AND TARGET subathon_keyed_recovery_store)
    add_library(subathon_rule_action_owner STATIC EXCLUDE_FROM_ALL src/rule_action_owner.cpp)
    target_link_libraries(subathon_rule_action_owner PUBLIC subathon_rule_chain_state
        subathon_server_file_configuration PRIVATE subathon_keyed_recovery_store)
    subathon_target_options(subathon_rule_action_owner)
endif()

# #1328 STORAGE-003b: the live clock runtime (cadence, hard-end wake, normal-entry anchor,
# projection and the RuleCreditClock adapter) on the writer's owner thread. It takes the sampler
# interface only (N17) and does not link subathon_reference_intake.
if(TARGET subathon_live_clock_store AND TARGET subathon_rule_action_owner
   AND TARGET subathon_reference_application)
    add_library(subathon_live_clock STATIC EXCLUDE_FROM_ALL src/live_clock.cpp)
    target_include_directories(subathon_live_clock PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_live_clock PUBLIC subathon_live_clock_store
        subathon_rule_action_owner subathon_reference_application Qt6::Core)
    subathon_target_options(subathon_live_clock)
endif()

if(TARGET subathon_twitch_intake AND TARGET subathon_rule_chain_state)
    add_library(subathon_rule_intake_handover STATIC EXCLUDE_FROM_ALL src/rule_intake_handover.cpp)
    target_link_libraries(subathon_rule_intake_handover PUBLIC subathon_twitch_intake
        subathon_rule_chain_state)
    subathon_target_options(subathon_rule_intake_handover)
endif()

# #318 STORAGE-003 (G834-1): the Start checkpoint stage, the production caller of W1 inside
# #1306's Start work. It derives W1's head, slot and root from the admitted Start and the live
# clock's Start observation, and commits nothing.
if(TARGET subathon_live_clock AND TARGET subathon_timer_command_authority)
    add_library(subathon_clock_start_checkpoint STATIC EXCLUDE_FROM_ALL
        src/clock_start_checkpoint.cpp)
    target_include_directories(subathon_clock_start_checkpoint PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_clock_start_checkpoint PUBLIC subathon_live_clock
        subathon_timer_command_authority)
    subathon_target_options(subathon_clock_start_checkpoint)
endif()

if(TARGET Drogon::Drogon)
    set(sbt_native_source "${CMAKE_CURRENT_SOURCE_DIR}/src/native_websocket_profile.cpp")
    if(sbt_bounded_http_successor)
        # The SDK seal owns this build copy; never compile it alongside the original.
        set(sbt_native_source "${sbt_drogon_root}/share/subathon-bounded-http-foundation/native_websocket_profile.cpp")
        file(READ "${sbt_profile_manifest}" sbt_successor_manifest)
        string(JSON sbt_native_sha GET "${sbt_successor_manifest}" first_party derived_sha256)
        file(SHA256 "${sbt_native_source}" sbt_actual_native_sha)
        if(NOT sbt_native_sha STREQUAL sbt_actual_native_sha)
            message(FATAL_ERROR "Successor native build-copy digest mismatch")
        endif()
    endif()
    add_library(subathon_native_websocket_profile STATIC "${sbt_native_source}")
    target_include_directories(subathon_native_websocket_profile PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_native_websocket_profile PRIVATE Drogon::Drogon)
    subathon_target_options(subathon_native_websocket_profile)
endif()

if(TARGET Drogon::Drogon AND TARGET Sodium::Sodium AND sbt_bounded_http_successor)
    # Successor component only: never link these definitions into the frozen NI target.
    # Shared pure preflight also guards the successor SDK adapter.
    add_library(subathon_bounded_http_storage OBJECT src/bounded_http_storage.cpp)
    target_include_directories(subathon_bounded_http_storage PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    subathon_target_options(subathon_bounded_http_storage)

    # Successor producer and SDK interfaces are reviewed together in the tier A cycle.
    # SESSION-010 S3 (#893): the ingress binding shares the adapter's private fence.
    add_library(subathon_bounded_http_development STATIC src/bounded_http_sdk_adapter.cpp
        src/account_capture_observer.cpp src/session_ingress.cpp
        $<TARGET_OBJECTS:subathon_bounded_http_storage>)
    set(sbt_account_seal "${sbt_drogon_root}/dependency-build.json")
    set(sbt_account_profile "${sbt_drogon_root}/share/subathon-bounded-http-foundation/manifest.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${sbt_account_seal}" "${sbt_account_profile}")
    file(SHA256 "${sbt_account_seal}" ACCOUNT_CAPTURE_ARTIFACT_SHA256)
    file(SHA256 "${sbt_account_profile}" ACCOUNT_CAPTURE_PROFILE_SHA256)
    file(READ "${sbt_account_seal}" sbt_account_seal_json)
    string(JSON sbt_account_seal_profile GET "${sbt_account_seal_json}" profile_manifest_sha256)
    if(NOT sbt_account_seal_profile STREQUAL ACCOUNT_CAPTURE_PROFILE_SHA256)
        message(FATAL_ERROR "Selected account producer seal/profile disagreement")
    endif()
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/account_capture_identity.hpp.in"
        "${CMAKE_CURRENT_BINARY_DIR}/account-capture-producer-private/account_capture_identity.hpp" @ONLY)
    target_include_directories(subathon_bounded_http_development PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/account-capture-producer-private")
    target_link_libraries(subathon_bounded_http_development PRIVATE Drogon::Drogon Sodium::Sodium
        subathon_session_resolution)
    target_include_directories(subathon_bounded_http_development PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    subathon_target_options(subathon_bounded_http_development)
endif()

# CONFIG's strict JSON reader (#1305), shared with API-004 (#284): one JSON reader (D8).
# API-004: the pure api.v1 negotiation processor and the overlay page server; no event loop,
# no SQL, no network. The host composes them as public routes.
if(TARGET Qt6::Core)
    add_library(subathon_server_file_json STATIC EXCLUDE_FROM_ALL src/server_file_json.cpp)
    target_link_libraries(subathon_server_file_json PUBLIC Qt6::Core)
    subathon_target_options(subathon_server_file_json)
    # #451: the tracked overlay pages (web/overlay/output) become byte arrays in
    # overlay_pages.inc, which overlay_assets.cpp serves; the server never runs Node.js.
    # A changed page reconfigures the build.
    set(_overlay_arrays "")
    foreach(_page IN ITEMS timer progress)
        set(_file "${PROJECT_SOURCE_DIR}/web/overlay/output/${_page}.html")
        if(NOT EXISTS "${_file}")
            message(FATAL_ERROR "Missing the tracked overlay page ${_file}")
        endif()
        file(SIZE "${_file}" _size)
        if(_size EQUAL 0)
            message(FATAL_ERROR "The tracked overlay page ${_file} is empty")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_file}")
        file(READ "${_file}" _hex HEX)
        string(REGEX REPLACE "(..)" "0x\\1," _bytes "${_hex}")
        string(APPEND _overlay_arrays "constexpr unsigned char ${_page}_page[] = {${_bytes}};\n")
    endforeach()
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/overlay_pages.inc"
        CONTENT "// Generated from web/overlay/output by server/CMakeLists.txt (#451).\n${_overlay_arrays}")
    add_library(subathon_api_negotiation STATIC EXCLUDE_FROM_ALL
        src/api_negotiation.cpp src/overlay_assets.cpp)
    target_include_directories(subathon_api_negotiation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
        PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_link_libraries(subathon_api_negotiation PRIVATE subathon_server_file_json)
    subathon_target_options(subathon_api_negotiation)
    # API-010 (#560): the protected_route command codec and in-flight gate; pure. The Drogon
    # transport uses it for composed command routes.
    add_library(subathon_protected_route STATIC EXCLUDE_FROM_ALL src/protected_route.cpp)
    target_link_libraries(subathon_protected_route PUBLIC subathon_api_negotiation)
    subathon_target_options(subathon_protected_route)
endif()

# API-002 (#280): the timer lifecycle routes' dispatcher and the Start admission with the work's
# own observation (gate G5); private header in src. #1306 composes them into the host.
if(TARGET subathon_clock_start_checkpoint AND TARGET subathon_server_file_configuration
   AND TARGET subathon_api_negotiation)
    add_library(subathon_timer_lifecycle_routes STATIC EXCLUDE_FROM_ALL
        src/timer_lifecycle_routes.cpp)
    target_include_directories(subathon_timer_lifecycle_routes PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(subathon_timer_lifecycle_routes PUBLIC subathon_clock_start_checkpoint
        subathon_server_file_configuration subathon_api_negotiation
        PRIVATE subathon_auth_body_decoders)
    subathon_target_options(subathon_timer_lifecycle_routes)
endif()

# APITEST-001 contains explicit unimplemented production pieces. The Qt baseline
# uses fake transport; the native child links the separate shipped Drogon adapter.
if(TARGET subathon_current_catalog AND TARGET subathon_native_websocket_profile)
    add_library(subathon_api_host STATIC
        src/api_host.cpp src/api_host_signal_linux.cpp src/api_host_elapsed_linux.cpp
        src/api_public_routes.cpp) # API-004 (#284): the public route composition
    target_include_directories(subathon_api_host PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(subathon_api_host PUBLIC
        subathon_sqlite_account_sessions subathon_native_websocket_profile subathon_api_negotiation
        Qt6::Core Threads::Threads PRIVATE subathon_current_catalog)
    subathon_target_options(subathon_api_host)
    # #1467 (EO A): production mode verifies the compiled successor head (api_host.hpp).
    if(TARGET subathon_sqlite_successor_advance)
        target_link_libraries(subathon_api_host PRIVATE subathon_sqlite_successor_advance)
        target_compile_definitions(subathon_api_host PRIVATE SUBATHON_API_HOST_PRODUCTION)
    endif()
    add_library(subathon_session_clock STATIC src/session_clock.cpp src/session_clock_host.cpp)
    target_link_libraries(subathon_session_clock PUBLIC subathon_api_host)
    subathon_target_options(subathon_session_clock)
    # API-010 (#560): the reference snapshot read unit and the protected_route dispatcher.
    if(TARGET subathon_reference_http)
        add_library(subathon_reference_http_host STATIC EXCLUDE_FROM_ALL
            src/reference_http_host.cpp)
        target_link_libraries(subathon_reference_http_host PUBLIC subathon_reference_http
            subathon_protected_route subathon_session_clock)
        subathon_target_options(subathon_reference_http_host)
    endif()
    # API-013 (#600): the host auth continuation; production composition links it with the
    # SESSION-010 policy. No test seam is compiled here (rebase R4, R600C-3).
    if(TARGET subathon_session_resolution AND TARGET Sodium::Sodium)
        add_library(subathon_api_host_auth STATIC src/api_host_auth.cpp)
        target_sources(subathon_api_host_auth PRIVATE src/auth_budget.cpp # SESSION-012 (#606)
            src/auth_budget_foundation.cpp)
        target_link_libraries(subathon_api_host_auth PUBLIC
            subathon_api_host subathon_session_clock subathon_session_resolution
            PRIVATE Sodium::Sodium subathon_session_lifecycle) # SESSION-002 Z1 take_work
        subathon_target_options(subathon_api_host_auth)
        # ACCESS-001 (#245): the M4 setup-code issuer, the M1 initial-owner pipeline and the
        # console adapter (docs/contracts/identity-enrollment-v1.md); #1306 composes them.
        # ACCESS-001b (#1401): the SQL identity producers on the v27 tables.
        # ACCESS-001c (#1409): P8/P10/P11 read and bootstrap the permission head.
        if(TARGET Qt6::Network)
            add_library(subathon_identity_enrollment STATIC EXCLUDE_FROM_ALL
                src/identity_enrollment.cpp src/identity_console.cpp src/identity_store.cpp)
            target_link_libraries(subathon_identity_enrollment PUBLIC
                subathon_api_host_auth subathon_enrollment_codes Qt6::Core Qt6::Network
                PRIVATE subathon_password_hashing Sodium::Sodium)
            target_link_libraries(subathon_identity_enrollment PRIVATE
                subathon_sqlite_permission_graph)
            subathon_target_options(subathon_identity_enrollment)
        endif()
        # ACCESS-008 (#585): the local-login owner of the sign_in purpose (local_login.hpp);
        # #1306 composes it into AuthHost.
        add_library(subathon_local_login STATIC EXCLUDE_FROM_ALL src/local_login.cpp)
        target_link_libraries(subathon_local_login PUBLIC subathon_api_host_auth
            subathon_password_hashing Qt6::Core PRIVATE Sodium::Sodium)
        subathon_target_options(subathon_local_login)
    endif()
endif()

# #1375: the StreamElements JWT console and its CLI client (src/streamelements_console.hpp,
# rows S1-S9); #1306 composes it.
if(TARGET subathon_credential_storage AND TARGET Qt6::Network AND TARGET Sodium::Sodium)
    add_library(subathon_streamelements_console STATIC EXCLUDE_FROM_ALL
        src/streamelements_console.cpp)
    target_link_libraries(subathon_streamelements_console PUBLIC
        subathon_credential_storage Qt6::Core Qt6::Network PRIVATE Sodium::Sodium)
    subathon_target_options(subathon_streamelements_console)
endif()

# #977: the Twitch console and its CLI client (src/twitch_console.hpp, rows T1-T9); #1306
# composes it.
if(TARGET subathon_twitch_authorization AND TARGET Qt6::Network AND TARGET Sodium::Sodium)
    add_library(subathon_twitch_console STATIC EXCLUDE_FROM_ALL src/twitch_console.cpp)
    target_link_libraries(subathon_twitch_console PUBLIC
        subathon_twitch_authorization Qt6::Core Qt6::Network PRIVATE Sodium::Sodium)
    subathon_target_options(subathon_twitch_console)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET subathon_sqlite_permission_graph
        AND TARGET subathon_session_resolution)
    find_package(Threads REQUIRED)
    add_library(subathon_diagnostics STATIC
        src/diagnostics_authority.cpp src/diagnostics_export.cpp
        src/diagnostics_json.cpp src/diagnostics_log.cpp)
    target_link_libraries(subathon_diagnostics PUBLIC
        subathon_connector_lifecycle subathon_sqlite_receipts subathon_sqlite_permission_graph
        subathon_session_resolution PRIVATE Threads::Threads)
    target_compile_definitions(subathon_diagnostics PRIVATE
        SUBATHON_DIAGNOSTICS_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        SUBATHON_DIAGNOSTICS_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        SUBATHON_DIAGNOSTICS_VERSION_PATCH=${PROJECT_VERSION_PATCH})
    subathon_target_options(subathon_diagnostics)
endif()

if(TARGET Qt6::Core AND TARGET subathon_bounded_http_development)
    add_library(subathon_session_host STATIC src/session_host.cpp)
    target_link_libraries(subathon_session_host PRIVATE Qt6::Core
        subathon_bounded_http_development subathon_session_resolution)
    subathon_target_options(subathon_session_host)
endif()

if(TARGET subathon_api_host AND TARGET subathon_bounded_http_development)
    add_library(subathon_api_host_drogon STATIC src/api_host_drogon.cpp src/session_access.cpp
        src/overlay_transport.cpp)
    target_link_libraries(subathon_api_host_drogon PUBLIC subathon_api_host PRIVATE Drogon::Drogon subathon_bounded_http_development subathon_session_host
        subathon_session_resolution)
    target_compile_definitions(subathon_api_host_drogon PRIVATE QT_NO_KEYWORDS)
    subathon_target_options(subathon_api_host_drogon)
    # API-010 (#560): composed protected command routes (protected_commands.hpp).
    target_sources(subathon_api_host_drogon PRIVATE src/protected_commands.cpp)
    target_link_libraries(subathon_api_host_drogon PUBLIC subathon_protected_route)
    # #1280: the AUTH routes' secret carrier, written on the peer's IO owner (auth_transport.hpp).
    target_link_libraries(subathon_api_host_drogon PRIVATE subathon_auth_secret_reply)
endif()

# #1280 (API-013-REG) part B: the AUTH routes, their decoders and the production login issue
# parts (auth_routes.hpp, auth_route_decoders.hpp, auth_login_parts.hpp); #1429 composes them.
if(TARGET subathon_api_host_drogon AND TARGET subathon_identity_enrollment
        AND TARGET subathon_local_login AND TARGET subathon_session_lifecycle)
    add_library(subathon_auth_routes STATIC EXCLUDE_FROM_ALL src/auth_routes.cpp
        src/auth_route_decoders.cpp src/auth_login_parts.cpp)
    target_include_directories(subathon_auth_routes PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(subathon_auth_routes PUBLIC subathon_api_host_drogon
        subathon_api_host_auth subathon_identity_enrollment subathon_local_login
        subathon_session_lifecycle subathon_sqlite_account_sessions
        PRIVATE subathon_auth_body_decoders subathon_auth_secret_reply)
    target_compile_definitions(subathon_auth_routes PRIVATE QT_NO_KEYWORDS)
    subathon_target_options(subathon_auth_routes)
endif()

# #1463: protected POST command routes and the logout route (protected_post.hpp,
# logout_route.hpp); #1306 and #1429 compose them.
if(TARGET subathon_auth_routes AND TARGET subathon_session_clock)
    add_library(subathon_protected_post STATIC EXCLUDE_FROM_ALL src/protected_post.cpp
        src/logout_route.cpp)
    target_link_libraries(subathon_protected_post PUBLIC subathon_auth_routes
        subathon_session_clock subathon_auth_body_decoders)
    target_link_libraries(subathon_protected_post PRIVATE Sodium::Sodium) # logout revisions
    target_compile_definitions(subathon_protected_post PRIVATE QT_NO_KEYWORDS)
    subathon_target_options(subathon_protected_post)
endif()

# API-009a (#1464): Qt owner-loop composition, independent of the native Host.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET subathon_live_clock
   AND TARGET subathon_sqlite_successor_advance AND TARGET subathon_reference_intake)
    add_library(subathon_server_program STATIC EXCLUDE_FROM_ALL src/program/program.cpp)
    target_include_directories(subathon_server_program PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(subathon_server_program PUBLIC subathon_live_clock
        subathon_server_file_configuration subathon_sqlite_successor_advance
        subathon_sqlite_account_sessions subathon_reference_intake)
    target_sources(subathon_server_program PRIVATE src/program/startup.cpp src/overlay_grants.cpp
        src/program/setup_sections.cpp src/program/live_rules.cpp
        src/program/backup_key.cpp src/program/backup_make.cpp src/program/backup_public_key.cpp
        src/program/backup_check.cpp src/program/backup_read.cpp src/program/backup_request.cpp
        src/program/restore_operation.cpp src/program/unfinished_copy.cpp
        src/program/restore_command.cpp
        src/program/backup_schedule.cpp src/program/backup_inside.cpp src/program/restore.cpp)
    target_link_libraries(subathon_server_program PRIVATE Sodium::Sodium subathon_sqlite_snapshot
        subathon_credential_storage subathon_backup_envelope)
    subathon_target_options(subathon_server_program)

    add_executable(subathon_server EXCLUDE_FROM_ALL src/program/main.cpp)
    target_link_libraries(subathon_server PRIVATE subathon_server_program)
    set_target_properties(subathon_server PROPERTIES OUTPUT_NAME subathon-server)
    subathon_target_options(subathon_server)
endif()

# #1815: the automatic exchange rates (program/rate_runner.hpp).
if(TARGET subathon_server_program AND TARGET subathon_sqlite_rate_overrides
        AND TARGET subathon_twitch_http)
    add_library(subathon_server_rates STATIC EXCLUDE_FROM_ALL src/program/rate_runner.cpp)
    target_link_libraries(subathon_server_rates PUBLIC subathon_server_program
        subathon_sqlite_rate_overrides subathon_frankfurter_rates subathon_twitch_http)
    subathon_target_options(subathon_server_rates)
endif()

# #1468 (API-009a-3): the program's first Start, timer family ports and provider gate
# (program/timer_ports.hpp).
if(TARGET subathon_server_program AND TARGET subathon_timer_lifecycle_routes
        AND TARGET subathon_combined_permissions)
    add_library(subathon_server_timer_ports STATIC EXCLUDE_FROM_ALL src/program/timer_ports.cpp
        src/program/timer_adjustment.cpp src/program/timer_adjustment_record.cpp
        src/program/timer_limits.cpp src/program/restore_review.cpp)
    target_link_libraries(subathon_server_timer_ports PUBLIC subathon_server_program
        subathon_timer_lifecycle_routes PRIVATE subathon_combined_permissions Sodium::Sodium
        subathon_sqlite_milestone_target_edits subathon_server_milestones)
    subathon_target_options(subathon_server_timer_ports)

    # #1331. The Qt intake and native Host share the committed projection.
    add_library(subathon_server_milestones STATIC EXCLUDE_FROM_ALL
        src/program/milestone_read.cpp src/program/milestone_reply.cpp)
    target_link_libraries(subathon_server_milestones PUBLIC subathon_server_program
        subathon_milestone_progression subathon_api_negotiation
        PRIVATE subathon_sqlite_milestone_target_edits)
    subathon_target_options(subathon_server_milestones)
endif()

# #445: publish and restore of a scene. No route uses it yet.
if(TARGET subathon_server_milestones AND TARGET subathon_sqlite_scene_drafts)
    add_library(subathon_server_scenes STATIC EXCLUDE_FROM_ALL
        src/program/scene_publication.cpp src/scene_freeze.cpp)
    target_link_libraries(subathon_server_scenes PUBLIC subathon_server_milestones
        subathon_sqlite_scene_drafts PRIVATE subathon_combined_permissions Sodium::Sodium)
    subathon_target_options(subathon_server_scenes)
endif()

option(SUBATHON_TWITCH_OBSERVER "Log Twitch EventSub observer codes" OFF)
if(SUBATHON_TWITCH_OBSERVER AND SUBATHON_BUILD_TWITCH_007_TESTS)
    message(FATAL_ERROR "Twitch observer tests need the default intake archive")
endif()
if(SUBATHON_TWITCH_OBSERVER AND SUBATHON_STREAMELEMENTS_OBSERVER)
    message(FATAL_ERROR "Select only one provider observer")
endif()

option(SUBATHON_STREAMELEMENTS_OBSERVER "Log StreamElements observer codes" OFF)
if(SUBATHON_STREAMELEMENTS_OBSERVER AND SUBATHON_BUILD_STREAMELEMENTS_005_TESTS)
    message(FATAL_ERROR "Observer tests need the default intake archive")
endif()

# #1469. Outbound transports are supplied by the caller.
if(TARGET subathon_server_timer_ports AND TARGET subathon_rule_intake_handover
        AND TARGET subathon_twitch_authorization AND TARGET subathon_twitch_eventsub_session
        AND TARGET subathon_sqlite_milestone_groups)
    add_library(subathon_server_intake STATIC EXCLUDE_FROM_ALL
        src/program/rule_ports.cpp src/program/progress.cpp src/program/twitch.cpp)
    target_sources(subathon_server_intake PRIVATE
        src/program/intake.cpp src/program/streamelements.cpp
        src/program/management_authority.cpp src/program/review_service.cpp
        src/program/review_reply.cpp)
    target_link_libraries(subathon_server_intake PUBLIC subathon_streamelements_astro_session
        subathon_streamelements_intake subathon_credential_storage)
    target_link_libraries(subathon_server_intake PUBLIC subathon_server_timer_ports
        subathon_rule_intake_handover subathon_twitch_authorization
        subathon_twitch_eventsub_session PRIVATE subathon_sqlite_milestone_groups
        subathon_sqlite_milestone_target_edits subathon_sqlite_financial_refunds
        subathon_combined_permissions subathon_rule_action_owner)
    if(SUBATHON_TWITCH_OBSERVER)
        target_compile_definitions(subathon_server_intake PRIVATE SUBATHON_TWITCH_OBSERVER)
        target_sources(subathon_server_intake PRIVATE src/program/twitch_observer.cpp)
    endif()
    if(SUBATHON_STREAMELEMENTS_OBSERVER)
        target_compile_definitions(subathon_server_intake PRIVATE SUBATHON_STREAMELEMENTS_OBSERVER)
        target_sources(subathon_server_intake PRIVATE src/program/streamelements_observer.cpp)
    endif()
    target_link_libraries(subathon_server_intake PRIVATE Sodium::Sodium)
    target_link_libraries(subathon_server_intake PRIVATE subathon_server_milestones)
    subathon_target_options(subathon_server_intake)
endif()

# #1467 (EO A): the production Host composition on the program's writer (program/host.hpp).
# #1468: it composes the timer family (subathon_server_timer_ports, subathon_protected_post).
if(TARGET subathon_server_program AND TARGET subathon_auth_routes
        AND TARGET subathon_combined_permissions AND TARGET subathon_session_clock
        AND TARGET subathon_server_timer_ports AND TARGET subathon_protected_post)
    add_library(subathon_server_host STATIC EXCLUDE_FROM_ALL src/program/host.cpp
        src/program/deployment.cpp src/overlay_console.cpp src/program/overlay_read.cpp
        src/program/overlay_links.cpp)
    target_sources(subathon_server_host PRIVATE src/program/setup_status.cpp src/program/setup_trial.cpp
        src/program/provider_status.cpp src/program/twitch_setup.cpp
        src/program/streamelements_setup.cpp src/program/review_routes.cpp
        src/program/setup_time.cpp src/program/setup_rules.cpp src/program/rule_draft.cpp
        src/program/setup_milestones.cpp src/program/streamelements_check.cpp
        src/program/backup_routes.cpp src/program/restore_routes.cpp
        src/program/adjustment_http.cpp src/program/rate_routes.cpp)
    target_include_directories(subathon_server_host PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/account-capture-producer-private")
    target_link_libraries(subathon_server_host PUBLIC subathon_server_program
        subathon_auth_routes subathon_api_host_drogon subathon_api_host_auth
        subathon_identity_enrollment subathon_server_timer_ports subathon_protected_post
        PRIVATE subathon_combined_permissions
        subathon_session_clock subathon_session_host subathon_session_resolution Sodium::Sodium)
    target_compile_definitions(subathon_server_host PRIVATE QT_NO_KEYWORDS)
    target_link_libraries(subathon_server_host PRIVATE subathon_server_milestones
        subathon_rule_simulator subathon_auth_body_decoders subathon_server_file_json
        subathon_streamelements_astro_session subathon_server_rates)
    subathon_target_options(subathon_server_host)
    # The process entry serves through this composition where it exists (main.cpp).
    target_link_libraries(subathon_server PRIVATE subathon_server_host subathon_server_rates)
    target_compile_definitions(subathon_server PRIVATE SUBATHON_SERVER_HOST)
    configure_file("${PROJECT_SOURCE_DIR}/deploy/native/deployment.release.in"
        "${CMAKE_CURRENT_BINARY_DIR}/deployment.release" @ONLY NEWLINE_STYLE UNIX)
    if(TARGET subathon_server_intake AND TARGET subathon_websocket_client
            AND TARGET subathon_twitch_http)
        # Keep native network adapters out of the controlled Qt suites.
        target_sources(subathon_server_intake PRIVATE src/program/consoles.cpp
            src/program/streamelements_audit.cpp)
        target_link_libraries(subathon_server_intake PRIVATE subathon_streamelements_console
            subathon_twitch_console subathon_twitch_grant_store subathon_session_clock)
        target_link_libraries(subathon_server PRIVATE subathon_server_intake
            subathon_websocket_client subathon_twitch_http)
        target_compile_definitions(subathon_server PRIVATE SUBATHON_SERVER_PROVIDERS)
    endif()
endif()

if(TARGET subathon_reference_intake AND TARGET subathon_password_hashing)
    add_executable(subathon_dev_server dev/main.cpp dev/development_setup.cpp)
    target_link_libraries(subathon_dev_server PRIVATE subathon_reference_intake subathon_password_hashing)
    set_target_properties(subathon_dev_server PROPERTIES OUTPUT_NAME subathon-dev-server)
    # #738 (K18): the development server keeps the stores of its early list. It compiles the leaf with
    # the plain list, ahead of the archives, also with BUILD_TESTING=OFF.
    set(plain_catalog "${PROJECT_SOURCE_DIR}/tests/qt/storage_035/plain")
    target_sources(subathon_dev_server PRIVATE src/sqlite_successor_entries.cpp
        "${plain_catalog}/successor_fixture_entries.inc")
    target_compile_definitions(subathon_dev_server PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
    target_include_directories(subathon_dev_server BEFORE PRIVATE "${plain_catalog}")
    subathon_target_options(subathon_dev_server)
endif()
