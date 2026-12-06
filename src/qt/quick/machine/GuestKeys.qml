// Who has a machine screen's window's keys: any of its menus, panels and
// dialogs while it takes them, else the guest. Qt hands them to the window
// itself when one closes, or when the window comes back from another, such
// as the system's file chooser; home() then gives them to the guest.
// MachineWindow and ScreenWindow have one each.
import QtQuick

QtObject {
    id: root

    required property Window window

    // Gives the guest the keys
    signal home

    function check() {
        if (window.active && (window.activeFocusItem === null || window.activeFocusItem === window.contentItem))
            root.home()
    }

    // Once the focus has settled: a closing popup hands it on in steps
    readonly property Connections watch: Connections {
        target: root.window

        function onActiveFocusItemChanged() {
            Qt.callLater(root.check)
        }

        function onActiveChanged() {
            Qt.callLater(root.check)
        }
    }
}
