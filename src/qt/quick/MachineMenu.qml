// What can be done with one machine, from its "more" button or a right click:
// LibraryCommands' machine entries, which the macOS menu bar's Machine menu
// shows too.
import QtQuick
import Beigebox.Ui

EntryMenu {
    id: root

    required property LibraryCommands commands
    // The machine, as its row in library.machines holds it
    property var machine: ({})

    entries: root.commands.machineEntries(root.machine)
}
