// An exact size for a screen's picture, in pixels, and whether the window
// is locked to it. From Other sizes › An exact size….
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Dialog {
    id: root

    property MachineScreen screen

    // The sides as the fields read them, or 0 when they don't read as one
    readonly property int chosenWidth: side(widthField.text)
    readonly property int chosenHeight: side(heightField.text)
    readonly property bool valid: chosenWidth > 0 && chosenHeight > 0

    function side(text) {
        const value = Number(text)
        return Number.isInteger(value) && value >= 16 && value <= 8192 ? value : 0
    }

    function use() {
        if (!valid)
            return
        close()
        screen.setExactSize(chosenWidth, chosenHeight, lock.checked)
    }

    width: 320
    title: qsTr("An exact size")
    text: qsTr("The picture is drawn at exactly this size.")
    onAboutToShow: {
        const size = screen && screen.exactSize.width > 0 ? screen.exactSize : (screen ? screen.size : Qt.size(640, 480))
        widthField.text = size.width
        heightField.text = size.height
        lock.checked = screen !== null && screen.sizing === MachineScreen.Exact && !screen.resizable
        widthField.forceActiveFocus()
        widthField.selectAll()
    }

    GridLayout {
        columns: 2
        columnSpacing: 12
        rowSpacing: 8

        Label {
            text: qsTr("Width")
        }

        TextField {
            id: widthField

            Layout.preferredWidth: 96
            unit: qsTr("px")
            inputMethodHints: Qt.ImhDigitsOnly
            validator: IntValidator {
                bottom: 1
                top: 8192
            }
            Accessible.name: qsTr("Width in pixels")
            onAccepted: root.use()
        }

        Label {
            text: qsTr("Height")
        }

        TextField {
            id: heightField

            Layout.preferredWidth: 96
            unit: qsTr("px")
            inputMethodHints: Qt.ImhDigitsOnly
            validator: IntValidator {
                bottom: 1
                top: 8192
            }
            Accessible.name: qsTr("Height in pixels")
            onAccepted: root.use()
        }
    }

    CheckBox {
        id: lock

        text: qsTr("Lock the window to this size")
    }

    buttons: [
        Button {
            kind: "quiet"
            text: qsTr("Cancel")
            onClicked: root.close()
        },
        Button {
            kind: "primary"
            text: qsTr("Use this size")
            enabled: root.valid
            onClicked: root.use()
        }
    ]
}
