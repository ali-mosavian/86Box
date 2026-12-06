// The shape as one tick in a screen's menu, "Keep the 4:3 shape", for the
// machines that draw for a 4:3 monitor; off, the picture is as drawn. A
// monitor with a shape of its own gets ShapeRow instead.
import QtQuick
import Beigebox.Ui

MenuItem {
    id: root

    property MachineScreen screen

    visible: screen !== null && screen.monitorShape === ""
    height: visible ? implicitHeight : 0
    checkable: true
    ticked: screen !== null && screen.shape === MachineScreen.Tube
    text: qsTr("Keep the 4:3 shape")
    onTriggered: screen.shape = ticked ? MachineScreen.AsDrawn : MachineScreen.Tube
}
