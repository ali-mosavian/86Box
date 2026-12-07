// Menus as data: a list of entries, drawn by EntryMenu in a window and by
// NativeEntryMenu in the macOS menu bar, so a menu is written once for
// both. Devices (qt_quick_devices.hpp) gives its rows' menus this way.
//
// An entry is a map. kind is action (the default), check, radio, submenu,
// separator, section, header, history or choice; then text, subtext,
// detail, iconName, hint (the keys in words), shortcut (the keys in Qt's
// portable text), mono, danger, strong (the menu's main line), enabled
// (false greys it) and checked.
// A submenu has entries; a history has items { text, file }, newest
// first, and clear; a choice has choices and current. run, a function,
// is called with the arguments when the entry is picked; an entry
// without one is handed to the menu's picked signal.
.pragma library

// The words of a used-lately list
function words() {
    return {
        "usedLately": qsTr("Used lately"),
        "allTen": qsTr("All ten…"),
        "allOfThem": qsTr("All of them…")
    }
}

// A used-lately list as plain entries: the newest three, then all of them
// with the way to clear them in a submenu
function historyEntries(entry) {
    const items = entry.items || []
    if (items.length === 0)
        return []

    const said = words()
    const asEntries = items.map(image => ({ "id": entry.id, "text": image.text, "mono": true,
                                            "args": { "file": image.file } }))
    const all = asEntries.slice()
    if (entry.clear)
        all.push({ "kind": "separator" }, entry.clear)

    // Up to three show in the menu with the way to clear them; more go in a
    // list of them all
    const head = [{ "kind": "section", "text": entry.text || said.usedLately }]
    if (items.length <= 3)
        return head.concat(asEntries).concat(entry.clear ? [entry.clear] : [])
    return head.concat(asEntries.slice(0, 3))
        .concat([{ "kind": "submenu", "text": items.length === 10 ? said.allTen : said.allOfThem,
                   "entries": all }])
}

// The entries as a menu shows them, with each history spelled out
function expanded(list) {
    let result = []
    for (const entry of list || [])
        result = result.concat(entry.kind === "history" ? historyEntries(entry) : [entry])
    return result
}

// A choice as a submenu of one-of-a-set lines, for a menu that can not
// hold a list in a line. Each line is the choice with its index, so a
// pick runs or is handed on as the choice itself would be.
function choiceAsSubmenu(entry) {
    const current = entry.current || 0
    return {
        "kind": "submenu", "text": entry.text, "enabled": entry.enabled,
        "entries": (entry.choices || []).map((choice, index) => Object.assign({}, entry, {
            "kind": "radio", "text": choice, "checked": index === current, "args": { "index": index }
        }))
    }
}

// An entry's text with its detail, for a menu that shows text alone
function titled(entry) {
    return entry.detail ? qsTr("%1 — %2").arg(entry.text).arg(entry.detail) : (entry.text || "")
}

// Takes a menu's items out: each submenu with the item made for it, the
// others hidden at once, as destroying them waits for the event loop
function empty(menu) {
    while (menu.count > 0) {
        const item = menu.itemAt(0)
        if (item.subMenu) {
            menu.removeMenu(item.subMenu)
        } else {
            menu.takeItem(0)
            item.visible = false
            item.destroy()
        }
    }
}

// Fills a menu with its entries, as expanded, each made by the menu's own
// maker for its kind with the entry and its index: make.submenu gives a
// menu, the others an item, and make.item takes the kinds without a maker
// of their own, with the kind
function fill(menu, list, make) {
    list.forEach((entry, index) => {
        const kind = entry.kind || "action"
        if (kind === "submenu")
            menu.addMenu(make.submenu(entry, index))
        else
            menu.addItem(make[kind] ? make[kind](entry, index) : make.item(entry, index, kind))
    })
}

// Runs a picked entry, or hands it on when it has nothing to run
function pick(entry, args, picked) {
    if (entry.run)
        entry.run(args)
    else
        picked(entry, args)
}

// An entry with a command's keys: in words for the window's menus, in Qt's
// portable text for the system's. An entry keeps keys of its own where the
// command has none.
function keyed(machine, command, entry) {
    entry.hint = (machine && machine.keys[command]) || entry.hint || ""
    entry.shortcut = (machine && machine.keySequences[command]) || entry.shortcut || ""
    return entry
}
