// The bar at the foot of the library: the keys for the common actions, and at
// its end anything that needs the user's attention. LibraryWindow holds it.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    // { key, text } for each action
    property var hints: []
    default property alias trailing: end.data

    implicitHeight: 31
    color: Theme.panel

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }

    RowLayout {
        anchors.fill: parent
        anchors.topMargin: 1
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 16

        KeyHints {
            hints: root.hints
        }

        Item {
            Layout.fillWidth: true
        }

        Row {
            id: end

            spacing: 8
        }
    }
}
