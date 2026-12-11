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
#          devices, the VM manager's parts and protocol, the downloader and
#          the user's ROM set.
#
# Authors: Ali Mosavian
#
#          Copyright 2026 Ali Mosavian.
#

find_package(Qt6 COMPONENTS Core Gui Qml Quick Test REQUIRED)

add_executable(quick_ui_tests quick_ui_test.cpp window_frame_test.cpp)
target_link_libraries(quick_ui_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
# The UI's sources and translations, which some tests read
target_compile_definitions(quick_ui_tests PRIVATE QT_UI_SOURCE_DIR="${CMAKE_SOURCE_DIR}/src/qt")
# The setups' pictures, in the resources as the app has them
file(GLOB setup_pictures ${CMAKE_SOURCE_DIR}/src/qt/setups/*.svg)
qt_add_resources(quick_ui_tests "setup_pictures" PREFIX "/setups" BASE ${CMAKE_SOURCE_DIR}/src/qt/setups FILES ${setup_pictures})
add_test(NAME QuickUi.Base COMMAND quick_ui_tests)
# No display: the offscreen platform and the software renderer draw the windows
set_tests_properties(QuickUi.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# The Library window's machine states, commands, search and window settings
add_executable(library_window_tests library_window_test.cpp)
target_link_libraries(library_window_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
add_test(NAME QuickUi.LibraryWindow COMMAND library_window_tests)
set_tests_properties(QuickUi.LibraryWindow PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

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

# The screen effects' own parts: GLSL presets run over a guest's picture
# with OpenGL where there is one, a display or Xvfb, and skipped without;
# and the machine's effects in the emulator's settings. Qt Quick draws in
# software offscreen, so the screen's own tests need xcb:
#   xvfb-run -a env QT_QPA_PLATFORM=xcb screen_effects_parts_tests
find_package(Qt6 COMPONENTS OpenGL REQUIRED)
add_executable(screen_effects_parts_tests shader_chain_test.cpp screen_pipeline_test.cpp machine_effects_test.cpp
    screen_effects_stubs.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_shaderchain.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_openglscreenpipeline.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_effects.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_standalonescale.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_glsl_parser.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/ini.c ${CMAKE_SOURCE_DIR}/src/network/utils/getline.c)
target_include_directories(screen_effects_parts_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
target_link_libraries(screen_effects_parts_tests PRIVATE bbquick Qt6::Gui Qt6::OpenGL Qt6::Quick GTest::gtest)
add_test(NAME ScreenEffects.Parts COMMAND screen_effects_parts_tests)
set_tests_properties(ScreenEffects.Parts PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The running machine's window, on fake frames, input and machines
add_executable(machine_ui_tests machine_ui_main.cpp machine_screen_test.cpp machine_messages_test.cpp machine_window_test.cpp
    machine_window_strip_test.cpp mac_menu_bar_test.cpp machine_screenwindow_test.cpp quick_menu_test.cpp quick_windowplace_test.cpp
    machine_keys_test.cpp machine_shortcuts_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_keys.cpp
    machine_keyfeed_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_keyfeed.cpp
    machine_hidkeys_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_hidkeys.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_shortcuts.cpp
    machine_emulatormessages_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_messages.cpp
    machine_verite_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_veritedebug.cpp machine_scene_test.cpp
    machine_appsettings_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_appsettings.cpp
    machine_graphics_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_graphics.cpp machine_updates_menu_test.cpp
    lag_meter_test.cpp screen_presents_test.cpp screen_effects_test.cpp machine_effects_panel_test.cpp
    ${CMAKE_SOURCE_DIR}/src/accel_defaults.c)
# The emulator's messages read its headers
target_include_directories(machine_ui_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
set_target_properties(machine_ui_tests PROPERTIES AUTOMOC ON)
target_link_libraries(machine_ui_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::GuiPrivate Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
add_test(NAME MachineUi.Base COMMAND machine_ui_tests --gtest_filter=-OtherScreenPlaceTest.*)
set_tests_properties(MachineUi.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
# Another screen's window beside the machine's needs room for both: a wider
# offscreen screen than the usual 800 pixels, set in wide-screen.json
add_test(NAME MachineUi.OtherScreens COMMAND machine_ui_tests --gtest_filter=OtherScreenPlaceTest.*
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(MachineUi.OtherScreens PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=wide-screen.json;QT_QUICK_BACKEND=software")
# VSync on macOS for windows drawn with Metal: in the layer, on this Mac's
# own display
if(APPLE)
    set(metal_layer ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_metallayer.mm)
    target_sources(machine_ui_tests PRIVATE ${metal_layer})
    target_link_libraries(machine_ui_tests PRIVATE "-framework QuartzCore")
    add_executable(machine_metallayer_tests machine_metallayer_test.mm ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_graphics.cpp
        ${metal_layer})
    target_include_directories(machine_metallayer_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
        ${CMAKE_BINARY_DIR}/src/include)
    target_link_libraries(machine_metallayer_tests PRIVATE Qt6::Gui Qt6::Quick Qt6::Test GTest::gtest "-framework QuartzCore")
    add_test(NAME MachineUi.MetalLayer COMMAND machine_metallayer_tests)
endif()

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
set_target_properties(machine_media_tests PROPERTIES AUTOMOC ON)
target_link_libraries(machine_media_tests PRIVATE bbquick Qt6::Gui GTest::gtest GTest::gtest_main)
add_test(NAME MachineMedia.Base COMMAND machine_media_tests)

# The strip's end of the emulator's hooks, on stand-in drives and a fake
# machine
add_executable(machine_strip_tests machine_strip_test.cpp machine_drives_stubs.cpp machine_devices_stubs.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_strip.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_devices.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_bootdisk.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_sound.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_lights.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_disksets.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_media.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_host.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_drives.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_ports.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_devicemenus.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_history.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_images.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/random.c ${CMAKE_SOURCE_DIR}/tests/utils/plat_file_stubs.cpp)
target_include_directories(machine_strip_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
set_target_properties(machine_strip_tests PROPERTIES AUTOMOC ON)
target_link_libraries(machine_strip_tests PRIVATE bbquick Qt6::Gui Qt6::Test GTest::gtest)
add_test(NAME MachineStrip.Base COMMAND machine_strip_tests)
set_tests_properties(MachineStrip.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The VM manager's parts, folders, kept window and watches on the machines'
# pictures and settings files, and the ROM folder, which need no emulator
add_executable(vmmanager_tests vmmanager_test.cpp vmmanager_partsshown_test.cpp vmmanager_keptwindow_test.cpp
    vmmanager_picturewatch_test.cpp vmmanager_settingswatch_test.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_keptwindow.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_drives.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_parts.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_folders.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_romfolder.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_words.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_picturewatch.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_settingswatch.cpp)
target_include_directories(vmmanager_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt)
set_target_properties(vmmanager_tests PROPERTIES AUTOMOC ON)
target_link_libraries(vmmanager_tests PRIVATE Qt6::Core Qt6::Test GTest::gtest GTest::gtest_main)
add_test(NAME VMManager.Base COMMAND vmmanager_tests)

# The messages between the VM manager and its machines
add_executable(vmmanager_protocol_tests vmmanager_protocol_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_protocol.cpp)
target_include_directories(vmmanager_protocol_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
set_target_properties(vmmanager_protocol_tests PROPERTIES AUTOMOC ON)
target_link_libraries(vmmanager_protocol_tests PRIVATE Qt6::Core GTest::gtest GTest::gtest_main)
add_test(NAME VMManagerProtocol.Base COMMAND vmmanager_protocol_tests)

# What the VM manager makes of a machine's process, and the Library's state
add_executable(vmmanager_runstate_tests vmmanager_runstate_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_vmmanager_runstate.cpp)
target_include_directories(vmmanager_runstate_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/qt/quick
    ${CMAKE_SOURCE_DIR}/src/include ${CMAKE_BINARY_DIR}/src/include)
set_target_properties(vmmanager_runstate_tests PROPERTIES AUTOMOC ON)
target_link_libraries(vmmanager_runstate_tests PRIVATE Qt6::Core GTest::gtest GTest::gtest_main)
add_test(NAME VMManagerRunState.Base COMMAND vmmanager_runstate_tests)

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
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)
add_executable(userromset_tests userromset_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_userromset.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_romset.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_romfolder.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_downloader.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/archive_unpack.c ${CMAKE_SOURCE_DIR}/tests/utils/plat_file_stubs.cpp)
target_include_directories(userromset_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/qt/quick
    ${CMAKE_SOURCE_DIR}/src/include ${CMAKE_BINARY_DIR}/src/include ${CMAKE_SOURCE_DIR}/tests/utils)
target_compile_definitions(userromset_tests PRIVATE $<$<PLATFORM_ID:Linux>:_LARGEFILE64_SOURCE>)
set_target_properties(userromset_tests PROPERTIES AUTOMOC ON)
target_link_libraries(userromset_tests PRIVATE Qt6::Qml Qt6::Network PkgConfig::LIBARCHIVE GTest::gtest
    GTest::gtest_main)
add_test(NAME UserRomSet.Base COMMAND userromset_tests)

# The Hardware page's parts engine, on a fake table, a board's usual parts, its plain words,
# the passthrough list's groups, the IDE conflicts each section lists and
# the clashes of IRQs, DMA channels and addresses
add_executable(hardware_parts_tests hardware_parts_test.cpp hardware_usual_test.cpp hardware_words_test.cpp hardware_liveparts_test.cpp
    hardware_vfiogroups_test.cpp hardware_ideconflicts_test.cpp hardware_place_test.cpp hardware_clashes_test.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_place.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_clashes.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_parts.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_usual.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_words.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_vfiogroups.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_ideconflicts.cpp)
target_include_directories(hardware_parts_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt)
target_link_libraries(hardware_parts_tests PRIVATE Qt6::Core GTest::gtest GTest::gtest_main)
add_test(NAME HardwareParts.Base COMMAND hardware_parts_tests)

# The Hardware page's QML, on a fake Hardware and fake forms
add_executable(hardware_ui_tests hardware_ui_test.cpp)
target_link_libraries(hardware_ui_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
add_test(NAME HardwareUi.Base COMMAND hardware_ui_tests)
set_tests_properties(HardwareUi.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# A list field's cells: half ticked for a row taken along, a placeholder
# that follows another cell
add_executable(hardware_list_tests machine_ui_main.cpp hardware_listcheck_test.cpp hardware_listplaceholder_test.cpp)
target_link_libraries(hardware_list_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
add_test(NAME HardwareList.Base COMMAND hardware_list_tests)
set_tests_properties(HardwareList.Base PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# Making disk images for the Hardware page, and the size a new one starts
# at, with the real image code
add_executable(hardware_imagemaker_tests hardware_imagemaker_test.cpp hardware_disksize_test.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_imagemaker.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_hardware_disksize.cpp
    ${CMAKE_SOURCE_DIR}/src/disk/hdd_image.c)
target_compile_definitions(hardware_imagemaker_tests PRIVATE IS_TEST)
target_include_directories(hardware_imagemaker_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
set_target_properties(hardware_imagemaker_tests PROPERTIES AUTOMOC ON)
target_link_libraries(hardware_imagemaker_tests PRIVATE Qt6::Core Qt6::Test minivhd GTest::gtest)
add_test(NAME HardwareImageMaker.Base COMMAND hardware_imagemaker_tests)

# Quitting on SIGTERM and SIGINT, which only Unix sends
if(UNIX)
    add_executable(signal_quit_tests signal_quit_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_signal_quit.cpp)
    target_include_directories(signal_quit_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt)
    target_link_libraries(signal_quit_tests PRIVATE Qt6::Core GTest::gtest)
    add_test(NAME SignalQuit.Base COMMAND signal_quit_tests)
endif()

# The models behind the Preferences page, on tables in memory
add_executable(preferences_model_tests preferences_model_test.cpp)
target_link_libraries(preferences_model_tests PRIVATE bbquick Qt6::Core Qt6::Test GTest::gtest)
add_test(NAME Preferences.Models COMMAND preferences_model_tests)

# The preferences table over the global settings, which config.c loads and
# saves in a file of the test's own. The harness takes config.c whole; the
# linker of each test that uses it keeps only the global settings' part of
# it, by Apple's linker's name for that on macOS.
add_library(global_config_harness STATIC global_config_harness.c ${CMAKE_SOURCE_DIR}/src/utils/ini.c)
target_include_directories(global_config_harness PRIVATE ${CMAKE_SOURCE_DIR}/src/include ${CMAKE_SOURCE_DIR}/src/cpu
    ${CMAKE_BINARY_DIR}/src/include)
target_compile_options(global_config_harness PRIVATE -ffunction-sections -fdata-sections)
target_link_options(global_config_harness INTERFACE $<IF:$<PLATFORM_ID:Darwin>,LINKER:-dead_strip,LINKER:--gc-sections>)
add_executable(preferences_table_tests preferences_table_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_preferences_table.cpp)
target_include_directories(preferences_table_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
target_link_libraries(preferences_table_tests PRIVATE bbquick global_config_harness Qt6::Core GTest::gtest)
add_test(NAME Preferences.GlobalSettings COMMAND preferences_table_tests)

# A machine's settings that follow the app's, on the configuration's own code
add_executable(machine_follow_tests machine_follow_test.cpp)
target_include_directories(machine_follow_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/include ${CMAKE_BINARY_DIR}/src/include)
target_link_libraries(machine_follow_tests PRIVATE global_config_harness GTest::gtest GTest::gtest_main)
add_test(NAME MachineUi.FollowTheApp COMMAND machine_follow_tests)

# Which windows merge their top bar into the title bar
add_executable(frame_policy_tests frame_policy_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_framepolicy.cpp)
target_include_directories(frame_policy_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt/quick)
target_link_libraries(frame_policy_tests PRIVATE Qt6::Core GTest::gtest GTest::gtest_main)
add_test(NAME WindowFrame.Policy COMMAND frame_policy_tests)

# The emulator's bindings as a machine's window takes them
add_executable(machine_commands_tests machine_commands_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_shortcuts.cpp
    ${CMAKE_SOURCE_DIR}/src/accel_defaults.c)
target_include_directories(machine_commands_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/qt/quick ${CMAKE_SOURCE_DIR}/src/include)
target_link_libraries(machine_commands_tests PRIVATE Qt6::Gui GTest::gtest GTest::gtest_main)
add_test(NAME MachineUi.Commands COMMAND machine_commands_tests)

# The pages a machine's window asks the app for, on a fake machine
add_executable(app_pages_tests app_pages_test.cpp machine_ui_main.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_app_pages.cpp)
target_include_directories(app_pages_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt)
target_link_libraries(app_pages_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick GTest::gtest)
add_test(NAME MachineUi.AppPages COMMAND app_pages_tests)
set_tests_properties(MachineUi.AppPages PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# The Preferences window, drawn offscreen over preferences in memory
add_executable(preferences_ui_tests preferences_ui_test.cpp)
target_link_libraries(preferences_ui_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
add_test(NAME Preferences.Window COMMAND preferences_ui_tests)
set_tests_properties(Preferences.Window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# About and a newer version's notes in QML, over a check kept in memory
add_executable(about_ui_tests about_ui_test.cpp)
target_link_libraries(about_ui_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
add_test(NAME About.Window COMMAND about_ui_tests)
set_tests_properties(About.Window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# The memory viewer's model, over memory kept in the test
add_executable(memory_view_tests memory_view_test.cpp)
target_link_libraries(memory_view_tests PRIVATE bbquick Qt6::Gui Qt6::Test GTest::gtest)
add_test(NAME Tools.MemoryView COMMAND memory_view_tests)
set_tests_properties(Tools.MemoryView PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The slot list's model, over cards kept in the test
add_executable(slot_list_tests slot_list_test.cpp)
target_link_libraries(slot_list_tests PRIVATE bbquick Qt6::Gui Qt6::Test GTest::gtest)
add_test(NAME Tools.SlotList COMMAND slot_list_tests)
set_tests_properties(Tools.SlotList PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The developer tools' windows in QML, over a machine kept in the test
add_executable(tools_ui_tests tools_ui_test.cpp)
target_link_libraries(tools_ui_tests PRIVATE bbquick bbquickplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test GTest::gtest)
add_test(NAME Tools.Windows COMMAND tools_ui_tests)
set_tests_properties(Tools.Windows PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

# The check for a newer version, on feeds served from the disk
add_executable(updates_tests updates_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_about_updates.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_downloader.cpp ${CMAKE_SOURCE_DIR}/tests/utils/plat_file_stubs.cpp)
target_include_directories(updates_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt ${CMAKE_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/src/include)
set_target_properties(updates_tests PROPERTIES AUTOMOC ON)
target_link_libraries(updates_tests PRIVATE bbquick Qt6::Gui Qt6::Network Qt6::Test GTest::gtest)
add_test(NAME Updates.Feeds COMMAND updates_tests)
set_tests_properties(Updates.Feeds PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The green title-bar button of a window held at one size, on macOS's own
# windows; none is shown. Built from its own sources, not the whole UI.
if(APPLE)
    add_executable(frame_fullscreen_tests frame_fullscreen_test.mm ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_framefullscreen.cpp
        ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_framefullscreen_macos.mm)
    target_include_directories(frame_fullscreen_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt/quick)
    set_target_properties(frame_fullscreen_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(frame_fullscreen_tests PRIVATE Qt6::Gui Qt6::Qml Qt6::Test GTest::gtest "-framework AppKit")
    add_test(NAME MachineUi.FrameFullScreen COMMAND frame_fullscreen_tests)

    # The merged frame on macOS's own windows; none is shown
    add_executable(window_frame_mac_tests window_frame_mac_test.mm ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_windowframe.cpp
        ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_windowframe_frameless.cpp ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_windowframe_macos.mm
        ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_framepolicy.cpp)
    target_include_directories(window_frame_mac_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt/quick)
    set_target_properties(window_frame_mac_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(window_frame_mac_tests PRIVATE Qt6::Gui Qt6::Qml GTest::gtest "-framework AppKit")
    add_test(NAME WindowFrame.Mac COMMAND window_frame_mac_tests)

    # The menu bar's Window and Help menus, given to the system
    add_executable(menu_roles_tests menu_roles_test.mm ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_menuroles.cpp
        ${CMAKE_SOURCE_DIR}/src/qt/quick/qt_quick_menuroles_macos.mm)
    target_include_directories(menu_roles_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt/quick)
    set_target_properties(menu_roles_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(menu_roles_tests PRIVATE Qt6::Gui Qt6::Qml GTest::gtest "-framework AppKit")
    add_test(NAME MachineUi.MenuRoles COMMAND menu_roles_tests)
endif()

# A machine's picture in the Library: when its screen has settled, the
# picture's files in its folder, and taking it from what the machine shows
add_executable(machine_picture_tests machine_picture_test.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_settle.cpp
    ${CMAKE_SOURCE_DIR}/src/qt/qt_machinepicture.cpp ${CMAKE_SOURCE_DIR}/src/qt/qt_machine_picturetaker.cpp)
target_include_directories(machine_picture_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/qt)
set_target_properties(machine_picture_tests PROPERTIES AUTOMOC ON)
target_link_libraries(machine_picture_tests PRIVATE Qt6::Gui GTest::gtest GTest::gtest_main)
add_test(NAME MachinePicture.Base COMMAND machine_picture_tests)
