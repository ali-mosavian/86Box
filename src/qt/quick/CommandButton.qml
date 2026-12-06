// A button for a command of LibraryCommands, on a machine or on the library.
// Set text to "" for a button that shows only the command's icon.
// MachineDetail's actions are ones.
import QtQuick
import Beigebox.Ui

Button {
    required property var command
    // The machine it acts on, as its row holds it; none for the library's
    property var machine: undefined

    text: command.text(machine)
    iconName: command.iconName
    danger: command.danger
    enabled: command.can(machine)
    Accessible.name: command.text(machine)
    onClicked: command.run(machine)
}
