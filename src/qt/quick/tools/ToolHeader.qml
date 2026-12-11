// The bar along the top of a developer tool's window, its title bar where
// the frame is merged (TitleBar): the tool's icon and name, the machine it
// looks at, then what the tool puts there, in a row. The memory viewer and
// the slot list have one.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

TitleBar {
    id: root

    property string iconName
    property string title
    property string machineName

    ownHeight: 38
    spacing: 4

    Icon {
        name: root.iconName
        color: Theme.fg2
    }

    Label {
        Layout.leftMargin: 4
        text: root.title
        font.weight: Theme.weightSemiBold
        Accessible.role: Accessible.Heading
    }

    Label {
        Layout.leftMargin: 6
        text: root.machineName
        font.pixelSize: Theme.smallSize
        color: Theme.fg3
    }
}
