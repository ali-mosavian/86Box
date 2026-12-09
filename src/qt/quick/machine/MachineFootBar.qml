// The machine window's foot: the device strip, with the picture's size and
// refresh rate at its end, and in its middle the screens when there are
// more than one and what the machine does now: nothing to start from, with
// the way to an install disc, a restart from one, or what the mouse does.
// The words in the middle go whole when there is no room for them, but for
// nothing to start from, which the devices fold for.
// MachineWindow holds it.
import QtQuick
import Beigebox.Ui

Rectangle {
    id: root

    property Machine machine
    readonly property alias strip: strip

    signal screensRequested(Item button)

    readonly property var screens: machine ? machine.screens : []
    readonly property bool paused: machine !== null && machine.paused
    readonly property var devices: strip.devices
    // The drive offered for an install disc, -1 with something to start from
    readonly property int startRow: devices ? devices.startRow : -1
    readonly property string restartedFrom: devices ? devices.restartedFrom : ""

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
        // Nothing to start from keeps its room: the devices fold first
        middleWidth: (screensButton.visible ? screensButton.implicitWidth + 8 : 0) + (root.startRow >= 0 ? nothingText.implicitWidth + 8 : 0)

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

            Row {
                id: nothingText

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: root.startRow >= 0 && pausedText.free >= implicitWidth
                spacing: 6

                Status {
                    anchors.verticalCenter: parent.verticalCenter
                    kind: "warn"
                    iconName: "alert"
                    text: qsTr("Nothing to start from.")
                }

                LinkButton {
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: Theme.smallSize
                    text: qsTr("Insert an install disc")
                    onClicked: strip.insertImage(root.startRow)
                }
            }

            Label {
                id: restartedText

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: root.startRow < 0 && root.restartedFrom !== "" && !root.paused && pausedText.free >= implicitWidth
                text: qsTr("Restarted to start from %1").arg(root.restartedFrom)
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }

            Label {
                id: pausedText

                readonly property real free: room.width - (screensButton.visible ? screensButton.width + 8 : 0)

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: root.paused && root.startRow < 0 && free >= implicitWidth
                text: qsTr("Disks can still be changed while paused")
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }

            MouseHint {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: wanted && !root.paused && !nothingText.visible && !restartedText.visible && pausedText.free >= implicitWidth
                machine: root.machine
            }
        }
    }
}
