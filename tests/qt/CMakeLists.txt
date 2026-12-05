#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script for the tests of the Qt Quick UI.
#
# Authors: Ali Mosavian
#
#          Copyright 2026 Ali Mosavian.
#

find_package(Qt6 COMPONENTS Gui Qml Quick REQUIRED)

add_executable(quick_ui_tests quick_ui_test.cpp)
target_link_libraries(quick_ui_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick GTest::gtest)
add_test(NAME QuickUi.Base COMMAND quick_ui_tests)
# No display: the offscreen platform and the software renderer draw the windows
set_tests_properties(QuickUi.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
