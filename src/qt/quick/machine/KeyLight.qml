// A small light with its name that the machine switches, such as Num Lock
// or a board's Turbo LED: dim when off, bold with a green dot when lit.
import QtQuick
import Beigebox.Ui

Row {
    id: root

    property string label: ""
    property bool lit: false
    property string tip: ""

    readonly property real fullWidth: implicitWidth
    readonly property real compactWidth: implicitWidth

    height: 26
    leftPadding: 4
    rightPadding: 4
    spacing: 4

    Accessible.role: Accessible.StaticText
    Accessible.name: tip !== "" ? tip : label

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 6
        height: 6
        radius: 3
        color: root.lit ? Theme.ok : Theme.line2
    }

    Label {
        anchors.verticalCenter: parent.verticalCenter
        text: root.label
        color: root.lit ? Theme.fg : Theme.fg3
        font.pixelSize: Theme.tinySize
        font.weight: root.lit ? Theme.weightSemiBold : Theme.weightRegular
    }
}
