// The library as a table: a row per machine with its parts in columns, sorted
// by any column, and check boxes to act on several machines at once. Keys:
// arrows move, Shift with them checks a range, Space checks the row, Ctrl+A
// checks every row and Escape clears the checks. One of LibraryWindow's two
// views, with MachineList.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui
import "MachineStates.js" as MachineStates

FocusScope {
    id: root

    required property Library library
    // The machine of the row the keys are on: the window's picked machine
    property string currentId: ""
    // The machines shown, as MachineFilter has it, and what its segments
    // after All show
    property int shownState: MachineStates.all
    readonly property alias shownStates: filter.states
    property string view: "table"
    // The columns shown besides the name, by key
    property var shownKeys: ["status", "processor", "memory", "graphics", "sound", "disk", "lastUsed"]
    // The column the rows are sorted by, by key
    property string sortedBy: "lastUsed"
    property bool sortDescending: true
    // The checked machines, by id
    property var checkedIds: []

    // The user moved to a row, opened a machine with a double click, asked
    // for its menu with a right click (at a point in the window), or picked
    // what to show
    signal currentPicked(string id)
    signal opened(string id)
    signal menuRequested(string id, point at)
    signal shownStatePicked(int shownState)
    signal viewPicked(string view)
    // The user asked to remove the checked machines; the window asks first
    signal removeRequested(var ids)

    // Every column: its key, title and the role, and entry of it, it sorts by
    readonly property var columns: [
        { key: "name", title: qsTr("Name"), sortRole: "name" },
        { key: "status", title: qsTr("Status"), sortRole: "status" },
        { key: "board", title: qsTr("Board"), sortRole: "parts", entry: "board" },
        { key: "processor", title: qsTr("Processor"), sortRole: "parts", entry: "processor" },
        { key: "memory", title: qsTr("Memory"), sortRole: "memorySize" },
        { key: "graphics", title: qsTr("Graphics"), sortRole: "parts", entry: "graphics" },
        { key: "sound", title: qsTr("Sound"), sortRole: "parts", entry: "sound" },
        { key: "network", title: qsTr("Network"), sortRole: "parts", entry: "network" },
        { key: "disk", title: qsTr("Disk"), sortRole: "diskSize", alignRight: true },
        { key: "lastUsed", title: qsTr("Last used"), sortRole: "lastUsed" },
    ]
    readonly property var shownColumns: columns.filter(column => column.key === "name" || shownKeys.indexOf(column.key) >= 0)
    readonly property var sortColumn: columns.find(column => column.key === sortedBy) ?? columns[0]

    // The room the check boxes take, and each column's room around its text
    readonly property int checkWidth: 40
    readonly property int cellPadding: 12
    // Each shown column's natural width: its widest cell or its title
    property var naturalWidths: ({})
    readonly property real naturalWidth: shownColumns.reduce((sum, column) => sum + (naturalWidths[column.key] || 0), checkWidth)

    // Short of room, a column gives up its width down to this, eliding its
    // text, before the table scrolls sideways
    readonly property int narrowest: 140
    readonly property real narrowestWidth: shownColumns.reduce((sum, column) => sum + Math.min(naturalWidths[column.key] || 0, narrowest), checkWidth)

    // A column's width: its natural width with a share of the room the
    // table has over, as wide as it is; short of room, less a share of the
    // shortfall, as much as it is wider than the narrowest
    function columnWidth(key) {
        const natural = naturalWidths[key] || 0
        const room = scroller.width - checkWidth
        const total = naturalWidth - checkWidth
        if (room >= total)
            return natural + (room - total) * natural / Math.max(1, total)

        const excess = shownColumns.reduce((sum, column) => sum + Math.max(0, (naturalWidths[column.key] || 0) - narrowest), 0)
        const shortfall = Math.min(total - room, excess)
        return natural - (excess > 0 ? shortfall * Math.max(0, natural - narrowest) / excess : 0)
    }

    function measure() {
        const widths = {}
        for (const column of shownColumns)
            widths[column.key] = header.titleWidth(column.key)
        for (let row = 0; row < rows.count; row++) {
            const item = rows.itemAt(row)
            if (item)
                for (const column of shownColumns)
                    widths[column.key] = Math.max(widths[column.key], item.cellWidth(column.key))
        }
        naturalWidths = widths
    }

    function sortBy(key) {
        if (key === sortedBy) {
            sortDescending = !sortDescending
            return
        }
        sortedBy = key
        // The newest first; everything else from the start of the alphabet
        sortDescending = key === "lastUsed"
    }

    function showColumn(key, shown) {
        shownKeys = shown ? shownKeys.concat([key]) : shownKeys.filter(other => other !== key)
    }

    // Checks

    function isChecked(id) {
        return checkedIds.indexOf(id) >= 0
    }

    function idsOfRows(from, to) {
        const ids = []
        for (let row = Math.min(from, to); row <= Math.max(from, to); row++)
            ids.push(shown.get(row, "id"))
        return ids
    }

    function toggle(id) {
        checkedIds = isChecked(id) ? checkedIds.filter(other => other !== id) : checkedIds.concat([id])
    }

    function checkAll() {
        checkedIds = shown.count > 0 ? idsOfRows(0, shown.count - 1) : []
    }

    function clearChecks() {
        checkedIds = []
    }

    // The checked machines that are off, to start or remove
    function checkedOff() {
        return checkedIds.filter(id => shown.get(shown.indexOf("id", id), "status") === Library.Off)
    }

    // The range Shift with the arrows checks: the machine it started on,
    // what was checked before it, and the checks and row it left. It goes on
    // while nothing else changed those.
    property var range: null

    // Moves the keys' row; extending a range, the rows from where it started
    // are checked, besides what was checked before it
    function move(step, extend) {
        if (shown.count === 0)
            return
        const from = shown.indexOf("id", currentId)
        const to = from < 0 ? 0 : Math.max(0, Math.min(shown.count - 1, from + step))
        const toId = shown.get(to, "id")
        if (extend) {
            const goesOn = range !== null && range.checks === checkedIds && range.endId === currentId
                           && shown.indexOf("id", range.startId) >= 0
            const startId = goesOn ? range.startId : shown.get(Math.max(from, 0), "id")
            const before = goesOn ? range.before : checkedIds
            checkedIds = before.concat(idsOfRows(shown.indexOf("id", startId), to).filter(id => before.indexOf(id) < 0))
            range = { startId: startId, before: before, checks: checkedIds, endId: toId }
        }
        currentPicked(toId)
        scroller.reveal(to)
    }

    Keys.onPressed: event => {
        if (finder.take(event)) {
            // A letter of a name to jump to
        } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
            root.move(event.key === Qt.Key_Up ? -1 : 1, (event.modifiers & Qt.ShiftModifier) !== 0)
        } else if (event.key === Qt.Key_Space && root.currentId !== "") {
            root.toggle(root.currentId)
        } else if (event.matches(StandardKey.SelectAll)) {
            root.checkAll()
        } else if (event.key === Qt.Key_Escape && root.checkedIds.length > 0) {
            root.clearChecks()
        } else {
            return
        }
        event.accepted = true
    }

    SortFilterModel {
        id: shown

        sourceModel: root.library.machines
        filterRoleName: MachineStates.filterRole(root.shownState)
        filterValue: MachineStates.filterValue(root.shownState)
        sortRoleName: root.sortColumn.sortRole
        sortKey: root.sortColumn.entry ?? ""
        descending: root.sortDescending

        // Checks stay only on the machines shown
        onCountChanged: root.checkedIds = root.checkedIds.filter(id => shown.indexOf("id", id) >= 0)
    }

    // Widths follow what the cells hold
    Connections {
        target: shown

        function onDataChanged() {
            Qt.callLater(root.measure)
        }

        function onLayoutChanged() {
            Qt.callLater(root.measure)
        }
    }

    onShownColumnsChanged: Qt.callLater(measure)

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 10
            Layout.bottomMargin: 10
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            spacing: 8

            MachineFilter {
                id: filter

                library: root.library
                shownState: root.shownState
                onPicked: shownState => root.shownStatePicked(shownState)
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                id: columnsButton

                kind: "quiet"
                size: "small"
                text: qsTr("Columns")
                trailingIconName: "down"
                onClicked: columnsMenu.popup(columnsButton, 0, columnsButton.height)

                Menu {
                    id: columnsMenu

                    Instantiator {
                        model: root.columns.filter(column => column.key !== "name")
                        onObjectAdded: (index, object) => columnsMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => columnsMenu.removeItem(object)

                        delegate: MenuItem {
                            required property var modelData

                            text: modelData.title
                            checkable: true
                            ticked: root.shownKeys.indexOf(modelData.key) >= 0
                            onTriggered: root.showColumn(modelData.key, !ticked)
                        }
                    }
                }
            }

            ViewToggle {
                view: root.view
                onPicked: view => root.viewPicked(view)
            }
        }

        // The titles, following the rows sideways
        Item {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            implicitHeight: header.height
            clip: true

            Row {
                id: header

                // The room a column's title takes, with its sort arrow
                function titleWidth(key) {
                    const item = titles.itemAt(root.shownColumns.findIndex(column => column.key === key))
                    return item ? item.implicitWidth : 0
                }

                x: -scroller.contentX
                height: 34

                Item {
                    width: root.checkWidth
                    height: parent.height

                    CheckBox {
                        anchors.centerIn: parent
                        checkable: false
                        // The table has the keys: Ctrl+A and Escape do this
                        focusPolicy: Qt.NoFocus
                        checkState: root.checkedIds.length === 0 ? Qt.Unchecked
                                  : root.checkedIds.length === shown.count ? Qt.Checked : Qt.PartiallyChecked
                        Accessible.name: qsTr("Select all")
                        onClicked: {
                            root.forceActiveFocus()
                            root.checkedIds.length === shown.count ? root.clearChecks() : root.checkAll()
                        }
                    }
                }

                Repeater {
                    id: titles

                    model: root.shownColumns

                    delegate: Item {
                        id: title

                        required property var modelData
                        readonly property bool sorted: modelData.key === root.sortedBy

                        width: root.columnWidth(modelData.key)
                        height: header.height
                        implicitWidth: titleRow.implicitWidth + 2 * root.cellPadding

                        Accessible.role: Accessible.ColumnHeader
                        Accessible.name: modelData.title

                        Row {
                            id: titleRow

                            x: title.modelData.alignRight ? title.width - width - root.cellPadding : root.cellPadding
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 4

                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: title.modelData.title
                                font.pixelSize: Theme.smallSize
                                font.weight: Theme.weightMedium
                                color: title.sorted || titleHover.hovered ? Theme.fg : Theme.fg3
                            }

                            // Keeps its room when not sorted, so titles keep their place
                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                name: "down"
                                small: true
                                opacity: title.sorted ? 1 : 0
                                rotation: root.sortDescending ? 0 : 180
                                color: Theme.fg
                            }
                        }

                        HoverHandler {
                            id: titleHover

                            cursorShape: Qt.PointingHandCursor
                        }

                        TapHandler {
                            onTapped: root.sortBy(title.modelData.key)
                        }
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

        Flickable {
            id: scroller

            // Scrolls so a row shows whole
            function reveal(row) {
                const top = row * rowHeight
                if (top < contentY)
                    contentY = top
                else if (top + rowHeight > contentY + height)
                    contentY = top + rowHeight - height
            }

            readonly property int rowHeight: 41

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 16
            clip: true
            contentWidth: body.width
            contentHeight: body.height
            boundsBehavior: Flickable.StopAtBounds

            Accessible.role: Accessible.Table
            Accessible.name: qsTr("Machines")

            Column {
                id: body

                width: Math.max(scroller.width, root.narrowestWidth)

                Repeater {
                    id: rows

                    model: shown
                    onItemAdded: Qt.callLater(root.measure)
                    onItemRemoved: Qt.callLater(root.measure)

                    delegate: Rectangle {
                        id: row

                        required property int index
                        required property string id
                        required property string name
                        required property int status
                        required property string problem
                        required property var lastUsed
                        required property url picture
                        required property bool favourite
                        required property var parts
                        required property var diskSize

                        readonly property bool checked: root.checkedIds.indexOf(id) >= 0
                        readonly property bool current: id === root.currentId

                        // A click anywhere in the row makes it the keys' row
                        function pick() {
                            root.forceActiveFocus()
                            root.currentPicked(row.id)
                        }

                        // The room a column's cell takes
                        function cellWidth(key) {
                            const item = cells.itemAt(root.shownColumns.findIndex(column => column.key === key))
                            return item ? item.implicitWidth : 0
                        }

                        width: body.width
                        height: scroller.rowHeight
                        color: checked ? Theme.sel : rowHover.hovered ? Theme.hover : "transparent"

                        Accessible.role: Accessible.Row
                        Accessible.name: name
                        Accessible.selected: checked

                        HoverHandler {
                            id: rowHover
                        }

                        TapHandler {
                            onTapped: row.pick()
                            onDoubleTapped: root.opened(row.id)
                        }

                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: eventPoint => {
                                row.pick()
                                root.menuRequested(row.id, eventPoint.scenePosition)
                            }
                        }

                        Row {
                            id: cellRow

                            height: parent.height - 1

                            Item {
                                width: root.checkWidth
                                height: parent.height

                                CheckBox {
                                    anchors.centerIn: parent
                                    checkable: false
                                    // The table has the keys: Space does this
                                    focusPolicy: Qt.NoFocus
                                    checkState: row.checked ? Qt.Checked : Qt.Unchecked
                                    Accessible.name: qsTr("Select %1").arg(row.name)
                                    onClicked: {
                                        row.pick()
                                        root.toggle(row.id)
                                    }
                                }
                            }

                            Repeater {
                                id: cells

                                model: root.shownColumns

                                // A cell shows the face its column needs: the
                                // name with its picture, the state, or text
                                delegate: Item {
                                    id: cell

                                    required property var modelData
                                    readonly property string key: modelData.key
                                    readonly property Item face: key === "name" ? nameFace : key === "status" ? statusFace : textFace

                                    width: root.columnWidth(key)
                                    // Not parent: the Repeater takes it away as the row goes
                                    height: cellRow.height
                                    implicitWidth: face.implicitWidth + 2 * root.cellPadding

                                    RowLayout {
                                        id: nameFace

                                        x: root.cellPadding
                                        width: parent.width - 2 * root.cellPadding
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: cell.face === this
                                        spacing: 10

                                        PictureTile {
                                            Layout.preferredWidth: 40
                                            Layout.preferredHeight: 30
                                            source: nameFace.visible ? row.picture : ""
                                            radius: 3
                                            iconSize: 12
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            Layout.maximumWidth: Math.ceil(implicitWidth)
                                            text: row.name
                                            font.weight: Theme.weightSemiBold
                                        }

                                        FavouriteMark {
                                            visible: row.favourite
                                        }

                                        Item {
                                            Layout.fillWidth: true
                                        }
                                    }

                                    MachineStatus {
                                        id: statusFace

                                        x: root.cellPadding
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: cell.face === this
                                        status: row.status
                                        problem: row.problem
                                        offText: qsTr("Off")
                                        neutralColor: row.checked ? Theme.fg2 : Theme.fg3
                                    }

                                    // A part's value, the disks' size, or when it was last used
                                    Label {
                                        id: textFace

                                        x: root.cellPadding
                                        width: parent.width - 2 * root.cellPadding
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: cell.face === this
                                        mono: cell.key === "disk"
                                        horizontalAlignment: cell.modelData.alignRight ? Text.AlignRight : Text.AlignLeft
                                        font.pixelSize: cell.key === "disk" ? Theme.smallSize : Theme.textSize
                                        color: cell.key === "lastUsed" ? (row.checked ? Theme.fg2 : Theme.fg3) : Theme.fg
                                        text: cell.key === "disk" ? (row.diskSize > 0 ? Format.bytes(row.diskSize) : qsTr("None"))
                                            : cell.key === "lastUsed" ? Format.ago(row.lastUsed)
                                            : (row.parts || {})[cell.key] ?? ""
                                    }
                                }
                            }
                        }

                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: 1
                            color: Theme.line
                        }

                        // The keys' row, while the table has the keys
                        Rectangle {
                            anchors.fill: parent
                            visible: row.current && root.activeFocus
                            color: "transparent"
                            border.width: Theme.focusWidth
                            border.color: Theme.accent
                        }
                    }
                }
            }
        }
    }

    // What to do with the checked machines, floating over the table
    Item {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        width: Math.min(actions.implicitWidth + 24, parent.width - 32)
        height: actions.implicitHeight + 16
        visible: root.checkedIds.length > 0

        Accessible.role: Accessible.ToolBar
        Accessible.name: qsTr("Actions for the selected machines")

        PopoverFrame {
            anchors.fill: parent
        }

        RowLayout {
            id: actions

            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 8
            spacing: 6

            Label {
                Layout.rightMargin: 6
                text: qsTr("%n selected", "", root.checkedIds.length)
                font.weight: Theme.weightSemiBold
            }

            Button {
                kind: "primary"
                iconName: "play"
                text: qsTr("Start all")
                enabled: root.checkedOff().length > 0
                onClicked: {
                    for (const id of root.checkedOff())
                        root.library.start(id)
                }
            }

            Button {
                iconName: "copy"
                text: qsTr("Duplicate")
                onClicked: {
                    for (const id of root.checkedIds)
                        root.library.create({ machine: id }, false)
                }
            }

            Button {
                danger: true
                text: qsTr("Remove…")
                // Only machines that are off can go
                enabled: root.checkedOff().length === root.checkedIds.length
                onClicked: root.removeRequested(root.checkedIds)
            }

            Row {
                Layout.leftMargin: 6
                spacing: 6

                KeyHint {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Esc"
                }

                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Clear")
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }
            }
        }
    }

    NameFinder {
        id: finder

        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: 20
        anchors.bottomMargin: 4
        machines: shown
        onFound: (id, row) => {
            root.currentPicked(id)
            scroller.reveal(row)
        }
    }
}
