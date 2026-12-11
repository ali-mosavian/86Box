// The control of one field, chosen by its kind (see qt_quick_form.hpp): a pick
// list, a switch, a tick box, a number, a size, a text, a file, tiles, a table
// or an Add button, with the field's action buttons after it. FieldRow puts it
// in the Hardware page's rows and in every form's.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui
import "../Entries.js" as Entries

Item {
    id: root

    property var field: ({})
    // Gives a lazy field's choices when its list opens; all adds those that
    // do not fit
    property var choicesOf: null

    readonly property string kind: field.kind || ""
    readonly property var choices: field.choices || []
    // Two or three short choices are a switch rather than a list
    readonly property bool segmented: kind === "segmented"
        || (kind === "choice" && !field.lazy && choices.length >= 2 && choices.length <= 3
            && choices.every(c => (c.text || "").length <= 12 && c.fits !== false))
    readonly property bool hasControl: control.item !== null && control.active

    // The user changed the value
    signal edited(var value)
    // The user pressed one of the field's buttons
    signal acted(string action)

    function indexOf(list, value) {
        for (let i = 0; i < list.length; i++) {
            if (list[i].value == value)
                return i
        }
        return -1
    }

    implicitWidth: line.implicitWidth
    implicitHeight: line.implicitHeight

    RowLayout {
        id: line

        anchors.fill: parent
        spacing: 8

        Loader {
            id: control

            Layout.fillWidth: root.kind === "list" || root.kind === "tiles"
            active: sourceComponent !== null
            sourceComponent: {
                switch (root.kind) {
                case "choice":
                case "port":
                    return root.segmented ? segmentedControl : pickControl
                case "segmented":
                    return segmentedControl
                case "check":
                    return checkControl
                case "number":
                case "text":
                case "hex":
                case "mac":
                    return textControl
                case "numbers":
                    return numbersControl
                case "size":
                    return sizeControl
                case "file":
                    return fileControl
                case "tiles":
                    return tilesControl
                case "list":
                    return listControl
                case "item":
                    return itemControl
                case "button":
                    return buttonControl
                default:
                    return null
                }
            }
        }

        // Hidden when empty, so it takes no room at the row's edge
        Row {
            visible: (root.field.actions || []).length > 0
            spacing: 8

            Repeater {
                model: root.field.actions || []

                delegate: Button {
                    required property var modelData

                    text: modelData.text
                    enabled: modelData.enabled !== false
                    onClicked: root.acted(modelData.key)
                }
            }
        }
    }

    Component {
        id: pickControl

        Pick {
            id: pick

            property bool showAll: false
            property var lazyChoices: []
            readonly property var all: root.field.lazy ? lazyChoices : root.choices
            readonly property bool anyMisfit: root.field.lazy ? root.field.filtered === true : root.choices.some(c => c.fits === false)

            objectName: "pick"
            enabled: root.field.enabled !== false
            // As wide as every other list, so they end at one edge
            implicitWidth: Math.min(320, Math.max(220, implicitContentWidth + leftPadding + rightPadding))
            model: showAll ? all : all.filter(c => c.fits !== false)
            currentIndex: root.indexOf(model, root.field.value)
            text: root.field.text || currentText
            searchable: all.length > 8
            footerText: anyMisfit && !showAll ? (root.field.fitNote || qsTr("Only those that fit this machine.")) : ""
            footerAction: anyMisfit ? (showAll ? qsTr("Show only those that fit") : qsTr("Show all")) : ""

            onOpening: if (root.field.lazy && root.choicesOf)
                lazyChoices = root.choicesOf(root.field.key, true)
            onActivated: index => root.edited(model[index].value)
            onFooterActionTriggered: showAll = !showAll
        }
    }

    Component {
        id: segmentedControl

        Segmented {
            objectName: "segmented"
            enabled: root.field.enabled !== false
            model: root.choices
            currentIndex: root.indexOf(root.choices, root.field.value)
            onActivated: index => root.edited(root.choices[index].value)
        }
    }

    Component {
        id: checkControl

        CheckBox {
            objectName: "check"
            enabled: root.field.enabled !== false
            checked: root.field.value === true
            text: root.field.checkText || ""
            Accessible.name: root.field.label || ""
            onToggled: root.edited(checked)
        }
    }

    // A number, a text, a hex value or a MAC address, kept on Enter or when
    // the field loses focus
    Component {
        id: textControl

        RowLayout {
            spacing: 6

            TextField {
                id: input

                readonly property bool number: root.kind === "number"
                readonly property string shown: root.field.text !== undefined && !number ? root.field.text
                    : root.field.value !== undefined ? String(root.field.value) : ""

                objectName: root.kind
                Layout.preferredWidth: number ? 110 : root.kind === "hex" ? 90 : root.kind === "mac" ? 150 : 220
                enabled: root.field.enabled !== false
                text: shown
                placeholderText: root.field.placeholder || ""
                font.family: root.field.mono || root.kind === "hex" || root.kind === "mac" ? Theme.mono : Theme.sans
                horizontalAlignment: number ? TextInput.AlignRight : TextInput.AlignLeft
                validator: number ? numbers : root.kind === "hex" ? hexDigits : root.kind === "mac" ? macDigits : null
                inputMethodHints: number ? Qt.ImhDigitsOnly : Qt.ImhNone

                function keep() {
                    if (text === shown)
                        return
                    if (!acceptableInput) {
                        text = shown
                        return
                    }
                    root.edited(number ? Number(text) : text)
                }

                onEditingFinished: keep()
                onShownChanged: text = shown

                IntValidator {
                    id: numbers

                    bottom: root.field.min !== undefined ? root.field.min : -2147483647
                    top: root.field.max !== undefined ? root.field.max : 2147483647
                }

                RegularExpressionValidator {
                    id: hexDigits

                    regularExpression: new RegExp("^[0-9A-Fa-f]{1," + (root.field.digits || 4) + "}$")
                }

                RegularExpressionValidator {
                    id: macDigits

                    regularExpression: /^[0-9A-Fa-f]{2}(:[0-9A-Fa-f]{2}){2}((:[0-9A-Fa-f]{2}){3})?$/
                }
            }

            Label {
                visible: text !== ""
                text: root.kind === "hex" ? "h" : (root.field.unit || "")
                color: Theme.fg3
            }
        }
    }

    // Several numbers in a row, as a disk's cylinders, heads and sectors
    Component {
        id: numbersControl

        Row {
            spacing: 10

            Repeater {
                model: (root.field.value || []).length

                delegate: Row {
                    id: part

                    required property int index

                    spacing: 6

                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: (root.field.labels || [])[part.index] || ""
                        color: Theme.fg3
                    }

                    TextField {
                        width: 76
                        enabled: root.field.enabled !== false
                        text: String(root.field.value[part.index])
                        horizontalAlignment: TextInput.AlignRight
                        validator: IntValidator {
                            bottom: ((root.field.min || [])[part.index]) ?? 0
                            top: ((root.field.max || [])[part.index]) ?? 2147483647
                        }
                        onEditingFinished: {
                            if (!acceptableInput || Number(text) === root.field.value[part.index])
                                return
                            const values = root.field.value.slice()
                            values[part.index] = Number(text)
                            root.edited(values)
                        }
                    }
                }
            }
        }
    }

    // A number in a unit to pick, as a disk's size in MB or GB. The value is
    // in the first unit; units are maps of text and factor.
    Component {
        id: sizeControl

        RowLayout {
            id: size

            property int unit: {
                const units = root.field.units || []
                for (let i = units.length - 1; i > 0; i--) {
                    if ((root.field.value || 0) % units[i].factor === 0)
                        return i
                }
                return 0
            }
            readonly property real factor: ((root.field.units || [])[unit] || { "factor": 1 }).factor

            spacing: 6

            TextField {
                objectName: "size"
                Layout.preferredWidth: 110
                enabled: root.field.enabled !== false
                text: String(Math.round((root.field.value || 0) / size.factor * 100) / 100)
                horizontalAlignment: TextInput.AlignRight
                validator: DoubleValidator {
                    bottom: 0
                    decimals: 2
                    notation: DoubleValidator.StandardNotation
                }
                onEditingFinished: {
                    const value = Math.round(Number(text) * size.factor)
                    if (acceptableInput && value !== root.field.value)
                        root.edited(value)
                }
            }

            Segmented {
                model: root.field.units || []
                currentIndex: size.unit
                onActivated: index => size.unit = index
            }
        }
    }

    // A path with Choose…, which opens the system's file dialog where Qt has
    // one; the path can always be typed
    Component {
        id: fileControl

        RowLayout {
            spacing: 8

            TextField {
                id: path

                objectName: "file"
                Layout.preferredWidth: 280
                enabled: root.field.enabled !== false
                text: root.field.value || ""
                placeholderText: root.field.placeholder || ""
                font.family: Theme.mono
                font.pixelSize: Theme.smallSize
                onEditingFinished: if (text !== (root.field.value || ""))
                    root.edited(text)
            }

            Button {
                text: qsTr("Choose…")
                enabled: root.field.enabled !== false
                onClicked: picker.active = true
            }

            Loader {
                id: picker

                objectName: "picker"
                active: false
                source: "FilePicker.qml"
                onLoaded: {
                    item.field = root.field
                    item.chosen.connect(file => root.edited(file))
                    item.closed.connect(() => picker.active = false)
                    item.open()
                }
                onStatusChanged: if (status === Loader.Error)
                    active = false
            }
        }
    }

    Component {
        id: tilesControl

        Flow {
            spacing: 8

            Repeater {
                model: root.choices

                delegate: Tile {
                    required property var modelData

                    width: 112
                    text: modelData.text
                    iconName: modelData.iconName || ""
                    selected: modelData.value == root.field.value
                    enabled: root.field.enabled !== false && modelData.fits !== false
                    onClicked: root.edited(modelData.value)
                }
            }
        }
    }

    Component {
        id: listControl

        ListField {
            field: root.field
            onEdited: value => root.edited(value)
            onActed: action => root.acted(action)
        }
    }

    // A thing to add: Add, or that it is in
    Component {
        id: itemControl

        Item {
            implicitWidth: root.field.added ? added.implicitWidth : add.implicitWidth
            implicitHeight: Theme.controlHeight

            Button {
                id: add

                anchors.verticalCenter: parent.verticalCenter
                visible: !root.field.added
                text: qsTr("Add")
                iconName: "plus"
                enabled: root.field.enabled !== false
                onClicked: root.acted("add")
            }

            Status {
                id: added

                anchors.verticalCenter: parent.verticalCenter
                visible: root.field.added === true
                text: qsTr("Added")
                kind: "ok"
                iconName: "check"
                dot: false
            }
        }
    }

    // An action; one with choose asks for a file first, which becomes
    // its value
    Component {
        id: buttonControl

        Button {
            text: root.field.text || ""
            iconName: root.field.iconName || ""
            enabled: root.field.enabled !== false
            onClicked: root.field.choose ? choosing.active = true : root.acted(root.field.action || "press")

            Loader {
                id: choosing

                objectName: "picker"
                active: false
                source: "FilePicker.qml"
                onLoaded: {
                    item.field = root.field.choose
                    item.chosen.connect(file => root.edited(file))
                    item.closed.connect(() => choosing.active = false)
                    item.open()
                }
                onStatusChanged: if (status === Loader.Error)
                    active = false
            }
        }
    }
}
