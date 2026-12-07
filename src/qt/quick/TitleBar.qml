// The bar along the top of one of Beigebox's windows, which the bars hold
// their controls in, in a row: the Library's, Preferences', a machine's, a
// screen's, the hardware's and the tools'. Where the window's frame is
// merged (WindowFrame) it is the title bar too: dragging what is not a
// control moves the window, a double-click does what the system says, a
// right-click opens the system's window menu, the system's own buttons have
// their room and Beigebox draws the ones the system leaves to it; it dims
// with the window. Elsewhere it sits under the system's title bar.
import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Beigebox.Ui

Rectangle {
    id: root

    // A tall bar, as the Library's, rather than a compact one, as a
    // machine's
    property bool tall: false
    // Its height where the system does not set it
    property real ownHeight: tall ? 49 : 41
    property real leftPadding: 12
    property real rightPadding: 12
    property alias spacing: row.spacing
    default property alias content: row.data
    readonly property alias frame: frame
    // The room beside the row: the system's buttons, Beigebox's and the
    // paddings
    readonly property real chrome: row.anchors.leftMargin + row.anchors.rightMargin
    readonly property bool dimmed: frame.merged && !root.Window.active

    implicitHeight: frame.barHeight > 0 ? frame.barHeight : ownHeight
    color: Theme.panel

    WindowFrame {
        id: frame

        window: root.Window.window
        tall: root.tall
    }

    // Under the controls, so what is not one takes the mouse
    MouseArea {
        id: titleArea

        property point pressedAt
        property bool moving: false

        anchors.fill: parent
        enabled: frame.merged
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onPressed: mouse => {
            pressedAt = Qt.point(mouse.x, mouse.y)
            moving = false
        }
        onPositionChanged: mouse => {
            if (moving || !(pressedButtons & Qt.LeftButton))
                return
            if (Math.abs(mouse.x - pressedAt.x) >= Application.styleHints.startDragDistance
                    || Math.abs(mouse.y - pressedAt.y) >= Application.styleHints.startDragDistance)
                moving = frame.startMove()
        }
        onClicked: mouse => {
            if (mouse.button === Qt.RightButton)
                frame.openSystemMenu(mapToGlobal(mouse.x, mouse.y))
        }
        onDoubleClicked: mouse => {
            if (mouse.button === Qt.LeftButton)
                frame.doubleClicked()
        }
    }

    WindowButtons {
        id: leftButtons

        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1
        frame: frame
        names: frame.leftButtons
        opacity: root.dimmed ? 0.5 : 1
    }

    RowLayout {
        id: row

        anchors.fill: parent
        anchors.leftMargin: frame.leftInset + leftButtons.width + root.leftPadding
        anchors.rightMargin: frame.rightInset + rightButtons.width + root.rightPadding
        anchors.bottomMargin: 1
        spacing: 12
        opacity: root.dimmed ? 0.5 : 1
    }

    WindowButtons {
        id: rightButtons

        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1
        frame: frame
        names: frame.rightButtons
        opacity: root.dimmed ? 0.5 : 1
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.line
    }
}
