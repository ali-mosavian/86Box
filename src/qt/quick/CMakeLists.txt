#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script for Beigebox.Ui, the QML module of the Qt
#          Quick UI: its windows, controls, C++ types, fonts and icons.
#          src/qt builds it and links it into ui.
#
# Authors: Ali Mosavian
#
#          Copyright 2026 Ali Mosavian.
#

qt_add_library(bbquick STATIC)

set_source_files_properties(Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

# Every QML file here imports Beigebox.Ui by name: Qt 6.4 shows a module's C++
# types (Icon, BoxShadow, Appearance) to the module's own QML only that way.

qt_add_qml_module(bbquick
    URI Beigebox.Ui
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Beigebox/Ui
    # Its C++ types build on Qt Quick's
    DEPENDENCIES QtQuick
    QML_FILES
        Theme.qml
        Label.qml
        SectionLabel.qml
        FocusRing.qml
        KeyHint.qml
        KeyHints.qml
        Tag.qml
        Status.qml
        ButtonFrame.qml
        Button.qml
        LinkButton.qml
        TextField.qml
        NumberField.qml
        Segmented.qml
        CheckBox.qml
        RadioMark.qml
        RadioButton.qml
        Slider.qml
        PopoverFrame.qml
        Popover.qml
        Tip.qml
        ItemContent.qml
        ListItem.qml
        Pick.qml
        MenuItem.qml
        MenuSeparator.qml
        MenuSection.qml
        MenuHeader.qml
        MenuChoice.qml
        MenuControl.qml
        Menu.qml
        PopupFade.qml
        ScrollIndicator.qml
        BringBack.qml
        MachineStatus.qml
        PictureTile.qml
        ScreenRowContent.qml
        MachineRow.qml
        FavouriteMark.qml
        PictureRow.qml
        CheckList.qml
        LibraryCommands.qml
        CommandButton.qml
        CommandKeys.qml
        MachineMenu.qml
        MachineFilter.qml
        ViewToggle.qml
        MachineList.qml
        NameFinder.qml
        MachineTable.qml
        KeyValueRow.qml
        DriveRow.qml
        FixedWindow.qml
        DetailPicture.qml
        MachineDetail.qml
        Measure.qml
        CommandField.qml
        CommandPalette.qml
        LibraryMenuBar.qml
        MenuBarButton.qml
        TitleBar.qml
        TopBar.qml
        WindowButtons.qml
        FootBar.qml
        Dialog.qml
        PathPickerLoader.qml
        Fold.qml
        RenameDialog.qml
        NewMachineDialog.qml
        SettingsTextPage.qml
        ProgressBar.qml
        RomSetBanner.qml
        SetupCard.qml
        ChoiceCard.qml
        FirstRun.qml
        InstallDiscRow.qml
        LibraryWindow.qml
        Entries.js
        MachineStates.js
        Gallery.qml
    SOURCES
        qt_quick_appearance.cpp
        qt_quick_appearance.hpp
        qt_quick_boxshadow.cpp
        qt_quick_boxshadow.hpp
        qt_quick_colorscheme.cpp
        qt_quick_colorscheme.hpp
        qt_quick_devices.cpp
        qt_quick_devices.hpp
        qt_quick_engine.cpp
        qt_quick_engine.hpp
        qt_quick_format.cpp
        qt_quick_format.hpp
        qt_quick_framepace.hpp
        qt_quick_framesource.cpp
        qt_quick_framesource.hpp
        qt_quick_guestinput.hpp
        qt_quick_guestscreen.cpp
        qt_quick_guestscreen.hpp
        qt_quick_windowupdate.cpp
        qt_quick_windowupdate.hpp
        qt_quick_screenpresents.cpp
        qt_quick_screenpresents.hpp
        qt_quick_icon.cpp
        qt_quick_icon.hpp
        qt_quick_lagmeter.cpp
        qt_quick_lagmeter.hpp
        qt_quick_library.cpp
        qt_quick_library.hpp
        qt_quick_closeflow.hpp
        qt_quick_compositecolours.hpp
        qt_quick_machine.cpp
        qt_quick_machine.hpp
        qt_quick_machinefiles.hpp
        qt_quick_machinekeyboard.cpp
        qt_quick_machinekeyboard.hpp
        qt_quick_machinelog.cpp
        qt_quick_machinelog.hpp
        qt_quick_machinemouse.hpp
        qt_quick_machinetools.hpp
        qt_quick_messages.cpp
        qt_quick_messages.hpp
        qt_quick_modelrow.cpp
        qt_quick_modelrow.hpp
        qt_quick_paintedimage.cpp
        qt_quick_paintedimage.hpp
        qt_quick_romset.cpp
        qt_quick_romset.hpp
        qt_quick_screenfit.cpp
        qt_quick_screenfit.hpp
        qt_quick_veritedebug.hpp
        qt_quick_pointerwatch.cpp
        qt_quick_pointerwatch.hpp
        qt_quick_appfront.cpp
        qt_quick_appfront.hpp
        qt_quick_framefullscreen.cpp
        qt_quick_framefullscreen.hpp
        qt_quick_framepolicy.cpp
        qt_quick_framepolicy.hpp
        qt_host_system.hpp
        qt_quick_windowframe.cpp
        qt_quick_windowframe.hpp
        qt_quick_windowframe_frameless.cpp
        qt_quick_menuroles.cpp
        qt_quick_menuroles.hpp
        qt_quick_windowplace.cpp
        qt_quick_windowplace.hpp
        qt_quick_screenpicture.cpp
        qt_quick_screenpicture.hpp
        qt_quick_screenpipeline.cpp
        qt_quick_screenpipeline.hpp
        qt_quick_effectchain.hpp
        qt_quick_screeneffects.cpp
        qt_quick_screeneffects.hpp
        qt_quick_snapshot.cpp
        qt_quick_snapshot.hpp
        qt_quick_sound.cpp
        qt_quick_sound.hpp
        qt_quick_staticdevices.cpp
        qt_quick_staticdevices.hpp
        qt_quick_sortfiltermodel.cpp
        qt_quick_sortfiltermodel.hpp
        qt_quick_systemwords.cpp
        qt_quick_systemwords.hpp
        qt_quick_phrases.cpp
        qt_quick_phrases.hpp
        qt_quick_menubarkeys.cpp
        qt_quick_menubarkeys.hpp
        qt_quick_textsearch.cpp
        qt_quick_textsearch.hpp
    RESOURCES
        fonts/IBMPlexSans-Regular.ttf
        fonts/IBMPlexSans-Medium.ttf
        fonts/IBMPlexSans-SemiBold.ttf
        fonts/IBMPlexMono-Regular.ttf
        fonts/IBMPlexMono-Medium.ttf
        fonts/OFL.txt
        icons/alert.svg
        icons/back.svg
        icons/bolt.svg
        icons/camera.svg
        icons/cart.svg
        icons/cd.svg
        icons/check.svg
        icons/chip.svg
        icons/code.svg
        icons/copy.svg
        icons/down.svg
        icons/download.svg
        icons/eject.svg
        icons/expand.svg
        icons/external.svg
        icons/ff.svg
        icons/floppy.svg
        icons/folder.svg
        icons/grid.svg
        icons/hdd.svg
        icons/help.svg
        icons/info.svg
        icons/keyboard.svg
        icons/list.svg
        icons/lock.svg
        icons/mo.svg
        icons/monitor.svg
        icons/more.svg
        icons/mouse.svg
        icons/music.svg
        icons/mute.svg
        icons/net.svg
        icons/next.svg
        icons/off.svg
        icons/pause.svg
        icons/pccard.svg
        icons/pencil.svg
        icons/play.svg
        icons/plus.svg
        icons/power.svg
        icons/printer.svg
        icons/rec.svg
        icons/restart.svg
        icons/rewind.svg
        icons/right.svg
        icons/search.svg
        icons/shrink.svg
        icons/sliders.svg
        icons/star.svg
        icons/table.svg
        icons/tag.svg
        icons/tape.svg
        icons/trash.svg
        icons/tv.svg
        icons/undo.svg
        icons/unplug.svg
        icons/up.svg
        icons/usb.svg
        icons/volume.svg
        icons/windows.svg
        icons/window-maximize.svg
        icons/window-minimize.svg
        icons/window-restore.svg
        icons/x.svg
        icons/zip.svg
)

# The running machine's window parts: the device strip with its menus,
# device list, new image dialog, sound panel and MIDI display, and the
# developer gallery that shows them
qt_target_qml_sources(bbquick
    QML_FILES
        machine/DeviceLight.qml
        machine/DeviceButton.qml
        machine/KeyLight.qml
        machine/EntryMenu.qml
        machine/NativeEntryMenu.qml
        machine/MenuEntries.js
        machine/DeviceGroups.qml
        machine/DeviceList.qml
        machine/ImagePicker.qml
        machine/NewImageDialog.qml
        machine/SoundPopover.qml
        machine/DiskSetPopover.qml
        machine/MidiDisplay.qml
        machine/DeviceStrip.qml
        # The developer window that shows them on sample machines
        tools/SampleDevices.js
        tools/DeviceGallery.qml
)

# The Hardware page and its dialogs
target_sources(bbquick PRIVATE
    qt_quick_fieldlist.cpp
    qt_quick_fieldlist.hpp
    qt_quick_form.cpp
    qt_quick_form.hpp
    qt_quick_hardware.cpp
    qt_quick_hardware.hpp
)
qt_target_qml_sources(bbquick
    QML_FILES
        hardware/Tile.qml
        hardware/ListField.qml
        hardware/FilePicker.qml
        hardware/FieldControl.qml
        hardware/FieldRow.qml
        hardware/FormDialog.qml
        hardware/HardwareWindow.qml
)

# The running machine's window, its dialogs and its messages
qt_target_qml_sources(bbquick
    QML_FILES
        machine/DetailsText.qml
        machine/MessageCard.qml
        machine/MessageDialog.qml
        machine/MessageWindow.qml
        machine/BarSeparator.qml
        machine/RunStatus.qml
        machine/RunButtons.qml
        machine/MachineBarContent.qml
        machine/MachineBar.qml
        machine/MouseHint.qml
        machine/PictureSize.qml
        machine/MachineFootBar.qml
        machine/Pill.qml
        machine/PausePill.qml
        machine/Toast.qml
        machine/Notices.qml
        machine/ScreenshotCard.qml
        machine/ScreenArea.qml
        machine/PowerMenu.qml
        machine/SendKeysMenu.qml
        machine/SizeRow.qml
        machine/PixelsRow.qml
        machine/KeepShapeItem.qml
        machine/ShapeRow.qml
        machine/SizeMenu.qml
        machine/ScreensMenu.qml
        machine/ScreenMenu.qml
        machine/InputMenu.qml
        machine/ToolsMenu.qml
        machine/ToolsEntries.qml
        machine/PowerEntries.qml
        machine/SendKeysEntries.qml
        machine/InputEntries.qml
        machine/SizeEntries.qml
        machine/ScreensEntries.qml
        machine/DeviceEntries.qml
        machine/SoundEntries.qml
        machine/MacMenuBar.qml
        machine/WindowMenu.qml
        machine/MoreMenu.qml
        machine/ScreenViewMenu.qml
        machine/CloseDialog.qml
        machine/ConfirmDialog.qml
        machine/ExactSizeDialog.qml
        machine/CompositeDialog.qml
        machine/LogPanel.qml
        machine/ScreenEffectsPanel.qml
        machine/EffectRow.qml
        machine/EffectSetting.qml
        machine/EffectPicker.qml
        machine/FullScreenBar.qml
        machine/TopEdgeReveal.qml
        machine/FullScreenHints.qml
        machine/ScreenName.qml
        machine/ScreenFullScreenBar.qml
        machine/GuestKeys.qml
        machine/WindowHug.qml
        machine/ScreenWindow.qml
        machine/MachineWindow.qml
        machine/OptionsDialog.qml
)

target_include_directories(bbquick PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# Its headers use Qt Quick and Qt Svg types; Qt's platform window API stays
# inside it (qt_quick_windowupdate)
target_link_libraries(bbquick PUBLIC Qt6::Qml Qt6::Quick Qt6::Svg PRIVATE Qt6::QuickControls2 Qt6::GuiPrivate)
if(APPLE)
    target_sources(bbquick PRIVATE qt_quick_appfront_macos.mm qt_quick_framefullscreen_macos.mm qt_quick_menuroles_macos.mm
        qt_quick_windowframe_macos.mm qt_quick_appkit.hpp qt_quick_screenpresents_macos.mm)
    target_link_libraries(bbquick PRIVATE "-framework AppKit" "-framework Metal" "-framework QuartzCore")
endif()
if(WIN32)
    target_sources(bbquick PRIVATE qt_quick_windowframe_windows.cpp)
endif()

# Preferences and About, in the VM manager's process or a machine's
qt_target_qml_sources(bbquick
    QML_FILES
        PageAnchor.qml
        preferences/PathPicker.qml
        preferences/PreferenceRow.qml
        preferences/ShortcutRow.qml
        preferences/ShortcutsDialog.qml
        preferences/PreferencesPage.qml
        preferences/PreferencesWindow.qml
        preferences/UpdateNews.qml
        preferences/AboutPage.qml
        preferences/AboutCard.qml
        preferences/UpdateCard.qml
        preferences/AboutDialogs.qml
        preferences/AboutWindow.qml
)
target_sources(bbquick PRIVATE
    qt_quick_about.cpp
    qt_quick_about.hpp
    qt_quick_preferences.cpp
    qt_quick_preferences.hpp
    qt_quick_keyname.hpp
    qt_quick_shortcuts.cpp
    qt_quick_shortcuts.hpp
)

# Developer tools a machine's process opens: the memory viewer and the slot
# list
qt_target_qml_sources(bbquick
    QML_FILES
        tools/ToolHeader.qml
        tools/ToolFoot.qml
        tools/HexMark.qml
        tools/HexRow.qml
        tools/MemoryWindow.qml
        tools/SlotRow.qml
        tools/SlotListWindow.qml
)
target_sources(bbquick PRIVATE
    qt_quick_memory.cpp
    qt_quick_memory.hpp
    qt_quick_slots.cpp
    qt_quick_slots.hpp
)
