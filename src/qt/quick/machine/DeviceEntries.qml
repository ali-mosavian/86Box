// The machine's devices as entries (MenuEntries.js), for the macOS menu
// bar's Devices menu: the groups of DeviceGroups under their headings, a
// row as a click in the strip opens it. A row with a menu is a submenu of
// that menu, with what is in it beside its name; a drive holding a set of
// disks has Next disk and the disks of the set first; a row a click acts
// on is a line that does that. A pick gives the row, the entry and its
// arguments, as the strip's own menus do, so the strip asks what the
// entry needs before it is invoked.
import QtQuick
import Beigebox.Ui
import "MenuEntries.js" as MenuEntries

QtObject {
    id: root

    property Devices devices

    signal picked(int row, var entry, var args)

    readonly property DeviceGroups groups: DeviceGroups {
        devices: root.devices
    }

    // Counts changes to what the lines show: a light coming and going does
    // not count, as the lines do not show it
    property int revision: 0
    readonly property var shownRoles: [Devices.Place, Devices.Title, Devices.Image, Devices.Detail, Devices.Menu,
                                       Devices.Opens, Devices.DiskSet]

    readonly property var entries: devices && revision >= 0 ? listed() : []

    readonly property Connections watch: Connections {
        target: root.devices ? root.devices.rows : null

        function onDataChanged(topLeft, bottomRight, roles) {
            if (roles.length === 0 || roles.some(role => root.shownRoles.indexOf(role) >= 0))
                root.revision++
        }

        function onRowsInserted() {
            root.revision++
        }

        function onRowsRemoved() {
            root.revision++
        }

        function onModelReset() {
            root.revision++
        }
    }

    // A row's entries, each picked as the row's
    function routed(row, list) {
        return MenuEntries.expanded(list).map(entry => entry.kind === "submenu"
            ? Object.assign({}, entry, { "entries": routed(row, entry.entries) })
            : Object.assign({}, entry, { "run": args => root.picked(row, entry, args) }))
    }

    // Next disk and the disks of a drive's set
    function setEntries(row, diskSet) {
        const disks = diskSet.disks || []
        const next = disks.findIndex(disk => disk.state === "next")
        return [
            { "text": qsTr("Next disk"), "enabled": !!diskSet.hasNext,
              "detail": next >= 0 ? qsTr("Disk %1 of %2, %3").arg(next + 1).arg(disks.length).arg(disks[next].text) : "",
              "run": () => root.picked(row, { "id": "nextDisk" }, {}) },
            { "kind": "submenu", "text": qsTr("Disks in this set"), "detail": String(disks.length),
              "entries": disks.map((disk, index) => ({
                  "kind": "radio", "text": disk.text, "mono": true, "checked": disk.state === "in",
                  "run": () => root.picked(row, { "id": "setDisk" }, { "disk": index }) })) },
            { "kind": "separator" }
        ]
    }

    function rowEntry(row) {
        const device = devices.row(row)
        const detail = device.detail !== "" ? device.detail : device.image
        const menu = device.menu || []
        if (device.opens === Devices.ByFirstEntry) {
            const first = menu.find(entry => (entry.kind || "action") === "action")
            return { "text": device.title, "detail": detail, "enabled": first !== undefined,
                     "run": () => root.picked(row, first, first.args || {}) }
        }
        const set = device.opens === Devices.BySet && device.diskSet ? setEntries(row, device.diskSet) : []
        return { "kind": "submenu", "text": device.title, "detail": detail, "entries": set.concat(routed(row, menu)) }
    }

    function listed() {
        let result = []
        for (const section of groups.sections) {
            const rows = groups.rowsOf(section.places)
            if (rows.length > 0)
                result = result.concat([{ "kind": "section", "text": section.title }], rows.map(row => rowEntry(row)))
        }
        return result
    }
}
