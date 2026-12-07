// Whether a bar that comes with the pointer at the window's top edge is
// wanted. It comes as the pointer touches the edge and stays while the
// pointer is anywhere above the bar's bottom, or out of the window: macOS
// drops its own bars over the top in full screen, and the pointer leaves
// the window for them. It goes a moment after the pointer is down in the
// window again. It follows the pointer by the window's own events, so the
// items under the pointer keep their hover. MachineWindow's full-screen
// bar shows by it.
import QtQuick
import Beigebox.Ui

QtObject {
    id: root

    required property Window window
    // Whether the bar can come, such as in full screen
    property bool active: false
    // Up to where the pointer keeps the bar: its bottom
    property real reach: 0
    readonly property bool shown: active && wanted

    property bool wanted: false
    // The edge the pointer touches
    readonly property real edge: 4
    readonly property bool atEdge: pointer.inside && pointer.position.y <= edge
    readonly property bool held: !pointer.inside || pointer.position.y <= Math.max(reach, edge)

    readonly property PointerWatch pointer: PointerWatch {
        window: root.window
    }

    readonly property Timer linger: Timer {
        interval: 500
        onTriggered: root.wanted = false
    }

    onActiveChanged: if (!active) wanted = false
    onAtEdgeChanged: {
        if (atEdge && active) {
            wanted = true
            linger.stop()
        }
    }
    onHeldChanged: {
        if (held)
            linger.stop()
        else if (wanted)
            linger.restart()
    }
}
