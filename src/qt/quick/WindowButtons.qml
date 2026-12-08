// The window buttons Beigebox draws in a merged title bar where the system
// leaves them to the app (TitleBar): minimise, maximise or restore, and
// close, in the order the frame names them and in the system's shape:
// Windows' marks, 46 wide and the bar's full height, or GNOME's round
// buttons. Where the system draws its own, as on macOS, there are none.
// Each tells the frame where it sits, for a system that treats one as its
// own and follows the pointer on it (Windows' maximise, for its snap
// layouts), and shows that system's hover and press as its own. Maximise
// is off while the window can't be maximised, as one that hugs its picture.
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
            readonly property bool lit: hovered || root.frame.hoveredButton === modelData
            readonly property bool held: pressed || root.frame.pressedButton === modelData
            // Windows' close turns red under the pointer
            readonly property bool alarmed: !root.round && closes && (lit || held)
            // In the window, as the bar's width moves it
            readonly property rect place: {
                root.x; root.y; x; y; width; height; root.Window.width
                return mapToItem(null, 0, 0, width, height)
            }

            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            width: root.round ? 24 : 46
            height: root.round ? 24 : root.height
            enabled: modelData !== "maximize" || root.maximized || root.frame.canMaximize
            opacity: enabled ? 1 : Theme.disabledOpacity
            hoverEnabled: true
            focusPolicy: Qt.NoFocus
            Accessible.name: modelData === "minimize" ? qsTr("Minimise")
                           : modelData === "maximize" ? (root.maximized ? qsTr("Restore") : qsTr("Maximise"))
                           : qsTr("Close")
            onClicked: root.frame.press(modelData)
            onPlaceChanged: root.frame.place(modelData, place)
            Component.onCompleted: root.frame.place(modelData, place)

            background: Rectangle {
                radius: root.round ? width / 2 : 0
                color: button.alarmed ? (button.held ? "#B3261A" : "#C42B1C")
                     : button.held ? Theme.line2
                     : button.lit ? Theme.line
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
