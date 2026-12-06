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
        // Takes the keys when the menu opens, so Up can start at the end
        focus: true

        // Up with nothing highlighted goes to the last entry, as Down goes
        // to the first; Qt's menu only steps up from a highlighted one
        Keys.onUpPressed: event => {
            event.accepted = control.currentIndex < 0 && control.highlightLast()
        }
    }

    function highlightLast() {
        for (let i = count - 1; i >= 0; i--) {
            const item = itemAt(i)
            if (item && item.activeFocusOnTab && item.enabled) {
                currentIndex = i
                return true
            }
        }
        return false
    }

    background: PopoverFrame {
        implicitWidth: 260
    }

    enter: PopupFade {}
    exit: PopupFade {
        opening: false
    }
}
