// A button. kind: "default", "primary" (one per view, the main action) or
// "quiet" (no box until hovered). size: "small", "regular" or "large". danger
// colors the text for actions that lose work, such as removing machines. With
// an iconName and no text it is a square icon button; give it Accessible.name
// then. A trailing icon or a key hint can follow the text. compact shows only
// its icons, for a bar short of room. The icon is full size in every size of
// button, unless smallIcon; a trailing icon is small. A button showing only
// its icons, a menu's arrow or not, says its name under the pointer, with its
// key hint; hintAsTip moves a labelled button's hint there too. Every button
// of the UI is one; CommandButton builds on it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.Button {
    id: control

    property string kind: "default"
    property string size: "regular"
    property string iconName: ""
    // An icon after the text, such as "down" for a button that opens a menu
    property string trailingIconName: ""
    // A key shown after the text, such as "Enter"
    property string hint: ""
    // The key shows under the pointer instead, for a bar short of room
    property bool hintAsTip: false
    property bool danger: false
    // Only its icons; the text stays its name for screen readers
    property bool compact: false
    property bool smallIcon: false
    // Its icon filled, and in a color of its own, as a favourite's star
    property bool iconFilled: false
    property color iconColor: foreground

    // Its name isn't shown, only its icons
    readonly property bool nameHidden: (text === "" || compact) && iconName !== ""
    // A square with its one icon
    readonly property bool iconOnly: nameHidden && trailingIconName === ""
    readonly property bool primary: kind === "primary"
    readonly property int boxHeight: size === "small" ? Theme.controlHeightSmall
                                   : size === "large" ? Theme.controlHeightLarge : Theme.controlHeight
    readonly property color foreground: primary ? Theme.accentOn
                                      : danger ? Theme.bad
                                      : (kind === "quiet" && !hovered && !down) ? Theme.fg2 : Theme.fg

    implicitWidth: iconOnly ? boxHeight : implicitContentWidth + leftPadding + rightPadding
    implicitHeight: boxHeight
    padding: 0
    leftPadding: iconOnly ? 0 : size === "small" ? 8 : size === "large" ? 16 : 12
    rightPadding: leftPadding
    spacing: 6
    hoverEnabled: true
    // An action leaves the keys where they were when clicked, so a list's or
    // table's keys keep working; Tab still reaches it
    focusPolicy: Qt.TabFocus
    opacity: enabled ? 1 : Theme.disabledOpacity

    font.family: Theme.sans
    font.pixelSize: size === "small" ? Theme.smallSize : size === "large" ? Theme.largeSize : Theme.textSize
    font.weight: primary ? Theme.weightSemiBold : Theme.weightMedium

    Accessible.name: text

    // What a button shows only by its icons, or a hint kept for the tip
    Tip {
        text: control.hint !== "" ? qsTr("%1 (%2)").arg(control.Accessible.name).arg(control.hint) : control.Accessible.name
        wanted: control.hovered && !control.down && (control.nameHidden || (control.hintAsTip && control.hint !== ""))
    }

    contentItem: Item {
        implicitWidth: row.implicitWidth
        implicitHeight: row.implicitHeight

        Row {
            id: row

            anchors.centerIn: parent
            spacing: control.spacing

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.iconName !== ""
                name: control.iconName
                small: control.smallIcon
                filled: control.iconFilled
                color: control.iconColor
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                visible: text !== ""
                text: control.compact ? "" : control.text
                font.pixelSize: control.font.pixelSize
                font.weight: control.font.weight
                color: control.foreground
            }

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.trailingIconName !== ""
                name: control.trailingIconName
                small: true
                color: control.foreground
            }

            KeyHint {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.hint !== "" && !control.nameHidden && !control.hintAsTip
                text: control.hint
                overAccent: control.primary
            }
        }
    }

    background: ButtonFrame {
        implicitWidth: control.boxHeight
        implicitHeight: control.boxHeight
        radius: control.size === "small" ? Theme.radiusControl : Theme.radius
        control: control
        kind: control.kind
    }
}
