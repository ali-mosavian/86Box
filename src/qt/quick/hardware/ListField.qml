// A list field as a table edited in place: one row per entry, a cell per
// column (text, number, choice or check, which may be half ticked), × to
// remove with a few seconds to take it back, and Add, which puts a new row
// at the end with its first cell ready to type in. A text cell that can
// hold a file has Choose… on the rows whose kind takes one. The joystick,
// port forwarding, TV, radio and PCI passthrough lists use it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

ColumnLayout {
    id: root

    property var field: ({})

    readonly property var columns: field.columns || []
    readonly property var rows: field.value || []
    readonly property bool editable: field.enabled !== false
    // The last row taken out, while it can still come back
    property var removed: null
    property int removedAt: -1
    // A row added, whose first cell takes the focus once it shows
    property int focusRow: -1
    readonly property bool removable: editable && field.fixedRows !== true
    // Columns wider than the list together shrink alike to fit it, beside
    // the remove button
    readonly property real wanted: columns.reduce((sum, column) => sum + (column.width || 140), 0)
    readonly property real room: width - 8 * Math.max(0, columns.length - 1) - (removable ? 40 : 0)
    readonly property real shrink: wanted > room && room > 0 ? room / wanted : 1

    function widthOf(column) {
        return Math.floor((column.width || 140) * shrink)
    }

    // What Choose… picks in a column's cell of a row: a file or folder with
    // its kinds, chosen by another cell of the row (choose.by and its
    // modes), or by the column alone; null when the row takes no file
    function pickingOf(column, row) {
        const choose = column.choose
        if (!choose || row < 0 || row >= rows.length)
            return null
        const how = choose.by !== undefined ? (choose.modes || {})[String(rows[row][choose.by])] : choose
        return how ? Object.assign({ label: column.label || "", value: rows[row][column.key], folder: root.field.folder }, how) : null
    }

    // A text cell's placeholder: one by another cell of the row
    // (placeholders.by and its texts), else the column's own
    function placeholderOf(column, row) {
        const by = column.placeholders
        if (by && row >= 0 && row < rows.length) {
            const text = (by.texts || {})[String(rows[row][by.by])]
            if (text !== undefined)
                return text
        }
        return column.placeholder || ""
    }

    signal edited(var value)
    signal acted(string action)

    function change(row, key, value) {
        const next = rows.map(r => Object.assign({}, r))
        next[row][key] = value
        edited(next)
    }

    function remove(row) {
        removed = rows[row]
        removedAt = row
        undoTimer.restart()
        edited(rows.filter((r, i) => i !== row))
    }

    function undoRemove() {
        const next = rows.slice()
        next.splice(Math.min(removedAt, next.length), 0, removed)
        removed = null
        edited(next)
    }

    function add() {
        const row = {}
        for (const column of columns)
            row[column.key] = column.byDefault !== undefined ? column.byDefault : (column.kind === "check" ? false : column.kind === "number" ? 0 : "")
        focusRow = rows.length
        edited(rows.concat([row]))
    }

    spacing: 0

    Timer {
        id: undoTimer

        interval: 5000
        onTriggered: root.removed = null
    }

    // Column heads, over rows only: an empty list says what it is for
    Row {
        Layout.fillWidth: true
        Layout.bottomMargin: 4
        spacing: 8
        visible: root.columns.length > 1 && root.rows.length > 0

        Repeater {
            model: root.columns

            delegate: Label {
                required property var modelData

                width: root.widthOf(modelData)
                text: modelData.label || ""
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }
        }
    }

    Column {
        Layout.fillWidth: true

        Repeater {
            model: root.rows.length

            delegate: Rectangle {
                id: line

                required property int index

                width: parent.width
                implicitHeight: 44
                color: "transparent"

                Rectangle {
                    width: parent.width
                    height: 1
                    color: Theme.line
                }

                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 8

                    Repeater {
                        model: root.columns

                        delegate: Loader {
                            id: cell

                            required property var modelData
                            required property int index
                            readonly property var value: root.rows[line.index][modelData.key]

                            width: root.widthOf(modelData)
                            // Short cells, as tick boxes, on the row's middle
                            anchors.verticalCenter: parent.verticalCenter
                            sourceComponent: modelData.kind === "check" ? checkCell : modelData.kind === "choice" ? choiceCell : textCell
                        }
                    }
                }

                Button {
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.removable
                    kind: "quiet"
                    size: "small"
                    iconName: "x"
                    Accessible.name: qsTr("Remove")
                    onClicked: root.remove(line.index)
                }

                Component {
                    id: textCell

                    RowLayout {
                        id: textRow

                        readonly property Item cell: parent
                        readonly property var column: cell ? cell.modelData : ({})
                        readonly property var picking: root.pickingOf(column, line.index)

                        spacing: 6

                        TextField {
                            readonly property string shown: textRow.cell && textRow.cell.value !== undefined ? String(textRow.cell.value) : ""

                            Layout.fillWidth: true
                            enabled: root.editable && textRow.column.enabled !== false
                            text: shown
                            placeholderText: root.placeholderOf(textRow.column, line.index)
                            font.family: textRow.column.mono ? Theme.mono : Theme.sans
                            validator: textRow.column.kind === "number" ? whole : null
                            Component.onCompleted: if (root.focusRow === line.index && textRow.cell.index === 0) {
                                forceActiveFocus()
                                root.focusRow = -1
                            }
                            onEditingFinished: if (text !== shown && acceptableInput)
                                root.change(line.index, textRow.column.key, textRow.column.kind === "number" ? Number(text) : text)

                            IntValidator {
                                id: whole

                                bottom: textRow.column.min !== undefined ? textRow.column.min : 0
                                top: textRow.column.max !== undefined ? textRow.column.max : 2147483647
                            }
                        }

                        Button {
                            visible: textRow.picking !== null
                            enabled: root.editable && textRow.column.enabled !== false
                            text: qsTr("Choose…")
                            onClicked: picker.active = true

                            // The system's dialog, loaded when asked, as
                            // FieldControl's file field does
                            Loader {
                                id: picker

                                objectName: "picker"
                                active: false
                                source: "FilePicker.qml"
                                onLoaded: {
                                    item.field = textRow.picking
                                    item.chosen.connect(file => root.change(line.index, textRow.column.key, file))
                                    item.closed.connect(() => picker.active = false)
                                    item.open()
                                }
                                onStatusChanged: if (status === Loader.Error)
                                    active = false
                            }
                        }
                    }
                }

                Component {
                    id: choiceCell

                    Pick {
                        readonly property var column: parent ? parent.modelData : ({})

                        popupWidth: 280
                        enabled: root.editable && column.enabled !== false
                        model: column.choices || []
                        searchable: (column.choices || []).length > 8
                        currentIndex: {
                            const list = column.choices || []
                            for (let i = 0; i < list.length; i++) {
                                if (list[i].value == parent.value)
                                    return i
                            }
                            return -1
                        }
                        onActivated: index => root.change(line.index, column.key, model[index].value)
                    }
                }

                Component {
                    id: checkCell

                    CheckBox {
                        readonly property var column: parent ? parent.modelData : ({})
                        readonly property var cellValue: parent ? parent.value : false

                        enabled: root.editable && column.enabled !== false
                        // "partial": taken along with another row, as a
                        // device of a group passed through; a click ticks it
                        checkState: cellValue === "partial" ? Qt.PartiallyChecked : cellValue === true ? Qt.Checked : Qt.Unchecked
                        onToggled: root.change(line.index, column.key, checked)
                    }
                }
            }
        }
    }

    Label {
        Layout.fillWidth: true
        Layout.topMargin: 8
        visible: root.rows.length === 0
        text: root.field.empty || qsTr("Nothing here yet.")
        color: Theme.fg3
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: 10
        spacing: 12

        Button {
            visible: root.editable && root.field.fixedRows !== true
            text: root.field.addText || qsTr("Add")
            iconName: "plus"
            onClicked: root.add()
        }

        Label {
            visible: root.removed !== null
            text: qsTr("Removed.")
            color: Theme.fg3
        }

        LinkButton {
            visible: root.removed !== null
            text: qsTr("Undo")
            onClicked: root.undoRemove()
        }

        Item {
            Layout.fillWidth: true
        }
    }
}
