// One of a few choices as a card: a round mark, its name and a line on what
// it does. One card of a group is picked, as in the machine's close
// question.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.AbstractButton {
    id: control

    property string subtext: ""
    property bool selected: false

    implicitWidth: 400
    implicitHeight: 52
    leftPadding: 12
    rightPadding: 12
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    font.family: Theme.sans
    font.pixelSize: Theme.textSize
    font.weight: Theme.weightSemiBold

    Accessible.role: Accessible.RadioButton
    Accessible.name: text
    Accessible.checked: selected

    background: Rectangle {
        radius: Theme.radiusRow
        color: control.selected ? Theme.sel : Theme.surface
        border.color: control.selected ? Theme.accent : control.hovered ? Theme.line2 : Theme.line
        // The picked card's edge is twice as strong
        border.width: control.selected ? 2 : 1

        FocusRing {
            visible: control.visualFocus
            baseRadius: Theme.radiusRow
        }
    }

    contentItem: Row {
        spacing: 12

        RadioMark {
            anchors.verticalCenter: parent.verticalCenter
            checked: control.selected
        }

        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: control.availableWidth - 28

            Label {
                width: parent.width
                text: control.text
                font.pixelSize: control.font.pixelSize
                font.weight: control.font.weight
            }

            Label {
                width: parent.width
                visible: text !== ""
                text: control.subtext
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }
        }
    }
}
