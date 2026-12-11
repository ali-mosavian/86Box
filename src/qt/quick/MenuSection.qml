// A small heading inside a menu, such as "Used lately". Menus group their
// items with it.
import QtQuick
import Beigebox.Ui

Item {
    property alias text: label.text

    implicitWidth: label.implicitWidth + 20
    implicitHeight: 26

    SectionLabel {
        id: label

        x: 10
        y: 8
        height: 16
    }
}
