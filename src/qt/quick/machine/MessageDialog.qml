// The emulator's messages over the machine's window, one at a time, each
// waiting for its answer. MachineWindow holds it; in full screen it is
// centred on the picture like any dialog.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

Popover {
    id: root

    property Messages messages
    property bool canShowLog: false

    signal logRequested

    readonly property Message message: messages ? messages.current : null

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    padding: 20
    modal: true
    // Only an answer takes a message down
    closePolicy: T.Popup.NoAutoClose
    visible: message !== null

    contentItem: MessageCard {
        message: root.message
        messages: root.messages
        canShowLog: root.canShowLog
        focus: true
        onLogRequested: root.logRequested()
    }
}
