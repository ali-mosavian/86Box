// A question the user answers before going on, over a dimmed window: a
// title, a line on what happens, optional content and the buttons.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

T.Popup {
    id: root

    property string title: ""
    property string text: ""
    default property alias content: body.data
    // Buttons, the main one last
    property alias buttons: buttonRow.data

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    width: 520
    padding: 20
    modal: true
    focus: true
    closePolicy: T.Popup.CloseOnEscape

    T.Overlay.modal: Rectangle {
        color: Theme.scrim
    }

    enter: PopupFade {}
    exit: PopupFade {
        opening: false
    }

    background: PopoverFrame {}

    contentItem: ColumnLayout {
        spacing: 14

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4

            Label {
                Layout.fillWidth: true
                text: root.title
                font.pixelSize: Theme.titleSize
                font.weight: Theme.weightSemiBold
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Label {
                Layout.fillWidth: true
                visible: root.text !== ""
                text: root.text
                color: Theme.fg2
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        ColumnLayout {
            id: body

            Layout.fillWidth: true
            visible: children.length > 0
            spacing: 6
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            spacing: 8

            Item {
                Layout.fillWidth: true
            }

            Row {
                id: buttonRow

                spacing: 8
            }
        }
    }
}
