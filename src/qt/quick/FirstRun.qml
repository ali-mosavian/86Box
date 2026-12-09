// The library with no machines yet: the ROM set while it comes, and ready-made
// machines to start with. LibraryWindow shows it in place of the list.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Flickable {
    id: root

    required property Library library
    required property RomSet romSet
    // The setup picked: the one suggested until the user picks another
    property string setupId: suggested.count > 0 ? suggested.get(0, "id") : ""

    // Makes a machine as a plan of Library.create says, from the picked
    // setup with the install disc given, and starts it
    signal createAndStart(var plan)
    // The user asked to bring in machines; the window asks for the folder
    signal importRequested()

    contentWidth: width
    contentHeight: page.implicitHeight + 72
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    SortFilterModel {
        id: suggested

        sourceModel: root.library.setups
        filterRoleName: "suggested"
        filterValue: true
    }

    ModelRow {
        id: picked

        model: root.library.setups
        keyRole: "id"
        key: root.setupId
    }

    readonly property var setup: picked.values

    ColumnLayout {
        id: page

        x: Math.round((root.width - width) / 2)
        y: 40
        width: Math.min(860, root.width - 48)
        spacing: 24

        RomSetBanner {
            Layout.fillWidth: true
            visible: root.romSet.state !== RomSet.Ready
            romSet: root.romSet
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.topMargin: 8
            spacing: 4

            Label {
                text: qsTr("Pick a computer to start with")
                font.pixelSize: Theme.displaySize
                font.weight: Theme.weightSemiBold
                lineHeight: 32
                lineHeightMode: Text.FixedHeight
                Accessible.role: Accessible.Heading
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Each one is a complete, tested setup. You can change any part later.")
                font.pixelSize: Theme.largeSize
                color: Theme.fg2
            }
        }

        Grid {
            id: setups

            Layout.fillWidth: true
            // Two cards a line while each gets 320 px
            columns: width >= 2 * 320 + columnSpacing ? 2 : 1
            columnSpacing: 10
            rowSpacing: 10

            Repeater {
                model: root.library.setups

                SetupCard {
                    required property string id

                    width: (setups.width - setups.columnSpacing * (setups.columns - 1)) / setups.columns
                    selected: id === root.setupId
                    onClicked: root.setupId = id
                    onDoubleClicked: root.createAndStart(disc.planWith({ "setup": id }))
                }
            }
        }

        InstallDiscRow {
            id: disc

            Layout.fillWidth: true
            title: qsTr("Install disc")
            note: qsTr("Optional. You can insert one later.")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 16

            Label {
                Layout.fillWidth: true
                text: [root.setup.note || "",
                       disc.given ? qsTr("The machine starts from %1.").arg(disc.fileName) : qsTr("Give it under Install disc and the machine starts from it."),
                       root.romSet.state !== RomSet.Ready ? qsTr("The machine starts as soon as the ROM set is ready.") : ""].join(" ").trim()
                color: Theme.fg2
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Button {
                size: "large"
                enabled: root.setupId !== ""
                text: Phrases.changeHardware()
                onClicked: root.library.create(disc.planWith({ setup: root.setupId }), true)
            }

            Button {
                kind: "primary"
                size: "large"
                enabled: root.setupId !== ""
                iconName: "play"
                text: qsTr("Create and start")
                onClicked: root.createAndStart(disc.planWith({ "setup": root.setupId }))
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.line
        }

        Flow {
            Layout.fillWidth: true
            Layout.topMargin: -8
            spacing: 24

            LinkButton {
                text: qsTr("Bring in machines from 86Box or a folder…")
                onClicked: root.importRequested()
            }

            LinkButton {
                text: qsTr("Start with an empty machine")
                onClicked: root.library.create({}, true)
            }
        }
    }
}
