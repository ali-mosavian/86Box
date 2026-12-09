// A screen's window's size. It hugs the picture while the window is a plain
// one and the screen wants a fixed size, also when the window comes back
// from full screen: a WindowHold holds the window there, or lets it go down
// to its smallest size, and to any in full screen. It takes a size the
// screen asks for once, in one step. The window asks it whether it is a
// plain window or a maximised one; it tells the screen which. MachineWindow
// and ScreenWindow have one each.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    required property Window window
    property MachineScreen screen
    // The window's height around the screen area
    property real barsHeight: 0
    // The window's width beside it, such as a panel's at its side
    property real sideWidth: 0
    // The window's smallest size otherwise, for its own controls
    property size smallest: Qt.size(0, 0)
    // Set as the window is asked to fill the display, before it does
    property bool fullScreen: false

    // Whether it hugs the picture whenever the window is a plain one, and
    // the window's size then: a hidden window takes it before it shows
    readonly property bool hugs: screen !== null && !screen.resizable && !fullScreen
                                 && screen.wantedSize.width > 0 && screen.wantedSize.height > 0
    readonly property size huggingSize: hugs ? Qt.size(Math.max(smallest.width, screen.wantedSize.width + Math.round(sideWidth)),
                                                       screen.wantedSize.height + Math.round(barsHeight))
                                             : Qt.size(0, 0)

    // Whether the platform called the window maximised while it was held.
    // A held window can't be: macOS calls a window zoomed once its frame is
    // its largest size, as a held window's is, and Qt reports that as
    // maximised each time the window moves. Until the platform says
    // otherwise, it is the plain window it was.
    property bool heldWhenCalledMaximized: false
    readonly property bool calledMaximized: window.visibility === Window.Maximized
    // Not full screen, maximised, minimised or hidden
    readonly property bool plain: window.visibility === Window.Windowed
                                  || (calledMaximized && (hugs || heldWhenCalledMaximized))
    readonly property bool maximized: calledMaximized && !plain

    readonly property bool active: hugs && plain
    // From asking for full screen until it is a window again, the window
    // has no limits and changes none: the system sizes it then, and a
    // limit changed midway has Qt set the frame's buttons again
    readonly property bool unlimited: fullScreen || window.visibility === Window.FullScreen

    // Hidden or minimised, the screen keeps whether it was maximised
    function tellScreen() {
        if (screen && (plain || maximized))
            screen.maximized = maximized
    }

    onPlainChanged: tellScreen()
    onMaximizedChanged: tellScreen()

    Connections {
        target: root.window

        function onVisibilityChanged() {
            root.heldWhenCalledMaximized = root.calledMaximized && root.hugs
        }
    }

    Connections {
        target: root.screen

        function onWindowSizeRequested(size) {
            if (!root.plain)
                root.window.showNormal()
            root.window.setGeometry(root.window.x, root.window.y, Math.max(root.smallest.width, size.width + Math.round(root.sideWidth)),
                                    size.height + Math.round(root.barsHeight))
        }
    }

    WindowHold {
        window: root.window
        size: root.active ? root.huggingSize : Qt.size(0, 0)
        smallest: root.unlimited ? Qt.size(0, 0) : root.smallest
    }
}
