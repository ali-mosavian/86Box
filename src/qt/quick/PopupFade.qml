// How a popover or a menu comes and goes: a short fade.
import QtQuick
import Beigebox.Ui

Transition {
    id: fade

    // true for the popup opening, false for it closing
    property bool opening: true

    NumberAnimation {
        property: "opacity"
        from: fade.opening ? 0 : 1
        to: fade.opening ? 1 : 0
        duration: fade.opening ? Theme.fadeIn : Theme.fadeOut
        easing.type: fade.opening ? Easing.OutCubic : Easing.InCubic
    }
}
