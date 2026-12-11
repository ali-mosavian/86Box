// Which machines a view of the library shows: all, those in one state, or the
// favourites, each with how many there are. Running and Favourites always
// have a segment; paused and waiting only while a machine is so, or while
// picked. MachineList and MachineTable share it.
import QtQuick
import Beigebox.Ui
import "MachineStates.js" as MachineStates

Segmented {
    id: root

    required property Library library
    // The machines shown, a Library.MachineState, or all or the favourites
    // as MachineStates names them
    property int shownState: MachineStates.all

    // The user picked which machines to show
    signal picked(int shownState)

    // What may have a segment after All, by what it shows, with its machines
    readonly property var counted: [
        { shown: Library.Running, machines: running, always: true },
        { shown: Library.Paused, machines: paused },
        { shown: Library.Waiting, machines: waiting },
        { shown: MachineStates.favourites, machines: favourites, always: true },
    ]
    readonly property var segments: counted.filter(segment => segment.always || segment.machines.count > 0 || segment.shown === root.shownState)
    // What the segments after All show
    readonly property var states: segments.map(segment => segment.shown)

    model: [{ text: qsTr("All"), count: all.count }].concat(segments.map(segment => ({
        text: MachineStates.shownWords(segment.shown),
        count: segment.machines.count
    })))
    onActivated: index => root.picked(index === 0 ? MachineStates.all : root.states[index - 1])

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

    SortFilterModel {
        id: favourites

        sourceModel: root.library.machines
        filterRoleName: "favourite"
        filterValue: true
    }
}
