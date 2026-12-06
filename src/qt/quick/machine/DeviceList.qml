// All devices: every drive, hard disk bus, network card and port of the
// machine, with what is in it and its light in words. The strip's "more"
// button opens it; a row opens that device's menu, and takes a dropped image.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

Popover {
    id: root

    property Devices devices: null
    // While a file is dragged over the window: its URL
    property url dragged: ""

    // A click or Enter, as a click in the strip; the menu key or right-click
    signal activated(int row, Item item)
    signal menuRequested(int row, Item item)
    signal dropped(int row, url file)

    readonly property var sections: [
        { "title": qsTr("Drives"), "places": [Devices.Drive] },
        { "title": qsTr("Hard disks"), "places": [Devices.Disk] },
        { "title": qsTr("Network and USB"), "places": [Devices.Network, Devices.Port] }
    ]

    // The names' column: as wide as the widest name, from the room short
    // names take up to a limit, past which a name is cut
    readonly property int nameMin: 104
    readonly property int nameMax: 240
    // Counts changes to the rows, so the names are measured again
    property int revision: 0
    readonly property int nameWidth: {
        let widest = nameMin
        for (let i = 0; devices && revision >= 0 && i < devices.count; i++) {
            const row = devices.row(i)
            if (sections.some(section => section.places.indexOf(row.place) >= 0))
                widest = Math.max(widest, Math.ceil(names.advanceWidth(row.title)))
        }
        return Math.min(widest, nameMax)
    }

    function rowsOf(places) {
        const found = []
        for (let i = 0; devices && i < devices.count; i++) {
            if (places.indexOf(devices.row(i).place) >= 0)
                found.push(i)
        }
        return found
    }

    // 440 when every name fits the narrowest column
    width: 440 + nameWidth - nameMin
    padding: 8

    FontMetrics {
        id: names

        font.family: Theme.sans
        font.pixelSize: Theme.textSize
    }

    Connections {
        target: root.devices ? root.devices.rows : null

        function onDataChanged() {
            root.revision++
        }

        function onModelReset() {
            root.revision++
        }
    }

    contentItem: Column {
        id: listColumn

        spacing: 2

        Row {
            leftPadding: 8
            bottomPadding: 6
            spacing: 10

            Label {
                text: qsTr("All devices")
                font.weight: Theme.weightSemiBold
            }

            Label {
                text: qsTr("Enter opens a device's menu")
                color: Theme.fg3
                font.pixelSize: Theme.smallSize
            }
        }

        Repeater {
            model: root.sections

            delegate: Column {
                id: section

                required property var modelData
                // Read again when the rows change
                readonly property var rows: root.devices && root.devices.count >= 0 ? root.rowsOf(modelData.places) : []

                width: listColumn.width
                visible: rows.length > 0

                SectionLabel {
                    leftPadding: 8
                    topPadding: 8
                    bottomPadding: 4
                    text: section.modelData.title
                }

                Repeater {
                    model: section.rows

                    delegate: T.ItemDelegate {
                        id: entry

                        required property int modelData
                        // A row's roles; read again when the rows change below
                        property var device: root.devices.row(modelData)
                        readonly property bool takes: root.dragged.toString() !== ""
                                                      && root.devices.accepts(modelData, root.dragged)

                        width: section.width
                        height: 36
                        leftPadding: 8
                        rightPadding: 8
                        hoverEnabled: true
                        focusPolicy: Qt.StrongFocus
                        highlighted: hovered || activeFocus
                        Accessible.name: device.tip !== "" ? device.tip : device.title
                        // The whole of what the row cuts short, as the
                        // strip's button shows it; full screen has no strip
                        T.ToolTip.text: device.tip
                        T.ToolTip.visible: hovered && device.tip !== ""
                        T.ToolTip.delay: 600

                        onClicked: root.activated(modelData, entry)
                        Keys.onReturnPressed: root.activated(modelData, entry)
                        Keys.onEnterPressed: root.activated(modelData, entry)
                        Keys.onMenuPressed: root.menuRequested(modelData, entry)

                        // Takes the right button, which would click the row too
                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.RightButton
                            onClicked: root.menuRequested(entry.modelData, entry)
                        }

                        Connections {
                            target: root.devices.rows

                            function onDataChanged() {
                                entry.device = Qt.binding(() => root.devices.row(entry.modelData))
                            }
                        }

                        DropArea {
                            anchors.fill: parent
                            onDropped: drop => {
                                if (drop.urls.length > 0 && root.devices.accepts(entry.modelData, drop.urls[0]))
                                    root.dropped(entry.modelData, drop.urls[0])
                            }
                        }

                        contentItem: Row {
                            spacing: 10

                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                width: Theme.iconSize
                                height: Theme.iconSize
                                name: entry.device.iconName
                                color: Theme.fg3
                            }

                            Label {
                                width: root.nameWidth
                                anchors.verticalCenter: parent.verticalCenter
                                text: entry.device.title
                            }

                            Row {
                                width: 130
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 4

                                Icon {
                                    visible: entry.device.mark === Devices.WriteProtected
                                    width: 12
                                    height: 12
                                    small: true
                                    name: "lock"
                                    color: Theme.fg3
                                }

                                Label {
                                    width: parent.width - 16
                                    mono: true
                                    text: entry.device.detail !== "" ? entry.device.detail : entry.device.image
                                    color: Theme.fg3
                                    font.pixelSize: Theme.smallSize
                                }
                            }

                            Row {
                                width: 104
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 6

                                DeviceLight {
                                    anchors.verticalCenter: parent.verticalCenter
                                    light: entry.device.light
                                }

                                Icon {
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: entry.device.mark === Devices.Unplugged
                                    width: 12
                                    height: 12
                                    small: true
                                    name: "unplug"
                                    color: Theme.fg3
                                }

                                Label {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: entry.device.status
                                    color: Theme.fg2
                                    font.pixelSize: Theme.smallSize
                                }
                            }

                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 12
                                height: 12
                                small: true
                                name: "right"
                                color: Theme.fg3
                            }
                        }

                        background: Rectangle {
                            radius: Theme.radiusControl
                            color: entry.takes ? Theme.sel : entry.highlighted ? Theme.hover : "transparent"
                            border.width: entry.takes ? 2 : 0
                            border.color: Theme.accent
                        }
                    }
                }
            }
        }

        Label {
            width: parent.width
            leftPadding: 8
            topPadding: 8
            text: qsTr("Drop an image on a drive, here or in the strip, to insert it.")
            color: Theme.fg3
            font.pixelSize: Theme.smallSize
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
    }
}
