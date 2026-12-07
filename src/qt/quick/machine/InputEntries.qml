// The Mouse and keyboard menu as entries (MenuEntries.js): what the pointer
// acts as, the tablet's tool, and how keys reach the machine. The window's
// More › Mouse and keyboard (InputMenu) and the macOS menu bar's Devices ›
// Mouse and keyboard draw it.
import QtQuick
import Beigebox.Ui

QtObject {
    id: root

    property Machine machine

    readonly property MachineMouse mouse: machine ? machine.mouse : null
    readonly property bool hasTool: mouse !== null && mouse.hasTabletTool

    function mode(text, value, enabled) {
        return { "kind": "radio", "text": text, "checked": mouse.mode === value, "enabled": enabled,
                 "run": () => mouse.mode = value }
    }

    function tool(text, value) {
        return { "kind": "radio", "text": text, "checked": mouse.tabletTool === value, "enabled": hasTool,
                 "run": () => mouse.tabletTool = value }
    }

    readonly property var entries: !machine ? [] : [
        { "kind": "section", "text": qsTr("The pointer acts as") },
        mode(qsTr("A mouse"), MachineMouse.Mouse, mouse.canMouse),
        mode(qsTr("A tablet"), MachineMouse.Tablet, mouse.canTablet),
        mode(qsTr("A tablet, with a crosshair"), MachineMouse.TabletCross, mouse.canTablet),
        { "kind": "section", "text": qsTr("Tablet tool") },
        tool(qsTr("Pen"), MachineMouse.Pen),
        tool(qsTr("Puck"), MachineMouse.Puck),
        { "kind": "separator" },
        { "kind": "check", "checked": machine.keyboard.needsCapture,
          "text": qsTr("Keys reach the machine only while the mouse is captured"),
          "run": () => machine.keyboard.needsCapture = !machine.keyboard.needsCapture },
        { "kind": "check", "checked": machine.keyboard.rightCtrlIsLeftAlt, "text": qsTr("Right Ctrl acts as left Alt"),
          "subtext": qsTr("For keyboards without AltGr habits."),
          "run": () => machine.keyboard.rightCtrlIsLeftAlt = !machine.keyboard.rightCtrlIsLeftAlt },
        { "kind": "check", "checked": mouse.everyFrame, "text": qsTr("Update the mouse every frame"),
          "subtext": qsTr("Smoother in some games, a little slower."),
          "run": () => mouse.everyFrame = !mouse.everyFrame }
    ]
}
