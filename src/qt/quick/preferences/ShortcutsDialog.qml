// Every shortcut, by where it works, with what each place keeps and why, to
// find by name or keys and change with the keys pressed, and Reset all…
// with its ask. PreferencesPage opens it
// from "All shortcuts"; the Library from Help and the palette, over itself.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

Popover {
    id: root

    required property Shortcuts shortcuts
    // A row is taking keys: Esc is its own then, not the dialog's
    readonly property bool capturing: list.capturingRows > 0

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(880, (parent?.width ?? 880) - 48)
    height: Math.min(1200, (parent?.height ?? 800) - 48)
    padding: 0
    modal: true
    closePolicy: capturing ? T.Popup.NoAutoClose : T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

    onAboutToShow: find.clear()
    onOpened: find.forceActiveFocus()

    contentItem: ColumnLayout {
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 28
            Layout.leftMargin: 40
            Layout.rightMargin: 40
            spacing: 12

            Label {
                Layout.fillWidth: true
                text: qsTr("All shortcuts")
                font.pixelSize: Theme.titleSize
                font.weight: Theme.weightSemiBold
            }

            TextField {
                id: find

                Layout.preferredWidth: 240
                iconName: "search"
                clearable: true
                placeholderText: qsTr("Find a shortcut or a key")
            }

            Button {
                kind: "quiet"
                text: qsTr("Reset all…")
                onClicked: resetDialog.open()
            }
        }

        Flickable {
            id: list

            property int capturingRows: 0

            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: groups.implicitHeight + 28
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: groups

                x: 40
                width: list.width - 80
                spacing: 6

                Repeater {
                    model: root.shortcuts?.groups ?? []

                    delegate: Column {
                        id: group

                        required property var modelData

                        width: groups.width
                        visible: inGroup.count > 0
                        spacing: 0

                        SortFilterModel {
                            id: inGroup

                            sourceModel: root.shortcuts
                            filterRoleName: "group"
                            filterValue: group.modelData.id
                            searchText: find.text
                            searchRoleNames: ["label", "keys"]
                        }

                        SectionLabel {
                            topPadding: 6
                            bottomPadding: 6
                            text: group.modelData.title
                        }

                        // What the place keeps and why; a search shows only
                        // the rows
                        Label {
                            width: group.width
                            visible: text !== "" && find.text === ""
                            bottomPadding: 10
                            text: group.modelData.note ?? ""
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.smallSize
                            lineHeight: 1.35
                            color: Theme.fg2
                        }

                        Repeater {
                            model: inGroup

                            delegate: ShortcutRow {
                                width: group.width
                                shortcuts: root.shortcuts
                                full: true
                                onCapturingChanged: list.capturingRows += capturing ? 1 : -1
                                Component.onDestruction: if (capturing) list.capturingRows--
                            }
                        }
                    }
                }

                SortFilterModel {
                    id: matching

                    sourceModel: root.shortcuts
                    searchText: find.text
                    searchRoleNames: ["label", "keys"]
                }

                Label {
                    visible: matching.count === 0
                    topPadding: 12
                    text: qsTr("Nothing matches \"%1\"").arg(find.text.trim())
                    color: Theme.fg3
                }
            }
        }
    }

    Dialog {
        id: resetDialog

        title: qsTr("Reset every shortcut?")
        text: qsTr("Each one goes back to the keys it had at first.")

        buttons: [
            Button {
                kind: "quiet"
                text: qsTr("Cancel")
                onClicked: resetDialog.close()
            },
            Button {
                kind: "primary"
                danger: true
                text: qsTr("Reset all")
                onClicked: {
                    resetDialog.close()
                    root.shortcuts.resetAll()
                }
            }
        ]
    }
}
