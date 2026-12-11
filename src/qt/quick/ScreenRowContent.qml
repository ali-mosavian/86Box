// What a row for a machine or a setup shows: a picture of its screen, or its
// icon while it has none, its name
// with whatever comes after it, such as its state, and its main parts in one
// line. PictureRow, SetupCard and the palette's machine rows lay out their
// content with it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

RowLayout {
    id: root

    property url picture
    property size pictureSize: Qt.size(64, 48)
    property string name: ""
    property int nameSize: Theme.largeSize
    property string spec: ""
    // A favourite's name has a star after it
    property bool favourite: false
    // The color of the parts line; a selected row lifts it to fg2
    property color dim: Theme.fg3
    // Items after the name, at the end of its line
    default property alias trailing: trailingItems.data

    spacing: 12

    PictureTile {
        Layout.preferredWidth: root.pictureSize.width
        Layout.preferredHeight: root.pictureSize.height
        source: root.picture
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2

        RowLayout {
            id: nameLine

            Layout.fillWidth: true
            spacing: 8

            // The name as wide as it is, giving way when short of room,
            // with the star right after it; whole pixels, as layouts round
            // a fraction down and cut the name short
            Label {
                Layout.fillWidth: true
                Layout.maximumWidth: Math.ceil(implicitWidth)
                text: root.name
                font.pixelSize: root.nameSize
                font.weight: Theme.weightSemiBold
                lineHeight: 20
                lineHeightMode: Text.FixedHeight
            }

            FavouriteMark {
                visible: root.favourite
            }

            Item {
                Layout.fillWidth: true
            }

            Row {
                id: trailingItems

                visible: children.length > 0
                spacing: 8
            }
        }

        Label {
            Layout.fillWidth: true
            mono: true
            text: root.spec
            font.pixelSize: Theme.smallSize
            lineHeight: Theme.smallLineHeight
            lineHeightMode: Text.FixedHeight
            color: root.dim
        }
    }
}
