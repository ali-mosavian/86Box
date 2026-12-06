// About in a window of its own, for a machine's process: quick::openAbout
// opens it from a machine's Help and About menu. A newer version found shows
// its notes in the same window; checking says how it goes in About's foot.
import QtQuick
import QtQuick.Window
import Beigebox.Ui

Window {
    id: window

    required property AboutInfo about
    property Updates updates: null
    // Checks for updates as soon as it opens, for "Check for updates…"
    property bool checkNow: false
    property bool showingUpdate: false
    // What the window shows, which it takes the size of
    readonly property Item shown: showingUpdate && update.item ? update.item : card

    width: shown.implicitWidth
    height: shown.implicitHeight
    minimumWidth: width
    maximumWidth: width
    minimumHeight: height
    maximumHeight: height
    color: Theme.surface
    title: showingUpdate ? qsTr("Update") : qsTr("About %1").arg(about.productName)

    Component.onCompleted: {
        if (window.checkNow && window.updates)
            window.updates.check()
    }

    Shortcut {
        sequences: [StandardKey.Close, "Esc"]
        // Back to About first, then away
        onActivated: {
            if (window.showingUpdate)
                window.showingUpdate = false
            else if (card.page !== "about")
                card.page = "about"
            else
                window.close()
        }
    }

    // A check asked for here goes on to the notes when it finds a version
    Connections {
        target: window.updates
        ignoreUnknownSignals: true

        function onChanged() {
            if (window.checkNow && window.updates.state === Updates.Available) {
                window.checkNow = false
                window.showingUpdate = true
            }
        }
    }

    AboutCard {
        id: card

        anchors.fill: parent
        visible: window.shown === card
        about: window.about
        updates: window.updates
        onUpdateRequested: window.showingUpdate = true
    }

    Loader {
        id: update

        anchors.fill: parent
        active: window.updates !== null && window.showingUpdate

        sourceComponent: UpdateCard {
            about: window.about
            updates: window.updates
            onCloseRequested: window.showingUpdate = false
        }
    }
}
