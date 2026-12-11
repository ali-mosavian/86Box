// A menu built from entries (MenuEntries.js): actions, checks, one-of-a-set
// choices, submenus, separators, section and header lines, a used-lately
// list and in-place choices. A picked entry runs, or picked gives it with
// the arguments to invoke it with, as the device strip's menus do. The
// window's Tools, Power, Send keys, Mouse and keyboard, Screen, sizes and
// Screens menus are drawn with it; NativeEntryMenu draws the same entries
// in the macOS menu bar.
import QtQuick
import Beigebox.Ui
import "MenuEntries.js" as MenuEntries

Menu {
    id: root

    property var entries: []
    // Built once whole, as its entries are only all there by then, and
    // again whenever they change
    property bool complete: false

    signal picked(var entry, var args)

    // The items it makes for submenus line up with the others
    delegate: MenuItem {
        reserveIcon: true
    }

    onEntriesChanged: if (complete) build()
    Component.onCompleted: {
        complete = true
        build()
    }

    function pick(entry, args) {
        MenuEntries.pick(entry, args, root.picked)
    }

    // Makes an object of a component, owned by the menu's list of items: it
    // outlasts the menu taking it out on the way down, where the garbage
    // collector could free a submenu first
    function make(component, properties) {
        return component.createObject(root.contentItem, properties || {})
    }

    function build() {
        MenuEntries.empty(root)
        const list = MenuEntries.expanded(entries)
        const icons = list.some(entry => (entry.iconName || "") !== "")

        MenuEntries.fill(root, list, {
            "separator": () => make(separatorItem),
            "section": entry => make(sectionItem, { "text": entry.text }),
            "header": entry => make(headerItem, { "text": entry.text, "subtext": entry.subtext || "" }),
            "choice": entry => {
                const choice = make(choiceItem, { "text": entry.text, "model": entry.choices,
                                                  "currentIndex": entry.current || 0 })
                choice.activated.connect(index => root.pick(entry, { "index": index }))
                return choice
            },
            "submenu": entry => {
                const menu = make(submenu, { "title": entry.text, "iconName": entry.iconName || "",
                                             "detail": entry.detail || "", "entries": entry.entries })
                menu.picked.connect(root.picked)
                return menu
            },
            "item": (entry, index, kind) => {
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
                if (entry.strong)
                    item.font.weight = Theme.weightSemiBold
                item.triggered.connect(() => root.pick(entry, entry.args || {}))
                return item
            }
        })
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
