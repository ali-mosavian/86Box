// Letters typed while the Library's list or table has the keys: they pick
// the first machine whose name starts with them, or else has them in it, and
// show at the foot of the view, with the name found, until typing pauses;
// then typing starts afresh. Nothing starts and no field opens: Enter still
// starts the machine. MachineList and MachineTable pass it their keys.
import QtQuick
import Beigebox.Ui

Row {
    id: root

    // The machines the view shows, in its order: a SortFilterModel
    required property var machines
    // How long the letters wait for more, in ms
    property int pause: 1000

    // The letters typed so far, and the name of the machine they found
    property string typed: ""
    property string foundName: ""

    // The letters found a machine, at that row of machines
    signal found(string id, int row)

    // Takes a key the view was given: whether it was a letter of a name. A
    // space goes on a name being typed; alone it is the view's.
    function take(event) {
        if ((event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) !== 0)
            return false
        const text = event.text
        if (text === "" || text.charCodeAt(0) < 32 || text.charCodeAt(0) === 127 || (text === " " && typed === ""))
            return false

        typed += text
        waiting.restart()
        const row = rowOf(typed)
        if (row >= 0) {
            foundName = machines.get(row, "name")
            found(machines.get(row, "id"), row)
        }
        return true
    }

    // The row of the first name starting with the letters, else of the
    // first having them, in any case; -1 for none
    function rowOf(letters) {
        const wanted = letters.toLowerCase()
        let having = -1
        for (let row = 0; row < machines.count; row++) {
            const name = String(machines.get(row, "name")).toLowerCase()
            if (name.startsWith(wanted))
                return row
            if (having < 0 && name.indexOf(wanted) >= 0)
                having = row
        }
        return having
    }

    visible: typed !== ""
    spacing: 6

    KeyHint {
        anchors.verticalCenter: parent.verticalCenter
        text: root.typed
    }

    Label {
        anchors.verticalCenter: parent.verticalCenter
        text: root.foundName
        font.pixelSize: Theme.smallSize
        color: Theme.fg2
    }

    Timer {
        id: waiting

        interval: root.pause
        onTriggered: {
            root.typed = ""
            root.foundName = ""
        }
    }
}
