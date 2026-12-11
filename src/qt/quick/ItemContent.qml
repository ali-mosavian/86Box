// What a row in a menu, pick or popover list shows, left to right: an icon,
// the text with an optional second line, a dim detail, a key, a trailing icon.
// ListItem and MenuItem lay out their content with it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

RowLayout {
    id: root

    property string iconName: ""
    property color iconColor: Theme.fg3
    // A round choice mark in the icon's place, for one choice of several
    property bool radio: false
    property bool radioChecked: false
    // Keeps the icon's room when there is no icon, so texts line up
    property bool reserveIcon: false
    property string text: ""
    property color textColor: Theme.fg
    property bool mono: false
    property int textSize: mono ? Theme.smallSize : Theme.textSize
    property int textWeight: subtext !== "" ? Theme.weightMedium : Theme.weightRegular
    property string subtext: ""
    property string detail: ""
    property color detailColor: Theme.fg3
    property bool detailMono: false
    property string hint: ""
    property string trailingIcon: ""
    property color trailingColor: Theme.fg
    property bool trailingSmall: false
    property bool reserveTrailing: false

    spacing: 10

    Item {
        Layout.preferredWidth: Theme.iconSize
        Layout.preferredHeight: Theme.iconSize
        Layout.alignment: root.subtext !== "" ? Qt.AlignTop : Qt.AlignVCenter
        Layout.topMargin: root.subtext !== "" ? 1 : 0
        visible: root.iconName !== "" || root.reserveIcon || root.radio

        Icon {
            anchors.fill: parent
            name: root.iconName
            color: root.iconColor
            visible: root.iconName !== "" && !root.radio
        }

        RadioMark {
            anchors.fill: parent
            visible: root.radio
            checked: root.radioChecked
        }
    }

    // Asks for the text's whole width, so a menu widens for it, rounded up
    // as the layout rounds it down; the line under it wraps in what room
    // there is
    Column {
        Layout.fillWidth: true
        Layout.preferredWidth: Math.ceil(title.implicitWidth)
        Layout.alignment: Qt.AlignVCenter

        Label {
            id: title

            width: parent.width
            text: root.text
            mono: root.mono
            font.pixelSize: root.textSize
            font.weight: root.textWeight
            color: root.textColor
        }

        Label {
            width: parent.width
            visible: text !== ""
            text: root.subtext
            wrapMode: Text.WordWrap
            elide: Text.ElideNone
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.smallLineHeight
            font.pixelSize: Theme.smallSize
            color: Theme.fg3
        }
    }

    Label {
        visible: text !== ""
        text: root.detail
        mono: root.detailMono
        font.pixelSize: Theme.smallSize
        color: root.detailColor
    }

    KeyHint {
        visible: text !== ""
        text: root.hint
    }

    Item {
        Layout.preferredWidth: root.trailingSmall ? Theme.iconSizeSmall : Theme.iconSize
        Layout.preferredHeight: Layout.preferredWidth
        visible: root.trailingIcon !== "" || root.reserveTrailing

        Icon {
            anchors.fill: parent
            name: root.trailingIcon
            small: root.trailingSmall
            color: root.trailingColor
            visible: root.trailingIcon !== ""
        }
    }
}
