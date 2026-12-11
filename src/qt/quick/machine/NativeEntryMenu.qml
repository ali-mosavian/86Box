// A menu built from entries (MenuEntries.js) for the system to draw, as in
// the macOS menu bar, where Qt hands it over; MacMenuBar is made of these.
// EntryMenu draws the same entries in a window. The system shows text,
// ticks, keys and submenus, so a detail joins its line's text, a subtext
// is left out, sections and headers are greyed lines, and a choice is a
// submenu of one-of-a-set lines. The system can not hide a line: the menu
// holds only the lines its entries give.
//
// Entries change with what they show, and some, such as the devices',
// change often. The lines are made again only when what they show
// changes, and on the next turn of the event loop, so the system is done
// with a picked line before it goes.
import QtQuick
import QtQuick.Templates as T
import "MenuEntries.js" as MenuEntries

T.Menu {
    id: root

    property var entries: []
    // Built once whole, as its entries are only all there by then
    property bool complete: false

    // The entries the lines stand for now, which a pick reads; the
    // submenus by their entries' index; and what the lines show
    property var list: []
    property var submenus: ({})
    property string shown: ""

    signal picked(var entry, var args)

    // The items it makes for submenus
    delegate: T.MenuItem {}

    // Where its items live; where the system draws the menu it shows nothing
    contentItem: ListView {
        implicitWidth: 240
        implicitHeight: contentHeight
        model: root.contentModel
    }

    onEntriesChanged: if (complete) Qt.callLater(root.build)
    Component.onCompleted: {
        complete = true
        build()
    }

    // What lines show, without what they do
    function drawn(entries) {
        return JSON.stringify(entries, (key, value) => typeof value === "function" ? undefined : value)
    }

    // A line for an entry: an item with its own action, which the system
    // reads its text, tick and keys from. Qt makes the system's line as the
    // item comes into the menu, which is as it is made, and runs a pick
    // through the action only when the item had it then. Qt reads the
    // action again as its text changes, so the text goes in last.
    function line(entry, properties) {
        const item = lineItem.createObject(root.contentItem)
        const values = Object.assign({ "shortcut": "" }, properties)
        for (const name in values)
            item.action[name] = values[name]
        item.action.text = MenuEntries.titled(entry)
        return item
    }

    function build() {
        // A choice as the submenu the system shows for it
        const next = MenuEntries.expanded(entries).map(entry => entry.kind === "choice" ? MenuEntries.choiceAsSubmenu(entry) : entry)
        const look = drawn(next)
        list = next
        // The same lines: only what they do may be new, which a pick reads
        // from the list, and the submenus from their entries
        if (look === shown) {
            for (const index in submenus)
                submenus[index].entries = next[index].entries
            return
        }

        MenuEntries.empty(root)
        shown = look
        submenus = {}
        const greyed = entry => line(entry, { "enabled": false })
        MenuEntries.fill(root, next, {
            "separator": () => separator.createObject(root.contentItem),
            "section": greyed,
            "header": greyed,
            // Untitled until it is in: see below
            "submenu": (entry, index) => {
                const menu = nested.createObject(root.contentItem, {
                    "enabled": entry.enabled !== false, "entries": entry.entries })
                menu.picked.connect(root.picked)
                submenus[index] = menu
                return menu
            },
            "item": (entry, index, kind) => {
                const item = line(entry, {
                    "enabled": entry.enabled !== false,
                    "checkable": kind === "check" || kind === "radio",
                    "checked": entry.checked || false,
                    "shortcut": entry.shortcut || ""
                })
                // The system ticks a checkable line as it is picked; the
                // entry says whether it is
                item.action.triggered.connect(() => {
                    const picked = root.list[index]
                    MenuEntries.pick(picked, picked.args || {}, root.picked)
                    item.action.checked = picked.checked || false
                })
                return item
            }
        })
        // Qt draws the system's line for a submenu put in from code only
        // as the submenu's title changes: until then the line is empty and
        // has no menu, so the system leaves it out (Qt 6.8 and 6.9)
        for (const index in submenus)
            submenus[index].title = MenuEntries.titled(next[index])
    }

    Component {
        id: lineItem

        T.MenuItem {
            action: T.Action {}
        }
    }

    Component {
        id: separator

        T.MenuSeparator {}
    }

    // A file can not name itself as a type, so submenus come from its URL
    readonly property Component nested: Qt.createComponent(Qt.resolvedUrl("NativeEntryMenu.qml"))
}
