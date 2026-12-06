// Colors, type and sizes of the Beigebox UI, light and dark. The neutrals come
// from the app icon's case colors; teal is the one accent. Status is always a
// dot or an icon plus a word, never color alone. A singleton every component
// reads; Appearance says light or dark.
pragma Singleton
import QtQuick
import Beigebox.Ui

QtObject {
    readonly property bool dark: Appearance.dark

    // Surfaces, from the window behind everything to a hovered row
    readonly property color bg: dark ? "#1A1815" : "#F3F1E9"
    readonly property color panel: dark ? "#211F1B" : "#F8F6EF"
    readonly property color surface: dark ? "#2A2722" : "#FFFEFB"
    readonly property color hover: dark ? "#322F28" : "#ECE8DC"
    readonly property color well: dark ? "#131210" : "#E7E2D5"
    readonly property color line: dark ? "#37332C" : "#E0DACB"
    readonly property color line2: dark ? "#575144" : "#C2BAA6"

    // Text, strongest first
    readonly property color fg: dark ? "#F3F1E9" : "#24211B"
    readonly property color fg2: dark ? "#CFC8B8" : "#4C463B"
    readonly property color fg3: dark ? "#A39B88" : "#675F50"

    // The accent: text and lines, fills, what goes on a fill, and selection
    readonly property color accent: dark ? "#5CCFC1" : "#0B6E69"
    readonly property color accentFill: dark ? "#35B0A3" : "#0B6E69"
    readonly property color accentOn: dark ? "#04211E" : "#FFFFFF"
    readonly property color sel: dark ? "#213A37" : "#DDECE7"

    // Status
    readonly property color ok: dark ? "#6FD694" : "#1A6F37"
    readonly property color warn: dark ? "#F0BC5E" : "#8A5300"
    readonly property color bad: dark ? "#FF9385" : "#A8281B"
    readonly property color warnSoft: dark ? "#3B2F15" : "#F6E7C4"
    readonly property color badSoft: dark ? "#42211C" : "#F7DDD7"

    // The edge around a guest picture, and the dimming behind a dialog
    readonly property color screenEdge: dark ? Qt.rgba(243 / 255, 241 / 255, 233 / 255, 0.18) : Qt.rgba(36 / 255, 33 / 255, 27 / 255, 0.24)
    readonly property color scrim: dark ? Qt.rgba(0, 0, 0, 0.55) : Qt.rgba(36 / 255, 33 / 255, 27 / 255, 0.34)

    // Popovers cast two shadows: a near, sharp one and a far, soft one
    readonly property color shadowNear: dark ? Qt.rgba(0, 0, 0, 0.5) : Qt.rgba(60 / 255, 50 / 255, 30 / 255, 0.10)
    readonly property real shadowNearY: 1
    readonly property real shadowNearBlur: 2
    readonly property color shadowFar: dark ? Qt.rgba(0, 0, 0, 0.55) : Qt.rgba(60 / 255, 50 / 255, 30 / 255, 0.18)
    readonly property real shadowFarY: dark ? 16 : 14
    readonly property real shadowFarBlur: dark ? 40 : 36

    // Type: IBM Plex Sans for words, IBM Plex Mono for specs, paths and keys
    readonly property string sans: "IBM Plex Sans"
    readonly property string mono: "IBM Plex Mono"
    readonly property int textSize: 13       // body text, 18 px lines
    readonly property int lineHeight: 18
    readonly property int smallSize: 12      // secondary text, 16 px lines
    readonly property int smallLineHeight: 16
    readonly property int tinySize: 11       // section labels, keys and counts
    readonly property int largeSize: 14      // big buttons, machine names
    readonly property int searchSize: 15     // the command palette's field
    readonly property int titleSize: 16      // page and dialog titles
    readonly property int headingSize: 22    // the selected machine's name
    readonly property int displaySize: 26    // first-run heading

    readonly property int weightRegular: Font.Normal
    readonly property int weightMedium: Font.Medium
    readonly property int weightSemiBold: Font.DemiBold

    // Sizes
    readonly property int controlHeight: 32
    readonly property int controlHeightSmall: 26
    readonly property int controlHeightLarge: 40
    readonly property int radiusSmall: 4      // keys, thumbnails
    readonly property int radiusControl: 6    // small buttons, menu items, segments
    readonly property int radius: 8           // buttons and fields
    readonly property int radiusRow: 10       // machine rows and setup cards
    readonly property int radiusPopover: 12   // popovers and menus
    readonly property int iconSize: 16
    readonly property int iconSizeSmall: 12

    // Keyboard focus: a 2 px accent ring, 2 px outside the control
    readonly property int focusWidth: 2
    readonly property int focusGap: 2

    // Whatever is turned off
    readonly property real disabledOpacity: 0.45

    // Motion: popovers and menus fade in and out, in milliseconds
    readonly property int fadeIn: 90
    readonly property int fadeOut: 70
}
