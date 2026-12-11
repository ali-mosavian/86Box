// How the machine runs, in a few words: its speed while it runs, once it
// is measured, Paused while it doesn't. The speed is a bare figure while
// the machine keeps up, "Slow, 62%" once it drops; under the pointer and to
// screen readers it says "100% speed". Once its power button is pressed it
// reads "Asked to shut down", or "Asked to suspend", with Turn off now
// beside it, until the machine goes off or restarts. The machine's bars
// show it after its name; short of room, only its dot or icon, with the
// words in its tip.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    property Machine machine
    property bool brief: false
    // Below this speed the machine no longer keeps up
    property int slowBelow: 90

    // Turn off now, which the window asks about first
    signal turnOffRequested

    readonly property bool paused: machine !== null && machine.paused
    readonly property bool asked: machine !== null && machine.powerAsked && !paused
    readonly property bool measured: machine !== null && machine.speed >= 0
    readonly property bool slow: measured && !paused && !asked && machine.speed < slowBelow
    readonly property string words: paused ? qsTr("Paused")
                                  : asked ? (machine.powerButton === Machine.Suspend ? qsTr("Asked to suspend") : qsTr("Asked to shut down"))
                                  : !measured ? ""
                                  : slow ? qsTr("Slow, %1%").arg(machine.speed)
                                  : qsTr("%1%").arg(machine.speed)
    // The words in full, as the tip and screen readers say them
    readonly property string spoken: paused || asked || slow ? words
                                   : measured ? qsTr("%1% speed").arg(machine.speed)
                                   : qsTr("Running")

    implicitWidth: row.implicitWidth
    implicitHeight: row.implicitHeight

    Row {
        id: row

        anchors.verticalCenter: parent.verticalCenter
        spacing: 8

        Item {
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: status.implicitWidth
            implicitHeight: status.implicitHeight

            Accessible.role: Accessible.StaticText
            Accessible.name: root.spoken

            Status {
                id: status

                kind: root.paused || root.slow ? "warn" : root.asked ? "neutral" : "ok"
                iconName: root.paused ? "pause" : root.asked ? "power" : ""
                text: root.brief ? "" : root.words
                Accessible.ignored: true
            }

            HoverHandler {
                id: pointer
            }

            Tip {
                text: root.spoken
                wanted: pointer.hovered && (root.measured || root.paused || root.asked)
            }
        }

        Button {
            anchors.verticalCenter: parent.verticalCenter
            visible: root.asked
            size: "small"
            text: qsTr("Turn off now")
            onClicked: root.turnOffRequested()
        }
    }
}
