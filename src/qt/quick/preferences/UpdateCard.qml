// A newer version is out: what is new in it, from its release notes, and
// the choice to get it, wait, or skip it until the next one. AboutDialogs
// shows it over the library; AboutWindow in a machine's process.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    required property AboutInfo about
    required property Updates updates

    // The user is done with it, whichever way
    signal closeRequested

    implicitWidth: 520
    implicitHeight: layout.implicitHeight + 40

    UpdateNews {
        id: news

        about: root.about
        updates: root.updates
    }

    ColumnLayout {
        id: layout

        x: 20
        y: 20
        width: parent.width - 40
        spacing: 14

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4

            Label {
                Layout.fillWidth: true
                text: news.title
                font.pixelSize: Theme.titleSize
                font.weight: Theme.weightSemiBold
                Accessible.role: Accessible.Heading
            }

            Label {
                Layout.fillWidth: true
                text: root.updates.builds ? qsTr("You have build %1. Machines and settings are kept.").arg(root.updates.current || "?")
                                          : qsTr("You have %1. Machines and settings are kept.").arg(root.updates.current)
                color: Theme.fg2
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        SectionLabel {
            text: root.updates.builds ? qsTr("What's new since yours") : qsTr("What's new in %1").arg(root.updates.latest)
        }

        // The release notes, which scroll when long
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 230
            radius: Theme.radius
            color: Theme.bg
            border.width: 1
            border.color: Theme.line

            Flickable {
                id: notes

                anchors.fill: parent
                anchors.margins: 1
                contentHeight: text.implicitHeight + 24
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                Label {
                    id: text

                    x: 14
                    y: 12
                    width: notes.width - 28
                    text: root.updates.notes
                    textFormat: Text.MarkdownText
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    onLinkActivated: link => Qt.openUrlExternally(link)
                }
            }
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("Get the update opens its download page. Running machines keep running.")
            font.pixelSize: Theme.smallSize
            color: Theme.fg3
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: -20
            Layout.rightMargin: -20
            implicitHeight: 1
            color: Theme.line
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Button {
                kind: "quiet"
                text: qsTr("Skip this version")
                onClicked: {
                    root.updates.skip()
                    root.closeRequested()
                }
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                text: qsTr("Later")
                onClicked: root.closeRequested()
            }

            Button {
                kind: "primary"
                iconName: "download"
                text: qsTr("Get the update")
                onClicked: {
                    root.updates.getUpdate()
                    root.closeRequested()
                }
            }
        }
    }
}
