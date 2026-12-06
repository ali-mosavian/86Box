// A thin bar at the edge of a list that scrolls: where the view is in it, and
// that there is more. It shows while there is more than fits, not only while
// the list moves, and takes no clicks. Attach it to a Flickable, as
// ScrollIndicator.vertical.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.ScrollIndicator {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitContentHeight + topPadding + bottomPadding)
    padding: 2
    visible: control.size < 1

    contentItem: Rectangle {
        implicitWidth: 4
        implicitHeight: 4
        radius: 2
        color: Theme.fg3
        opacity: control.active ? 0.8 : 0.45

        Behavior on opacity {
            NumberAnimation {
                duration: 150
            }
        }
    }
}
