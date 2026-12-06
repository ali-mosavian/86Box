// Keys and what they do, side by side, such as "Enter Start". FootBar and
// CommandPalette show them.
pragma ComponentBehavior: Bound

import QtQuick
import Beigebox.Ui

Row {
    id: root

    // { key, text } for each; key may be a list, for keys shown apart
    property var hints: []

    spacing: 16

    Repeater {
        model: root.hints

        delegate: Row {
            id: hint

            required property var modelData

            spacing: 6

            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4

                Repeater {
                    model: [].concat(hint.modelData.key)

                    delegate: KeyHint {
                        required property string modelData

                        text: modelData
                    }
                }
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: hint.modelData.text
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }
        }
    }
}
