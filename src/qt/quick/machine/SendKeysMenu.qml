// The Send keys menu, drawn from SendKeysEntries: key combinations the host
// would take for itself, sent to the machine instead, and the clipboard
// typed into it.
import QtQuick
import Beigebox.Ui

EntryMenu {
    id: root

    property Machine machine

    readonly property SendKeysEntries keys: SendKeysEntries {
        machine: root.machine
    }

    entries: keys.entries
}
