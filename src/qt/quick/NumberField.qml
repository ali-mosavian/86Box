// A whole number, typed or stepped, such as a frame rate or a width, with its
// unit after it. Up and Down step it, Page Up and Page Down by ten steps. A
// typed number counts on Enter or when the field loses the focus, kept to
// from and to; Esc puts back the number it holds. valueModified says of a
// new number, and the owner gives it back as value, so value can stay bound
// to a model. Preferences shows it after a choice; Gallery shows it too.
import QtQuick
import Beigebox.Ui

TextField {
    id: control

    property int value: 0
    property int from: 0
    property int to: 99999
    property int stepSize: 1
    // Such as "fps" or "px"
    property string unit: ""

    // The user typed or stepped to a new number, within from and to
    signal valueModified(int value)

    // Takes a number as the user's, kept to the range, and shows the number
    // held after the owner had its say
    function modify(number) {
        const kept = Math.max(from, Math.min(to, number))
        if (kept !== value)
            valueModified(kept)
        text = String(value)
    }

    // Steps from the number typed, or the one held when none is
    function step(steps) {
        const typed = parseInt(text, 10)
        modify((isNaN(typed) ? value : typed) + steps * stepSize)
    }

    function commit() {
        const typed = parseInt(text, 10)
        if (isNaN(typed))
            text = String(value)
        else
            modify(typed)
    }

    implicitWidth: 96
    suffix: unit
    inputMethodHints: from < 0 ? Qt.ImhFormattedNumbersOnly : Qt.ImhDigitsOnly
    validator: RegularExpressionValidator {
        regularExpression: control.from < 0 ? /-?[0-9]{0,9}/ : /[0-9]{0,9}/
    }

    Accessible.role: Accessible.SpinBox

    Component.onCompleted: text = String(value)
    onValueChanged: text = String(value)
    onActiveFocusChanged: if (activeFocus) selectAll()
    onEditingFinished: commit()

    Keys.onUpPressed: step(1)
    Keys.onDownPressed: step(-1)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown) {
            step(event.key === Qt.Key_PageUp ? 10 : -10)
            event.accepted = true
        }
    }
    // Esc is the dialog's when there is nothing to put back
    Keys.onEscapePressed: event => {
        event.accepted = text !== String(value)
        text = String(value)
    }
}
