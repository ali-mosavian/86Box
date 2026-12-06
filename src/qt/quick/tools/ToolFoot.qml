// The bar at the foot of a developer tool's window: what the tool says and
// offers there, in a row under a line. The memory viewer and the slot list
// have one.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    default property alias content: row.data

    implicitHeight: Math.max(31, row.implicitHeight + 12)
    color: Theme.panel

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }

    RowLayout {
        id: row

        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 16
    }
}
