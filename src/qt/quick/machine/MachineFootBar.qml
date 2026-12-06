// The machine window's foot: the device strip, the screens when there are
// more than one, what the mouse does, and the size and refresh rate of the
// guest's picture. The words in the middle go whole when there is no room
// for them. MachineWindow holds it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    property Machine machine

    signal screensRequested(Item button)

    readonly property var screens: machine ? machine.screens : []
    readonly property MachineScreen first: screens.length > 0 ? screens[0] : null
    readonly property bool paused: machine !== null && machine.paused

    implicitHeight: 33
    color: Theme.panel

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }

    RowLayout {
        anchors.fill: parent
        anchors.topMargin: 1
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        spacing: 4

        DeviceStrip {
            machine: root.machine
        }

        BarSeparator {
            visible: screensButton.visible
        }

        Button {
            id: screensButton

            visible: root.screens.length > 1
            size: "small"
            kind: "quiet"
            iconName: "windows"
            text: qsTr("%1 screens").arg(root.screens.length)
            onClicked: root.screensRequested(screensButton)
        }

        // What the machine does now, at the end of the free room
        Item {
            id: room

            Layout.fillWidth: true
            Layout.fillHeight: true

            Label {
                id: pausedText

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: root.paused && room.width >= implicitWidth
                text: qsTr("Disks can still be changed while paused")
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }

            MouseHint {
                id: hint

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: wanted && !root.paused && room.width >= implicitWidth
                machine: root.machine
            }
        }

        BarSeparator {}

        PictureSize {
            screen: root.first
        }
    }
}
