// The command palette: one field to find machines, what to do with one, new
// machines and the app's own lines, by any words of their names, parts and
// commands. Up and Down
// move, Enter runs, Escape closes. LibraryWindow opens it from CommandField or
// with Ctrl K.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

Popover {
    id: root

    required property Library library
    required property LibraryCommands commands
    // The machine the window has picked, by id
    property string pickedId: ""
    // The app's name, over its own lines: its menus' entries (MenuEntries.js),
    // such as Keyboard shortcuts and About
    property string productName: ""
    property var appEntries: []

    // The roles a machine is found by; every machine found shows, and the
    // rows scroll
    readonly property var machineRoles: ["name", "spec", "parts", "notes", "folderName"]

    // Shows the machine of the row the keys are on in the list: a found
    // machine's, else the one whose commands show
    function showCurrent() {
        const entry = root.entries[list.currentIndex]
        const id = entry && entry.kind === "machine" ? entry.id : target.values.id
        if (!id)
            return
        root.commands.showInLibrary.run({ "id": id })
        close()
    }

    // Runs the row the keys are on
    function runCurrent() {
        const item = list.currentItem
        if (!item)
            return
        item.run()
        close()
    }

    parent: T.Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    // Over the foot of the bar, under the search field it opens from, so a
    // machine's lines and the app's fit
    y: 44
    width: Math.min(640, parent.width - 32)
    padding: 0
    modal: true

    onAboutToShow: {
        field.clear()
        field.forceActiveFocus()
        list.currentIndex = 0
    }

    // The machines found, the most recent first; the count changes with each
    // row that comes or goes, which is when the rows below are made again
    SortFilterModel {
        id: machines

        sourceModel: root.library.machines
        searchText: field.text
        searchRegex: root.library.regexSearch
        searchRoleNames: root.machineRoles
        sortRoleName: "lastUsed"
        descending: true
    }

    SortFilterModel {
        id: setups

        sourceModel: root.library.setups
    }

    // The machine whose commands show: the picked one while the search finds
    // it or nothing, else the first found
    ModelRow {
        id: target

        model: root.library.machines
        keyRole: "id"
        key: machines.count === 0 || machines.indexOf("id", root.pickedId) >= 0 ? root.pickedId : machines.get(0, "id")
    }

    // The rows: { section, kind ("machine" or "command"), id of the machine,
    // command and the subject it acts on }
    readonly property var entries: {
        const search = field.text
        const regex = root.library.regexSearch
        const rows = []

        const found = qsTr("Machines")
        for (let row = 0; row < machines.count; row++)
            rows.push({ section: found, kind: "machine", id: machines.get(row, "id") })

        const machine = target.values
        if (target.row >= 0) {
            const section = qsTr("Do something with %1").arg(machine.name)
            const words = TextSearch.textOf(machineRoles.map(role => machine[role]))
            // The machine's own row starts it; showing it in the list comes
            // first
            for (const command of [commands.showInLibrary].concat(commands.machineCommands))
                if (command !== commands.start && command.can(machine) && TextSearch.matches(words + "\n" + command.text(machine), search, regex))
                    rows.push({ section: section, kind: "command", command: command, subject: machine })
        }

        const making = qsTr("New machine")
        for (const command of commands.libraryCommands)
            if (TextSearch.matches(command.text(), search, regex))
                rows.push({ section: making, kind: "command", command: command })
        for (let row = 0; row < setups.count; row++) {
            const setup = { id: setups.get(row, "id"), name: setups.get(row, "name") }
            if (TextSearch.matches(commands.newMachineFromSetup.text(setup), search, regex))
                rows.push({ section: making, kind: "command", command: commands.newMachineFromSetup, subject: setup })
        }

        for (const entry of root.appEntries)
            if (entry.kind === undefined && entry.enabled !== false && TextSearch.matches(entry.text, search, regex))
                rows.push({ section: root.productName, kind: "entry", entry: entry })
        return rows
    }

    contentItem: ColumnLayout {
        spacing: 0

        Accessible.role: Accessible.Dialog
        Accessible.name: qsTr("Command palette")

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 52
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            spacing: 10

            Icon {
                name: "search"
                color: Theme.fg3
            }

            T.TextField {
                id: field

                Layout.fillWidth: true
                Layout.fillHeight: true
                padding: 0
                verticalAlignment: TextInput.AlignVCenter
                font.family: Theme.sans
                font.pixelSize: Theme.searchSize
                color: Theme.fg
                selectionColor: Theme.sel
                selectedTextColor: Theme.fg
                placeholderText: qsTr("Search machines, parts and commands")
                Accessible.name: placeholderText

                Keys.onUpPressed: list.decrementCurrentIndex()
                Keys.onDownPressed: list.incrementCurrentIndex()
                Keys.onReturnPressed: root.runCurrent()
                Keys.onEnterPressed: root.runCurrent()
                Keys.onTabPressed: root.showCurrent()
                onTextChanged: list.currentIndex = 0

                Label {
                    anchors.fill: parent
                    verticalAlignment: Text.AlignVCenter
                    visible: field.text === "" && field.preeditText === ""
                    text: field.placeholderText
                    font.pixelSize: field.font.pixelSize
                    color: Theme.fg3
                }
            }

            KeyHint {
                text: "Esc"
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }

        ListView {
            id: list

            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight + topMargin + bottomMargin,
                                             root.parent.height - root.y - 24 - 52 - footer.implicitHeight - 2)
            visible: count > 0
            clip: true
            topMargin: 8
            bottomMargin: 8
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationWraps: false
            highlightMoveDuration: 0
            model: root.entries
            // The row the keys move to stays in sight
            onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)

            delegate: Column {
                id: entry

                required property int index
                required property var modelData
                readonly property bool startsSection: index === 0 || root.entries[index - 1].section !== modelData.section
                readonly property bool current: ListView.isCurrentItem

                // Does what the row stands for
                function run() {
                    if (modelData.kind === "machine")
                        root.commands.start.run(found.values)
                    else if (modelData.kind === "entry")
                        modelData.entry.run()
                    else
                        modelData.command.run(modelData.subject)
                }

                x: 8
                width: ListView.view.width - 16

                // A found machine, as it is now
                ModelRow {
                    id: found

                    model: root.library.machines
                    keyRole: "id"
                    key: entry.modelData.kind === "machine" ? entry.modelData.id : ""
                }

                SectionLabel {
                    visible: entry.startsSection
                    leftPadding: 10
                    topPadding: entry.index === 0 ? 6 : 10
                    bottomPadding: 4
                    text: entry.modelData.section
                }

                ListItem {
                    id: machineRow

                    width: parent.width
                    implicitHeight: 48
                    visible: entry.modelData.kind === "machine"
                    selected: entry.current
                    text: found.values.name ?? ""
                    onClicked: {
                        list.currentIndex = entry.index
                        root.runCurrent()
                    }

                    contentItem: RowLayout {
                        spacing: 10

                        ScreenRowContent {
                            Layout.fillWidth: true
                            spacing: 10
                            picture: found.values.picture ?? ""
                            pictureSize: Qt.size(40, 30)
                            name: found.values.name ?? ""
                            nameSize: Theme.textSize
                            spec: found.values.spec ?? ""
                            dim: entry.current ? Theme.fg2 : Theme.fg3
                        }

                        Row {
                            visible: entry.current
                            spacing: 6

                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: root.commands.start.text(found.values)
                                font.pixelSize: Theme.smallSize
                                color: Theme.fg2
                            }

                            KeyHint {
                                anchors.verticalCenter: parent.verticalCenter
                                text: root.commands.start.hint
                            }
                        }
                    }
                }

                ListItem {
                    width: parent.width
                    visible: entry.modelData.kind !== "machine"
                    selected: entry.current
                    iconName: entry.modelData.kind === "command" ? entry.modelData.command.iconName : (entry.modelData.entry?.iconName ?? "")
                    text: entry.modelData.kind === "command" ? entry.modelData.command.text(entry.modelData.subject) : (entry.modelData.entry?.text ?? "")
                    hint: entry.modelData.kind === "command" ? entry.modelData.command.hint : (entry.modelData.entry?.hint ?? "")
                    onClicked: {
                        list.currentIndex = entry.index
                        root.runCurrent()
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.preferredHeight: 48
            visible: list.count === 0
            leftPadding: 18
            text: qsTr("Nothing matches \"%1\"").arg(field.text.trim())
            color: Theme.fg3
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }

        KeyHints {
            id: footer

            Layout.leftMargin: 14
            Layout.topMargin: 8
            Layout.bottomMargin: 8
            hints: [
                { key: ["↑", "↓"], text: qsTr("Move") },
                { key: "Enter", text: qsTr("Run") },
                { key: root.commands.showInLibrary.hint, text: root.commands.showInLibrary.text() },
                { key: "Esc", text: qsTr("Close") },
            ]
        }
    }
}
