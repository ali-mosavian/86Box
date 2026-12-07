// One device in the strip: its light, its icon, its short name and what is
// in it, such as "A: DISK2.IMG", or only an icon for the network and the
// sound. compact keeps the light, the icon and the name, for a crowded
// strip. A click opens its menu; right-click or the menu key asks for the
// menu too.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.AbstractButton {
    id: control

    property string label: ""
    property string image: ""
    property string iconName: ""
    property int place: Devices.Drive
    property int light: Devices.NoLight
    property int mark: Devices.NoMark
    property string status: ""
    property string tip: ""
    property bool compact: false
    // Its menu or panel is open
    property bool open: false
    // While a file is dragged: "target" when it takes it, "off" when not
    property string dropState: ""
    // Its tip waits, as after a drop until the pointer moves
    property bool tipHeld: false

    // What the strip lays out by, whatever compact is
    readonly property real fullWidth: widthOf(fullMetrics)
    readonly property real compactWidth: widthOf(compactMetrics)

    signal menuRequested()

    readonly property var markIcons: ({
        [Devices.WriteProtected]: "lock",
        [Devices.Playing]: "play",
        [Devices.Paused]: "pause",
        [Devices.Recording]: "rec",
        [Devices.Unplugged]: "unplug",
        [Devices.Muted]: "mute",
        [Devices.Asleep]: "monitor",
        [Devices.Forced]: "chip",
        // Greyed, as the sound during fast forward
        [Devices.Silenced]: iconName
    })
    readonly property string markIcon: markIcons[mark] || ""
    // These marks take the place of the device's icon
    readonly property bool markReplaces: mark >= Devices.Unplugged
    // A hard disk bus named in words, "IDE", needs no icon; a disk's letter does
    readonly property bool namedBus: place === Devices.Disk && label !== "" && !label.endsWith(":")
    readonly property string shownIcon: markReplaces ? markIcon
                                      : namedBus || place === Devices.Screen ? "" : iconName
    readonly property string leadIcon: mark === Devices.WriteProtected ? markIcon : ""
    readonly property string stateIcon: mark === Devices.Playing || mark === Devices.Paused
                                        || mark === Devices.Recording ? markIcon : ""
    // The network shows a light only while it is busy
    readonly property int shownLight: place === Devices.Network && light !== Devices.Reading
                                      && light !== Devices.Writing ? Devices.NoLight : light
    readonly property string shownImage: image !== "" ? image : light === Devices.Empty ? status : ""
    readonly property string fullText: label === "" ? shownImage
                                     : shownImage === "" ? label
                                     : label + (label.endsWith(":") ? " " : " · ") + shownImage
    // A port's "Card 2:" reads "Card 2" alone; a drive keeps its letter's colon
    readonly property string compactText: label.length > 2 ? label.replace(/:$/, "") : label
    readonly property color textColor: mark === Devices.Forced ? Theme.warn
                                     : mark === Devices.Asleep || place === Devices.Screen ? Theme.fg3
                                     : hovered || open ? Theme.fg : Theme.fg2

    function widthOf(metrics) {
        const parts = [leadIcon !== "" ? 12 : 0, lamp.implicitWidth, shownIcon !== "" ? Theme.iconSize : 0,
                       stateIcon !== "" ? 12 : 0, metrics.text !== "" ? Math.ceil(metrics.advanceWidth) : 0]
            .filter(w => w > 0)
        return leftPadding + rightPadding + parts.reduce((sum, w) => sum + w, 0) + Math.max(0, parts.length - 1) * row.spacing
    }

    implicitWidth: compact ? compactWidth : fullWidth
    implicitHeight: 26
    leftPadding: 8
    rightPadding: 8
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    opacity: dropState === "off" ? Theme.disabledOpacity : 1

    Accessible.role: Accessible.Button
    Accessible.name: tip !== "" ? tip : fullText
    Tip {
        text: control.tip
        wanted: control.hovered && !control.open && control.dropState === "" && !control.tipHeld
    }

    Keys.onMenuPressed: menuRequested()
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    TextMetrics {
        id: fullMetrics

        text: control.fullText
        font: name.font
    }

    TextMetrics {
        id: compactMetrics

        text: control.compactText
        font: name.font
    }

    // Takes the right button from the button, which would click on it too
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        onClicked: control.menuRequested()
    }

    contentItem: Item {
        Row {
            id: row

            anchors.verticalCenter: parent.verticalCenter
            spacing: 6

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.leadIcon !== ""
                width: 12
                height: 12
                small: true
                name: control.leadIcon
                color: Theme.fg3
            }

            DeviceLight {
                id: lamp

                anchors.verticalCenter: parent.verticalCenter
                light: control.shownLight
            }

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.shownIcon !== ""
                width: Theme.iconSize
                height: Theme.iconSize
                name: control.shownIcon
                color: control.mark === Devices.Forced ? Theme.warn : control.markReplaces ? Theme.fg3 : Theme.fg2
            }

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.stateIcon !== ""
                width: 12
                height: 12
                small: true
                name: control.stateIcon
                color: Theme.fg2
            }

            Label {
                id: name

                anchors.verticalCenter: parent.verticalCenter
                visible: text !== ""
                text: control.compact ? control.compactText : control.fullText
                color: control.textColor
                mono: control.place === Devices.Screen
                font.pixelSize: Theme.smallSize
            }
        }
    }

    background: Rectangle {
        radius: Theme.radiusControl
        color: control.dropState === "target" ? Theme.sel
             : control.hovered || control.open || control.down ? Theme.hover : "transparent"
        border.width: control.dropState === "target" ? 2 : 0
        border.color: Theme.accent

        FocusRing {
            baseRadius: parent.radius
            visible: control.visualFocus
        }
    }
}
