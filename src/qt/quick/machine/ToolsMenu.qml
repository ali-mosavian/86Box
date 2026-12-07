// The Tools submenu of More, drawn from ToolsEntries: screenshots, printed
// pages, the log, the slow CPU mode, and the tools for developers.
import QtQuick
import Beigebox.Ui

EntryMenu {
    id: root

    property Machine machine

    signal logRequested
    // A form of options to show, and what takes its values
    signal optionsRequested(string title, var fields, var apply)

    readonly property ToolsEntries tools: ToolsEntries {
        machine: root.machine
        onLogRequested: root.logRequested()
        onOptionsRequested: (title, fields, apply) => root.optionsRequested(title, fields, apply)
    }

    title: qsTr("Tools")
    iconName: "code"
    entries: tools.entries
}
