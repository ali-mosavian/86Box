// A machine's picture in its details, with the line under it: the one
// Beigebox took by itself once the machine had started, or the one the user
// chose, and arrows that step back through the user's own screenshots and
// round again. A screenshot stepped to can become the picture; a right
// click gives each its menu. With no picture, the machine's icon and a line
// saying one comes by itself. MachineDetail shows it.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

ColumnLayout {
    id: root

    required property Library library
    required property LibraryCommands commands
    // The machine, as its row in library.machines holds it
    property var machine: ({})

    readonly property string kind: machine.pictureKind || ""
    readonly property int screenshots: machine.screenshots || 0
    // What the arrows step through: the screenshots, oldest first, then the
    // machine's own picture; a machine with none has its newest screenshot
    // in its place
    readonly property var shown: {
        const files = (machine.screenshotFiles || []).map((shot, i) => ({ "file": shot.file, "time": shot.time, "number": i + 1 }))
        if (kind === "taken" || kind === "chosen")
            files.push({ "file": machine.picture, "time": machine.pictureTime, "number": 0 })
        return files
    }
    // Where the arrows are: the picture, or the newest screenshot standing
    // in for it, is the last
    property int place: shown.length - 1
    readonly property var current: place >= 0 && place < shown.length ? shown[place] : null
    readonly property bool atStart: place === shown.length - 1
    // A screenshot shows, not the machine's own picture
    readonly property bool showsScreenshot: current !== null && current.number > 0

    function step(by) {
        place = (place + by + shown.length) % shown.length
    }

    // Each machine, and each change of its pictures, starts at its picture
    onShownChanged: place = shown.length - 1

    spacing: 8

    Item {
        id: frame

        Layout.fillWidth: true
        Layout.preferredHeight: width * 3 / 4

        PictureTile {
            id: picture

            anchors.fill: parent
            source: root.current ? root.current.file : ""
            radius: Theme.radiusControl
            iconSize: 24

            Accessible.role: Accessible.Graphic
            Accessible.name: root.showsScreenshot ? qsTr("Screenshot %1 of %2 of %3").arg(root.current.number).arg(root.screenshots).arg(root.machine.name || "")
                           : root.current ? qsTr("The picture of %1").arg(root.machine.name || "")
                           : qsTr("No picture yet")

            TapHandler {
                acceptedButtons: Qt.RightButton
                enabled: root.current !== null
                onTapped: eventPoint => menu.popup(picture, eventPoint.position.x, eventPoint.position.y)
            }
        }

        Button {
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            visible: root.screenshots > 0 && root.shown.length > 1
            iconName: "back"
            Accessible.name: qsTr("Older picture")
            onClicked: root.step(-1)
        }

        Button {
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            visible: root.screenshots > 0 && root.shown.length > 1
            iconName: "right"
            Accessible.name: qsTr("Newer picture")
            onClicked: root.step(1)
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 12

        Icon {
            visible: !root.showsScreenshot && root.kind === "chosen"
            name: "check"
            color: Theme.accent
            small: true
        }

        Label {
            Layout.fillWidth: true
            text: root.current === null ? qsTr("No picture yet. Beigebox takes one by itself once the machine has finished starting.")
                : root.showsScreenshot && !root.atStart ? qsTr("Screenshot %1 of %2, %3").arg(root.current.number).arg(root.screenshots).arg(Format.moment(root.current.time))
                : root.showsScreenshot ? qsTr("Newest screenshot, %1").arg(Format.moment(root.current.time))
                : root.kind === "chosen" ? qsTr("Picture you chose, %1").arg(Format.moment(root.current.time))
                : qsTr("Its picture, %1").arg(Format.moment(root.current.time))
            font.pixelSize: Theme.smallSize
            color: root.current !== null && root.kind === "chosen" && !root.showsScreenshot ? Theme.accent : Theme.fg3
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }

        // A screenshot stepped to: one click makes it the picture
        LinkButton {
            visible: root.showsScreenshot && !root.atStart
            text: qsTr("Use as its picture")
            font.pixelSize: Theme.smallSize
            onClicked: root.library.usePicture(root.machine.id, root.current.file)
        }

        LinkButton {
            visible: root.screenshots > 0 && !(root.showsScreenshot && !root.atStart)
            text: qsTr("%n screenshot(s)", "", root.screenshots)
            font.pixelSize: Theme.smallSize
            onClicked: root.commands.openScreenshots.run(root.machine)
        }
    }

    // The way back from a picture the user chose
    LinkButton {
        visible: root.kind === "chosen" && !root.showsScreenshot
        text: qsTr("Take it by itself again")
        font.pixelSize: Theme.smallSize
        onClicked: root.library.takePictureAgain(root.machine.id)
    }

    Menu {
        id: menu

        // The machine's own picture
        MenuItem {
            visible: root.kind === "taken" && !root.showsScreenshot
            height: visible ? implicitHeight : 0
            iconName: "check"
            text: qsTr("Keep this picture")
            onTriggered: root.library.keepPicture(root.machine.id)
        }

        MenuItem {
            visible: root.kind === "chosen" && !root.showsScreenshot
            height: visible ? implicitHeight : 0
            iconName: "restart"
            text: qsTr("Take it by itself again")
            onTriggered: root.library.takePictureAgain(root.machine.id)
        }

        // A screenshot
        MenuItem {
            visible: root.showsScreenshot
            height: visible ? implicitHeight : 0
            iconName: "camera"
            text: qsTr("Use as its picture")
            onTriggered: root.library.usePicture(root.machine.id, root.current.file)
        }

        MenuItem {
            iconName: "copy"
            text: root.showsScreenshot ? qsTr("Copy the screenshot") : qsTr("Copy the picture")
            onTriggered: root.library.copyPicture(root.current.file)
        }

        MenuSeparator {
            visible: root.showsScreenshot || root.screenshots > 0
            height: visible ? implicitHeight : 0
        }

        MenuItem {
            visible: root.showsScreenshot
            height: visible ? implicitHeight : 0
            iconName: "folder"
            text: qsTr("Show in folder")
            onTriggered: root.library.showFile(root.current.file)
        }

        MenuItem {
            visible: !root.showsScreenshot && root.screenshots > 0
            height: visible ? implicitHeight : 0
            iconName: "folder"
            text: qsTr("Open the screenshots folder")
            detail: String(root.screenshots)
            onTriggered: root.commands.openScreenshots.run(root.machine)
        }
    }
}
