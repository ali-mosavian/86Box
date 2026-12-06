// An action that reads as a link: accent text, underlined. Notes, banners and
// picks use it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.AbstractButton {
    id: control

    implicitWidth: label.implicitWidth
    implicitHeight: label.implicitHeight
    padding: 0
    hoverEnabled: true
    // An action leaves the keys where they were when clicked, so a list's or
    // table's keys keep working; Tab still reaches it
    focusPolicy: Qt.TabFocus
    opacity: enabled ? 1 : Theme.disabledOpacity
    font.family: Theme.sans
    font.pixelSize: Theme.textSize

    Accessible.role: Accessible.Link
    Accessible.name: text

    contentItem: Label {
        id: label

        text: control.text
        font.pixelSize: control.font.pixelSize
        font.weight: control.font.weight
        color: control.hovered ? Theme.fg : Theme.accent
        // Plex draws its underline close to the letters; CSS sets it 2 px below
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            y: parent.baselineOffset + 2
            height: 1
            color: parent.color
        }
    }

    background: Item {
        FocusRing {
            visible: control.visualFocus
            baseRadius: 2
        }
    }
}
