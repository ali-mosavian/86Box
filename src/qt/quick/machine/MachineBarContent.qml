// What the machine window's top bar holds, left to right: back to the
// library, the machine's name and how it runs, its main actions, a
// screenshot, full screen, and the Power and More menus. shortness says how
// short of room it is: 1 shows Send keys by its icon, 2 also Pause and
// Power, 3 also the speed; the name gives way last, and Full screen keeps
// its name. MachineBar holds it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

RowLayout {
    id: root

    property Machine machine
    property int shortness: 0
    // A screenshot was just taken: the camera shows a tick
    property bool screenshotTaken: false

    // The narrowest the name gets before the bar stops giving way
    readonly property int nameMinimum: 60
    // For the bar's room
    readonly property real sendKeysWidth: run.sendKeysWidth
    readonly property real nameSlack: Math.max(0, name.implicitWidth - nameMinimum)

    signal sendKeysRequested(Item button)
    signal powerRequested(Item button)
    signal moreRequested(Item button)

    spacing: 4

    Button {
        visible: root.machine !== null && root.machine.supervised
        size: "small"
        kind: "quiet"
        iconName: "grid"
        Accessible.name: qsTr("Back to the library")
        onClicked: root.machine.showLibrary()
    }

    Label {
        id: name

        Layout.leftMargin: 4
        Layout.fillWidth: true
        // In whole pixels: a layout rounds a fraction down, and the name
        // would lose its last letters
        Layout.minimumWidth: Math.min(Math.ceil(implicitWidth), root.nameMinimum)
        Layout.preferredWidth: Math.ceil(implicitWidth)
        Layout.maximumWidth: Math.ceil(implicitWidth)
        text: root.machine ? root.machine.name : ""
        font.weight: Theme.weightSemiBold
    }

    RunStatus {
        Layout.leftMargin: 6
        machine: root.machine
        brief: root.shortness >= 3
    }

    Item {
        Layout.fillWidth: true
    }

    RunButtons {
        id: run

        machine: root.machine
        shortSendKeys: root.shortness >= 1
        shortPause: root.shortness >= 2
        onSendKeysRequested: button => root.sendKeysRequested(button)
    }

    BarSeparator {}

    Button {
        size: "small"
        kind: "quiet"
        iconName: root.screenshotTaken ? "check" : "camera"
        hint: root.machine?.keys.screenshot ?? ""
        Accessible.name: qsTr("Take a screenshot")
        onClicked: root.machine.files.screenshot(false, false)
    }

    // One of the main actions: named however short of room the bar is
    Button {
        size: "small"
        kind: "quiet"
        iconName: "expand"
        text: qsTr("Full screen")
        hint: root.machine?.keys.fullscreen ?? ""
        hintAsTip: true
        onClicked: root.machine.fullScreen = true
    }

    BarSeparator {}

    Button {
        id: power

        size: "small"
        kind: "quiet"
        compact: root.shortness >= 2
        iconName: "power"
        trailingIconName: "down"
        text: qsTr("Power")
        onClicked: root.powerRequested(power)
    }

    Button {
        id: more

        size: "small"
        kind: "quiet"
        iconName: "more"
        Accessible.name: qsTr("More: view, hardware, machine")
        onClicked: root.moreRequested(more)
    }
}
