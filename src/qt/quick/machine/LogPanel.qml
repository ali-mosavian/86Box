// The machine's log on a card over its screen: everything or only the
// problems, newest at the bottom and followed as lines come, with Copy and
// the log file. Opened from More › Tools › Log.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    property Machine machine
    readonly property MachineLog log: machine ? machine.log : null

    signal closeRequested

    implicitWidth: 440
    implicitHeight: 560

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Log")

    Keys.onEscapePressed: root.closeRequested()

    PopoverFrame {
        anchors.fill: parent
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 10
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: 8

            Label {
                text: qsTr("Log")
                font.weight: Theme.weightSemiBold
            }

            Segmented {
                model: [qsTr("Everything"), qsTr("Problems")]
                currentIndex: root.log && root.log.problemsOnly ? 1 : 0
                Accessible.name: qsTr("Show")
                onActivated: index => root.log.problemsOnly = index === 1
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                size: "small"
                kind: "quiet"
                iconName: "copy"
                text: qsTr("Copy")
                onClicked: root.machine.messages.copy(root.log.text())
            }

            Button {
                size: "small"
                kind: "quiet"
                iconName: "x"
                Accessible.name: qsTr("Close the log")
                onClicked: root.closeRequested()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.line
        }

        ListView {
            id: lines

            // At the end, it follows the lines as they come
            property bool following: true

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 8
            Layout.bottomMargin: 8
            clip: true
            model: root.log
            boundsBehavior: Flickable.StopAtBounds
            Accessible.role: Accessible.List

            onMovementEnded: following = atYEnd
            onCountChanged: if (following) positionViewAtEnd()
            Component.onCompleted: positionViewAtEnd()

            delegate: RowLayout {
                id: line

                required property string time
                required property int level
                required property string text

                width: ListView.view.width
                spacing: 10

                Label {
                    Layout.leftMargin: 12
                    Layout.alignment: Qt.AlignTop
                    mono: true
                    text: line.time
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }

                Row {
                    Layout.preferredWidth: 52
                    Layout.alignment: Qt.AlignTop
                    spacing: 3

                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: line.level !== MachineLog.Info
                        name: "alert"
                        small: true
                        color: line.level === MachineLog.Error ? Theme.bad : Theme.warn
                    }

                    Label {
                        mono: true
                        text: line.level === MachineLog.Error ? qsTr("Error")
                            : line.level === MachineLog.Warning ? qsTr("Warn") : qsTr("Info")
                        font.pixelSize: Theme.smallSize
                        color: line.level === MachineLog.Error ? Theme.bad
                             : line.level === MachineLog.Warning ? Theme.warn : Theme.fg
                    }
                }

                Label {
                    Layout.fillWidth: true
                    Layout.rightMargin: 12
                    mono: true
                    text: line.text
                    font.pixelSize: Theme.smallSize
                    wrapMode: Text.WrapAnywhere
                    elide: Text.ElideNone
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.line
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: 8

            Status {
                visible: lines.following
                kind: "ok"
                text: qsTr("Following new lines")
            }

            LinkButton {
                visible: !lines.following
                text: qsTr("Follow new lines")
                font.pixelSize: Theme.smallSize
                onClicked: {
                    lines.following = true
                    lines.positionViewAtEnd()
                }
            }

            Item {
                Layout.fillWidth: true
            }

            LinkButton {
                visible: root.machine !== null && root.machine.files.hasLogFile()
                text: qsTr("Open the log file")
                font.pixelSize: Theme.smallSize
                onClicked: root.machine.files.openLogFile()
            }
        }
    }
}
