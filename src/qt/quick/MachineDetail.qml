// One machine in full: its state, what is wrong with it, its newest screen,
// its notes, its parts and its drives, with the actions on it.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Flickable {
    id: root

    required property Library library
    property string machineId: ""

    // The user asked to remove it; the window asks to be sure
    signal removeRequested(string id)

    readonly property var machine: row.values
    readonly property bool off: machine.status === Library.Off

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
                        text: root.machine.status === Library.Running ? qsTr("Running")
                            : root.machine.status === Library.Paused ? qsTr("Paused") : qsTr("Off")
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

                Button {
                    kind: "quiet"
                    iconName: "copy"
                    Accessible.name: qsTr("Duplicate")
                    onClicked: root.library.duplicate(root.machineId)
                }

                Button {
                    kind: "quiet"
                    iconName: "folder"
                    Accessible.name: qsTr("Open its folder")
                    onClicked: root.library.openFolder(root.machineId)
                }

                Button {
                    id: more

                    kind: "quiet"
                    iconName: "more"
                    Accessible.name: qsTr("More actions")
                    onClicked: menu.popup(more, 0, more.height)

                    MachineMenu {
                        id: menu

                        library: root.library
                        machine: root.machine
                        onRemoveRequested: id => root.removeRequested(id)
                    }
                }

                Button {
                    Layout.leftMargin: 6
                    kind: "primary"
                    size: "large"
                    iconName: "play"
                    text: root.off ? qsTr("Start") : qsTr("Show window")
                    hint: "Enter"
                    onClicked: root.library.start(root.machineId)
                }
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: 20

            Repeater {
                model: root.machine.checks || []

                delegate: Row {
                    required property var modelData

                    spacing: 6

                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: parent.modelData.ok ? "check" : "alert"
                        color: parent.modelData.ok ? Theme.ok : Theme.bad
                    }

                    Label {
                        text: parent.modelData.text
                        color: parent.modelData.ok ? Theme.fg2 : Theme.bad
                    }
                }
            }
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
                        onClicked: root.library.openScreenshots(root.machineId)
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
                            onClicked: root.library.editHardware(root.machineId)
                        }

                        KeyHint {
                            text: "Ctrl E"
                        }
                    }

                    Repeater {
                        model: root.machine.hardware || []

                        delegate: KeyValueRow {
                            required property var modelData

                            Layout.fillWidth: true
                            name: modelData.name
                            value: modelData.value
                            detail: modelData.detail || ""
                            onClicked: root.library.editHardware(root.machineId)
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

                    Repeater {
                        model: root.machine.drives || []

                        delegate: DriveRow {
                            required property var modelData

                            Layout.fillWidth: true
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
