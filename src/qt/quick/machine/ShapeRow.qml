// The Shape row of a screen's menu, for a machine whose monitor has a shape
// of its own: 4:3, that shape, or as the machine draws it. Other machines
// get KeepShapeItem instead.
import QtQuick
import Beigebox.Ui

MenuControl {
    id: root

    property MachineScreen screen

    readonly property var shapes: [MachineScreen.Tube, MachineScreen.Monitor, MachineScreen.AsDrawn]
    readonly property int shown: screen ? shapes.indexOf(screen.shape) : -1

    visible: screen !== null && screen.monitorShape !== ""
    height: visible ? implicitHeight : 0
    text: qsTr("Shape")

    Segmented {
        model: ["4:3", qsTr("Its own"), qsTr("As drawn")]
        currentIndex: root.shown
        Accessible.name: root.text
        onActivated: index => {
            root.screen.shape = root.shapes[index]
            currentIndex = Qt.binding(() => root.shown)
        }
    }
}
