// Menus as data: a list of entries, drawn by EntryMenu in a window and by
// NativeEntryMenu in the macOS menu bar, so a menu is written once for
// both. Devices (qt_quick_devices.hpp) gives its rows' menus this way.
//
// An entry is a map. kind is action (the default), check, radio, submenu,
// separator, section, header, history or choice; then text, subtext,
// detail, iconName, hint (the keys in words), shortcut (the keys in Qt's
// portable text), mono, danger, enabled (false greys it) and checked.
// A submenu has entries; a history has items { text, file }, newest
// first, and clear; a choice has choices and current. run, a function,
// is called with the arguments when the entry is picked; an entry
// without one is handed to the menu's picked signal.
.pragma library

// A used-lately list as plain entries: the newest three, then all of them
// with the way to clear them in a submenu
function historyEntries(entry, words) {
    const items = entry.items || []
    if (items.length === 0)
        return []

    const asEntries = items.map(image => ({ "id": entry.id, "text": image.text, "mono": true,
                                            "args": { "file": image.file } }))
    const all = asEntries.slice()
    if (entry.clear)
        all.push({ "kind": "separator" }, entry.clear)

    // Up to three show in the menu with the way to clear them; more go in a
    // list of them all
    const head = [{ "kind": "section", "text": entry.text || words.usedLately }]
    if (items.length <= 3)
        return head.concat(asEntries).concat(entry.clear ? [entry.clear] : [])
    return head.concat(asEntries.slice(0, 3))
        .concat([{ "kind": "submenu", "text": items.length === 10 ? words.allTen : words.allOfThem,
                   "entries": all }])
}

// The entries as a menu shows them, with each history spelled out
function expanded(list, words) {
    let result = []
    for (const entry of list || [])
        result = result.concat(entry.kind === "history" ? historyEntries(entry, words) : [entry])
    return result
}

// Runs a picked entry, or hands it on when it has nothing to run
function pick(entry, args, picked) {
    if (entry.run)
        entry.run(args)
    else
        picked(entry, args)
}

// An entry with a command's keys: in words for the window's menus, in Qt's
// portable text for the system's
function keyed(machine, command, entry) {
    entry.hint = machine ? (machine.keys[command] || "") : ""
    entry.shortcut = machine ? (machine.keySequences[command] || "") : ""
    return entry
}
