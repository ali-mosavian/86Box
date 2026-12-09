// The emulator's messages while no machine window is open, such as an error
// found while reading a machine's settings, in a small window of their own
// that keeps the size of its message.
// It shows itself while there is a message and the machine's window doesn't
// show it; closing it gives the answer that leaves things as they are.
import QtQuick
import QtQuick.Window
import Beigebox.Ui

FixedWindow {
    id: root

    property Messages messages
    property string productName: ""
    // Set while the machine's window is shown, whose own dialog shows them
    property bool shownElsewhere: false

    readonly property Message message: messages ? messages.current : null

    title: productName
    flags: Qt.Dialog
    color: Theme.surface
    width: card.implicitWidth + 40
    height: card.implicitHeight + 40
    visible: message !== null && !shownElsewhere

    onClosing: close => {
        if (root.message) {
            close.accepted = false
            card.answer(root.message.escapeChoice >= 0 ? root.message.escapeChoice : root.message.defaultChoice)
        }
    }

    MessageCard {
        id: card

        x: 20
        y: 20
        width: root.width - 40
        message: root.message
        messages: root.messages
        focus: true
    }
}
