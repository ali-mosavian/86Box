// The bar at the top of the library, its title bar where the frame is merged
// (TitleBar): the app's name and menus, the way into the command palette,
// and the button that makes a new machine. LibraryWindow holds it, and opens
// its menus from the keys through it.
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

    // The menus the keys reach: those shown and on, in the bar's order
    function menuButtons() {
        const buttons = []
        for (let i = 0; i < menuRow.children.length; i++) {
            const button = menuRow.children[i]
            if (button.menu !== undefined && button.visible && button.enabled)
                buttons.push(button)
        }
        return buttons
    }

    // Opens the first menu from the keys, or closes the one open, as Alt
    // and F10 do
    function toggleMenus() {
        const buttons = menuButtons()
        const open = buttons.find(button => button.menu && button.menu.visible)
        if (open)
            open.menu.close()
        else if (buttons.length > 0)
            buttons[0].openFromKeys()
    }

    // Opens the menu beside a button's, round the bar
    function stepMenu(from, direction) {
        const buttons = menuButtons()
        const at = buttons.indexOf(from)
        if (at < 0)
            return
        from.menu.close()
        buttons[(at + direction + buttons.length) % buttons.length].openFromKeys()
    }

    Component.onCompleted: {
        for (let i = 0; i < menuRow.children.length; i++) {
            const button = menuRow.children[i]
            if (button.stepped)
                button.stepped.connect(direction => root.stepMenu(button, direction))
        }
    }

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
