// Asks for a machine's new name. Left empty, it shows its folder's name.
// LibraryWindow opens it for Rename.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Dialog {
    id: root

    required property Library library

    // Asks for a new name for a machine, by id
    function ask(id) {
        machine.key = id
        field.text = machine.values.name ?? ""
        open()
    }

    function rename() {
        root.library.rename(machine.key, field.text)
        close()
    }

    title: qsTr("Rename %1").arg(machine.values.name ?? "")
    text: qsTr("Leave it empty to show the name of its folder.")
    onAboutToShow: {
        field.selectAll()
        field.forceActiveFocus()
    }

    ModelRow {
        id: machine

        model: root.library.machines
        keyRole: "id"
    }

    TextField {
        id: field

        Layout.fillWidth: true
        Accessible.name: qsTr("Name")
        onAccepted: root.rename()
    }

    buttons: [
        Button {
            kind: "quiet"
            text: qsTr("Cancel")
            onClicked: root.close()
        },
        Button {
            kind: "primary"
            text: qsTr("Rename")
            onClicked: root.rename()
        }
    ]
}
