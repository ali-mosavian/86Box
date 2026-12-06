// The system's dialog for a file field's Choose…: a file to open or save, or a
// folder, with the field's file kinds, opened where the field's file is, else
// in the field's folder, where a relative path is. FieldControl and ListField
// load it only when asked, so a Qt without QtQuick.Dialogs still takes a
// typed path.
import QtQuick
import QtQuick.Dialogs

Item {
    id: root

    property var field: ({})

    // The field's path as a URL, a relative one in the field's folder; ""
    // when there is no whole path
    readonly property string fileUrl: urlOf(field.value)
    // Where the dialog opens: the field's own folder in folder mode, else
    // the folder its file is in, else the field's folder
    readonly property string folder: fileUrl === "" ? urlOf(field.folder)
        : field.mode === "folder" ? fileUrl : fileUrl.substring(0, fileUrl.lastIndexOf("/"))

    signal chosen(string path)
    signal closed()

    function urlOf(value) {
        let path = String(value || "").replace(/\\/g, "/")
        const base = String(field.folder || "").replace(/\\/g, "/").replace(/\/$/, "")
        if (path !== "" && base !== "" && !/^[A-Za-z]:\//.test(path) && !path.startsWith("/") && !path.includes("://"))
            path = base + "/" + path
        if (/^[A-Za-z]:\//.test(path))
            path = "/" + path
        if (!path.startsWith("/"))
            return ""
        return "file://" + encodeURI(path).replace(/#/g, "%23").replace(/\?/g, "%3F")
    }

    function open() {
        if (field.mode === "folder") {
            if (folder !== "")
                folderDialog.currentFolder = folder
            folderDialog.open()
            return
        }
        // Not selectedFile: it complains of a file not made yet
        if (folder !== "")
            fileDialog.currentFolder = folder
        fileDialog.open()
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
