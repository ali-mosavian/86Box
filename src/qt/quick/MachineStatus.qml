// A machine's state in a few words: running, paused, waiting on a dialog or
// having its hardware changed, else what is wrong with it, else offText: when
// it was last used, unless a view shows that apart.
// MachineRow and MachineTable show it.
import QtQuick
import Beigebox.Ui
import "MachineStates.js" as MachineStates

Status {
    id: root

    property int status: Library.Off
    property string problem: ""
    property var lastUsed
    property string offText: Format.ago(lastUsed)

    readonly property bool off: status === Library.Off

    kind: !off ? MachineStates.kind(status) : problem !== "" ? "bad" : "neutral"
    // A time needs no dot
    dot: kind !== "neutral"
    iconName: !off ? MachineStates.iconName(status) : problem !== "" ? "alert" : ""
    text: !off ? MachineStates.words(status) : problem !== "" ? problem : offText
}
