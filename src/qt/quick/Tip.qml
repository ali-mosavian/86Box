// A tooltip: a few words on a small card by the control it sits in, in the
// popovers' colours, after the usual pause. Nothing of it is made until it
// is wanted, so a page of many controls costs no tooltips. Button and the
// device strip's buttons and lists show theirs with it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

Loader {
    id: root

    property string text
    // Whether to show it, such as while its control is hovered
    property bool wanted: false

    anchors.fill: parent
    active: wanted && text !== ""

    sourceComponent: T.ToolTip {
        id: tip

        parent: root
        text: root.text
        // Above its control, or under it where there is no room
        x: (parent.width - width) / 2
        y: -height - 4
        margins: 6
        topPadding: 4
        bottomPadding: 4
        leftPadding: 8
        rightPadding: 8
        implicitWidth: implicitContentWidth + leftPadding + rightPadding
        implicitHeight: implicitContentHeight + topPadding + bottomPadding
        delay: 600
        visible: true

        contentItem: Label {
            text: tip.text
            font.pixelSize: Theme.smallSize
            lineHeight: 16
            lineHeightMode: Text.FixedHeight
            elide: Text.ElideNone
        }

        background: PopoverFrame {
            radius: Theme.radiusControl
        }

        enter: PopupFade {}
    }
}
