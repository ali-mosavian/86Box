// About and updates over a window: About, the newer version with its notes,
// and a check the user asked for, which says how it went in a small card and
// goes straight to the notes when there is a newer version. A check at start
// opens none of them. LibraryWindow holds one, for its Help menu and foot.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

Item {
    id: root

    required property AboutInfo about
    // The check for updates; none leaves out every part about updates
    property Updates updates: null
    // A newer version found, in words, such as "Beigebox 1.1 is out"
    readonly property string news: updateNews.title

    UpdateNews {
        id: updateNews

        about: root.about
        updates: root.updates
    }

    function showAbout() {
        aboutCard.page = "about"
        aboutPopup.open()
    }

    function showUpdate() {
        aboutPopup.close()
        checkPopup.close()
        updatePopup.open()
    }

    // Checks now and says how it went
    function checkForUpdates() {
        if (!root.updates)
            return
        root.waiting = true
        checkPopup.open()
        root.updates.check()
    }

    // A check the user asked for is under way
    property bool waiting: false

    Connections {
        target: root.updates
        ignoreUnknownSignals: true

        function onChanged() {
            if (!root.waiting || root.updates.state === Updates.Checking)
                return
            root.waiting = false
            if (root.updates.state === Updates.Available)
                root.showUpdate()
        }
    }

    Popover {
        id: aboutPopup

        parent: T.Overlay.overlay
        anchors.centerIn: parent
        padding: 0
        modal: true

        contentItem: AboutCard {
            id: aboutCard

            about: root.about
            updates: root.updates
            onUpdateRequested: root.showUpdate()
        }
    }

    Popover {
        id: updatePopup

        parent: T.Overlay.overlay
        anchors.centerIn: parent
        padding: 0
        modal: true
        closePolicy: T.Popup.CloseOnEscape

        contentItem: Loader {
            active: root.updates !== null && updatePopup.visible

            sourceComponent: UpdateCard {
                about: root.about
                updates: root.updates
                onCloseRequested: updatePopup.close()
            }
        }
    }

    // A check the user asked for: under way, failed, or nothing newer
    Popover {
        id: checkPopup

        readonly property int phase: root.updates?.state ?? Updates.Idle

        parent: T.Overlay.overlay
        anchors.centerIn: parent
        width: 320
        padding: 16
        modal: true
        onClosed: root.waiting = false

        contentItem: ColumnLayout {
            spacing: 8

            Label {
                Layout.fillWidth: true
                visible: checkPopup.phase === Updates.Checking || checkPopup.phase === Updates.Idle
                text: qsTr("Checking for updates…")
                font.weight: Theme.weightSemiBold
            }

            ProgressBar {
                Layout.fillWidth: true
                visible: checkPopup.phase === Updates.Checking || checkPopup.phase === Updates.Idle
            }

            Status {
                Layout.fillWidth: true
                visible: checkPopup.phase === Updates.Failed || checkPopup.phase === Updates.UpToDate
                kind: checkPopup.phase === Updates.Failed ? "bad" : "ok"
                font.pixelSize: Theme.textSize
                font.weight: Theme.weightSemiBold
                iconName: checkPopup.phase === Updates.Failed ? "alert" : "check"
                text: checkPopup.phase === Updates.Failed ? qsTr("Couldn't check for updates") : qsTr("You have the newest version")
            }

            Label {
                Layout.fillWidth: true
                visible: checkPopup.phase === Updates.Failed
                text: ((root.updates?.error ?? "") + " " + qsTr("%1 works as before.").arg(root.about.productName)).trim()
                color: Theme.fg2
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Row {
                visible: checkPopup.phase === Updates.Failed || checkPopup.phase === Updates.UpToDate
                spacing: 8

                Button {
                    visible: checkPopup.phase === Updates.Failed
                    size: "small"
                    text: qsTr("Try again")
                    onClicked: root.checkForUpdates()
                }

                Button {
                    kind: "quiet"
                    size: "small"
                    text: qsTr("Close")
                    onClicked: checkPopup.close()
                }
            }
        }
    }
}
