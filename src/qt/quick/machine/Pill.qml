// A rounded card floating over the guest's screen, as high as its row of
// content: the pause notice, the fading notices and the full-screen hints.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    default property alias content: row.data
    property real leftPadding: 14
    property real rightPadding: 14
    property real minimumHeight: 36
    property alias spacing: row.spacing

    implicitWidth: row.implicitWidth + leftPadding + rightPadding
    implicitHeight: Math.max(minimumHeight, row.implicitHeight + 12)

    BoxShadow {
        anchors.fill: parent
        anchors.margins: -reach
        radius: root.height / 2
        blur: Theme.shadowFarBlur
        offsetY: Theme.shadowFarY
        color: Theme.shadowFar
    }

    BoxShadow {
        anchors.fill: parent
        anchors.margins: -reach
        radius: root.height / 2
        blur: Theme.shadowNearBlur
        offsetY: Theme.shadowNearY
        color: Theme.shadowNear
    }

    Rectangle {
        anchors.fill: parent
        radius: root.height / 2
        color: Theme.surface
        border.width: 1
        border.color: Theme.line
    }

    Row {
        id: row

        x: root.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        spacing: 10
    }
}
