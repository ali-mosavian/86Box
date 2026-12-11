// The groups the machine's devices are listed in, in order: drives, hard
// disks, then network and USB, each with the rows of its places. The
// strip's device list (DeviceList) and the macOS menu bar's Devices menu
// (DeviceEntries) list them so; the strip itself goes by Devices' places.
import QtQuick
import Beigebox.Ui

QtObject {
    id: root

    property Devices devices

    readonly property var sections: [
        { "title": qsTr("Drives"), "places": [Devices.Drive] },
        { "title": qsTr("Hard disks"), "places": [Devices.Disk] },
        { "title": qsTr("Network and USB"), "places": [Devices.Network, Devices.Port] }
    ]

    // Whether a row is in one of the groups
    function listed(row) {
        return sections.some(section => section.places.indexOf(row.place) >= 0)
    }

    // The rows of a group's places, by index, in the devices' order
    function rowsOf(places) {
        const found = []
        for (let i = 0; devices && i < devices.count; i++) {
            if (places.indexOf(devices.row(i).place) >= 0)
                found.push(i)
        }
        return found
    }
}
