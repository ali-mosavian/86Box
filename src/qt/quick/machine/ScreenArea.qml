// One of the machine's screens in a window: the guest's picture on black,
// dimmed with the pause notice while paused, the short notices at its
// bottom and the screenshot card at its top right. MachineWindow and
// ScreenWindow hold one each. A focus scope: given the focus, the guest's
// screen in it has the keyboard.
import QtQuick
import Beigebox.Ui

FocusScope {
    id: root

    property Machine machine
    property MachineScreen screen
    property string productName: ""
    // Only the machine's own window says why it is paused
    property bool showsPause: true
    // The picture's top that a bar may show over, as in full screen; the
    // pause notice stays under it
    property real coveredTop: 0
    // Whether Tab reaches the guest; not while the keyboard walks the bars
    property bool guestOnTab: true

    readonly property GuestScreen guest: guest
    readonly property bool paused: machine !== null && machine.paused

    function notify(text, keys, iconName, actionText, action) {
        notices.show(text, keys, iconName, actionText, action)
    }

    function showScreenshot(file) {
        screenshot.show(file)
    }

    Rectangle {
        anchors.fill: parent
        color: "black"
    }

    GuestScreen {
        id: guest

        anchors.fill: parent
        focus: true
        activeFocusOnTab: root.guestOnTab
        source: root.screen ? root.screen.frames : null
        input: root.machine ? root.machine.input : null
        effects: root.machine ? root.machine.effects : null
        fill: root.screen ? root.screen.fill : ScreenFit.Stretch
        shape: root.screen ? root.screen.ratio : 0
        snap: root.screen ? root.screen.snap : 0
        largest: root.screen && root.screen.keepsSize ? root.screen.wantedSize : Qt.size(0, 0)
        framesPerSecond: root.screen ? root.screen.framesPerSecond : 0
        drawsAtOnce: root.screen ? root.screen.drawsAtOnce : false
        Accessible.role: Accessible.Graphic
        Accessible.name: root.screen ? qsTr("Screen %1").arg(root.screen.index + 1) : ""
    }

    // Paused: the picture stays, dimmed
    Rectangle {
        anchors.fill: parent
        visible: root.paused
        color: Qt.rgba(0, 0, 0, 0.38)
    }

    PausePill {
        anchors.horizontalCenter: parent.horizontalCenter
        y: Math.max(38, root.coveredTop + 12)
        visible: root.showsPause && reason !== Machine.NotPaused
        machine: root.machine
        productName: root.productName
    }

    Notices {
        id: notices

        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 16
    }

    ScreenshotCard {
        id: screenshot

        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 10
        machine: root.machine
    }
}
