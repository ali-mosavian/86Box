// Sample machines for the device gallery, as the design's boards show them:
// rows, menus and new image forms in the shape Devices describes.
.pragma library

const floppyPatterns = ["*.img", "*.ima", "*.86f", "*.fdi", "*.imd", "*.td0", "*.dsk", "*.vfd", "*.flp"]

function history(files) {
    return { "kind": "history", "id": "history", "text": "Used lately",
             "items": files.map(file => ({ "text": file, "file": "/images/" + file })),
             "clear": { "id": "clearHistory", "text": "Clear the used-lately lists…", "iconName": "trash",
                        "subtext": "For every drive of this machine.", "ask": "confirm",
                        "confirm": "Clear the used-lately lists of every drive?" } }
}

const tenFloppies = ["DISK1.IMG", "DISK3.IMG", "dos622.img", "win31-1.img", "win31-2.img", "games.img",
                     "boot.img", "drivers.img", "utils.img", "backup.img"]

function floppyMenu(loaded, protectedDisk) {
    return [
        { "id": "insert", "text": "Insert an image…", "iconName": "floppy", "ask": "open", "filters": ["Floppy images (*.img *.ima *.86f)"] },
        { "id": "insertProtected", "text": "Insert write-protected…", "iconName": "lock", "ask": "open" },
        history(tenFloppies),
        { "kind": "separator" },
        { "id": "new", "text": "New blank disk…", "iconName": "plus", "ask": "image" },
        { "id": "folder", "text": "Use a folder as a disk…", "iconName": "folder", "ask": "folder" },
        { "kind": "submenu", "text": "Use this computer's drive", "iconName": "hdd",
          "entries": [{ "id": "host", "text": "/dev/fd0", "mono": true, "args": { "device": "/dev/fd0" } }] },
        { "kind": "separator" },
        { "id": "protect", "kind": "check", "text": "Write-protected", "checked": protectedDisk, "enabled": loaded },
        { "id": "export", "text": "Save an exact copy…", "detail": "86F", "iconName": "download", "ask": "save", "enabled": loaded },
        { "kind": "separator" },
        { "id": "eject", "text": "Eject", "iconName": "eject", "enabled": loaded }
    ]
}

function cdMenu(loaded, audio) {
    return [
        { "id": "insert", "text": "Insert an image…", "iconName": "cd", "ask": "open" },
        history(["WIN98SE.ISO", "quake.cue", "drivers.iso"]),
        { "kind": "separator" },
        { "id": "folder", "text": "Use a folder as a disc…", "iconName": "folder", "ask": "folder" },
        { "kind": "submenu", "text": "Use this computer's drive", "iconName": "hdd",
          "entries": [{ "id": "host", "text": "/dev/sr0", "mono": true }] },
        { "kind": "submenu", "text": "New blank disc", "iconName": "plus", "detail": "CD-R, CD-RW",
          "entries": [{ "id": "blankCdr", "text": "CD-R…", "ask": "image" },
                      { "id": "blankCdrw", "text": "CD-RW…", "ask": "image" }] },
        { "kind": "separator" },
        { "id": "audio", "kind": "check", "text": "Play CD audio", "checked": audio },
        { "kind": "separator" },
        { "id": "eject", "text": "Eject", "iconName": "eject", "enabled": loaded }
    ]
}

function diskMenu(icon, loaded, protectedDisk, folder) {
    const entries = [
        { "id": "insert", "text": "Insert an image…", "iconName": icon, "ask": "open" },
        { "id": "insertProtected", "text": "Insert write-protected…", "iconName": "lock", "ask": "open" },
        history(["backup.zdi", "work.zdi"]),
        { "kind": "separator" },
        { "id": "new", "text": "New blank image…", "iconName": "plus", "ask": "image" }
    ]
    if (folder)
        entries.push({ "id": "folder", "text": "Use a folder as a disk…", "iconName": "folder", "ask": "folder" })
    return entries.concat([
        { "kind": "separator" },
        { "id": "protect", "kind": "check", "text": "Write-protected", "checked": protectedDisk, "enabled": loaded },
        { "kind": "separator" },
        { "id": "eject", "text": "Eject", "iconName": "eject", "enabled": loaded }
    ])
}

