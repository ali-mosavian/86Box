// Which machines a view of the library shows: all, or those in one state,
// each with how many there are. Running always has a segment; paused and
// waiting only while a machine is so, or while picked. MachineList and
// MachineTable share it.
import QtQuick
import Beigebox.Ui
import "MachineStates.js" as MachineStates

Segmented {
    id: root

    required property Library library
    // The state of the machines shown, a Library.MachineState, or -1 for all
    property int shownState: -1

    // The user picked which machines to show
    signal picked(int shownState)

    readonly property var counted: [running, paused, waiting]
    // The states that have a segment, after All
    readonly property var states: counted.filter(model => model === running || model.count > 0 || model.filterValue === root.shownState)
                                         .map(model => model.filterValue)

    model: [{ text: qsTr("All"), count: all.count }].concat(states.map(state => ({
        text: MachineStates.words(state),
        count: counted.find(model => model.filterValue === state).count
    })))
    onActivated: index => root.picked(index === 0 ? -1 : root.states[index - 1])

    // Follows shownState, also after the user picked a segment
    Binding {
        target: root
        property: "currentIndex"
        value: root.states.indexOf(root.shownState) + 1
    }

    SortFilterModel {
        id: all

        sourceModel: root.library.machines
    }

    SortFilterModel {
        id: running

        sourceModel: root.library.machines
        filterRoleName: "status"
        filterValue: Library.Running
    }

    SortFilterModel {
        id: paused

        sourceModel: root.library.machines
        filterRoleName: "status"
        filterValue: Library.Paused
    }

    SortFilterModel {
        id: waiting

        sourceModel: root.library.machines
        filterRoleName: "status"
        filterValue: Library.Waiting
    }
}
