// Brings a window back to the front when another process asks: from hidden,
// or from minimised to how it was shown before, maximised or full screen
// included, its process with it. The Library and the machine's window use
// it.
import QtQuick
import QtQuick.Window
import Beigebox.Ui

QtObject {
    id: root

    required property Window window
    // How the window was last shown
    property int shownAs: Window.Windowed

    readonly property Connections tracking: Connections {
        target: root.window

        function onVisibilityChanged(visibility) {
            if (visibility !== Window.Minimized && visibility !== Window.Hidden)
                root.shownAs = visibility
        }
    }

    function bringBack() {
        if (window.visibility === Window.Minimized || window.visibility === Window.Hidden)
            window.visibility = shownAs
        window.raise()
        window.requestActivate()
        AppFront.take()
    }
}
