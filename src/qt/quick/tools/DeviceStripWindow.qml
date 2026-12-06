// A developer window with only the device strip, over the running
// machine's devices, beside the machine window until that window has the
// strip. BEIGEBOX_UI_STRIP=1 shows it.
import QtQuick
import Beigebox.Ui

Window {
    id: stripWindow

    required property Devices machineDevices

    width: 960
    height: 420
    visible: true
    color: Theme.bg
    title: "Beigebox device strip"

    DeviceStrip {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        devices: stripWindow.machineDevices
    }
}
