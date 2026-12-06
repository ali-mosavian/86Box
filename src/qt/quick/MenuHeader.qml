// The name of what a menu acts on, with a dim line under it, at the top of
// the menu: "USB port 1" over "Flash drive · stick.img · 256 MB". Lines
// longer than the menu is wide end in an ellipsis.
import QtQuick
import Beigebox.Ui

Item {
    property alias text: title.text
    property alias subtext: sub.text

    implicitWidth: Math.max(title.implicitWidth, sub.visible ? sub.implicitWidth : 0) + 20
    implicitHeight: lines.implicitHeight

    Column {
        id: lines

        x: 10
        width: parent.width - 20
        topPadding: 6
        bottomPadding: 6
        spacing: 2

        Label {
            id: title

            width: parent.width
            font.weight: Theme.weightSemiBold
        }

        Label {
            id: sub

            width: parent.width
            visible: text !== ""
            color: Theme.fg3
            font.pixelSize: Theme.smallSize
        }
    }
}
