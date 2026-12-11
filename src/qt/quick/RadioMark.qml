// The round mark of one choice of several: a ring, filled with a dot when it
// is the chosen one. RadioButton and the menus' choice rows show it.
import QtQuick
import Beigebox.Ui

Rectangle {
    id: root

    property bool checked: false

    implicitWidth: 16
    implicitHeight: 16
    radius: width / 2
    color: checked ? Theme.accentFill : Theme.surface
    border.width: 1.5
    border.color: checked ? Theme.accentFill : Theme.fg3

    Rectangle {
        anchors.centerIn: parent
        width: 6
        height: 6
        radius: 3
        visible: root.checked
        color: Theme.accentOn
    }
}
