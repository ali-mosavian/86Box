// A short upright line between groups of a bar's buttons.
import QtQuick
import Beigebox.Ui

Item {
    implicitWidth: 9
    implicitHeight: 18

    Rectangle {
        anchors.centerIn: parent
        width: 1
        height: 18
        color: Theme.line
    }
}
