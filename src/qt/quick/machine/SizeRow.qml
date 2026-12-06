// The Size row of a screen's menu: 1x, 2x, or fitting the window. The rarer
// sizes are in Other sizes.
import QtQuick
import Beigebox.Ui

MenuControl {
    id: root

    property MachineScreen screen

    // 1x is scale step 1, 2x is step 3
    readonly property var steps: [1, 3]
    readonly property int shown: !screen ? -1
        : screen.sizing === MachineScreen.FitWindow ? steps.length
        : screen.sizing === MachineScreen.Scaled ? steps.indexOf(screen.scale) : -1

    text: qsTr("Size")

    Segmented {
        id: choice

        model: ["1×", "2×", qsTr("Fit")]
        currentIndex: root.shown
        Accessible.name: root.text
        onActivated: index => {
            if (index < root.steps.length)
                root.screen.setScale(root.steps[index])
            else
                root.screen.fitWindow()
            currentIndex = Qt.binding(() => root.shown)
        }
    }
}
