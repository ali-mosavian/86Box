// A row in a menu that picks one of a few settings in place, such as
// "The deck is set to" Play or Record. activated gives the picked index.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    property alias text: label.text
    property alias model: choice.model
    property alias currentIndex: choice.currentIndex

    signal activated(int index)

    implicitWidth: label.implicitWidth + choice.implicitWidth + 32
    implicitHeight: 40

    Label {
        id: label

        x: 10
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.fg2
    }

    Segmented {
        id: choice

        anchors.right: parent.right
        anchors.rightMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        onActivated: index => root.activated(index)
    }
}
