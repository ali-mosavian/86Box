// A value along a track, dragged or stepped with the arrow keys, such as the
// mouse speed. committed() says the user settled on a value: on letting go,
// or at once for a key. A base control; Preferences rows use it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.Slider {
    id: control

    // The user settled on a value
    signal committed(real value)

    implicitWidth: 180
    implicitHeight: 16
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity

    onPressedChanged: if (!pressed) committed(value)
    // A key moves it without a press
    onMoved: if (!pressed) committed(value)

    background: Item {
        implicitWidth: 180
        implicitHeight: 16

        Rectangle {
            y: (parent.height - height) / 2
            width: parent.width
            height: 4
            radius: 2
            color: Theme.line2
        }

        Rectangle {
            y: (parent.height - height) / 2
            width: control.visualPosition * parent.width
            height: 4
            radius: 2
            color: Theme.accentFill
        }
    }

    handle: Rectangle {
        x: control.visualPosition * (control.availableWidth) - width / 2
        y: (control.height - height) / 2
        width: 16
        height: 16
        radius: 8
        color: control.pressed || control.hovered ? Theme.hover : Theme.surface
        border.width: 1.5
        border.color: Theme.accentFill

        FocusRing {
            visible: control.visualFocus
            baseRadius: parent.radius
        }
    }
}
