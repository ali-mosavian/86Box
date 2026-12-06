// Which machines a view of the library shows: all, or the running ones, each
// with how many there are. MachineList and MachineTable share it.
import QtQuick
import Beigebox.Ui

Segmented {
    id: root

    required property Library library
    property bool runningOnly: false

    // The user picked which machines to show
    signal picked(bool runningOnly)

    model: [
        { text: qsTr("All"), count: all.count },
        { text: qsTr("Running"), count: running.count },
    ]
    onActivated: index => root.picked(index === 1)

    // Follows runningOnly, also after the user picked a segment
    Binding {
        target: root
        property: "currentIndex"
        value: root.runningOnly ? 1 : 0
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
}
