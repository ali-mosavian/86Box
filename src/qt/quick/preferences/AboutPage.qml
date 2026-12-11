// A page of About under its own title, with the way back to About: the
// licences, or the people behind the app. What it holds goes in a column as
// wide as contentWidth. AboutCard shows its pages with it.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    property string title: ""
    default property alias content: column.data
    readonly property real contentWidth: column.width

    signal backRequested

    implicitWidth: 400
    implicitHeight: layout.implicitHeight

    Keys.onEscapePressed: event => {
        if (visible) {
            root.backRequested()
            event.accepted = true
        } else {
            event.accepted = false
        }
    }

    ColumnLayout {
        id: layout

        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 16
            Layout.leftMargin: 12
            Layout.rightMargin: 24
            spacing: 8

            Button {
                kind: "quiet"
                size: "small"
                iconName: "back"
                text: qsTr("About")
                onClicked: root.backRequested()
            }

            Label {
                Layout.fillWidth: true
                text: root.title
                font.pixelSize: Theme.titleSize
                font.weight: Theme.weightSemiBold
                Accessible.role: Accessible.Heading
            }
        }

        Column {
            id: column

            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.bottomMargin: 24
            spacing: 10
        }
    }
}
