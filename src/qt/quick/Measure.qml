// How wide a page's reading matter is in its room, by the one rule every
// window follows at any size: it takes the room less its margins, grows no
// wider than its widest and is then centred, so a line never runs much past
// 90 letters on a large screen. Below its narrowest, the margins give way
// first. A list beside the page takes a little of the room the page leaves
// over. MachineDetail, Hardware and Preferences place their pages by one
// each, and the Library's list and the sections lists by theirs.
import QtQml

QtObject {
    // The width it sits in
    property real room: 0
    property real margin: 0
    // How far the margins give way before the page narrows
    property real leastMargin: margin
    property real narrowest: 0
    property real widest: Infinity

    readonly property real width: Math.max(0, Math.min(widest, Math.max(room - 2 * margin, Math.min(narrowest, room - 2 * leastMargin))))
    readonly property real x: Math.round((room - width) / 2)
    // The least room it fits in
    readonly property real leastRoom: narrowest + 2 * leastMargin
    // The most room it uses
    readonly property real mostRoom: widest + 2 * margin

    // The width of a list beside the page in a window total wide: its own,
    // and up to extra more of the room the page leaves over
    function besideWidth(own, extra, total) {
        return own + Math.max(0, Math.min(extra, total - own - mostRoom))
    }
}
