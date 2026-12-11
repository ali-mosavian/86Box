// A device's light, from Devices' Lights: a hollow ring when empty, a grey
// dot when idle, a lit round dot when reading, a lit square when writing,
// and a dot in the accent when busy in no direction that can be told, as a
// USB port's traffic. Nothing for a device without one.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    property int light: Devices.NoLight
    // A key light's color when lit, such as Num Lock's
    property bool lit: false

    readonly property bool shown: light !== Devices.NoLight || lit

    implicitWidth: shown ? 6 : 0
    implicitHeight: 6

    Rectangle {
        anchors.fill: parent
        visible: root.shown
        radius: root.light === Devices.Writing ? 1 : width / 2
        color: root.lit ? Theme.ok
             : root.light === Devices.Reading ? Theme.warn
             : root.light === Devices.Writing ? Theme.bad
             : root.light === Devices.Active ? Theme.accent
             : root.light === Devices.Empty ? "transparent" : Theme.line2
        border.width: root.light === Devices.Empty && !root.lit ? 1.5 : 0
        border.color: Theme.line2
    }
}
