// A question the user answers before going on, over a dimmed window: a title,
// a line on what happens, optional content and the buttons. RenameDialog, the
// window's remove question and the Hardware page's forms build on it.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

Popover {
    id: root

    property string title: ""
    property string text: ""
    default property alias content: body.data
    // Buttons, the main one last
    property alias buttons: buttonRow.data
    // What goes at the footer's start, such as a "Don't ask again" tick
    // or Defaults
    property alias footerStart: startRow.data
    // A line over the foot, for long dialogs
    property bool footerLine: false

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    width: 520
    padding: 20
    modal: true
    closePolicy: T.Popup.CloseOnEscape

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

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            Layout.leftMargin: -root.leftPadding
            Layout.rightMargin: -root.rightPadding
            visible: root.footerLine
            color: Theme.line
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: root.footerLine ? 0 : 6
            spacing: 8

            Row {
                id: startRow

                spacing: 8
            }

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
