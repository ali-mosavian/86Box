// A drive's set of disks, such as six setup floppies, which a click on the
// drive opens: the disks in order, which are done, which is in the drive
// and which comes next. Next disk swaps to the next one, a click on a disk
// puts that one in, and more images can be added to the end. It ends with
// More for this drive, the drive's menu, so a click on a drive always leads
// to everything.
import QtQuick
import Beigebox.Ui

Popover {
    id: root

    // The drive's row, as Devices gives it
    property var device: ({})
    readonly property var diskSet: device.diskSet || ({})
    readonly property var disks: diskSet.disks || []

    signal nextDisk()
    signal eject()
    signal addImages()
    signal pick(int disk)
    // The drive's menu, in place of the card
    signal moreRequested()

    width: 320
    padding: 12

    contentItem: Column {
        spacing: 10

        Column {
            x: 6
            width: parent.width - 12

            Label {
                width: parent.width
                text: root.device.title || ""
                font.weight: Theme.weightSemiBold
                elide: Text.ElideRight
            }

            Label {
                width: parent.width
                text: root.diskSet.name ? qsTr("%1, %2 disks").arg(root.diskSet.name).arg(root.disks.length)
                                        : qsTr("%1 disks").arg(root.disks.length)
                color: Theme.fg3
                font.pixelSize: Theme.smallSize
                elide: Text.ElideRight
            }
        }

        // The disks scroll when there are many
        Flickable {
            id: list

            width: parent.width
            height: Math.min(disksColumn.implicitHeight, 8 * 32)
            contentHeight: disksColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: disksColumn

                width: list.width
                spacing: 2

                Repeater {
                    model: root.disks

                    delegate: ListItem {
                        id: disk

                        required property var modelData
                        required property int index

                        width: disksColumn.width
                        implicitHeight: 30
                        text: modelData.text
                        mono: true
                        reserveIcon: true
                        iconName: modelData.state === "done" ? "check" : modelData.state === "in" ? (root.device.iconName || "floppy") : ""
                        detail: modelData.state === "done" ? qsTr("Done") : modelData.state === "in" ? qsTr("In the drive")
                              : modelData.state === "next" ? qsTr("Next") : ""
                        selected: modelData.state === "in"
                        dim: modelData.state === "done"
                        onClicked: root.pick(index)

                        Tip {
                            text: disk.modelData.file
                            wanted: disk.hovered
                        }
                    }
                }
            }
        }

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.line
        }

        Item {
            width: parent.width
            height: nextButton.implicitHeight

            Row {
                spacing: 8

                Button {
                    id: nextButton

                    kind: "primary"
                    iconName: "next"
                    text: qsTr("Next disk")
                    enabled: root.diskSet.hasNext === true
                    onClicked: root.nextDisk()
                }

                Button {
                    text: qsTr("Eject")
                    onClicked: root.eject()
                }
            }

            LinkButton {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Add images…")
                onClicked: root.addImages()
            }
        }

        Label {
            x: 6
            width: parent.width - 12
            text: qsTr("Or drop disk images on the window.")
            color: Theme.fg3
            font.pixelSize: Theme.smallSize
            wrapMode: Text.Wrap
        }

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.line
        }

        ListItem {
            width: parent.width
            iconName: "more"
            text: qsTr("More for this drive")
            trailingIconName: "right"
            onClicked: root.moreRequested()
        }
    }
}
