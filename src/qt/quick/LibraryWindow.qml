// The Library, the Qt Quick UI's main window, which qt_quick.cpp opens: every
// machine in a list or a table, the picked one in full beside it, with the
// bars and dialogs around them. With no machines yet, FirstRun's ready-made
// ones to start with. Preferences show in its place.
import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Beigebox.Ui
import "MachineStates.js" as MachineStates

Window {
    id: window

    required property Library library
    required property RomSet romSet
    // The app's preferences; none leaves out the way to them
    property AppPreferences preferences: null
    // What About shows, and the check for updates; none leaves them out
    property AboutInfo about: null
    property Updates updates: null
    property string productName: ""
    property alias selectedId: list.selectedId
    readonly property bool firstRun: everyMachine.count === 0
    // "list", with the picked machine's details, or "table"; and whether
    // both show only the running machines
    property string view: "list"
    // The machines shown, as MachineFilter has it
    property int shownState: MachineStates.all
    // Preferences show in place of the machines
    property bool showingPreferences: false
    // The menus are in the system's menu bar, as in every Mac app, and the
    // window's bar leaves them out
    property bool systemMenuBar: Qt.platform.os === "osx"
    // The list's width beside the detail as its edge was dragged, or 0 for
    // its own: 408 px, and up to 72 more of the room the details leave over
    // in a large window, so its rows aren't cut. Its own gives way, down to
    // 336, to keep the details' picture beside their parts; a dragged one
    // may put the picture above them.
    property int listWidth: 0
    readonly property int ownListWidth: detail.measure.besideWidth(408, 72, width)
    readonly property int shownListWidth: listWidth > 0 ? draggedListWidth(listWidth)
                                                        : Math.max(336, Math.min(ownListWidth, width - detail.leastRoom))

    function draggedListWidth(wanted) {
        return Math.max(336, Math.min(wanted, width - detail.leastStackedRoom))
    }
    // Where the window is and how big while it is a plain window, which
    // closing keeps
    property rect normalPlace: Qt.rect(x, y, width, height)

    function keepNormalPlace() {
        if (window.visibility === Window.Windowed)
            window.normalPlace = Qt.rect(window.x, window.y, window.width, window.height)
    }

    onXChanged: keepNormalPlace()
    onYChanged: keepNormalPlace()
    onWidthChanged: keepNormalPlace()
    onHeightChanged: keepNormalPlace()

    // Shows Preferences, at a section when one is given by id
    function showPreferences(section) {
        if (!window.preferences)
            return
        window.showingPreferences = true
        if (section)
            preferencesPage.item.show(section)
    }

    // Shows every shortcut over the window; closing goes back to it
    function showShortcuts() {
        if (window.preferences)
            shortcutsDialog.item.open()
    }

    function hidePreferences() {
        window.showingPreferences = false
        ;(window.view === "table" ? table : list).forceActiveFocus()
    }

    onViewChanged: (view === "table" ? table : list).forceActiveFocus()

    width: 1280
    height: 800
    minimumWidth: 900
    minimumHeight: 560
    visible: true
    color: Theme.bg
    title: productName

    // Opens where it was kept, on the machine picked last time, and keeps
    // the one picked now. Without a ROM set no machine can run, so getting
    // it starts at once.
    Component.onCompleted: {
        const kept = window.library.keptWindow()
        if (kept.place && WindowPlace.reachable(kept.place)) {
            window.x = kept.place.x
            window.y = kept.place.y
            window.width = kept.place.width
            window.height = kept.place.height
        }
        if (kept.listWidth > 0)
            window.listWidth = kept.listWidth
        if (kept.maximized)
            window.showMaximized()
        list.select(window.library.lastSelectedId)
        if (window.romSet.state === RomSet.Missing)
            window.romSet.get()
    }
    // Quitting while machines run asks first, when the setting says so
    property bool quitAnswered: false
    onClosing: close => {
        if (window.library.asksBeforeQuitting && machinesOn.count > 0 && !window.quitAnswered) {
            close.accepted = false
            quitDialog.open()
            return
        }
        window.quitAnswered = false
        window.library.lastSelectedId = window.selectedId
        window.library.keepWindow(window.normalPlace, window.visibility === Window.Maximized, window.listWidth)
    }

    // A machine made to start right away, and one waiting for the ROM set
    property bool startNextAdded: false
    property string startWhenReady: ""

    // Makes a machine as a plan of Library.create says, and starts it
    function createAndStart(plan) {
        window.startNextAdded = true
        window.library.create(plan, false)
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

        function onWindowRequested() {
            back.bringBack()
        }
    }

    BringBack {
        id: back
        window: window
    }

    Loader {
        active: window.systemMenuBar

        sourceComponent: LibraryMenuBar {
            owner: window
            fileEntries: window.fileEntries
            machineEntries: window.machineEntries
            viewEntries: window.viewEntries
            toolsEntries: [
                { "text": qsTr("Commands…"), "hint": "Ctrl K", "shortcut": "Ctrl+K", "enabled": !window.firstRun && !window.showingPreferences,
                  "run": () => palette.open() }
            ].concat(window.toolsEntries)
            helpEntries: window.helpEntries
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

    // The machines that are not off, whose processes run
    SortFilterModel {
        id: machinesOn

        sourceModel: window.library.machines
        filterRoleName: "status"
        filterValue: Library.Off
        invertFilter: true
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

    // Asks before doing what loses something to a machine, by id: a title
    // with %1 for its name, a text, the button that does it and what it does
    function ask(id, title, text, doText, doIt) {
        askDialog.machineId = id
        askDialog.titleText = title
        askDialog.text = text
        askDialog.doText = doText
        askDialog.doIt = doIt
        askDialog.open()
    }

    // Asks before removing a machine, or several, by id
    function askToRemove(ids) {
        removeDialog.machineIds = [].concat(ids)
        removeDialog.open()
    }

    // The window's menus as entries (MenuEntries.js), which its bar and, on
    // macOS, the system's menu bar draw
    readonly property var fileEntries: commands.libraryEntries().concat([
        { "kind": "separator" },
        { "text": qsTr("Quit"), "hint": "Ctrl Q", "shortcut": "Ctrl+Q", "run": () => window.close() }
    ])
    readonly property var toolsEntries: !window.preferences ? [] : [
        { "text": qsTr("Preferences…"), "iconName": "sliders", "hint": "Ctrl ,", "shortcut": "Ctrl+,", "run": () => window.showPreferences() }
    ]
    // Every shortcut, with the preferences' keys; documentation only once
    // the build names Beigebox's own
    readonly property var helpEntries: [].concat(!window.preferences ? [] : [
        { "text": Phrases.keyboardShortcuts(), "iconName": "keyboard", "run": () => window.showShortcuts() },
        { "kind": "separator" }
    ]).concat(!window.about ? [] : (window.about.documentationUrl === "" ? [] : [
        { "text": qsTr("Documentation"), "run": () => Qt.openUrlExternally(window.about.documentationUrl) }
    ]).concat(!window.updates ? [] : [
        { "text": qsTr("Check for updates…"), "iconName": "download", "run": () => aboutDialogs.item.checkForUpdates() }
    ]).concat([
        { "kind": "separator" },
        { "text": qsTr("About %1").arg(window.productName), "iconName": "info", "run": () => aboutDialogs.item.showAbout() }
    ]))
    // The picked machine's; while none is picked or Preferences show, an off
    // machine's, greyed
    readonly property var machineEntries: window.hasSelection && !window.showingPreferences
                                          ? commands.machineEntries(window.picked)
                                          : commands.machineEntries({ "status": Library.Off }).map(entry => Object.assign({}, entry, { "enabled": false }))
    // The same switches as the buttons over the list
    readonly property var viewEntries: [
        { "kind": "radio", "text": qsTr("List with details"), "checked": window.view === "list", "run": () => window.view = "list" },
        { "kind": "radio", "text": qsTr("Table"), "checked": window.view === "table", "run": () => window.view = "table" },
        { "kind": "separator" }
    ].concat([MachineStates.all].concat((window.view === "table" ? table : list).shownStates).map(shown => ({
        "kind": "radio", "text": MachineStates.shownWords(shown),
        "checked": window.shownState === shown, "run": () => window.shownState = shown
    })))

    LibraryCommands {
        id: commands

        library: window.library
        onRenameRequested: id => renameDialog.ask(id)
        onRemoveRequested: id => window.askToRemove(id)
        onKillRequested: id => window.ask(id, qsTr("Kill %1?"), qsTr("It ends at once, which can lose what it had not saved to its disks. Do this only when it is stuck."), qsTr("Kill"), id => window.library.kill(id))
        onWipeNvramRequested: id => window.ask(id, qsTr("Wipe the NVRAM of %1?"), qsTr("Its firmware forgets its settings, such as the BIOS's and the clock's, and starts from its defaults. Set them again in it."), qsTr("Wipe"), id => window.library.wipeNvram(id))
        onNewMachineRequested: plan => newMachine.openOn(plan)
        onImportRequested: importPicker.ask()
        onImageRequested: (id, drive) => imagePicker.askFor(id, drive)
        onShowRequested: id => list.select(id)
    }

    // The image for a machine that is off, for its settings
    PathPickerLoader {
        id: imagePicker

        property string machineId
        property string drive

        function askFor(id, drive) {
            machineId = id
            imagePicker.drive = drive
            ask()
        }

        objectName: "imagePicker"
        folder: false
        title: Phrases.asHint(Phrases.insertImage())
        nameFilters: Phrases.imageFilters()
        onPicked: path => window.library.insertImage(machineId, drive, path)
    }

    // Where the machines to bring in are
    PathPickerLoader {
        id: importPicker

        objectName: "importPicker"
        title: qsTr("Bring in machines from a folder")
        onPicked: path => window.library.importMachines(path)
    }

    // The keys the hints show, the same on every platform: a platform's
    // standard keys can hold more, such as Ctrl+D for Delete on X11
    CommandKeys {
        commands: commands.machineCommands
        machine: window.picked
        active: window.hasSelection && !window.showingPreferences
    }

    CommandKeys {
        commands: commands.libraryCommands
        active: !window.showingPreferences
    }

    Shortcut {
        sequence: "Ctrl+K"
        enabled: !window.firstRun && !window.showingPreferences
        onActivated: palette.open()
    }

    Shortcut {
        sequence: "Ctrl+,"
        enabled: window.preferences !== null
        onActivated: window.showPreferences()
    }

    Shortcut {
        sequence: "Ctrl+Q"
        onActivated: window.close()
    }

    // Alt alone and F10 open the bar's menus, where the window draws them
    MenuBarKeys {
        window: window
        enabled: !window.systemMenuBar && !window.showingPreferences
        onActivated: topBar.toggleMenus()
    }

    ColumnLayout {
        anchors.fill: parent
        visible: !window.showingPreferences
        spacing: 0

        TopBar {
            id: topBar

            Layout.fillWidth: true
            productName: window.productName
            menusShown: !window.systemMenuBar
            onNewMachineRequested: commands.newMachine.run()
            onCommandsRequested: palette.open()

            MenuBarButton {
                text: qsTr("File")
                menu: EntryMenu {
                    entries: window.fileEntries
                }
            }

            MenuBarButton {
                text: qsTr("Machine")
                enabled: window.hasSelection
                menu: MachineMenu {
                    commands: commands
                    machine: window.picked
                }
            }

            MenuBarButton {
                text: qsTr("View")
                menu: EntryMenu {
                    entries: window.viewEntries
                }
            }

            MenuBarButton {
                text: qsTr("Tools")
                visible: window.preferences !== null
                menu: EntryMenu {
                    entries: window.toolsEntries
                }
            }

            MenuBarButton {
                text: qsTr("Help")
                visible: window.helpEntries.length > 0
                menu: EntryMenu {
                    entries: window.helpEntries
                }
            }
        }

        FirstRun {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: window.firstRun
            library: window.library
            romSet: window.romSet
            onCreateAndStart: plan => window.createAndStart(plan)
            onImportRequested: importPicker.ask()
        }

        RomSetBanner {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 12
            visible: !window.firstRun && window.romSet.state !== RomSet.Ready
            romSet: window.romSet
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !window.firstRun
            currentIndex: window.view === "table" ? 1 : 0

            RowLayout {
                spacing: 0

                MachineList {
                    id: list

                    Layout.fillHeight: true
                    Layout.preferredWidth: window.shownListWidth
                    library: window.library
                    shownState: window.shownState
                    view: window.view
                    onOpened: id => window.library.start(id)
                    onMenuRequested: (id, at) => machineMenu.popup(at.x, at.y)
                    onLibraryMenuRequested: at => libraryMenu.popup(at.x, at.y)
                    onShownStatePicked: shownState => window.shownState = shownState
                    onViewPicked: view => window.view = view
                }

                // The list's edge, which dragging moves; it takes no room
                Item {
                    Layout.fillHeight: true
                    Layout.preferredWidth: 0
                    z: 1

                    MouseArea {
                        objectName: "listEdge"

                        property real pressedX: 0
                        property int pressedWidth: 0

                        x: -4
                        width: 8
                        height: parent.height
                        cursorShape: Qt.SplitHCursor
                        preventStealing: true
                        onPressed: mouse => {
                            pressedX = mapToItem(null, mouse.x, 0).x
                            pressedWidth = list.width
                        }
                        onPositionChanged: mouse => {
                            if (pressed)
                                window.listWidth = window.draggedListWidth(pressedWidth + mapToItem(null, mouse.x, 0).x - pressedX)
                        }
                    }
                }

                MachineDetail {
                    id: detail

                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    library: window.library
                    commands: commands
                    machineId: window.selectedId
                }
            }

            MachineTable {
                id: table

                library: window.library
                currentId: window.selectedId
                shownState: window.shownState
                view: window.view
                onCurrentPicked: id => list.selectedId = id
                onOpened: id => window.library.start(id)
                onMenuRequested: (id, at) => machineMenu.popup(at.x, at.y)
                onShownStatePicked: shownState => window.shownState = shownState
                onViewPicked: view => window.view = view
                onRemoveRequested: ids => window.askToRemove(ids)
            }
        }

        FootBar {
            Layout.fillWidth: true
            visible: !window.firstRun
            // A command's key is named by the command's own words for the
            // picked machine, or for an off one while none is picked
            hints: (window.view === "table" ? [
                { key: "Space", text: qsTr("Select") },
                { key: "Shift ↑↓", text: qsTr("Select a range") },
                { key: "Ctrl A", text: qsTr("Select all") },
            ] : []).concat((window.view === "table" ? [commands.start] : [commands.start, commands.editHardware, commands.duplicate, commands.remove])
                           .map(command => ({ key: command.hint, text: Phrases.asHint(command.text(window.hasSelection ? window.picked : { "status": Library.Off })) })))
                   .concat([{ key: [], text: qsTr("Type a name to jump to it") }])

            // How many machines there are, and how many run
            SortFilterModel {
                id: runningMachines

                sourceModel: window.library.machines
                filterRoleName: "status"
                filterValue: Library.Running
            }

            Label {
                visible: window.view === "table"
                text: qsTr("%n machine(s), %1 running", "", everyMachine.count).arg(runningMachines.count)
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }

            // The first machine that has a problem
            SortFilterModel {
                id: troubled

                sourceModel: window.library.machines
                filterRoleName: "problem"
                filterValue: ""
                invertFilter: true
            }

            Status {
                visible: window.view === "list" && troubled.count > 0
                kind: "bad"
                iconName: "alert"
                text: troubled.count > 0 ? troubled.get(0, "notice") : ""
            }

            // A newer version a check found, one quiet line that opens its
            // notes
            Status {
                id: newVersion

                anchors.verticalCenter: parent.verticalCenter
                visible: window.updates !== null && window.updates.state === Updates.Available && !window.updates.skipped
                neutralColor: Theme.accent
                iconName: "download"
                text: aboutDialogs.item?.news ?? ""
            }

            LinkButton {
                anchors.verticalCenter: parent.verticalCenter
                visible: newVersion.visible
                text: qsTr("See what's new")
                font.pixelSize: Theme.smallSize
                onClicked: aboutDialogs.item.showUpdate()
            }

            // A check for updates that failed, such as the one at start,
            // with why and a way to try again
            Status {
                id: checkFailed

                anchors.verticalCenter: parent.verticalCenter
                visible: window.updates !== null && window.updates.state === Updates.Failed
                kind: "bad"
                iconName: "alert"
                maximumTextWidth: 480
                text: visible ? ((window.updates.error !== "") ? qsTr("Couldn't check for updates: %1").arg(window.updates.error)
                                                               : qsTr("Couldn't check for updates")) : ""
            }

            LinkButton {
                anchors.verticalCenter: parent.verticalCenter
                visible: checkFailed.visible
                text: qsTr("Try again")
                font.pixelSize: Theme.smallSize
                onClicked: window.updates.check()
            }
        }
    }

    // Preferences, made when first shown: the page reads them again each
    // time, as a machine may have changed some
    Loader {
        id: preferencesPage

        anchors.fill: parent
        active: window.showingPreferences
        visible: active
        sourceComponent: PreferencesPage {
            preferences: window.preferences
            productName: window.productName
            backText: qsTr("Library")
            onBackRequested: window.hidePreferences()
        }
        onLoaded: {
            window.preferences.reload()
            item.forceActiveFocus()
        }
    }

    // Every shortcut, with the preferences that keep them
    Loader {
        id: shortcutsDialog

        active: window.preferences !== null

        sourceComponent: ShortcutsDialog {
            shortcuts: window.preferences.shortcuts
        }
    }

    // About and updates, when the app gives them
    Loader {
        id: aboutDialogs

        active: window.about !== null

        sourceComponent: AboutDialogs {
            about: window.about
            updates: window.updates
        }
    }

    // The picked machine's menu, where the user right-clicks it
    MachineMenu {
        id: machineMenu

        commands: commands
        machine: window.picked
    }

    // The library's own commands, where the user right-clicks no machine
    EntryMenu {
        id: libraryMenu

        entries: commands.libraryEntries()
    }

    RenameDialog {
        id: renameDialog

        library: window.library
    }

    NewMachineDialog {
        id: newMachine

        library: window.library
        productName: window.productName
        pickedId: window.selectedId
        onCreateAndStart: plan => window.createAndStart(plan)
        onImportRequested: importPicker.ask()
    }

    CommandPalette {
        id: palette

        library: window.library
        commands: commands
        pickedId: window.selectedId
        productName: window.productName
        appEntries: window.helpEntries.concat(window.toolsEntries)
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
        id: quitDialog

        title: qsTr("Quit while %n machine(s) run?", "", machinesOn.count)
        text: qsTr("They keep running in their own windows.")

        buttons: [
            Button {
                kind: "quiet"
                text: qsTr("Cancel")
                onClicked: quitDialog.close()
            },
            Button {
                kind: "primary"
                text: qsTr("Quit")
                onClicked: {
                    quitDialog.close()
                    window.quitAnswered = true
                    window.close()
                }
            }
        ]
    }

    Dialog {
        id: askDialog

        property string machineId: ""
        property string titleText: ""
        property string doText: ""
        property var doIt: null

        ModelRow {
            id: asked

            model: window.library.machines
            keyRole: "id"
            key: askDialog.machineId
        }

        title: titleText !== "" ? titleText.arg(asked.values.name || "") : ""

        buttons: [
            Button {
                kind: "quiet"
                text: qsTr("Cancel")
                onClicked: askDialog.close()
            },
            Button {
                kind: "primary"
                text: askDialog.doText
                onClicked: {
                    askDialog.close()
                    askDialog.doIt(askDialog.machineId)
                }
            }
        ]
    }

    Dialog {
        id: removeDialog

        property var machineIds: []
        readonly property bool several: machineIds.length > 1
        readonly property var machine: doomed.values

        // The first machine, to name it
        ModelRow {
            id: doomed

            model: window.library.machines
            keyRole: "id"
            key: removeDialog.machineIds.length > 0 ? removeDialog.machineIds[0] : ""
        }

        title: removeDialog.several ? qsTr("Remove %n machine(s)?", "", removeDialog.machineIds.length)
                                    : qsTr("Remove %1?").arg(removeDialog.machine.name || "")
        text: removeDialog.several
              ? (window.library.removesToTrash ? qsTr("Their folders, with their disks and screenshots, go to the %1.").arg(SystemWords.trash())
                                               : qsTr("Their folders, with their disks and screenshots, are deleted. This cannot be undone."))
              : (window.library.removesToTrash ? qsTr("Its folder, with its disks and screenshots, goes to the %1.").arg(SystemWords.trash())
                                               : qsTr("Its folder, with its disks and screenshots, is deleted. This cannot be undone."))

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
                    for (const id of removeDialog.machineIds)
                        window.library.remove(id)
                }
            }
        ]
    }
}
