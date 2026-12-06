// A machine in the library's list: a picture of its screen, its name, its
// state and its main parts. A PictureRow; MachineList and NewMachineDialog
// list machines with it.
import QtQuick
import Beigebox.Ui

PictureRow {
    id: control

    // The machine, by the names of the Library's roles, so a list's model
    // fills them in
    required name
    required spec
    required property int status
    required property string problem
    required property var lastUsed
    required property url screenshot

    picture: screenshot

    trailing: MachineStatus {
        status: control.status
        problem: control.problem
        lastUsed: control.lastUsed
        neutralColor: control.dim
    }
}
