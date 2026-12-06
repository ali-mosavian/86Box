// What can be done with one machine, from its "more" button or a right click.
import QtQuick
import Beigebox.Ui

Menu {
    id: root

    required property Library library
    // The machine, as its row in library.machines holds it
    property var machine: ({})

    // The user asked to remove it; the window asks to be sure
    signal removeRequested(string id)

    readonly property bool off: machine.status === Library.Off

    MenuItem {
        text: root.off ? qsTr("Start") : qsTr("Show window")
        iconName: "play"
        hint: "Enter"
        font.weight: Theme.weightSemiBold
        onTriggered: root.library.start(root.machine.id)
    }

    MenuItem {
        text: qsTr("Change its hardware")
        iconName: "sliders"
        hint: "Ctrl E"
        onTriggered: root.library.editHardware(root.machine.id)
    }

    MenuSeparator {}

    MenuItem {
        text: qsTr("Duplicate")
        iconName: "copy"
        hint: "Ctrl D"
        onTriggered: root.library.duplicate(root.machine.id)
    }

    MenuSeparator {}

    MenuItem {
        text: qsTr("Open its folder")
        iconName: "folder"
        onTriggered: root.library.openFolder(root.machine.id)
    }

    MenuItem {
        text: qsTr("Screenshots")
        iconName: "camera"
        detail: root.machine.screenshots > 0 ? root.machine.screenshots : ""
        onTriggered: root.library.openScreenshots(root.machine.id)
    }

    MenuSeparator {}

    MenuItem {
        text: qsTr("Remove…")
        iconName: "trash"
        hint: "Del"
        danger: true
        enabled: root.off
        onTriggered: root.removeRequested(root.machine.id)
    }
}
