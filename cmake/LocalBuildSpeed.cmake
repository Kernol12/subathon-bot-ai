# SPDX-License-Identifier: GPL-3.0-or-later
# Faster local builds: a shared compiler cache (ccache) and the lld linker.
# Hosted CI sets CI and is never changed, whatever the option says. CLion sets
# CLION_IDE; there only lld is used, so that the debugger sees absolute source paths.
# Switch both tools off with -DSUBATHON_LOCAL_BUILD_SPEED=OFF.
if(DEFINED ENV{CI})
    return()
endif()
option(SUBATHON_LOCAL_BUILD_SPEED "Use ccache and lld when they work (local builds)" ON)
if(NOT SUBATHON_LOCAL_BUILD_SPEED)
    return()
endif()

# A launcher the user defined, also an empty one, wins. The cache location and
# size come from ccache's own configuration, or from SUBATHON_CACHE_DIR/ccache
# when that variable is set at configure time. With ccache, source paths reach
# the compiler relative to the build folder, so __FILE__ in a local failure message
# is relative too (owner decision AH: A, 6 December 2026).
if(NOT DEFINED ENV{CLION_IDE} AND NOT DEFINED CMAKE_CXX_COMPILER_LAUNCHER AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
    find_program(SUBATHON_CCACHE ccache)
    if(SUBATHON_CCACHE)
        # The base directory makes paths on the command line relative. The prefix
        # map keeps the work folder out of the debug information, so ccache can
        # keep hashing the directory and still share entries between work folders.
        set(_subathon_ccache_env "CCACHE_BASEDIR=${PROJECT_SOURCE_DIR}")
        if(DEFINED ENV{SUBATHON_CACHE_DIR} AND NOT "$ENV{SUBATHON_CACHE_DIR}" STREQUAL "")
            list(APPEND _subathon_ccache_env "CCACHE_DIR=$ENV{SUBATHON_CACHE_DIR}/ccache")
        endif()
        set(CMAKE_CXX_COMPILER_LAUNCHER
            "${CMAKE_COMMAND}" -E env ${_subathon_ccache_env} "${SUBATHON_CCACHE}")
        unset(_subathon_ccache_env)
        add_compile_options("-fdebug-prefix-map=${PROJECT_SOURCE_DIR}=."
                            "-fdebug-prefix-map=${PROJECT_BINARY_DIR}=build")
        message(STATUS "Local build speed: ccache (${SUBATHON_CCACHE})")
    endif()
endif()

# Ask the selected toolchain itself whether it can link with lld.
include(CheckLinkerFlag)
check_linker_flag(CXX "-fuse-ld=lld" SUBATHON_LINKS_WITH_LLD)
if(SUBATHON_LINKS_WITH_LLD)
    add_link_options(-fuse-ld=lld)
    message(STATUS "Local build speed: lld")
endif()
