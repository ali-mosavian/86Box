// The system's dialog for a folder or a file (PathPicker), loaded when first
// asked for, as Qt's dialogs module may be missing; then it says so instead.
// The Library's "Bring in machines" and the ROM set's "Use a folder" ask
// through it.
import QtQuick
import Beigebox.Ui

Loader {
    id: root

    // A folder, else a file
    property bool folder: true
    property string title: ""
    // For a file: such as "Shader presets (*.glslp)", and where to look
    property var nameFilters: []
    property url currentFolder

    // The user picked one
    signal picked(url path)

    // Asked and not yet picked
    property bool waiting: false

    function ask() {
        root.waiting = true
        root.active = true
        if (root.item)
            root.item.open()
        else
            failure.open()
    }

    active: false
    source: "preferences/PathPicker.qml"
    onLoaded: {
        item.folder = Qt.binding(() => root.folder)
        item.title = Qt.binding(() => root.title)
        item.nameFilters = Qt.binding(() => root.nameFilters)
        item.currentFolder = Qt.binding(() => root.currentFolder)
    }

    Connections {
        target: root.item
        ignoreUnknownSignals: true

        function onPicked(path) {
            root.waiting = false
            root.picked(path)
        }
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
