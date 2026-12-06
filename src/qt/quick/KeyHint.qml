// A key or key combination, such as "Ctrl K", in a small outlined box.
// Buttons, fields, menus and KeyHints show keys with it.
import QtQuick
import Beigebox.Ui

Rectangle {
    id: root

    property alias text: label.text
    // On a primary button the key takes the button's text color
    property bool overAccent: false

    implicitWidth: label.implicitWidth + 10
    implicitHeight: 18
    radius: Theme.radiusSmall
    color: "transparent"
    border.width: 1
    border.color: overAccent ? Theme.accentOn : Theme.line2

    Accessible.role: Accessible.StaticText
    Accessible.name: text

    Label {
        id: label

        anchors.centerIn: parent
        mono: true
        font.pixelSize: Theme.tinySize
        color: root.overAccent ? Theme.accentOn : Theme.fg2
    }
}
