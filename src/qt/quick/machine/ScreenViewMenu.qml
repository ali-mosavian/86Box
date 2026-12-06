// Size, pixels and shape for one of the machine's other screens, from the
// More button of its own window, with its rarely used sizes.
import QtQuick
import Beigebox.Ui

Menu {
    id: root

    property MachineScreen screen

    signal exactSizeRequested

    SizeRow {
        screen: root.screen
    }

    PixelsRow {
        screen: root.screen
    }

    KeepShapeItem {
        screen: root.screen
    }

    ShapeRow {
        screen: root.screen
    }

    MenuSeparator {}

    SizeMenu {
        screen: root.screen
        onExactSizeRequested: root.exactSizeRequested()
    }
}
