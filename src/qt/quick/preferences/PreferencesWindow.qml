// Preferences in a window of its own, for a machine's process, which has no
// library to show them in: quick::openPreferences opens it from a machine's
// More menu, or for the full list of shortcuts from its Help. The page is
// the one the library shows, without the way back.
import QtQuick
import QtQuick.Window
import Beigebox.Ui

Window {
    id: window

    required property AppPreferences preferences
    property string productName: ""

    width: 1040
    height: 780
    minimumWidth: 720
    minimumHeight: 480
    color: Theme.bg
    title: qsTr("Preferences")

    // Opened only for the full list of shortcuts: it closes with the list,
    // back to the window it was asked from
    property bool listOnly: false

    // Shows a section, by id, as quick::openPreferences asks; "shortcuts"
    // shows the full list of shortcuts
    function showSection(id) {
        if (id === "shortcuts")
            page.showShortcuts()
        else
            page.show(id)
    }

    Shortcut {
        sequences: [StandardKey.Close]
        onActivated: window.close()
    }

    PreferencesPage {
        id: page

        anchors.fill: parent
        focus: true
        preferences: window.preferences
        productName: window.productName
        backText: ""
        onShortcutsClosed: {
            if (window.listOnly)
                window.close()
        }
    }
}
