// The way into the command palette, drawn as a search field: one place to find
// machines, parts and commands. It sits in TopBar and opens CommandPalette.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

T.AbstractButton {
    id: control

    implicitWidth: 440
    implicitHeight: Theme.controlHeight
    leftPadding: 10
    rightPadding: 8
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    text: qsTr("Search machines, parts and commands")

    Accessible.role: Accessible.Button
    Accessible.name: text

    background: Rectangle {
        radius: Theme.radius
        color: Theme.bg
        border.width: 1
        border.color: control.hovered ? Theme.line2 : Theme.line

        FocusRing {
            visible: control.visualFocus
            baseRadius: parent.radius
        }
    }

    contentItem: RowLayout {
        spacing: 8

        Icon {
            name: "search"
            color: control.hovered ? Theme.fg2 : Theme.fg3
        }

        Label {
            Layout.fillWidth: true
            text: control.text
            color: control.hovered ? Theme.fg2 : Theme.fg3
        }

        KeyHint {
            text: "Ctrl K"
        }
    }
}
