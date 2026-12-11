// Asks for a file or a folder for the device strip: the system's chooser
// from QtQuick.Dialogs when Qt has that module, else a dialog to type a
// path in. A window can give the strip another picker with the same open().
// Where the system has no chooser of its own, Qt draws one that needs
// Qt.labs.folderlistmodel; Qt 6.4 crashes opening it without that module.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    // Whether to use the system's chooser; false asks for a typed path
    property bool systemChoosers: Qt.platform.os === "windows" || Qt.platform.os === "osx"
                                  || loads("import QtQml\nimport Qt.labs.folderlistmodel\nQtObject {}")
    // Whether a chooser is up; the window gives the keys back once it goes
    readonly property bool asking: typed.visible || systemAsking
    property bool systemAsking: false

    // request: { mode: "open", "files" (several), "save" or "folder", title,
    // filters, name, folder (the path to start in) }; done gets the chosen
    // file's URL or path, or a list of them for "files"
    function open(request, done) {
        const dialog = systemDialog(request)
        if (!dialog) {
            typed.ask(request, done)
            return
        }

        dialog.accepted.connect(() => {
            systemAsking = false
            done(request.mode === "folder" ? dialog.selectedFolder
                 : request.mode === "files" ? dialog.selectedFiles : dialog.selectedFile)
            dialog.destroy()
        })
        dialog.rejected.connect(() => {
            systemAsking = false
            dialog.destroy()
        })
        systemAsking = true
        dialog.open()
    }

    function loads(source) {
        try {
            Qt.createQmlObject(source, root, "FilePicker").destroy()
            return true
        } catch (error) {
            return false
        }
    }

    // "Disk images (*.img *.ima)" also finds DISK1.IMG where names have
    // case, as the old menus' filters did
    function bothCases(filter) {
        if (Qt.platform.os === "windows")
            return filter
        return filter.replace(/\(([^)]*)\)/, (all, list) => {
            const patterns = []
            for (const pattern of list.split(" ").filter(p => p !== "")) {
                for (const each of [pattern, pattern.toUpperCase()]) {
                    if (patterns.indexOf(each) < 0)
                        patterns.push(each)
                }
            }
            return "(" + patterns.join(" ") + ")"
        })
    }

    function systemDialog(request) {
        if (!systemChoosers)
            return null
        const folder = request.mode === "folder"
        let dialog = null
        try {
            dialog = Qt.createQmlObject("import QtQuick.Dialogs\n" + (folder ? "FolderDialog" : "FileDialog") + " {}",
                                        root, "FilePicker")
        } catch (error) {
            return null
        }

        dialog.title = request.title || ""
        if (request.folder)
            dialog.currentFolder = "file://" + (request.folder.startsWith("/") ? "" : "/") + request.folder
        if (!folder) {
            // FileDialog.OpenFile, OpenFiles and SaveFile
            dialog.fileMode = request.mode === "save" ? 2 : request.mode === "files" ? 1 : 0
            dialog.nameFilters = (request.filters || []).map(bothCases).concat([qsTr("All files (*)")])
            if (request.name)
                dialog.selectedFile = request.name
        }
        return dialog
    }

    Dialog {
        id: typed

        property var done: null
        property bool several: false

        function ask(request, then) {
            several = request.mode === "files"
            title = request.title || qsTr("Choose a file")
            text = request.mode === "folder" ? qsTr("Type the folder's path.") : qsTr("Type the file's path.")
            path.text = request.name || (request.folder ? request.folder + "/" : "")
            done = then
            open()
            path.forceActiveFocus()
        }

        function choose() {
            if (path.text.trim() === "")
                return
            close()
            done(several ? [path.text.trim()] : path.text.trim())
        }

        width: 460

        TextField {
            id: path

            Layout.fillWidth: true
            font.family: Theme.mono
            onAccepted: typed.choose()
        }

        buttons: [
            Button {
                kind: "quiet"
                text: qsTr("Cancel")
                onClicked: typed.close()
            },
            Button {
                kind: "primary"
                text: qsTr("Choose")
                enabled: path.text.trim() !== ""
                onClicked: typed.choose()
            }
        ]
    }
}
