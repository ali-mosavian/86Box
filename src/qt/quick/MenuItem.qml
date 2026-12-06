// An item in a Menu: an icon (or a tick when checkable), the text with an
// optional second line, a dim detail, its shortcut, and an arrow for a submenu.
// danger colors the item for actions that lose work, such as "Turn off now".
// A checkable item shows a choice: bind ticked, not checked, to what it
// shows, and change that in onTriggered. radio shows it as one of a
// set, with a round mark instead of a tick.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.MenuItem {
    id: control

    property string iconName: (subMenu as Menu)?.iconName ?? ""
    property string subtext: ""
    property string detail: (subMenu as Menu)?.detail ?? ""
    property string hint: ""
    property bool mono: false
    property bool danger: false
    property bool ticked: false
    // A checkable item that is one choice of several shows a round mark
    property bool radio: false
    // Keeps the icon's room when there is no icon, so texts line up
    property bool reserveIcon: checkable

    readonly property color tint: danger ? Theme.bad : Theme.fg

    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: subtext !== "" ? implicitContentHeight + 16 : mono ? 30 : 34
    leftPadding: 10
    rightPadding: 10
    topPadding: subtext !== "" ? 8 : 0
    bottomPadding: topPadding
    hoverEnabled: true
    // The menu's keys and highlight pass over a hidden item
    activeFocusOnTab: visible
    opacity: enabled ? 1 : Theme.disabledOpacity
    font.family: Theme.sans
    font.pixelSize: mono ? Theme.smallSize : Theme.textSize
    font.weight: subtext !== "" ? Theme.weightMedium : Theme.weightRegular

    Accessible.name: text

    // A click flips checked and drops its binding, before triggered; the
    // choice decides again, so picking the ticked one keeps its tick
    checked: ticked
    onToggled: checked = Qt.binding(() => control.ticked)

    contentItem: ItemContent {
        iconName: control.checkable ? (control.checked ? "check" : "") : control.iconName
        radio: control.checkable && control.radio
        radioChecked: control.checked
        iconColor: control.danger ? Theme.bad : control.checkable ? Theme.fg : Theme.fg3
        reserveIcon: control.reserveIcon
        text: control.text
        textColor: control.tint
        mono: control.mono
        textSize: control.font.pixelSize
        textWeight: control.font.weight
        subtext: control.subtext
        detail: control.detail
        hint: control.hint
        trailingIcon: control.subMenu ? "right" : ""
        trailingSmall: true
        trailingColor: Theme.fg3
    }

    // The template draws these itself when set; ItemContent shows both instead
    indicator: null
    arrow: null

    background: Rectangle {
        radius: Theme.radiusControl
        color: control.highlighted ? Theme.hover : "transparent"
    }
}
