// The machine's screens, from the strip's Screens button or Screen › Screens,
// drawn from ScreensEntries: a tick shows or hides each other screen's
// window, and each can come to the front or move beside this window.
import QtQuick
import Beigebox.Ui

EntryMenu {
    id: root

    property Machine machine

    readonly property ScreensEntries screens: ScreensEntries {
        machine: root.machine
    }

    entries: screens.entries
}
