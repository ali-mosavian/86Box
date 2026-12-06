// A check box with its label. Set tristate and checkState for a mixed state,
// as a "select all" box over a partial selection. The table checks its rows
// with it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.CheckBox {
    id: control

    readonly property bool filled: checkState !== Qt.Unchecked

    implicitWidth: implicitIndicatorWidth + (text !== "" ? spacing + implicitContentWidth : 0)
    implicitHeight: Math.max(implicitIndicatorHeight, implicitContentHeight)
    padding: 0
    spacing: 8
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity
    font.family: Theme.sans
    font.pixelSize: Theme.textSize

    indicator: Rectangle {
        implicitWidth: 16
        implicitHeight: 16
        x: control.leftPadding
        y: (control.height - height) / 2
        radius: Theme.radiusSmall
        color: control.filled ? Theme.accentFill : Theme.surface
        border.width: 1.5
        border.color: control.filled ? Theme.accentFill : Theme.fg3

        FocusRing {
            visible: control.visualFocus
            baseRadius: parent.radius
        }

        // The tick: the left and bottom sides of an 8 x 4 box, turned 45 degrees
        Item {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: -1
            width: 8
            height: 4
            rotation: -45
            visible: control.checkState === Qt.Checked

            Rectangle {
                width: 2
                height: 4
                antialiasing: true
                color: Theme.accentOn
            }

            Rectangle {
                y: 2
                width: 8
                height: 2
                antialiasing: true
                color: Theme.accentOn
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: 8
            height: 2
            radius: 1
            visible: control.checkState === Qt.PartiallyChecked
            color: Theme.accentOn
        }
    }

    contentItem: Label {
        leftPadding: control.indicator.width + control.spacing
        text: control.text
        font.pixelSize: control.font.pixelSize
    }
}
