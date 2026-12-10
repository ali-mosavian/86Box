// A menu on a popover card. Fill it with MenuItem, MenuSeparator and
// MenuSection; open it with popup() at the pointer or under a button. A menu
// taller than its window scrolls: a bar at its edge says so, and it ends part
// way through an item, so the next one peeks out. Hide an item with its height
// at 0 as well; the highlight and the arrow keys pass over it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.Menu {
    id: control

    // As a submenu: the icon and the dim detail its item shows, such as "Tags"
    property string iconName: ""
    property string detail: ""

    // Left or Right pressed in a menu of a menu bar, not on a submenu's
    // item: the bar opens the menu beside it, by direction -1 or 1
    signal stepped(int direction)

    // As wide as its widest shown item, at least the card's own width; the
    // list draws no width of its own from its items
    readonly property real itemsWidth: {
        let widest = 0
        for (let i = 0; i < contentModel.count; ++i) {
            const item = contentModel.get(i)
            if (item.visible && item.height > 0)
                widest = Math.max(widest, item.implicitWidth)
        }
        return widest
    }

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, itemsWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, contentHeight + topPadding + bottomPadding)
    padding: 6
    margins: 8
    overlap: 6

    delegate: MenuItem {}

    // How tall the items show in that much room: through the middle of the
    // last item whose middle fits, so the next one peeks out. Short rows,
    // such as separators, are passed over.
    function peekHeight(room, spacing) {
        let top = 0
        let cut = room
        for (let i = 0; i < contentModel.count; ++i) {
            const item = contentModel.get(i)
            const middle = top + item.height / 2
            if (middle > room)
                break
            if (item.height >= 20)
                cut = middle
            top += item.height + spacing
        }
        return cut
    }

    contentItem: ListView {
        // The room the window leaves the items
        readonly property real room: (Window.window ? Window.height : Infinity) - control.topMargin - control.bottomMargin - control.topPadding - control.bottomPadding
        readonly property bool scrolls: contentHeight > room

        implicitHeight: scrolls ? control.peekHeight(room, spacing) : contentHeight
        model: control.contentModel
        interactive: scrolls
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

        // Right opens a highlighted item's submenu and Left closes a
        // submenu, as Qt's menu does; otherwise they go along the bar
        Keys.onLeftPressed: event => {
            event.accepted = !control.parentMenu
            if (event.accepted)
                control.stepped(-1)
        }
        Keys.onRightPressed: event => {
            const item = control.itemAt(control.currentIndex)
            event.accepted = !(item && item.subMenu)
            if (event.accepted)
                control.stepped(1)
        }

        T.ScrollIndicator.vertical: ScrollIndicator {
            parent: control.contentItem.parent
            anchors.top: control.contentItem.top
            anchors.bottom: control.contentItem.bottom
            anchors.right: control.contentItem.right
            anchors.rightMargin: -control.rightPadding + 1
        }
    }

    // The keys reach only items shown and enabled, as MenuItem sets
    function reachable(item) {
        return item !== null && item.activeFocusOnTab && item.enabled
    }

    function highlightFirst() {
        for (let i = 0; i < count; i++) {
            if (reachable(itemAt(i))) {
                currentIndex = i
                return true
            }
        }
        return false
    }

    function highlightLast() {
        for (let i = count - 1; i >= 0; i--) {
            if (reachable(itemAt(i))) {
                currentIndex = i
                return true
            }
        }
        return false
    }

    // A submenu opens on its first enabled item, which may be hidden; the
    // highlight moves to the first shown, once the items know they show
    onVisibleChanged: {
        if (visible && currentIndex >= 0 && !reachable(itemAt(currentIndex)))
            highlightFirst()
    }

    background: PopoverFrame {
        implicitWidth: 260
    }

    enter: PopupFade {}
    exit: PopupFade {
        opening: false
    }
}
