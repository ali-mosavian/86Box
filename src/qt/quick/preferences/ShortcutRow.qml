// One command and its keys, with Change to give it others: the row turns
// into a field that takes the next keys pressed. Enter keeps them, Esc
// cancels, Backspace clears; a clash names the other command first, and keys
// the system keeps are refused. PreferencesPage and ShortcutsDialog list them.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    required property Shortcuts shortcuts
    // The binding's roles, as Shortcuts names them
    required property string name
    required property string label
    required property string sequence
    required property string keys
    required property bool isDefault
    // The full list's row: a button that clears it, and a way back to the
    // default
    property bool full: false

    // Taking keys, and the keys taken so far
    property bool capturing: false
    property string captured: ""
    readonly property string clash: capturing ? shortcuts.clashWith(name, captured) : ""
    readonly property bool refused: capturing && captured !== "" && root.shortcuts.reserved(captured)

    function change() {
        root.captured = root.sequence
        root.capturing = true
        field.forceActiveFocus()
    }

    function keep() {
        if (root.refused)
            return
        root.shortcuts.set(root.name, root.captured)
        root.capturing = false
    }

    function cancel() {
        root.capturing = false
    }

    implicitHeight: capturing ? editor.implicitHeight + 16 : Math.max(42, shown.implicitHeight + 8)

    Accessible.role: Accessible.Grouping
    Accessible.name: label

    Rectangle {
        width: parent.width
        height: 1
        visible: !root.capturing
        color: Theme.line
    }

    // The command and its keys, as they are
    RowLayout {
        id: shown

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        visible: !root.capturing
        spacing: 16

        Label {
            Layout.fillWidth: true
            text: root.label
        }

        LinkButton {
            visible: root.full && !root.isDefault
            text: qsTr("Back to the default")
            font.pixelSize: Theme.smallSize
            onClicked: root.shortcuts.reset(root.name)
        }

        KeyHint {
            visible: root.keys !== ""
            text: root.keys
        }

        Label {
            visible: root.keys === ""
            text: qsTr("Not set")
            font.pixelSize: Theme.smallSize
            color: Theme.fg3
        }

        Button {
            kind: "quiet"
            size: "small"
            text: qsTr("Change")
            Accessible.name: qsTr("Change the shortcut for %1").arg(root.label)
            onClicked: root.change()
        }

        Item {
            visible: root.full
            implicitWidth: 26
            implicitHeight: 26

            Button {
                anchors.fill: parent
                visible: root.keys !== ""
                kind: "quiet"
                size: "small"
                iconName: "x"
                Accessible.name: qsTr("Clear the shortcut for %1").arg(root.label)
                onClicked: root.shortcuts.clear(root.name)
            }
        }
    }

    // Taking the next keys pressed
    Rectangle {
        id: editor

        anchors.fill: parent
        anchors.leftMargin: -10
        anchors.rightMargin: -10
        visible: root.capturing
        implicitHeight: editorColumn.implicitHeight + 16
        radius: Theme.radius
        color: Theme.sel

        ColumnLayout {
            id: editorColumn

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            spacing: 6

            RowLayout {
                Layout.fillWidth: true
                spacing: 16

                Label {
                    Layout.fillWidth: true
                    text: root.label
                    font.weight: Theme.weightMedium
                }

                // The field the keys go to
                FocusScope {
                    id: field

                    implicitWidth: 220
                    implicitHeight: Theme.controlHeight
                    activeFocusOnTab: true

                    Accessible.role: Accessible.EditableText
                    Accessible.name: qsTr("Press the new keys")

                    // Plain Enter, Esc and Backspace answer; any other keys
                    // are the new shortcut
                    Keys.onPressed: event => {
                        event.accepted = true
                        const plain = (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.ShiftModifier | Qt.MetaModifier)) === 0
                        if (plain && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter))
                            root.keep()
                        else if (plain && event.key === Qt.Key_Escape)
                            root.cancel()
                        else if (plain && event.key === Qt.Key_Backspace) {
                            root.shortcuts.clear(root.name)
                            root.cancel()
                        } else {
                            const keys = root.shortcuts.sequenceOf(event.key, event.modifiers)
                            if (keys !== "")
                                root.captured = keys
                        }
                    }
                    onActiveFocusChanged: if (!activeFocus && root.capturing && !keepButton.hovered && !cancelButton.hovered) root.cancel()

                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radius
                        color: Theme.surface
                        border.width: 2
                        border.color: Theme.accent
                    }

                    // Only the keys: the field's frame says it takes them
                    KeyHint {
                        anchors.left: parent.left
                        anchors.leftMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root.captured !== ""
                        text: root.shortcuts.keysOf(root.captured)
                    }
                }

                Button {
                    id: keepButton

                    kind: "primary"
                    size: "small"
                    text: qsTr("Keep")
                    hint: "Enter"
                    enabled: !root.refused
                    onClicked: root.keep()
                }

                Button {
                    id: cancelButton

                    kind: "quiet"
                    size: "small"
                    text: qsTr("Cancel")
                    hint: "Esc"
                    onClicked: root.cancel()
                }
            }

            // What keeping the keys would do
            Rectangle {
                Layout.fillWidth: true
                visible: note.text !== ""
                implicitHeight: note.implicitHeight + 12
                radius: Theme.radius
                color: root.refused ? Theme.badSoft : Theme.warnSoft

                Row {
                    id: noteRow

                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 8

                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: "alert"
                        color: note.color
                    }

                    Label {
                        id: note

                        width: noteRow.width - Theme.iconSize - noteRow.spacing
                        text: root.refused ? qsTr("The system keeps %1 for itself. Press other keys.").arg(root.shortcuts.keysOf(root.captured))
                                           : root.clash !== "" ? qsTr("%1 is \"%2\" now. Keeping it here leaves that one without a shortcut.").arg(root.shortcuts.keysOf(root.captured)).arg(root.clash)
                                                               : ""
                        font.pixelSize: Theme.smallSize
                        color: root.refused ? Theme.bad : Theme.warn
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
            }
        }
    }
}
