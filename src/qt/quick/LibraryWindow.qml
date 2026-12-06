// The library: every machine in a list, the picked one in full beside it.
// With no machines yet, ready-made ones to start with.
import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Beigebox.Ui

Window {
    id: window

    required property Library library
    required property RomSet romSet
    property string productName: ""
    property alias selectedId: list.selectedId
    readonly property bool firstRun: everyMachine.count === 0

    width: 1280
    height: 800
    minimumWidth: 900
    minimumHeight: 560
    visible: true
    color: Theme.bg
    title: productName

    // Opens on the machine picked last time, and keeps the one picked now.
    // Without a ROM set no machine can run, so getting it starts at once.
    Component.onCompleted: {
        list.select(window.library.lastSelectedId)
        if (window.romSet.state === RomSet.Missing)
            window.romSet.get()
    }
    onClosing: window.library.lastSelectedId = window.selectedId

    // A machine made to start right away, and one waiting for the ROM set
    property bool startNextAdded: false
    property string startWhenReady: ""

    function createAndStart(setupId) {
        window.startNextAdded = true
        window.library.createFrom(setupId, false)
    }

    Connections {
        target: window.library

        function onAdded(id) {
            list.select(id)
            if (!window.startNextAdded)
                return
            window.startNextAdded = false
            if (window.romSet.state === RomSet.Ready)
                window.library.start(id)
            else
                window.startWhenReady = id
        }

        function onFailed(message) {
            window.startNextAdded = false
            failure.title = message
            failure.open()
        }
    }

    Connections {
        target: window.romSet

        function onStateChanged() {
            if (window.romSet.state !== RomSet.Ready || window.startWhenReady === "")
                return
            window.library.start(window.startWhenReady)
            window.startWhenReady = ""
        }
    }

    SortFilterModel {
        id: everyMachine

        sourceModel: window.library.machines
    }

    // The picked machine, for the menus and keys
    ModelRow {
        id: selected

        model: window.library.machines
        keyRole: "id"
        key: window.selectedId
    }

    readonly property var picked: selected.values
    readonly property bool hasSelection: selected.row >= 0
    readonly property bool selectionIsOff: hasSelection && picked.status === Library.Off

    function askToRemove(id) {
        removeDialog.machineId = id
        removeDialog.open()
    }

    // The keys the hints show, the same on every platform: a platform's
    // standard keys can hold more, such as Ctrl+D for Delete on X11
    Shortcut {
        sequences: ["Return", "Enter"]
        enabled: window.hasSelection
        onActivated: window.library.start(window.selectedId)
    }

    Shortcut {
        sequence: "Ctrl+E"
        enabled: window.hasSelection
        onActivated: window.library.editHardware(window.selectedId)
    }

    Shortcut {
        sequence: "Ctrl+D"
        enabled: window.hasSelection
        onActivated: window.library.duplicate(window.selectedId)
    }

    Shortcut {
        sequence: "Delete"
        enabled: window.selectionIsOff
        onActivated: window.askToRemove(window.selectedId)
    }

    Shortcut {
        sequence: "Ctrl+N"
        onActivated: window.library.newMachine()
    }

    Shortcut {
        sequence: "Ctrl+Q"
        onActivated: window.close()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        TopBar {
            Layout.fillWidth: true
            productName: window.productName
            onNewMachineRequested: window.library.newMachine()

            MenuBarButton {
                text: qsTr("File")
                menu: Menu {
                    MenuItem {
                        text: qsTr("New machine…")
                        hint: "Ctrl N"
                        onTriggered: window.library.newMachine()
                    }

                    MenuItem {
                        text: qsTr("Bring in machines…")
                        onTriggered: window.library.importMachines()
                    }

                    MenuSeparator {}

                    MenuItem {
                        text: qsTr("Quit")
                        hint: "Ctrl Q"
                        onTriggered: window.close()
                    }
                }
            }

            MenuBarButton {
                text: qsTr("Machine")
                enabled: window.hasSelection
                menu: MachineMenu {
                    library: window.library
                    machine: window.picked
                    onRemoveRequested: id => window.askToRemove(id)
                }
            }
        }

        FirstRun {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: window.firstRun
            library: window.library
            romSet: window.romSet
            onCreateAndStart: setupId => window.createAndStart(setupId)
        }

        RomSetBanner {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 12
            visible: !window.firstRun && window.romSet.state !== RomSet.Ready
            romSet: window.romSet
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !window.firstRun
            spacing: 0

            MachineList {
                id: list

                Layout.fillHeight: true
                Layout.preferredWidth: 408
                library: window.library
                onOpened: id => window.library.start(id)
            }

            MachineDetail {
                Layout.fillWidth: true
                Layout.fillHeight: true
                library: window.library
                machineId: window.selectedId
                onRemoveRequested: id => window.askToRemove(id)
            }
        }

        FootBar {
            Layout.fillWidth: true
            visible: !window.firstRun
            hints: [
                { key: "Enter", text: qsTr("Start") },
                { key: "Ctrl E", text: qsTr("Hardware") },
                { key: "Ctrl D", text: qsTr("Duplicate") },
                { key: "Del", text: qsTr("Remove") },
            ]

            // The first machine that has a problem
            SortFilterModel {
                id: troubled

                sourceModel: window.library.machines
                filterRoleName: "problem"
                filterValue: ""
                invertFilter: true
            }

            Status {
                visible: troubled.count > 0
                kind: "bad"
                iconName: "alert"
                text: troubled.count > 0 ? troubled.get(0, "notice") : ""
            }
        }
    }

    Dialog {
        id: failure

        buttons: Button {
            kind: "primary"
            text: qsTr("OK")
            onClicked: failure.close()
        }
    }

    Dialog {
        id: removeDialog

        property string machineId: ""
        readonly property var machine: doomed.values

        ModelRow {
            id: doomed

            model: window.library.machines
            keyRole: "id"
            key: removeDialog.machineId
        }

        title: qsTr("Remove %1?").arg(removeDialog.machine.name || "")
        text: window.library.removesToTrash ? qsTr("Its folder, with its disks and screenshots, goes to the trash.")
                                            : qsTr("Its folder, with its disks and screenshots, is deleted. This cannot be undone.")

        buttons: [
            Button {
                kind: "quiet"
                text: qsTr("Cancel")
                onClicked: removeDialog.close()
            },
            Button {
                kind: "primary"
                text: qsTr("Remove")
                onClicked: {
                    removeDialog.close()
                    window.library.remove(removeDialog.machineId)
                }
            }
        ]
    }
}
