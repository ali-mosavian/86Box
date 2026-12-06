// The machine's main actions in its bars: Pause or Resume, Ctrl+Alt+Del and
// the Send keys menu. Keys can't be sent to a paused machine. A bar short of
// room shows Send keys, then Pause, by their icons only.
import QtQuick
import Beigebox.Ui

Row {
    id: root

    property Machine machine
    property bool shortSendKeys: false
    property bool shortPause: false

    // For the bar's room: the Send keys button's width as shown
    readonly property real sendKeysWidth: sendKeys.implicitWidth

    signal sendKeysRequested(Item button)

    readonly property bool paused: machine !== null && machine.paused

    function keys(name) {
        return machine ? (machine.keys[name] || "") : ""
    }

    spacing: 4

    Button {
        anchors.verticalCenter: parent.verticalCenter
        size: "small"
        kind: root.paused ? "default" : "quiet"
        compact: root.shortPause
        iconName: root.paused ? "play" : "pause"
        text: root.paused ? qsTr("Resume") : qsTr("Pause")
        enabled: root.machine !== null && root.machine.canPause
        onClicked: root.machine.setPaused(!root.paused)
    }

    Button {
        anchors.verticalCenter: parent.verticalCenter
        size: "small"
        text: "Ctrl+Alt+Del"
        enabled: !root.paused
        onClicked: root.machine.keyboard.send("ctrl_alt_del")
    }

    Button {
        id: sendKeys

        anchors.verticalCenter: parent.verticalCenter
        size: "small"
        kind: "quiet"
        compact: root.shortSendKeys
        iconName: "keyboard"
        trailingIconName: "down"
        text: qsTr("Send keys")
        enabled: !root.paused
        onClicked: root.sendKeysRequested(sendKeys)
    }
}
