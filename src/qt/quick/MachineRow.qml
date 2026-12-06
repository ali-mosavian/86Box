// A machine in the library's list: a picture of its screen, its name, its
// state and its main parts.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.ItemDelegate {
    id: control

    // The machine, by the names of the Library's roles, so a list's model
    // fills them in
    required property string name
    required property string spec
    required property int status
    required property string problem
    required property var lastUsed
    required property url screenshot
    property bool selected: false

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
        picture: control.screenshot
        name: control.name
        spec: control.spec
        dim: control.dim

        MachineStatus {
            status: control.status
            problem: control.problem
            lastUsed: control.lastUsed
            neutralColor: control.dim
        }
    }
}
