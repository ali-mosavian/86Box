// A running machine's window: the top bar, its first screen, and the foot
// with the device strip; in full screen only the screen, with a bar at the
// top edge. It carries out the app's commands, says why the machine is
// paused, shows the emulator's notices and messages, asks before closing,
// and opens a window for each other screen. The app makes it with the
// machine.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Window {
    id: root

    property Machine machine
    property string productName: ""
    // Set once the machine is taken care of, so the window may go
    property bool leaving: false

    readonly property MachineScreen screen: machine && machine.screens.length > 0 ? machine.screens[0] : null
    readonly property bool full: machine !== null && machine.fullScreen
    readonly property bool barsShown: !full
    readonly property real barsHeight: (bar.visible ? bar.height : 0) + (foot.visible ? foot.height : 0)
    // The composite colours are tuned on the moving picture, so that dialog
    // leaves the machine running; the emulator's messages hold it as any
    // dialog does
    readonly property bool dialogOpen: closeDialog.opened || confirm.opened || exactSize.opened || messageDialog.opened
    readonly property bool menuOpen: moreMenu.opened || powerMenu.opened || sendKeysMenu.opened || screensMenu.opened
                                     || fullBar.strip.popupOpen

    // What each of the app's commands does, by its name
    readonly property var commands: ({
        send_ctrl_alt_del: () => machine.sendKeys("ctrl_alt_del"),
        send_ctrl_alt_esc: () => machine.sendKeys("ctrl_alt_esc"),
        fullscreen: () => machine.fullScreen = !machine.fullScreen,
        toggle_osd: () => showBarKeys(),
        toggle_ui_fullscreen: () => showBarKeys(),
        screenshot: () => machine.screenshot(false, false),
        raw_screenshot: () => machine.screenshot(true, false),
        copy_screenshot: () => machine.screenshot(false, true),
        copy_raw_screenshot: () => machine.screenshot(true, true),
        fast_forward: () => machine.setFastForward(!machine.fastForward),
        release_mouse: () => machine.releaseMouse(),
        hard_reset: () => askRestart(),
        pause: () => machine.setPaused(!machine.paused),
        mute: () => machine.muted = !machine.muted,
        force_interpretation: () => machine.slowCpu = !machine.slowCpu,
        nmi: () => machine.sendNmi(),
        exit: () => askToClose(),
        // From the library, which already chose to shut it down
        shut_down: () => askShutDown()
    })

    function keys(name) {
        return machine ? (machine.keys[name] || "") : ""
    }

    function run(name) {
        const command = commands[name]
        if (command)
            command()
    }

    // Closing asks what happens to the machine, unless it is settled
    function askToClose() {
        switch (machine.closeStep()) {
        case Machine.CloseRefused:
            area.notify(qsTr("Press %1 to free the mouse, then close the window."), keys("release_mouse"), "mouse")
            break
        case Machine.CloseAsks:
            closeDialog.open()
            break
        case Machine.CloseConfirms:
            askShutDown()
            break
        default:
            machine.close(machine.closeAction, false)
        }
    }

    function askShutDown() {
        if (!machine.confirmTurnOff) {
            machine.close(Machine.ShutDown, false)
            return
        }
        confirm.ask(qsTr("Shut %1 down?").arg(machine.name),
                    qsTr("Closing the window shuts the machine down, like its power button. Work that isn't saved inside it is lost."),
                    qsTr("Shut down"), false, () => machine.close(Machine.ShutDown, false))
    }

    function askRestart() {
        if (!machine.confirmRestart) {
            machine.restart()
            return
        }
        confirm.ask(qsTr("Restart %1?").arg(machine.name),
                    qsTr("This presses its reset button. Work that isn't saved inside the machine is lost."),
                    qsTr("Restart"), true, stopAsking => {
                        if (stopAsking)
                            machine.confirmRestart = false
                        machine.restart()
                    })
    }

    function askTurnOff() {
        if (!machine.confirmTurnOff) {
            machine.turnOff()
            return
        }
        confirm.ask(qsTr("Turn %1 off now?").arg(machine.name),
                    qsTr("Like pulling the plug. Work that isn't saved inside the machine is lost."),
                    qsTr("Turn off now"), true, stopAsking => {
                        if (stopAsking)
                            machine.confirmTurnOff = false
                        machine.turnOff()
                    })
    }

    // The full-screen bar with the keyboard on it
    function showBarKeys() {
        if (!full)
            return
        fullBar.keyboard = true
        fullBar.forceActiveFocus()
    }

    function giveKeysBack() {
        fullBar.keyboard = false
        area.guest.forceActiveFocus()
    }

    function popupUnder(menu, button) {
        menu.popup(button, 0, button.height + 4)
    }

    // The device strips' menus and panels go with the bar they came from
    function closeStrips() {
        foot.strip.closeAll()
        fullBar.strip.closeAll()
    }

    title: machine ? qsTr("%1 · %2").arg(machine.name).arg(productName) : productName
    color: Theme.panel
    width: 800
    height: 600 + barsHeight
    minimumWidth: hug.minimumSize.width
    minimumHeight: hug.minimumSize.height
    maximumWidth: hug.maximumSize.width
    maximumHeight: hug.maximumSize.height

    onClosing: close => {
        close.accepted = leaving
        if (!leaving)
            askToClose()
    }
    onVisibilityChanged: {
        if (root.visibility === Window.Hidden || root.visibility === Window.Minimized)
            closeStrips()
        if (!screen)
            return
        screen.maximized = root.visibility === Window.Maximized
        screen.fullScreen = root.visibility === Window.FullScreen
        if (machine.fullScreen !== (root.visibility === Window.FullScreen) && root.visibility !== Window.Minimized && root.visibility !== Window.Hidden)
            machine.fullScreen = root.visibility === Window.FullScreen
    }
    // The keys go back to the machine when the strips' menus close
    readonly property bool stripOpen: foot.strip.popupOpen || fullBar.strip.popupOpen
    onStripOpenChanged: {
        if (!stripOpen && !dialogOpen)
            giveKeysBack()
    }
    onDialogOpenChanged: {
        if (machine)
            machine.setDialogOpen(dialogOpen)
        if (!dialogOpen)
            area.guest.forceActiveFocus()
    }

    WindowHug {
        id: hug

        window: root
        screen: root.screen
        barsHeight: root.barsHeight
        smallest: Qt.size(bar.minimumWidth, 200)
    }

    Connections {
        target: root.screen

        function onWindowSizeRequested(size) {
            if (root.visibility !== Window.Windowed)
                root.showNormal()
            root.width = Math.max(bar.minimumWidth, size.width)
            root.height = size.height + root.barsHeight
        }
    }

    Connections {
        target: root.machine

        function onCommandTriggered(name) {
            root.run(name)
        }

        function onNotice(text, keys, iconName) {
            area.notify(text, keys, iconName)
        }

        function onScreenshotTaken(file, screen) {
            if (screen === 0) {
                area.showScreenshot(file)
                cameraTick.restart()
            } else {
                const window = others.objectAt(screen - 1)
                if (window)
                    window.showScreenshot(file)
            }
        }

        function onFullScreenChanged() {
            root.closeStrips()
            // The size limits go first, or the window manager keeps them
            hug.fullScreen = root.machine.fullScreen
            if (root.machine.fullScreen && root.visibility !== Window.FullScreen)
                root.showFullScreen()
            else if (!root.machine.fullScreen && root.visibility === Window.FullScreen)
                root.showNormal()
            root.giveKeysBack()
        }

        function onWindowCloseRequested() {
            root.leaving = true
            root.close()
        }

        function onWindowHideRequested() {
            root.hide()
        }

        function onWindowShowRequested() {
            root.show()
            root.raise()
            root.requestActivate()
        }
    }

    // The camera shows a tick for a moment after a screenshot
    Timer {
        id: cameraTick

        interval: 1500
    }

    // Images dropped anywhere go in the first drive that takes them; the
    // strip takes those dropped on a drive itself
    DropArea {
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: drop => {
            if (drop.hasUrls && foot.strip.dropFiles(drop.urls))
                drop.accept()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        MachineBar {
            id: bar

            Layout.fillWidth: true
            visible: root.barsShown && root.machine !== null && root.machine.topBarShown
            machine: root.machine
            screenshotTaken: cameraTick.running
            onSendKeysRequested: button => root.popupUnder(sendKeysMenu, button)
            onPowerRequested: button => root.popupUnder(powerMenu, button)
            onMoreRequested: button => root.popupUnder(moreMenu, button)
        }

        ScreenArea {
            id: area

            Layout.fillWidth: true
            Layout.fillHeight: true
            focus: true
            machine: root.machine
            screen: root.screen
            productName: root.productName

            // Paused by hand, Space resumes; the machine takes no keys then
            Keys.onSpacePressed: event => {
                if (root.machine.pausedBy === Machine.ByUser)
                    root.machine.setPaused(false)
                else
                    event.accepted = false
            }
        }

        MachineFootBar {
            id: foot

            Layout.fillWidth: true
            visible: root.barsShown && root.machine !== null && root.machine.stripShown
            machine: root.machine
            onScreensRequested: button => root.popupUnder(screensMenu, button)
        }
    }

    // Full screen: the bar comes with the mouse at the top edge
    Item {
        id: topEdge

        anchors.top: parent.top
        width: parent.width
        height: 4
        visible: root.full

        HoverHandler {
            id: edgeHover
        }
    }

    FullScreenBar {
        id: fullBar

        property bool keyboard: false

        anchors.horizontalCenter: parent.horizontalCenter
        y: 10
        visible: root.full && (keyboard || edgeHover.hovered || barHover.hovered || root.menuOpen)
        machine: root.machine
        screenshotTaken: cameraTick.running
        onSendKeysRequested: button => root.popupUnder(sendKeysMenu, button)
        onPowerRequested: button => root.popupUnder(powerMenu, button)
        onMoreRequested: button => root.popupUnder(moreMenu, button)
        onDone: root.giveKeysBack()

        HoverHandler {
            id: barHover
        }
    }

    FullScreenHints {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 48
        visible: fullBar.visible
        machine: root.machine
        keyboard: fullBar.keyboard
    }

    LogPanel {
        id: log

        anchors.right: parent.right
        anchors.rightMargin: 10
        y: root.full ? 62 : bar.visible ? bar.height + 10 : 10
        height: Math.min(implicitHeight, root.height - y - 10 - (foot.visible ? foot.height : 0))
        visible: false
        machine: root.machine
        onCloseRequested: {
            visible = false
            area.guest.forceActiveFocus()
        }
    }

    MoreMenu {
        id: moreMenu

        machine: root.machine
        productName: root.productName
        onExactSizeRequested: exactSize.open()
        onCompositeRequested: composite.open()
        onLogRequested: {
            log.visible = true
            log.forceActiveFocus()
        }
    }

    PowerMenu {
        id: powerMenu

        machine: root.machine
        onRestartRequested: root.askRestart()
        onTurnOffRequested: root.askTurnOff()
    }

    SendKeysMenu {
        id: sendKeysMenu

        machine: root.machine
    }

    ScreensMenu {
        id: screensMenu

        machine: root.machine
    }

    CloseDialog {
        id: closeDialog

        machine: root.machine
    }

    ConfirmDialog {
        id: confirm

        property var whenYes: null

        function ask(title, text, action, canStopAsking, yes) {
            // A question from outside, such as the library's, brings the
            // window back to be answered
            if (!root.visible) {
                root.show()
                root.requestActivate()
            }
            confirm.title = title
            confirm.text = text
            confirm.action = action
            confirm.canStopAsking = canStopAsking
            whenYes = yes
            open()
        }

        onConfirmed: stopAsking => {
            if (whenYes)
                whenYes(stopAsking)
        }
    }

    ExactSizeDialog {
        id: exactSize

        screen: root.screen
    }

    CompositeDialog {
        id: composite

        machine: root.machine
    }

    MessageDialog {
        id: messageDialog

        messages: root.machine ? root.machine.messages : null
        canShowLog: true
        onLogRequested: {
            log.visible = true
            log.forceActiveFocus()
        }
    }

    // The other screens, each in its own window
    Instantiator {
        id: others

        model: root.machine ? root.machine.screens.slice(1) : []

        delegate: ScreenWindow {
            id: other

            required property MachineScreen modelData

            machine: root.machine
            screen: modelData
            productName: root.productName
            hostShown: root.visible && root.visibility !== Window.Minimized

            Component.onCompleted: placeBeside(root)

            Connections {
                target: other.modelData

                function onBesideRequested() {
                    other.placeBeside(root)
                }
            }
        }
    }
}
