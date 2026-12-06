// One preference as a row: its label and detail at the left, the control its
// kind takes at the right, the numbers typed after a choice, then its state
// and buttons. Every preference of PreferencesPage is one; the kind alone
// decides how it looks.
// Its controls are Components a Loader and Repeaters make inside the row, a
// delegate itself: they stay unbound, as Qt 6.4 cannot make bound ones there.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    required property AppPreferences preferences
    // The row's roles, as PreferenceModel names them
    required property string key
    required property string label
    required property string detail
    required property int kind
    required property var choices
    required property var value
    required property var defaultValue
    required property bool editable
    required property string disabledNote
    required property var range
    required property string placeholder
    required property var actions
    required property var status
    required property var fields
    required property var fieldValues

    // The kinds, as Preference names them
    readonly property int toggle: 0
    readonly property int choice: 1
    readonly property int segments: 2
    readonly property int slider: 3
    readonly property int folder: 4
    readonly property int file: 5
    readonly property bool holdsPath: kind === folder || kind === file || (kind === 6 && typeof value === "string")

    function set(newValue) {
        root.preferences.set(root.key, newValue)
    }

    // Picks a choice; the one numbers belong to puts the keys in the first
    function pick(newValue) {
        root.set(newValue)
        const first = numbers.itemAt(0)
        if (first && first.counts)
            first.takeFocus()
    }

    // The index of the choice that holds the value, or -1
    function choiceIndex() {
        for (let i = 0; i < (root.choices || []).length; i++)
            if (root.choices[i].value === root.value)
                return i
        return -1
    }

    implicitHeight: Math.max(52, row.implicitHeight + 16)
    enabled: editable

    Accessible.role: Accessible.Grouping
    Accessible.name: label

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
            Layout.minimumWidth: 200
            spacing: 2

            Label {
                width: parent.width
                text: root.label
                font.weight: Theme.weightMedium
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Label {
                width: parent.width
                visible: root.holdsPath && root.kind !== root.file
                text: String(root.value || "")
                mono: true
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
                elide: Text.ElideMiddle
            }

            Label {
                width: parent.width
                visible: text !== ""
                text: root.detail
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Label {
                width: parent.width
                visible: !root.editable && root.disabledNote !== ""
                text: root.disabledNote
                font.pixelSize: Theme.smallSize
                color: Theme.warn
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        Status {
            visible: (root.status.text || "") !== ""
            text: root.status.text || ""
            kind: root.status.kind || "neutral"
            iconName: kind === "ok" ? "check" : kind === "bad" ? "alert" : ""
        }

        // The control of the kind and the buttons: a folder's own button
        // comes last, after the others
        Row {
            id: controls

            readonly property bool controlLast: root.kind === root.folder

            spacing: 8

            Repeater {
                model: controls.controlLast ? root.actions : []

                delegate: actionButton
            }

            Loader {
                y: (controls.height - height) / 2
                sourceComponent: {
                    switch (root.kind) {
                    case root.toggle:
                        return toggleControl
                    case root.choice:
                        return choiceControl
                    case root.segments:
                        return segmentsControl
                    case root.slider:
                        return sliderControl
                    case root.folder:
                        return folderControl
                    case root.file:
                        return fileControl
                    default:
                        return null
                    }
                }
            }

            // The numbers after a choice; the descriptions stay as the
            // numbers change, so a field keeps the focus
            Repeater {
                id: numbers

                model: root.fields

                delegate: numberField
            }

            Repeater {
                model: controls.controlLast ? [] : root.actions

                delegate: actionButton
            }
        }
    }

    Component {
        id: actionButton

        Button {
            required property var modelData

            kind: modelData.kind || "default"
            text: modelData.text
            onClicked: {
                if (modelData.ask)
                    question.ask(modelData)
                else if (modelData.pick)
                    picker.ask(modelData.pick === "folder", modelData.id)
                else
                    root.preferences.act(root.key, modelData.id)
            }
        }
    }

    Component {
        id: numberField

        Row {
            id: number

            required property var modelData
            required property int index
            readonly property bool counts: root.value === modelData.when

            function takeFocus() {
                field.forceActiveFocus()
            }

            y: (controls.height - height) / 2
            visible: counts || !modelData.hide
            spacing: 8

            Label {
                anchors.verticalCenter: parent.verticalCenter
                visible: text !== ""
                text: number.modelData.before
                color: Theme.fg3
            }

            NumberField {
                id: field

                enabled: number.counts
                from: number.modelData.from
                to: number.modelData.to
                stepSize: number.modelData.step
                unit: number.modelData.unit
                value: root.fieldValues[number.index] ?? 0
                Accessible.name: number.modelData.name
                onValueModified: typed => root.preferences.setField(root.key, number.index, typed)
            }
        }
    }

    Component {
        id: toggleControl

        CheckBox {
            checked: root.value === true
            Accessible.name: root.label
            onToggled: root.set(checked)
        }
    }

    Component {
        id: choiceControl

        // As wide as its longest choice, up to a width that leaves the
        // label room; its list shows every choice whole
        Pick {
            width: Math.min(Math.max(256, implicitWidth), 400)
            popupWidth: width
            fitEntries: true
            model: root.choices
            currentIndex: root.choiceIndex()
            searchable: (root.choices || []).length > 8
            Accessible.name: root.label
            onActivated: index => root.pick(root.choices[index].value)
        }
    }

    Component {
        id: segmentsControl

        Segmented {
            model: root.choices
            currentIndex: root.choiceIndex()
            Accessible.name: root.label
            onActivated: index => root.set(root.choices[index].value)
        }
    }

    Component {
        id: sliderControl

        Row {
            spacing: 12

            readonly property bool percent: root.range.percent === true

            Label {
                anchors.verticalCenter: parent.verticalCenter
                width: 40
                horizontalAlignment: Text.AlignRight
                text: parent.percent ? qsTr("%1%").arg(Math.round(slide.value * 100)) : String(slide.value)
                mono: true
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }

            Slider {
                id: slide

                anchors.verticalCenter: parent.verticalCenter
                from: root.range.from ?? 0
                to: root.range.to ?? 1
                stepSize: root.range.step ?? 0
                value: Number(root.value)
                Accessible.name: root.label
                onCommitted: value => root.set(value)
            }

            Button {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.range.reset === true
                kind: "quiet"
                size: "small"
                text: qsTr("Reset")
                onClicked: root.set(root.defaultValue)
            }
        }
    }

    Component {
        id: folderControl

        Button {
            text: qsTr("Change…")
            onClicked: picker.ask(true)
        }
    }

    Component {
        id: fileControl

        Row {
            spacing: 8

            TextField {
                id: path

                width: 200
                text: String(root.value || "")
                font.family: Theme.mono
                font.pixelSize: Theme.smallSize
                placeholderText: root.placeholder
                Accessible.name: root.label
                onEditingFinished: root.set(text)
            }

            Button {
                text: qsTr("Choose…")
                onClicked: picker.ask(false)
            }
        }
    }

    // The system's dialog for a path, loaded when first asked for: the
    // preference's own, or the one an action asks for
    Loader {
        id: picker

        property bool folder: true
        property string action: ""

        objectName: "pathPicker"

        function ask(folder, action) {
            picker.folder = folder
            picker.action = action || ""
            picker.active = true
            if (picker.item)
                picker.item.open()
            else
                failure.open()
        }

        active: false
        source: "PathPicker.qml"
        onLoaded: {
            item.folder = Qt.binding(() => picker.folder)
            item.title = Qt.binding(() => root.label)
        }

        Connections {
            target: picker.item
            ignoreUnknownSignals: true

            function onPicked(path) {
                if (picker.action !== "")
                    root.preferences.act(root.key, picker.action, path)
                else
                    root.set(path)
            }
        }
    }

    // The question an action asks before it is done
    Dialog {
        id: question

        property var action: ({})

        function ask(action) {
            question.action = action
            question.open()
        }

        title: action.ask ? action.ask.title : ""
        text: action.ask ? action.ask.text : ""
        buttons: [
            Button {
                kind: "quiet"
                text: qsTr("Cancel")
                onClicked: question.close()
            },
            Button {
                kind: "primary"
                danger: true
                text: question.action.ask ? question.action.ask.button : ""
                onClicked: {
                    question.close()
                    root.preferences.act(root.key, question.action.id)
                }
            }
        ]
    }

    Dialog {
        id: failure

        title: qsTr("No file dialog")
        text: qsTr("This system has no dialog to pick a file or a folder with.")
        buttons: Button {
            kind: "primary"
            text: qsTr("OK")
            onClicked: failure.close()
        }
    }
}
