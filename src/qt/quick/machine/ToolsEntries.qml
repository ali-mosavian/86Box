// The Tools menu as entries (MenuEntries.js): screenshots, printed pages,
// the log, the slow CPU mode, and the tools for developers, the Vérité's in
// a build made with them. The window's More › Tools (ToolsMenu) and the
// macOS menu bar's Tools menu draw it.
import QtQuick
import Beigebox.Ui
import "MenuEntries.js" as MenuEntries

QtObject {
    id: root

    property Machine machine
    readonly property VeriteDebug verite: machine ? machine.tools.verite : null

    signal logRequested
    // A form of options to show, and what takes its values
    signal optionsRequested(string title, var fields, var apply)

    readonly property var buses: machine ? machine.tools.slotBuses : []
    readonly property bool tracing: machine !== null && machine.tools.tracing

    readonly property var entries: !machine ? [] : [
        MenuEntries.keyed(machine, "screenshot", {
            "id": "screenshot", "iconName": "camera", "text": qsTr("Save a screenshot"),
            "run": () => machine.files.screenshot(false, false) }),
        MenuEntries.keyed(machine, "copy_screenshot", {
            "iconName": "copy", "text": qsTr("Copy a screenshot"),
            "run": () => machine.files.screenshot(false, true) }),
        MenuEntries.keyed(machine, "raw_screenshot", {
            "text": qsTr("Save a raw screenshot"),
            "subtext": qsTr("The machine's own pixels, before size, shape and effects."),
            "run": () => machine.files.screenshot(true, false) }),
        MenuEntries.keyed(machine, "copy_raw_screenshot", {
            "text": qsTr("Copy a raw screenshot"),
            "run": () => machine.files.screenshot(true, true) }),
        { "iconName": "folder", "text": qsTr("Open the screenshots folder"),
          "run": () => machine.files.openScreenshotFolder() },
        { "kind": "separator" },
        { "iconName": "printer", "text": qsTr("Printed pages"),
          "subtext": qsTr("Opens the folder this machine's printers print into."),
          "run": () => machine.files.openPrinterFolder() },
        { "iconName": "list", "text": qsTr("Log"), "run": () => root.logRequested() },
        MenuEntries.keyed(machine, "force_interpretation", {
            "kind": "check", "checked": machine.tools.slowCpu, "text": qsTr("Force the slow CPU mode"),
            "subtext": qsTr("For software that fails in fast mode."), "enabled": machine.tools.canSlowCpu,
            "run": () => machine.tools.slowCpu = !machine.tools.slowCpu }),
        { "kind": "separator" },
        { "kind": "section", "text": qsTr("For developers") },
        { "iconName": "code", "text": qsTr("Memory viewer"), "run": () => machine.openMemoryViewer() }
    ].concat(buses.length > 0 ? [
        { "iconName": "chip", "text": qsTr("Slot list: %1").arg(buses.join(", ")),
          "run": () => machine.openSlotList("") }
    ] : []).concat(machine.tools.canTrace ? [
        { "iconName": "rec", "text": tracing ? qsTr("End the trace") : qsTr("Begin a trace"),
          "subtext": tracing ? "" : qsTr("Becomes \"End the trace\" while one is recording."),
          "run": () => machine.tools.tracing = !machine.tools.tracing }
    ] : []).concat([
        MenuEntries.keyed(machine, "nmi", {
            "iconName": "bolt", "text": qsTr("Send a non-maskable interrupt"),
            "run": () => machine.tools.sendNmi() })
    ]).concat(verite ? [
        { "kind": "section", "text": qsTr("Vérité") },
        { "text": qsTr("Dynarec settings…"),
          "run": () => root.optionsRequested(qsTr("Vérité dynarec settings"), verite.dynarec,
                                             values => verite.setDynarec(values)) },
        { "kind": "check", "checked": verite.multipassDepth,
          "text": qsTr("Allow one depth step in multipass blending"),
          "run": () => verite.multipassDepth = !verite.multipassDepth },
        { "text": qsTr("Clock overrides…"),
          "run": () => root.optionsRequested(qsTr("Vérité clock overrides"), verite.clocks,
                                             values => verite.setClocks(values)) },
        { "text": qsTr("Log dynarec statistics"), "run": () => verite.logStatistics() }
    ] : [])
}
