// Where a new machine's install disc is given: a CD or floppy image, from
// its picker or dropped on it. Optional: the image goes in the machine's
// drive as it is made, and the machine starts from it. FirstRun shows it
// under the setups with its title and note inside; NewMachineDialog's
// ready-made page under its own heading.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    // The image given, a file URL; empty for none
    property url image
    readonly property bool given: image.toString() !== ""
    readonly property string fileName: given ? decodeURIComponent(image.toString().replace(/^.*\//, "")) : ""
    // Shown inside, as on first run
    property string title: ""
    property string note: ""

    implicitWidth: 480
    implicitHeight: 56

    // The plan of Library.create with the image, if any
    function planWith(plan) {
        return given ? Object.assign({ "disc": image }, plan) : plan
    }

    // The frame, dashed, as a place to drop on; lit while a file is over it
    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: drop.containsDrag ? Theme.sel : "transparent"
    }

    Canvas {
        id: frame

        anchors.fill: parent
        onPaint: {
            const context = getContext("2d")
            context.reset()
            context.strokeStyle = drop.containsDrag ? Theme.accent : Theme.line2
            context.lineWidth = 1
            context.setLineDash([4, 3])
            const r = Theme.radius
            const w = width - 1
            const h = height - 1
            context.beginPath()
            context.roundedRect(0.5, 0.5, w, h, r, r)
            context.stroke()
        }
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()

        Connections {
            target: Theme

            function onDarkChanged() {
                frame.requestPaint()
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        spacing: 12

        Icon {
            name: "cd"
            color: Theme.fg3
        }

        Label {
            visible: root.title !== ""
            text: root.title
            font.weight: Theme.weightSemiBold
        }

        Label {
            Layout.fillWidth: true
            mono: root.given
            text: root.given ? root.fileName : qsTr("Drop a CD or floppy image here")
            color: root.given ? Theme.fg : Theme.fg2
        }

        Label {
            visible: root.note !== "" && !root.given
            text: root.note
            font.pixelSize: Theme.smallSize
            color: Theme.fg3
        }

        Button {
            visible: root.given
            kind: "quiet"
            iconName: "x"
            Accessible.name: qsTr("Take it out")
            onClicked: root.image = ""
        }

        Button {
            text: Phrases.insertImage()
            onClicked: picker.ask()
        }
    }

    DropArea {
        id: drop

        anchors.fill: parent
        keys: ["text/uri-list"]
        onContainsDragChanged: frame.requestPaint()
        onDropped: drop => {
            if (drop.urls.length === 0)
                return
            root.image = drop.urls[0]
            drop.accept()
        }
    }

    PathPickerLoader {
        id: picker

        objectName: "discPicker"
        folder: false
        title: qsTr("Pick an install disc")
        nameFilters: [qsTr("Disc and floppy images (*.iso *.cue *.bin *.ccd *.mds *.nrg *.chd *.img *.ima *.86f *.fdi *.imd *.td0 *.dsk *.vfd *.flp)"),
                      qsTr("All files (*)")]
        onPicked: path => root.image = path
    }
}
