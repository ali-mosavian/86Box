// A part of a machine in a list of parts: its name, its value with an optional
// dim detail, and an arrow that says the row opens it. MachineDetail lists the
// parts with it.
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

        // The value, then its detail in the same line, dim. The value takes
        // the room it needs first; the detail has what is left.
        Item {
            id: values

            Layout.fillWidth: true
            implicitWidth: value.implicitWidth + (control.detail !== "" ? gap + detail.implicitWidth : 0)
            implicitHeight: value.implicitHeight

            readonly property int gap: 4

            Label {
                id: value

                width: Math.min(implicitWidth, values.width)
                height: parent.height
                text: control.value
            }

            Label {
                id: detail

                x: value.width + values.gap
                width: Math.max(0, values.width - x)
                height: parent.height
                visible: control.detail !== "" && width > 0
                text: control.detail
                color: Theme.fg3
            }
        }

        Icon {
            name: "right"
            color: Theme.fg3
            opacity: control.enabled ? 1 : Theme.disabledOpacity
        }
    }
}
