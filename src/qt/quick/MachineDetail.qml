// One machine in full: its state, what is wrong with it, its newest screen,
// its notes, its folder, its parts and its drives, with the actions on it.
// LibraryWindow shows it beside MachineList.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui
import "MachineStates.js" as MachineStates

Flickable {
    id: root

    required property Library library
    required property LibraryCommands commands
    property string machineId: ""

    readonly property var machine: row.values

    contentWidth: width
    contentHeight: page.implicitHeight + 48
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    ModelRow {
        id: row

        model: root.library.machines
        keyRole: "id"
        key: root.machineId
    }

    // A section's heading, with an optional action at its end
    component SectionHeader: RowLayout {
        property alias title: heading.text
        default property alias trailing: end.data

        Layout.fillWidth: true
        Layout.leftMargin: 8
        Layout.rightMargin: 8
        spacing: 8

        SectionLabel {
            id: heading

            Layout.fillWidth: true
        }

        Row {
            id: end

            spacing: 6
        }
    }

    ColumnLayout {
        id: page

        x: 28
        y: 24
        width: root.width - 56
        visible: row.row >= 0
        spacing: 20

        RowLayout {
            Layout.fillWidth: true
            spacing: 16

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4

                Label {
                    Layout.fillWidth: true
                    text: root.machine.name || ""
                    font.pixelSize: Theme.headingSize
                    font.weight: Theme.weightSemiBold
                    lineHeight: 28
                    lineHeightMode: Text.FixedHeight
                }

                RowLayout {
                    spacing: 10

                    Label {
                        text: MachineStates.words(root.machine.status) || qsTr("Off")
                        color: Theme.fg2
                    }

                    Label {
                        text: Format.known(root.machine.lastUsed) ? qsTr("Last used %1").arg(Format.ago(root.machine.lastUsed, true))
                                                                 : qsTr("Not used yet")
                        color: Theme.fg3
                    }
                }
            }

            RowLayout {
                Layout.alignment: Qt.AlignTop
                spacing: 6

                CommandButton {
                    command: root.commands.duplicate
                    machine: root.machine
                    kind: "quiet"
                    text: ""
                }

                CommandButton {
                    command: root.commands.openFolder
                    machine: root.machine
                    kind: "quiet"
                    text: ""
                }

                Button {
                    id: more

                    kind: "quiet"
                    iconName: "more"
                    Accessible.name: qsTr("More actions")
                    onClicked: menu.popup(more, 0, more.height)

                    MachineMenu {
                        id: menu

                        commands: root.commands
                        machine: root.machine
                    }
                }

                CommandButton {
                    Layout.leftMargin: 6
                    command: root.commands.start
                    machine: root.machine
                    kind: "primary"
                    size: "large"
                    hint: command.hint
                }
            }
        }

        CheckList {
            Layout.fillWidth: true
            checks: root.machine.checks || []
        }

        GridLayout {
            Layout.fillWidth: true
            // Side by side while both columns get their 320 px
            columns: width >= 672 ? 2 : 1
            columnSpacing: 32
            rowSpacing: 24

            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.fillWidth: true
                Layout.maximumWidth: 420
                Layout.preferredWidth: 420
                spacing: 8

                ScreenPicture {
                    Layout.fillWidth: true
                    Layout.preferredHeight: width * 3 / 4
                    source: root.machine.screenshot || ""
                    radius: Theme.radiusControl
                    edgeColor: Theme.screenEdge

                    Accessible.role: Accessible.Graphic
                    Accessible.name: qsTr("Newest screenshot of %1").arg(root.machine.name || "")
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    Label {
                        Layout.fillWidth: true
                        text: root.machine.screenshots > 0 ? qsTr("Newest screenshot, %1").arg(Format.moment(root.machine.screenshotTime))
                                                           : qsTr("No screenshots yet")
                        font.pixelSize: Theme.smallSize
                        color: Theme.fg3
                    }

                    LinkButton {
                        visible: root.machine.screenshots > 0
                        text: qsTr("%n screenshot(s)", "", root.machine.screenshots || 0)
                        font.pixelSize: Theme.smallSize
                        onClicked: root.commands.openScreenshots.run(root.machine)
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 12
                    visible: (root.machine.notes || "") !== ""
                    spacing: 6

                    SectionLabel {
                        text: qsTr("Notes")
                    }

                    Label {
                        Layout.fillWidth: true
                        text: root.machine.notes || ""
                        color: Theme.fg2
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }

                // Where its files are
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 12
                    visible: (root.machine.folder || "") !== ""
                    spacing: 6

                    // In line with Notes above
                    SectionHeader {
                        Layout.leftMargin: 0
                        Layout.rightMargin: 0
                        title: qsTr("Folder")

                        LinkButton {
                            text: root.commands.openFolder.text(root.machine)
                            font.pixelSize: Theme.smallSize
                            onClicked: root.commands.openFolder.run(root.machine)
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: root.machine.folder || ""
                        font.pixelSize: Theme.smallSize
                        color: Theme.fg2
                        wrapMode: Text.WrapAnywhere
                        elide: Text.ElideNone
                    }
                }
            }

            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.fillWidth: true
                Layout.minimumWidth: 320
                spacing: 20

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4

                    SectionHeader {
                        title: qsTr("Hardware")

                        LinkButton {
                            text: qsTr("Edit all")
                            font.pixelSize: Theme.smallSize
                            // Not while its window has a dialog open
                            enabled: root.commands.editHardware.can(root.machine)
                            onClicked: root.commands.editHardware.run(root.machine)
                        }

                        KeyHint {
                            text: root.commands.editHardware.hint
                        }
                    }

                    Column {
                        id: hardwareRows

                        Layout.fillWidth: true
                        spacing: 4

                        Repeater {
                            model: root.machine.hardware || []

                            delegate: KeyValueRow {
                                required property var modelData

                                width: hardwareRows.width
                                name: modelData.name
                                value: modelData.value
                                detail: modelData.detail || ""
                                enabled: root.commands.editHardware.can(root.machine)
                                onClicked: root.commands.editHardware.run(root.machine)
                            }
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: (root.machine.drives || []).length > 0
                    spacing: 4

                    SectionHeader {
                        title: qsTr("Drives")
                    }

                    Column {
                        id: driveRows

                        Layout.fillWidth: true
                        spacing: 4

                        Repeater {
                            model: root.machine.drives || []

                            delegate: DriveRow {
                                required property var modelData

                                width: driveRows.width
                                kind: modelData.kind
                                name: modelData.name
                                image: modelData.image
                                detail: modelData.detail || ""
                            }
                        }
                    }
                }
            }
        }
    }
}
