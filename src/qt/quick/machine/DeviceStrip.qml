// THE DEVICE STRIP'S PLACE: the machine's drives, network and sound as
// buttons, from machine.devices. Empty until the strip is built; the strip
// replaces this item. The footer shows it in full, the full-screen bar
// compact, with the drive in use and Next disk only.
import QtQuick
import Beigebox.Ui

Row {
    property Machine machine
    // The strip's model: the machine's devices, or null
    property QtObject devices: machine ? machine.devices : null
    // In the full-screen bar
    property bool compact: false

    spacing: 4
}
