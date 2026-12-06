// A question the user answers before going on, over a dimmed window: a title,
// a line on what happens, optional content and the buttons. Content taller
// than the window leaves scrolls between the title and the buttons, with a bar
// at its edge that says so. RenameDialog, the window's remove question and the
// Hardware page's forms build on it.
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

Popover {
    id: root

    property string title: ""
    property string text: ""
    default property alias content: body.data
    // What stays in view over and under the content while it scrolls, such
    // as a search, or what is wrong with what was typed
    property alias above: aboveColumn.data
    property alias below: belowColumn.data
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
    // Never taller than the window, less a margin: the content gives way
    height: parent ? Math.min(implicitHeight, parent.height - 48) : implicitHeight
    padding: 20
    modal: true
    closePolicy: T.Popup.CloseOnEscape

    // The parts stay in the layout when what they hold is hidden, so it
    // can show again: an empty one takes no room, nor the gap before it
    contentItem: ColumnLayout {
        spacing: 0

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
            id: aboveColumn

            Layout.fillWidth: true
            Layout.topMargin: implicitHeight > 0 ? 14 : 0
            spacing: 6
        }

        // The content, and its bar in the padding at the right
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: body.implicitHeight
            Layout.topMargin: body.implicitHeight > 0 ? 14 : 0

            Flickable {
                id: scroller

                anchors.fill: parent
                contentHeight: body.implicitHeight
                interactive: contentHeight > height
                clip: interactive
                boundsBehavior: Flickable.StopAtBounds

                T.ScrollIndicator.vertical: ScrollIndicator {
                    parent: scroller.parent
                    anchors.top: scroller.top
                    anchors.bottom: scroller.bottom
                    anchors.left: scroller.right
                    anchors.leftMargin: 4
                }

                ColumnLayout {
                    id: body

                    width: scroller.width
                    spacing: 6
                }
            }
        }

        ColumnLayout {
            id: belowColumn

            Layout.fillWidth: true
            Layout.topMargin: implicitHeight > 0 ? 14 : 0
            spacing: 6
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            Layout.leftMargin: -root.leftPadding
            Layout.rightMargin: -root.rightPadding
            Layout.topMargin: 14
            visible: root.footerLine
            color: Theme.line
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: root.footerLine ? 14 : 20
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
