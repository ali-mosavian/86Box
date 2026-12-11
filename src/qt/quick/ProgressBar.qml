// How far something is, as a filled bar. With no known value, a short piece
// runs along the bar to show it is still busy. RomSetBanner shows the ROM
// set's download with it.
import QtQuick
import Beigebox.Ui

Rectangle {
    id: root

    // From 0 to 1, or below 0 when not known
    property real value: -1
    readonly property bool known: value >= 0

    implicitWidth: 200
    implicitHeight: 6
    radius: height / 2
    color: Theme.well
    clip: true

    Accessible.role: Accessible.ProgressBar
    Accessible.name: known ? qsTr("%1% done").arg(Math.round(value * 100)) : qsTr("Busy")

    Rectangle {
        id: fill

        height: parent.height
        radius: parent.radius
        color: Theme.accentFill
        width: root.known ? Math.min(1, root.value) * root.width : root.width / 4

        XAnimator on x {
            running: !root.known && root.visible
            from: -fill.width
            to: root.width
            duration: 1400
            loops: Animation.Infinite
        }
    }

    // A known value starts at the left
    onKnownChanged: if (known) fill.x = 0
}
