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

    readonly property bool systemChoosers: Qt.platform.os === "windows" || Qt.platform.os === "osx"
                                           || loads("import QtQml\nimport Qt.labs.folderlistmodel\nQtObject {}")

    // request: { mode: "open", "save" or "folder", title, filters, name };
    // done gets the chosen file's URL or path
    function open(request, done) {
        const dialog = systemDialog(request)
        if (!dialog) {
            typed.ask(request, done)
            return
        }

        dialog.accepted.connect(() => {
            done(request.mode === "folder" ? dialog.selectedFolder : dialog.selectedFile)
            dialog.destroy()
        })
        dialog.rejected.connect(() => dialog.destroy())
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
        if (!folder) {
            // FileDialog.OpenFile and FileDialog.SaveFile
            dialog.fileMode = request.mode === "save" ? 2 : 0
            dialog.nameFilters = (request.filters || []).concat([qsTr("All files (*)")])
            if (request.name)
                dialog.selectedFile = request.name
        }
        return dialog
    }

    Dialog {
        id: typed

        property var done: null

        function ask(request, then) {
            title = request.title || qsTr("Choose a file")
            text = request.mode === "folder" ? qsTr("Type the folder's path.") : qsTr("Type the file's path.")
            path.text = request.name || ""
            done = then
            open()
            path.forceActiveFocus()
        }

        function choose() {
            if (path.text.trim() === "")
                return
            close()
            done(path.text.trim())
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
