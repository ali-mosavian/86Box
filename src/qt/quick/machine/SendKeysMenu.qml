// The Send keys menu: key combinations the host would take for itself, sent
// to the machine instead, and the clipboard typed into it.
pragma ComponentBehavior: Bound

import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property Machine machine

    Instantiator {
        model: root.machine ? root.machine.keyboard.combinations : []

        delegate: MenuItem {
            required property var modelData

            mono: true
            text: modelData.text
            onTriggered: root.machine.keyboard.send(modelData.name)
        }

        onObjectAdded: (index, object) => root.insertItem(index, object)
        onObjectRemoved: (index, object) => root.removeItem(object)
    }

    MenuSeparator {}

    MenuItem {
        text: qsTr("Paste as typing")
        hint: root.machine ? (root.machine.keys.paste_as_typing || "") : ""
        onTriggered: root.machine.keyboard.typeClipboard()
    }
}
