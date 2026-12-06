// A one-line text field, with an optional icon in front (such as "search") and
// at the end a key hint (such as "Ctrl F"), a unit (such as "h" for hex) or a
// button that empties it.
// Dialogs and Pick take text with it.
import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui

T.TextField {
    id: control

    property string iconName: ""
    property string hint: ""
    property bool clearable: false
    // A dim unit after the text, such as "h" for a hex number
    property string suffix: ""

    readonly property bool showClear: clearable && text !== ""

    implicitWidth: 240
    implicitHeight: Theme.controlHeight
    leftPadding: iconName !== "" ? 10 + Theme.iconSize + 8 : 10
    rightPadding: trailing.visible ? 10 + trailing.width + 8 : 10
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    hoverEnabled: true
    opacity: enabled ? 1 : Theme.disabledOpacity

    font.family: Theme.sans
    font.pixelSize: Theme.textSize
    color: Theme.fg
    placeholderTextColor: Theme.fg3
    selectionColor: Theme.sel
    selectedTextColor: Theme.fg

    Accessible.name: placeholderText

    background: Rectangle {
        radius: Theme.radius
        color: Theme.surface
        border.width: 1
        border.color: control.activeFocus ? Theme.accent : Theme.line2

        Icon {
            x: 10
            anchors.verticalCenter: parent.verticalCenter
            visible: control.iconName !== ""
            name: control.iconName
            color: Theme.fg3
        }

        Label {
            x: control.leftPadding
            width: parent.width - control.leftPadding - control.rightPadding
            anchors.verticalCenter: parent.verticalCenter
            visible: control.text === "" && control.preeditText === ""
            text: control.placeholderText
            font.pixelSize: control.font.pixelSize
            color: control.placeholderTextColor
        }
    }

    Item {
        id: trailing

        x: control.width - width - 10
        z: 1
        width: control.showClear ? Theme.iconSize : control.suffix !== "" ? suffixLabel.implicitWidth : hintKey.implicitWidth
        height: parent.height
        visible: control.showClear || control.hint !== "" || control.suffix !== ""

        KeyHint {
            id: hintKey

            anchors.verticalCenter: parent.verticalCenter
            visible: !control.showClear && control.suffix === ""
            text: control.hint
        }

        Label {
            id: suffixLabel

            anchors.verticalCenter: parent.verticalCenter
            visible: !control.showClear && control.suffix !== ""
            text: control.suffix
            font: control.font
            color: Theme.fg3
        }

        T.AbstractButton {
            id: clearButton

            anchors.centerIn: parent
            width: Theme.iconSize + 8
            height: Theme.iconSize + 8
            visible: control.showClear
            focusPolicy: Qt.NoFocus
            hoverEnabled: true

            Accessible.name: qsTr("Clear")

            contentItem: Item {
                Icon {
                    anchors.centerIn: parent
                    name: "x"
                    color: clearButton.hovered ? Theme.fg : Theme.fg3
                }
            }

            onClicked: {
                control.clear()
                control.forceActiveFocus()
            }
        }
    }
}
