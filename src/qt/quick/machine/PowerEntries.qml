// The Power menu as entries (MenuEntries.js): press the machine's power
// button, its reset button, or pull the plug. The window asks first before
// the last two when asked to, so those two only say they were picked. The
// window's Power menu (PowerMenu) and the macOS menu bar's Machine › Power
// draw it.
import QtQuick
import Beigebox.Ui
import "MenuEntries.js" as MenuEntries

QtObject {
    id: root

    property Machine machine

    signal restartRequested
    signal turnOffRequested

    readonly property int button: machine ? machine.powerButton : Machine.NoPowerButton
    readonly property bool suspends: button === Machine.Suspend

    readonly property var entries: [
        { "iconName": "power", "text": suspends ? qsTr("Suspend") : qsTr("Shut down"),
          "subtext": suspends ? qsTr("Presses its power button, which suspends it.")
                              : qsTr("Presses its power button, so the system can close itself."),
          "enabled": button !== Machine.NoPowerButton, "run": () => machine.pressPowerButton() },
        MenuEntries.keyed(machine, "hard_reset", {
            "iconName": "restart", "text": qsTr("Restart"),
            "subtext": qsTr("Presses its reset button. Unsaved work is lost."),
            "run": () => root.restartRequested() }),
        { "kind": "separator" },
        { "iconName": "off", "text": qsTr("Turn off now"), "subtext": qsTr("Like pulling the plug. Unsaved work is lost."),
          "danger": true, "run": () => root.turnOffRequested() }
    ]
}
