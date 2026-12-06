// The memory viewer, a developer tool in a machine's process: a page of the
// machine's memory in hex and text, from an address the user goes to, read
// again while the machine runs, with what changed underlined. It finds bytes
// or text, copies the selection and saves a range to a file. It only reads.
// quick::openMemoryViewer opens it over the app's GuestMemory.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import Beigebox.Ui

Window {
    id: window

    required property GuestMemory memory
    // What the last save said, shown in the foot until the next one
    property string notice: ""

    width: 880
    height: 560
    minimumWidth: 720
    minimumHeight: 320
    color: Theme.surface
    title: qsTr("Memory viewer – %1").arg(memory.machineName)

    function goToAddress() {
        if (view.goTo(address.text)) {
            address.text = Qt.binding(() => view.addressText(view.address))
            hexArea.forceActiveFocus()
        }
    }

    // Goes to the next match, or the previous; what isn't hex is found as
    // text, without a trip to the Text switch
    function search(forward) {
        if (view.findKind === MemoryView.HexBytes && !view.findValid && view.findText !== "")
            view.findKind = MemoryView.Text
        if (forward)
            view.findNext()
        else
            view.findPrevious()
    }

    // Refreshes a second, for the rate choices
    readonly property var rates: [1, 2, 4, 10]

    MemoryView {
        id: view

        memory: window.memory
        rows: Math.max(1, Math.floor((hex.height - 20) / 20))
    }

    TextMetrics {
        id: digit

        font.family: Theme.mono
        font.pixelSize: Theme.smallSize
        text: "0"
    }

    Shortcut {
        sequences: [StandardKey.Find]
        onActivated: find.forceActiveFocus()
    }

    Shortcut {
        sequence: "Ctrl+G"
        onActivated: {
            address.forceActiveFocus()
            address.selectAll()
        }
    }

    Shortcut {
        sequences: [StandardKey.FindNext]
        onActivated: window.search(true)
    }

    Shortcut {
        sequences: [StandardKey.FindPrevious]
        onActivated: window.search(false)
    }

    Shortcut {
        sequences: [StandardKey.Close]
        onActivated: window.close()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // What it shows, of which machine
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 38
            color: Theme.panel

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 4

                Icon {
                    name: "code"
                    color: Theme.fg2
                }

                Label {
                    Layout.leftMargin: 4
                    text: qsTr("Memory viewer")
                    font.weight: Theme.weightSemiBold
                    Accessible.role: Accessible.Heading
                }

                Label {
                    Layout.leftMargin: 6
                    text: window.memory.machineName
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }

                Status {
                    Layout.leftMargin: 6
                    kind: window.memory.running ? "ok" : "warn"
                    text: window.memory.running ? qsTr("Running") : qsTr("Paused")
                }

                Item {
                    Layout.fillWidth: true
                }

                Label {
                    text: qsTr("A developer tool. It only reads.")
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.line
            }
        }

        // Where to look, how often, and what to find
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: tools.implicitHeight + 20
            color: Theme.panel

            ColumnLayout {
                id: tools

                x: 12
                y: 10
                width: parent.width - 24
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    Label {
                        text: qsTr("Address")
                        color: Theme.fg2
                    }

                    TextField {
                        id: address

                        Layout.preferredWidth: 132
                        Layout.leftMargin: -4
                        suffix: "h"
                        text: view.addressText(view.address)
                        font.family: Theme.mono
                        font.pixelSize: Theme.smallSize
                        Accessible.name: qsTr("Address")
                        onAccepted: window.goToAddress()
                    }

                    Button {
                        Layout.leftMargin: -4
                        size: "small"
                        text: qsTr("Go")
                        enabled: view.parseAddress(address.text) >= 0
                        onClicked: window.goToAddress()
                    }

                    Pick {
                        Layout.preferredWidth: 170
                        popupWidth: 220
                        searchable: false
                        model: [qsTr("Physical memory"), qsTr("Linear memory")]
                        currentIndex: view.space
                        Accessible.name: qsTr("Address space")
                        onActivated: index => view.space = index
                    }

                    Item {
                        Layout.fillWidth: true
                    }

                    CheckBox {
                        text: qsTr("Refresh while it runs")
                        checked: view.live
                        onToggled: view.live = checked
                    }

                    Pick {
                        Layout.preferredWidth: 160
                        popupWidth: 200
                        searchable: false
                        enabled: view.live
                        model: [qsTr("Once a second"), qsTr("Twice a second"), qsTr("4 times a second"), qsTr("10 times a second")]
                        currentIndex: window.rates.indexOf(view.rate)
                        Accessible.name: qsTr("How often")
                        onActivated: index => view.rate = window.rates[index]
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    TextField {
                        id: find

                        Layout.fillWidth: true
                        Layout.minimumWidth: 200
                        iconName: "search"
                        placeholderText: view.findKind === MemoryView.HexBytes ? qsTr("Find bytes, such as 44 17") : qsTr("Find text")
                        font.family: view.findKind === MemoryView.HexBytes ? Theme.mono : Theme.sans
                        font.pixelSize: view.findKind === MemoryView.HexBytes ? Theme.smallSize : Theme.textSize
                        Accessible.name: qsTr("Find bytes or text")
                        onTextChanged: view.findText = text
                        Keys.onReturnPressed: event => window.search((event.modifiers & Qt.ShiftModifier) === 0)
                        Keys.onEnterPressed: event => window.search((event.modifiers & Qt.ShiftModifier) === 0)
                    }

                    Segmented {
                        model: [qsTr("Hex bytes"), qsTr("Text")]
                        currentIndex: view.findKind
                        Accessible.name: qsTr("Find")
                        onActivated: index => view.findKind = index
                    }

                    Label {
                        text: view.searching ? qsTr("Finding…")
                            : find.text !== "" && !view.findValid ? qsTr("Not hex; Enter finds it as text")
                            : view.matchCount === 0 ? qsTr("No match")
                            : view.matchCount > 0 ? qsTr("%1 of %2").arg(view.matchIndex + 1).arg(view.matchCount + (view.moreMatches ? "+" : ""))
                            : ""
                        font.pixelSize: Theme.smallSize
                        color: find.text !== "" && !view.findValid ? Theme.bad : Theme.fg3
                    }

                    Button {
                        Layout.leftMargin: -8
                        kind: "quiet"
                        size: "small"
                        iconName: "up"
                        enabled: find.text !== ""
                        Accessible.name: qsTr("Previous match")
                        onClicked: window.search(false)
                    }

                    Button {
                        Layout.leftMargin: -8
                        kind: "quiet"
                        size: "small"
                        iconName: "down"
                        enabled: find.text !== ""
                        Accessible.name: qsTr("Next match")
                        onClicked: window.search(true)
                    }
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.line
            }
        }

        // The page: rows of sixteen bytes
        FocusScope {
            id: hex

            Layout.fillWidth: true
            Layout.fillHeight: true
            activeFocusOnTab: true
            clip: true

            Accessible.role: Accessible.Table
            Accessible.name: qsTr("Rows of sixteen bytes: address, hex and text")

            Keys.onPressed: event => {
                const extend = (event.modifiers & Qt.ShiftModifier) !== 0
                const rows = view.rows
                switch (event.key) {
                case Qt.Key_Left: view.moveSelection(-1, extend); break
                case Qt.Key_Right: view.moveSelection(1, extend); break
                case Qt.Key_Up: view.moveSelection(-16, extend); break
                case Qt.Key_Down: view.moveSelection(16, extend); break
                case Qt.Key_PageUp: view.scrollBy(-rows); break
                case Qt.Key_PageDown: view.scrollBy(rows); break
                default:
                    if (event.matches(StandardKey.Copy))
                        view.copySelection()
                    else
                        return
                }
                event.accepted = true
            }

            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: event => view.scrollBy(event.angleDelta.y > 0 ? -3 : 3)
            }

            TapHandler {
                onTapped: hexArea.forceActiveFocus()
            }

            Column {
                x: 16
                y: 10

                HexRow {
                    charWidth: digit.advanceWidth
                    header: true
                }

                Repeater {
                    id: rowsShown

                    model: view

                    delegate: HexRow {
                        required property var model

                        charWidth: digit.advanceWidth
                        address: model.address
                        addressText: model.addressText
                        hex: model.hex
                        text: model.text
                        changed: model.changed
                        matched: model.matched
                        selected: model.selected
                        onByteClicked: (at, extend) => {
                            view.select(at, extend)
                            hexArea.forceActiveFocus()
                        }
                    }
                }
            }

            Item {
                id: hexArea

                focus: true
            }

            Label {
                anchors.centerIn: parent
                visible: view.busy && rowsShown.count === 0
                text: qsTr("The machine is busy. Its memory shows when it can be read.")
                color: Theme.fg3
            }
        }

        // The selection, the marks, and what to do with the selection
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Math.max(31, foot.implicitHeight + 12)
            color: Theme.panel

            Rectangle {
                width: parent.width
                height: 1
                color: Theme.line
            }

            RowLayout {
                id: foot

                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 16

                Label {
                    text: view.selectionInfo
                    font.family: Theme.mono
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg2
                }

                Row {
                    spacing: 6

                    HexMark {
                        anchors.verticalCenter: parent.verticalCenter
                        matched: true
                    }

                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("a match")
                        font.pixelSize: Theme.smallSize
                        color: Theme.fg3
                    }
                }

                Row {
                    spacing: 6

                    HexMark {
                        anchors.verticalCenter: parent.verticalCenter
                        value: "17"
                        changed: true
                    }

                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("changed since the last refresh")
                        font.pixelSize: Theme.smallSize
                        color: Theme.fg3
                    }
                }

                Status {
                    visible: view.busy && rowsShown.count > 0
                    kind: "warn"
                    text: qsTr("Busy; this is the last read")
                }

                Label {
                    Layout.fillWidth: true
                    text: window.notice
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }

                LinkButton {
                    text: qsTr("Copy the selection")
                    font.pixelSize: Theme.smallSize
                    onClicked: view.copySelection()
                }

                LinkButton {
                    id: saveLink

                    text: qsTr("Save a range…")
                    font.pixelSize: Theme.smallSize
                    onClicked: saveRange.open()
                }
            }
        }
    }

    // A range to save: from the selection, as long as it, or 64 KB for one
    // byte; the file comes next
    Popover {
        id: saveRange

        readonly property real from: view.parseAddress(fromField.text)
        readonly property real length: view.parseAddress(lengthField.text)
        readonly property bool valid: from >= 0 && length > 0 && from + length <= 4294967296

        parent: saveLink
        x: saveLink.width - width
        y: -height - 8
        width: 300
        padding: 16

        onAboutToShow: {
            fromField.text = view.addressText(view.selectionStart)
            lengthField.text = (view.selectionLength > 1 ? view.selectionLength : 65536).toString(16).toUpperCase()
        }
        onOpened: fromField.forceActiveFocus()

        function save() {
            if (!saveRange.valid)
                return
            picker.active = true
            if (picker.item)
                picker.item.open()
            else
                window.notice = qsTr("Saving needs Qt's dialogs, which are missing.")
        }

        contentItem: ColumnLayout {
            spacing: 10

            Label {
                text: qsTr("Save a range")
                font.weight: Theme.weightSemiBold
            }

            GridLayout {
                columns: 2
                columnSpacing: 10
                rowSpacing: 8

                Label {
                    text: qsTr("From")
                    color: Theme.fg2
                }

                TextField {
                    id: fromField

                    Layout.fillWidth: true
                    suffix: "h"
                    font.family: Theme.mono
                    font.pixelSize: Theme.smallSize
                    Accessible.name: qsTr("From")
                    onAccepted: saveRange.save()
                }

                Label {
                    text: qsTr("Length")
                    color: Theme.fg2
                }

                TextField {
                    id: lengthField

                    Layout.fillWidth: true
                    suffix: qsTr("h bytes")
                    font.family: Theme.mono
                    font.pixelSize: Theme.smallSize
                    Accessible.name: qsTr("Length")
                    onAccepted: saveRange.save()
                }
            }

            Label {
                Layout.fillWidth: true
                visible: !saveRange.valid
                text: qsTr("The range must fit in memory.")
                font.pixelSize: Theme.smallSize
                color: Theme.bad
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8

                Button {
                    kind: "quiet"
                    text: qsTr("Cancel")
                    onClicked: saveRange.close()
                }

                Button {
                    kind: "primary"
                    text: qsTr("Save…")
                    enabled: saveRange.valid
                    onClicked: saveRange.save()
                }
            }
        }
    }

    // The system's dialog for where to save, loaded when first wanted, as
    // Qt's dialogs may be missing
    Loader {
        id: picker

        active: false
        source: "../preferences/PathPicker.qml"
        onLoaded: {
            item.folder = false
            item.saving = true
            item.title = qsTr("Save a range")
        }

        Connections {
            target: picker.item
            ignoreUnknownSignals: true

            function onPicked(path) {
                const error = view.saveRange(saveRange.from, saveRange.length, path)
                window.notice = error !== "" ? error : qsTr("Saved %1 bytes to %2.").arg(saveRange.length).arg(decodeURIComponent(path.toString().replace(/^file:\/\//, "")))
                saveRange.close()
            }
        }
    }
}
