// What the mouse does now, in the machine window's foot: captured, with the
// keys that release it, or how to capture it.
import QtQuick
import Beigebox.Ui

Row {
    id: root

    property Machine machine

    readonly property bool captured: machine !== null && machine.mouse.captured
    // Whether there is anything to say
    readonly property bool wanted: captured || (machine !== null && machine.mouse.canCapture)

    visible: wanted
    spacing: 6

    Icon {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.captured
        name: "mouse"
        color: Theme.accent
    }

    Label {
        anchors.verticalCenter: parent.verticalCenter
        text: root.captured ? qsTr("Mouse captured") : qsTr("Click the screen to capture the mouse")
        font.pixelSize: Theme.smallSize
        color: root.captured ? Theme.accent : Theme.fg3
    }

    KeyHint {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.captured && text !== ""
        text: root.machine ? (root.machine.keys.release_mouse || "") : ""
    }

    Label {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.captured
        text: root.machine ? root.machine.mouse.releaseHint : ""
        font.pixelSize: Theme.smallSize
        color: Theme.accent
    }
}
