#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script for the tests of the Qt UI.
#
# Authors: Ali Mosavian
#
#          Copyright 2026 Ali Mosavian.
#

find_package(Qt6 COMPONENTS Core Gui Qml Quick Test REQUIRED)

add_executable(quick_ui_tests quick_ui_test.cpp)
target_link_libraries(quick_ui_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
# The UI's sources and translations, which some tests read
target_compile_definitions(quick_ui_tests PRIVATE QT_UI_SOURCE_DIR="${CMAKE_SOURCE_DIR}/src/qt")
add_test(NAME QuickUi.Base COMMAND quick_ui_tests)
# No display: the offscreen platform and the software renderer draw the windows
set_tests_properties(QuickUi.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# The VM manager's parts that need no emulator
add_executable(vmmanager_tests vmmanager_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_drives.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_parts.cpp)
target_include_directories(vmmanager_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt)
target_link_libraries(vmmanager_tests PRIVATE Qt6::Core GTest::gtest GTest::gtest_main)
add_test(NAME VMManager.Base COMMAND vmmanager_tests)
