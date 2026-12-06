// What a row for a machine or a setup shows: a picture of its screen, its name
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
    // The color of the parts line; a selected row lifts it to fg2
    property color dim: Theme.fg3
    // Items after the name, at the end of its line
    default property alias trailing: trailingItems.data

    spacing: 12

    ScreenPicture {
        Layout.preferredWidth: root.pictureSize.width
        Layout.preferredHeight: root.pictureSize.height
        source: root.picture
        radius: Theme.radiusSmall
        edgeColor: Theme.screenEdge
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2

        RowLayout {
            id: nameLine

            Layout.fillWidth: true
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: root.name
                font.pixelSize: root.nameSize
                font.weight: Theme.weightSemiBold
                lineHeight: 20
                lineHeightMode: Text.FixedHeight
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
