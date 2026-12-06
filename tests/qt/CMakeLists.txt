#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script for the tests of the Qt UI, each a ctest
#          entry: the Qt Quick UI, the running machine's window and its
#          devices, the VM manager's parts, the downloader and the user's
#          ROM set.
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
# The setups' pictures, in the resources as the app has them
file(GLOB setup_pictures ${CMAKE_SOURCE_DIR}/src/qt/setups/*.svg)
qt_add_resources(quick_ui_tests "setup_pictures" PREFIX "/setups" BASE ${CMAKE_SOURCE_DIR}/src/qt/setups FILES ${setup_pictures})
add_test(NAME QuickUi.Base COMMAND quick_ui_tests)
# No display: the offscreen platform and the software renderer draw the windows
set_tests_properties(QuickUi.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# The running machine's device strip, on fixed devices
add_executable(device_strip_tests device_strip_test.cpp)
target_link_libraries(device_strip_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
add_test(NAME DeviceStrip.Base COMMAND device_strip_tests)
set_tests_properties(DeviceStrip.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# The running machine's devices without the emulator: used-lately lists,
# blank images, drive menus, lights, reading the indicators and disk sets
add_executable(machine_devices_tests machine_devices_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_devicemenus.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_history.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_images.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_lights.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_disksets.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/random.c ${CMAKE_SOURCE_DIR}/tests/utils/plat_file_stubs.cpp)
target_include_directories(machine_devices_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
set_target_properties(machine_devices_tests PROPERTIES AUTOMOC ON)
target_link_libraries(machine_devices_tests PRIVATE bbquick Qt6::Core Qt6::Test GTest::gtest)
add_test(NAME MachineDevices.Base COMMAND machine_devices_tests)

# The sound panel's view of the machine, on a stand-in for the emulator
add_executable(machine_sound_tests machine_sound_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_sound.cpp)
target_include_directories(machine_sound_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
set_target_properties(machine_sound_tests PROPERTIES AUTOMOC ON)
target_link_libraries(machine_sound_tests PRIVATE bbquick Qt6::Core Qt6::Gui GTest::gtest)
add_test(NAME MachineSound.Base COMMAND machine_sound_tests)

# The running machine's window, on fake frames, input and machines
add_executable(machine_ui_tests machine_ui_main.cpp machine_screen_test.cpp machine_messages_test.cpp machine_window_test.cpp
    machine_window_strip_test.cpp machine_keys_test.cpp machine_shortcuts_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_keys.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_shortcuts.cpp)
target_include_directories(machine_ui_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt)
target_link_libraries(machine_ui_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
add_test(NAME MachineUi.Base COMMAND machine_ui_tests)
set_tests_properties(MachineUi.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# The machine's own media changes, through the drive descriptors, on
# stand-in drives
add_executable(machine_media_tests machine_media_test.cpp machine_drives_stubs.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_media.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_host.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_drives.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_ports.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_devicemenus.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_history.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_images.cpp ${CMAKE_SOURCE_DIR}/src/utils/random.c
    ${CMAKE_SOURCE_DIR}/tests/utils/plat_file_stubs.cpp)
target_include_directories(machine_media_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
target_compile_definitions(machine_media_tests PRIVATE USE_QUICK_UI)
set_target_properties(machine_media_tests PROPERTIES AUTOMOC ON)
target_link_libraries(machine_media_tests PRIVATE bbquick Qt6::Gui GTest::gtest GTest::gtest_main)
add_test(NAME MachineMedia.Base COMMAND machine_media_tests)

# The VM manager's parts and the ROM folder, which need no emulator
add_executable(vmmanager_tests vmmanager_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_drives.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_parts.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_folders.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_romfolder.cpp)
target_include_directories(vmmanager_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt)
target_link_libraries(vmmanager_tests PRIVATE Qt6::Core GTest::gtest GTest::gtest_main)
add_test(NAME VMManager.Base COMMAND vmmanager_tests)

# The downloader, on files served from the disk
find_package(Qt6 COMPONENTS Network REQUIRED)
add_executable(downloader_tests downloader_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_downloader.cpp
    ${CMAKE_SOURCE_DIR}/tests/utils/plat_file_stubs.cpp)
target_include_directories(downloader_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
set_target_properties(downloader_tests PROPERTIES AUTOMOC ON)
target_link_libraries(downloader_tests PRIVATE Qt6::Core Qt6::Network GTest::gtest GTest::gtest_main)
add_test(NAME Downloader.Base COMMAND downloader_tests)

# Getting the ROM set into the user's ROM folder, from files served from the disk
find_package(Qt6 COMPONENTS Widgets REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)
add_executable(userromset_tests userromset_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_userromset.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_romset.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_romfolder.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_downloader.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/archive_unpack.c ${CMAKE_SOURCE_DIR}/tests/utils/plat_file_stubs.cpp)
target_include_directories(userromset_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/qt/quick
    ${CMAKE_SOURCE_DIR}/src/include ${CMAKE_BINARY_DIR}/src/include ${CMAKE_SOURCE_DIR}/tests/utils)
target_compile_definitions(userromset_tests PRIVATE $<$<PLATFORM_ID:Linux>:_LARGEFILE64_SOURCE>)
set_target_properties(userromset_tests PROPERTIES AUTOMOC ON)
target_link_libraries(userromset_tests PRIVATE Qt6::Qml Qt6::Network Qt6::Widgets PkgConfig::LIBARCHIVE GTest::gtest
    GTest::gtest_main)
add_test(NAME UserRomSet.Base COMMAND userromset_tests)
