// A state in words, led by a dot or an icon so it never rests on color alone.
// kind: "neutral", "ok" (running), "warn" (paused, may be slow) or "bad"
// (missing, failed). MachineStatus and the bars use it.
import QtQuick
import Beigebox.Ui

Row {
    id: root

    property alias text: label.text
    // Small by default; a status that heads a card sets it larger
    property alias font: label.font
    property string kind: "neutral"
    // An icon instead of the dot, such as "pause" or "alert"
    property string iconName: ""
    // Leads with a dot when there is no icon; plain words without it
    property bool dot: true
    // The color of a neutral state; a selected row lifts it to fg2
    property color neutralColor: Theme.fg3
    // The widest its words get before they are cut short; none by default
    property real maximumTextWidth: -1

    readonly property color tint: kind === "ok" ? Theme.ok : kind === "warn" ? Theme.warn : kind === "bad" ? Theme.bad : neutralColor

    spacing: 6

    Accessible.role: Accessible.StaticText
    Accessible.name: text

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        visible: root.dot && root.iconName === ""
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

        width: root.maximumTextWidth >= 0 ? Math.min(implicitWidth, root.maximumTextWidth) : implicitWidth
        height: 16
        font.pixelSize: Theme.smallSize
        color: root.tint
    }
}
