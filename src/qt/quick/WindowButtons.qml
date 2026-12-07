// The window buttons Beigebox draws in a merged title bar where the system
// leaves them to the app (TitleBar): minimise, maximise or restore, and
// close, in the order the frame names them and in the system's shape:
// Windows' marks, 46 wide and the bar's full height, or GNOME's round
// buttons. Where the system draws its own, as on macOS, there are none.
import QtQuick
import QtQuick.Templates as T
import QtQuick.Window
import Beigebox.Ui

Row {
    id: root

    required property WindowFrame frame
    // By name: minimize, maximize, close
    property var names: []
    readonly property bool round: frame.buttonStyle === "gnome"
    readonly property bool maximized: Window.visibility === Window.Maximized

    leftPadding: round && names.length > 0 ? 8 : 0
    rightPadding: leftPadding
    spacing: round ? 8 : 0

    Repeater {
        model: root.names

        delegate: T.AbstractButton {
            id: button

            required property string modelData
            readonly property bool closes: modelData === "close"
            // Windows' close turns red under the pointer
            readonly property bool alarmed: !root.round && closes && (hovered || pressed)

            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            width: root.round ? 24 : 46
            height: root.round ? 24 : root.height
            hoverEnabled: true
            focusPolicy: Qt.NoFocus
            Accessible.name: modelData === "minimize" ? qsTr("Minimise")
                           : modelData === "maximize" ? (root.maximized ? qsTr("Restore") : qsTr("Maximise"))
                           : qsTr("Close")
            onClicked: root.frame.press(modelData)

            background: Rectangle {
                radius: root.round ? width / 2 : 0
                color: button.alarmed ? (button.pressed ? "#B3261A" : "#C42B1C")
                     : button.pressed ? Theme.line2
                     : button.hovered ? Theme.line
                     : root.round ? Theme.hover : "transparent"
            }

            contentItem: Item {
                Icon {
                    anchors.centerIn: parent
                    name: button.modelData === "minimize" ? "window-minimize"
                        : button.modelData === "maximize" ? (root.maximized ? "window-restore" : "window-maximize")
                        : "x"
                    color: button.alarmed ? "#FFFFFF" : Theme.fg2
                }
            }
        }
    }
}
