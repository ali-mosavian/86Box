// How the machine runs, in a few words: its speed while it runs, once it
// is measured, Paused while it doesn't. The speed is a bare figure while
// the machine keeps up, "Slow, 62%" once it drops; under the pointer and to
// screen readers it says "100% speed". The machine's bars show it after its
// name; short of room, only its dot or icon, with the words in its tip.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    property Machine machine
    property bool brief: false
    // Below this speed the machine no longer keeps up
    property int slowBelow: 90

    readonly property bool paused: machine !== null && machine.paused
    readonly property bool measured: machine !== null && machine.speed >= 0
    readonly property bool slow: measured && !paused && machine.speed < slowBelow
    readonly property string words: paused ? qsTr("Paused")
                                  : !measured ? ""
                                  : slow ? qsTr("Slow, %1%").arg(machine.speed)
                                  : qsTr("%1%").arg(machine.speed)
    // The words in full, as the tip and screen readers say them
    readonly property string spoken: paused || slow ? words
                                   : measured ? qsTr("%1% speed").arg(machine.speed)
                                   : qsTr("Running")

    implicitWidth: status.implicitWidth
    implicitHeight: status.implicitHeight

    Accessible.role: Accessible.StaticText
    Accessible.name: spoken

    Status {
        id: status

        anchors.verticalCenter: parent.verticalCenter
        kind: root.paused || root.slow ? "warn" : "ok"
        iconName: root.paused ? "pause" : ""
        text: root.brief ? "" : root.words
        Accessible.ignored: true
    }

    HoverHandler {
        id: pointer
    }

    Tip {
        text: root.spoken
        wanted: pointer.hovered && (root.measured || root.paused)
    }
}
