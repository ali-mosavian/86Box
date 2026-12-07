// A menu built from entries (MenuEntries.js): actions, checks, one-of-a-set
// choices, submenus, separators, section and header lines, a used-lately
// list and in-place choices. A picked entry runs, or picked gives it with
// the arguments to invoke it with, as the device strip's menus do. The
// window's Tools, Power, Send keys, Mouse and keyboard, Screen, sizes and
// Screens menus are drawn with it; NativeEntryMenu draws the same entries
// in the macOS menu bar.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui
import "MenuEntries.js" as MenuEntries

Menu {
    id: root

    property var entries: []

    signal picked(var entry, var args)

    // The items it makes for submenus line up with the others
    delegate: MenuItem {
        reserveIcon: true
    }

    // Built once whole, as its entries are only all there by then, and
    // again whenever they change
    property bool complete: false

    onEntriesChanged: if (complete) build()
    Component.onCompleted: {
        complete = true
        build()
    }

    // The words of a used-lately list
    readonly property var words: ({
        "usedLately": qsTr("Used lately"),
        "allTen": qsTr("All ten…"),
        "allOfThem": qsTr("All of them…")
    })

    function pick(entry, args) {
        MenuEntries.pick(entry, args, root.picked)
    }

    function clear() {
        // A submenu goes with the item the menu made for it; the items made
        // here are hidden at once, as destroying them waits for the event loop
        while (count > 0) {
            const item = itemAt(0)
            if (item.subMenu) {
                removeMenu(item.subMenu)
            } else {
                takeItem(0)
                item.visible = false
                item.destroy()
            }
        }
    }

    // Makes an object of a component, owned by the menu's list of items: it
    // outlasts the menu taking it out on the way down, where the garbage
    // collector could free a submenu first
    function make(component, properties) {
        return component.createObject(root.contentItem, properties || {})
    }

    function build() {
        clear()
        const list = MenuEntries.expanded(entries, words)
        const icons = list.some(entry => (entry.iconName || "") !== "")

        for (const entry of list) {
            const kind = entry.kind || "action"
            if (kind === "separator") {
                addItem(make(separatorItem))
            } else if (kind === "section") {
                addItem(make(sectionItem, { "text": entry.text }))
            } else if (kind === "header") {
                addItem(make(headerItem, { "text": entry.text, "subtext": entry.subtext || "" }))
            } else if (kind === "choice") {
                const choice = make(choiceItem, { "text": entry.text, "model": entry.choices,
                                                               "currentIndex": entry.current || 0 })
                choice.activated.connect(index => root.pick(entry, { "index": index }))
                addItem(choice)
            } else if (kind === "submenu") {
                const menu = make(submenu, { "title": entry.text, "iconName": entry.iconName || "",
                                                          "detail": entry.detail || "", "entries": entry.entries })
                menu.picked.connect(root.picked)
                addMenu(menu)
            } else {
                const item = make(actionItem, {
                    "text": entry.text,
                    "subtext": entry.subtext || "",
                    "detail": entry.detail || "",
                    "iconName": entry.iconName || "",
                    "hint": entry.hint || "",
                    "mono": entry.mono || false,
                    "danger": entry.danger || false,
                    "enabled": entry.enabled !== false,
                    "checkable": kind === "check" || kind === "radio",
                    "radio": kind === "radio",
                    "ticked": entry.checked || false,
                    "reserveIcon": icons
                })
                item.triggered.connect(() => root.pick(entry, entry.args || {}))
                addItem(item)
            }
        }
    }

    Component {
        id: actionItem

        MenuItem {}
    }

    Component {
        id: separatorItem

        MenuSeparator {}
    }

    Component {
        id: sectionItem

        MenuSection {}
    }

    Component {
        id: headerItem

        MenuHeader {}
    }

    Component {
        id: choiceItem

        MenuChoice {}
    }

    // A file can not name itself as a type, so submenus come from its URL
    readonly property Component submenu: Qt.createComponent(Qt.resolvedUrl("EntryMenu.qml"))
}
