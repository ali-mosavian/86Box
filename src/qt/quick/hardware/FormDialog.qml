// A dialog drawn from a Form: its fields in rows, folds that open in place, a
// search over things to add, and Defaults, Cancel and the main button at the
// foot. While the form works after its main button (as when it makes a disk
// image) it shows only what it is doing and how far it is, and cannot be
// cancelled. The Hardware page opens one for every Change…, Add and options
// button.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

Dialog {
    id: root

    property Form form: null
    property string search: ""
    // Folds opened or closed by the user, by key
    property var openFolds: ({})
    // The form finished, so closing is not a cancel
    property bool finished: false
    // The search, for forms that have one
    readonly property string needle: form && form.searchable ? search.trim().toLowerCase() : ""

    function foldOpen(field) {
        if (openFolds[field.key] !== undefined)
            return openFolds[field.key]
        return field.changed === true
    }

    function matches(field) {
        if (needle === "" || field.kind !== "item")
            return true
        return ((field.label || "") + " " + (field.help || "")).toLowerCase().indexOf(needle) >= 0
    }

    // As wide as its widest list's columns, as ListField lays them out
    // after FieldRow's label column (140) when the list has a label, when
    // that is wider than 600; never wider than the window
    readonly property real listWidth: {
        const list = form ? form.fields : null
        let widest = 0
        for (let i = 0; list && i < list.count; i++) {
            const field = list.at(i)
            const columns = field.columns || []
            if (columns.length > 0)
                widest = Math.max(widest, columns.reduce((sum, column) => sum + (column.width || 140) + 8, (field.label || "") !== "" ? 172 : 32))
        }
        return widest
    }

    width: Math.min(Math.max(600, listWidth + leftPadding + rightPadding), parent ? parent.width - 48 : 600)
    title: form ? (form.busy ? form.busyTitle : form.title) : ""
    text: form ? (form.busy ? form.busyText : form.subtitle) : ""
    // Escape cancels, or on a form with nothing to cancel (its changes are
    // made at once) finishes it
    closePolicy: form && (form.busy || (!form.cancellable && !form.acceptable)) ? T.Popup.NoAutoClose : T.Popup.CloseOnEscape
    footerLine: !!form && !form.busy

    onAboutToShow: {
        search = ""
        openFolds = {}
        finished = false
    }
    onClosed: {
        if (!form || finished)
            return
        if (form.cancellable)
            form.cancel()
        else
            form.accept()
    }

    Connections {
        target: root.form

        function onFinished() {
            root.finished = true
            root.close()
        }
    }

    // What it is doing, while busy
    ColumnLayout {
        Layout.fillWidth: true
        visible: !!root.form && root.form.busy
        spacing: 8

        ProgressBar {
            Layout.fillWidth: true
            value: root.form ? root.form.progress : -1
        }

        Label {
            Layout.fillWidth: true
            text: root.form ? root.form.progressText : ""
            font.pixelSize: Theme.smallSize
            color: Theme.fg3
        }
    }

    // Disabled when hidden too, so no key reaches it then
    TextField {
        Layout.fillWidth: true
        visible: !!root.form && root.form.searchable && !root.form.busy
        enabled: visible
        iconName: "search"
        clearable: true
        placeholderText: qsTr("Type to find")
        text: root.search
        onTextChanged: root.search = text
    }

    Flickable {
        id: scroller

        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(contentHeight, (root.parent ? root.parent.height : 800) - 260)
        visible: !!root.form && !root.form.busy
        contentHeight: fields.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: fields

            width: scroller.width

            Repeater {
                model: root.form ? root.form.fields : null

                delegate: FieldRow {
                    id: row

                    required property var model

                    // Null too once the form is gone, as the dialog closes
                    readonly property var folder: field.fold && root.form ? root.form.fields.field(field.fold) : null

                    width: fields.width
                    field: model.field
                    inForm: true
                    open: root.foldOpen(field)
                    visible: root.matches(field) && (!folder || root.foldOpen(folder))
                        && (root.needle === "" || field.kind === "item")
                    onEdited: (key, value) => root.form.setValue(key, value)
                    onActed: (key, action) => root.form.act(key, action)
                    onToggled: {
                        const folds = Object.assign({}, root.openFolds)
                        folds[field.key] = !root.foldOpen(field)
                        root.openFolds = folds
                    }
                }
            }
        }
    }

    Label {
        Layout.fillWidth: true
        visible: !!root.form && !root.form.busy && root.form.problem !== ""
        text: root.form ? root.form.problem : ""
        color: Theme.warn
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }

    leftButtons: [
        Button {
            visible: !!root.form && root.form.resettable && !root.form.busy
            text: qsTr("Defaults")
            onClicked: root.form.reset()
        }
    ]

    buttons: [
        Button {
            visible: !!root.form && root.form.cancellable && !root.form.busy
            text: qsTr("Cancel")
            onClicked: root.close()
        },
        Button {
            visible: !!root.form && !root.form.busy
            kind: "primary"
            text: root.form ? root.form.acceptText : ""
            enabled: !!root.form && root.form.acceptable
            onClicked: root.form.accept()
        }
    ]
}
