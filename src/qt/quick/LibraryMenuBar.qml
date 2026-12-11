// The Library's menus in the macOS menu bar, as every Mac app has them:
// File, Machine, View, Tools, Window and Help, each a NativeEntryMenu of the
// entries LibraryWindow gives, the ones its own bar draws elsewhere. About,
// Preferences… and Quit move to the application menu by their names, as
// the system does with such lines. LibraryWindow makes it where the system
// has a menu bar, on macOS, and Qt hands it to the system; the window's bar
// leaves its menus out then.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.MenuBar {
    id: root

    // The window it is the menus of, for Minimize and Zoom; not "window",
    // which LibraryWindow's own id is
    property Window owner
    property var fileEntries: []
    property var machineEntries: []
    property var viewEntries: []
    property var toolsEntries: []
    property var helpEntries: []

    // macOS lists the open windows in Window and puts its search in Help
    readonly property MenuRoles roles: MenuRoles {
        windowMenu: windowMenu.title
        helpMenu: helpMenu.title
    }

    delegate: T.MenuBarItem {}

    NativeEntryMenu {
        title: qsTr("File")
        entries: root.fileEntries
    }

    NativeEntryMenu {
        title: qsTr("Machine")
        entries: root.machineEntries
    }

    NativeEntryMenu {
        title: qsTr("View")
        entries: root.viewEntries
    }

    NativeEntryMenu {
        title: qsTr("Tools")
        entries: root.toolsEntries
    }

    WindowMenu {
        id: windowMenu

        window: root.owner
    }

    NativeEntryMenu {
        id: helpMenu

        title: qsTr("Help")
        entries: root.helpEntries
    }
}
