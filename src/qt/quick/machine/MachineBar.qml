// The machine window's top bar. It keeps every button however narrow the
// window: short of room, Send keys shows only its icon first, then Pause
// and Power, then the speed and the name shorten. Two copies of its
// content that nobody sees tell how much room each step needs, and
// minimumWidth is the room its buttons need at the shortest. MachineWindow
// holds it.
import QtQuick
import Beigebox.Ui

Rectangle {
    id: root

    property Machine machine
    // A screenshot was just taken: the camera shows a tick
    property bool screenshotTaken: false

    readonly property int margins: 16
    // The room each step needs; the name may shrink below the last
    readonly property real fullRoom: full.implicitWidth + margins
    readonly property real sendKeysRoom: fullRoom - (full.sendKeysWidth - shortened.sendKeysWidth)
    readonly property real shortRoom: shortened.implicitWidth + margins
    readonly property int shortness: width >= fullRoom ? 0 : width >= sendKeysRoom ? 1 : width >= shortRoom ? 2 : 3
    readonly property real minimumWidth: shortRoom - shortened.nameSlack

    signal sendKeysRequested(Item button)
    signal powerRequested(Item button)
    signal moreRequested(Item button)

    implicitHeight: 41
    color: Theme.panel

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.line
    }

    MachineBarContent {
        anchors.fill: parent
        anchors.leftMargin: root.margins / 2
        anchors.rightMargin: root.margins / 2
        anchors.bottomMargin: 1
        machine: root.machine
        shortness: root.shortness
        screenshotTaken: root.screenshotTaken
        onSendKeysRequested: button => root.sendKeysRequested(button)
        onPowerRequested: button => root.powerRequested(button)
        onMoreRequested: button => root.moreRequested(button)
    }

    // The measures
    MachineBarContent {
        id: full

        visible: false
        enabled: false
        machine: root.machine
    }

    MachineBarContent {
        id: shortened

        visible: false
        enabled: false
        machine: root.machine
        shortness: 2
    }
}
