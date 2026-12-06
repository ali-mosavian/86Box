// The Tools submenu of More: screenshots, printed pages, the log, the slow
// CPU mode, and the tools for developers.
import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property Machine machine

    signal logRequested

    function keys(name) {
        return machine ? (machine.keys[name] || "") : ""
    }

    title: qsTr("Tools")
    iconName: "code"

    MenuItem {
        iconName: "camera"
        text: qsTr("Save a screenshot")
        hint: root.keys("screenshot")
        onTriggered: root.machine.files.screenshot(false, false)
    }

    MenuItem {
        iconName: "copy"
        text: qsTr("Copy a screenshot")
        hint: root.keys("copy_screenshot")
        onTriggered: root.machine.files.screenshot(false, true)
    }

    MenuItem {
        reserveIcon: true
        text: qsTr("Save a raw screenshot")
        subtext: qsTr("The machine's own pixels, before size, shape and effects.")
        hint: root.keys("raw_screenshot")
        onTriggered: root.machine.files.screenshot(true, false)
    }

    MenuItem {
        reserveIcon: true
        text: qsTr("Copy a raw screenshot")
        hint: root.keys("copy_raw_screenshot")
        onTriggered: root.machine.files.screenshot(true, true)
    }

    MenuItem {
        iconName: "folder"
        text: qsTr("Open the screenshots folder")
        onTriggered: root.machine.files.openScreenshotFolder()
    }

    MenuSeparator {}

    MenuItem {
        iconName: "printer"
        text: qsTr("Printed pages")
        subtext: qsTr("Opens the folder this machine's printers print into.")
        onTriggered: root.machine.files.openPrinterFolder()
    }

    MenuItem {
        iconName: "list"
        text: qsTr("Log")
        hint: root.keys("log")
        onTriggered: root.logRequested()
    }

    MenuItem {
        checkable: true
        ticked: root.machine !== null && root.machine.tools.slowCpu
        text: qsTr("Force the slow CPU mode")
        subtext: qsTr("For software that fails in fast mode.")
        hint: root.keys("force_interpretation")
        enabled: root.machine !== null && root.machine.tools.canSlowCpu
        onTriggered: root.machine.tools.slowCpu = !ticked
    }

    MenuSeparator {}

    MenuSection {
        text: qsTr("For developers")
    }

    MenuItem {
        iconName: "code"
        text: qsTr("Memory viewer")
        onTriggered: root.machine.openMemoryViewer()
    }

    MenuItem {
        readonly property var buses: root.machine ? root.machine.tools.slotBuses : []

        visible: buses.length > 0
        height: visible ? implicitHeight : 0
        iconName: "chip"
        text: qsTr("Slot list: %1").arg(buses.join(", "))
        onTriggered: root.machine.openSlotList("")
    }

    MenuItem {
        visible: root.machine !== null && root.machine.tools.canTrace
        height: visible ? implicitHeight : 0
        iconName: "rec"
        text: root.machine && root.machine.tools.tracing ? qsTr("End the trace") : qsTr("Begin a trace")
        subtext: root.machine && root.machine.tools.tracing ? "" : qsTr("Becomes \"End the trace\" while one is recording.")
        onTriggered: root.machine.tools.tracing = !root.machine.tools.tracing
    }

    MenuItem {
        iconName: "bolt"
        text: qsTr("Send a non-maskable interrupt")
        hint: root.keys("nmi")
        onTriggered: root.machine.tools.sendNmi()
    }
}
