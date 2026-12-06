// A ready-made machine to start with: a picture of its screen, its name, its
// year and its main parts. One card in a group is picked. FirstRun shows one
// per setup.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.AbstractButton {
    id: control

    // The setup, by the names of the Library's setup roles, so a list's
    // model fills them in
    required property url picture
    required property string name
    required property int year
    required property string spec
    property bool selected: false

    readonly property color dim: selected ? Theme.fg2 : Theme.fg3

    implicitWidth: 400
    implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding
    padding: 10
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus

    Accessible.role: Accessible.RadioButton
    Accessible.name: name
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

    contentItem: ScreenRowContent {
        picture: control.picture
        pictureSize: Qt.size(96, 72)
        name: control.name
        spec: control.spec
        dim: control.dim

        Label {
            mono: true
            text: control.year
            font.pixelSize: Theme.smallSize
            color: control.dim
        }
    }
}
