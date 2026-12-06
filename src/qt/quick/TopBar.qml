// The bar at the top of the library: the app's name and menus, the way into
// the command palette, and the button that makes a new machine. LibraryWindow
// holds it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    property string productName: ""
    // The new machine button is the page's main action, unless the page has
    // another one
    property bool newMachineIsPrimary: true
    // MenuBarButtons
    default property alias menus: menuRow.data

    signal commandsRequested
    signal newMachineRequested

    implicitHeight: 49
    color: Theme.panel

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.line
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        anchors.bottomMargin: 1
        spacing: 12

        Row {
            spacing: 8

            Image {
                anchors.verticalCenter: parent.verticalCenter
                width: 26
                height: 26
                source: "image://appicon/"
                sourceSize.width: 52
                sourceSize.height: 52
                smooth: true
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: root.productName
                font.pixelSize: Theme.largeSize
                font.weight: Theme.weightSemiBold
            }
        }

        Row {
            id: menuRow

            spacing: 2
        }

        // The palette's field sits in the middle of the room that is left
        Item {
            Layout.fillWidth: true
        }

        CommandField {
            Layout.fillWidth: true
            Layout.minimumWidth: 200
            Layout.maximumWidth: implicitWidth
            onClicked: root.commandsRequested()
        }

        Item {
            Layout.fillWidth: true
        }

        Button {
            kind: root.newMachineIsPrimary ? "primary" : "default"
            iconName: "plus"
            text: qsTr("New machine")
            onClicked: root.newMachineRequested()
        }
    }
}
