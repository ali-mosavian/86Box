// The keys of commands of LibraryCommands, as the window's shortcuts: on a
// machine, or on the library. LibraryWindow has one of each.
import QtQuick
import Beigebox.Ui

Instantiator {
    id: root

    property var commands: []
    // The machine they act on, as its row holds it; none for the library's
    property var machine: undefined
    // Whether the keys work, such as a machine's only while one is picked
    property bool active: true

    model: commands.filter(command => command.sequences.length > 0)

    delegate: Shortcut {
        required property var modelData

        sequences: modelData.sequences
        enabled: root.active && modelData.can(root.machine)
        onActivated: modelData.run(root.machine)
    }
}
