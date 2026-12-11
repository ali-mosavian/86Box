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
    // The user asked to kill a stuck machine, or to wipe its NVRAM; the
    // window asks to be sure
    signal killRequested(string id)
    signal wipeNvramRequested(string id)
    // The user asked for a new machine, from what a plan of Library.create
    // starts from, if anything
    signal newMachineRequested(var plan)
    // The user asked to bring in machines; the window asks for the folder
    signal importRequested()
    // The user asked to see a machine in the list, as from the palette
    signal showRequested(string id)
    // The user asked for an image in a machine that is off, in a drive by
    // its id or the first that takes it; the window asks for the file
    signal imageRequested(string id, string drive)

    // A command with what it leaves out filled in
    function command(fields) {
        return Object.assign({ iconName: "", hint: "", sequences: [], danger: false, shown: () => true, can: () => true }, fields)
    }

    // Whether a machine runs, paused, waiting on a dialog in its window or
    // not, as its window's commands need
    function isOn(machine) {
        return machine.status === Library.Running || machine.status === Library.Paused || waits(machine)
    }

    // Whether its window has a dialog open, which takes no commands till
    // closed: only showing it goes through
    function waits(machine) {
        return machine.status === Library.Waiting
    }

    // On a machine

    readonly property var start: command({
        text: machine => machine.status === Library.Off ? qsTr("Start") : qsTr("Show window"),
        iconName: "play",
        hint: "Enter",
        sequences: ["Return", "Enter"],
        run: machine => root.library.start(machine.id)
    })

    // Picks the machine in the list and starts nothing: the palette's, as
    // a menu is opened on the machine already picked
    readonly property var showInLibrary: command({
        text: () => qsTr("Show in the Library"),
        iconName: "list",
        hint: "Tab",
        run: machine => root.showRequested(machine.id)
    })

    readonly property var editHardware: command({
        text: () => Phrases.changeHardware(),
        iconName: "sliders",
        hint: "Ctrl E",
        sequences: ["Ctrl+E"],
        can: machine => !root.waits(machine),
        run: machine => root.library.editHardware(machine.id, "")
    })

    // Change hardware… at a part, with its list open: a hardware row's
    function editPart(machine, part) {
        if (root.editHardware.can(machine))
            root.library.editHardware(machine.id, part || "")
    }

    // An image in a drive, as a running machine's own drive menu puts one
    // in: a machine that is off gets it from the Library's chooser, a
    // running one asks with the drive's own, in its first CD drive, else
    // its first floppy drive, when none is named
    readonly property var insertImage: command({
        text: () => Phrases.insertImage(),
        iconName: "cd",
        shown: machine => root.imageDrives(machine).length > 0,
        can: machine => !root.waits(machine) && root.imageDrives(machine).length > 0,
        run: machine => root.insertImageIn(machine, "")
    })

    // The drives an image goes in: CD drives, then floppy drives
    function imageDrives(machine) {
        const drives = machine.drives || []
        return drives.filter(drive => drive.kind === "cd").concat(drives.filter(drive => drive.kind === "floppy"))
    }

    // Insert an image… in a drive, by its id; empty for the first
    function insertImageIn(machine, drive) {
        if (isOn(machine))
            root.library.insertImage(machine.id, drive || imageDrives(machine)[0].id, "")
        else
            root.imageRequested(machine.id, drive)
    }

    // An image file dropped on a machine's Drives
    function dropImage(machine, url) {
        if (!root.waits(machine))
            root.library.dropImage(machine.id, url)
    }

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

    readonly property var favourite: command({
        text: machine => machine.favourite ? qsTr("Remove from favourites") : qsTr("Add to favourites"),
        iconName: "star",
        run: machine => root.library.setFavourite(machine.id, !machine.favourite)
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

    readonly property var printedPages: command({
        text: () => qsTr("Printed pages"),
        iconName: "printer",
        run: machine => root.library.openPrinterFolder(machine.id)
    })

    // Its firmware's settings, such as the BIOS's, while it is off
    readonly property var wipeNvram: command({
        text: () => qsTr("Wipe NVRAM…"),
        iconName: "chip",
        danger: true,
        can: machine => machine.status === Library.Off,
        run: machine => root.wipeNvramRequested(machine.id)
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

    // On a running machine, in its window's words: its pause button, its run
    // buttons and its Power menu. Their keys work only in that window.

    readonly property var pause: command({
        text: () => qsTr("Pause"),
        iconName: "pause",
        shown: machine => machine.status === Library.Running || root.waits(machine),
        can: machine => machine.status === Library.Running,
        run: machine => root.library.pauseOrResume(machine.id)
    })

    readonly property var resume: command({
        text: () => qsTr("Resume"),
        iconName: "play",
        shown: machine => machine.status === Library.Paused,
        can: machine => machine.status === Library.Paused,
        run: machine => root.library.pauseOrResume(machine.id)
    })

    // A paused machine takes no keys
    readonly property var ctrlAltDel: command({
        text: () => "Ctrl+Alt+Del",
        iconName: "keyboard",
        shown: machine => root.isOn(machine),
        can: machine => machine.status === Library.Running,
        run: machine => root.library.sendCtrlAltDel(machine.id)
    })

    readonly property var restart: command({
        text: () => qsTr("Restart"),
        iconName: "restart",
        shown: machine => root.isOn(machine),
        can: machine => root.isOn(machine) && !root.waits(machine),
        run: machine => root.library.restart(machine.id)
    })

    readonly property var turnOff: command({
        text: () => qsTr("Turn off now"),
        iconName: "off",
        danger: true,
        shown: machine => root.isOn(machine),
        can: machine => root.isOn(machine) && !root.waits(machine),
        // Its window asks first, as for its own Turn off now
        run: machine => root.library.turnOff(machine.id)
    })

    // For a stuck process, which may wait on a dialog or only show its
    // Hardware page
    readonly property var kill: command({
        text: () => qsTr("Kill…"),
        iconName: "x",
        danger: true,
        shown: machine => machine.status !== Library.Off,
        can: machine => machine.status !== Library.Off,
        run: machine => root.killRequested(machine.id)
    })

    readonly property var machineCommands: [start, editHardware, insertImage, pause, resume, ctrlAltDel, restart, turnOff, kill, rename, duplicate,
        favourite, openFolder, openScreenshots, printedPages, wipeNvram, remove]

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
        run: () => root.importRequested()
    })

    readonly property var libraryCommands: [newMachine, importMachines]

    // Menus as entries (MenuEntries.js), drawn in the window and in the
    // macOS menu bar

    // A command on a subject as a menu's entry, or none where it is not
    // shown. Its keys go with it only where they hold a modifier: a menu
    // bar's key works even in a text field, where Delete must stay Delete.
    function entry(command, subject, extra) {
        if (!command.shown(subject))
            return []
        const keys = command.sequences.find(keys => /(Ctrl|Alt|Meta)\+/.test(keys)) || ""
        return [Object.assign({ "text": command.text(subject), "iconName": command.iconName, "hint": command.hint,
                                "shortcut": keys, "danger": command.danger, "enabled": command.can(subject),
                                "run": () => command.run(subject) }, extra || {})]
    }

    // What can be done with one machine, as its row holds it
    function machineEntries(machine) {
        const separator = [{ "kind": "separator" }]
        return [].concat(
            entry(start, machine, { "strong": true }),
            entry(editHardware, machine),
            entry(insertImage, machine),
            // A running machine's, as its window has them
            isOn(machine) ? separator : [],
            entry(pause, machine),
            entry(resume, machine),
            entry(ctrlAltDel, machine),
            entry(restart, machine),
            entry(turnOff, machine),
            entry(kill, machine),
            separator,
            entry(rename, machine),
            entry(duplicate, machine),
            entry(favourite, machine),
            separator,
            entry(openFolder, machine),
            entry(openScreenshots, machine, { "detail": machine.screenshots > 0 ? String(machine.screenshots) : "" }),
            entry(printedPages, machine),
            separator,
            entry(wipeNvram, machine),
            entry(remove, machine))
    }

    function libraryEntries() {
        return [].concat(entry(newMachine), entry(importMachines))
    }

    // On a setup

    readonly property var newMachineFromSetup: command({
        text: setup => qsTr("New machine from the setup \"%1\"").arg(setup.name),
        iconName: "plus",
        run: setup => root.newMachineRequested({ setup: setup.id })
    })
}
