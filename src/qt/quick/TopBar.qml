// The bar at the top of the library, its title bar where the frame is merged
// (TitleBar): the app's name and menus, the way into the command palette,
// and the button that makes a new machine. LibraryWindow holds it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

TitleBar {
    id: root

    property string productName: ""
    // The new machine button is the page's main action, unless the page has
    // another one
    property bool newMachineIsPrimary: true
    // MenuBarButtons, unless the system's menu bar holds the menus
    default property alias menus: menuRow.data
    property bool menusShown: true

    signal commandsRequested
    signal newMachineRequested

    tall: true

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

        visible: root.menusShown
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
