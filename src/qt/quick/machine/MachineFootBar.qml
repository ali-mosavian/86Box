// The machine window's foot: the device strip, with the picture's size and
// refresh rate at its end, and in its middle the screens when there are
// more than one and what the mouse does. The words in the middle go whole
// when there is no room for them. MachineWindow holds it.
import QtQuick
import Beigebox.Ui

Rectangle {
    id: root

    property Machine machine
    readonly property alias strip: strip

    signal screensRequested(Item button)

    readonly property var screens: machine ? machine.screens : []
    readonly property bool paused: machine !== null && machine.paused

    implicitHeight: 33
    color: Theme.panel

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }

    DeviceStrip {
        id: strip

        anchors.fill: parent
        anchors.topMargin: 1
        machine: root.machine
        middleWidth: screensButton.visible ? screensButton.implicitWidth + 8 : 0

        // What the machine does now, at the end of the free room
        middle: Item {
            id: room

            anchors.fill: parent

            Button {
                id: screensButton

                anchors.verticalCenter: parent.verticalCenter
                visible: root.screens.length > 1
                size: "small"
                kind: "quiet"
                iconName: "windows"
                text: qsTr("%1 screens").arg(root.screens.length)
                onClicked: root.screensRequested(screensButton)
            }

            Label {
                id: pausedText

                readonly property real free: room.width - (screensButton.visible ? screensButton.width + 8 : 0)

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: root.paused && free >= implicitWidth
                text: qsTr("Disks can still be changed while paused")
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }

            MouseHint {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: wanted && !root.paused && pausedText.free >= implicitWidth
                machine: root.machine
            }
        }
    }
}
