// The Hardware page: every part of one machine on one scrolling page, in
// sections with a list of them at the left and a search at the top. While the
// machine is off each change is saved at once and can be undone; while it
// runs, disks change at once and the rest waits for "Restart now". It knows
// the machine only through a Hardware; qt_quick.cpp opens it.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import Beigebox.Ui

Window {
    id: window

    required property Hardware hardware
    property string productName: ""
    property string search: ""
    // Folds opened or closed by the user, by key
    property var openFolds: ({})
    // The section at the top of the page
    property string currentSection: hardware.sections.length > 0 ? hardware.sections[0].key : ""

    readonly property string needle: search.trim().toLowerCase()
    // A machine not yet made asks before what was chosen for it is
    // forgotten, unless the user said to discard it
    property bool discarding: false
    readonly property bool asksFirst: !hardware.made && hardware.canUndo && !discarding
    readonly property int pendingCount: hardware.pending.length

    function foldOpen(field) {
        if (openFolds[field.key] !== undefined)
            return openFolds[field.key]
        return field.changed === true
    }

    function toggleFold(field) {
        const folds = Object.assign({}, openFolds)
        folds[field.key] = !foldOpen(field)
        openFolds = folds
    }

    function matches(field) {
        if (needle === "")
            return true
        if (field.kind === "fold" || field.kind === "heading" || field.kind === "note")
            return false
        return [field.label, field.help, field.text, field.tag].some(t => (t || "").toLowerCase().indexOf(needle) >= 0)
    }

    function shown(field) {
        if (!matches(field))
            return false
        if (needle !== "" || !field.fold)
            return true
        return foldOpen(hardware.rows.field(field.fold))
    }

    function sectionShown(key) {
        if (needle === "")
            return true
        for (let i = 0; i < hardware.rows.count; i++) {
            const field = hardware.rows.at(i)
            if (field.section === key && matches(field))
                return true
        }
        return false
    }

    function sectionLabel(key) {
        const section = hardware.sections.find(s => s.key === key)
        return section ? section.label : ""
    }

    // Scrolls the page to a section's heading, such as "network" when a
    // device's "Change hardware…" opens it, or to a part's row, and keeps
    // it there as the page lays out until the user scrolls. The section is
    // current even when the page ends before its heading reaches the top.
    property string wantedSection: ""
    // A part's row the page went to, marked for two seconds
    property string markedKey: ""

    function showSection(key) {
        wantedSection = key
        placeWantedSection()
    }

    // Goes to a section, or to a part: out of its fold and any search,
    // in sight and marked, as a clash's "Go to" asks
    function goTo(key) {
        if (hardware.sections.some(s => s.key === key)) {
            showSection(key)
            return
        }
        const field = hardware.rows.field(key)
        if (!field.key)
            return
        if (field.fold && !foldOpen(hardware.rows.field(field.fold)))
            toggleFold(hardware.rows.field(field.fold))
        searchField.clear()
        showSection(key)
        markedKey = key
        unmark.restart()
    }

    // Goes to a part with its list open, as a row of the Library asks
    function openList(key) {
        goTo(key)
        Qt.callLater(() => {
            const entry = rowOf(key)
            if (entry)
                entry.openList()
        })
    }

    // A disk image to add as a hard disk: its dialog, filled in
    function addFile(url) {
        const form = hardware.addFile(url)
        if (form) {
            formDialog.form = form
            formDialog.open()
        }
    }

    // The row at a height in the page's column
    function entryAt(y) {
        for (let i = 0; i < rows.count; i++) {
            const entry = rows.itemAt(i)
            if (entry && entry.visible && y >= entry.y && y < entry.y + entry.height)
                return entry
        }
        return null
    }

    function rowOf(key) {
        for (let i = 0; i < rows.count; i++) {
            const entry = rows.itemAt(i)
            if (entry && entry.field.key === key)
                return entry
        }
        return null
    }

    function placeWantedSection() {
        const key = wantedSection
        for (let i = 0; i < rows.count; i++) {
            const entry = rows.itemAt(i)
            const heading = entry && entry.heads && entry.field.section === key
            if (heading || (entry && entry.field.key === key)) {
                // A part's row stands a little below the top, its section's
                // heading in sight above it where there is room
                const y = heading ? entry.y : Math.max(0, entry.y + entry.rowY - 96)
                page.contentY = Math.min(y + body.y, Math.max(0, page.contentHeight - page.height))
                currentSection = entry.field.section
                return
            }
        }
    }

    // The section whose heading passed the top last, else the first; at the
    // page's end the last, whose heading may never reach the top
    function followScroll() {
        const atEnd = page.contentY >= page.contentHeight - page.height - 1
        let current = ""
        for (let i = 0; i < rows.count; i++) {
            const entry = rows.itemAt(i)
            if (entry && entry.heads && entry.visible && (current === "" || atEnd || entry.y + body.y <= page.contentY + 40))
                current = entry.field.section
        }
        if (current !== "")
            currentSection = current
    }

    // A row's button or link: opens the dialog it asks for, if any. A
    // "show:<section>" link goes to that section.
    function act(key, action) {
        if (action.startsWith("show:")) {
            showSection(action.substring(5))
            return
        }
        const form = hardware.act(key, action)
        if (form) {
            formDialog.form = form
            formDialog.open()
        }
    }

    width: 1100
    height: 800
    minimumWidth: 760
    minimumHeight: 520
    visible: true
    color: Theme.bg
    title: qsTr("%1 hardware").arg(hardware.machineName)

    onClosing: close => {
        if (asksFirst) {
            close.accepted = false
            discardAsk.open()
        }
    }

    Connections {
        target: window.hardware

        function onCloseRequested() {
            window.close()
        }

        function onFailed(message) {
            failure.title = message
            failure.open()
        }
    }

    Timer {
        id: unmark

        interval: 2000
        onTriggered: window.markedKey = ""
    }

    Shortcut {
        sequence: "Ctrl+F"
        onActivated: searchField.forceActiveFocus()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // The way back, the title, finding and starting
        TitleBar {
            Layout.fillWidth: true
            tall: true
            systemDivider: true

            Button {
                kind: "quiet"
                iconName: "back"
                text: window.hardware.made ? window.hardware.machineName : qsTr("Library")
                onClicked: window.close()
            }

            Label {
                text: qsTr("Hardware")
                font.pixelSize: Theme.titleSize
                font.weight: Theme.weightSemiBold
            }

            Label {
                visible: !window.hardware.made
                text: qsTr("Not made yet")
                color: Theme.fg3
                font.pixelSize: Theme.smallSize
            }

            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.controlHeight

                TextField {
                    id: searchField

                    anchors.centerIn: parent
                    width: Math.min(380, parent.width)
                    iconName: "search"
                    hint: activeFocus ? "" : qsTr("Ctrl F")
                    clearable: true
                    placeholderText: qsTr("Find a setting or a part")
                    onTextChanged: window.search = text
                    Keys.onEscapePressed: clear()
                }
            }

            Status {
                visible: window.hardware.running
                kind: "ok"
                text: qsTr("Running")
            }

            Tag {
                visible: window.hardware.running && window.pendingCount > 0
                kind: "wait"
                text: qsTr("%n change(s) waiting", "", window.pendingCount)
            }

            // Where Start is, a machine not yet made has Create the machine
            Button {
                visible: !window.hardware.made
                kind: "primary"
                iconName: "plus"
                text: qsTr("Create the machine")
                onClicked: window.hardware.create()
            }

            Button {
                visible: window.hardware.made
                kind: !window.hardware.running || window.pendingCount > 0 ? "primary" : "default"
                iconName: window.hardware.running ? "restart" : "play"
                text: window.hardware.running ? qsTr("Restart now") : qsTr("Start")
                enabled: !window.hardware.running || window.pendingCount > 0
                onClicked: window.hardware.start()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // The sections, to go to one
            Rectangle {
                objectName: "sections"
                Layout.preferredWidth: pageMeasure.besideWidth(200, 40, window.width)
                Layout.fillHeight: true
                color: Theme.panel

                Rectangle {
                    anchors.right: parent.right
                    width: 1
                    height: parent.height
                    color: Theme.line
                }

                Column {
                    x: 12
                    y: 24
                    width: parent.width - 25
                    spacing: 2

                    Repeater {
                        model: window.hardware.sections

                        delegate: T.AbstractButton {
                            id: link

                            required property var modelData
                            readonly property bool current: modelData.key === window.currentSection

                            width: parent.width
                            height: 30
                            visible: window.sectionShown(modelData.key)
                            hoverEnabled: true
                            text: modelData.label
                            Accessible.role: Accessible.Link

                            contentItem: Label {
                                leftPadding: 10
                                verticalAlignment: Text.AlignVCenter
                                text: link.text
                                color: link.current || link.hovered ? Theme.fg : Theme.fg2
                                font.weight: link.current ? Theme.weightSemiBold : Theme.weightRegular
                            }

                            background: Rectangle {
                                radius: 6
                                color: link.current ? Theme.sel : link.hovered ? Theme.hover : "transparent"
                            }

                            onClicked: window.showSection(modelData.key)
                        }
                    }
                }
            }

            // One column at any size, centred in a large window
            Measure {
                id: pageMeasure

                room: page.width
                margin: 40
                widest: 880
            }

            Flickable {
                id: page

                objectName: "page"
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentHeight: body.y + body.implicitHeight + 40
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                onContentYChanged: window.followScroll()
                onMovementStarted: window.wantedSection = ""
                onContentHeightChanged: if (window.wantedSection !== "") window.placeWantedSection()
                onHeightChanged: if (window.wantedSection !== "") window.placeWantedSection()

                // A disk image dropped on Storage's drives or on Add a
                // drive is added as a new hard disk, in its dialog filled in
                DropArea {
                    id: fileDrop

                    // The file's name while it is over a row that takes it
                    property string fileName: ""

                    function takes(y) {
                        const entry = window.entryAt(y - body.y)
                        return entry !== null && entry.field.drop === true
                    }

                    function follow(drag) {
                        fileName = drag.hasUrls && takes(drag.y) ? decodeURIComponent(String(drag.urls[0]).replace(/^.*\//, "")) : ""
                    }

                    width: page.width
                    height: Math.max(page.height, page.contentHeight)
                    onEntered: drag => {
                        drag.accepted = drag.hasUrls
                        follow(drag)
                    }
                    onPositionChanged: drag => follow(drag)
                    onExited: fileName = ""
                    onDropped: drop => {
                        const taken = fileName !== ""
                        fileName = ""
                        if (taken)
                            window.addFile(drop.urls[0])
                    }
                }

                Column {
                    id: body

                    objectName: "pageColumn"
                    x: pageMeasure.x
                    y: 24
                    width: pageMeasure.width
                    spacing: 0

                    // How changes are kept
                    RowLayout {
                        width: parent.width
                        spacing: 12

                        Label {
                            Layout.fillWidth: true
                            text: window.hardware.running
                                ? qsTr("%1 is running. Disks change at once. Every other part changes the next time the machine restarts, and nothing is lost until then.").arg(window.hardware.machineName)
                                : !window.hardware.made ? qsTr("Nothing is made until you press Create the machine.")
                                : qsTr("The machine is off, so changes are saved as you make them.")
                            color: Theme.fg2
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                        }

                        Status {
                            visible: !window.hardware.running && window.hardware.lastSaved !== ""
                            kind: "ok"
                            iconName: "check"
                            dot: false
                            text: window.hardware.made ? qsTr("Saved: %1").arg(window.hardware.lastSaved) : window.hardware.lastSaved
                        }

                        Button {
                            visible: !window.hardware.running
                            size: "small"
                            iconName: "undo"
                            text: qsTr("Undo")
                            enabled: window.hardware.canUndo
                            onClicked: window.hardware.undo()
                        }
                    }

                    // What waits for a restart
                    Item {
                        width: parent.width
                        height: visible ? waiting.implicitHeight + 16 : 0
                        visible: window.hardware.running && window.pendingCount > 0

                        Rectangle {
                            y: 12
                            width: parent.width
                            height: waiting.implicitHeight
                            radius: Theme.radius
                            color: Theme.warnSoft

                            ColumnLayout {
                                id: waiting

                                width: parent.width
                                spacing: 4

                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.margins: 12
                                    Layout.bottomMargin: 0
                                    spacing: 10

                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("%n change(s) wait for a restart", "", window.pendingCount)
                                        color: Theme.warn
                                        font.weight: Theme.weightMedium
                                    }

                                    LinkButton {
                                        text: window.pendingCount === 1 ? qsTr("Discard it") : window.pendingCount === 2 ? qsTr("Discard both") : qsTr("Discard all")
                                        onClicked: window.hardware.discardPending()
                                    }
                                }

                                Column {
                                    Layout.fillWidth: true
                                    Layout.margins: 12
                                    Layout.topMargin: 0

                                    Repeater {
                                        model: window.hardware.pending

                                        delegate: Label {
                                            required property string modelData

                                            text: modelData
                                            color: Theme.warn
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Repeater {
                        id: rows

                        model: window.hardware.rows

                        delegate: Column {
                            id: entry

                            required property var model
                            required property int index
                            readonly property var field: model.field
                            // The first row of its section heads it
                            readonly property bool heads: index === 0 || window.hardware.rows.at(index - 1).section !== field.section
                            readonly property real rowY: fieldRow.y

                            function openList() {
                                fieldRow.openList()
                            }

                            width: body.width

                            Label {
                                width: parent.width
                                visible: entry.heads && window.sectionShown(entry.field.section)
                                topPadding: 28
                                bottomPadding: 8
                                text: window.sectionLabel(entry.field.section)
                                font.pixelSize: Theme.titleSize
                                font.weight: Theme.weightSemiBold
                            }

                            FieldRow {
                                id: fieldRow

                                width: parent.width
                                field: entry.field
                                marked: window.markedKey === entry.field.key
                                dropping: entry.field.drop === true ? fileDrop.fileName : ""
                                open: window.foldOpen(entry.field)
                                visible: window.shown(entry.field)
                                choicesOf: (key, all) => window.hardware.choices(key, all)
                                onEdited: (key, value) => window.hardware.setValue(key, value)
                                onActed: (key, action) => window.act(key, action)
                                onToggled: window.toggleFold(entry.field)
                                onSentTo: key => window.goTo(key)
                            }
                        }
                    }

                    Label {
                        width: parent.width
                        topPadding: 28
                        visible: window.needle !== "" && !window.hardware.sections.some(s => window.sectionShown(s.key))
                        text: qsTr("Nothing matches \"%1\"").arg(window.search.trim())
                        color: Theme.fg3
                    }
                }
            }
        }
    }

    FormDialog {
        id: formDialog
    }

    Dialog {
        id: discardAsk

        title: qsTr("Discard the new machine?")
        text: qsTr("%1 has not been made yet. What was chosen for it will be forgotten.").arg(window.hardware.machineName)
        buttons: [
            Button {
                kind: "quiet"
                text: qsTr("Discard it")
                onClicked: {
                    window.discarding = true
                    discardAsk.close()
                    window.close()
                }
            },
            Button {
                kind: "primary"
                text: qsTr("Keep choosing")
                onClicked: discardAsk.close()
            }
        ]
    }

    Dialog {
        id: failure

        buttons: [
            Button {
                kind: "primary"
                text: qsTr("OK")
                onClicked: failure.close()
            }
        ]
    }
}
