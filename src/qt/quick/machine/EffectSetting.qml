// One setting of the screen effect selected in the Screen effects panel:
// its name, a slider whose arrow keys move one step, the value to type,
// kept to its range, and a way back to the preset's own value while it
// differs. The picture follows as it moves. ScreenEffectsPanel lists them.
import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

RowLayout {
    id: root

    // { id, text, from, to, step, value, standard }
    property var setting: ({})
    readonly property bool changed: setting.value !== setting.standard
    // As many decimals as its step has, up to three; a preset's step is a
    // float, so 0.01 is read to six figures
    readonly property int decimals: {
        const step = String(Number(Number(setting.step).toPrecision(6)))
        const point = step.indexOf(".")
        return step.includes("e") ? 3 : point < 0 ? 0 : Math.min(3, step.length - point - 1)
    }

    signal chosen(real value)
    signal reset

    function shown(value) {
        return Number(value).toFixed(decimals)
    }

    spacing: 8

    Label {
        Layout.preferredWidth: 116
        text: root.setting.text || ""
        elide: Text.ElideRight
        font.pixelSize: Theme.smallSize
    }

    Slider {
        Layout.fillWidth: true
        Layout.minimumWidth: 60
        from: root.setting.from
        to: root.setting.to
        stepSize: root.setting.step
        value: root.setting.value
        Accessible.name: root.setting.text || ""
        onMoved: root.chosen(value)
    }

    TextField {
        id: typed

        Layout.preferredWidth: 64
        text: root.shown(root.setting.value)
        font.family: Theme.mono
        font.pixelSize: Theme.smallSize
        Accessible.name: root.setting.text || ""
        onEditingFinished: {
            const value = Number(text.replace(",", "."))
            if (text.trim() !== "" && !isNaN(value))
                root.chosen(value)
            text = Qt.binding(() => root.shown(root.setting.value))
        }
    }

    Button {
        size: "small"
        kind: "quiet"
        iconName: "undo"
        // Its room stays, so the rows keep their columns
        opacity: root.changed ? 1 : 0
        enabled: root.changed
        Accessible.name: qsTr("Back to the default")
        onClicked: root.reset()
    }
}
