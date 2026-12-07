// The Power menu, drawn from PowerEntries: press the machine's power
// button, its reset button, or pull the plug. The window asks first before
// the last two when asked to.
import QtQuick
import Beigebox.Ui

EntryMenu {
    id: root

    property Machine machine

    signal restartRequested
    signal turnOffRequested

    readonly property PowerEntries power: PowerEntries {
        machine: root.machine
        onRestartRequested: root.restartRequested()
        onTurnOffRequested: root.turnOffRequested()
    }

    entries: power.entries
}
