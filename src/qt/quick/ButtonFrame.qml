// The box behind a button or a pick: a surface with a line, the accent for
// primary, nothing for quiet; the hover color under the pointer.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

Rectangle {
    // The control the frame belongs to
    property T.AbstractButton control
    property string kind: "default"
    // Draws the line in the accent, for a pick whose list is open
    property bool open: false

    readonly property bool primary: kind === "primary"
    readonly property bool quiet: kind === "quiet"
    readonly property bool lit: control.hovered || control.down

    color: primary ? (lit ? Qt.lighter(Theme.accentFill, 1.08) : Theme.accentFill)
                   : lit ? Theme.hover : quiet ? "transparent" : Theme.surface
    border.width: 1
    border.color: primary ? Theme.accentFill : open ? Theme.accent : quiet ? "transparent" : Theme.line2

    FocusRing {
        visible: parent.control.visualFocus
        baseRadius: parent.radius
    }
}
