// A rounded label for a machine's tags and a part's state. kind: "neutral",
// "live" (changes at once) or "wait" (waits for a restart). Not shown yet:
// machine tags are hidden for now.
import QtQuick
import Beigebox.Ui

Rectangle {
    id: root

    property alias text: label.text
    property string kind: "neutral"

    implicitWidth: label.implicitWidth + 16
    implicitHeight: 20
    radius: height / 2
    color: kind === "live" ? Theme.sel : kind === "wait" ? Theme.warnSoft : Theme.well

    Label {
        id: label

        anchors.centerIn: parent
        font.pixelSize: Theme.smallSize
        color: root.kind === "live" ? Theme.accent : root.kind === "wait" ? Theme.warn : Theme.fg2
    }
}
