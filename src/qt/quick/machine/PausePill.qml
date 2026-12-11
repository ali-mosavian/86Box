// Why the machine is paused, over the top of its screen. Paused by hand, it
// offers Resume; paused by itself, it says why, and the machine resumes by
// itself when the reason goes.
import QtQuick
import Beigebox.Ui

Pill {
    id: root

    property Machine machine
    property string productName: ""

    readonly property int reason: machine ? machine.pausedBy : Machine.NotPaused
    readonly property bool byUser: reason === Machine.ByUser

    visible: reason !== Machine.NotPaused
    minimumHeight: 44
    rightPadding: byUser ? 8 : 14

    Status {
        anchors.verticalCenter: parent.verticalCenter
        kind: "warn"
        iconName: "pause"
        text: qsTr("Paused")
    }

    Label {
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.fg2
        text: root.byUser ? qsTr("The screen is frozen as it was. No time passes inside.")
            : root.reason === Machine.InBackground ? qsTr("while %1 is in the background").arg(root.productName)
            : root.reason === Machine.ByDialog && root.machine.onTop !== "" ? qsTr("while %1 is open on top").arg(root.machine.onTop)
            : root.reason === Machine.ByDialog ? qsTr("while a dialog is open on top")
            : qsTr("while the emulator is busy")
    }

    LinkButton {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.reason === Machine.InBackground
        text: qsTr("Change")
        // At "Pause machines while Beigebox is in the background"
        onClicked: root.machine.openPreferences("start")
    }

    Button {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.byUser
        size: "small"
        kind: "primary"
        text: qsTr("Resume")
        hint: root.machine ? (root.machine.keys.pause || "") : ""
        onClicked: root.machine.setPaused(false)
    }
}
