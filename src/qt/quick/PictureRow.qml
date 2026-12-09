// A row in a list of machines or setups: a picture of the screen, the name
// with whatever follows it, such as a state or a year, and the main parts in
// one line. MachineRow is one, and so are the setups in NewMachineDialog.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.ItemDelegate {
    id: control

    property url picture
    property string name: ""
    property string spec: ""
    property bool favourite: false
    property bool selected: false
    // Items after the name, at the end of its line; items declared in the
    // row itself, such as handlers, stay on the row
    property alias trailing: content.trailing
    // Dim text lifts to fg2 on the selection color, to keep its contrast
    readonly property color dim: selected ? Theme.fg2 : Theme.fg3

    implicitWidth: 360
    implicitHeight: 64
    leftPadding: 10
    rightPadding: 10
    hoverEnabled: true
    focusPolicy: Qt.NoFocus

    Accessible.name: name

    background: Rectangle {
        radius: Theme.radiusRow
        color: control.selected ? Theme.sel : control.hovered ? Theme.hover : "transparent"
    }

    contentItem: ScreenRowContent {
        id: content

        picture: control.picture
        name: control.name
        spec: control.spec
        favourite: control.favourite
        dim: control.dim
    }
}
