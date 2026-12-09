// A heading that opens and closes what is under it, such as the details of
// an error. Put the content in it; it shows while open.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

Column {
    id: root

    property string text: ""
    // A dim word after the heading, such as what the content needs
    property string note: ""
    property bool open: false
    default property alias content: body.data

    spacing: 6

    T.AbstractButton {
        id: heading

        width: root.width
        implicitHeight: 32
        padding: 0
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        font.family: Theme.sans
        font.pixelSize: Theme.textSize
        font.weight: Theme.weightMedium

        Accessible.role: Accessible.Button
        Accessible.name: root.text

        contentItem: Row {
            spacing: 8

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: root.open ? "down" : "right"
                small: true
                color: heading.hovered ? Theme.fg : Theme.fg2
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: root.text
                font.pixelSize: heading.font.pixelSize
                font.weight: heading.font.weight
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.note !== ""
                text: root.note
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }
        }

        background: Item {
            FocusRing {
                visible: heading.visualFocus
                baseRadius: Theme.radiusControl
            }
        }

        onClicked: root.open = !root.open
    }

    Item {
        id: body

        width: root.width
        height: childrenRect.height
        visible: root.open
    }
}
