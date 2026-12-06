// The Pixels row of a screen's menu: sharp, or smoothed when scaled.
import QtQuick
import Beigebox.Ui

MenuControl {
    id: root

    property MachineScreen screen

    readonly property int shown: screen && screen.smooth ? 1 : 0

    text: qsTr("Pixels")

    Segmented {
        model: [qsTr("Sharp"), qsTr("Smooth")]
        currentIndex: root.shown
        Accessible.name: root.text
        onActivated: index => {
            root.screen.smooth = index === 1
            currentIndex = Qt.binding(() => root.shown)
        }
    }
}
