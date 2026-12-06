// The Mouse and keyboard submenu of More: what the pointer acts as, the
// tablet's tool, and how keys reach the machine.
import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property Machine machine

    readonly property int mode: machine ? machine.pointerMode : Machine.Mouse
    readonly property bool hasTool: machine !== null && machine.hasTabletTool

    title: qsTr("Mouse and keyboard")
    iconName: "mouse"

    MenuSection {
        text: qsTr("The pointer acts as")
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.mode === Machine.Mouse
        text: qsTr("A mouse")
        enabled: root.machine !== null && root.machine.canMouse
        onTriggered: root.machine.pointerMode = Machine.Mouse
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.mode === Machine.Tablet
        text: qsTr("A tablet")
        enabled: root.machine !== null && root.machine.canTablet
        onTriggered: root.machine.pointerMode = Machine.Tablet
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.mode === Machine.TabletCross
        text: qsTr("A tablet, with a crosshair")
        enabled: root.machine !== null && root.machine.canTablet
        onTriggered: root.machine.pointerMode = Machine.TabletCross
    }

    MenuSection {
        text: qsTr("Tablet tool")
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.machine !== null && root.machine.tabletTool === Machine.Pen
        text: qsTr("Pen")
        enabled: root.hasTool
        onTriggered: root.machine.tabletTool = Machine.Pen
    }

    MenuItem {
        checkable: true
        radio: true
        ticked: root.machine !== null && root.machine.tabletTool === Machine.Puck
        text: qsTr("Puck")
        enabled: root.hasTool
        onTriggered: root.machine.tabletTool = Machine.Puck
    }

    MenuSeparator {}

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.keysNeedCapture
        text: qsTr("Keys reach the machine only while the mouse is captured")
        onTriggered: root.machine.keysNeedCapture = !ticked
    }

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.rightCtrlIsLeftAlt
        text: qsTr("Right Ctrl acts as left Alt")
        subtext: qsTr("For keyboards without AltGr habits.")
        onTriggered: root.machine.rightCtrlIsLeftAlt = !ticked
    }

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.mouseEveryFrame
        text: qsTr("Update the mouse every frame")
        subtext: qsTr("Smoother in some games, a little slower.")
        onTriggered: root.machine.mouseEveryFrame = !ticked
    }
}
