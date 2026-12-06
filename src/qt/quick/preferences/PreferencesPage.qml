// Preferences: every setting that holds for the app and every machine, by
// section, found by any word of a row; the shortcuts used most, and the way to
// all of them. Each change is saved as it is made. LibraryWindow shows it in
// place of the machines; PreferencesWindow holds it in a machine's process.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

FocusScope {
    id: root

    required property AppPreferences preferences
    property string productName: ""
    // The way back, such as "Library"; none when the page is a window of
    // its own
    property string backText: qsTr("Library")
    // The section shown at the top, by id
    readonly property string currentSection: page.current

    signal backRequested

    // The section asked for, kept at the top while the page lays itself
    // out, until the user scrolls
    property string wanted: ""

    // Shows a section at the top, by id
    function show(id) {
        root.wanted = id
        root.placeWanted()
    }

    function placeWanted() {
        const section = page.section(root.wanted)
        if (section)
            list.contentY = Math.max(0, Math.min(page.y + section.y, list.contentHeight - list.height))
    }

    // Shows the full list of shortcuts
    function showShortcuts() {
        allShortcuts.open()
    }

    Keys.onEscapePressed: event => {
        if (find.text !== "") {
            find.clear()
            list.forceActiveFocus()
        } else if (root.backText !== "") {
            root.backRequested()
        } else {
            event.accepted = false
        }
    }

    Shortcut {
        sequences: [StandardKey.Find]
        enabled: root.visible
        onActivated: find.forceActiveFocus()
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.bg
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // The way back, the title, finding and resetting
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 49
            color: Theme.panel

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.line
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                anchors.bottomMargin: 1
                spacing: 12

                Button {
                    visible: root.backText !== ""
                    kind: "quiet"
                    iconName: "back"
                    text: root.backText
                    onClicked: root.backRequested()
                }

                Label {
                    text: qsTr("Preferences")
                    font.pixelSize: Theme.titleSize
                    font.weight: Theme.weightSemiBold
                    Accessible.role: Accessible.Heading
                }

                Item {
                    Layout.fillWidth: true
                }

                TextField {
                    id: find

                    Layout.fillWidth: true
                    Layout.minimumWidth: 200
                    Layout.maximumWidth: 380
                    iconName: "search"
                    hint: "Ctrl F"
                    clearable: true
                    placeholderText: qsTr("Find a preference")
                    Keys.onDownPressed: list.forceActiveFocus()
                }

                Item {
                    Layout.fillWidth: true
                }

                Button {
                    kind: "quiet"
                    text: qsTr("Reset all…")
                    onClicked: resetDialog.open()
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // The sections, to go to one
            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 200
                color: Theme.panel

                Rectangle {
                    anchors.right: parent.right
                    width: 1
                    height: parent.height
                    color: Theme.line
                }

                Column {
                    id: anchors

                    x: 12
                    y: 24
                    width: parent.width - 24 - 1
                    spacing: 2

                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Sections")

                    Repeater {
                        model: root.preferences.sections

                        delegate: PageAnchor {
                            required property var modelData

                            width: anchors.width
                            text: modelData.title
                            current: page.current === modelData.id
                            visible: page.section(modelData.id)?.visible ?? true
                            onClicked: root.show(modelData.id)
                        }
                    }
                }
            }

            Flickable {
                id: list

                Layout.fillWidth: true
                Layout.fillHeight: true
                contentHeight: page.implicitHeight + 64
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                activeFocusOnTab: false

                onMovementStarted: root.wanted = ""
                onContentHeightChanged: if (root.wanted !== "") root.placeWanted()
                onHeightChanged: if (root.wanted !== "") root.placeWanted()

                // Wheel and keys scroll like a page
                Keys.onUpPressed: list.flick(0, 800)
                Keys.onDownPressed: list.flick(0, -800)
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_PageDown)
                        list.contentY = Math.min(list.contentY + list.height * 0.9, Math.max(0, list.contentHeight - list.height))
                    else if (event.key === Qt.Key_PageUp)
                        list.contentY = Math.max(0, list.contentY - list.height * 0.9)
                    else
                        return
                    event.accepted = true
                }

                Column {
                    id: page

                    // The section at the top of the view, by id, or the one
                    // gone to, which may be too short to reach the top
                    readonly property string current: {
                        if (page.section(root.wanted)?.visible)
                            return root.wanted
                        let at = ""
                        for (let i = 0; i < sections.count; i++) {
                            const section = sections.itemAt(i)
                            if (section && section.visible && (at === "" || section.y <= list.contentY + 24))
                                at = section.sectionId
                        }
                        return at
                    }

                    // A section's item, by id
                    function section(id) {
                        for (let i = 0; i < sections.count; i++)
                            if (sections.itemAt(i)?.sectionId === id)
                                return sections.itemAt(i)
                        return null
                    }

                    x: 40
                    y: 24
                    width: Math.min(760, list.width - 80)
                    spacing: 28

                    Label {
                        width: page.width
                        bottomPadding: -4
                        text: qsTr("These apply to %1 and to every machine. Changes are saved as you make them.").arg(root.productName)
                        color: Theme.fg2
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }

                    Repeater {
                        id: sections

                        model: root.preferences.sections

                        delegate: Column {
                            id: section

                            required property var modelData
                            readonly property string sectionId: modelData.id
                            readonly property bool holdsShortcuts: root.preferences.shortcuts !== null
                                                                   && root.preferences.shortcutsSection === sectionId

                            width: page.width
                            visible: rows.count > 0 || (holdsShortcuts && featured.count > 0)
                            spacing: 0

                            Accessible.role: Accessible.Grouping
                            Accessible.name: modelData.title

                            SortFilterModel {
                                id: rows

                                sourceModel: root.preferences.settings
                                filterRoleName: "section"
                                filterValue: section.sectionId
                                searchText: find.text
                                searchRoleNames: ["search"]
                            }

                            Label {
                                bottomPadding: 8
                                text: section.modelData.title
                                font.pixelSize: Theme.titleSize
                                font.weight: Theme.weightSemiBold
                                Accessible.role: Accessible.Heading
                            }

                            Repeater {
                                model: rows

                                delegate: PreferenceRow {
                                    width: section.width
                                    preferences: root.preferences
                                }
                            }

                            // The shortcuts used most, and the way to all
                            SortFilterModel {
                                id: featured

                                sourceModel: section.holdsShortcuts ? root.preferences.shortcuts : null
                                filterRoleName: find.text.trim() === "" ? "featured" : ""
                                filterValue: true
                                searchText: find.text
                                searchRoleNames: ["label", "keys"]
                            }

                            Column {
                                width: section.width
                                visible: section.holdsShortcuts && featured.count > 0

                                Rectangle {
                                    width: parent.width
                                    height: 1
                                    color: Theme.line
                                }

                                SectionLabel {
                                    topPadding: 16
                                    bottomPadding: 6
                                    text: qsTr("Shortcuts")
                                }

                                Repeater {
                                    model: featured

                                    delegate: ShortcutRow {
                                        width: section.width
                                        shortcuts: root.preferences.shortcuts
                                    }
                                }

                                Item {
                                    width: parent.width
                                    implicitHeight: 44

                                    Rectangle {
                                        width: parent.width
                                        height: 1
                                        color: Theme.line
                                    }

                                    LinkButton {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: qsTr("All %n shortcut(s)…", "", root.preferences.shortcuts?.count ?? 0)
                                        onClicked: root.showShortcuts()
                                    }
                                }
                            }
                        }
                    }

                    Label {
                        visible: page.current === ""
                        width: page.width
                        text: qsTr("No preference matches \"%1\".").arg(find.text.trim())
                        color: Theme.fg3
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
            }
        }
    }

    ShortcutsDialog {
        id: allShortcuts

        shortcuts: root.preferences.shortcuts
        onResetRequested: resetShortcutsDialog.open()
    }

    Dialog {
        id: resetDialog

        title: qsTr("Reset every preference?")
        text: qsTr("Each one, and each shortcut, goes back to how it was at first. The folders stay as they are.")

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
                    root.preferences.resetAll()
                }
            }
        ]
    }

    Dialog {
        id: resetShortcutsDialog

        title: qsTr("Reset every shortcut?")
        text: qsTr("Each one goes back to the keys it had at first.")

        buttons: [
            Button {
                kind: "quiet"
                text: qsTr("Cancel")
                onClicked: resetShortcutsDialog.close()
            },
            Button {
                kind: "primary"
                danger: true
                text: qsTr("Reset all")
                onClicked: {
                    resetShortcutsDialog.close()
                    root.preferences.shortcuts.resetAll()
                }
            }
        ]
    }
}
