// A form of options the emulator names, such as the Vérité's developer ones:
// a row for each field in the order given, a tick box with its state in
// words or a number with its range beside it. Defaults puts every field
// back and stays in the dialog; Done hands the values over. The machine
// keeps running meanwhile.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Dialog {
    id: root

    // { name, text, kind, value, standard } each, kind "check" or "number";
    // a number also has from, to and decimals, and may have a unit and the
    // words zero stands for
    property var fields: []
    // Takes the values by the fields' names
    property var apply: null
    // The values as the form has them, by name
    property var values: ({})

    readonly property bool valid: fields.every(field => field.kind !== "number" || inRange(field, values[field.name]))

    // The values were put back, so the number fields show them again
    signal valuesReset

    // Opens the form on fields, for apply to take
    function ask(title, fields, apply) {
        root.title = title
        root.fields = fields
        root.apply = apply
        open()
    }

    function reset(standard) {
        const reset = {}
        for (const field of fields)
            reset[field.name] = standard ? field.standard : field.value
        values = reset
        valuesReset()
    }

    function set(name, value) {
        const changed = Object.assign({}, values)
        changed[name] = value
        values = changed
    }

    function inRange(field, value) {
        return value !== undefined && !isNaN(value) && value >= field.from && value <= field.to
    }

    // A number as its field shows it; zero is empty where it stands for words
    function shown(field, value) {
        return field.zeroText && Number(value) === 0 ? "" : Number(value).toFixed(field.decimals)
    }

    function read(field, text) {
        if (text === "")
            return field.zeroText ? 0 : NaN
        return Number(text.replace(",", "."))
    }

    function done() {
        if (!valid)
            return
        close()
        if (apply)
            apply(values)
    }

    width: 440
    onAboutToShow: reset(false)

    Column {
        id: rows

        Layout.fillWidth: true
        spacing: 8

        Repeater {
            model: root.fields

            delegate: RowLayout {
                id: row

                required property var modelData

                width: rows.width
                spacing: 10

                Label {
                    Layout.fillWidth: true
                    text: row.modelData.text
                    // Whole, over two lines where it is long
                    wrapMode: Text.WordWrap
                    elide: Text.ElideNone
                }

                CheckBox {
                    visible: row.modelData.kind === "check"
                    checked: root.values[row.modelData.name] === true
                    text: checked ? qsTr("On") : qsTr("Off")
                    Accessible.name: row.modelData.text
                    onToggled: root.set(row.modelData.name, checked)
                }

                TextField {
                    id: number

                    // Not bound to the value, which would rewrite it while typing
                    function refresh() {
                        if (row.modelData.kind === "number")
                            text = root.shown(row.modelData, root.values[row.modelData.name])
                    }

                    visible: row.modelData.kind === "number"
                    // Room for the words zero stands for, beside the unit
                    Layout.preferredWidth: Math.max(110, Math.ceil(placeholder.advanceWidth) + leftPadding + rightPadding + 2)
                    Component.onCompleted: refresh()
                    placeholderText: row.modelData.zeroText || ""
                    unit: row.modelData.unit || ""
                    inputMethodHints: row.modelData.decimals > 0 ? Qt.ImhFormattedNumbersOnly : Qt.ImhDigitsOnly
                    validator: RegularExpressionValidator {
                        regularExpression: row.modelData.decimals > 0 ? /\d{0,7}([.,]\d?)?/ : /\d{0,7}/
                    }
                    Accessible.name: row.modelData.text
                    onTextEdited: root.set(row.modelData.name, root.read(row.modelData, text))
                    onAccepted: root.done()

                    TextMetrics {
                        id: placeholder

                        font: number.font
                        text: number.placeholderText
                    }

                    Connections {
                        target: root

                        function onValuesReset() {
                            number.refresh()
                        }
                    }
                }

                Label {
                    visible: row.modelData.kind === "number"
                    Layout.preferredWidth: 84
                    text: qsTr("%1 to %2").arg(row.modelData.from).arg(row.modelData.to)
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }
            }
        }
    }

    footerStart: [
        Button {
            kind: "quiet"
            text: qsTr("Defaults")
            onClicked: root.reset(true)
        }
    ]

    buttons: [
        Button {
            kind: "quiet"
            text: qsTr("Cancel")
            onClicked: root.close()
        },
        Button {
            kind: "primary"
            text: qsTr("Done")
            enabled: root.valid
            onClicked: root.done()
        }
    ]
}
