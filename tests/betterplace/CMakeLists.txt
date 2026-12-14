# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)
project(BetterplaceOffline LANGUAGES CXX)

include(CTest)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Test)
function(import_suppliers)
    set(BUILD_TESTING OFF)
    add_subdirectory(../.. suppliers EXCLUDE_FROM_ALL)
endfunction()
import_suppliers()
if(NOT TARGET subathon_connector_lifecycle)
    message(FATAL_ERROR "Betterplace requires the product connector lifecycle target")
endif()

add_executable(betterplace_offline polling_tests.cpp
    ../../integrations/betterplace/public_polling.cpp
    ../../integrations/betterplace/public_document.cpp
    ../../integrations/betterplace/retry_after.cpp)
set_target_properties(betterplace_offline PROPERTIES AUTOMOC ON CXX_EXTENSIONS OFF)
target_compile_definitions(betterplace_offline PRIVATE QT_NO_KEYWORDS)
target_include_directories(betterplace_offline PRIVATE ../../integrations)
target_link_libraries(betterplace_offline PRIVATE Qt6::Core Qt6::Test subathon_connector_lifecycle)
subathon_target_options(betterplace_offline)

if(BUILD_TESTING)
    add_test(NAME betterplace.offline COMMAND betterplace_offline)
    set_tests_properties(betterplace.offline PROPERTIES LABELS "betterplace;acceptance;qt" TIMEOUT 60)
endif()
