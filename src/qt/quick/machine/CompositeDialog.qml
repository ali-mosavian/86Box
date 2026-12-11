// How a composite monitor decodes CGA colour: a slider for each of the
// machine's composite settings, the value shown against its standard one.
// The picture follows as the sliders move; Done keeps it, Escape goes back.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Dialog {
    id: root

    property Machine machine
    property bool kept: false

    // The value against the standard one, signed, as "+12" or "−10"
    function relative(value, standard) {
        const step = Math.round(value - standard)
        return step > 0 ? "+" + step : step < 0 ? "−" + (-step) : "0"
    }

    width: 340
    title: qsTr("Composite colours")
    text: qsTr("How the composite monitor decodes CGA colour. The picture follows as you drag.")
    onAboutToShow: kept = false
    onClosed: if (!kept) machine.composite.revert()

    Column {
        id: settings

        Layout.fillWidth: true

        Repeater {
            model: root.machine ? root.machine.composite.colours : []

            delegate: Row {
                id: setting

                required property var modelData

                height: 32
                spacing: 10

                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 84
                    text: setting.modelData.text
                }

                Slider {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 150
                    from: setting.modelData.from
                    to: setting.modelData.to
                    value: setting.modelData.value
                    Accessible.name: setting.modelData.text
                    onMoved: root.machine.composite.set(setting.modelData.name, value)
                }

                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 32
                    horizontalAlignment: Text.AlignRight
                    mono: true
                    text: root.relative(setting.modelData.value, setting.modelData.standard)
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }
            }
        }
    }

    footerStart: Button {
        kind: "quiet"
        text: qsTr("Reset")
        onClicked: root.machine.composite.reset()
    }

    buttons: Button {
        kind: "primary"
        text: qsTr("Done")
        onClicked: {
            root.kept = true
            root.machine.composite.keep()
            root.close()
        }
    }
}
