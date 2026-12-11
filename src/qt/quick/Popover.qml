// A card that floats over the window, such as the floppy list over the guest
// screen. It closes on Escape and on a click outside; a modal one dims the
// window behind it. It is as high as what it holds. Dialog, CommandPalette,
// Pick and NewMachineDialog build on it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.Popup {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitContentHeight + topPadding + bottomPadding)
    padding: 8
    margins: 8
    focus: true

    background: PopoverFrame {}

    T.Overlay.modal: Rectangle {
        color: Theme.scrim
    }

    enter: PopupFade {}
    exit: PopupFade {
        opening: false
    }
}