function cassetteMenu(recording) {
    return [
        { "id": "insert", "text": "Insert a tape image…", "iconName": "tape", "ask": "open" },
        { "id": "insertProtected", "text": "Insert write-protected…", "iconName": "lock", "ask": "open" },
        history(["tape1.cas", "games.cas"]),
        { "kind": "separator" },
        { "id": "new", "text": "New blank tape…", "iconName": "plus", "ask": "image" },
        { "kind": "separator" },
        { "id": "mode", "kind": "choice", "text": "The deck is set to", "choices": ["Play", "Record"], "current": recording ? 1 : 0 },
        { "id": "rewind", "text": "Rewind to the start", "iconName": "rewind" },
        { "id": "end", "text": "Wind to the end", "iconName": "ff" },
        { "kind": "separator" },
        { "id": "protect", "kind": "check", "text": "Write-protected", "checked": false },
        { "kind": "separator" },
        { "id": "eject", "text": "Eject", "iconName": "eject" }
    ]
}

function cartMenu(loaded) {
    return [
        { "id": "insert", "text": "Insert a cartridge…", "iconName": "cart", "ask": "open" },
        history(["basic.jrc"]),
        { "kind": "separator" },
        { "id": "eject", "text": "Remove", "iconName": "eject", "enabled": loaded }
    ]
}

function networkMenu(card, connected) {
    return [
        { "kind": "header", "text": card, "subtext": "Shared with this computer" },
        { "id": "connect", "kind": "radio", "text": "Cable plugged in", "checked": connected },
        { "id": "disconnect", "kind": "radio", "text": "Cable unplugged", "checked": !connected,
          "subtext": "The machine sees the link go down." },
        { "kind": "separator" },
        { "id": "hardware", "text": "Change in Hardware…", "iconName": "sliders" }
    ]
}

function usbMenu(port, detail, loaded) {
    return [
        { "kind": "header", "text": port, "subtext": detail },
        { "id": "newFlash", "text": "New flash drive…", "iconName": "plus", "ask": "image" },
        { "id": "insert", "text": "Insert a flash image…", "iconName": "usb", "ask": "open" },
        { "id": "insertProtected", "text": "Insert write-protected…", "iconName": "lock", "ask": "open" },
        { "id": "folder", "text": "Use a folder as a flash drive…", "iconName": "folder", "ask": "folder" },
        history(["stick.img"]),
        { "kind": "separator" },
        { "kind": "submenu", "text": "Plug in a device", "iconName": "plus", "detail": "or move one",
          "entries": [{ "kind": "section", "text": "Not plugged in" },
                      { "id": "plug", "text": "Wheel mouse", "args": { "slot": 0 } },
                      { "id": "plug", "text": "Keyboard", "args": { "slot": 1 } },
                      { "id": "plug", "text": "Four-port hub", "args": { "slot": 2 } },
                      { "kind": "section", "text": "Move here from another port" },
                      { "id": "move", "text": "Flash drive", "detail": "from port 2", "args": { "slot": 3 } }] },
        { "id": "eject", "text": "Unplug", "iconName": "eject", "enabled": loaded }
    ]
}

function pccardMenu(socket, card) {
    return [
        { "kind": "header", "text": socket, "subtext": card || "Empty" },
        { "kind": "submenu", "text": "Choose a card", "iconName": "pccard",
          "entries": [{ "id": "card", "kind": "radio", "text": "None", "checked": !card, "args": { "card": 0 } },
                      { "id": "card", "kind": "radio", "text": "Xircom network card", "checked": !!card, "args": { "card": 1 } },
                      { "id": "card", "kind": "radio", "text": "CompactFlash card", "args": { "card": 2 } }] },
        { "kind": "section", "text": "CompactFlash card" },
        { "id": "newCard", "text": "New card image…", "iconName": "plus", "ask": "image" },
        { "id": "insert", "text": "Insert a card image…", "iconName": "folder", "ask": "open" },
        history(["card.img"]),
        { "kind": "separator" },
        { "id": "eject", "text": "Remove the card", "iconName": "eject", "enabled": false }
    ]
}

const hddMenu = [{ "id": "hardware", "text": "Open Hardware at this disk", "iconName": "sliders" }]

function drive(id, label, kind, icon, image, light, extra) {
    return Object.assign({ "id": id, "kind": kind, "place": 0, "label": label, "title": label + " " + kind, "image": image,
                           "iconName": icon, "light": light,
                           "status": ["", "Empty", "Idle", "Reading", "Writing"][light],
                           "tip": label + " " + kind + ", " + (image || "empty"), "accepts": floppyPatterns }, extra || {})
}

function keys(lit, kana) {
    const names = kana ? ["Num", "Caps", "Scroll", "Kana"] : ["Num", "Caps", "Scroll"]
    return names.map((name, i) => ({ "id": "key:" + name, "kind": "keyboard", "place": 6, "label": name,
                                     "lit": lit.indexOf(name) >= 0, "tip": name + " Lock" }))
}

