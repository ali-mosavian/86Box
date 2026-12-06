// The emulator's short notices at the bottom of a machine's screen, one at a
// time: each fades in, goes after three seconds, and makes way for the next,
// the one before dimming as it goes. show() adds one.
pragma ComponentBehavior: Bound

import QtQuick
import Beigebox.Ui

Column {
    id: root

    // How long one stays
    property int lasting: 3000

    function show(text, keys, iconName) {
        for (let i = 0; i < notices.count; ++i)
            notices.setProperty(i, "older", true)
        notices.append({ words: text, keyText: keys || "", icon: iconName || "", older: false })
        // Two at most: the newest and the one going
        while (notices.count > 2)
            notices.remove(0)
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

            x: (root.width - width) / 2
            text: words
            keys: keyText
            iconName: icon
            opacity: older ? 0.55 : 1

            Behavior on opacity {
                NumberAnimation {
                    duration: Theme.fadeOut
                }
            }

            Timer {
                running: true
                interval: toast.older ? root.lasting / 3 : root.lasting
                onTriggered: notices.remove(toast.index)
            }
        }
    }
}
