// A drive of a machine: what kind it is and the image in it, if any, and
// for an empty CD or floppy drive the way to put one in. MachineDetail
// lists the drives with it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    // "hdd", "cd", "floppy" or "removable"
    property string kind: "hdd"
    property string name: ""
    property string image: ""
    property string detail: ""
    // The button's words for an empty CD or floppy drive; none without
    property string insertText: ""
    // Whether it takes a click now
    property bool canInsert: true

    signal insertRequested

    implicitWidth: 320
    implicitHeight: 44
    radius: Theme.radiusControl
    color: hover.hovered ? Theme.hover : "transparent"

    HoverHandler {
        id: hover
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        spacing: 10

        Icon {
            name: root.kind === "removable" ? "hdd" : root.kind
            color: Theme.fg3
        }

        Label {
            Layout.preferredWidth: 88
            text: root.name
        }

        Label {
            Layout.fillWidth: true
            mono: root.image !== ""
            text: root.image === "" ? qsTr("Empty") : root.detail === "" ? root.image : root.image + " · " + root.detail
            font.pixelSize: Theme.smallSize
            color: Theme.fg3
        }

        Button {
            visible: root.insertText !== "" && root.image === "" && (root.kind === "cd" || root.kind === "floppy")
            size: "small"
            enabled: root.canInsert
            text: root.insertText
            onClicked: root.insertRequested()
        }
    }
}
