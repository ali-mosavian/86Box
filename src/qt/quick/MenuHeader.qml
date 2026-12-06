// The name of what a menu acts on, with a dim line under it, at the top of
// the menu: "USB port 1" over "Flash drive · stick.img · 256 MB".
import QtQuick
import Beigebox.Ui

Column {
    property alias text: title.text
    property alias subtext: sub.text

    topPadding: 6
    bottomPadding: 6
    leftPadding: 10
    rightPadding: 10
    spacing: 2

    Label {
        id: title

        font.weight: Theme.weightSemiBold
    }

    Label {
        id: sub

        visible: text !== ""
        color: Theme.fg3
        font.pixelSize: Theme.smallSize
    }
}
