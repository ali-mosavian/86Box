// The bar over another screen alone in full screen, at the top centre:
// which screen it is, a screenshot of it and Leave full screen; drives,
// sound and power stay in the machine's window. The mouse at the top edge
// shows it, or the keys of Show the bar, which also move the keyboard to
// it: Tab and the arrows walk it, Escape gives the keyboard back.
// ScreenWindow holds it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

FocusScope {
    id: root

    property Machine machine
    property MachineScreen screen
    property bool screenshotTaken: false
    // The keyboard goes back to the machine
    signal done

    implicitWidth: row.implicitWidth + 22
    implicitHeight: 44

    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Screen controls")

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

        ScreenName {
            machine: root.machine
            screen: root.screen
        }

        BarSeparator {
            Layout.leftMargin: 8
            Layout.rightMargin: 4
        }

        Button {
            size: "small"
            kind: "quiet"
            iconName: root.screenshotTaken ? "check" : "camera"
            Accessible.name: qsTr("Take a screenshot of screen %1").arg(root.screen ? root.screen.index + 1 : 0)
            onClicked: root.machine.files.screenshot(false, false, root.screen.index)
        }

        Button {
            size: "small"
            kind: "quiet"
            iconName: "shrink"
            text: qsTr("Leave full screen")
            hint: root.machine ? (root.machine.keys["fullscreen"] || "") : ""
            onClicked: root.screen.fullScreen = false
        }
    }
}
