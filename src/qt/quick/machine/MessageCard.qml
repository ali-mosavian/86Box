// What a message from the emulator says and the answers it takes: an error,
// a question, a wait. The safe answer is the main button and takes Enter;
// Escape gives the answer that leaves things as they are. MessageDialog shows
// it over the machine's window, MessageWindow on its own.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

FocusScope {
    id: root

    property Message message
    // Where details are copied from
    property Messages messages
    // Whether "Open the log" can show the log
    property bool canShowLog: false

    signal logRequested

    readonly property int kind: message ? message.kind : Message.Info
    readonly property bool fatal: kind === Message.Fatal
    readonly property string details: message ? message.details : ""

    function answer(choice) {
        if (message && choice >= 0)
            message.choose(choice)
    }

    implicitWidth: fatal ? 500 : 460
    implicitHeight: column.implicitHeight

    Keys.onReturnPressed: answer(message ? message.defaultChoice : -1)
    Keys.onEnterPressed: answer(message ? message.defaultChoice : -1)
    Keys.onEscapePressed: answer(message ? message.escapeChoice : -1)

    ColumnLayout {
        id: column

        width: root.width
        spacing: 14

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Icon {
                    Layout.preferredWidth: Theme.iconSize
                    Layout.preferredHeight: Theme.iconSize
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 3
                    visible: name !== ""
                    name: root.kind === Message.Error ? "alert"
                        : root.fatal ? "off"
                        : root.kind === Message.Warning ? "alert"
                        : root.kind === Message.Question ? "help" : ""
                    color: root.kind === Message.Error || root.fatal ? Theme.bad : Theme.warn
                }

                Label {
                    Layout.fillWidth: true
                    text: root.message ? root.message.title : ""
                    font.pixelSize: Theme.titleSize
                    font.weight: Theme.weightSemiBold
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            Label {
                Layout.fillWidth: true
                visible: text !== ""
                text: root.message ? root.message.text : ""
                color: Theme.fg2
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        Column {
            id: list

            Layout.fillWidth: true
            visible: root.message !== null && root.message.items.length > 0
            spacing: 2

            Repeater {
                model: root.message ? root.message.items : []

                delegate: Row {
                    id: entry

                    required property string modelData

                    width: list.width
                    spacing: 8

                    Label {
                        text: "•"
                        color: Theme.fg2
                    }

                    Label {
                        width: entry.width - 16
                        text: entry.modelData
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            visible: text !== "" && root.kind !== Message.Wait
            text: root.message ? root.message.note : ""
            color: Theme.fg2
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: root.kind === Message.Wait
            spacing: 6

            ProgressBar {
                Layout.fillWidth: true
                value: root.message ? root.message.progress : -1
            }

            RowLayout {
                Layout.fillWidth: true

                Label {
                    Layout.fillWidth: true
                    text: root.message ? root.message.progressText : ""
                    font.pixelSize: Theme.smallSize
                }

                Label {
                    text: root.message ? root.message.timeLeft : ""
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }
            }
        }

        // The emulator's own words: in view when the machine has stopped,
        // folded away otherwise
        Fold {
            Layout.fillWidth: true
            visible: root.details !== "" && !root.fatal
            text: qsTr("Details")

            DetailsText {
                width: parent.width
                text: root.details
            }
        }

        DetailsText {
            Layout.fillWidth: true
            visible: root.details !== "" && root.fatal
            text: root.details
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            spacing: 8

            Row {
                spacing: 8

                Button {
                    visible: root.details !== ""
                    kind: "quiet"
                    text: qsTr("Copy details")
                    onClicked: if (root.messages) root.messages.copy(root.details)
                }

                Button {
                    visible: root.fatal && root.canShowLog
                    kind: "quiet"
                    text: qsTr("Open the log")
                    onClicked: root.logRequested()
                }

                Repeater {
                    model: root.message ? root.message.choices : []

                    delegate: Button {
                        required property var modelData
                        required property int index

                        visible: modelData.quiet
                        kind: "quiet"
                        text: modelData.text
                        danger: modelData.danger
                        onClicked: root.answer(index)
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                visible: root.kind === Message.Wait
                text: root.message ? root.message.note : ""
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Item {
                Layout.fillWidth: true
                visible: root.kind !== Message.Wait
            }

            Row {
                spacing: 8

                Repeater {
                    model: root.message ? root.message.choices : []

                    delegate: Button {
                        required property var modelData
                        required property int index

                        visible: !modelData.quiet
                        kind: root.message && index === root.message.defaultChoice ? "primary" : "default"
                        text: modelData.text
                        danger: modelData.danger
                        onClicked: root.answer(index)
                    }
                }
            }
        }
    }
}
