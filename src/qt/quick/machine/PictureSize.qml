// A screen's picture size and refresh rate, such as "640 × 480 · 60 Hz", at
// the end of the machine's foot bars.
import QtQuick
import Beigebox.Ui

Label {
    id: root

    property MachineScreen screen

    readonly property string size: screen && screen.size.width > 0 ? qsTr("%1 × %2").arg(screen.size.width).arg(screen.size.height) : ""

    mono: true
    text: screen && screen.rate !== "" && size !== "" ? qsTr("%1 · %2").arg(size).arg(screen.rate) : size
    font.pixelSize: Theme.smallSize
    color: Theme.fg3
}
