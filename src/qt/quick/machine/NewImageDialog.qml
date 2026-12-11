// The dialog that makes a new blank image and puts it in the drive: a name
// with a sensible default, the size, then at most one expert choice, as the
// devices' imageForm describes them. Big images show how far they are and
// can be cancelled until done.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui
import "../Entries.js" as Entries

Dialog {
    id: root

    property Devices devices: null
    // Asks for a place to save the image in, as DeviceStrip's filePicker
    property var filePicker: null
    property int row: -1
    property string entry: ""
    property var form: ({})
    property var values: ({})

    readonly property bool making: devices ? devices.making : false
    readonly property var fields: form.fields || []
    readonly property bool ready: fields.every(field => field.kind !== "name" || String(values[field.id] || "").trim() !== "")

    function openFor(devices, row, entry) {
        root.devices = devices
        root.row = row
        root.entry = entry
        form = devices.imageForm(row, entry)
        const start = {}
        for (const field of form.fields || [])
            start[field.id] = field.value
        values = start
        open()
    }

    function set(id, value) {
        const next = Object.assign({}, values)
        next[id] = value
        values = next
    }

    function fieldEnabled(field) {
        return !field.enabledWhen || values[field.enabledWhen.field] === field.enabledWhen.value
    }

    function create() {
        if (ready && !making)
            devices.makeImage(row, entry, values)
    }

    function cancel() {
        if (making)
            devices.cancelMaking()
        else
            close()
    }

    title: form.title || ""
    text: form.text || ""
    width: 420
    // Esc cancels; while making, the Cancel button stops it
    closePolicy: making ? T.Popup.NoAutoClose : T.Popup.CloseOnEscape

    Connections {
        target: root.devices

        function onMade(ok) {
            if (ok && root.opened)
                root.close()
        }

        // A name already taken: replace that file once the user says so
        function onImageExists(name) {
            if (!root.visible)
                return
            replacing.title = qsTr("%1 is already there").arg(name)
            replacing.open()
        }
    }

    // Over the dialog, in the window's overlay as every dialog is
    ConfirmDialog {
        id: replacing

        text: qsTr("The new image takes its place, and what is in it now is lost.")
        action: qsTr("Replace")
        canStopAsking: false
        onConfirmed: root.devices.makeImage(root.row, root.entry, Object.assign({}, root.values, { "replace": true }))
    }

    Column {
        id: fieldColumn

        Layout.fillWidth: true
        spacing: 12

        Repeater {
            model: root.fields

            delegate: Row {
                id: fieldRow

                required property var modelData
                readonly property var field: modelData

                width: fieldColumn.width
                spacing: 8
                enabled: root.fieldEnabled(field) && !root.making
                opacity: enabled || root.making ? 1 : Theme.disabledOpacity

                Label {
                    width: 128
                    height: Theme.controlHeight
                    verticalAlignment: Text.AlignVCenter
                    text: fieldRow.field.kind === "check" ? "" : fieldRow.field.label || ""
                    color: Theme.fg2
                }

                Column {
                    width: parent.width - 136
                    spacing: 4

                    Loader {
                        width: parent.width
                        sourceComponent: fieldRow.field.kind === "name" ? nameField
                                       : fieldRow.field.kind === "pick" ? pickField
                                       : fieldRow.field.kind === "segmented" ? segmentedField
                                       : fieldRow.field.kind === "number" ? numberField
                                       : fieldRow.field.kind === "check" ? checkField : textField
                        property var field: fieldRow.field
                    }

                    Row {
                        width: parent.width
                        spacing: 4
                        visible: (fieldRow.field.help || "") !== "" || fieldRow.field.kind === "name"

                        Label {
                            width: Math.min(implicitWidth, parent.width - (place.visible ? place.width + 4 : 0))
                            text: fieldRow.field.help || ""
                            color: Theme.fg3
                            font.pixelSize: Theme.smallSize
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                        }

                        LinkButton {
                            id: place

                            visible: fieldRow.field.kind === "name" && root.filePicker !== null
                            text: qsTr("Choose another place…")
                            onClicked: root.filePicker.open({ "mode": "save", "title": root.title,
                                                              "filters": fieldRow.field.filters || [],
                                                              "name": root.values[fieldRow.field.id] },
                                                            file => root.set(fieldRow.field.id, String(file)))
                        }
                    }
                }
            }
        }

        Column {
            width: parent.width
            spacing: 6
            visible: root.making

            Row {
                width: parent.width

                Label {
                    width: parent.width / 2
                    text: qsTr("Writing the image")
                    color: Theme.fg2
                }

                Label {
                    width: parent.width / 2
                    horizontalAlignment: Text.AlignRight
                    text: root.devices ? root.devices.makingText : ""
                    color: Theme.fg3
                    font.pixelSize: Theme.smallSize
                }
            }

            ProgressBar {
                width: parent.width
                value: root.devices ? root.devices.makingProgress : -1
            }
        }
    }

    // Each field's control; it reads its field from the Loader that holds it

    Component {
        id: nameField

        TextField {
            id: nameBox

            readonly property var field: parent ? parent.field : ({})

            font.family: Theme.mono
            text: String(root.values[nameBox.field.id] || "")
            onTextEdited: root.set(nameBox.field.id, text)
            onAccepted: root.create()
        }
    }

    Component {
        id: pickField

        Pick {
            id: pickBox

            readonly property var field: parent ? parent.field : ({})

            model: pickBox.field.options || []
            searchable: false
            currentIndex: (pickBox.field.options || []).findIndex(option => option.value === root.values[pickBox.field.id])
            onActivated: index => root.set(pickBox.field.id, pickBox.field.options[index].value)
        }
    }

    Component {
        id: segmentedField

        Segmented {
            id: segmentedBox

            readonly property var field: parent ? parent.field : ({})

            model: segmentedBox.field.options || []
            currentIndex: Math.max(0, (segmentedBox.field.options || []).findIndex(option => option.value === root.values[segmentedBox.field.id]))
            onActivated: index => root.set(segmentedBox.field.id, segmentedBox.field.options[index].value)
        }
    }

    Component {
        id: numberField

        Row {
            id: numberBox

            readonly property var field: parent ? parent.field : ({})

            spacing: 8

            Pick {
                visible: Entries.count(numberBox.field.options) > 0
                width: 150
                model: numberBox.field.options || []
                searchable: false
                currentIndex: (numberBox.field.options || []).findIndex(option => option.value === Number(root.values[numberBox.field.id]))
                onActivated: index => root.set(numberBox.field.id, numberBox.field.options[index].value)
            }

            TextField {
                width: 90
                text: String(root.values[numberBox.field.id])
                validator: IntValidator {
                    bottom: numberBox.field.min || 0
                    top: numberBox.field.max || 2147483647
                }
                onTextEdited: if (acceptableInput) root.set(numberBox.field.id, Number(text))
            }

            Label {
                height: Theme.controlHeight
                verticalAlignment: Text.AlignVCenter
                text: numberBox.field.suffix || ""
                color: Theme.fg2
            }
        }
    }

    Component {
        id: checkField

        CheckBox {
            id: checkBox

            readonly property var field: parent ? parent.field : ({})

            text: checkBox.field.label || ""
            checked: root.values[checkBox.field.id] === true
            onToggled: root.set(checkBox.field.id, checked)
        }
    }

    Component {
        id: textField

        Label {
            id: textBox

            readonly property var field: parent ? parent.field : ({})

            height: Theme.controlHeight
            verticalAlignment: Text.AlignVCenter
            text: String(root.values[textBox.field.id] || "")
        }
    }

    buttons: [
        Button {
            kind: "quiet"
            text: qsTr("Cancel")
            onClicked: root.cancel()
        },
        Button {
            kind: "primary"
            text: root.making ? qsTr("Creating…") : root.form.action || qsTr("Create and insert")
            enabled: root.ready && !root.making
            onClicked: root.create()
        }
    ]
}
