// What must be in place for a machine to start, as a machine's or a setup's
// checks give it: each check led by a tick, or by a warning when it failed.
// MachineDetail and NewMachineDialog show it.
import QtQuick
import Beigebox.Ui

Flow {
    id: root

    property var checks: []

    spacing: 20

    Repeater {
        model: root.checks

        delegate: Row {
            id: line

            required property var modelData

            spacing: 6

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: line.modelData.ok ? "check" : "alert"
                color: line.modelData.ok ? Theme.ok : Theme.bad
            }

            Label {
                text: line.modelData.text
                color: line.modelData.ok ? Theme.fg2 : Theme.bad
            }
        }
    }
}
