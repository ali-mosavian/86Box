// The system's dialog for a file field's Choose…: a file to open or save, or a
// folder, with the field's file kinds. FieldControl loads it only when asked,
// so a Qt without QtQuick.Dialogs still takes a typed path.
import QtQuick
import QtQuick.Dialogs

Item {
    id: root

    property var field: ({})

    signal chosen(string path)
    signal closed()

    function open() {
        (field.mode === "folder" ? folderDialog : fileDialog).open()
    }

    // A file URL as a path of this system
    function localPath(url) {
        let path = decodeURIComponent(url.toString().replace(/^file:\/\//, ""))
        if (/^\/[A-Za-z]:/.test(path))
            path = path.substring(1)
        return path
    }

    FileDialog {
        id: fileDialog

        title: root.field.label || ""
        fileMode: root.field.mode === "save" ? FileDialog.SaveFile : FileDialog.OpenFile
        nameFilters: root.field.filters || []
        onAccepted: {
            root.chosen(root.localPath(selectedFile))
            root.closed()
        }
        onRejected: root.closed()
    }

    FolderDialog {
        id: folderDialog

        title: root.field.label || ""
        onAccepted: {
            root.chosen(root.localPath(selectedFolder))
            root.closed()
        }
        onRejected: root.closed()
    }
}
