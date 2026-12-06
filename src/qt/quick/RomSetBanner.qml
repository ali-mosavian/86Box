// The ROM set while it is not ready: getting it, putting it in place, or what
// went wrong, with the ways to get it. FirstRun and LibraryWindow show it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    required property RomSet romSet

    readonly property int phase: romSet.state
    readonly property bool busy: phase === RomSet.Getting || phase === RomSet.Installing
    readonly property bool failed: phase === RomSet.Failed
    readonly property string why: qsTr("The firmware every emulated machine needs.")
    readonly property string howFar: romSet.progress >= 0 ? qsTr("%1% done.").arg(Math.round(romSet.progress * 100))
                                   : romSet.received > 0 ? qsTr("%1 so far.").arg(Format.bytes(romSet.received)) : ""

    implicitHeight: content.implicitHeight + 24
    radius: Theme.radiusRow
    color: Theme.panel
    border.color: Theme.line
    border.width: 1

    Accessible.role: Accessible.StatusBar
    Accessible.name: title.text + " " + detail.text

    RowLayout {
        id: content

        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        spacing: 16

        Icon {
            name: root.failed ? "alert" : "download"
            color: root.failed ? Theme.bad : Theme.fg3
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6

            Flow {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    id: title

                    text: root.phase === RomSet.Getting ? qsTr("Getting the ROM set")
                        : root.phase === RomSet.Installing ? qsTr("Putting the ROM set in place")
                        : root.failed ? qsTr("Could not get the ROM set") : qsTr("No ROM set yet")
                    font.weight: Theme.weightSemiBold
                    color: root.failed ? Theme.bad : Theme.fg
                }

                Label {
                    id: detail

                    width: Math.min(implicitWidth, parent.width)
                    text: root.failed ? root.romSet.error : root.busy ? (root.why + " " + root.howFar).trim() : root.why
                    color: Theme.fg3
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            ProgressBar {
                Layout.fillWidth: true
                visible: root.busy
                value: root.romSet.progress
            }
        }

        LinkButton {
            visible: !root.busy
            text: root.failed ? qsTr("Try again") : qsTr("Get it")
            onClicked: root.romSet.get()
        }

        LinkButton {
            enabled: root.phase !== RomSet.Installing
            text: qsTr("Use a folder I already have…")
            onClicked: folderPicker.ask()
        }
    }

    // Where the user's own ROM set is
    PathPickerLoader {
        id: folderPicker

        objectName: "romFolderPicker"
        title: qsTr("Choose the folder with your ROM set")
        onPicked: path => root.romSet.useFolder(path)
    }
}
