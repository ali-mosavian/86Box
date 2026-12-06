// A machine's state in a few words: running or paused, else what is wrong with
// it, else offText: when it was last used, unless a view shows that apart.
// MachineRow and MachineTable show it.
import QtQuick
import Beigebox.Ui

Status {
    id: root

    property int status: Library.Off
    property string problem: ""
    property var lastUsed
    property string offText: Format.ago(lastUsed)

    kind: status === Library.Running ? "ok" : status === Library.Paused ? "warn" : problem !== "" ? "bad" : "neutral"
    // A time needs no dot
    dot: kind !== "neutral"
    iconName: status === Library.Running ? "" : status === Library.Paused ? "pause" : problem !== "" ? "alert" : ""
    text: status === Library.Running ? qsTr("Running")
        : status === Library.Paused ? qsTr("Paused")
        : problem !== "" ? problem : offText
}