const sound = { "id": "sound", "kind": "sound", "place": 5, "iconName": "volume", "title": "Sound", "opens": 1,
                "tip": "Sound" }
const fastCpu = { "id": "cpu", "kind": "cpu", "place": 7, "label": "Fast CPU", "iconName": "bolt",
                  "tip": "Fast CPU mode: on", "menu": [{ "id": "interpreter", "kind": "check", "text": "Force the slow CPU mode" }] }

function screen(size, rate) {
    return { "id": "screen", "kind": "screen", "place": 8, "label": size, "image": rate, "tip": size + ", " + rate }
}

function network(index, card, connected) {
    return { "id": "net:" + index, "kind": "network", "place": 4, "iconName": "net", "title": "Network " + (index + 1),
             "detail": card, "light": connected ? 2 : 0, "mark": connected ? 0 : 5,
             "status": connected ? "Connected" : "Unplugged",
             "tip": "Network " + (index + 1) + ": " + (connected ? "connected" : "unplugged"), "menu": networkMenu(card, connected) }
}

// Six setup floppies with the second in drive A:
function setupSet() {
    const disks = []
    for (let i = 1; i <= 6; i++)
        disks.push({ "text": "DISK" + i + ".IMG", "file": "/home/ana/Setup/Windows 3.1/DISK" + i + ".IMG",
                     "state": i === 1 ? "done" : i === 2 ? "in" : i === 3 ? "next" : "" })
    return { "image": "Disk 2 of 6", "opens": 3, "detail": "DISK2.IMG", "tip": "A: Floppy, disk 2 of 6, DISK2.IMG",
             "diskSet": { "name": "Windows 3.1 setup", "at": 1, "hasNext": true, "disks": disks } }
}

function simple() {
    return [
        drive("floppy:0", "A:", "Floppy", "floppy", "DISK2.IMG", 2,
              Object.assign({ "title": "A: Floppy", "menu": floppyMenu(true, false) }, setupSet())),
        drive("cd:0", "D:", "CD-ROM", "cd", "", 1, { "title": "D: CD-ROM", "menu": cdMenu(false, true), "accepts": ["*.iso", "*.cue"] }),
        { "id": "hdd:ide", "kind": "bus", "place": 1, "label": "C:", "title": "IDE", "iconName": "hdd", "light": 2,
          "detail": "C: win98.vhd · 2 GB", "status": "Idle", "opens": 2, "menu": hddMenu, "tip": "Hard disk C:, idle" },
        network(0, "Realtek RTL8139C+", true),
        sound, fastCpu, screen("640 × 480", "60 Hz")
    ]
}

function many() {
    return [
        drive("floppy:0", "A:", "Floppy", "floppy", "DISK2.IMG", 2,
              Object.assign({ "title": "A: Floppy", "menu": floppyMenu(true, false) }, setupSet())),
        drive("floppy:1", "B:", "Floppy", "floppy", "", 1, { "title": "B: Floppy", "menu": floppyMenu(false, false) }),
        drive("cd:0", "D:", "CD-ROM", "cd", "WIN98SE", 3, { "title": "D: CD-ROM", "detail": "WIN98SE.ISO",
              "menu": cdMenu(true, true), "accepts": ["*.iso", "*.cue"] }),
        drive("cd:1", "E:", "CD-ROM", "cd", "Track 4", 2, { "title": "E: CD-ROM", "detail": "Audio CD", "mark": 2,
              "status": "Playing track 4", "menu": cdMenu(true, true), "accepts": ["*.iso", "*.cue"] }),
        drive("rdisk:0", "ZIP 100", "", "zip", "backup.zdi", 2, { "title": "ZIP 100", "mark": 1, "status": "Write-protected",
              "menu": diskMenu("zip", true, true, true), "accepts": ["*.zdi", "*.img"] }),
        drive("mo:0", "MO 640", "", "mo", "", 1, { "title": "MO 640", "menu": diskMenu("mo", false, false, true), "accepts": ["*.mdi", "*.img"] }),
        drive("tape:0", "Tape", "", "tape", "archive.tap", 4, { "title": "Tape", "menu": diskMenu("tape", true, false, false),
              "accepts": ["*.tap"] }),
        { "id": "hdd:ide", "kind": "bus", "place": 1, "label": "IDE", "title": "IDE", "iconName": "hdd", "light": 3,
          "detail": "C: win98.vhd · 8 GB", "status": "Reading", "opens": 2, "menu": hddMenu, "tip": "IDE hard disks, reading" },
        { "id": "hdd:scsi", "kind": "bus", "place": 1, "label": "SCSI", "title": "SCSI", "iconName": "hdd", "light": 2,
          "detail": "F: data.vhd · 4 GB", "status": "Idle", "opens": 2, "menu": hddMenu, "tip": "SCSI hard disks, idle" },
        network(0, "Realtek RTL8139C+", true),
        network(1, "Novell NE2000", false),
        { "id": "usb:0", "kind": "usb", "place": 2, "label": "USB 1:", "title": "USB port 1", "iconName": "usb", "image": "Flash",
          "detail": "Flash drive · 256 MB", "light": 2, "status": "Idle", "accepts": ["*.img"],
          "menu": usbMenu("USB port 1", "Flash drive · stick.img · 256 MB", true) },
        { "id": "usb:1", "kind": "usb", "place": 2, "label": "USB 2:", "title": "USB port 2", "iconName": "usb", "light": 1,
          "status": "Empty", "accepts": ["*.img"], "menu": usbMenu("USB port 2", "Empty", false) },
        sound
    ].concat(keys(["Num"], false)).concat([fastCpu, screen("1152 × 864", "75 Hz")])
}

