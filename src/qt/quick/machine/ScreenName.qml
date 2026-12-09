// Which screen a window of another screen shows: the machine's name in
// full, the screen's number and its card. ScreenWindow's title bar and its
// full-screen bar lead with it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

RowLayout {
    id: root

    property Machine machine
    property MachineScreen screen

    spacing: 6

    Label {
        // In whole pixels: a layout rounds a fraction down, and the name
        // would lose its last letters
        Layout.preferredWidth: Math.ceil(implicitWidth)
        Layout.maximumWidth: Math.ceil(implicitWidth)
        text: root.machine ? root.machine.name : ""
        font.weight: Theme.weightSemiBold
    }

    Tag {
        text: qsTr("Screen %1").arg(root.screen ? root.screen.index + 1 : 0)
    }

    Label {
        Layout.fillWidth: true
        text: root.screen ? root.screen.card : ""
        font.pixelSize: Theme.smallSize
        color: Theme.fg3
    }
}
