// Asks for a folder, a file, or where to save one with the system's dialog,
// for a preference that holds a path or a file a tool writes. PreferenceRow
// and the memory viewer load it only when asked, as the dialogs' module may
// be missing; then they say so instead.
import QtQuick
import QtQuick.Dialogs

Item {
    id: root

    // A folder, else a file
    property bool folder: true
    // A file to save to, rather than one that is there
    property bool saving: false
    property string title: ""

    // The user picked one
    signal picked(url path)

    function open() {
        if (root.folder)
            folderDialog.open()
        else
            fileDialog.open()
    }

    FolderDialog {
        id: folderDialog

        title: root.title
        onAccepted: root.picked(selectedFolder)
    }

    FileDialog {
        id: fileDialog

        title: root.title
        fileMode: root.saving ? FileDialog.SaveFile : FileDialog.OpenFile
        onAccepted: root.picked(selectedFile)
    }
}