function old() {
    return [
        drive("cassette", "Cassette:", "", "tape", "tape1", 2, { "title": "Cassette", "mark": 4, "status": "Recording",
              "menu": cassetteMenu(true), "accepts": ["*.cas", "*.wav"] }),
        drive("cart:0", "Cart 1:", "", "cart", "basic", 2, { "title": "Cartridge 1", "menu": cartMenu(true), "accepts": ["*.jrc"] }),
        drive("cart:1", "Cart 2:", "", "cart", "", 1, { "title": "Cartridge 2", "menu": cartMenu(false), "accepts": ["*.jrc"] }),
        drive("floppy:0", "A:", "Floppy", "floppy", "DOS", 2, { "title": "A: Floppy", "menu": floppyMenu(true, false) }),
        { "id": "led:0", "kind": "board", "place": 3, "label": "Turbo", "lit": true, "tip": "Turbo LED, on" },
        { "id": "led:1", "kind": "board", "place": 3, "label": "Board 1", "lit": false, "tip": "Board LED 1, off" },
        sound
    ].concat(keys(["Caps"], true)).concat([
        { "id": "cpu", "kind": "cpu", "place": 7, "label": "Slow CPU, forced", "iconName": "chip", "mark": 8,
          "tip": "Slow CPU mode, forced", "menu": [{ "id": "interpreter", "kind": "check", "text": "Force the slow CPU mode", "checked": true }] },
        { "id": "screen", "kind": "screen", "place": 8, "label": "Monitor asleep", "mark": 7, "tip": "Monitor asleep" }
    ])
}

function laptop() {
    return [
        drive("floppy:0", "A:", "Floppy", "floppy", "", 1, { "title": "A: Floppy", "menu": floppyMenu(false, false) }),
        drive("cd:0", "D:", "CD-ROM", "cd", "", 1, { "title": "D: CD-ROM", "menu": cdMenu(false, true), "accepts": ["*.iso"] }),
        { "id": "hdd:ide", "kind": "bus", "place": 1, "label": "C:", "title": "IDE", "iconName": "hdd", "light": 2,
          "detail": "C: laptop.vhd · 4 GB", "status": "Idle", "opens": 2, "menu": hddMenu, "tip": "Hard disk C:, idle" },
        { "id": "pccard:0", "kind": "pccard", "place": 2, "label": "Card 1:", "title": "PC Card socket 1", "iconName": "pccard",
          "image": "Network", "detail": "Xircom network card", "light": 3, "status": "Reading", "menu": pccardMenu("PC Card socket 1", "Xircom network card") },
        { "id": "pccard:1", "kind": "pccard", "place": 2, "label": "Card 2:", "title": "PC Card socket 2", "iconName": "pccard",
          "light": 1, "status": "Empty", "menu": pccardMenu("PC Card socket 2", "") },
        { "id": "usb:0", "kind": "usb", "place": 2, "label": "USB 1:", "title": "USB port 1", "iconName": "usb", "image": "Flash",
          "detail": "Flash drive · 256 MB", "light": 4, "status": "Writing", "accepts": ["*.img"],
          "menu": usbMenu("USB port 1", "Flash drive · stick.img · 256 MB", true) },
        { "id": "usb:1", "kind": "usb", "place": 2, "label": "USB 2:", "title": "USB port 2", "iconName": "usb", "light": 1,
          "status": "Empty", "accepts": ["*.img"], "menu": usbMenu("USB port 2", "Empty", false) },
        network(0, "Xircom CreditCard", true),
        network(1, "Intel PRO/100", false),
        sound
    ].concat(keys([], false)).concat([fastCpu, screen("1024 × 768", "60 Hz")])
}

