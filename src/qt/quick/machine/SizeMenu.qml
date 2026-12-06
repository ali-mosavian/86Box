// Other sizes, the rarely used ones a screen's Size row leaves out: half,
// one and a half, 3x and 4x, the large ones in their own submenu, and an
// exact size.
pragma ComponentBehavior: Bound

import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property MachineScreen screen

    signal exactSizeRequested

    // The scales by their step in the emulator's settings
    readonly property var scales: ["0.5×", "1×", "1.5×", "2×", "3×", "4×", "5×", "6×", "7×", "8×"]
    // The steps listed here; SizeRow has 1x and 2x
    readonly property var others: [0, 2, 4, 5]
    readonly property var large: [6, 7, 8, 9]
    readonly property int current: screen && screen.sizing === MachineScreen.Scaled ? screen.scale : -1

    function sizeText(size) {
        return qsTr("%1 × %2").arg(size.width).arg(size.height)
    }

    title: qsTr("Other sizes")

    Instantiator {
        model: root.others

        delegate: MenuItem {
            required property int modelData

            checkable: true
            radio: true
            ticked: root.current === modelData
            text: root.scales[modelData]
            onTriggered: root.screen.setScale(modelData)
        }

        onObjectAdded: (index, object) => root.insertItem(index, object)
        onObjectRemoved: (index, object) => root.removeItem(object)
    }

    Menu {
        id: largeMenu

        title: qsTr("%1 to %2").arg(root.scales[root.large[0]]).arg(root.scales[root.large[root.large.length - 1]])

        Instantiator {
            model: root.large

            delegate: MenuItem {
                required property int modelData

                checkable: true
                radio: true
                ticked: root.current === modelData
                text: root.scales[modelData]
                onTriggered: root.screen.setScale(modelData)
            }

            onObjectAdded: (index, object) => largeMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => largeMenu.removeItem(object)
        }
    }

    MenuSeparator {}

    MenuItem {
        reserveIcon: true
        text: qsTr("An exact size…")
        detail: root.screen && root.screen.exactSize.width > 0 ? root.sizeText(root.screen.exactSize) : ""
        onTriggered: root.exactSizeRequested()
    }
}
