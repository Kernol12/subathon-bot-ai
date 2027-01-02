# SPDX-License-Identifier: GPL-3.0-or-later

# Each structural runner receives exactly this checkpoint owner variant. Do not
# also link an ordinary copy, including the v23 rebuild target.
add_library(subathon_storage_003_fixture_owner OBJECT
    "${PROJECT_SOURCE_DIR}/server/src/sqlite_clock_checkpoint.cpp")
target_compile_definitions(subathon_storage_003_fixture_owner PRIVATE
    SUBATHON_STORAGE_003_CONSTRAINT_TEST_ACCESS)
target_link_libraries(subathon_storage_003_fixture_owner PRIVATE
    subathon_sqlite_application_bundle)
subathon_target_options(subathon_storage_003_fixture_owner)

foreach(case catalog writer)
    subathon_add_qt_suite(server_storage_003_stage1_${case}
        NAME storage-003-${case} SOURCES ${case}_tests.cpp
        LIBRARIES subathon_storage_003_fixture_owner subathon_contribution_review
        LABELS "storage-003;acceptance;qt;server;intentional-red" TIMEOUT 240)
endforeach()

subathon_add_qt_suite(server_storage_003_w1_open_admission
    NAME storage-003-w1-open-admission SOURCES w1_open_admission_tests.cpp
    LIBRARIES subathon_storage_003_fixture_owner subathon_contribution_review
    LABELS "storage-003-w1-open-admission;acceptance;qt;server;intentional-red" TIMEOUT 240)

subathon_add_qt_suite(server_storage_003_w1_admission_supplement
    NAME storage-003-w1-admission-supplement SOURCES w1_admission_supplement_tests.cpp
    LIBRARIES subathon_storage_003_fixture_owner subathon_contribution_review
    LABELS "storage-003-w1-admission-supplement;acceptance;qt;server;intentional-red" TIMEOUT 240)

# Compile the same assertions into a complete runner for the implemented scope.
# The full runner retains w1RuntimeRecipeDenials for its later stage.
subathon_add_qt_suite(server_storage_003_w1_writer
    NAME storage-003-w1-writer SOURCES writer_tests.cpp
    LIBRARIES subathon_storage_003_fixture_owner subathon_contribution_review
    LABELS "storage-003-w1-writer;acceptance;qt;server" TIMEOUT 240)
target_compile_definitions(server_storage_003_w1_writer PRIVATE
    SUBATHON_STORAGE_003_IMPLEMENTED_W1)

