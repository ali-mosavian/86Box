// The machine window's top bar, its title bar where the frame is merged
// (TitleBar), with 16 px and a divider before the system's buttons. It
// keeps every button however narrow the window: short of room, it takes
// MachineBarContent's steps one at a time, the way back to its icon first,
// and the name shortens last. Copies of its content that nobody sees, one
// for each step, tell how much room each needs, and minimumWidth is the
// room its buttons need at the last step, the name a stub, with the
// frame's. MachineWindow holds it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

TitleBar {
    id: root

    property Machine machine
    // A screenshot was just taken: the camera shows a tick
    property bool screenshotTaken: false
    // The keyboard is on it: its gap says what Tab and Esc do
    property bool keysHere: false

    // The room each step needs; the name may shrink below the last
    readonly property var rooms: {
        const rooms = []
        for (let step = 0; step < measures.count; step++) {
            const measure = measures.itemAt(step)
            rooms.push(measure ? measure.implicitWidth + chrome : 0)
        }
        return rooms
    }
    readonly property int lastStep: content.lastStep
    readonly property int shortness: {
        for (let step = 0; step < lastStep && step < rooms.length; step++)
            if (width >= rooms[step])
                return step
        return lastStep
    }
    readonly property real minimumWidth: {
        const last = measures.count > lastStep ? measures.itemAt(lastStep) : null
        return last ? last.implicitWidth + chrome - last.nameSlack : 0
    }

    signal sendKeysRequested(Item button)
    signal powerRequested(Item button)
    signal moreRequested(Item button)
    signal turnOffRequested

    leftPadding: 8
    rightPadding: 8
    spacing: 0
    systemDivider: true

    MachineBarContent {
        id: content

        Layout.fillWidth: true
        Layout.fillHeight: true
        machine: root.machine
        shortness: root.shortness
        screenshotTaken: root.screenshotTaken
        keysHere: root.keysHere
        onSendKeysRequested: button => root.sendKeysRequested(button)
        onPowerRequested: button => root.powerRequested(button)
        onMoreRequested: button => root.moreRequested(button)
        onTurnOffRequested: root.turnOffRequested()
    }

    // The measures, which take no room in the row: in a plain hidden item,
    // as a layout lays out no hidden layout it holds, and they would keep
    // the room they took first, such as before the speed showed
    Item {
        visible: false

        Repeater {
            id: measures

            model: content.lastStep + 1

            delegate: MachineBarContent {
                required property int index

                enabled: false
                machine: root.machine
                shortness: index
            }
        }
    }
}
