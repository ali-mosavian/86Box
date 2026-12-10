// A machine window's menus in the macOS menu bar, as every Mac app has
// them: Machine, View, Devices, Tools, Window and Help, each a
// NativeEntryMenu of the entries the window's own menus and bars use, with
// the keys the user set. About and Preferences… move to the application
// menu by their names, as the system does with such lines. The window
// keeps its bars; the menu bar repeats every command. MachineWindow makes
// it on macOS only, where Qt hands it to the system.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui
import "MenuEntries.js" as MenuEntries

T.MenuBar {
    id: root

    property Machine machine
    property string productName: ""
    // The window it is the menus of, for Minimize and Zoom
    property Window window

    // One of the window's commands by its name, such as "pause"
    signal commanded(string name)
    // A device's entry, picked as in the strip's menus
    signal devicePicked(int row, var entry, var args)
    signal mixerRequested
    signal exactSizeRequested
    signal compositeRequested
    signal logRequested
    signal optionsRequested(string title, var fields, var apply)

    readonly property MachineScreen screen: machine && machine.screens.length > 0 ? machine.screens[0] : null

    readonly property alias windowMenu: windowEntries
    readonly property alias helpMenu: helpEntries

    // An entry that runs one of the window's commands, with its keys
    function command(name, entry) {
        return MenuEntries.keyed(machine, name, Object.assign({ "run": () => root.commanded(name) }, entry))
    }

    readonly property SendKeysEntries sendKeys: SendKeysEntries {
        machine: root.machine
    }

    readonly property PowerEntries power: PowerEntries {
        machine: root.machine
        onRestartRequested: root.commanded("hard_reset")
        onTurnOffRequested: root.commanded("turn_off")
    }

    readonly property SizeEntries sizes: SizeEntries {
        screen: root.screen
        steps: [0, 1, 2, 3, 4, 5]
        fit: true
        onExactSizeRequested: root.exactSizeRequested()
    }

    readonly property DeviceEntries devices: DeviceEntries {
        devices: root.machine ? root.machine.devices : null
        onPicked: (row, entry, args) => root.devicePicked(row, entry, args)
    }

    readonly property SoundEntries sound: SoundEntries {
        machine: root.machine
        onMixerRequested: root.mixerRequested()
    }

    readonly property InputEntries input: InputEntries {
        machine: root.machine
    }

    readonly property ToolsEntries tools: ToolsEntries {
        machine: root.machine
        onLogRequested: root.logRequested()
        onOptionsRequested: (title, fields, apply) => root.optionsRequested(title, fields, apply)
    }

    readonly property ScreensEntries screens: ScreensEntries {
        machine: root.machine
    }

    // The size the screen has, in Size's words
    readonly property string sizeShown: !screen ? ""
        : screen.sizing === MachineScreen.FitWindow ? qsTr("Fit")
        : screen.sizing === MachineScreen.Scaled ? (sizes.scales[screen.scale] || "") : ""

    // The shape: one tick, or a choice for a monitor with a shape of its own
    function shapeEntries() {
        if (screen.monitorShape === "")
            return [{ "kind": "check", "text": qsTr("Keep the 4:3 shape"), "checked": screen.shape === MachineScreen.Tube,
                      "run": () => screen.shape = screen.shape === MachineScreen.Tube ? MachineScreen.AsDrawn : MachineScreen.Tube }]
        const shapes = [MachineScreen.Tube, MachineScreen.Monitor, MachineScreen.AsDrawn]
        return [{ "kind": "choice", "text": qsTr("Shape"), "choices": ["4:3", qsTr("Its own"), qsTr("As drawn")],
                  "current": shapes.indexOf(screen.shape), "run": args => screen.shape = shapes[args.index] }]
    }

    // macOS lists the open windows in Window and puts its search in Help
    readonly property MenuRoles roles: MenuRoles {
        windowMenu: windowEntries.title
        helpMenu: helpEntries.title
    }

    delegate: T.MenuBarItem {}

    NativeEntryMenu {
        title: qsTr("Machine")
        entries: !root.machine ? [] : [
            root.command("pause", { "text": root.machine.paused ? qsTr("Resume") : qsTr("Pause") }),
            root.command("send_ctrl_alt_del", { "text": qsTr("Ctrl+Alt+Del") }),
            { "kind": "submenu", "text": qsTr("Send keys"), "entries": root.sendKeys.entries },
            { "kind": "separator" },
            root.command("screenshot", { "text": qsTr("Take a screenshot") }),
            root.command("fast_forward", { "kind": "check", "text": qsTr("Fast forward"), "checked": root.machine.fastForward,
                                           "enabled": root.machine.canFastForward }),
            { "kind": "separator" },
            { "kind": "submenu", "text": qsTr("Power"), "entries": root.power.entries },
            { "kind": "separator" },
            // More's lines for the machine, in its order
            { "text": Phrases.changeHardware(), "run": () => root.machine.openHardware() },
            { "text": qsTr("Open its folder"), "run": () => root.machine.files.openMachineFolder() },
            { "text": qsTr("Use this screen as its picture"), "run": () => root.machine.files.useScreenAsPicture() },
            { "kind": "separator" },
            { "text": qsTr("Back to the library"), "run": () => root.machine.showLibrary() },
            root.command("exit", { "text": qsTr("Close"), "shortcut": "Ctrl+W" })
        ]
    }

    NativeEntryMenu {
        title: qsTr("View")
        entries: !root.machine || !root.screen ? [] : [
            // Not "Exit": Qt makes a line starting so the application's Quit
            root.command("fullscreen", { "text": root.machine.fullScreen ? qsTr("Leave Full Screen") : qsTr("Enter Full Screen") }),
            { "kind": "separator" },
            { "kind": "submenu", "text": qsTr("Size"), "detail": root.sizeShown, "entries": root.sizes.entries },
            { "kind": "check", "text": qsTr("Sharp pixels"), "checked": !root.screen.smooth,
              "run": () => root.screen.smooth = !root.screen.smooth }
        ].concat(root.shapeEntries()).concat([
            { "kind": "separator" },
            { "text": qsTr("Screen effects…"), "run": () => root.machine.openScreenEffects() },
            { "kind": "submenu", "text": qsTr("Screen"), "entries": [
                { "text": qsTr("Composite colours…"), "enabled": root.machine.composite.available,
                  "run": () => root.compositeRequested() },
                { "kind": "separator" },
                { "kind": "check", "checked": root.machine.topBarShown, "text": qsTr("Show the top bar"),
                  "run": () => root.machine.topBarShown = !root.machine.topBarShown },
                { "kind": "check", "checked": root.machine.stripShown, "text": qsTr("Show the device strip"),
                  "run": () => root.machine.stripShown = !root.machine.stripShown }
            ] }
        ])
    }

    NativeEntryMenu {
        title: qsTr("Devices")
        entries: !root.machine ? [] : root.devices.entries.concat([{ "kind": "separator" }]).concat(
            root.sound.entries.length === 0 ? [] : [
                { "kind": "submenu", "text": qsTr("Sound"), "entries": root.sound.entries,
                  "detail": root.sound.sound ? root.sound.percent(root.sound.sound.volume) : "" }
            ]).concat([
                { "kind": "submenu", "text": qsTr("Mouse and keyboard"), "entries": root.input.entries }
            ])
    }

    // Take a screenshot is in Machine
    NativeEntryMenu {
        title: qsTr("Tools")
        entries: root.tools.entries.filter(entry => entry.id !== "screenshot")
    }

    WindowMenu {
        id: windowEntries

        window: root.window
        more: !root.machine || root.machine.screens.length < 2 ? [] : [
            { "kind": "separator" },
            { "kind": "section", "text": qsTr("This machine's screens") }
        ].concat(root.screens.entries)
    }

    // Every shortcut first, as in the Library; About and Preferences… go to
    // the application menu
    NativeEntryMenu {
        id: helpEntries

        title: qsTr("Help")
        entries: !root.machine ? [] : [
            { "text": Phrases.keyboardShortcuts(), "run": () => root.machine.openShortcuts() }
        ].concat(root.machine.documentationUrl === "" ? [] : [
            { "text": qsTr("Documentation"), "run": () => root.machine.openDocumentation() }
        ]).concat(!root.machine.checksForUpdates ? [] : [
            { "text": qsTr("Check for updates…"), "run": () => root.machine.checkForUpdates() }
        ]).concat([
            { "text": qsTr("About %1").arg(root.productName), "run": () => root.machine.openAbout() },
            { "text": qsTr("Preferences…"), "run": () => root.machine.openPreferences() }
        ])
    }
}
