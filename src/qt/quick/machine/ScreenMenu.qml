// The Screen submenu of More: the rarely used sizes, screen effects and
// composite colours, the bars, and the machine's other screens. Size,
// pixels and shape are in More itself.
import QtQuick
import Beigebox.Ui

EntryMenu {
    id: root

    property Machine machine
    property MachineScreen screen

    signal exactSizeRequested
    signal compositeRequested

    readonly property SizeEntries sizes: SizeEntries {
        screen: root.screen
        // Size, in More itself, has 1x and 2x
        steps: [0, 2, 4, 5]
        onExactSizeRequested: root.exactSizeRequested()
    }

    readonly property ScreensEntries screens: ScreensEntries {
        machine: root.machine
    }

    title: qsTr("Screen")
    iconName: "monitor"
    entries: !machine ? [] : [
        { "kind": "submenu", "text": qsTr("Other sizes"), "entries": sizes.entries },
        { "kind": "separator" },
        { "iconName": "sliders", "text": qsTr("Screen effects…"), "run": () => machine.openScreenEffects() },
        { "iconName": "tv", "text": qsTr("Composite colours…"), "subtext": qsTr("Only with a CGA card on a composite monitor."),
          "enabled": machine.composite.available, "run": () => root.compositeRequested() },
        { "kind": "separator" },
        { "kind": "check", "checked": machine.topBarShown, "text": qsTr("Show the top bar"),
          "run": () => machine.topBarShown = !machine.topBarShown },
        { "kind": "check", "checked": machine.stripShown, "text": qsTr("Show the device strip"),
          "run": () => machine.stripShown = !machine.stripShown },
        { "kind": "separator" },
        { "kind": "submenu", "text": qsTr("Screens"), "iconName": "windows", "detail": String(machine.screens.length),
          "entries": screens.entries }
    ]
}
