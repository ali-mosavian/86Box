// The Mouse and keyboard submenu of More: what the pointer acts as, the
// tablet's tool, and how keys reach the machine.
import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property Machine machine

    readonly property int mode: machine ? machine.mouse.mode : MachineMouse.Mouse
    readonly property bool hasTool: machine !== null && machine.mouse.hasTabletTool

    title: qsTr("Mouse and keyboard")
    iconName: "mouse"

    MenuSection {
        text: qsTr("The pointer acts as")
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.mode === MachineMouse.Mouse
        text: qsTr("A mouse")
        enabled: root.machine !== null && root.machine.mouse.canMouse
        onTriggered: root.machine.mouse.mode = MachineMouse.Mouse
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.mode === MachineMouse.Tablet
        text: qsTr("A tablet")
        enabled: root.machine !== null && root.machine.mouse.canTablet
        onTriggered: root.machine.mouse.mode = MachineMouse.Tablet
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.mode === MachineMouse.TabletCross
        text: qsTr("A tablet, with a crosshair")
        enabled: root.machine !== null && root.machine.mouse.canTablet
        onTriggered: root.machine.mouse.mode = MachineMouse.TabletCross
    }

    MenuSection {
        text: qsTr("Tablet tool")
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.machine !== null && root.machine.mouse.tabletTool === MachineMouse.Pen
        text: qsTr("Pen")
        enabled: root.hasTool
        onTriggered: root.machine.mouse.tabletTool = MachineMouse.Pen
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.machine !== null && root.machine.mouse.tabletTool === MachineMouse.Puck
        text: qsTr("Puck")
        enabled: root.hasTool
        onTriggered: root.machine.mouse.tabletTool = MachineMouse.Puck
    }

    MenuSeparator {}

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.keyboard.needsCapture
        text: qsTr("Keys reach the machine only while the mouse is captured")
        onTriggered: root.machine.keyboard.needsCapture = !ticked
    }

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.keyboard.rightCtrlIsLeftAlt
        text: qsTr("Right Ctrl acts as left Alt")
        subtext: qsTr("For keyboards without AltGr habits.")
        onTriggered: root.machine.keyboard.rightCtrlIsLeftAlt = !ticked
    }

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.mouse.everyFrame
        text: qsTr("Update the mouse every frame")
        subtext: qsTr("Smoother in some games, a little slower.")
        onTriggered: root.machine.mouse.everyFrame = !ticked
    }
}
