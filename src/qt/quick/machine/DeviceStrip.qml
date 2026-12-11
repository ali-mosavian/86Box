// The running machine's device strip, along the bottom of its window: the
// drives, then hard disk buses and ports, "more", the network and the
// sound; on the right the keyboard lights, the CPU mode and the picture's
// size. When the window is narrow, empty drives shrink to their letter,
// then the right side thins and devices fold into "more", from the last.
// Two network cards or more fold first and leave one network icon, which
// goes just before the drives.
// A drive holding a set of disks has Next disk beside it; the keys stay
// the guest's. It holds the devices' menus, the device list, the disk
// sets, the new image dialog, the sound panel and the MIDI display, and
// takes dropped images: several dropped on a drive make a set.
// compact, for the full-screen bar, shows only the drives holding a set,
// with Next disk, and "Devices", which lists them all; its menus open
// below it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

Rectangle {
    id: strip

    // The running machine, whose devices it shows; the gallery gives
    // devices alone
    property Machine machine: null
    property Devices devices: machine ? machine.devices : null
    // In the full-screen bar
    property bool compact: false
    // Asks for files and folders: any object with ImagePicker's open()
    property var filePicker: picker
    // The window's own items for the middle of the strip, such as its
    // "Mouse captured" line, and the room they need. A line the machine
    // sends shows in their place while there is one.
    property alias middle: windowLine.data
    property real middleWidth: 0

    // The URL of a file being dragged over the strip, or empty
    property url dragged: ""
    // A drag that ends over the strip leaves the pointer at rest there,
    // over buttons that shift back as it ends; their tips wait until it
    // moves from this point, in the window
    property point tipsHeldAt: Qt.point(-1, -1)
    readonly property bool tipsHeld: tipsHeldAt.x >= 0
    // The row whose menu or panel is open, or -1
    property int openRow: -1
    // Where each row goes: its mode ("full", "compact", "folded" or
    // "hidden"; "summed" for network cards behind the one network icon;
    // "plain" for a drive in full without its Next disk)
    // and x, where "more", that icon, Next disk and the separators go
    property var plan: ({ "modes": [], "xs": [], "more": -1, "summary": -1, "folded": 0, "seps": [], "nexts": [] })
    // The network cards together: the busiest card's light, Unplugged when
    // every cable is out, and a tip
    property int networkLight: Devices.NoLight
    property int networkMark: Devices.NoMark
    property string networkTip: ""

    readonly property alias midiDisplay: midiDisplay
    readonly property alias moreItem: moreButton
    readonly property alias networkItem: networkSummary
    // One of its menus, panels, dialogs or choosers, which have the keys,
    // is open
    readonly property bool popupOpen: menu.opened || list.opened || sound.opened || imageDialog.opened || diskSet.opened
                                      || confirm.opened || (!!filePicker && filePicker.asking === true)

    implicitWidth: compact ? compactRow.implicitWidth : 0
    implicitHeight: 32
    color: compact ? "transparent" : Theme.panel

    // The full strip follows the lights while it is shown, and in full
    // screen for the compact one; hidden, while its list or a menu is open
    Binding {
        target: strip.devices
        property: "watching"
        value: strip.Window.window !== null && strip.Window.window.visible
               && (strip.visible || strip.popupOpen || (strip.machine !== null && strip.machine.fullScreen))
        when: strip.devices !== null && !strip.compact
    }

    Connections {
        target: strip.devices

        function onProblem(text) {
            notice.text = text
            strip.pop(notice, strip, 8)
        }
    }

    onWidthChanged: scheduleLayout()
    onMiddleWidthChanged: scheduleLayout()

    // Puts a file in the drive Devices.driveFor picks: one whose own image
    // it is, before one that reads it only as a dump, an empty one first;
    // for a drop anywhere on the window. False when no drive takes it.
    function dropFile(file) {
        const row = driveFor(file)
        return row >= 0 && devices.insert(row, file)
    }

    // Several files make a set of disks in the drive the first goes to
    function dropFiles(files) {
        if (files.length < 2)
            return files.length === 1 && dropFile(files[0])
        return dropSet(driveFor(files[0]), files)
    }

    function dropSet(row, files) {
        if (row < 0 || !devices.accepts(row, files[0]))
            return false
        devices.invoke(row, "diskSet", { "files": files })
        return true
    }

    function driveFor(file) {
        return devices ? devices.driveFor(file) : -1
    }

    // Closes its menus, panels and dialogs, such as when the machine stops
    function closeAll() {
        for (const popup of [menu, list, sound, imageDialog, confirm, notice, diskSet])
            popup.close()
    }

    // A row's item in the strip, to open its menu from elsewhere
    function itemOf(row) {
        const slot = repeater.itemAt(row)
        return slot && slot.item ? slot.item : strip
    }

    // What a click on a row does: its menu, the sound panel, its disk set
    // or its first entry
    function activate(row, item) {
        const device = devices.row(row)
        if (device.opens === Devices.BySet) {
            openSet(row, item)
        } else if (device.opens === Devices.BySound) {
            list.close()
            openRow = row
            pop(sound, item, 0)
        } else if (device.opens === Devices.ByFirstEntry) {
            const first = device.menu.find(entry => (entry.kind || "action") === "action")
            if (first)
                trigger(row, first, first.args || {})
        } else {
            openMenu(row, item)
        }
    }

    function openMenu(row, item) {
        list.close()
        menu.row = row
        menu.entries = devices.row(row).menu
        openRow = row
        pop(menu, item, 0)
    }

    function openSet(row, item) {
        list.close()
        diskSet.row = row
        diskSet.device = devices.row(row)
        openRow = row
        pop(diskSet, item, 0)
    }

    // Opens a drive's chooser, as its Insert an image… does
    function insertImage(row) {
        const entry = devices.row(row).menu.find(item => item.id === "insert")
        if (entry)
            trigger(row, entry, entry.args || {})
    }

    // Asks for more images for a drive's set, in the folder of its last disk
    function addImages(row) {
        const device = devices.row(row)
        const disks = device.diskSet ? device.diskSet.disks || [] : []
        const last = disks.length > 0 ? String(disks[disks.length - 1].file) : ""
        filePicker.open({ "mode": "files", "title": qsTr("Add images"),
                          "folder": last.substring(0, last.lastIndexOf("/")),
                          "filters": [qsTr("Disk images (%1)").arg(device.accepts.join(" "))] },
                        files => devices.invoke(row, "addImages", { "files": files }))
    }

    // Opens the sound panel, as the sound button does
    function openSound() {
        for (let row = 0; devices && row < devices.count; row++) {
            if (devices.row(row).opens === Devices.BySound) {
                activate(row, itemOf(row))
                return
            }
        }
    }

    function openList(item) {
        pop(list, item, 0)
    }

    // Opens a popup over the item, or under it in the full-screen bar and
    // for a hidden strip, whose list opens from the More menu at the top
    function pop(popup, item, x) {
        popup.parent = item
        popup.x = x
        popup.y = compact || !visible ? Qt.binding(() => item.height + 4) : Qt.binding(() => -popup.height - 4)
        popup.open()
    }

    // Asks what an entry needs, then invokes it
    function trigger(row, entry, args) {
        const ask = entry.ask || ""
        if (ask === "open" || ask === "save" || ask === "folder") {
            filePicker.open({ "mode": ask, "title": Phrases.asHint(entry.text), "filters": entry.filters || [],
                              "folder": devices.imageFolder() },
                            file => devices.invoke(row, entry.id, Object.assign({}, args, { "file": String(file) })))
        } else if (ask === "image") {
            imageDialog.openFor(devices, row, entry.id)
        } else if (ask === "confirm") {
            confirm.ask(entry.confirm || entry.text, () => devices.invoke(row, entry.id, args))
        } else {
            devices.invoke(row, entry.id, args)
        }
    }

    function scheduleLayout() {
        Qt.callLater(relayout)
    }

    // Sums up the network cards for the one network icon
    function sumNetwork() {
        let cards = 0, connected = 0, light = Devices.NoLight
        for (let i = 0; i < repeater.count; i++) {
            const slot = repeater.itemAt(i)
            if (!slot || slot.place !== Devices.Network)
                continue
            cards++
            if (slot.mark !== Devices.Unplugged)
                connected++
            light = Math.max(light, slot.light)
        }
        networkLight = light
        networkMark = cards > 0 && connected === 0 ? Devices.Unplugged : Devices.NoMark
        networkTip = connected === cards ? qsTr("Network: %1 cards, connected").arg(cards)
                   : connected === 0 ? qsTr("Network: %1 cards, unplugged").arg(cards)
                   : qsTr("Network: %1 of %2 cards connected").arg(connected).arg(cards)
    }

    function placeClass(place) {
        switch (place) {
        case Devices.Drive:
            return 0
        case Devices.Disk:
        case Devices.Port:
            return 1
        case Devices.Board:
        case Devices.Network:
        case Devices.Audio:
            return 2
        case Devices.Keyboard:
            return 3
        case Devices.Cpu:
            return 4
        default:
            return 5
        }
    }

    // Places the rows in the given modes; fits says whether they leave the
    // middle its room
    function measure(rows, modes) {
        const gap = 4, margin = 8, sepWidth = 9
        const xs = new Array(rows.length).fill(0), seps = [], nexts = []
        const folded = modes.filter(mode => mode === "folded" || mode === "summed").length
        let x = margin, last = -1, more = -1, summary = -1

        function sep(cls) {
            if (last >= 0 && cls !== last) {
                seps.push(x + 4)
                x += sepWidth + gap
            }
            last = cls
        }

        for (let i = 0; i < rows.length; i++) {
            const cls = placeClass(rows[i].place)
            if (cls > 2)
                continue
            if (folded > 0 && more < 0 && cls >= 2) {
                sep(2)
                more = x
                x += moreButton.implicitWidth + gap
            }
            if (modes[i] === "summed" && summary < 0) {
                sep(cls)
                summary = x
                x += networkSummary.fullWidth + gap
            }
            if (modes[i] === "folded" || modes[i] === "summed")
                continue
            sep(cls)
            xs[i] = x
            x += (modes[i] === "compact" ? rows[i].compact : rows[i].full) + gap
            if (rows[i].next && modes[i] === "full") {
                nexts.push({ "row": i, "x": x })
                x += nextMeasure.implicitWidth + gap
            }
        }
        if (folded > 0 && more < 0) {
            sep(2)
            more = x
            x += moreButton.implicitWidth + gap
        }

        const leftEnd = x
        let right = width - margin + gap
        last = -1
        for (let i = rows.length - 1; i >= 0; i--) {
            const cls = placeClass(rows[i].place)
            if (cls <= 2 || modes[i] === "hidden")
                continue
            if (last >= 0 && cls !== last) {
                right -= sepWidth + gap
                seps.push(right + 4)
            }
            last = cls
            right -= (modes[i] === "compact" ? rows[i].compact : rows[i].full) + gap
            xs[i] = right
        }

        return { "fits": leftEnd + middleWidth + 16 <= right, "plan": { "modes": modes, "xs": xs, "more": more,
                                                                          "summary": summary, "folded": folded, "seps": seps,
                                                                          "nexts": nexts, "middle": leftEnd, "right": right } }
    }

    function relayout() {
        const rows = []
        for (let i = 0; i < repeater.count; i++) {
            const slot = repeater.itemAt(i)
            if (!slot || !slot.item)
                return
            rows.push({ "full": slot.item.fullWidth, "compact": slot.item.compactWidth, "place": slot.place,
                        "light": slot.light, "next": slot.hasNext })
        }

        const modes = rows.map(() => "full")
        let result = measure(rows, modes)
        // Each step changes the modes of some rows
        const steps = []
        // Empty drives shrink to their letter, from the last
        for (let i = rows.length - 1; i >= 0; i--) {
            if (placeClass(rows[i].place) <= 1 && rows[i].light === Devices.Empty)
                steps.push([[i, "compact"]])
        }
        // The right side thins: keyboard lights go, then the CPU mode, then
        // the picture keeps its size only
        const ofPlace = place => rows.map((row, i) => row.place === place ? i : -1).filter(i => i >= 0)
        steps.push(ofPlace(Devices.Keyboard).map(i => [i, "hidden"]))
        steps.push(ofPlace(Devices.Cpu).map(i => [i, "hidden"]))
        steps.push(ofPlace(Devices.Screen).map(i => [i, "compact"]))
        // Devices fold into "more", from the last; the sound stays. Two
        // network cards or more fold first behind one network icon, and
        // the network goes just before the drives.
        const cards = ofPlace(Devices.Network)
        if (cards.length > 1)
            steps.push(cards.map(i => [i, "summed"]))
        for (let i = rows.length - 1; i >= 0; i--) {
            const cls = placeClass(rows[i].place)
            if (cls >= 1 && cls <= 2 && rows[i].place !== Devices.Audio && rows[i].place !== Devices.Network)
                steps.push([[i, "folded"]])
        }
        if (cards.length > 0)
            steps.push(cards.map(i => [i, "folded"]))
        // Next disk goes before its drive does; the drive's set still has it
        const nexts = rows.map((row, i) => row.next ? i : -1).filter(i => i >= 0)
        if (nexts.length > 0)
            steps.push(nexts.map(i => [i, "plain"]))
        for (let i = rows.length - 1; i >= 0; i--) {
            if (placeClass(rows[i].place) === 0)
                steps.push([[i, "folded"]])
        }

        for (const step of steps) {
            if (result.fits)
                break
            for (const change of step)
                modes[change[0]] = change[1]
            result = measure(rows, modes)
        }
        plan = result.plan
        sumNetwork()
    }

    Item {
        id: lane

        anchors.fill: parent
        visible: !strip.compact

        Repeater {
            id: repeater

            model: strip.devices && !strip.compact ? strip.devices.rows : null
            onCountChanged: strip.scheduleLayout()

            delegate: Loader {
                id: slot

                required property int index
                required property var model
                readonly property int place: model.place
                readonly property int light: model.light
                readonly property int mark: model.mark
                readonly property bool hasNext: !!(model.diskSet && model.diskSet.hasNext)
                readonly property string mode: strip.plan.modes[index] || "full"
                readonly property bool takes: strip.dragged.toString() !== "" && strip.devices.accepts(index, strip.dragged)

                x: strip.plan.xs[index] || 0
                anchors.verticalCenter: parent.verticalCenter
                visible: mode === "full" || mode === "compact" || mode === "plain"
                sourceComponent: place === Devices.Keyboard || place === Devices.Board ? keyLight : button
                onLoaded: strip.scheduleLayout()
                onLightChanged: if (place === Devices.Network) strip.sumNetwork()
                onMarkChanged: if (place === Devices.Network) strip.sumNetwork()
                onHasNextChanged: strip.scheduleLayout()

                Connections {
                    target: slot.item

                    function onFullWidthChanged() {
                        strip.scheduleLayout()
                    }

                    function onCompactWidthChanged() {
                        strip.scheduleLayout()
                    }
                }

                Component {
                    id: button

                    DeviceButton {
                        label: slot.model.label
                        image: slot.takes ? qsTr("Drop to insert %1").arg(decodeURIComponent(strip.dragged.toString().replace(/^.*\//, "")))
                                          : slot.model.image
                        iconName: slot.model.iconName
                        place: slot.model.place
                        light: slot.model.light
                        mark: slot.model.mark
                        status: slot.model.status
                        tip: slot.model.tip
                        tipHeld: strip.tipsHeld
                        compact: slot.mode === "compact"
                        open: strip.openRow === slot.index
                        dropState: strip.dragged.toString() === "" ? "" : slot.takes ? "target"
                                 : strip.placeClass(slot.place) <= 1 ? "off" : ""
                        onClicked: strip.activate(slot.index, this)
                        onMenuRequested: strip.openMenu(slot.index, this)
                    }
                }

                Component {
                    id: keyLight

                    KeyLight {
                        label: slot.model.label
                        lit: slot.model.lit
                        tip: slot.model.tip
                    }
                }
            }
        }

        Repeater {
            model: strip.plan.seps

            delegate: Rectangle {
                required property real modelData

                x: modelData
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: 18
                color: Theme.line
            }
        }

        T.AbstractButton {
            id: moreButton

            x: strip.plan.more
            anchors.verticalCenter: parent.verticalCenter
            visible: strip.plan.folded > 0
            implicitWidth: moreRow.implicitWidth + 16
            implicitHeight: 26
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            Accessible.name: qsTr("All devices")
            onClicked: strip.openList(moreButton)
            Keys.onReturnPressed: clicked()

            contentItem: Item {
                Row {
                    id: moreRow

                    anchors.centerIn: parent
                    spacing: 4

                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        // Always as wide as with two digits, so the strip does not shift
                        text: qsTr("%1 more").arg(Math.max(strip.plan.folded, 1))
                        color: moreButton.hovered || list.opened ? Theme.fg : Theme.fg2
                        font.pixelSize: Theme.smallSize
                    }

                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 12
                        height: 12
                        small: true
                        name: "down"
                        color: Theme.fg3
                    }
                }
            }

            background: Rectangle {
                radius: Theme.radiusControl
                color: moreButton.hovered || list.opened ? Theme.hover : "transparent"

                FocusRing {
                    baseRadius: parent.radius
                    visible: moreButton.visualFocus
                }
            }
        }

        // Next disk beside each drive whose set has one more
        Repeater {
            model: strip.plan.nexts

            delegate: Button {
                required property var modelData

                x: modelData.x
                anchors.verticalCenter: parent.verticalCenter
                size: "small"
                iconName: "next"
                text: qsTr("Next disk")
                onClicked: strip.devices.invoke(modelData.row, "nextDisk", {})
            }
        }

        Button {
            id: nextMeasure

            visible: false
            size: "small"
            iconName: "next"
            text: qsTr("Next disk")
        }

        // The network cards folded into "more", as one icon; a click lists
        // every device, the cards among them
        DeviceButton {
            id: networkSummary

            x: Math.max(0, strip.plan.summary)
            anchors.verticalCenter: parent.verticalCenter
            visible: strip.plan.summary >= 0
            place: Devices.Network
            iconName: "net"
            light: strip.networkLight
            mark: strip.networkMark
            tip: strip.networkTip
            tipHeld: strip.tipsHeld
            open: list.opened && list.parent === networkSummary
            onClicked: strip.openList(networkSummary)
            onMenuRequested: strip.openList(networkSummary)
        }

        // The middle: what the machine says, else the window's own line
        Item {
            id: middleSlot

            readonly property bool machineSays: strip.devices !== null && strip.devices.statusText !== ""

            x: strip.plan.middle || 0
            width: Math.max(0, (strip.plan.right || strip.width) - x - 8)
            height: parent.height

            Label {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                visible: middleSlot.machineSays
                text: strip.devices ? strip.devices.statusText : ""
                color: Theme.fg3
                font.pixelSize: Theme.smallSize
            }

            Item {
                id: windowLine

                anchors.fill: parent
                visible: !middleSlot.machineSays
            }
        }
    }

    // The full-screen bar's: the drives holding a set, then every device
    Row {
        id: compactRow

        anchors.verticalCenter: parent.verticalCenter
        visible: strip.compact
        spacing: 4

        Repeater {
            model: strip.devices && strip.compact ? strip.devices.rows : null

            delegate: Row {
                id: setDrive

                required property int index
                required property var model

                visible: model.opens === Devices.BySet
                spacing: 4

                DeviceButton {
                    anchors.verticalCenter: parent.verticalCenter
                    label: setDrive.model.label
                    image: setDrive.model.image
                    iconName: setDrive.model.iconName
                    place: setDrive.model.place
                    light: setDrive.model.light
                    mark: setDrive.model.mark
                    status: setDrive.model.status
                    tip: setDrive.model.tip
                    tipHeld: strip.tipsHeld
                    open: strip.openRow === setDrive.index
                    onClicked: strip.activate(setDrive.index, this)
                    onMenuRequested: strip.openMenu(setDrive.index, this)
                }

                Button {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !!(setDrive.model.diskSet && setDrive.model.diskSet.hasNext)
                    size: "small"
                    iconName: "next"
                    text: qsTr("Next disk")
                    onClicked: strip.devices.invoke(setDrive.index, "nextDisk", {})
                }
            }
        }

        Button {
            id: devicesButton

            anchors.verticalCenter: parent.verticalCenter
            visible: strip.devices !== null
            size: "small"
            kind: "quiet"
            text: qsTr("Devices")
            trailingIconName: "down"
            onClicked: strip.openList(devicesButton)
        }
    }

    DropArea {
        anchors.fill: parent
        keys: ["text/uri-list"]
        onEntered: drag => strip.dragged = drag.urls.length > 0 ? drag.urls[0] : ""
        onExited: {
            strip.tipsHeldAt = mapToItem(null, drag.x, drag.y)
            strip.dragged = ""
        }
        onDropped: drop => {
            // The button under the pointer while the drag has it wide;
            // ending the drag narrows it
            const slot = lane.childAt(drop.x, drop.y)
            strip.tipsHeldAt = mapToItem(null, drop.x, drop.y)
            strip.dragged = ""
            // A drop may say it holds files and name none, when the
            // program it came from has gone
            if (drop.urls.length === 0)
                return
            const row = slot && slot.index !== undefined && strip.devices.accepts(slot.index, drop.urls[0]) ? slot.index
                      : strip.driveFor(drop.urls[0])
            const done = drop.urls.length > 1 ? strip.dropSet(row, drop.urls)
                                              : row >= 0 && strip.devices.insert(row, drop.urls[0])
            if (done)
                drop.accept()
        }
    }

    // Lets the tips go once the pointer moves from where a drag left it
    HoverHandler {
        onPointChanged: {
            const at = point.scenePosition
            if (strip.tipsHeld && Math.max(Math.abs(at.x - strip.tipsHeldAt.x), Math.abs(at.y - strip.tipsHeldAt.y)) > 2)
                strip.tipsHeldAt = Qt.point(-1, -1)
        }
    }

    ImagePicker {
        id: picker
    }

    EntryMenu {
        id: menu

        property int row: -1

        onPicked: (entry, args) => strip.trigger(row, entry, args)
        onClosed: strip.openRow = -1
    }

    DeviceList {
        id: list

        devices: strip.devices
        dragged: strip.dragged
        // A row's menu opens where the list hung, over the strip, with the
        // window's height for it rather than what is left above the row
        onActivated: row => strip.activate(row, list.parent)
        onMenuRequested: row => strip.openMenu(row, list.parent)
        onDropped: (row, file) => strip.devices.insert(row, file)
    }

    DiskSetPopover {
        id: diskSet

        property int row: -1

        onNextDisk: strip.devices.invoke(row, "nextDisk", {})
        onEject: strip.devices.invoke(row, "eject", {})
        onPick: disk => strip.devices.invoke(row, "setDisk", { "disk": disk })
        onAddImages: strip.addImages(row)
        onMoreRequested: {
            const item = parent
            close()
            strip.openMenu(row, item)
        }
        onClosed: strip.openRow = -1

        // The set changes as disks go in
        Connections {
            target: strip.devices ? strip.devices.rows : null
            enabled: diskSet.opened

            function onDataChanged() {
                diskSet.device = strip.devices.row(diskSet.row)
            }
        }
    }

    SoundPopover {
        id: sound

        sound: strip.devices ? strip.devices.sound : null
        muteKeys: strip.machine ? (strip.machine.keys.mute || "") : ""
        onClosed: strip.openRow = -1
    }

    // Over the strip, or in the corner when the strip is not shown, as in
    // full screen; the compact strip has none of its own
    MidiDisplay {
        id: midiDisplay

        parent: T.Overlay.overlay
        x: 16
        y: parent ? parent.height - height - (strip.visible ? strip.height : 0) - 16 : 0
        sound: strip.devices && !strip.compact ? strip.devices.sound : null
    }

    NewImageDialog {
        id: imageDialog

        filePicker: strip.filePicker
    }

    Dialog {
        id: confirm

        property var then: null

        function ask(question, action) {
            title = question
            then = action
            open()
        }

        width: 420

        buttons: [
            Button {
                kind: "quiet"
                text: qsTr("Cancel")
                onClicked: confirm.close()
            },
            Button {
                kind: "primary"
                text: qsTr("Go ahead")
                onClicked: {
                    confirm.close()
                    confirm.then()
                }
            }
        ]
    }

    // Something the user should read, from the devices, over the strip;
    // the keys stay the guest's
    Popover {
        id: notice

        property alias text: noticeText.text

        width: Math.min(420, strip.width - 16)
        padding: 12
        focus: false

        contentItem: Row {
            spacing: 8

            Icon {
                width: Theme.iconSize
                height: Theme.iconSize
                name: "alert"
                color: Theme.warn
            }

            Label {
                id: noticeText

                width: notice.availableWidth - Theme.iconSize - 8
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }
    }
}
