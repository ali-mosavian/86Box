// A row in a Menu that holds a control after its label, such as a Segmented
// choice or a Slider. Put the control in it; it sits at the row's end.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Item {
    id: root

    property string text: ""
    property string iconName: ""
    default property alias control: end.data

    implicitWidth: row.implicitWidth + 20
    implicitHeight: 40

    RowLayout {
        id: row

        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        spacing: 10

        Icon {
            Layout.preferredWidth: Theme.iconSize
            Layout.preferredHeight: Theme.iconSize
            visible: root.iconName !== ""
            name: root.iconName
            color: Theme.fg3
        }

        Label {
            Layout.fillWidth: true
            text: root.text
        }

        Item {
            id: end

            implicitWidth: childrenRect.width
            implicitHeight: childrenRect.height
            Layout.preferredWidth: implicitWidth
            Layout.preferredHeight: implicitHeight
        }
    }
}
