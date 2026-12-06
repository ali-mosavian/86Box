// About: the app's name and version, which a click copies, the build, the
// licence and what it is built on, links, and at the foot how its updates
// stand. The licences, the people behind it and Qt show in the card's own
// pages.
// AboutDialogs shows it over the library; AboutWindow in a machine's process.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    required property AboutInfo about
    // The check for updates; none leaves out the foot
    property Updates updates: null
    // "about", "licences", "people" or "qt"
    property string page: "about"

    // The newest version found is wanted
    signal updateRequested

    // The version as the card shows it, and in full for a bug report
    readonly property string versionLine: {
        const parts = [qsTr("Version %1").arg(about.version)]
        if (about.build !== "")
            parts.push(about.build)
        parts.push(qsTr("%1-bit").arg(about.bits))
        return parts.join(" · ")
    }
    // The commit, the architecture and whether it recompiles, under it
    readonly property string buildLine: {
        const parts = []
        if (about.gitHash !== "")
            parts.push(about.gitHash)
        parts.push(about.architecture)
        parts.push(about.dynarec ? qsTr("dynarec") : qsTr("no dynarec"))
        return parts.join(" · ")
    }
    readonly property string versionDetails: {
        let text = "%1 %2".arg(about.productName).arg(about.version)
        if (about.build !== "")
            text += " [%1]".arg(about.build)
        if (about.gitHash !== "")
            text += " [%1]".arg(about.gitHash)
        return text + " [%1, %2] [Qt %3]".arg(about.architecture).arg(about.dynarec ? "dynarec" : "no dynarec").arg(about.qtVersion)
    }

    implicitWidth: 400
    implicitHeight: pages.implicitHeight

    UpdateNews {
        id: news

        about: root.about
        updates: root.updates
    }

    StackLayout {
        id: pages

        anchors.fill: parent
        currentIndex: ["about", "licences", "people", "qt"].indexOf(root.page)

        // The app, its version and its links
        ColumnLayout {
            spacing: 10

            Image {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 28
                Layout.preferredWidth: 72
                Layout.preferredHeight: 72
                source: "image://appicon/"
                sourceSize.width: 144
                sourceSize.height: 144
                smooth: true
            }

            Label {
                Layout.alignment: Qt.AlignHCenter
                text: root.about.productName
                font.pixelSize: 20
                font.weight: Theme.weightSemiBold
                Accessible.role: Accessible.Heading
            }

            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Old PCs, running on this one.")
                color: Theme.fg2
            }

            Button {
                Layout.alignment: Qt.AlignHCenter
                kind: "quiet"
                size: "small"
                text: root.versionLine
                trailingIconName: copied.running ? "check" : "copy"
                font.family: Theme.mono
                font.pixelSize: Theme.smallSize
                Accessible.name: qsTr("Copy the version details")
                onClicked: {
                    root.about.copy(root.versionDetails)
                    copied.restart()
                }

                // The tick that says it was copied, for a moment
                Timer {
                    id: copied

                    interval: 1500
                }
            }

            Label {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: -8
                text: root.buildLine
                mono: true
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }

            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 24
                Layout.rightMargin: 24
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Built on 86Box. Free software under the GNU General Public License, version 2 or later.")
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            // The links, in two centred lines
            Row {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 6
                spacing: 16

                LinkButton {
                    visible: root.about.documentationUrl !== ""
                    text: qsTr("Documentation")
                    onClicked: Qt.openUrlExternally(root.about.documentationUrl)
                }

                LinkButton {
                    text: qsTr("What's new")
                    onClicked: Qt.openUrlExternally(root.about.whatsNewUrl)
                }

                LinkButton {
                    text: qsTr("About Qt")
                    onClicked: root.page = "qt"
                }
            }

            Row {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: -4
                spacing: 16

                LinkButton {
                    text: qsTr("Licences, Qt among them")
                    onClicked: root.page = "licences"
                }

                LinkButton {
                    text: qsTr("People who made it")
                    onClicked: root.page = "people"
                }
            }

            // Room under the links when there is no foot
            Item {
                visible: root.updates === null
                implicitHeight: 10
            }

            // How the updates stand, and the next step
            Item {
                Layout.fillWidth: true
                Layout.topMargin: 10
                visible: root.updates !== null
                implicitHeight: 53

                Rectangle {
                    width: parent.width
                    height: 1
                    color: Theme.line
                }

                Row {
                    id: foot

                    readonly property int phase: root.updates?.state ?? Updates.Idle

                    anchors.centerIn: parent
                    spacing: 12

                    Status {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: foot.phase !== Updates.Idle && foot.phase !== Updates.Checking
                        kind: foot.phase === Updates.UpToDate ? "ok" : foot.phase === Updates.Failed ? "bad" : "neutral"
                        neutralColor: Theme.accent
                        iconName: foot.phase === Updates.UpToDate ? "check" : foot.phase === Updates.Failed ? "alert" : "download"
                        text: foot.phase === Updates.UpToDate ? qsTr("You have the newest version")
                            : foot.phase === Updates.Failed ? qsTr("Couldn't check for updates")
                            : foot.phase === Updates.Available ? news.title : ""
                    }

                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: foot.phase === Updates.Checking
                        text: qsTr("Checking for updates…")
                        color: Theme.fg2
                    }

                    ProgressBar {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: foot.phase === Updates.Checking
                        width: 80
                    }

                    Button {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: foot.phase !== Updates.Checking
                        size: "small"
                        text: foot.phase === Updates.Idle ? qsTr("Check for updates")
                            : foot.phase === Updates.Failed ? qsTr("Try again")
                            : foot.phase === Updates.Available ? qsTr("See what's new")
                            : qsTr("Check again")
                        onClicked: foot.phase === Updates.Available ? root.updateRequested() : root.updates.check()
                    }
                }
            }
        }

        // The licences of the app and of what it is made with
        AboutPage {
            id: licences

            title: qsTr("Licences")
            onBackRequested: root.page = "about"

            Repeater {
                model: [
                    { name: root.about.productName, licence: qsTr("GNU GPL, version 2 or later"), url: "https://www.gnu.org/licenses/old-licenses/gpl-2.0.html" },
                    { name: qsTr("Qt %1").arg(root.about.qtVersion), licence: qsTr("GNU LGPL, version 3"), url: "https://www.qt.io/licensing/open-source-lgpl-obligations" },
                    { name: "IBM Plex", licence: qsTr("SIL Open Font License 1.1"), url: "https://openfontlicense.org" },
                ]

                delegate: KeyValueRow {
                    required property var modelData

                    width: licences.contentWidth
                    name: modelData.name
                    value: modelData.licence
                    onClicked: Qt.openUrlExternally(modelData.url)
                }
            }
        }

        // Who made it, and what it is built on
        AboutPage {
            id: people

            title: qsTr("People who made it")
            onBackRequested: root.page = "about"

            Repeater {
                model: [
                    qsTr("Based on 86Box by %1, and others.").arg(root.about.upstreamAuthors),
                    qsTr("Using the 808x CPU core by Daniel Balsom (gloriouscow) and reenigne and the Vx0 CPU core by Daniel Balsom (gloriouscow)."),
                    qsTr("With previous core contributions from Sarah Walker, leilei, JohnElliott, greatpsycho, and others."),
                ]

                delegate: Paragraph {
                    required property string modelData

                    width: people.contentWidth
                    text: modelData
                }
            }
        }

        // Qt, which the app is made with, as Qt's own About tells it
        AboutPage {
            id: qt

            title: qsTr("About Qt")
            onBackRequested: root.page = "about"

            Repeater {
                model: [
                    qsTr("This program uses Qt version %1.").arg(root.about.qtVersion),
                    qsTr("Qt is a C++ toolkit for cross-platform application development. %1 uses it under the GNU LGPL, version 3.")
                        .arg(root.about.productName),
                    qsTr("Qt and the Qt logo are trademarks of The Qt Company Ltd. Copyright The Qt Company Ltd. and other contributors."),
                ]

                delegate: Paragraph {
                    required property string modelData

                    width: qt.contentWidth
                    text: modelData
                }
            }

            Row {
                spacing: 16

                LinkButton {
                    text: "qt.io"
                    onClicked: Qt.openUrlExternally("https://www.qt.io/")
                }

                LinkButton {
                    text: qsTr("Qt licensing")
                    onClicked: Qt.openUrlExternally("https://www.qt.io/licensing/")
                }
            }
        }
    }

    // A paragraph of a page, wrapped to its width
    component Paragraph: Label {
        color: Theme.fg2
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }
}
