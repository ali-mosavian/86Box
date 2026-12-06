// A value picked along a line by dragging its knob, such as a volume. The
// keys move it too; set stepSize for whole steps, such as decibels. The
// machine's volume, the composite colours and the sound panel use it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.Slider {
    id: control

    implicitWidth: 180
    implicitHeight: 16
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity

    Accessible.role: Accessible.Slider

    background: Item {
        Rectangle {
            x: 0
            y: (control.height - height) / 2
            width: control.width
            height: 4
            radius: 2
            color: Theme.line2
        }

        Rectangle {
            x: 0
            y: (control.height - height) / 2
            width: control.visualPosition * control.width
            height: 4
            radius: 2
            color: Theme.accentFill
        }
    }

    handle: Rectangle {
        x: control.visualPosition * (control.width - width)
        y: (control.height - height) / 2
        width: 16
        height: 16
        radius: 8
        color: Theme.surface
        border.width: 1.5
        border.color: Theme.accentFill

        FocusRing {
            visible: control.visualFocus
            baseRadius: parent.radius
        }
    }
}
