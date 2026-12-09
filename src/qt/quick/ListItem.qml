// A row in a pick's list or a popover, such as a card to choose or a disk
// image. selected marks the row that is in use; the pointer or the arrow keys
// light it. Pick and CommandPalette list with it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.ItemDelegate {
    id: control

    property string iconName: ""
    property bool reserveIcon: false
    property bool mono: false
    property string detail: ""
    // A second line under the text, such as where a file is
    property string subtext: ""
    // The keys that do the same, such as "Ctrl D"
    property string hint: ""
    property bool detailMono: false
    property bool selected: false
    // Dims the text, for rows that are done or out of reach
    property bool dim: false
    // On the selection color the dim text steps up a shade to stay readable
    property color detailColor: selected ? Theme.fg2 : Theme.fg3
    // Shows a tick at the end of the selected row, as a pick does
    property bool tickSelected: false
    // An icon at its end, such as the arrow of a row that opens more
    property string trailingIconName: ""

    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: 34
    leftPadding: 10
    rightPadding: 10
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    opacity: enabled ? 1 : Theme.disabledOpacity

    Accessible.role: Accessible.ListItem
    Accessible.name: text
    Accessible.selected: selected

    contentItem: ItemContent {
        iconName: control.iconName
        iconColor: control.selected ? Theme.fg : Theme.fg3
        reserveIcon: control.reserveIcon
        text: control.text
        subtext: control.subtext
        textColor: control.dim ? control.detailColor : Theme.fg
        mono: control.mono
        detail: control.detail
        detailMono: control.detailMono
        detailColor: control.detailColor
        hint: control.hint
        trailingIcon: control.trailingIconName !== "" ? control.trailingIconName
                    : control.tickSelected && control.selected ? "check" : ""
        reserveTrailing: control.tickSelected
    }

    background: Rectangle {
        radius: Theme.radiusControl
        color: control.selected ? Theme.sel : (control.highlighted || control.hovered) ? Theme.hover : "transparent"
    }
}
