// A slider on a thin track: the filled part in the accent, a round knob.
// Arrow keys move it a step; moved says the user changed it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.Slider {
    id: control

    implicitWidth: 150
    implicitHeight: 24
    stepSize: 1
    snapMode: T.Slider.SnapAlways
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity

    background: Item {
        x: control.leftPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        width: control.availableWidth
        height: 4

        Rectangle {
            anchors.fill: parent
            radius: 2
            color: Theme.line2
        }

        Rectangle {
            width: control.visualPosition * parent.width
            height: parent.height
            radius: 2
            color: Theme.accentFill
        }
    }

    handle: Rectangle {
        x: control.leftPadding + control.visualPosition * (control.availableWidth - width)
        y: control.topPadding + (control.availableHeight - height) / 2
        width: 16
        height: 16
        radius: 8
        color: Theme.surface
        border.width: 1.5
        border.color: Theme.accentFill

        FocusRing {
            baseRadius: parent.radius
            visible: control.visualFocus
        }
    }
}
