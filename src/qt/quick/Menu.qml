// A menu on a popover card. Fill it with MenuItem, MenuSeparator and
// MenuSection; open it with popup() at the pointer or under a button.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.Menu {
    id: control

    // As a submenu: the icon and the dim detail its item shows, such as "Tags"
    property string iconName: ""
    property string detail: ""

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, contentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, contentHeight + topPadding + bottomPadding)
    padding: 6
    margins: 8
    overlap: 6

    delegate: MenuItem {}

    contentItem: ListView {
        implicitHeight: contentHeight
        model: control.contentModel
        interactive: Window.window ? contentHeight + control.topPadding + control.bottomPadding > Window.window.height : false
        clip: true
        spacing: 1
        currentIndex: control.currentIndex
    }

    background: PopoverFrame {
        implicitWidth: 260
    }

    enter: PopupFade {}
    exit: PopupFade {
        opening: false
    }
}
