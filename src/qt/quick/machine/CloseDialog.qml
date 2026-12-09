// What closing the window does to a machine that still runs: keep it
// running, pause it, or shut it down, and whether to always do that for this
// machine; Shut it down is never kept, it is asked every time. MachineWindow
// opens it when closing asks.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Dialog {
    id: root

    property Machine machine
    property int choice: CloseFlow.KeepRunning

    readonly property var choices: [
        { action: CloseFlow.KeepRunning, text: qsTr("Keep it running"), subtext: qsTr("It carries on in the background and stays in the library.") },
        { action: CloseFlow.PauseIt, text: qsTr("Pause it"), subtext: qsTr("Frozen exactly as it is until you open it again.") },
        { action: CloseFlow.ShutDown, text: qsTr("Shut it down"), subtext: qsTr("Like the power button. Unsaved work inside it is lost.") }
    ]

    // The choice before or after the picked one, by the arrow keys
    function step(by) {
        const at = choices.findIndex(entry => entry.action === choice)
        choice = choices[Math.max(0, Math.min(choices.length - 1, at + by))].action
    }

    function decide() {
        close()
        machine.closing.close(choice, always.checked)
    }

    title: root.machine ? qsTr("%1 is still running").arg(root.machine.name) : ""
    text: qsTr("What should happen to it when this window closes?")
    onAboutToShow: {
        choice = CloseFlow.KeepRunning
        always.checked = false
        cards.forceActiveFocus()
    }

    Column {
        id: cards

        Layout.fillWidth: true
        spacing: 6
        focus: true

        Accessible.role: Accessible.Grouping
        Accessible.name: qsTr("When the window closes")

        Keys.onReturnPressed: root.decide()
        Keys.onEnterPressed: root.decide()
        Keys.onUpPressed: root.step(-1)
        Keys.onDownPressed: root.step(1)

        Repeater {
            model: root.choices

            delegate: ChoiceCard {
                required property var modelData

                width: cards.width
                text: modelData.text
                subtext: modelData.subtext
                selected: root.choice === modelData.action
                onClicked: root.choice = modelData.action
                onDoubleClicked: {
                    root.choice = modelData.action
                    root.decide()
                }
            }
        }
    }

    Label {
        Layout.fillWidth: true
        Layout.topMargin: 4
        text: qsTr("Shut it down is never kept as the answer: it is asked every time.")
        color: Theme.fg3
        font.pixelSize: Theme.smallSize
        wrapMode: Text.Wrap
    }

    footerStart: CheckBox {
        id: always

        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
        text: qsTr("Always do this for this machine")
    }

    buttons: [
        Button {
            kind: "quiet"
            text: qsTr("Cancel")
            onClicked: root.close()
        },
        Button {
            kind: "primary"
            text: qsTr("Close window")
            onClicked: root.decide()
        }
    ]
}
