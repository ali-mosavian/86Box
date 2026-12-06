// A machine in the library's list: a picture of its screen, its name, its
// state and its main parts.
import QtQuick
import QtQuick.Layouts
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

    contentItem: RowLayout {
        spacing: 12

        ScreenPicture {
            Layout.preferredWidth: 64
            Layout.preferredHeight: 48
            source: control.screenshot
            radius: Theme.radiusSmall
            edgeColor: Theme.screenEdge
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: control.name
                    font.pixelSize: Theme.largeSize
                    font.weight: Theme.weightSemiBold
                    lineHeight: 20
                    lineHeightMode: Text.FixedHeight
                }

                MachineStatus {
                    status: control.status
                    problem: control.problem
                    lastUsed: control.lastUsed
                    neutralColor: control.dim
                }
            }

            Label {
                Layout.fillWidth: true
                mono: true
                text: control.spec
                font.pixelSize: Theme.smallSize
                lineHeight: Theme.smallLineHeight
                lineHeightMode: Text.FixedHeight
                color: control.dim
            }
        }
    }
}
