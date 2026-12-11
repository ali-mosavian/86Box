// A machine's picture of its screen, or its icon on a tile while it has
// none, where the picture will be. ScreenRowContent, MachineTable and
// DetailPicture show it.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    property url source
    property real radius: Theme.radiusSmall
    // The icon's size on the tile
    property real iconSize: 16

    readonly property bool hasPicture: source.toString() !== ""

    ScreenPicture {
        anchors.fill: parent
        visible: root.hasPicture
        source: root.source
        radius: root.radius
        edgeColor: Theme.screenEdge
    }

    Rectangle {
        anchors.fill: parent
        visible: !root.hasPicture
        radius: root.radius
        color: Theme.well
        border.width: 1
        border.color: Theme.line

        Icon {
            anchors.centerIn: parent
            width: root.iconSize
            height: root.iconSize
            name: "chip"
            color: Theme.fg2
        }
    }
}
