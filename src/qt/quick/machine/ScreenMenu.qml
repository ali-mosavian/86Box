// The Screen submenu of More: the rarely used sizes, screen effects and
// composite colours, the bars, and the machine's other screens. Size,
// pixels and shape are in More itself.
import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property Machine machine
    property MachineScreen screen

    signal exactSizeRequested
    signal compositeRequested

    readonly property int screenCount: machine ? machine.screens.length : 0

    title: qsTr("Screen")
    iconName: "monitor"

    SizeMenu {
        screen: root.screen
        onExactSizeRequested: root.exactSizeRequested()
    }

    MenuSeparator {}

    MenuItem {
        iconName: "sliders"
        text: qsTr("Screen effects…")
        onTriggered: root.machine.openScreenEffects()
    }

    MenuItem {
        iconName: "tv"
        text: qsTr("Composite colours…")
        subtext: qsTr("Only with a CGA card on a composite monitor.")
        enabled: root.machine !== null && root.machine.composite.available
        onTriggered: root.compositeRequested()
    }

    MenuSeparator {}

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.topBarShown
        text: qsTr("Show the top bar")
        onTriggered: root.machine.topBarShown = !ticked
    }

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.stripShown
        text: qsTr("Show the device strip")
        onTriggered: root.machine.stripShown = !ticked
    }

    MenuSeparator {}

    ScreensMenu {
        machine: root.machine
        title: qsTr("Screens")
        iconName: "windows"
        detail: String(root.screenCount)
    }
}
