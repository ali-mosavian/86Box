// The bar along the top of a developer tool's window: the tool's icon and
// name, the machine it looks at, then what the tool puts there, in a row. The
// memory viewer and the slot list have one.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    property string iconName
    property string title
    property string machineName
    default property alias content: row.data

    implicitHeight: 38
    color: Theme.panel

    RowLayout {
        id: row

        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 4

        Icon {
            name: root.iconName
            color: Theme.fg2
        }

        Label {
            Layout.leftMargin: 4
            text: root.title
            font.weight: Theme.weightSemiBold
            Accessible.role: Accessible.Heading
        }

        Label {
            Layout.leftMargin: 6
            text: root.machineName
            font.pixelSize: Theme.smallSize
            color: Theme.fg3
        }
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.line
    }
}
