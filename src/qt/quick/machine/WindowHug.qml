// A screen's window's size. While the window is a plain one and the screen
// wants a size of its own, the window hugs the picture: it takes that size
// as it shows, as it comes back from full screen or maximised, and as the
// guest changes mode, in one step each time. It stays any window: the user
// may size it and maximise it. Sized by hand, or by the window manager, it
// keeps that size until a size is picked again (MachineScreen.sizePicked).
// It keeps the window's smallest size, and none in full screen. The window
// asks it whether it is a plain window or a maximised one; it tells the
// screen which. MachineWindow and ScreenWindow have one each.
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
    // The window's smallest size, for its own controls
    property size smallest: Qt.size(0, 0)
    // Set as the window is asked to fill the display, before it does
    property bool fullScreen: false

    // Whether the screen wants a size of its own, and the window's size
    // then: a hidden window takes it before it shows
    readonly property bool hugs: screen !== null && !screen.resizable && !fullScreen
                                 && screen.wantedSize.width > 0 && screen.wantedSize.height > 0
    readonly property size huggingSize: hugs ? Qt.size(Math.max(smallest.width, screen.wantedSize.width + Math.round(sideWidth)),
                                                       Math.max(smallest.height, screen.wantedSize.height + Math.round(barsHeight)))
                                             : Qt.size(0, 0)

    // Whether it follows the picture: until the user or the window manager
    // gives the window another size, and again once a size is picked
    property bool following: true
    // A size it asked of the window that the window has yet to report
    property bool asking: false

    readonly property bool atHuggingSize: hugs && window.width === huggingSize.width && window.height === huggingSize.height
    // macOS calls a window zoomed when its frame is as large as it may be,
    // and Qt reports that as maximised: at its picture's size, the window
    // is still the plain window it was
    readonly property bool calledMaximized: window.visibility === Window.Maximized
    // Not full screen, maximised, minimised or hidden
    readonly property bool plain: window.visibility === Window.Windowed || (calledMaximized && atHuggingSize)
    readonly property bool maximized: calledMaximized && !plain

    readonly property bool active: hugs && plain && following
    // From asking for full screen until it is a window again, the window
    // has no limits and changes none: the system sizes it then, and a
    // limit changed midway has Qt set the frame's buttons again
    readonly property bool unlimited: fullScreen || window.visibility === Window.FullScreen

    // Hidden or minimised, the screen keeps whether it was maximised
    function tellScreen() {
        if (screen && (plain || maximized))
            screen.maximized = maximized
    }

    function hug() {
        if (!active || atHuggingSize)
            return
        asking = true
        window.setGeometry(window.x, window.y, huggingSize.width, huggingSize.height)
    }

    // A size the window reports: the one it was asked for, or one the user
    // or the window manager gave it, which it keeps
    function noticeSize() {
        if (active && !atHuggingSize && !asking)
            following = false
        asking = false
    }

    onPlainChanged: tellScreen()
    onMaximizedChanged: tellScreen()
    onActiveChanged: Qt.callLater(hug)
    onHuggingSizeChanged: Qt.callLater(hug)

    Connections {
        target: root.window

        function onWidthChanged() {
            Qt.callLater(root.noticeSize)
        }

        function onHeightChanged() {
            Qt.callLater(root.noticeSize)
        }
    }

    Connections {
        target: root.screen

        function onSizePicked() {
            root.following = true
            Qt.callLater(root.hug)
        }

        function onWindowSizeRequested(size) {
            if (!root.plain)
                root.window.showNormal()
            root.window.setGeometry(root.window.x, root.window.y, Math.max(root.smallest.width, size.width + Math.round(root.sideWidth)),
                                    Math.max(root.smallest.height, size.height + Math.round(root.barsHeight)))
        }
    }

    Binding {
        target: root.window
        property: "minimumWidth"
        value: root.unlimited ? 0 : root.smallest.width
    }

    Binding {
        target: root.window
        property: "minimumHeight"
        value: root.unlimited ? 0 : root.smallest.height
    }
}
