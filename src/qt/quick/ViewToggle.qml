// Switches the library between the list with the picked machine's details and
// the table of every machine. In the header of MachineList and of
// MachineTable.
import QtQuick
import Beigebox.Ui

Segmented {
    id: root

    // "list" or "table"
    property string view: "list"

    // The user picked a view
    signal picked(string view)

    model: [
        { iconName: "list", label: qsTr("List with details") },
        { iconName: "table", label: qsTr("Table") },
    ]
    onActivated: index => root.picked(index === 1 ? "table" : "list")

    // Follows view, also after the user picked a segment
    Binding {
        target: root
        property: "currentIndex"
        value: root.view === "table" ? 1 : 0
    }
}
