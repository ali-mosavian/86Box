// A state in words, led by a dot or an icon so it never rests on color alone.
// kind: "neutral", "ok" (running), "warn" (paused, may be slow) or "bad" (missing, failed).
import QtQuick
import Beigebox.Ui

Row {
    id: root

    property alias text: label.text
    property string kind: "neutral"
    // An icon instead of the dot, such as "pause" or "alert"
    property string iconName: ""

    readonly property color tint: kind === "ok" ? Theme.ok : kind === "warn" ? Theme.warn : kind === "bad" ? Theme.bad : Theme.fg3

    spacing: 6

    Accessible.role: Accessible.StaticText
    Accessible.name: text

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.iconName === ""
        width: 8
        height: 8
        radius: 4
        color: root.tint
    }

    Icon {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.iconName !== ""
        name: root.iconName
        small: true
        color: root.tint
    }

    Label {
        id: label

        height: 16
        font.pixelSize: Theme.smallSize
        color: root.tint
    }
}
