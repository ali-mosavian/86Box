// Keys and what they do, side by side, such as "Enter Start". FootBar and
// CommandPalette show them.
pragma ComponentBehavior: Bound

import QtQuick
import Beigebox.Ui

Row {
    id: root

    // { key, text } for each; key may be a list, for keys shown apart, or
    // an empty one for a hint with no key
    property var hints: []

    spacing: 16

    Repeater {
        model: root.hints

        delegate: Row {
            id: hint

            required property var modelData

            spacing: 6

            // Some hints have no key, such as typing a name
            Row {
                anchors.verticalCenter: parent.verticalCenter
                visible: [].concat(hint.modelData.key).length > 0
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
