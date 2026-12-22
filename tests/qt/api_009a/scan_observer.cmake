# SPDX-License-Identifier: GPL-3.0-or-later
foreach(marker "sbt-se-observer" "StreamElementsObserver")
    file(STRINGS "${archive}" absent REGEX "${marker}" LIMIT_COUNT 1)
    file(STRINGS "${program}" present REGEX "${marker}" LIMIT_COUNT 1)
    if(absent OR NOT present)
        message(FATAL_ERROR "Unexpected observer marker presence for ${marker}")
    endif()
endforeach()
