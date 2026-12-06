// What the Library window can do, each command once: the menus, buttons, keys
// and the command palette take their commands from here.
//
// A command has text(subject), iconName, hint (its keys as shown), sequences
// (its keys as Shortcut takes them), danger (it loses work), shown(subject)
// (menus leave it out otherwise), can(subject) and run(subject). The subject
// of a machine's command is its row in library.machines, of a setup's its row
// in library.setups, as a map; the library's own commands take none.
import QtQuick
import Beigebox.Ui

QtObject {
    id: root

    required property Library library

    // The user asked to rename a machine, or to remove one; the window asks
    // for the name, or to be sure
    signal renameRequested(string id)
    signal removeRequested(string id)
    // The user asked to turn a running machine off now; the window may ask
    // to be sure
    signal turnOffRequested(string id)
    // The user asked for a new machine, from what a plan of Library.create
    // starts from, if anything
    signal newMachineRequested(var plan)

    // A command with what it leaves out filled in
    function command(fields) {
        return Object.assign({ iconName: "", hint: "", sequences: [], danger: false, shown: () => true, can: () => true }, fields)
    }

    // A command of the machine window, with its keys there by its name there
    function machineWindowCommand(name, fields) {
        const keys = root.library.keys[name]
        return command(Object.assign({ hint: keys ? keys.text : "", sequences: keys ? [keys.sequence] : [] }, fields))
    }

    // Whether a machine runs, paused or not, as its window's commands need
    function isOn(machine) {
        return machine.status === Library.Running || machine.status === Library.Paused
    }

    // On a machine

    readonly property var start: command({
        text: machine => machine.status === Library.Off ? qsTr("Start") : qsTr("Show window"),
        iconName: "play",
        hint: "Enter",
        sequences: ["Return", "Enter"],
        run: machine => root.library.start(machine.id)
    })

    readonly property var editHardware: command({
        text: () => qsTr("Change its hardware"),
        iconName: "sliders",
        hint: "Ctrl E",
        sequences: ["Ctrl+E"],
        run: machine => root.library.editHardware(machine.id)
    })

    readonly property var rename: command({
        text: () => qsTr("Rename"),
        iconName: "pencil",
        hint: "F2",
        sequences: ["F2"],
        run: machine => root.renameRequested(machine.id)
    })

    readonly property var duplicate: command({
        text: () => qsTr("Duplicate"),
        iconName: "copy",
        hint: "Ctrl D",
        sequences: ["Ctrl+D"],
        run: machine => root.library.create({ machine: machine.id }, false)
    })

    readonly property var openFolder: command({
        text: () => qsTr("Open its folder"),
        iconName: "folder",
        run: machine => root.library.openFolder(machine.id)
    })

    readonly property var openScreenshots: command({
        text: () => qsTr("Screenshots"),
        iconName: "camera",
        run: machine => root.library.openScreenshots(machine.id)
    })

    readonly property var remove: command({
        text: () => qsTr("Remove…"),
        iconName: "trash",
        hint: "Del",
        sequences: ["Delete"],
        danger: true,
        // Only a machine that is off can go
        can: machine => machine.status === Library.Off,
        run: machine => root.removeRequested(machine.id)
    })

    // On a running machine, in its window's words and keys: its pause
    // button, its run buttons and its Power menu

    readonly property var pause: machineWindowCommand("pause", {
        text: () => qsTr("Pause"),
        iconName: "pause",
        shown: machine => machine.status === Library.Running,
        can: machine => machine.status === Library.Running,
        run: machine => root.library.pauseOrResume(machine.id)
    })

    readonly property var resume: machineWindowCommand("pause", {
        text: () => qsTr("Resume"),
        iconName: "play",
        shown: machine => machine.status === Library.Paused,
        can: machine => machine.status === Library.Paused,
        run: machine => root.library.pauseOrResume(machine.id)
    })

    // A paused machine takes no keys
    readonly property var ctrlAltDel: machineWindowCommand("send_ctrl_alt_del", {
        text: () => "Ctrl+Alt+Del",
        iconName: "keyboard",
        shown: machine => root.isOn(machine),
        can: machine => machine.status === Library.Running,
        run: machine => root.library.sendCtrlAltDel(machine.id)
    })

    readonly property var restart: machineWindowCommand("hard_reset", {
        text: () => qsTr("Restart"),
        iconName: "restart",
        shown: machine => root.isOn(machine),
        can: machine => root.isOn(machine),
        run: machine => root.library.restart(machine.id)
    })

    readonly property var turnOff: command({
        text: () => qsTr("Turn off now"),
        iconName: "off",
        danger: true,
        shown: machine => root.isOn(machine),
        can: machine => root.isOn(machine),
        run: machine => root.turnOffRequested(machine.id)
    })

    readonly property var machineCommands: [start, editHardware, pause, resume, ctrlAltDel, restart, turnOff, rename, duplicate, openFolder,
        openScreenshots, remove]

    // On the library

    readonly property var newMachine: command({
        text: () => qsTr("New machine…"),
        iconName: "plus",
        hint: "Ctrl N",
        sequences: ["Ctrl+N"],
        run: () => root.newMachineRequested({})
    })

    readonly property var importMachines: command({
        text: () => qsTr("Bring in machines…"),
        iconName: "folder",
        run: () => root.library.importMachines()
    })

    readonly property var libraryCommands: [newMachine, importMachines]

    // On a setup

    readonly property var newMachineFromSetup: command({
        text: setup => qsTr("New machine from the setup \"%1\"").arg(setup.name),
        iconName: "plus",
        run: setup => root.newMachineRequested({ setup: setup.id })
    })
}
