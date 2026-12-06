// A line between groups of menu items. Menus split their items with it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.MenuSeparator {
    implicitWidth: contentItem.implicitWidth + leftPadding + rightPadding
    implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding
    padding: 4

    contentItem: Rectangle {
        implicitWidth: 100
        implicitHeight: 1
        color: Theme.line
    }
}
