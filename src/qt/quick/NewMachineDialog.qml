// Makes a new machine: from a ready-made setup, as a copy of a machine, from a
// folder of machines, empty, or from the text of an 86box.cfg. In a list, Up and Down pick and Enter makes
// the machine; Escape closes. LibraryWindow opens it for a new machine, from
// TopBar, the palette or Ctrl N; it makes machines through Library.create.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

Popover {
    id: root

    required property Library library
    // The app's name, as the user knows it
    property string productName: ""

    // The user asked to make a machine as a plan says, Library.create's
    // plan, and to start it once it is there
    signal createAndStart(var plan)
    // The user asked to bring in machines; the window asks for the folder
    signal importRequested()

    // The machine the window has picked, by id, which a copy starts from
    property string pickedId: ""

    // Opens on what a plan starts from: a setup, or a machine to copy; else
    // on the suggested setup, and the picked machine to copy
    function openOn(plan) {
        setupPicks.pick(plan.setup || setups.get(Math.max(setups.indexOf("suggested", true), 0), "id"))
        machinePicks.pick(plan.machine || pickedId)
        switcher.currentIndex = ways.indexOf(plan.machine ? copying : readyMade)
        nameTyped = false
        nameField.text = suggestedName
        disc.image = ""
        settingsPage.clear()
        open()
    }

    // The ways to start. A way with picks makes a machine from the picked
    // row, which its plan names by planKey. named says whether it asks for a
    // name, customise whether its hardware can open first, disc whether it
    // takes an install disc; primary is its main action.
    readonly property var readyMade: ({
        text: qsTr("Ready-made"),
        picks: setupPicks,
        planKey: "setup",
        named: true,
        customise: true,
        disc: true,
        primary: { text: qsTr("Create and start"), iconName: "play", run: () => root.createAndStart(root.plan) }
    })
    readonly property var copying: ({
        text: qsTr("Copy a machine"),
        picks: machinePicks,
        planKey: "machine",
        named: true,
        customise: true,
        primary: { text: qsTr("Copy and start"), iconName: "play", run: () => root.createAndStart(root.plan) }
    })
    readonly property var bringingIn: ({
        text: qsTr("Bring in a folder"),
        picks: null,
        explanation: qsTr("Pick a folder that holds machines made with 86Box or %1. Every machine in it, and in the folders inside it, joins the library. Their files stay where they are.").arg(root.productName),
        named: false,
        customise: false,
        primary: { text: qsTr("Choose a folder…"), iconName: "folder", run: () => root.importRequested() }
    })
    readonly property var empty: ({
        text: qsTr("Empty"),
        picks: null,
        named: true,
        explanation: qsTr("It has no parts yet: you pick each one next, and it is made when you save them."),
        customise: false,
        primary: { text: Phrases.changeHardware(), iconName: "sliders", run: () => root.library.create(root.plan, true) }
    })
    // The text of an 86box.cfg, pasted or from a file, which settings says
    readonly property var fromText: ({
        text: qsTr("From settings text"),
        picks: null,
        settings: true,
        named: true,
        customise: true,
        disc: true,
        primary: { text: qsTr("Create and start"), iconName: "play", run: () => root.createAndStart(root.plan) }
    })
    // In the order the switch shows them
    readonly property var ways: [readyMade, copying, bringingIn, empty, fromText]
    readonly property var way: ways[switcher.currentIndex]

    // What the machine starts from, and what the dialog makes now, as
    // Library.create takes them
    readonly property var start: way.picks ? { [way.planKey]: way.picks.chosenId } : way.settings ? { "settings": settingsPage.text } : {}
    readonly property var plan: {
        const plan = Object.assign({ name: nameField.text }, start)
        return way.disc ? disc.planWith(plan) : plan
    }

    // The name follows what the machine starts from until the user types one
    property bool nameTyped: false
    readonly property string suggestedName: library.defaultName(start)
    onSuggestedNameChanged: {
        if (!nameTyped)
            nameField.text = suggestedName
    }

    // Whether there is what the machine starts from
    readonly property bool ready: way.settings ? settingsPage.understood : (!way.picks || way.picks.chosenId !== "")
    // What the machine gets, as a setup's row has it: the picked row's, or
    // what the settings text gives
    readonly property var described: way.settings ? settingsPage.settings : chosen.values
    readonly property bool describes: way.picks !== null || (way.settings === true && settingsPage.understood)

    // Does an action that makes the machine, then closes
    function run(action) {
        if (!ready)
            return
        action()
        close()
    }

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(880, parent.width - 32)
    height: Math.min(640, parent.height - 32)
    padding: 1
    modal: true
    closePolicy: T.Popup.CloseOnEscape

    background: PopoverFrame {
        color: Theme.panel
    }

    // The keys go where the way starts: its list, the settings text, or
    // the name
    function focusWay() {
        if (root.way.settings)
            settingsPage.focusText()
        else
            (root.way.picks || nameField).forceActiveFocus()
    }

    onAboutToShow: focusWay()

    SortFilterModel {
        id: setups

        sourceModel: root.library.setups
    }

    SortFilterModel {
        id: machines

        sourceModel: root.library.machines
        sortRoleName: "lastUsed"
        descending: true
    }

    // The row the machine starts from, as it is now
    ModelRow {
        id: chosen

        model: root.way.picks ? root.way.picks.model : null
        keyRole: "id"
        key: root.way.picks ? root.way.picks.chosenId : ""
    }

    // A list to pick what the machine starts from
    component Picks: ListView {
        readonly property string chosenId: currentIndex >= 0 && currentIndex < count ? model.get(currentIndex, "id") : ""

        // Picks the row of an id, else the first
        function pick(id) {
            currentIndex = Math.max(model.indexOf("id", id), 0)
            positionViewAtIndex(currentIndex, ListView.Contain)
        }

        topMargin: 12
        bottomMargin: 12
        leftMargin: 8
        rightMargin: 8
        spacing: 2
        clip: true
        keyNavigationEnabled: true
        highlightFollowsCurrentItem: false
        boundsBehavior: Flickable.StopAtBounds
    }

    contentItem: ColumnLayout {
        spacing: 0

        Accessible.role: Accessible.Dialog
        Accessible.name: qsTr("New machine")

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 56
            Layout.leftMargin: 20
            Layout.rightMargin: 12
            spacing: 16

            Label {
                text: qsTr("New machine")
                font.pixelSize: Theme.titleSize
                font.weight: Theme.weightSemiBold
            }

            Segmented {
                id: switcher

                model: root.ways.map(way => way.text)
                Accessible.name: qsTr("Start from")
                onActivated: root.focusWay()
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                kind: "quiet"
                iconName: "x"
                Accessible.name: qsTr("Close")
                onClicked: root.close()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Picks {
                id: setupPicks

                Layout.preferredWidth: 400
                Layout.fillHeight: true
                visible: root.way.picks === setupPicks
                model: setups
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Ready-made setups")
                Keys.onReturnPressed: root.run(root.way.primary.run)
                Keys.onEnterPressed: root.run(root.way.primary.run)

                delegate: PictureRow {
                    id: setupRow

                    required property int index
                    required property string id
                    required picture
                    required name
                    required spec
                    required property int year

                    width: ListView.view.width - 16
                    selected: ListView.isCurrentItem
                    onClicked: {
                        setupPicks.forceActiveFocus()
                        setupPicks.currentIndex = index
                    }
                    onDoubleClicked: root.run(root.way.primary.run)

                    trailing: Label {
                        mono: true
                        text: setupRow.year
                        font.pixelSize: Theme.smallSize
                        color: setupRow.dim
                    }
                }
            }

            Picks {
                id: machinePicks

                Layout.preferredWidth: 400
                Layout.fillHeight: true
                visible: root.way.picks === machinePicks
                model: machines
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Machines")
                Keys.onReturnPressed: root.run(root.way.primary.run)
                Keys.onEnterPressed: root.run(root.way.primary.run)

                delegate: MachineRow {
                    required property int index

                    width: ListView.view.width - 16
                    selected: ListView.isCurrentItem
                    onClicked: {
                        machinePicks.forceActiveFocus()
                        machinePicks.currentIndex = index
                    }
                    onDoubleClicked: root.run(root.way.primary.run)
                }
            }

            SettingsTextPage {
                id: settingsPage

                // A layout fills by itself; this one keeps to the lists' width
                Layout.fillWidth: false
                Layout.preferredWidth: 360
                Layout.fillHeight: true
                Layout.margins: 20
                visible: root.way.settings === true
                library: root.library
            }

            Rectangle {
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                visible: root.way.picks !== null || root.way.settings === true
                color: Theme.line
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Theme.bg

                ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 24
                    anchors.rightMargin: 24
                    anchors.topMargin: 20
                    anchors.bottomMargin: 20
                    spacing: 20

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: root.way.named
                        spacing: 6

                        Label {
                            text: qsTr("Name")
                            font.weight: Theme.weightMedium
                        }

                        TextField {
                            id: nameField

                            Layout.fillWidth: true
                            placeholderText: root.suggestedName
                            Accessible.name: qsTr("Name")
                            onTextEdited: root.nameTyped = text !== ""
                            onAccepted: root.run(root.way.primary.run)
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: root.way.explanation || ""
                        color: Theme.fg2
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: root.describes
                        spacing: 8

                        SectionLabel {
                            text: qsTr("What you get")
                        }

                        // The parts down the first column, then the second
                        Grid {
                            id: partsGrid

                            Layout.fillWidth: true
                            flow: Grid.TopToBottom
                            rows: Math.ceil(parts.count / 2)
                            columnSpacing: 16
                            rowSpacing: 8

                            Repeater {
                                id: parts

                                model: root.describes ? (root.described.hardware || []) : []

                                delegate: Column {
                                    id: part

                                    required property var modelData

                                    width: (partsGrid.width - partsGrid.columnSpacing) / 2

                                    Label {
                                        width: part.width
                                        text: part.modelData.name
                                        font.pixelSize: Theme.smallSize
                                        lineHeight: Theme.smallLineHeight
                                        lineHeightMode: Text.FixedHeight
                                        color: Theme.fg3
                                    }

                                    Label {
                                        width: part.width
                                        text: part.modelData.value
                                    }
                                }
                            }
                        }
                    }

                    // The install disc, under its heading
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: root.way.disc === true
                        spacing: 8

                        RowLayout {
                            Layout.fillWidth: true

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Install disc")
                                font.weight: Theme.weightMedium
                            }

                            Label {
                                text: qsTr("Optional. You can insert one later.")
                                font.pixelSize: Theme.smallSize
                                color: Theme.fg3
                            }
                        }

                        InstallDiscRow {
                            id: disc

                            Layout.fillWidth: true
                            implicitHeight: 64
                        }
                    }

                    Item {
                        Layout.fillHeight: true
                    }

                    CheckList {
                        Layout.fillWidth: true
                        visible: root.describes
                        checks: root.describes ? (root.described.checks || []) : []
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 64
            Layout.leftMargin: 20
            Layout.rightMargin: 20
            spacing: 8

            Button {
                visible: root.way.customise
                enabled: root.ready
                text: Phrases.changeHardware()
                onClicked: root.run(() => root.library.create(root.plan, true))
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                kind: "quiet"
                text: qsTr("Cancel")
                onClicked: root.close()
            }

            Button {
                kind: "primary"
                size: "large"
                enabled: root.ready
                iconName: root.way.primary.iconName
                text: root.way.primary.text
                onClicked: root.run(root.way.primary.run)
            }
        }
    }

    // An 86box.cfg dropped on the sheet loads it, on From settings text
    DropArea {
        parent: root.contentItem.parent
        anchors.fill: parent
        enabled: root.way.settings === true
        keys: ["text/uri-list"]
        onDropped: drop => {
            if (drop.urls.length === 0)
                return
            settingsPage.load(drop.urls[0])
            drop.accept()
        }
    }
}
