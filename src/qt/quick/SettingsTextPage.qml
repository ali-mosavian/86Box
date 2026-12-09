// New machine's From settings text: the text of an 86box.cfg, pasted or
// loaded from a file, with whether it is understood under it. The caret is
// in the box as the page shows, so pasting works at once. NewMachineDialog
// shows it in place of a list, with what the text gives beside it.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

ColumnLayout {
    id: root

    required property Library library
    property alias text: box.text
    // What the text gives a machine, as Library.readSettings has it
    readonly property var settings: root.library.readSettings(box.text)
    readonly property bool understood: settings.hardware !== undefined
    // A file that could not be loaded, by its name
    property string failedFile: ""

    function focusText() {
        box.forceActiveFocus()
    }

    function clear() {
        box.text = ""
        failedFile = ""
    }

    spacing: 8

    RowLayout {
        Layout.fillWidth: true

        Label {
            Layout.fillWidth: true
            text: qsTr("Settings text")
            font.weight: Theme.weightMedium
        }

        LinkButton {
            text: qsTr("Load a file…")
            font.pixelSize: Theme.smallSize
            onClicked: picker.ask()
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.fillHeight: true
        radius: Theme.radiusControl
        color: Theme.surface
        border.width: 1
        border.color: box.activeFocus ? Theme.accent : Theme.line2

        Flickable {
            id: scroller

            anchors.fill: parent
            anchors.margins: 1
            contentWidth: width
            contentHeight: box.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            T.TextArea {
                id: box

                // A text edit draws only the lines inside its own height, so
                // it is as tall as its text, and at least the box
                width: scroller.width
                height: Math.max(contentHeight + topPadding + bottomPadding, scroller.height)
                padding: 10
                wrapMode: TextEdit.WrapAnywhere
                font.family: Theme.mono
                font.pixelSize: Theme.smallSize
                color: Theme.fg
                selectionColor: Theme.sel
                selectedTextColor: Theme.fg
                placeholderText: qsTr("Paste the text of an 86box.cfg here")
                Accessible.name: qsTr("Settings text")
                onTextChanged: root.failedFile = ""
                onCursorRectangleChanged: {
                    if (cursorRectangle.y < scroller.contentY)
                        scroller.contentY = cursorRectangle.y
                    else if (cursorRectangle.y + cursorRectangle.height > scroller.contentY + scroller.height)
                        scroller.contentY = cursorRectangle.y + cursorRectangle.height - scroller.height
                }

                Label {
                    x: box.leftPadding
                    y: box.topPadding
                    visible: box.text === "" && box.preeditText === ""
                    text: box.placeholderText
                    font: box.font
                    color: Theme.fg3
                }
            }
        }
    }

    // Whether the text is understood, in as many lines as it takes
    RowLayout {
        id: verdict

        readonly property bool good: root.failedFile === "" && root.understood
        readonly property color tint: good ? Theme.ok : Theme.bad

        Layout.fillWidth: true
        visible: box.text.trim() !== "" || root.failedFile !== ""
        spacing: 6

        Icon {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 1
            name: verdict.good ? "check" : "alert"
            small: true
            color: verdict.tint
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pixelSize: Theme.smallSize
            color: verdict.tint
            text: root.failedFile !== "" ? qsTr("%1 couldn't be opened.").arg(root.failedFile)
                : root.understood ? qsTr("Understood: the settings of one machine")
                                  : qsTr("This isn't the text of an 86box.cfg. It needs section lines such as [Machine].")
        }
    }

    Label {
        Layout.fillWidth: true
        visible: box.text.trim() === "" && root.failedFile === ""
        text: qsTr("Or drop the file on this sheet.")
        font.pixelSize: Theme.smallSize
        color: Theme.fg3
    }

    // Loads a dropped or picked file in place of the text
    function load(file) {
        const text = root.library.settingsTextOf(file)
        if (text === "") {
            root.failedFile = decodeURIComponent(file.toString().replace(/^.*\//, ""))
            return
        }
        box.text = text
    }

    PathPickerLoader {
        id: picker

        objectName: "settingsPicker"
        folder: false
        title: qsTr("Load a settings file")
        nameFilters: [qsTr("Settings files (*.cfg)"), qsTr("All files (*)")]
        onPicked: path => root.load(path)
    }
}
