// One choice of several, with its label. A base control, shown in Gallery for
// now.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.RadioButton {
    id: control

    implicitWidth: implicitIndicatorWidth + (text !== "" ? spacing + implicitContentWidth : 0)
    implicitHeight: Math.max(implicitIndicatorHeight, implicitContentHeight)
    padding: 0
    spacing: 8
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity
    font.family: Theme.sans
    font.pixelSize: Theme.textSize

    indicator: RadioMark {
        x: control.leftPadding
        y: (control.height - height) / 2
        checked: control.checked

        FocusRing {
            visible: control.visualFocus
            baseRadius: parent.radius
        }
    }

    contentItem: Label {
        leftPadding: control.indicator.width + control.spacing
        text: control.text
        font.pixelSize: control.font.pixelSize
    }
}
