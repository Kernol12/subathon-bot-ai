# SPDX-License-Identifier: GPL-3.0-or-later
# Faster local builds: a shared compiler cache (ccache) and the lld linker.
# Hosted CI sets CI=true and stays unchanged. Neither tool changes what is compiled
# or which libraries are linked. Switch both off with -DSUBATHON_LOCAL_BUILD_SPEED=OFF.
if(DEFINED ENV{CI})
    set(_subathon_speed_default OFF)
else()
    set(_subathon_speed_default ON)
endif()
option(SUBATHON_LOCAL_BUILD_SPEED "Use ccache and lld when they are installed (local builds)"
       ${_subathon_speed_default})
unset(_subathon_speed_default)
if(NOT SUBATHON_LOCAL_BUILD_SPEED)
    return()
endif()

# A user-set launcher wins. The cache location and size come from ccache's own
# configuration, or from SUBATHON_CACHE_DIR/ccache when that variable is set.
if(NOT CMAKE_CXX_COMPILER_LAUNCHER)
    find_program(SUBATHON_CCACHE ccache)
    if(SUBATHON_CCACHE)
        # The source folder as base directory lets every work folder share hits.
        set(_subathon_ccache_env "CCACHE_BASEDIR=${PROJECT_SOURCE_DIR}" "CCACHE_NOHASHDIR=true")
        if(DEFINED ENV{SUBATHON_CACHE_DIR} AND NOT "$ENV{SUBATHON_CACHE_DIR}" STREQUAL "")
            list(APPEND _subathon_ccache_env "CCACHE_DIR=$ENV{SUBATHON_CACHE_DIR}/ccache")
        endif()
        set(CMAKE_CXX_COMPILER_LAUNCHER
            "${CMAKE_COMMAND}" -E env ${_subathon_ccache_env} "${SUBATHON_CCACHE}")
        unset(_subathon_ccache_env)
        message(STATUS "Local build speed: ccache (${SUBATHON_CCACHE})")
    endif()
endif()

find_program(SUBATHON_LLD ld.lld)
if(SUBATHON_LLD AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT WIN32)
    add_link_options(-fuse-ld=lld)
    message(STATUS "Local build speed: lld (${SUBATHON_LLD})")
endif()
