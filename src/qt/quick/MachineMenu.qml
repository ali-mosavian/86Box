// What can be done with one machine, from its "more" button or a right click.
// It lists LibraryCommands' machine commands.
import QtQuick
import Beigebox.Ui

Menu {
    id: root

    required property LibraryCommands commands
    // The machine, as its row in library.machines holds it
    property var machine: ({})

    CommandItem {
        command: root.commands.start
        machine: root.machine
        font.weight: Theme.weightSemiBold
    }

    CommandItem {
        command: root.commands.editHardware
        machine: root.machine
    }

    // A running machine's, as its window has them
    MenuSeparator {
        visible: root.commands.isOn(root.machine)
        height: visible ? implicitHeight : 0
    }

    CommandItem {
        command: root.commands.pause
        machine: root.machine
    }

    CommandItem {
        command: root.commands.resume
        machine: root.machine
    }

    CommandItem {
        command: root.commands.ctrlAltDel
        machine: root.machine
    }

    CommandItem {
        command: root.commands.restart
        machine: root.machine
    }

    CommandItem {
        command: root.commands.turnOff
        machine: root.machine
    }

    CommandItem {
        command: root.commands.kill
        machine: root.machine
    }

    MenuSeparator {}

    CommandItem {
        command: root.commands.rename
        machine: root.machine
    }

    CommandItem {
        command: root.commands.duplicate
        machine: root.machine
    }

    MenuSeparator {}

    CommandItem {
        command: root.commands.openFolder
        machine: root.machine
    }

    CommandItem {
        command: root.commands.openScreenshots
        machine: root.machine
        detail: root.machine.screenshots > 0 ? root.machine.screenshots : ""
    }

    CommandItem {
        command: root.commands.printedPages
        machine: root.machine
    }

    MenuSeparator {}

    CommandItem {
        command: root.commands.wipeNvram
        machine: root.machine
    }

    CommandItem {
        command: root.commands.remove
        machine: root.machine
    }
}
