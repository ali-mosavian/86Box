// A developer window with the device strip on the design's sample machines:
// a simple one, an old one, a laptop, a narrow window, a file being dragged
// and one with many devices. N opens the next menu, panel or dialog, so
// scripts can take a picture of each.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui
import "SampleDevices.js" as Samples

Window {
    id: gallery

    property alias snapshotFolder: snapshot.folder
    property int shown: -1

    width: 1280
    height: 900
    visible: true
    color: Theme.bg
    title: "Beigebox device gallery"

    // What N opens, in turn
    readonly property var openings: [
        () => main.activate(0, main.itemOf(0)),
        () => main.openMenu(0, main.itemOf(0)),
        () => main.openMenu(2, main.itemOf(2)),
        () => main.openMenu(4, main.itemOf(4)),
        () => oldSample.strip.openMenu(0, oldSample.strip.itemOf(0)),
        () => main.openMenu(11, main.itemOf(11)),
        () => main.openMenu(9, main.itemOf(9)),
        () => laptopSample.strip.openMenu(3, laptopSample.strip.itemOf(3)),
        () => main.openList(main.moreItem),
        () => main.activate(13, main.itemOf(13)),
        () => sampleSound.displayShown = true,
        () => main.trigger(0, { "id": "new", "ask": "image" }, {}),
        () => {
            main.trigger(4, { "id": "newZip", "ask": "image" }, {})
            manyDevices.showMaking(true, 0.64, "160 of 250 MB")
        },
        () => main.trigger(11, { "id": "newFlash", "ask": "image" }, {}),
        () => main.trigger(0, { "id": "newMd", "ask": "image" }, {}),
        () => main.trigger(0, { "id": "newTape", "ask": "image" }, {}),
        () => main.trigger(2, { "id": "blankCdr", "ask": "image" }, {}),
        () => manyDevices.tell("DISK9.IMG is not a floppy image this drive can read.")
    ]

    function next() {
        manyDevices.showMaking(false, -1, "")
        sampleSound.displayShown = false
        for (const sample of [oldSample, laptopSample, mainSample])
            sample.strip.closeAll()
        shown = (shown + 1) % openings.length
        Qt.callLater(openings[shown])
    }

    Snapshot {
        id: snapshot

        window: gallery
    }

    Shortcut {
        sequence: "N"
        context: Qt.ApplicationShortcut
        onActivated: gallery.next()
    }

    Sound {
        id: sampleSound

        volume: -2
        sources: [{ "name": "Sound Blaster 16", "gain": 0 }, { "name": "CD audio", "gain": -6 },
                  { "name": "PC speaker", "gain": 0 }]
        midiDevices: ["None", "FluidSynth, on this computer", "Roland MT-32, emulated"]
        midiDevice: 1
        display: "Roland MT-32"
        displayText: "Lands of Lore  v1.02"
    }

    component Sample: Column {
        property alias title: caption.text
        property alias devices: strip.devices
        property alias stripWidth: strip.width
        property alias dragged: strip.dragged
        readonly property alias strip: strip

        spacing: 6

        SectionLabel {
            id: caption
        }

        Rectangle {
            width: strip.width + 2
            height: strip.height + 2
            color: "transparent"
            border.color: Theme.line

            DeviceStrip {
                id: strip

                x: 1
                y: 1
                width: 1200
            }
        }
    }

    Column {
        x: 24
        y: 20
        spacing: 18

        Sample {
            title: "A simple machine"
            devices: StaticDevices {
                list: Samples.simple()
                sound: sampleSound
            }
        }

        Sample {
            id: oldSample

            title: "An old machine: cassette, cartridges, board lights, slow CPU, monitor asleep"
            devices: StaticDevices {
                list: Samples.old()
                sound: sampleSound
            }
        }

        Sample {
            id: laptopSample

            title: "A laptop: PC Card sockets and USB ports"
            devices: StaticDevices {
                list: Samples.laptop()
                sound: sampleSound
            }
        }

        Sample {
            title: "A narrow window: fewest first"
            stripWidth: 520
            devices: StaticDevices {
                list: Samples.many()
                sound: sampleSound
            }
        }

        Sample {
            title: "Dragging DISK3.IMG: the drives that take it light up"
            dragged: "file:///images/DISK3.IMG"
            devices: StaticDevices {
                list: Samples.many()
                sound: sampleSound
            }
        }
    }

    Sample {
        id: mainSample

        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        x: 24
        title: "Many devices (N opens the next menu, panel or dialog)"
        devices: StaticDevices {
            id: manyDevices

            list: Samples.many()
            forms: Samples.forms
            sound: sampleSound
        }
    }

    readonly property DeviceStrip main: mainSample.strip
}
