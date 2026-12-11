// A byte as the memory viewer shows it, two hex digits: marked when a match
// covers it, lit when selected, underlined when it changed since the last
// refresh. HexRow shows its bytes with it; MemoryWindow's foot explains the
// marks with two of them.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    property string value: "44"
    property bool matched: false
    property bool selected: false
    property bool changed: false
    // Dims the digits, as for bytes that can't be read and column titles
    property bool dim: false

    implicitWidth: digits.contentWidth + 2
    implicitHeight: 20

    Rectangle {
        x: -1
        y: 2
        width: parent.width
        height: parent.height - 4
        radius: 2
        visible: root.matched || root.selected
        color: Theme.sel
        border.width: root.matched ? 1 : 0
        border.color: Theme.accent
    }

    Text {
        id: digits

        height: parent.height
        verticalAlignment: Text.AlignVCenter
        text: root.value
        font.family: Theme.mono
        font.pixelSize: Theme.smallSize
        font.weight: root.changed ? Theme.weightMedium : Theme.weightRegular
        color: root.dim ? Theme.fg3 : Theme.fg
    }

    Rectangle {
        y: digits.height / 2 + digits.font.pixelSize / 2 + 2
        width: digits.contentWidth
        height: 2
        visible: root.changed
        color: Theme.accent
    }
}
