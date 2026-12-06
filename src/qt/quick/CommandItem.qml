// A menu item for a command of LibraryCommands, on a machine or on the
// library, left out where the command is not shown. MachineMenu and the
// window's menus are made of them.
import QtQuick
import Beigebox.Ui

MenuItem {
    required property var command
    // The machine it acts on, as its row holds it; none for the library's
    property var machine: undefined

    text: command.text(machine)
    iconName: command.iconName
    hint: command.hint
    danger: command.danger
    visible: command.shown(machine)
    height: visible ? implicitHeight : 0
    enabled: command.can(machine)
    onTriggered: command.run(machine)
}
