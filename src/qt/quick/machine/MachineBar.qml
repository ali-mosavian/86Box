// The machine window's top bar, its title bar where the frame is merged
// (TitleBar). It keeps every button however narrow the window: short of
// room, Send keys shows only its icon first, then Pause and Power, then the
// speed and the name shorten. Copies of its content that nobody sees tell
// how much room each step needs, and minimumWidth is the room its buttons
// need at the last step, the name a stub, with the frame's. MachineWindow
// holds it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

TitleBar {
    id: root

    property Machine machine
    // A screenshot was just taken: the camera shows a tick
    property bool screenshotTaken: false

    // The room each step needs; the name may shrink below the last
    readonly property real fullRoom: full.implicitWidth + chrome
    readonly property real sendKeysRoom: fullRoom - (full.sendKeysWidth - shortened.sendKeysWidth)
    readonly property real shortRoom: shortened.implicitWidth + chrome
    readonly property int shortness: width >= fullRoom ? 0 : width >= sendKeysRoom ? 1 : width >= shortRoom ? 2 : 3
    readonly property real minimumWidth: shortest.implicitWidth + chrome - shortest.nameSlack

    signal sendKeysRequested(Item button)
    signal powerRequested(Item button)
    signal moreRequested(Item button)

    leftPadding: 8
    rightPadding: 8
    spacing: 0

    MachineBarContent {
        Layout.fillWidth: true
        Layout.fillHeight: true
        machine: root.machine
        shortness: root.shortness
        screenshotTaken: root.screenshotTaken
        onSendKeysRequested: button => root.sendKeysRequested(button)
        onPowerRequested: button => root.powerRequested(button)
        onMoreRequested: button => root.moreRequested(button)
    }

    // The measures, which take no room in the row: in a plain hidden item,
    // as a layout lays out no hidden layout it holds, and they would keep
    // the room they took first, such as before the speed showed
    Item {
        visible: false

        MachineBarContent {
            id: full

            enabled: false
            machine: root.machine
        }

        MachineBarContent {
            id: shortened

            enabled: false
            machine: root.machine
            shortness: 2
        }

        MachineBarContent {
            id: shortest

            enabled: false
            machine: root.machine
            shortness: 3
        }
    }
}
