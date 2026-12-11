// The star after a favourite's name, in the Library's list and table and in
// New machine's list of machines to copy. ScreenRowContent and MachineTable
// show it.
import QtQuick
import Beigebox.Ui

Icon {
    name: "star"
    filled: true
    small: true
    color: Theme.warn

    Accessible.role: Accessible.StaticText
    Accessible.name: qsTr("Favourite")
}
