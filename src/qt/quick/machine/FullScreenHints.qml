// The keys for the full-screen bar, on a pill under it at the bottom of the
// picture: shown by the mouse, how it hides, a note of the window's own and
// what frees the mouse; with the keyboard on it, how to walk it and give
// the keyboard back.
import QtQuick
import Beigebox.Ui

Pill {
    id: root

    property Machine machine
    // Whether the keyboard is on the bar
    property bool keyboard: false
    // Said after how the bar hides, such as where the rest of the machine is
    property string note: ""

    function keys(name) {
        return machine ? (machine.keys[name] || "") : ""
    }

    spacing: 14

    Label {
        anchors.verticalCenter: parent.verticalCenter
        visible: !root.keyboard
        text: qsTr("The bar hides when the mouse leaves the top edge.")
        font.pixelSize: Theme.smallSize
        color: Theme.fg2
    }

    Label {
        anchors.verticalCenter: parent.verticalCenter
        visible: !root.keyboard && root.note !== ""
        text: root.note
        font.pixelSize: Theme.smallSize
        color: Theme.fg2
    }

    KeyHints {
        anchors.verticalCenter: parent.verticalCenter
        hints: {
            const shown = []
            if (!root.keyboard) {
                if (root.machine && root.machine.mouse.captured && root.keys("release_mouse") !== "")
                    shown.push({ key: root.keys("release_mouse"), text: qsTr("frees the mouse") })
                return shown
            }
            if (root.keys("toggle_ui_fullscreen") !== "")
                shown.push({ key: root.keys("toggle_ui_fullscreen"), text: qsTr("shows the bar and moves the keyboard to it") })
            shown.push({ key: [qsTr("Tab"), "←", "→"], text: qsTr("move along it") })
            shown.push({ key: qsTr("Esc"), text: qsTr("gives the keyboard back to the machine") })
            return shown
        }
    }
}
