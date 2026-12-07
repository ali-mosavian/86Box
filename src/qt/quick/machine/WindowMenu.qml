// The Window menu of a macOS menu bar: Minimize and Zoom for the window the
// bar belongs to, then what that window adds; the system lists the open
// windows after them (MenuRoles). MacMenuBar and LibraryMenuBar have one.
// Minimize has no key: Command M is Mute's.
import QtQuick
import Beigebox.Ui

NativeEntryMenu {
    id: root

    property Window window
    // The window's own lines, after Minimize and Zoom
    property var more: []

    title: qsTr("Window")
    entries: !root.window ? [] : [
        { "text": qsTr("Minimize"), "run": () => root.window.showMinimized() },
        { "text": qsTr("Zoom"),
          "run": () => root.window.visibility === Window.Maximized ? root.window.showNormal() : root.window.showMaximized() }
    ].concat(root.more)
}