const forms = {
    "new": { "title": "New floppy disk", "text": "For drive A:, a 3.5 inch 1.44 MB drive.", "action": "Create and insert",
             "fields": [{ "id": "name", "kind": "name", "label": "Name", "value": "blank.img", "help": "Saved in the machine's folder." },
                        { "id": "size", "kind": "pick", "label": "Size", "value": 8,
                          "options": [{ "text": "720 KB · 3.5 inch, double density", "value": 5 },
                                      { "text": "1.44 MB · 3.5 inch, high density", "value": 8 },
                                      { "text": "DMF 1.68 MB · 3.5 inch", "value": 9 }],
                          "help": "Only sizes this drive can read are listed." },
                        { "id": "type", "kind": "segmented", "label": "File type", "value": "img",
                          "options": [{ "text": "Plain image", "value": "img" }, { "text": "Exact layout, 86F", "value": "86f" }] },
                        { "id": "rpm", "kind": "pick", "label": "Spin speed", "value": 0, "enabledWhen": { "field": "type", "value": "86f" },
                          "options": [{ "text": "Exactly right", "value": 0 }, { "text": "1% slow", "value": 1 },
                                      { "text": "1.5% slow", "value": 2 }, { "text": "2% slow", "value": 3 }],
                          "help": "For 86F only: a drive that runs 1%, 1.5% or 2% slow, which some copy protection needs." }] },
    "newZip": { "title": "New ZIP disk", "text": "For the ZIP 250 drive. The same dialog makes Jaz, SyQuest and magneto-optical disks.",
                "fields": [{ "id": "name", "kind": "name", "label": "Name", "value": "zip-2.zdi" },
                           { "id": "size", "kind": "pick", "label": "Size", "value": 1,
                             "options": [{ "text": "100 MB · ZIP 100", "value": 0 }, { "text": "250 MB · ZIP 250", "value": 1 }],
                             "help": "ZIP 100 and ZIP 250 fit this drive." }] },
    "newFlash": { "title": "New flash drive", "text": "For USB port 1. A CompactFlash card for a PC Card socket is made the same way.",
                  "action": "Create and plug in",
                  "fields": [{ "id": "name", "kind": "name", "label": "Name", "value": "stick.img" },
                             { "id": "size", "kind": "number", "label": "Size", "value": 256, "suffix": "MB", "min": 8, "max": 32768,
                               "options": [{ "text": "64 MB", "value": 64 }, { "text": "256 MB", "value": 256 },
                                           { "text": "1 GB", "value": 1024 }, { "text": "4 GB", "value": 4096 }],
                               "help": "Pick a common size or type your own, 8 MB to 32 GB." },
                             { "id": "contents", "kind": "pick", "label": "Contents", "value": 0,
                               "options": [{ "text": "Empty, the machine formats it", "value": 0 },
                                           { "text": "FAT16, ready to use", "value": 1 }, { "text": "FAT32, ready to use", "value": 2 }] }] },
    "newMd": { "title": "New MD DATA disc", "text": "For the MD DATA drive.",
               "fields": [{ "id": "name", "kind": "name", "label": "Name", "value": "md-1.mdi" },
                          { "id": "size", "kind": "text", "label": "Size", "value": "140 MB", "help": "MD DATA discs come in one size." }] },
    "newTape": { "title": "New cassette", "text": "A blank tape for the cassette deck.",
                 "fields": [{ "id": "name", "kind": "name", "label": "Name", "value": "tape2.cas" },
                            { "id": "record", "kind": "check", "label": "Set the deck to Record when it goes in", "value": true }] },
    "blankCdr": { "title": "New blank disc", "text": "For drive D:, to burn from inside the machine.",
                  "fields": [{ "id": "kind", "kind": "segmented", "label": "Kind", "value": 1,
                               "options": [{ "text": "CD-R, write once", "value": 1 }, { "text": "CD-RW, rewritable", "value": 2 }] },
                             { "id": "size", "kind": "pick", "label": "Size", "value": 80,
                               "options": [{ "text": "700 MB · 80 minutes", "value": 80 }, { "text": "650 MB · 74 minutes", "value": 74 }],
                               "help": "650 MB · 74 minutes is the other size." },
                             { "id": "name", "kind": "name", "label": "Name", "value": "burn-1.aaruf" }] }
}
