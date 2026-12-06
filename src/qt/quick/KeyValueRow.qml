// A part of a machine in a list of parts: its name, its value with an
// optional dim detail, and an arrow that says the row opens it.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

T.AbstractButton {
    id: control

    property string name: ""
    property string value: ""
    property string detail: ""

    implicitWidth: 320
    implicitHeight: 36
    leftPadding: 8
    rightPadding: 8
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus

    Accessible.name: name + ": " + value

    background: Rectangle {
        radius: Theme.radiusControl
        color: control.hovered ? Theme.hover : "transparent"

        FocusRing {
            visible: control.visualFocus
            baseRadius: parent.radius
        }
    }

    contentItem: RowLayout {
        spacing: 12

        Label {
            Layout.preferredWidth: 88
            text: control.name
            color: Theme.fg3
        }

        // The value, then its detail in the same line, dim
        RowLayout {
            Layout.fillWidth: true
            spacing: 4

            Label {
                Layout.fillWidth: control.detail === ""
                text: control.value
            }

            Label {
                Layout.fillWidth: true
                visible: control.detail !== ""
                text: control.detail
                color: Theme.fg3
            }
        }

        Icon {
            name: "right"
            color: Theme.fg3
        }
    }
}
