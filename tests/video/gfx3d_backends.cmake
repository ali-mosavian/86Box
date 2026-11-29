# Fails when gfx3d is built with backends other than the ones its tests were made for.
if(NOT TESTED STREQUAL BUILT)
    message(FATAL_ERROR "gfx3d backends built: ${BUILT}; tested: ${TESTED}")
endif()
