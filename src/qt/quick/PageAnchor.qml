// A link in a page's side list to one of its parts, such as a section of
// Preferences; current marks the part in view. PreferencesPage lists its
// sections with it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.AbstractButton {
    id: control

    property bool current: false

    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: 30
    leftPadding: 10
    rightPadding: 10
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    font.family: Theme.sans
    font.pixelSize: Theme.textSize

    Accessible.role: Accessible.Link
    Accessible.name: text
    Accessible.selected: current

    contentItem: Label {
        text: control.text
        verticalAlignment: Text.AlignVCenter
        font.weight: control.current ? Theme.weightSemiBold : Theme.weightRegular
        color: control.current || control.hovered ? Theme.fg : Theme.fg2
    }

    background: Rectangle {
        radius: Theme.radiusControl
        color: control.current ? Theme.sel : control.hovered ? Theme.hover : "transparent"

        FocusRing {
            visible: control.visualFocus
            baseRadius: Theme.radiusControl
        }
    }
}
