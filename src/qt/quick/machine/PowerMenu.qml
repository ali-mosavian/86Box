// The Power menu: press the machine's power button, its reset button, or
// pull the plug. The window asks first before the last two when asked to.
import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property Machine machine

    signal restartRequested
    signal turnOffRequested

    readonly property int button: machine ? machine.powerButton : Machine.NoPowerButton

    MenuItem {
        iconName: "power"
        text: root.button === Machine.Suspend ? qsTr("Suspend") : qsTr("Shut down")
        subtext: root.button === Machine.Suspend ? qsTr("Presses its power button, which suspends it.")
                                                  : qsTr("Presses its power button, so the system can close itself.")
        enabled: root.button !== Machine.NoPowerButton
        onTriggered: root.machine.pressPowerButton()
    }

    MenuItem {
        iconName: "restart"
        text: qsTr("Restart")
        subtext: qsTr("Presses its reset button. Unsaved work is lost.")
        onTriggered: root.restartRequested()
    }

    MenuSeparator {}

    MenuItem {
        iconName: "off"
        text: qsTr("Turn off now")
        subtext: qsTr("Like pulling the plug. Unsaved work is lost.")
        danger: true
        onTriggered: root.turnOffRequested()
    }
}
