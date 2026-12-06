// One of the machine's other screens in its own, lighter window: its name
// and card, a screenshot, full screen and its own size, pixels and shape;
// drives, sound and power stay in the machine's window. Closing it only
// hides it; the Screens menu brings it back. It opens where it was left,
// else beside the machine's window. MachineWindow makes one for each other
// screen.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Window {
    id: root

    property Machine machine
    property MachineScreen screen
    property string productName: ""
    // The machine's window: this one follows it, and opens beside it
    property Window host: null
    property bool hostShown: true
    // Whether the machine's window has hugged its first picture
    property bool hostSized: true
    // Set once it has its first place; beside a machine's window that had
    // yet to take its size, it moves once more when that has
    property bool placed: false
    property bool besideUnsized: false
    // Put beside the machine's window: it moves out of that window's way
    // when that one grows over it, as for the machine's next picture
    property bool besideHost: false

    readonly property bool wanted: screen !== null && screen.shown && hostShown

    readonly property int number: screen ? screen.index + 1 : 0
    readonly property real barsHeight: bar.height + foot.height

    function showScreenshot(file) {
        area.showScreenshot(file)
    }

    function placeBesideHost() {
        if (!host)
            return
        WindowPlace.placeBeside(root, host)
        besideHost = true
    }

    function moveOutOfHostsWay() {
        if (WindowPlace.overlap(root, host))
            placeBesideHost()
    }

    function placeFirst() {
        if (placed)
            return
        // At the size it shows at, so it fits where it goes
        if (hug.hugs) {
            width = hug.huggingSize.width
            height = hug.huggingSize.height
        }
        const kept = screen.keptPlace()
        if (WindowPlace.reachable(kept)) {
            x = kept.x
            y = kept.y
            if (screen.resizable) {
                width = kept.width
                height = kept.height + barsHeight
            }
        } else {
            placeBesideHost()
            besideUnsized = !hostSized
        }
        const maximized = screen.maximized
        placed = true
        if (maximized)
            showMaximized()
    }

    // Kept as it moves and as it is sized, while it is a plain window
    function keepPlace() {
        if (placed && visibility === Window.Windowed)
            screen.keepPlace(Qt.rect(x, y, width, height - barsHeight))
    }

    title: machine ? qsTr("%1 · Screen %2").arg(machine.name).arg(number) : ""
    color: Theme.panel
    visible: wanted && placed
    width: 640
    height: 480 + barsHeight

    Component.onCompleted: if (wanted) placeFirst()
    onWantedChanged: if (wanted) placeFirst()
    onXChanged: keepPlace()
    onYChanged: keepPlace()
    onWidthChanged: keepPlace()
    onHeightChanged: keepPlace()

    onHostSizedChanged: {
        if (hostSized && besideUnsized) {
            besideUnsized = false
            // Once the machine's window has its new size
            Qt.callLater(placeBesideHost)
        }
    }

    // Once the machine's window has its new place or size
    Connections {
        target: root.besideHost && root.visible ? root.host : null

        function onXChanged() {
            Qt.callLater(root.moveOutOfHostsWay)
        }

        function onYChanged() {
            Qt.callLater(root.moveOutOfHostsWay)
        }

        function onWidthChanged() {
            Qt.callLater(root.moveOutOfHostsWay)
        }

        function onHeightChanged() {
            Qt.callLater(root.moveOutOfHostsWay)
        }
    }

    onClosing: close => {
        close.accepted = false
        root.screen.shown = false
    }
    onVisibilityChanged: {
        if (!screen || !placed)
            return
        screen.fullScreen = root.visibility === Window.FullScreen
        // Hidden or minimised, it keeps whether it was maximised
        if (root.visibility === Window.Windowed || root.visibility === Window.Maximized)
            screen.maximized = root.visibility === Window.Maximized
        keepPlace()
    }

    minimumWidth: hug.minimumSize.width
    minimumHeight: hug.minimumSize.height
    maximumWidth: hug.maximumSize.width
    maximumHeight: hug.maximumSize.height

    WindowHug {
        id: hug

        window: root
        screen: root.screen
        barsHeight: root.barsHeight
    }

    Connections {
        target: root.screen

        function onFullScreenChanged() {
            // The size limits go first, or the window manager keeps them
            hug.fullScreen = root.screen.fullScreen
            if (root.screen.fullScreen && root.visibility !== Window.FullScreen)
                root.showFullScreen()
            else if (!root.screen.fullScreen && root.visibility === Window.FullScreen)
                root.showNormal()
        }

        function onRaiseRequested() {
            root.raise()
            root.requestActivate()
        }

        function onWindowSizeRequested(size) {
            if (root.visibility !== Window.Windowed)
                root.showNormal()
            root.width = size.width
            root.height = size.height + root.barsHeight
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            id: bar

            Layout.fillWidth: true
            implicitHeight: 37
            visible: root.visibility !== Window.FullScreen
            color: Theme.panel

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.line
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 8
                anchors.bottomMargin: 1
                spacing: 4

                Icon {
                    name: "monitor"
                    color: Theme.fg2
                }

                Label {
                    Layout.leftMargin: 4
                    Layout.fillWidth: true
                    // In whole pixels: a layout rounds a fraction down, and
                    // the name would lose its last letters
                    Layout.preferredWidth: Math.ceil(implicitWidth)
                    Layout.maximumWidth: Math.ceil(implicitWidth)
                    text: root.machine ? root.machine.name : ""
                    font.weight: Theme.weightSemiBold
                }

                Tag {
                    Layout.leftMargin: 6
                    text: qsTr("Screen %1").arg(root.number)
                }

                Label {
                    Layout.leftMargin: 6
                    Layout.fillWidth: true
                    text: root.screen ? root.screen.card : ""
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }

                Button {
                    size: "small"
                    kind: "quiet"
                    iconName: "camera"
                    Accessible.name: qsTr("Take a screenshot of screen %1").arg(root.number)
                    onClicked: root.machine.files.screenshot(false, false, root.screen.index)
                }

                Button {
                    size: "small"
                    kind: "quiet"
                    iconName: "expand"
                    Accessible.name: qsTr("Screen %1 in full screen").arg(root.number)
                    onClicked: root.screen.fullScreen = true
                }

                Button {
                    id: more

                    size: "small"
                    kind: "quiet"
                    iconName: "more"
                    Accessible.name: qsTr("Size, pixels and shape for screen %1").arg(root.number)
                    onClicked: viewMenu.popup(more, 0, more.height + 4)
                }
            }
        }

        ScreenArea {
            id: area

            Layout.fillWidth: true
            Layout.fillHeight: true
            focus: true
            machine: root.machine
            screen: root.screen
            productName: root.productName
            showsPause: false
        }

        Rectangle {
            id: foot

            Layout.fillWidth: true
            implicitHeight: 31
            visible: root.visibility !== Window.FullScreen
            color: Theme.panel

            Rectangle {
                width: parent.width
                height: 1
                color: Theme.line
            }

            RowLayout {
                anchors.fill: parent
                anchors.topMargin: 1
                anchors.leftMargin: 12
                anchors.rightMargin: 10

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Drives, sound and power are in the main window.")
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }

                PictureSize {
                    screen: root.screen
                }
            }
        }
    }

    ScreenViewMenu {
        id: viewMenu

        screen: root.screen
        onExactSizeRequested: exactSize.open()
    }

    ExactSizeDialog {
        id: exactSize

        screen: root.screen
    }
}
