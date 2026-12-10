// The More menu of the machine's window: full screen, its devices while the
// strip is hidden, its hardware, folder and picture in the Library; the first
// screen's size, pixels, screen effects and shape; volume and fast forward;
// submenus for the screen, the mouse and keyboard, tools, and help, with
// every keyboard shortcut. Every entry of the old window's menus has its
// place here, in the bars or in Preferences.
import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property Machine machine
    property string productName: ""

    signal devicesRequested
    signal exactSizeRequested
    signal compositeRequested
    signal logRequested
    signal optionsRequested(string title, var fields, var apply)

    readonly property MachineScreen screen: machine && machine.screens.length > 0 ? machine.screens[0] : null

    function keys(name) {
        return machine ? (machine.keys[name] || "") : ""
    }

    // As the bar's button, in and out of full screen
    MenuItem {
        readonly property bool full: root.machine !== null && root.machine.fullScreen

        iconName: full ? "shrink" : "expand"
        text: full ? qsTr("Leave full screen") : qsTr("Full screen")
        hint: root.keys("fullscreen")
        onTriggered: root.machine.fullScreen = !full
    }

    // The way to the drives' menus while the strip is hidden, as the old
    // Media menu stayed; full screen has its own Devices button
    MenuItem {
        visible: root.machine !== null && !root.machine.stripShown && !root.machine.fullScreen
        height: visible ? implicitHeight : 0
        iconName: "hdd"
        text: qsTr("Devices")
        onTriggered: root.devicesRequested()
    }

    MenuItem {
        iconName: "sliders"
        text: Phrases.changeHardware()
        hint: root.keys("change_hardware")
        onTriggered: root.machine.openHardware()
    }

    MenuItem {
        iconName: "folder"
        text: qsTr("Open its folder")
        onTriggered: root.machine.files.openMachineFolder()
    }

    // The screen as it is now becomes its picture in the Library, kept
    MenuItem {
        iconName: "camera"
        text: qsTr("Use this screen as its picture")
        onTriggered: root.machine.files.useScreenAsPicture()
    }

    MenuSeparator {}

    SizeRow {
        screen: root.screen
    }

    PixelsRow {
        screen: root.screen
    }

    // Under Pixels, as both shape what the picture looks like
    MenuItem {
        iconName: "sliders"
        text: qsTr("Screen effects…")
        onTriggered: root.machine.openScreenEffects()
    }

    KeepShapeItem {
        screen: root.screen
    }

    ShapeRow {
        screen: root.screen
    }

    MenuSeparator {}

    MenuControl {
        iconName: "volume"
        text: qsTr("Volume")

        Slider {
            width: 110
            value: root.machine ? root.machine.volume : 0
            onMoved: root.machine.volume = value
            Accessible.name: qsTr("Volume")
        }
    }

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.fastForward
        text: qsTr("Fast forward")
        hint: root.keys("fast_forward")
        enabled: root.machine !== null && root.machine.canFastForward
        onTriggered: root.machine.setFastForward(!ticked)
    }

    MenuSeparator {}

    ScreenMenu {
        machine: root.machine
        screen: root.screen
        onExactSizeRequested: root.exactSizeRequested()
        onCompositeRequested: root.compositeRequested()
    }

    InputMenu {
        machine: root.machine
    }

    ToolsMenu {
        machine: root.machine
        onLogRequested: root.logRequested()
        onOptionsRequested: (title, fields, apply) => root.optionsRequested(title, fields, apply)
    }

    MenuSeparator {}

    MenuItem {
        iconName: "sliders"
        text: qsTr("Preferences…")
        onTriggered: root.machine.openPreferences()
    }

    Menu {
        title: qsTr("Help and About")
        iconName: "help"

        // As Help in the Library: Preferences' full list
        MenuItem {
            iconName: "keyboard"
            text: Phrases.keyboardShortcuts()
            onTriggered: root.machine.openShortcuts()
        }

        // Only once the build names Beigebox's own documentation, as in
        // the Library
        MenuItem {
            visible: root.machine !== null && root.machine.documentationUrl !== ""
            height: visible ? implicitHeight : 0
            iconName: "external"
            text: qsTr("Documentation")
            onTriggered: root.machine.openDocumentation()
        }

        // Only in a build that checks, as in the Library
        MenuItem {
            visible: root.machine !== null && root.machine.checksForUpdates
            height: visible ? implicitHeight : 0
            iconName: "download"
            text: qsTr("Check for updates…")
            onTriggered: root.machine.checkForUpdates()
        }

        MenuItem {
            iconName: "info"
            text: qsTr("About %1").arg(root.productName)
            onTriggered: root.machine.openAbout()
        }
    }
}
