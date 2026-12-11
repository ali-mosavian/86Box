// Developer gallery of the Beigebox.Ui controls, to check them against the
// design in light and dark. Start Beigebox with BEIGEBOX_UI_GALLERY=1 to see it;
// add BEIGEBOX_UI_SNAPSHOTS=<folder> to save a picture of it in each theme.
// The sample texts are for developers and are not translated.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import Beigebox.Ui

Window {
    id: gallery

    width: 1600
    height: 960
    visible: true
    color: Theme.bg
    title: "Beigebox UI gallery"

    // Opens the menus and the pick's list, so one look shows every state
    function showOpenStates() {
        floppyPopover.open()
        contextMenu.popup(contextAnchor, 0, 0)
        powerMenu.popup(powerAnchor, 0, 0)
        driveMenu.popup(driveAnchor, 0, 0)
        graphicsPick.popup.open()
        graphicsPick.searchText = "gef"
    }

    Component.onCompleted: Qt.callLater(showOpenStates)

    // Pictures of the gallery with everything open, in each theme it shows
    property alias snapshotFolder: snapshot.folder

    Snapshot {
        id: snapshot

        window: gallery
    }

    // Waits until every binding has taken the change in, then saves
    function takeSnapshot() {
        Qt.callLater(() => snapshot.take(Theme.dark ? "gallery-dark" : "gallery-light"))
    }

    Connections {
        target: graphicsPick.popup

        function onOpened() {
            gallery.takeSnapshot()
        }
    }

    Connections {
        target: Theme

        function onDarkChanged() {
            gallery.takeSnapshot()
        }
    }

    component Section: ColumnLayout {
        property alias title: heading.text
        default property alias content: body.data

        spacing: 12

        SectionLabel {
            id: heading
        }

        ColumnLayout {
            id: body

            spacing: 12
        }
    }

    // A row on the Hardware page: a line above, the name and a note, then the control
    component SettingRow: Item {
        property alias name: nameLabel.text
        property alias note: noteLabel.text
        default property alias control: slot.data

        Layout.fillWidth: true
        implicitHeight: Math.max(52, row.implicitHeight + 16)

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.line
        }

        RowLayout {
            id: row

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 16

            Column {
                Layout.fillWidth: true

                Label {
                    id: nameLabel

                    width: parent.width
                    font.weight: Theme.weightMedium
                }

                Label {
                    id: noteLabel

                    width: parent.width
                    visible: text !== ""
                    wrapMode: Text.WordWrap
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }
            }

            Item {
                id: slot

                implicitWidth: childrenRect.width
                implicitHeight: childrenRect.height
            }
        }
    }

    Rectangle {
        id: top

        anchors.left: parent.left
        anchors.right: parent.right
        height: 49
        color: Theme.panel

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 12

            Image {
                Layout.preferredWidth: 26
                Layout.preferredHeight: 26
                source: "image://appicon/"
                sourceSize.width: 52
                sourceSize.height: 52
                smooth: true
            }

            Label {
                text: "Beigebox UI gallery"
                font.pixelSize: Theme.largeSize
                font.weight: Theme.weightSemiBold
            }

            Label {
                Layout.fillWidth: true
                text: "Developer view of the base controls"
                color: Theme.fg3
            }

            Label {
                text: "Theme"
                color: Theme.fg2
            }

            Segmented {
                id: themePick

                model: ["Match the system", "Light", "Dark"]
                currentIndex: Appearance.scheme

                onActivated: index => Appearance.scheme = index
            }
        }

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.line
        }
    }

    Flickable {
        anchors.top: top.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        contentHeight: columns.implicitHeight + 56
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        RowLayout {
            id: columns

            x: 28
            y: 28
            width: parent.width - 56
            spacing: 40

            // Left column: buttons, fields, choices, labels
            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: 440
                spacing: 28

                Section {
                    title: "Buttons"

                    Row {
                        spacing: 8

                        Button { text: "Change…" }
                        Button { kind: "primary"; iconName: "plus"; text: "New machine" }
                        Button { kind: "quiet"; text: "Cancel" }
                        Button { text: "Turned off"; enabled: false }
                    }

                    Row {
                        spacing: 6

                        Button { kind: "quiet"; iconName: "star"; Accessible.name: "Add to favourites" }
                        Button { kind: "quiet"; iconName: "copy"; Accessible.name: "Duplicate" }
                        Button { kind: "quiet"; iconName: "folder"; Accessible.name: "Open folder" }
                        Button { kind: "quiet"; iconName: "more"; Accessible.name: "More actions" }
                        Button { kind: "primary"; size: "large"; iconName: "play"; text: "Start"; hint: "Enter" }
                    }

                    Row {
                        spacing: 8

                        Button { size: "small"; text: "Insert…" }
                        Button { size: "small"; iconName: "undo"; text: "Undo" }
                        Button { kind: "quiet"; size: "small"; text: "Change" }
                        Button { size: "large"; text: "Customise first…" }
                        LinkButton { anchors.verticalCenter: parent.verticalCenter; text: "Download it" }
                    }
                }

                Section {
                    title: "Text fields"

                    TextField {
                        Layout.preferredWidth: 380
                        iconName: "search"
                        placeholderText: "Search machines, parts and commands"
                        hint: "Ctrl K"
                    }

                    TextField {
                        Layout.preferredWidth: 380
                        text: "Windows 98 with 3D"
                    }

                    TextField {
                        Layout.preferredWidth: 380
                        iconName: "search"
                        clearable: true
                        text: "gef"
                    }
                }

                Section {
                    title: "Number fields"

                    Row {
                        spacing: 12

                        NumberField {
                            from: 15
                            to: 240
                            value: 60
                            unit: "fps"
                            onValueModified: number => value = number
                        }

                        NumberField {
                            from: 120
                            to: 2048
                            value: 640
                            unit: "px"
                            onValueModified: number => value = number
                        }

                        NumberField {
                            enabled: false
                            value: 60
                            unit: "fps"
                        }
                    }
                }

                Section {
                    title: "Segmented"

                    Row {
                        spacing: 12

                        Segmented {
                            model: [{ "text": "All", "count": 9 }, { "text": "Running", "count": 1 }, { "text": "Favourites", "count": 2 }]
                        }

                        Segmented {
                            model: [{ "iconName": "list", "label": "List with details" }, { "iconName": "table", "label": "Table" }]
                        }
                    }

                    Segmented {
                        model: ["Sharp", "Smooth"]
                    }
                }

                Section {
                    title: "Check boxes and radio buttons"

                    Row {
                        spacing: 20

                        CheckBox { text: "Keep the 4:3 shape"; checked: true }
                        CheckBox { text: "Write-protected" }
                        CheckBox { tristate: true; checkState: Qt.PartiallyChecked; text: "Some" }
                    }

                    Row {
                        spacing: 20

                        RadioButton { text: "Ask each time"; checked: true }
                        RadioButton { text: "Turn it off" }
                        RadioButton { text: "Turned off"; enabled: false }
                    }
                }

                Section {
                    title: "Tags and keys"

                    Row {
                        spacing: 8

                        Tag { text: "3D accelerators" }
                        Tag { kind: "live"; text: "Changes at once" }
                        Tag { kind: "wait"; text: "After a restart" }
                    }

                    Row {
                        spacing: 8

                        KeyHint { text: "Enter" }
                        KeyHint { text: "Ctrl K" }
                        KeyHint { text: "Ctrl Alt Enter" }
                        KeyHint { text: "Del" }
                    }
                }

                Section {
                    title: "Status"

                    Flow {
                        Layout.fillWidth: true
                        spacing: 20

                        Status { kind: "ok"; text: "Running, 100%" }
                        Status { kind: "warn"; iconName: "pause"; text: "Paused" }
                        Status { kind: "bad"; iconName: "alert"; text: "ROM missing" }
                        Status { text: "Off" }
                        Status { kind: "ok"; iconName: "check"; text: "Saved: graphics card" }
                    }
                }
            }

            // Middle column: picks on Hardware page rows, and a popover
            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: 440
                spacing: 28

                Section {
                    title: "Picks"

                    ColumnLayout {
                        spacing: 0

                        SettingRow {
                            name: "Memory"
                            note: "Up to 1 GB on this board."

                            Pick {
                                model: ["64 MB", "128 MB", "256 MB", "512 MB", "768 MB", "1 GB"]
                                currentIndex: 3
                                searchable: false
                            }
                        }

                        SettingRow {
                            name: "Graphics card"
                            note: "AGP. Changed from RIVA TNT2 Ultra."

                            Pick {
                                id: graphicsPick

                                model: [
                                    { "text": "NVIDIA RIVA TNT2 Ultra", "detail": "AGP · 1999" },
                                    { "text": "NVIDIA GeForce 256 DDR", "detail": "AGP · 1999" },
                                    { "text": "NVIDIA GeForce 256", "detail": "AGP · 1999" },
                                    { "text": "NVIDIA GeForce2 GTS", "detail": "AGP · 2000" },
                                    { "text": "S3 Savage4", "detail": "AGP · 1999" }
                                ]
                                currentIndex: 1
                                footerText: "Only cards that fit this board's slots."
                                footerAction: "Show all cards"
                            }
                        }
                    }
                }

                Item {
                    // Room for the open pick list above
                    Layout.preferredHeight: 200
                }

                Section {
                    title: "Popover"

                    Button {
                        id: floppyButton

                        iconName: "floppy"
                        text: "A: Floppy"

                        onClicked: floppyPopover.open()

                        Popover {
                            id: floppyPopover

                            y: parent.height + 8
                            width: 320
                            padding: 12

                            contentItem: ColumnLayout {
                                spacing: 10

                                Column {
                                    Layout.leftMargin: 6
                                    Layout.rightMargin: 6

                                    Label { text: "A: Floppy"; font.weight: Theme.weightSemiBold }
                                    Label { text: "Windows 3.1 setup, 6 disks"; font.pixelSize: Theme.smallSize; color: Theme.fg3 }
                                }

                                Column {
                                    Layout.fillWidth: true
                                    spacing: 2

                                    ListItem { width: parent.width; implicitHeight: 30; iconName: "check"; mono: true; dim: true; text: "DISK1.IMG"; detail: "Done" }
                                    ListItem { width: parent.width; implicitHeight: 30; iconName: "floppy"; mono: true; text: "DISK2.IMG"; detail: "In the drive"; detailColor: Theme.fg; selected: true }
                                    ListItem { width: parent.width; implicitHeight: 30; reserveIcon: true; mono: true; text: "DISK3.IMG"; detail: "Next" }
                                    ListItem { width: parent.width; implicitHeight: 30; reserveIcon: true; mono: true; text: "DISK4.IMG" }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 1
                                    color: Theme.line
                                }

                                RowLayout {
                                    spacing: 8

                                    Button { kind: "primary"; iconName: "next"; text: "Next disk" }
                                    Button { text: "Eject" }
                                    Item { Layout.fillWidth: true }
                                    LinkButton { text: "Add images…" }
                                }
                            }
                        }
                    }
                }
            }

            // Right columns: menus
            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: 264
                spacing: 12

                SectionLabel {
                    text: "Menus"
                }

                Item {
                    id: contextAnchor

                    Layout.preferredWidth: 264
                    Layout.preferredHeight: 420
                }
            }

            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: 260
                spacing: 0

                Item {
                    // Lines the menus up with the one to the left
                    Layout.preferredHeight: 28
                }

                Item {
                    id: powerAnchor

                    Layout.preferredWidth: 260
                    Layout.preferredHeight: 260
                }

                Item {
                    id: driveAnchor

                    Layout.preferredWidth: 260
                    Layout.preferredHeight: 300
                }
            }

            Item {
                Layout.fillWidth: true
            }
        }
    }

    Menu {
        id: contextMenu

        width: 264
        closePolicy: T.Popup.CloseOnEscape

        MenuItem { iconName: "play"; text: "Start"; hint: "Enter"; font.weight: Theme.weightSemiBold }
        MenuItem { iconName: "sliders"; text: "Change its hardware"; hint: "Ctrl E" }
        MenuItem { iconName: "cd"; text: "Insert a disc…" }
        MenuSeparator {}
        MenuItem { iconName: "pencil"; text: "Rename"; hint: "F2" }
        MenuItem { iconName: "copy"; text: "Duplicate"; hint: "Ctrl D" }
        MenuItem { iconName: "star"; text: "Add to favourites" }
        Menu {
            title: "Tags"
            iconName: "tag"
            detail: "3D accelerators"

            MenuItem { checkable: true; ticked: true; text: "3D accelerators" }
            MenuItem { checkable: true; text: "Games" }
        }
        MenuSeparator {}
        MenuItem { iconName: "folder"; text: "Open its folder" }
        MenuItem { iconName: "camera"; text: "Screenshots"; detail: "14" }
        MenuSeparator {}
        MenuItem { iconName: "trash"; text: "Remove…"; hint: "Del"; danger: true }
    }

    Menu {
        id: powerMenu

        width: 260
        closePolicy: T.Popup.CloseOnEscape

        MenuItem { iconName: "power"; text: "Shut down"; subtext: "Presses its power button, so the system can close itself." }
        MenuItem { iconName: "restart"; text: "Restart"; subtext: "Presses its reset button. Unsaved work is lost." }
        MenuSeparator {}
        MenuItem { iconName: "off"; text: "Turn off now"; subtext: "Like pulling the plug. Unsaved work is lost."; danger: true }
    }

    Menu {
        id: driveMenu

        width: 260
        closePolicy: T.Popup.CloseOnEscape

        MenuItem { iconName: "floppy"; text: "Insert an image…" }
        MenuSection { text: "Used lately" }
        MenuItem { reserveIcon: true; mono: true; text: "DISK3.IMG" }
        MenuItem { reserveIcon: true; mono: true; text: "DOS622-1.IMG" }
        MenuItem { reserveIcon: true; mono: true; text: "DRIVERS.IMG" }
        MenuSeparator {}
        MenuItem { iconName: "plus"; text: "New blank disk…" }
        MenuItem { checkable: true; text: "Write-protected" }
        MenuSeparator {}
        MenuItem { iconName: "eject"; text: "Eject" }
    }
}
