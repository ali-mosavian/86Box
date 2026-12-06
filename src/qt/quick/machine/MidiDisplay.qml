// The MIDI display: the text the machine sends to the synth's own screen,
// such as an MT-32's, on a small card that stays over the window while the
// sound panel's "Show the MIDI display" is on. The window places it; in
// full screen it sits in the bottom-left corner.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

Popover {
    id: root

    property Sound sound: null

    visible: sound !== null && sound.displayShown && sound.display !== ""
    width: 300
    padding: 12
    focus: false
    closePolicy: T.Popup.NoAutoClose

    contentItem: Column {
        spacing: 10

        Item {
            width: parent.width
            height: 24

            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.iconSize
                    height: Theme.iconSize
                    name: "music"
                    color: Theme.fg3
                }

                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("MIDI display")
                    font.weight: Theme.weightSemiBold
                }

                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.sound ? root.sound.display : ""
                    color: Theme.fg3
                    font.pixelSize: Theme.smallSize
                }
            }

            Button {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                kind: "quiet"
                size: "small"
                iconName: "x"
                Accessible.name: qsTr("Close the MIDI display")
                onClicked: root.sound.displayShown = false
            }
        }

        // The synth's own screen when the machine draws it, else its text
        PaintedImage {
            id: lcdImage

            width: parent.width
            height: width * aspect
            visible: !empty

            // A machine without sound leaves it empty
            Binding on image {
                when: root.sound !== null
                value: root.sound ? root.sound.displayImage : null
            }
        }

        Rectangle {
            width: parent.width
            height: 44
            visible: lcdImage.empty
            radius: Theme.radiusSmall
            // An LCD's own colors, the same in light and dark
            color: "#1D2A12"

            Text {
                anchors.centerIn: parent
                text: root.sound ? root.sound.displayText : ""
                color: "#B7E36A"
                font.family: Theme.mono
                font.pixelSize: 18
                font.letterSpacing: 2
            }
        }

        Label {
            width: parent.width
            text: qsTr("The text the machine sends to the synth's own screen.")
            color: Theme.fg3
            font.pixelSize: Theme.smallSize
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
    }
}
