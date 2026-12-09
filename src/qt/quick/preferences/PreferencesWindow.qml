// Preferences in a window of its own, for a machine's process, which has no
// library to show them in: quick::openPreferences opens it from a machine's
// More menu. The page is the one the library shows, without the way back.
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

    // Shows a section, by id, as quick::openPreferences asks
    function showSection(id) {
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
    }
}