# #738: a program on the domain list (release_store.hpp). The admission suites ask its guard, whose
# archives hold an ordinary checkpoint owner too. The fixture owner defines every symbol of it, so
# the linker never extracts that member.
function(storage_003_on_release)
    foreach(target IN LISTS ARGN)
        subathon_link_domain_catalog(${target})
        target_include_directories(${target} PRIVATE
            "${PROJECT_SOURCE_DIR}/server/src" "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
    endforeach()
endfunction()
storage_003_on_release(server_storage_003_stage1_writer server_storage_003_w1_writer
    server_storage_003_w1_open_admission server_storage_003_w1_admission_supplement)
foreach(target server_storage_003_w1_open_admission server_storage_003_w1_admission_supplement)
    target_link_libraries(${target} PRIVATE subathon_sqlite_successor_advance)
endforeach()

option(SUBATHON_BUILD_STORAGE_033_STAGE1 "Build the STORAGE-033 local acceptance baseline" OFF)
if(SUBATHON_BUILD_STORAGE_033_STAGE1)
    subathon_add_qt_suite(server_storage_033_stage1
        NAME storage-033-stage1 SOURCES ../storage_033/writer_policy_tests.cpp
        LIBRARIES subathon_storage_003_fixture_owner subathon_contribution_review
        LABELS "storage-033;acceptance;qt;server;intentional-red" TIMEOUT 240)
    storage_003_on_release(server_storage_033_stage1)
endif()

option(SUBATHON_BUILD_STORAGE_033_LEXER_TESTS "Build local STORAGE-033 lexer unit tests" OFF)
if(SUBATHON_BUILD_STORAGE_033_LEXER_TESTS)
    subathon_add_qt_suite(server_storage_033_writer_lexer
        NAME storage-033-writer-lexer SOURCES ../storage_033/writer_lexer_tests.cpp
        LIBRARIES subathon_sqlite_writer LABELS "storage-033-lexer;qt;server")
endif()

# #834 W2–W4 runner, default OFF under the Stage 1 gate; the Qt SQL CI job
# enables it. It links exactly one checkpoint owner variant, which also carries
# the test-only owner arm entries.
# The fixture service objects define every symbol of the ordinary service
# archive, so the linker never extracts an ordinary service member here.
option(SUBATHON_BUILD_STORAGE_003_W2_W5 "Build the reviewed STORAGE-032 W2–W4 runner" OFF)
if(SUBATHON_BUILD_STORAGE_003_W2_W5)
    add_library(subathon_storage_003_w2_w4_owner OBJECT
        "${PROJECT_SOURCE_DIR}/server/src/sqlite_clock_checkpoint.cpp")
    target_compile_definitions(subathon_storage_003_w2_w4_owner PRIVATE
        SUBATHON_STORAGE_003_CONSTRAINT_TEST_ACCESS SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS)
    target_link_libraries(subathon_storage_003_w2_w4_owner PRIVATE
        subathon_sqlite_application_bundle)
    subathon_target_options(subathon_storage_003_w2_w4_owner)

    add_library(subathon_storage_003_w2_w4_service OBJECT
        "${PROJECT_SOURCE_DIR}/server/src/application_service.cpp"
        "${PROJECT_SOURCE_DIR}/server/src/application_service_command.cpp")
    target_compile_definitions(subathon_storage_003_w2_w4_service PRIVATE
        SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS)
    target_link_libraries(subathon_storage_003_w2_w4_service PRIVATE
        subathon_sqlite_application_holds subathon_exact_numeric subathon_time_debt
        subathon_timer_lifecycle Qt6::Core)
    subathon_target_options(subathon_storage_003_w2_w4_service)

    # The r2 fixture writer variant: the same writer source with the
    # acceptance-only settlement, identity and idle accessors that the arms
    # read. It defines every symbol of the one-member ordinary writer archive,
    # so the linker never extracts the ordinary writer here, and the ordinary
    # writer object carries none of these accessors.
    add_library(subathon_storage_003_w2_w4_writer OBJECT
        "${PROJECT_SOURCE_DIR}/server/src/sqlite_writer.cpp")
    target_compile_definitions(subathon_storage_003_w2_w4_writer PRIVATE
        SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS)
    target_include_directories(subathon_storage_003_w2_w4_writer PRIVATE
        "${PROJECT_SOURCE_DIR}/server/include")
    target_link_libraries(subathon_storage_003_w2_w4_writer PRIVATE Qt6::Core Qt6::Sql
        subathon_sqlite_successor_entries subathon_sqlite_v22_catalog subathon_sqlite_v23_step
        subathon_sqlite_catalog_inspection)
    subathon_target_options(subathon_storage_003_w2_w4_writer)

    subathon_add_qt_suite(server_storage_003_w2_w4
        NAME storage-003-w2-w4 SOURCES w2_w4_tests.cpp
        LIBRARIES subathon_storage_003_w2_w4_owner subathon_storage_003_w2_w4_service
            subathon_storage_003_w2_w4_writer subathon_contribution_review
        LABELS "storage-003-w2-w4;acceptance;qt;server" TIMEOUT 240)

    # #834 implementation tests (fix round 2): fail-closed probes on edited
    # stopped stores, linked exactly like the frozen W2–W4 runner.
    subathon_add_qt_suite(server_storage_003_w2_w4_probes
        NAME storage-003-w2-w4-probes SOURCES w2_w4_probe_tests.cpp
        LIBRARIES subathon_storage_003_w2_w4_owner subathon_storage_003_w2_w4_service
            subathon_storage_003_w2_w4_writer subathon_contribution_review
        LABELS "storage-003-w2-w4;acceptance;qt;server" TIMEOUT 240)

    storage_003_on_release(server_storage_003_w2_w4 server_storage_003_w2_w4_probes)

    # #949: every direct head writer follows the clock slot at v22+; the Qt SQL CI job runs
    # it. It reuses STORAGE-036's populated stores and STORAGE-035's
    # successor advance, linked like storage-036-readers (tests/qt/CMakeLists.txt:525-541).
    if(NOT SUBATHON_BUILD_STORAGE_021_STAGE1 OR NOT SUBATHON_BUILD_STORAGE_027_STAGE1
       OR NOT SUBATHON_BUILD_STORAGE_035_STAGE1)
        message(FATAL_ERROR
            "The #949 head-writer runner requires the STORAGE-021, -027 and -035 stage options")
    endif()
    # #949 H2-r (R949T2-5): the refund writer source with the acceptance-only recording at the
    # financial acceptance's real readback call. It defines every symbol of its ordinary archive
    # member, so the linker never extracts the ordinary sqlite_financial_refunds object here, and
    # that ordinary object carries no recording.
    add_library(subathon_storage_003_head_writers_refunds OBJECT
        "${PROJECT_SOURCE_DIR}/server/src/sqlite_financial_refunds.cpp")
    target_compile_definitions(subathon_storage_003_head_writers_refunds PRIVATE
        SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS)
    target_link_libraries(subathon_storage_003_head_writers_refunds PRIVATE
        subathon_sqlite_milestone_groups subathon_original_application_service
        subathon_refund_entitlement subathon_sqlite_modifier_activations)
    subathon_target_options(subathon_storage_003_head_writers_refunds)

    subathon_add_qt_suite(server_storage_003_head_writers
        NAME storage-003-head-writers
        SOURCES head_writers_tests.cpp ../storage_021/fake_ops02_update_hold.cpp
            ../storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_storage_003_w2_w4_owner subathon_storage_003_w2_w4_writer
            subathon_storage_003_head_writers_refunds
            subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_sqlite_v23_rebuild_support subathon_contribution_review
            subathon_sqlite_reference_authority subathon_sqlite_milestone_target_edits
            subathon_sqlite_modifier_activations subathon_sqlite_rate_overrides
            subathon_refund_entitlement subathon_sqlite_account_sessions
            subathon_reference_intake subathon_credential_storage
        LABELS "storage-003-head-writers;acceptance;qt;server" TIMEOUT 900)
    target_include_directories(server_storage_003_head_writers PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" ../storage_021)
    # T2 (advisor 949.3): the H2 readback witness reads the acceptance-only observation that
    # only the fixture owner variant defines (#834's V834-3b/K834-2 precedent); the owner
    # variant needs the fixture writer variant's accessors.
    target_compile_definitions(server_storage_003_head_writers PRIVATE
        SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS)
    subathon_add_domain_suite(server_storage_003_head_writers storage-003-head-writers)
    # #738: after the copy, the first program goes on the same list with the rows of v22 and v23.
    subathon_link_domain_catalog(server_storage_003_head_writers)
    target_compile_definitions(server_storage_003_head_writers PRIVATE SUBATHON_HEAD_WRITERS_EARLIER)
endif()
