// A machine's state, a Library.MachineState, in a word or two, and how a
// status shows it; empty for a machine that is off. Then which machines a
// view of the library shows: those in a state, all, or the favourites.
// MachineStatus, MachineDetail, MachineFilter, MachineList, MachineTable and
// LibraryWindow use them.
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

// What a view shows, besides a state: every machine, or the favourites
var all = -1
var favourites = -2

// What a view shows in a word or two
function shownWords(shown) {
    switch (shown) {
    case all:
        return qsTr("All machines")
    case favourites:
        return qsTr("Favourites")
    }
    return words(shown)
}

// The role and value a SortFilterModel keeps the rows of a view by; no
// role for every machine
function filterRole(shown) {
    return shown === favourites ? "favourite" : shown === all ? "" : "status"
}

function filterValue(shown) {
    return shown === favourites ? true : shown
}
