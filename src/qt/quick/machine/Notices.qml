// The emulator's short notices at the bottom of a machine's screen, one at a
// time: each fades in, goes after three seconds, and makes way for the next,
// the one before dimming as it goes. show() adds one; one with an action,
// such as Undo, offers it for twice as long.
pragma ComponentBehavior: Bound

import QtQuick
import Beigebox.Ui

Column {
    id: root

    // How long one stays
    property int lasting: 3000

    // The actions of the notices shown, by their number: a model keeps no
    // functions
    property var actions: ({})
    property int shownCount: 0

    function show(text, keys, iconName, actionText, action) {
        for (let i = 0; i < notices.count; ++i)
            notices.setProperty(i, "older", true)
        const number = ++shownCount
        if (action)
            actions[number] = action
        notices.append({ words: text, keyText: keys || "", icon: iconName || "", older: false, number: number,
                         actionWords: action ? actionText : "" })
        // Two at most: the newest and the one going
        while (notices.count > 2)
            forget(0)
    }

    function forget(index) {
        delete actions[notices.get(index).number]
        notices.remove(index)
    }

    spacing: 8

    ListModel {
        id: notices
    }

    Repeater {
        model: notices

        delegate: Toast {
            id: toast

            required property int index
            required property string words
            required property string keyText
            required property string icon
            required property bool older
            required property int number
            required property string actionWords

            x: (root.width - width) / 2
            text: words
            keys: keyText
            iconName: icon
            actionText: actionWords
            opacity: older ? 0.55 : 1
            onActed: {
                root.actions[number]()
                root.forget(index)
            }

            Behavior on opacity {
                NumberAnimation {
                    duration: Theme.fadeOut
                }
            }

            Timer {
                running: true
                interval: toast.older ? root.lasting / 3 : toast.actionText !== "" ? root.lasting * 2 : root.lasting
                onTriggered: root.forget(toast.index)
            }
        }
    }
}
