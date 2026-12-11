// The card under popovers and menus: the surface, a line, rounded corners and
// two shadows, a near sharp one and a far soft one. Popover, Menu and the
// table's floating bar draw it; Tip draws it with smaller corners.
import QtQuick
import Beigebox.Ui

Item {
    property real radius: Theme.radiusPopover
    property color color: Theme.surface

    BoxShadow {
        anchors.fill: parent
        anchors.margins: -reach
        radius: parent.radius
        blur: Theme.shadowFarBlur
        offsetY: Theme.shadowFarY
        color: Theme.shadowFar
    }

    BoxShadow {
        anchors.fill: parent
        anchors.margins: -reach
        radius: parent.radius
        blur: Theme.shadowNearBlur
        offsetY: Theme.shadowNearY
        color: Theme.shadowNear
    }

    Rectangle {
        anchors.fill: parent
        radius: parent.radius
        color: parent.color
        border.width: 1
        border.color: Theme.line
    }
}
