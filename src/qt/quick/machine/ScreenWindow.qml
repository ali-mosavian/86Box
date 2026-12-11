// One of the machine's other screens in its own, lighter window: its name
// and card, a screenshot, full screen and its own size, pixels and shape;
// drives, sound and power stay in the machine's window. In full screen a
// bar comes with the mouse at the top edge, or the keys of Show the bar,
// to leave it; MachineWindow sends those keys here while this window has
// the keyboard. Closing it only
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
    readonly property bool full: root.visibility === Window.FullScreen

    readonly property int number: screen ? screen.index + 1 : 0
    readonly property real barsHeight: bar.height + foot.height

    function showScreenshot(file) {
        area.showScreenshot(file)
        cameraTick.restart()
    }

    function toggleFullScreen() {
        screen.fullScreen = !screen.fullScreen
    }

    // The full-screen bar with the keyboard on it
    function showBarKeys() {
        if (!full)
            return
        fullBar.keyboard = true
        fullBar.forceActiveFocus()
    }

    function giveKeysBack() {
        fullBar.keyboard = false
        area.guest.forceActiveFocus()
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
        if (placed && hug.plain)
            screen.keepPlace(Qt.rect(x, y, width, height - barsHeight))
    }

    title: machine ? qsTr("%1 · Screen %2").arg(machine.name).arg(number) : ""
    color: Theme.panel
    visible: wanted && placed
    // Its size until it hugs a picture or is sized, about 640 × 480 under
    // its bars: not a binding on them, which would size it again
    width: 640
    height: 560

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
        keepPlace()
    }

    // The camera buttons tick for a moment once a screenshot is saved
    Timer {
        id: cameraTick

        interval: 1500
    }

    GuestKeys {
        window: root
        onHome: area.guest.forceActiveFocus()
    }

    WindowHug {
        id: hug

        window: root
        screen: root.screen
        barsHeight: root.barsHeight
        // The smallest VGA picture under its bars
        smallest: Qt.size(320, 240 + Math.round(root.barsHeight))
    }

    Connections {
        target: root.screen

        function onFullScreenChanged() {
            root.giveKeysBack()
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
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        TitleBar {
            id: bar

            Layout.fillWidth: true
            ownHeight: 37
            leftPadding: 10
            rightPadding: 8
            spacing: 4
            systemDivider: true
            visible: root.visibility !== Window.FullScreen

            Icon {
                name: "monitor"
                color: Theme.fg2
            }

            ScreenName {
                Layout.leftMargin: 4
                Layout.fillWidth: true
                machine: root.machine
                screen: root.screen
            }

            Button {
                size: "small"
                kind: "quiet"
                iconName: cameraTick.running ? "check" : "camera"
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

        ScreenArea {
            id: area

            Layout.fillWidth: true
            Layout.fillHeight: true
            focus: true
            machine: root.machine
            screen: root.screen
            productName: root.productName
            showsPause: false
            coveredTop: root.full ? fullBar.y + fullBar.height : 0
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

    // Full screen: the bar comes with the mouse at the top edge
    TopEdgeReveal {
        id: reveal

        window: root
        active: root.full
        reach: fullBar.y + fullBar.height + 10
    }

    ScreenFullScreenBar {
        id: fullBar

        property bool keyboard: false

        anchors.horizontalCenter: parent.horizontalCenter
        y: 10
        visible: root.full && (keyboard || reveal.shown)
        machine: root.machine
        screen: root.screen
        screenshotTaken: cameraTick.running
        onDone: root.giveKeysBack()
    }

    FullScreenHints {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 48
        visible: fullBar.visible
        machine: root.machine
        keyboard: fullBar.keyboard
        note: qsTr("Drives, sound and power are in the main window.")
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
