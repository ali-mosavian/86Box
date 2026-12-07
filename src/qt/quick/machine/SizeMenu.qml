// Other sizes, the rarely used ones a screen's Size row leaves out: half,
// one and a half, 3x and 4x, the large ones in their own submenu, and an
// exact size. Drawn from SizeEntries.
import QtQuick
import Beigebox.Ui

EntryMenu {
    id: root

    property MachineScreen screen

    signal exactSizeRequested

    readonly property SizeEntries sizes: SizeEntries {
        screen: root.screen
        // SizeRow has 1x and 2x
        steps: [0, 2, 4, 5]
        onExactSizeRequested: root.exactSizeRequested()
    }

    title: qsTr("Other sizes")
    entries: sizes.entries
}
