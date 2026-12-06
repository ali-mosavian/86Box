// A card to pick among a few kinds of a thing, with its icon over its name,
// as the kinds of drive in Add a drive. FieldControl draws a tiles field as a
// row of them.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.AbstractButton {
    id: control

    property string iconName: ""
    property bool selected: false

    implicitWidth: 112
    implicitHeight: 76
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity
    font.family: Theme.sans
    font.pixelSize: Theme.smallSize

    Accessible.role: Accessible.RadioButton
    Accessible.name: text
    Accessible.checked: selected

    contentItem: Column {
        spacing: 6
        topPadding: 12

        Icon {
            anchors.horizontalCenter: parent.horizontalCenter
            name: control.iconName
            color: control.selected ? Theme.accent : Theme.fg2
        }

        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: control.text
            font.pixelSize: control.font.pixelSize
            font.weight: control.selected ? Theme.weightMedium : Theme.weightRegular
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
    }

    background: Rectangle {
        radius: 10
        color: control.selected ? Theme.sel : Theme.surface
        border.width: control.selected ? 2 : 1
        border.color: control.selected ? Theme.accent : control.hovered ? Theme.line2 : Theme.line
    }
}
