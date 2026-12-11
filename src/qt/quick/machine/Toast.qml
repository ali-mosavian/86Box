// One short notice on a small rounded card, such as "Fast forward is off".
// Keys go where the text has %1, as in "Press %1 to free the mouse"; an icon
// may lead it, and an action, such as Undo, may end it. Notices shows them;
// it never takes the keyboard.
import QtQuick
import Beigebox.Ui

Pill {
    id: root

    property string text: ""
    property string keys: ""
    property string iconName: ""
    property string actionText: ""

    signal acted

    readonly property int split: keys !== "" ? text.indexOf("%1") : -1

    minimumHeight: 32
    spacing: 6

    Accessible.role: Accessible.StaticText
    Accessible.name: split >= 0 ? text.replace("%1", keys) : text

    Icon {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.iconName !== ""
        name: root.iconName
        color: Theme.fg2
    }

    Label {
        anchors.verticalCenter: parent.verticalCenter
        visible: text !== ""
        text: root.split >= 0 ? root.text.slice(0, root.split).trim() : root.text
        font.pixelSize: Theme.smallSize
    }

    KeyHint {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.split >= 0
        text: root.keys
    }

    Label {
        anchors.verticalCenter: parent.verticalCenter
        visible: text !== ""
        text: root.split >= 0 ? root.text.slice(root.split + 2).trim() : ""
        font.pixelSize: Theme.smallSize
    }

    LinkButton {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.actionText !== ""
        text: root.actionText
        font.pixelSize: Theme.smallSize
        onClicked: root.acted()
    }
}
