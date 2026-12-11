// A screen's sizes as entries (MenuEntries.js): the scales it lists, the
// large ones in their own submenu, Fit when asked for, and an exact size.
// The window's More › Screen › Other sizes (SizeMenu) lists the rarely used
// scales its Size row leaves out; the macOS menu bar's View › Size lists
// them all, with Fit.
import QtQuick
import Beigebox.Ui

QtObject {
    id: root

    property MachineScreen screen
    // The scales listed, by their step in the emulator's settings
    property var steps: []
    // Whether Fit is one of them
    property bool fit: false

    signal exactSizeRequested

    readonly property var scales: ["0.5×", "1×", "1.5×", "2×", "3×", "4×", "5×", "6×", "7×", "8×"]
    readonly property var large: [6, 7, 8, 9]
    readonly property int current: screen && screen.sizing === MachineScreen.Scaled ? screen.scale : -1

    function scaleEntry(step) {
        return { "kind": "radio", "text": scales[step], "checked": current === step, "run": () => screen.setScale(step) }
    }

    readonly property var entries: !screen ? [] : steps.map(step => scaleEntry(step)).concat([
        { "kind": "submenu", "text": qsTr("%1 to %2").arg(scales[large[0]]).arg(scales[large[large.length - 1]]),
          "entries": large.map(step => scaleEntry(step)) }
    ]).concat(fit ? [
        { "kind": "radio", "text": qsTr("Fit"), "checked": screen.sizing === MachineScreen.FitWindow,
          "run": () => screen.fitWindow() }
    ] : []).concat([
        { "kind": "separator" },
        { "text": qsTr("An exact size…"),
          "detail": screen.exactSize.width > 0 ? qsTr("%1 × %2").arg(screen.exactSize.width).arg(screen.exactSize.height) : "",
          "run": () => root.exactSizeRequested() }
    ])
}
