// Asks for a folder or a file with the system's dialog, for a preference that
// holds a path. PreferenceRow loads it only when asked, as the dialogs'
// module may be missing; then the row says so instead.
import QtQuick
import QtQuick.Dialogs

Item {
    id: root

    // A folder, else a file
    property bool folder: true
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
        onAccepted: root.picked(selectedFile)
    }
}
