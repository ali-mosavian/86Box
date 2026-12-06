// The keyboard focus ring: 2 px of accent, 2 px outside the control's edge.
// Put it in a control's background and bind visible to the control's visualFocus.
import QtQuick
import Beigebox.Ui

Rectangle {
    // The corner radius of the control it surrounds
    property real baseRadius: Theme.radius

    readonly property real outset: Theme.focusGap + Theme.focusWidth

    anchors.fill: parent
    anchors.margins: -outset
    radius: baseRadius + outset
    color: "transparent"
    border.width: Theme.focusWidth
    border.color: Theme.accent
}
