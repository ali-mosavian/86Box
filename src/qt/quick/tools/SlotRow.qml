// A row of the slot list under its columns: the columns' titles, or a card's
// texts, each cell as wide as widths says. A PCI card's add-in slot follows
// its address, dimmed. SlotListWindow's table is made of them.
pragma ComponentBehavior: Bound

import QtQuick
import Beigebox.Ui

Rectangle {
    id: root

    // { role, title } for each column, in order
    property var columns: []
    // Each column's width by role, its padding in
    property var widths: ({})
    // The roles whose texts are codes, shown in the mono face
    property var codes: []
    // The card's model data, or none for the titles
    property var card: null

    implicitHeight: card ? 40 : 34
    color: "transparent"

    Row {
        height: parent.height

        Repeater {
            model: root.columns

            delegate: Item {
                id: cell

                required property var modelData
                readonly property bool code: root.codes.indexOf(modelData.role) >= 0
                readonly property string place: root.card && modelData.role === "slot" ? (root.card.place || "") : ""

                width: root.widths[modelData.role] || 0
                height: root.height

                Row {
                    x: 12
                    width: parent.width - 24
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 8

                    Label {
                        width: Math.min(implicitWidth, parent.width - (cell.place !== "" ? placeLabel.implicitWidth + 8 : 0))
                        text: root.card ? (root.card[cell.modelData.role] || "") : cell.modelData.title
                        font.family: root.card && cell.code ? Theme.mono : Theme.sans
                        font.pixelSize: root.card && !cell.code ? Theme.textSize : Theme.smallSize
                        font.weight: root.card ? Theme.weightRegular : Theme.weightMedium
                        color: root.card ? Theme.fg : Theme.fg3
                        elide: Text.ElideRight
                    }

                    Label {
                        id: placeLabel

                        visible: cell.place !== ""
                        text: cell.place
                        font.pixelSize: Theme.smallSize
                        color: Theme.fg3
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.line
    }
}
