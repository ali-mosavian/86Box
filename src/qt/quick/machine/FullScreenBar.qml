// The bar over a machine's picture, at the top centre, in full screen or in
// a window whose top bar is hidden: the name and how it runs, the main
// actions, the device in use, a screenshot, Power, More and full screen.
// The mouse at the top edge shows it, or its keys, which also move the
// keyboard to it: Tab and the arrows walk it, Escape gives the keyboard
// back. MachineWindow holds it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

FocusScope {
    id: root

    property Machine machine
    property bool screenshotTaken: false
    readonly property alias strip: strip

    signal sendKeysRequested(Item button)
    signal powerRequested(Item button)
    signal moreRequested(Item button)
    signal turnOffRequested
    // The keyboard goes back to the machine
    signal done

    function keys(name) {
        return machine ? (machine.keys[name] || "") : ""
    }

    implicitWidth: row.implicitWidth + 22
    implicitHeight: 44

    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Machine controls")

    Keys.onEscapePressed: root.done()
    Keys.onLeftPressed: nextItemInFocusChain(false).forceActiveFocus()
    Keys.onRightPressed: nextItemInFocusChain(true).forceActiveFocus()

    PopoverFrame {
        anchors.fill: parent
    }

    RowLayout {
        id: row

        anchors.verticalCenter: parent.verticalCenter
        x: 14
        spacing: 4

        Label {
            text: root.machine ? root.machine.name : ""
            font.weight: Theme.weightSemiBold
        }

        RunStatus {
            Layout.leftMargin: 6
            machine: root.machine
            onTurnOffRequested: root.turnOffRequested()
        }

        BarSeparator {
            Layout.leftMargin: 8
            Layout.rightMargin: 8
        }

        RunButtons {
            id: run

            machine: root.machine
            onSendKeysRequested: button => root.sendKeysRequested(button)
        }

        BarSeparator {
            visible: strip.implicitWidth > 0
        }

        DeviceStrip {
            id: strip

            machine: root.machine
            compact: true
        }

        BarSeparator {}

        Button {
            size: "small"
            kind: "quiet"
            iconName: root.screenshotTaken ? "check" : "camera"
            Accessible.name: qsTr("Take a screenshot")
            onClicked: root.machine.files.screenshot(false, false)
        }

        Button {
            id: power

            size: "small"
            kind: "quiet"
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

        Button {
            readonly property bool full: root.machine !== null && root.machine.fullScreen

            size: "small"
            kind: "quiet"
            iconName: full ? "shrink" : "expand"
            text: full ? qsTr("Leave full screen") : qsTr("Full screen")
            hint: root.keys("fullscreen")
            onClicked: root.machine.fullScreen = !full
        }
    }
}
