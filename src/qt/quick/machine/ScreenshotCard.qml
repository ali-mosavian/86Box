// "Screenshot saved" at the top right of a machine's screen: a small picture,
// the file's name, and Show in folder, Copy and Use as its picture, which
// makes it the machine's picture in the Library. A copied screenshot says
// "Screenshot copied" with no name. It goes after four seconds, or once the
// mouse leaves it. show() brings it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    property Machine machine
    // The saved file, or empty for a copy
    property string file: ""
    property bool shown: false

    function show(file) {
        root.file = file
        shown = true
        lasting.restart()
    }

    // As wide as its links need, the name cut short to fit
    implicitWidth: Math.max(300, card.implicitWidth)
    implicitHeight: card.implicitHeight
    visible: shown

    Accessible.role: Accessible.AlertMessage
    Accessible.name: title.text

    Timer {
        id: lasting

        interval: 4000
        onTriggered: if (!hover.hovered) root.shown = false
    }

    HoverHandler {
        id: hover

        onHoveredChanged: if (!hovered && !lasting.running) root.shown = false
    }

    PopoverFrame {
        anchors.fill: parent
    }

    RowLayout {
        id: card

        width: parent.width
        spacing: 10

        Image {
            Layout.margins: 8
            Layout.rightMargin: 0
            Layout.preferredWidth: 64
            Layout.preferredHeight: 48
            visible: root.file !== ""
            source: root.file !== "" ? "file:" + root.file : ""
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize.width: 128
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            Layout.leftMargin: root.file !== "" ? 0 : 10
            spacing: 0

            Label {
                id: title

                Layout.fillWidth: true
                Layout.preferredWidth: 0
                text: root.file !== "" ? qsTr("Screenshot saved") : qsTr("Screenshot copied")
                font.weight: Theme.weightSemiBold
            }

            Label {
                Layout.fillWidth: true
                Layout.preferredWidth: 0
                visible: root.file !== ""
                mono: true
                text: root.file.slice(root.file.lastIndexOf("/") + 1)
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }

            Row {
                visible: root.file !== ""
                spacing: 12

                LinkButton {
                    text: qsTr("Show in folder")
                    font.pixelSize: Theme.smallSize
                    onClicked: root.machine.files.openScreenshotFolder()
                }

                LinkButton {
                    text: qsTr("Copy")
                    font.pixelSize: Theme.smallSize
                    onClicked: root.machine.files.copyPicture(root.file)
                }

                LinkButton {
                    text: qsTr("Use as its picture")
                    font.pixelSize: Theme.smallSize
                    onClicked: root.machine.files.useAsPicture(root.file)
                }
            }
        }
    }
}
