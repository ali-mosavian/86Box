// The slot list, a developer tool in a machine's process: the cards in the
// machine's PCI, MCA or EISA slots as the machine sees them now, a bus at a
// time, read again while the window is open. A bus the machine lacks is
// greyed out. It copies the list as text, and only reads.
// quick::openSlotList opens it over the app's MachineSlots.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Beigebox.Ui

Window {
    id: window

    required property MachineSlots machine

    width: 880
    height: 400
    minimumWidth: 640
    minimumHeight: 240
    color: Theme.surface
    title: qsTr("Slot list – %1").arg(machine.machineName)

    readonly property var busNames: ["PCI", "MCA", "EISA"]
    // Which of them the machine has
    readonly property var buses: list.machine ? [list.has(MachineSlots.Pci), list.has(MachineSlots.Mca), list.has(MachineSlots.Eisa)] : [false, false, false]
    readonly property bool hasAny: buses.indexOf(true) >= 0
    // The columns whose texts are codes rather than words
    readonly property var codes: ["slot", "ids", "irq", "setup", "file"]
    // Each column's room, padding in; the card's name takes what is left
    readonly property var widths: {
        const fixed = { "slot": list.bus === MachineSlots.Pci ? 152 : 64, "ids": 136, "irq": 96, "kind": 128, "setup": 120, "file": 136 }
        const taken = list.columns.reduce((sum, column) => sum + (fixed[column.role] || 0), 0)
        fixed["name"] = Math.max(160, table.width - taken)
        return fixed
    }

    // Whether the window has grown to the cards it first showed
    property bool fitted: false

    // Grows the window, once, so that every card shows without scrolling,
    // as far as the screen has room
    function fit() {
        if (fitted || list.count === 0)
            return
        fitted = true
        const wanted = 38 + 4 + 34 + list.count * 40 + 8 + 31
        height = Math.max(height, Math.min(wanted, Screen.desktopAvailableHeight - 80))
    }

    // Shows a bus by its name, such as "EISA", when the machine has it
    function showBus(name) {
        const bus = busNames.indexOf(String(name).toUpperCase())
        if (bus >= 0 && buses[bus])
            list.bus = bus
    }

    // Copies the list as text, and the link says so for a moment
    function copyList() {
        if (list.count === 0)
            return
        list.copyText()
        copied.restart()
    }

    Component.onCompleted: fit()

    Timer {
        id: copied

        interval: 1500
    }

    SlotList {
        id: list

        machine: window.machine
        live: window.visible
        onCountChanged: window.fit()
    }

    Shortcut {
        sequences: [StandardKey.Copy]
        onActivated: window.copyList()
    }

    Shortcut {
        sequences: [StandardKey.Close]
        onActivated: window.close()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // What it shows, of which machine, on which bus
        ToolHeader {
            Layout.fillWidth: true
            iconName: "chip"
            title: qsTr("Slot list")
            machineName: window.machine.machineName

            Item {
                Layout.fillWidth: true
            }

            Segmented {
                model: window.busNames.map((name, bus) => ({ "text": name, "enabled": window.buses[bus] }))
                currentIndex: list.bus
                Accessible.name: qsTr("Bus")
                onActivated: index => list.bus = index
            }
        }

        // The columns' titles, which stay while the cards scroll
        SlotRow {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            Layout.topMargin: 4
            visible: list.count > 0
            columns: list.columns
            widths: window.widths
        }

        // The cards
        ListView {
            id: table

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: list

            delegate: SlotRow {
                required property var model

                width: table.width
                columns: list.columns
                widths: window.widths
                codes: window.codes
                card: model
            }

            Label {
                anchors.centerIn: parent
                width: Math.min(implicitWidth, parent.width - 48)
                visible: text !== ""
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                color: Theme.fg3
                text: !window.hasAny ? qsTr("This machine has no PCI, MCA or EISA slots.")
                    : (!list.loaded && list.busy) ? qsTr("The machine is busy. Its slots show when they can be read.")
                    : (list.loaded && list.count === 0) ? qsTr("Nothing sits in its %1 slots.").arg(window.busNames[list.bus])
                    : ""
            }
        }

        // What it is, and the list to paste
        ToolFoot {
            Layout.fillWidth: true

            Label {
                Layout.fillWidth: true
                text: qsTr("What the machine sees in its slots right now. It only reads.")
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }

            Status {
                visible: list.busy && list.loaded
                kind: "warn"
                text: qsTr("Busy; this is the last read")
            }

            LinkButton {
                enabled: list.count > 0
                text: copied.running ? qsTr("Copied") : qsTr("Copy as text")
                font.pixelSize: Theme.smallSize
                onClicked: window.copyList()
            }
        }
    }
}
