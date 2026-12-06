// A menu's title in a window's menu bar; it opens its menu below it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.AbstractButton {
    id: control

    property Menu menu

    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: 28
    leftPadding: 8
    rightPadding: 8
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    font.family: Theme.sans
    font.pixelSize: Theme.textSize

    readonly property bool lit: hovered || (menu && menu.visible)

    Accessible.role: Accessible.MenuItem
    Accessible.name: text

    onClicked: {
        if (menu)
            menu.popup(control, 0, control.height + 4)
    }

    background: Rectangle {
        radius: Theme.radiusControl
        color: control.lit ? Theme.hover : "transparent"
    }

    contentItem: Label {
        text: control.text
        font: control.font
        color: control.lit ? Theme.fg : Theme.fg2
    }
}
