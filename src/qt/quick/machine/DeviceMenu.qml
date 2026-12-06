// Any device's menu, built from its entries as Devices describes them:
// actions, checks, one-of-a-set choices, submenus, separators, section and
// header lines, a used-lately list and in-place choices. picked gives the
// entry and the arguments to invoke it with.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

Menu {
    id: root

    property var entries: []
    // What build() made, held so the garbage collector leaves it to the menu
    property var made: []

    signal picked(var entry, var args)

    // The items it makes for submenus line up with the others
    delegate: MenuItem {
        reserveIcon: true
    }

    onEntriesChanged: build()

    // A used-lately list as plain entries: the newest three, then all of
    // them with the way to clear them in a submenu
    function historyEntries(entry) {
        const items = entry.items || []
        if (items.length === 0)
            return []

        const asEntries = items.map(image => ({ "id": entry.id, "text": image.text, "mono": true,
                                                "args": { "file": image.file } }))
        const all = asEntries.slice()
        if (entry.clear)
            all.push({ "kind": "separator" }, entry.clear)

        // Up to three show in the menu with the way to clear them; more go
        // in a list of them all
        const head = [{ "kind": "section", "text": entry.text || qsTr("Used lately") }]
        if (items.length <= 3)
            return head.concat(asEntries).concat(entry.clear ? [entry.clear] : [])
        return head.concat(asEntries.slice(0, 3))
            .concat([{ "kind": "submenu", "text": items.length === 10 ? qsTr("All ten…") : qsTr("All of them…"),
                       "entries": all }])
    }

    function expanded(list) {
        let result = []
        for (const entry of list || [])
            result = result.concat(entry.kind === "history" ? historyEntries(entry) : [entry])
        return result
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

    // Makes an object of a component and holds it while the menu shows it
    function make(component, properties) {
        const object = component.createObject(null, properties || {})
        made.push(object)
        return object
    }

    function build() {
        clear()
        made = []
        const list = expanded(entries)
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
                choice.activated.connect(index => root.picked(entry, { "index": index }))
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
                    "exclusive": kind === "radio",
                    "ticked": entry.checked || false,
                    "reserveIcon": icons
                })
                item.triggered.connect(() => root.picked(entry, entry.args || {}))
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
    readonly property Component submenu: Qt.createComponent(Qt.resolvedUrl("DeviceMenu.qml"))
}
