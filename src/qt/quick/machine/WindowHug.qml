// Holds a screen's window at the size the screen wants while it hugs its
// picture, so neither the user nor the window manager sizes it then, also
// when the window comes back from full screen. The window takes its size
// limits from here, and asks it whether it is a plain window or a
// maximised one; it tells the screen which. MachineWindow and ScreenWindow
// hold one each.
import QtQuick
import Beigebox.Ui

Item {
    id: root

    required property Window window
    property MachineScreen screen
    // The window's height around the screen area
    property real barsHeight: 0
    // The window's smallest size otherwise, for its own controls
    property size smallest: Qt.size(0, 0)
    // Set as the window is asked to fill the display, before it does
    property bool fullScreen: false

    // QWINDOWSIZE_MAX: no limit
    readonly property int unlimited: 16777215
    // Whether it hugs the picture whenever the window is a plain one, and
    // the window's size then: a hidden window takes it before it shows
    readonly property bool hugs: screen !== null && !screen.resizable && !fullScreen
                                 && screen.wantedSize.width > 0 && screen.wantedSize.height > 0
    readonly property size huggingSize: hugs ? Qt.size(Math.max(smallest.width, screen.wantedSize.width),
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
    readonly property size hugged: active ? huggingSize : Qt.size(0, 0)
    readonly property size minimumSize: active ? hugged : smallest
    readonly property size maximumSize: active ? hugged : Qt.size(unlimited, unlimited)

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

    Binding {
        target: root.window
        property: "width"
        when: root.active
        value: root.hugged.width
        restoreMode: Binding.RestoreNone
    }

    Binding {
        target: root.window
        property: "height"
        when: root.active
        value: root.hugged.height
        restoreMode: Binding.RestoreNone
    }
}
