// Asks once before an action that loses work, such as Restart, with a
// "Don't ask again" tick when asking can be turned off. open() it with the
// title, the words and the action's name; confirmed() says whether to stop
// asking.
import QtQuick
import Beigebox.Ui

Dialog {
    id: root

    property string action: ""
    // Whether asking can be turned off here
    property bool canStopAsking: true

    signal confirmed(bool stopAsking)

    function accept() {
        close()
        confirmed(canStopAsking && stopAsking.checked)
    }

    width: 420
    onAboutToShow: {
        stopAsking.checked = false
        primary.forceActiveFocus()
    }

    footerStart: CheckBox {
        id: stopAsking

        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
        visible: root.canStopAsking
        text: qsTr("Don't ask again")
    }

    buttons: [
        Button {
            kind: "quiet"
            text: qsTr("Cancel")
            onClicked: root.close()
        },
        Button {
            id: primary

            kind: "primary"
            text: root.action
            focusPolicy: Qt.StrongFocus
            Keys.onReturnPressed: root.accept()
            Keys.onEnterPressed: root.accept()
            onClicked: root.accept()
        }
    ]
}
