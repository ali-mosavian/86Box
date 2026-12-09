// A running machine's window: the top bar, its first screen, and the foot
// with the device strip; in full screen only the screen, with a bar at the
// top edge. With its top bar hidden the picture reaches the window's top
// edge, and the whole top bar comes over it there, the title bar while it
// shows. The bar's key moves the keyboard to the top bar in every state:
// Tab goes on into the strip, Esc gives the keys back. It carries out the app's commands, says why the machine is
// paused, shows the emulator's notices and messages, asks before closing,
// and opens a window for each other screen. The Screen effects panel opens
// at its side. On macOS its menus are in the system's menu bar too
// (MacMenuBar). The app makes it with the machine.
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
    // The bars it shows as a plain window, which full screen hides
    readonly property bool topBarWanted: machine !== null && machine.topBarShown
    readonly property bool stripWanted: machine !== null && machine.stripShown
    // The bar comes over the picture with the mouse at the top edge: in
    // full screen, and in a window whose top bar is hidden
    readonly property bool floating: full || barOver
    // A window whose top bar is hidden: the top bar itself comes over the
    // picture
    readonly property bool barOver: !full && machine !== null && !topBarWanted
    // The keyboard is on the top bar or the strip, by the bar's key
    property bool barKeys: false
    property bool barShowing: false
    // Their room under the picture as a plain window, which is all the hug
    // sizes: hidden for full screen, they don't size the window to its
    // bare picture on the way
    readonly property real barsHeight: (topBarWanted ? bar.implicitHeight : 0) + (stripWanted ? foot.implicitHeight : 0)
    // Whether it has its first size: hugging the machine's first picture,
    // or one the user gives it
    readonly property bool sized: screen !== null && (screen.resizable || (screen.wantedSize.width > 0 && screen.wantedSize.height > 0))
    // Not full screen, maximised, minimised or hidden; the app keeps its
    // place then
    readonly property bool plain: hug.plain
    // The composite colours are tuned on the moving picture, so that dialog
    // leaves the machine running; the emulator's messages hold it as any
    // dialog does
    readonly property bool dialogOpen: closeDialog.opened || confirm.opened || exactSize.opened || messageDialog.opened
    // The device strip in sight: the full-screen bar's in full screen
    readonly property DeviceStrip strip: full ? fullBar.strip : foot.strip
    readonly property bool menuOpen: moreMenu.opened || powerMenu.opened || sendKeysMenu.opened || screensMenu.opened
                                     || fullBar.strip.popupOpen

    // What each of the app's commands does, by its name
    readonly property var commands: ({
        send_ctrl_alt_del: () => machine.keyboard.send("ctrl_alt_del"),
        send_ctrl_alt_esc: () => machine.keyboard.send("ctrl_alt_esc"),
        paste_as_typing: () => machine.keyboard.typeClipboard(),
        fullscreen: () => {
            const other = activeOther()
            if (other)
                other.toggleFullScreen()
            else
                machine.fullScreen = !machine.fullScreen
        },
        toggle_ui_fullscreen: () => (activeOther() || root).showBarKeys(),
        screenshot: () => machine.files.screenshot(false, false),
        raw_screenshot: () => machine.files.screenshot(true, false),
        copy_screenshot: () => machine.files.screenshot(false, true),
        copy_raw_screenshot: () => machine.files.screenshot(true, true),
        fast_forward: () => machine.setFastForward(!machine.fastForward),
        release_mouse: () => machine.mouse.release(),
        hard_reset: () => askRestart(),
        pause: () => machine.setPaused(!machine.paused),
        mute: () => machine.muted = !machine.muted,
        force_interpretation: () => machine.tools.slowCpu = !machine.tools.slowCpu,
        nmi: () => machine.tools.sendNmi(),
        exit: () => askToClose(),
        // From the library, which already chose to shut it down
        shut_down: () => askShutDown(),
        // The library's Turn off now, which asks as the window's own does
        turn_off: () => askTurnOff()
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
        switch (machine.closing.step()) {
        case CloseFlow.Refused:
            area.notify(qsTr("Press %1 to free the mouse, then close the window."), keys("release_mouse"), "mouse")
            break
        case CloseFlow.Asks:
            closeDialog.open()
            break
        case CloseFlow.Confirms:
            askShutDown()
            break
        default:
            machine.closing.close(machine.closing.action, false)
        }
    }

    function askShutDown() {
        if (!machine.closing.confirmShutDown) {
            machine.closing.close(CloseFlow.ShutDown, false)
            return
        }
        confirm.ask(qsTr("Shut %1 down?").arg(machine.name),
                    qsTr("Closing the window shuts the machine down, like its power button. Work that isn't saved inside it is lost."),
                    qsTr("Shut down"), false, () => machine.closing.close(CloseFlow.ShutDown, false))
    }

    function askRestart() {
        if (!machine.closing.confirmRestart) {
            machine.restart()
            return
        }
        confirm.ask(qsTr("Restart %1?").arg(machine.name),
                    qsTr("This presses its reset button. Work that isn't saved inside the machine is lost."),
                    qsTr("Restart"), true, stopAsking => {
                        if (stopAsking)
                            machine.closing.confirmRestart = false
                        machine.restart()
                    })
    }

    function askTurnOff() {
        if (!machine.closing.confirmTurnOff) {
            machine.turnOff()
            return
        }
        confirm.ask(qsTr("Turn %1 off now?").arg(machine.name),
                    qsTr("Like pulling the plug. Work that isn't saved inside the machine is lost."),
                    qsTr("Turn off now"), true, stopAsking => {
                        if (stopAsking)
                            machine.closing.confirmTurnOff = false
                        machine.turnOff()
                    })
    }

    // The window of another screen that has the keyboard, if any: the keys
    // of full screen and of its bar act on that window
    function activeOther() {
        for (let i = 0; i < others.count; i++) {
            const other = others.objectAt(i)
            if (other && other.active)
                return other
        }
        return null
    }

    // The keyboard on the bar: the full-screen bar's in full screen, else
    // the top bar's first control, the bar coming over the picture where
    // it is hidden
    function showBarKeys() {
        if (full) {
            fullBar.keyboard = true
            fullBar.forceActiveFocus()
            return
        }
        // Shown first, to take the focus; then the guest leaves Tab's way
        barShowing = true
        bar.nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)
        barKeys = true
        barShowing = false
    }

    function giveKeysBack() {
        fullBar.keyboard = false
        barKeys = false
        area.guest.forceActiveFocus()
    }

    // Whether an item is in the top bar or the strip under the picture
    function inBars(item) {
        for (let each = item; each; each = each.parent) {
            if (each === bar || each === foot)
                return true
        }
        return false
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
    // Its size until it hugs a picture or is sized, about 800 × 600 under
    // its bars: not a binding on them, which would size it again each time
    // they show or hide
    width: 800
    height: 680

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
        screen.fullScreen = root.visibility === Window.FullScreen
        if (machine.fullScreen !== (root.visibility === Window.FullScreen) && root.visibility !== Window.Minimized && root.visibility !== Window.Hidden)
            machine.fullScreen = root.visibility === Window.FullScreen
    }
    // The keys left the bars, such as for a menu or a click on the picture
    onActiveFocusItemChanged: {
        if (barKeys && !inBars(activeFocusItem))
            barKeys = false
    }
    onDialogOpenChanged: {
        if (machine)
            machine.setDialogOpen(dialogOpen)
    }

    GuestKeys {
        window: root
        onHome: root.giveKeysBack()
    }

    WindowHug {
        id: hug

        window: root
        screen: root.screen
        barsHeight: root.barsHeight
        sideWidth: effectsPanel.visible ? effectsPanel.width : 0
        smallest: Qt.size(bar.minimumWidth, 200)
    }

    // The system's own ways to full screen, such as macOS's green button,
    // work while the window fits its guest: it lets go of its size as the
    // system begins, before the window grows
    FrameFullScreen {
        id: systemFullScreen

        window: root
        onEntering: hug.fullScreen = true
    }

    Connections {
        target: root.machine

        function onCommandTriggered(name) {
            root.run(name)
        }

        function onNotice(text, keys, iconName) {
            area.notify(text, keys, iconName)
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

        function onWindowShowRequested() {
            back.bringBack()
        }

        // The Library's Insert an image…: the image given goes in, or the
        // drive's own chooser asks for one
        function onImageAsked(drive, image) {
            const row = root.machine.devices ? root.machine.devices.find(drive) : -1
            if (row < 0)
                return
            if (image !== "")
                root.machine.devices.insert(row, image)
            else
                foot.strip.insertImage(row)
        }

        function onScreenEffectsRequested() {
            effectsPanel.visible = true
            effectsPanel.forceActiveFocus()
        }
    }

    BringBack {
        id: back
        window: root
    }

    // A device's "Change hardware…" opens Hardware at its part; here,
    // as the window has one strip below and another in full screen
    Connections {
        target: root.machine ? root.machine.devices : null

        function onHardwareWanted(section) {
            root.machine.openHardware(section)
        }
    }

    Connections {
        target: root.machine ? root.machine.files : null

        function onPictureChosen(file) {
            area.notify(file !== "" ? qsTr("This screenshot is now its picture") : qsTr("This screen is now its picture"), "", "check",
                        qsTr("Undo"), () => root.machine.files.undoPicture())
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
    }

    Connections {
        target: root.machine ? root.machine.closing : null

        function onWindowCloseRequested() {
            root.leaving = true
            root.close()
        }

        function onWindowHideRequested() {
            root.hide()
        }
    }

    // The camera shows a tick for a moment after a screenshot
    Timer {
        id: cameraTick

        interval: 1500
    }

    // Images dropped anywhere go in the drive the strip picks, one whose
    // own image they are first; the strip takes those dropped on a drive
    // itself
    DropArea {
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: drop => {
            if (foot.strip.dropFiles(drop.urls))
                drop.accept()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // The top bar's room, while it is shown; hidden, it comes over the
        // picture
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: root.barsShown && root.topBarWanted ? bar.implicitHeight : 0
        }

        // Anchored, not a row layout: Qt 6.4's left the panel out when the
        // window grew for it
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

        ScreenArea {
            id: area

            anchors.left: parent.left
            anchors.right: effectsPanel.visible ? effectsPanel.left : parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            focus: true
            machine: root.machine
            screen: root.screen
            productName: root.productName
            coveredTop: root.full ? fullBar.y + fullBar.height : root.barOver && bar.visible ? bar.height : 0
            // Tab goes from the top bar on into the strip
            guestOnTab: !root.barKeys

            // Paused by hand, Space resumes; the machine takes no keys then
            Keys.onSpacePressed: event => {
                if (root.machine.pausedBy === Machine.ByUser)
                    root.machine.setPaused(false)
                else
                    event.accepted = false
            }
        }

        ScreenEffectsPanel {
            id: effectsPanel

            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: implicitWidth
            visible: false
            effects: root.machine ? root.machine.effects : null
            onCloseRequested: {
                visible = false
                area.guest.forceActiveFocus()
            }
        }
        }

        MachineFootBar {
            id: foot

            Layout.fillWidth: true
            visible: root.barsShown && root.stripWanted
            machine: root.machine
            onScreensRequested: button => root.popupUnder(screensMenu, button)
            Keys.onEscapePressed: root.giveKeysBack()
        }
    }

    // At the window's top, in its place or over the picture
    MachineBar {
        id: bar

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        visible: root.barsShown && (root.topBarWanted || root.barKeys || root.barShowing || reveal.shown || (root.barOver && root.menuOpen))
        machine: root.machine
        screenshotTaken: cameraTick.running
        keysHere: root.barKeys
        onSendKeysRequested: button => root.popupUnder(sendKeysMenu, button)
        onPowerRequested: button => root.popupUnder(powerMenu, button)
        onMoreRequested: button => root.popupUnder(moreMenu, button)
        onTurnOffRequested: root.askTurnOff()
        Keys.onEscapePressed: root.giveKeysBack()
    }

    // Full screen, or the top bar hidden: the bar comes with the mouse at
    // the top edge
    TopEdgeReveal {
        id: reveal

        window: root
        active: root.floating
        reach: root.full ? fullBar.y + fullBar.height + 10 : bar.height + 10
    }

    FullScreenBar {
        id: fullBar

        property bool keyboard: false

        anchors.horizontalCenter: parent.horizontalCenter
        // Under the bars the system drops over the top, as macOS does
        y: (root.full ? systemFullScreen.coveredTop : 0) + 10
        visible: root.full && (keyboard || reveal.shown || root.menuOpen)
        machine: root.machine
        screenshotTaken: cameraTick.running
        onSendKeysRequested: button => root.popupUnder(sendKeysMenu, button)
        onPowerRequested: button => root.popupUnder(powerMenu, button)
        onMoreRequested: button => root.popupUnder(moreMenu, button)
        onTurnOffRequested: root.askTurnOff()
        onDone: root.giveKeysBack()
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
        y: root.full ? fullBar.y + fullBar.height + 8 : bar.visible ? bar.height + 10 : 10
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
        // Under the More button the menu hung from
        onDevicesRequested: foot.strip.openList(moreMenu.parent)
        onExactSizeRequested: exactSize.open()
        onCompositeRequested: composite.open()
        onLogRequested: {
            log.visible = true
            log.forceActiveFocus()
        }
        onOptionsRequested: (title, fields, apply) => options.ask(title, fields, apply)
    }

    // On macOS the menus are in the system's menu bar too, as in every Mac
    // app; the window keeps its bars
    Loader {
        id: menuBar

        active: Qt.platform.os === "osx"

        sourceComponent: MacMenuBar {
            machine: root.machine
            productName: root.productName
            window: root
            onCommanded: name => root.run(name)
            onDevicePicked: (row, entry, args) => root.strip.trigger(row, entry, args)
            onMixerRequested: root.strip.openSound()
            onExactSizeRequested: exactSize.open()
            onCompositeRequested: composite.open()
            onLogRequested: {
                log.visible = true
                log.forceActiveFocus()
            }
            onOptionsRequested: (title, fields, apply) => options.ask(title, fields, apply)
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
            // window back, or to the front from behind another, to be
            // answered
            if (!root.visible)
                root.show()
            root.raise()
            root.requestActivate()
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

    OptionsDialog {
        id: options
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
            host: root
            hostShown: root.visible && root.visibility !== Window.Minimized
            hostSized: root.sized

            Connections {
                target: other.modelData

                function onBesideRequested() {
                    other.placeBesideHost()
                }
            }
        }
    }
}
