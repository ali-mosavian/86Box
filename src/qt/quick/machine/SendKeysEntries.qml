// The Send keys menu as entries (MenuEntries.js): key combinations the host
// would take for itself, sent to the machine instead, and the clipboard
// typed into it. A combination shows the keys of the app's command that
// sends it, such as send_ctrl_alt_del for ctrl_alt_del. The window's Send
// keys menu (SendKeysMenu) and the macOS menu bar's Machine › Send keys draw
// it.
import QtQuick
import Beigebox.Ui
import "MenuEntries.js" as MenuEntries

QtObject {
    id: root

    property Machine machine

    readonly property var combinations: machine ? machine.keyboard.combinations : []

    readonly property var entries: !machine ? [] : combinations.map(combination => MenuEntries.keyed(machine, "send_" + combination.name, {
        "mono": true, "text": combination.text, "run": () => machine.keyboard.send(combination.name) })).concat([
        { "kind": "separator" },
        MenuEntries.keyed(machine, "paste_as_typing", {
            "text": qsTr("Paste as typing"), "run": () => machine.keyboard.typeClipboard() })
    ])
}
