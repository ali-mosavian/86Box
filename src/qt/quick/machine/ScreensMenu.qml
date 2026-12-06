// The machine's screens, from the strip's Screens button or Screen › Screens:
// a tick shows or hides each other screen's window, and each can come to
// the front or move beside this window. The first screen is always in this
// one.
pragma ComponentBehavior: Bound

import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property Machine machine

    readonly property var screens: machine ? machine.screens : []
    readonly property var others: screens.slice(1)

    function screenText(screen) {
        return screen.card !== "" ? qsTr("Screen %1 · %2").arg(screen.index + 1).arg(screen.card)
                                  : qsTr("Screen %1").arg(screen.index + 1)
    }

    Instantiator {
        model: root.screens

        delegate: MenuItem {
            required property MachineScreen modelData

            checkable: true
            ticked: modelData.shown
            enabled: modelData.index > 0
            text: root.screenText(modelData)
            detail: modelData.index === 0 ? qsTr("this window") : qsTr("its own window")
            onTriggered: modelData.shown = !ticked
        }

        onObjectAdded: (index, object) => root.insertItem(index, object)
        onObjectRemoved: (index, object) => root.removeItem(object)
    }

    MenuSeparator {}

    // Each other screen's two actions, after the line
    Instantiator {
        model: root.others

        delegate: QtObject {
            id: actions

            required property MachineScreen modelData

            readonly property MenuItem bring: MenuItem {
                iconName: "windows"
                text: qsTr("Bring screen %1 to the front").arg(actions.modelData.index + 1)
                onTriggered: {
                    actions.modelData.shown = true
                    actions.modelData.raiseRequested()
                }
            }

            readonly property MenuItem beside: MenuItem {
                iconName: "monitor"
                text: root.others.length > 1 ? qsTr("Put screen %1 beside this window").arg(actions.modelData.index + 1)
                                             : qsTr("Put it beside this window")
                onTriggered: {
                    actions.modelData.shown = true
                    actions.modelData.besideRequested()
                }
            }
        }

        onObjectAdded: (index, object) => {
            root.addItem(object.bring)
            root.addItem(object.beside)
        }
        onObjectRemoved: (index, object) => {
            root.removeItem(object.bring)
            root.removeItem(object.beside)
        }
    }
}
