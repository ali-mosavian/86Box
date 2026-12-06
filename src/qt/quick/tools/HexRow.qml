// One row of the memory viewer: its address, sixteen bytes in hex and the
// same as text, each byte marked as HexMark says. A click selects a byte,
// with Shift the bytes up to it. MemoryWindow lists its rows with it; the
// header row is one with column titles instead.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    // The width of a character of the mono font
    required property real charWidth
    property real address: 0
    property string addressText: ""
    // The sixteen bytes, "--" where nothing is mapped, "??" where unreadable
    property var hex: []
    property string text: ""
    // Bit i is set for byte i
    property int changed: 0
    property int matched: 0
    property int selected: 0
    // The column titles, dim
    property bool header: false

    // A byte was clicked, with Shift held to extend the selection
    signal byteClicked(real address, bool extend)

    // Where byte i starts, in characters: the address, two spaces, three
    // characters a byte, and a space between the halves
    function column(i) {
        return 10 + i * 3 + (i >= 8 ? 1 : 0)
    }

    implicitWidth: (column(16) + 1 + 16) * charWidth
    implicitHeight: 20

    Label {
        height: root.height
        verticalAlignment: Text.AlignVCenter
        text: root.header ? qsTr("Address") : root.addressText
        font.family: Theme.mono
        font.pixelSize: Theme.smallSize
        color: Theme.fg3
    }

    Repeater {
        model: 16

        delegate: HexMark {
            readonly property int bit: 1 << index

            x: root.column(index) * root.charWidth
            value: root.header ? index.toString(16).toUpperCase().padStart(2, "0") : (root.hex[index] ?? "")
            dim: root.header || value === "--" || value === "??"
            matched: (root.matched & bit) !== 0
            selected: (root.selected & bit) !== 0
            changed: (root.changed & bit) !== 0

            MouseArea {
                x: -root.charWidth / 2
                width: root.charWidth * 3
                height: parent.height
                enabled: !root.header && parent.value !== ""
                onClicked: mouse => root.byteClicked(root.address + index, (mouse.modifiers & Qt.ShiftModifier) !== 0)
            }
        }
    }

    Label {
        x: (root.column(16) + 1) * root.charWidth
        height: root.height
        verticalAlignment: Text.AlignVCenter
        text: root.header ? qsTr("Text") : root.text
        font.family: Theme.mono
        font.pixelSize: Theme.smallSize
        color: root.header ? Theme.fg3 : Theme.fg2
    }
}
