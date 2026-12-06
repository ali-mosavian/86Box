// The emulator's own words in a well, in the mono type, such as an error's
// details, with a small Copy button beside them. MessageCard shows them with
// it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    property alias text: label.text

    signal copyRequested

    implicitWidth: row.implicitWidth + 16
    implicitHeight: row.implicitHeight + 12
    radius: Theme.radiusControl
    color: Theme.well

    RowLayout {
        id: row

        x: 10
        y: 6
        width: root.width - 16
        spacing: 8

        Label {
            id: label

            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 4
            Layout.bottomMargin: 4
            mono: true
            font.pixelSize: Theme.smallSize
            lineHeightMode: Text.FixedHeight
            lineHeight: 17
            wrapMode: Text.WrapAnywhere
            elide: Text.ElideNone
            textFormat: Text.PlainText
        }

        Button {
            Layout.alignment: Qt.AlignTop
            size: "small"
            kind: "quiet"
            iconName: "copy"
            text: qsTr("Copy")
            Accessible.name: qsTr("Copy the details")
            onClicked: root.copyRequested()
        }
    }
}
