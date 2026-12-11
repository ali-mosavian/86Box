// What the machine window's top bar holds, left to right: back to the
// library, the machine's name and how it runs, its main actions, a
// screenshot, full screen, and the Power and More menus. shortness says how
// short of room it is, one step at a time up to lastStep: 1 shows the way
// back by its icon, 2 also Send keys, 3 also Pause and Power, 4 shows the
// speed by its dot; the name gives way last, to a stub it keeps to be read
// and dragged by, and Full screen keeps its name. MachineBar holds it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

RowLayout {
    id: root

    property Machine machine
    property int shortness: 0
    // A screenshot was just taken: the camera shows a tick
    property bool screenshotTaken: false
    // The keyboard is on the bar: its gap says what Tab and Esc do, where
    // they fit
    property bool keysHere: false

    // The narrowest the name gets before the bar stops giving way
    readonly property int nameMinimum: 60
    // Its last step, the one it is narrowest at
    readonly property int lastStep: 4
    readonly property real nameSlack: Math.max(0, name.implicitWidth - nameMinimum)

    signal sendKeysRequested(Item button)
    signal powerRequested(Item button)
    signal moreRequested(Item button)
    signal turnOffRequested

    spacing: 4

    Button {
        visible: root.machine !== null && root.machine.supervised
        size: "small"
        kind: "quiet"
        compact: root.shortness >= 1
        iconName: "grid"
        text: qsTr("Library")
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
        brief: root.shortness >= 4
        onTurnOffRequested: root.turnOffRequested()
    }

    // With the keyboard on the bar, what Tab and Esc do: in the gap where
    // they fit, else on a pill under the bar's start
    Item {
        id: gap

        readonly property var hints: [
            { key: qsTr("Tab"), text: qsTr("goes on, into the strip") },
            { key: qsTr("Esc"), text: qsTr("back to the machine") }
        ]
        readonly property bool fits: inGap.implicitWidth <= width - 16

        Layout.fillWidth: true
        Layout.fillHeight: true

        KeyHints {
            id: inGap

            anchors.centerIn: parent
            visible: root.keysHere && gap.fits
            hints: gap.hints
        }

        Pill {
            x: -gap.x
            y: root.height + 10
            visible: root.keysHere && !gap.fits

            KeyHints {
                anchors.verticalCenter: parent.verticalCenter
                hints: gap.hints
            }
        }
    }

    RunButtons {
        id: run

        machine: root.machine
        shortSendKeys: root.shortness >= 2
        shortPause: root.shortness >= 3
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
        compact: root.shortness >= 3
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
