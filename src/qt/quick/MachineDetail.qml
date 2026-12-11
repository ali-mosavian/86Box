// One machine in full: its state, what is wrong with it, its picture and
// screenshots, its notes, its folder, its parts and its drives, with the
// actions on it.
// LibraryWindow shows it beside MachineList. In a large window it keeps to
// a block of at most 1200 px, centred, its picture growing to 560 and its
// rows to 600; in a small one its margins and then its picture give way.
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
    // The least room it needs with the picture beside the parts, with the
    // picture above them, and the most it uses, for the list beside it
    readonly property real leastRoom: blockMeasure.leastRoom
    readonly property real leastStackedRoom: 480
    readonly property real mostRoom: blockMeasure.mostRoom
    readonly property Measure measure: blockMeasure
    // The picture takes the share of the two columns' room the drawn board
    // gives it, 420 of 784 px, from 200 to 560, and leaves the parts theirs
    readonly property real pictureWidth: Math.round(Math.max(leastPicture, Math.min(560, (blockMeasure.width - columnGap) * 420 / 784,
                                                                                    blockMeasure.width - columnGap - leastParts)))
    readonly property real leastPicture: 200
    readonly property real leastParts: 300
    readonly property real columnGap: 32
    // The parts' rows, so a value stays near its arrow
    readonly property real widestRow: 600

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

    Measure {
        id: blockMeasure

        room: root.width
        margin: 28
        leastMargin: 16
        narrowest: root.leastPicture + root.columnGap + root.leastParts
        widest: 1200
    }

    ColumnLayout {
        id: page

        objectName: "detailBlock"
        x: blockMeasure.x
        y: 24
        width: blockMeasure.width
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
                // Duplicate says its name with room to spare, and leaves
                // for More actions without room. The folder opens from its
                // link by the path, and from the menu.
                readonly property bool named: page.width >= 960
                readonly property bool roomy: page.width >= 600

                Layout.alignment: Qt.AlignTop
                spacing: 6

                // Filled while it is a favourite
                CommandButton {
                    objectName: "favouriteStar"
                    command: root.commands.favourite
                    machine: root.machine
                    kind: "quiet"
                    text: ""
                    iconFilled: root.machine.favourite === true
                    iconColor: iconFilled ? Theme.warn : foreground
                }

                CommandButton {
                    visible: parent.roomy
                    command: root.commands.duplicate
                    machine: root.machine
                    kind: "quiet"
                    text: parent.named ? command.text(machine) : ""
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
            // Side by side while both columns get their least width
            columns: width >= blockMeasure.narrowest ? 2 : 1
            columnSpacing: root.columnGap
            rowSpacing: 24

            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.fillWidth: true
                Layout.minimumWidth: root.pictureWidth
                Layout.maximumWidth: root.pictureWidth
                Layout.preferredWidth: root.pictureWidth
                spacing: 8

                DetailPicture {
                    Layout.fillWidth: true
                    library: root.library
                    commands: root.commands
                    machine: root.machine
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
                Layout.minimumWidth: root.leastParts
                Layout.maximumWidth: root.widestRow
                spacing: 20

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4

                    SectionHeader {
                        title: qsTr("Hardware")

                        LinkButton {
                            text: root.commands.editHardware.text(root.machine)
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
                                onClicked: root.commands.editPart(root.machine, modelData.part)
                            }
                        }
                    }
                }

                // An image file dropped here goes to the Library: a hard
                // disk image is added through Hardware, any other goes in
                // its drive
                Item {
                    Layout.fillWidth: true
                    implicitHeight: drivesSection.implicitHeight
                    visible: (root.machine.drives || []).length > 0

                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: -6
                        visible: drivesDrop.containsDrag
                        radius: Theme.radius
                        color: Theme.sel
                        border.width: 1
                        border.color: Theme.accent
                    }

                    ColumnLayout {
                        id: drivesSection

                        width: parent.width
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
                                    insertText: root.commands.insertImage.text(root.machine)
                                    canInsert: root.commands.insertImage.can(root.machine)
                                    onInsertRequested: root.commands.insertImageIn(root.machine, modelData.id)
                                }
                            }
                        }
                    }

                    DropArea {
                        id: drivesDrop

                        objectName: "drivesDrop"
                        anchors.fill: parent
                        onEntered: drag => drag.accepted = drag.hasUrls && !root.commands.waits(root.machine)
                        onDropped: drop => {
                            if (drop.hasUrls)
                                root.commands.dropImage(root.machine, drop.urls[0])
                        }
                    }
                }
            }
        }
    }
}
