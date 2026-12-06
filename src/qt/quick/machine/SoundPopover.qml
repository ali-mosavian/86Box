// The sound panel the strip's sound button opens: mute, the volume, each
// source of the machine louder or quieter, and its MIDI music: the output,
// or None, a restart, resets to send and the synth's display.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

Popover {
    id: root

    property Sound sound: null
    // The keys of the window's mute command, as the user set them
    property string muteKeys: ""

    width: 344
    padding: 14

    function gainText(gain) {
        return gain === 0 ? qsTr("0 dB") : gain > 0 ? qsTr("+%1 dB").arg(gain) : qsTr("−%1 dB").arg(-gain)
    }

    contentItem: Column {
        spacing: 10

        Item {
            width: parent.width
            height: muteButton.height

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Sound")
                font.weight: Theme.weightSemiBold
            }

            Button {
                id: muteButton

                anchors.right: parent.right
                size: "small"
                iconName: root.sound && root.sound.muted ? "volume" : "mute"
                text: root.sound && root.sound.muted ? qsTr("Unmute") : qsTr("Mute")
                hint: root.muteKeys
                onClicked: root.sound.muted = !root.sound.muted
            }
        }

        Row {
            spacing: 10

            Label {
                width: 64
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Volume")
                color: Theme.fg2
            }

            Slider {
                id: volume

                width: 170
                // The same range as each source's and the More menu's
                from: root.sound ? root.sound.minGain : -18
                to: root.sound ? root.sound.maxGain : 18
                stepSize: 1
                snapMode: T.Slider.SnapAlways
                value: root.sound ? root.sound.volume : 0
                enabled: root.sound && !root.sound.muted
                onMoved: root.sound.volume = value
                Accessible.name: qsTr("Volume")
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("%1%").arg(root.sound ? root.sound.percentOf(volume.value) : 100)
                color: Theme.fg2
                font.pixelSize: Theme.smallSize
            }
        }

        Column {
            width: parent.width
            spacing: 4
            visible: root.sound && root.sound.sources.length > 0

            Rectangle {
                width: parent.width
                height: 1
                color: Theme.line
            }

            SectionLabel {
                topPadding: 6
                text: qsTr("Each source, louder or quieter")
            }

            // Many sources scroll
            Flickable {
                width: parent.width
                height: Math.min(sourceList.implicitHeight, 34 * 6)
                contentHeight: sourceList.implicitHeight
                clip: true
                interactive: contentHeight > height
                boundsBehavior: Flickable.StopAtBounds

                Column {
                    id: sourceList

                    width: parent.width
                    spacing: 4

                    Repeater {
                        model: root.sound ? root.sound.sources : []

                        delegate: Row {
                            id: sourceRow

                            required property var modelData
                            required property int index

                            spacing: 8
                            height: Math.max(30, nameLabel.implicitHeight + 6)

                            // Long names take two lines; the whole name is in the tooltip
                            Label {
                                id: nameLabel

                                width: 110
                                anchors.verticalCenter: parent.verticalCenter
                                text: sourceRow.modelData.name
                                color: Theme.fg2
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                T.ToolTip.visible: nameHover.hovered && nameLabel.truncated
                                T.ToolTip.text: sourceRow.modelData.name

                                HoverHandler {
                                    id: nameHover
                                }
                            }

                            Slider {
                                width: 110
                                anchors.verticalCenter: parent.verticalCenter
                                from: root.sound.minGain
                                to: root.sound.maxGain
                                stepSize: 1
                                snapMode: T.Slider.SnapAlways
                                value: sourceRow.modelData.gain
                                onMoved: root.sound.setGain(sourceRow.index, value)
                                Accessible.name: sourceRow.modelData.name
                            }

                            Label {
                                width: 44
                                anchors.verticalCenter: parent.verticalCenter
                                text: root.gainText(sourceRow.modelData.gain)
                                color: Theme.fg3
                                font.pixelSize: Theme.smallSize
                            }

                            Button {
                                anchors.verticalCenter: parent.verticalCenter
                                visible: sourceRow.modelData.gain !== 0
                                kind: "quiet"
                                size: "small"
                                iconName: "undo"
                                Accessible.name: qsTr("Back to 0 dB for %1").arg(sourceRow.modelData.name)
                                T.ToolTip.text: Accessible.name
                                T.ToolTip.visible: hovered
                                onClicked: root.sound.setGain(sourceRow.index, 0)
                            }
                        }
                    }
                }
            }
        }

        Column {
            width: parent.width
            spacing: 6
            visible: root.sound && root.sound.midiDevice >= 0

            Rectangle {
                width: parent.width
                height: 1
                color: Theme.line
            }

            SectionLabel {
                topPadding: 6
                text: qsTr("MIDI music")
            }

            Row {
                spacing: 8

                Pick {
                    width: 220
                    model: root.sound ? root.sound.midiDevices : []
                    searchable: false
                    currentIndex: root.sound ? root.sound.midiDevice : -1
                    onActivated: index => root.sound.midiDevice = index
                }

                Button {
                    kind: "quiet"
                    text: qsTr("Restart")
                    enabled: root.sound && root.sound.canRestartMidi
                    onClicked: root.sound.restartMidi()
                }
            }

            MenuItem {
                id: resetItem

                width: parent.width
                text: qsTr("Send a reset")
                iconName: "restart"
                enabled: root.sound && root.sound.canSendMidi
                onClicked: resets.popup(resetItem, resetItem.width - 6, 0)

                contentItem: ItemContent {
                    iconName: resetItem.iconName
                    text: resetItem.text
                    trailingIcon: "right"
                    trailingSmall: true
                    trailingColor: Theme.fg3
                }
            }

            CheckBox {
                visible: root.sound && root.sound.display !== ""
                text: qsTr("Show the MIDI display")
                checked: root.sound ? root.sound.displayShown : false
                onToggled: root.sound.displayShown = checked
            }
        }
    }

    Menu {
        id: resets

        MenuItem {
            text: qsTr("General MIDI on")
            onTriggered: root.sound.sendMidi(Sound.GeneralMidiOn)
        }

        MenuItem {
            text: qsTr("Roland GS reset")
            onTriggered: root.sound.sendMidi(Sound.RolandGsReset)
        }

        MenuItem {
            text: qsTr("Yamaha XG on")
            onTriggered: root.sound.sendMidi(Sound.YamahaXgOn)
        }

        MenuItem {
            text: qsTr("MT-32 reset")
            onTriggered: root.sound.sendMidi(Sound.Mt32Reset)
        }

        MenuSeparator {}

        MenuItem {
            text: qsTr("All notes off")
            subtext: qsTr("Stops notes that are stuck.")
            onTriggered: root.sound.sendMidi(Sound.AllNotesOff)
        }
    }
}
