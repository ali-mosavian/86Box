# Tests for cmake/QtMocFrameworks.cmake: moc gets the folder of a Qt built
# as frameworks, after the options it has, and nothing for any other Qt.
#   cmake -DMODULE=path/to/QtMocFrameworks.cmake -DWORK=dir -P qt_moc_frameworks_test.cmake
include("${MODULE}")
include("${CMAKE_CURRENT_LIST_DIR}/check.cmake")

file(MAKE_DIRECTORY "${WORK}/frameworks/QtCore.framework" "${WORK}/libraries")

set(options --no-notes)
qt_moc_frameworks("${WORK}/frameworks" options)
check("a Qt built as frameworks gets their folder" "${options}" "--no-notes;-F;${WORK}/frameworks")

set(options --no-notes)
qt_moc_frameworks("${WORK}/libraries" options)
check("any other Qt gets nothing" "${options}" "--no-notes")

file(REMOVE_RECURSE "${WORK}")
check_done()
