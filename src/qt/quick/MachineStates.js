// A machine's state, a Library.MachineState, in a word or two, and how a
// status shows it; empty for a machine that is off.
// MachineStatus, MachineDetail and MachineFilter show them.
// Not a library: it reads Library from the imports of the file importing it.

function words(state) {
    switch (state) {
    case Library.Running:
        return qsTr("Running")
    case Library.Paused:
        return qsTr("Paused")
    case Library.Waiting:
        return qsTr("Waiting")
    case Library.ChangingHardware:
        return qsTr("Changing hardware")
    }
    return ""
}

// The kind of Status it shows as
function kind(state) {
    switch (state) {
    case Library.Running:
        return "ok"
    case Library.Paused:
    case Library.Waiting:
        return "warn"
    }
    return "neutral"
}

// The icon its Status shows, if any; else a kind not neutral shows a dot
function iconName(state) {
    switch (state) {
    case Library.Paused:
        return "pause"
    case Library.ChangingHardware:
        return "sliders"
    }
    return ""
}
