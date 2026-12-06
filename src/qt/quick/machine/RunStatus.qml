// How the machine runs, in a few words: its speed while it runs, Paused
// while it doesn't. The machine's bars show it after its name; short of
// room, only its dot or icon, with the words for screen readers.
import QtQuick
import Beigebox.Ui

Status {
    id: root

    property Machine machine
    property bool brief: false

    readonly property bool paused: machine !== null && machine.paused
    readonly property string words: paused ? qsTr("Paused") : qsTr("%1%").arg(machine ? machine.speed : 0)

    kind: paused ? "warn" : "ok"
    iconName: paused ? "pause" : ""
    text: brief ? "" : words
    Accessible.name: words
}
