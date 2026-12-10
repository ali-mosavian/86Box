# Tests for cmake/QtTranslationsDir.cmake: a directory a cross build names is
# kept, as the target's qmake can't run on the host (its output replaced it,
# and no Qt translations were embedded); otherwise qmake names it, with the
# path MSYS2's static Qt 6 really uses.
#   cmake -DMODULE=path/to/QtTranslationsDir.cmake -DWORK=dir -P qt_translations_dir_test.cmake
include("${MODULE}")
set(fails 0)

macro(check name actual expected)
    if("${actual}" STREQUAL "${expected}")
        message("ok   ${name}")
    else()
        message("FAIL ${name}")
        math(EXPR fails "${fails} + 1")
    endif()
endmacro()

# A qmake that names /host/translations, and one that can't run
file(MAKE_DIRECTORY "${WORK}")
file(WRITE "${WORK}/qmake" "#!/bin/sh\necho /host/translations\n")
execute_process(COMMAND chmod +x "${WORK}/qmake")
file(WRITE "${WORK}/target-qmake" "not a program for this host\n")

set(QT_TRANSLATIONS_DIR /sysroot/share/qt6/translations)
qt_translations_dir("${WORK}/target-qmake" QT_TRANSLATIONS_DIR)
check("a directory the build names is kept" "${QT_TRANSLATIONS_DIR}" /sysroot/share/qt6/translations)

unset(QT_TRANSLATIONS_DIR)
qt_translations_dir("${WORK}/qmake" QT_TRANSLATIONS_DIR)
check("otherwise qmake names it" "${QT_TRANSLATIONS_DIR}" /host/translations)

# MSYS2's static Qt 6 qmake names a directory that doesn't exist
file(WRITE "${WORK}/static-qmake" "#!/bin/sh\necho /ucrt64/qt6-static/translations\n")
execute_process(COMMAND chmod +x "${WORK}/static-qmake")
set(QT_STATIC ON)
set(MINGW ON)
unset(QT_TRANSLATIONS_DIR)
qt_translations_dir("${WORK}/static-qmake" QT_TRANSLATIONS_DIR)
check("MSYS2's static Qt 6 path is corrected" "${QT_TRANSLATIONS_DIR}" /ucrt64/qt6-static/share/qt6/translations)

file(REMOVE_RECURSE "${WORK}")
if(fails)
    message(FATAL_ERROR "${fails} failed")
endif()
