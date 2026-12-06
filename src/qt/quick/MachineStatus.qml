// A machine's state in a few words: running or paused, else what is wrong
// with it, else when it was last used.
import QtQuick
import Beigebox.Ui

Status {
    id: root

    property int status: Library.Off
    property string problem: ""
    property var lastUsed

    kind: status === Library.Running ? "ok" : status === Library.Paused ? "warn" : problem !== "" ? "bad" : "neutral"
    // A time needs no dot
    dot: kind !== "neutral"
    iconName: status === Library.Running ? "" : status === Library.Paused ? "pause" : problem !== "" ? "alert" : ""
    text: status === Library.Running ? qsTr("Running")
        : status === Library.Paused ? qsTr("Paused")
        : problem !== "" ? problem : Format.ago(lastUsed)
}
