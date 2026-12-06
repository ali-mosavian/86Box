// The emulator's own words in a well, in the mono type, such as an error's
// details. MessageCard shows them with it.
import QtQuick
import Beigebox.Ui

Rectangle {
    id: root

    property alias text: label.text

    implicitWidth: label.implicitWidth + 20
    implicitHeight: label.implicitHeight + 16
    radius: Theme.radiusControl
    color: Theme.well

    Label {
        id: label

        x: 10
        y: 8
        width: root.width - 20
        mono: true
        font.pixelSize: Theme.smallSize
        lineHeightMode: Text.FixedHeight
        lineHeight: 17
        wrapMode: Text.WrapAnywhere
        elide: Text.ElideNone
        textFormat: Text.PlainText
    }
}
