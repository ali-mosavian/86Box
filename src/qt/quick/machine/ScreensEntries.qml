// The machine's screens as entries (MenuEntries.js): a tick shows or hides
// each other screen's window, and each can come to the front or move beside
// this window. The first screen is always in this one. The strip's Screens
// menu, More › Screen › Screens (ScreensMenu) and the macOS menu bar's
// Window menu draw it.
import QtQuick
import Beigebox.Ui

QtObject {
    id: root

    property Machine machine

    readonly property var screens: machine ? machine.screens : []
    readonly property var others: screens.slice(1)

    function screenText(screen) {
        return screen.card !== "" ? qsTr("Screen %1 · %2").arg(screen.index + 1).arg(screen.card)
                                  : qsTr("Screen %1").arg(screen.index + 1)
    }

    function showing(screen, then) {
        return () => {
            screen.shown = true
            then()
        }
    }

    readonly property var entries: screens.map(screen => ({
        "kind": "check", "checked": screen.shown, "enabled": screen.index > 0, "text": screenText(screen),
        "detail": screen.index === 0 ? qsTr("this window") : qsTr("its own window"),
        "run": () => screen.shown = !screen.shown })).concat([{ "kind": "separator" }]).concat(
        others.reduce((list, screen) => list.concat([
            { "iconName": "windows", "text": qsTr("Bring screen %1 to the front").arg(screen.index + 1),
              "run": showing(screen, () => screen.raiseRequested()) },
            { "iconName": "monitor", "text": others.length > 1 ? qsTr("Put screen %1 beside this window").arg(screen.index + 1)
                                                               : qsTr("Put it beside this window"),
              "run": showing(screen, () => screen.besideRequested()) }
        ]), []))
}
