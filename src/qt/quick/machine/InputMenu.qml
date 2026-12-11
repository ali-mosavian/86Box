// The Mouse and keyboard submenu of More, drawn from InputEntries: what the
// pointer acts as, the tablet's tool, and how keys reach the machine.
import QtQuick
import Beigebox.Ui

EntryMenu {
    id: root

    property Machine machine

    readonly property InputEntries input: InputEntries {
        machine: root.machine
    }

    title: qsTr("Mouse and keyboard")
    iconName: "mouse"
    entries: input.entries
}
