// One effect in the Screen effects panel's list: a grip to drag it up or
// down by, its tick, its name, buttons to move it a step or take it out,
// and under it what kept it from showing. A click selects it, for its
// settings. ScreenEffectsPanel lists them.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    // { name, path, on, needs, problem, changed }
    property var effect: ({})
    // Where it is in the list; not "index", which a delegate's own hides
    property int place: 0
    property int count: 0
    property bool selected: false

    signal selectRequested
    signal toggled(bool on)
    signal moveRequested(int to)
    signal removeRequested

    implicitHeight: content.implicitHeight + 8
    radius: Theme.radiusRow
    color: selected ? Theme.sel : hover.hovered ? Theme.hover : "transparent"
    // A dragged row floats over the others
    z: drag.active ? 1 : 0

    Accessible.role: Accessible.ListItem
    Accessible.name: effect.name || ""
    Accessible.selected: selected

    transform: Translate {
        y: drag.active ? drag.translation.y : 0
    }

    HoverHandler {
        id: hover
    }

    TapHandler {
        onTapped: root.selectRequested()
    }

    ColumnLayout {
        id: content

        x: 4
        y: 4
        width: root.width - 8
        spacing: 2

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            // Six dots to drag the row by
            Item {
                objectName: "grip " + (root.effect.name || "")
                implicitWidth: 12
                implicitHeight: 18

                Grid {
                    anchors.centerIn: parent
                    columns: 2
                    spacing: 2

                    Repeater {
                        model: 6

                        Rectangle {
                            width: 2.5
                            height: 2.5
                            radius: 1.25
                            color: Theme.fg3
                        }
                    }
                }

                DragHandler {
                    id: drag

                    target: null
                    xAxis.enabled: false
                    cursorShape: Qt.SizeVerCursor
                    onActiveChanged: {
                        if (active)
                            return
                        const to = Math.max(0, Math.min(root.count - 1, root.place + Math.round(translation.y / root.height)))
                        if (to !== root.place)
                            root.moveRequested(to)
                    }
                }
            }

            CheckBox {
                objectName: "use " + (root.effect.name || "")
                checked: root.effect.on === true
                Accessible.name: qsTr("Use %1").arg(root.effect.name || "")
                onToggled: root.toggled(checked)
            }

            Label {
                Layout.fillWidth: true
                text: root.effect.name || ""
                elide: Text.ElideRight
                font.weight: root.selected ? Theme.weightSemiBold : Theme.weightRegular
                color: root.effect.on ? Theme.fg : Theme.fg3
            }

            Icon {
                visible: (root.effect.problem || "") !== ""
                name: "alert"
                small: true
                color: Theme.bad
            }

            Button {
                objectName: "up " + (root.effect.name || "")
                size: "small"
                kind: "quiet"
                iconName: "up"
                enabled: root.place > 0
                Accessible.name: qsTr("Move %1 up").arg(root.effect.name || "")
                onClicked: root.moveRequested(root.place - 1)
            }

            Button {
                objectName: "down " + (root.effect.name || "")
                size: "small"
                kind: "quiet"
                iconName: "down"
                enabled: root.place < root.count - 1
                Accessible.name: qsTr("Move %1 down").arg(root.effect.name || "")
                onClicked: root.moveRequested(root.place + 1)
            }

            Button {
                objectName: "remove " + (root.effect.name || "")
                size: "small"
                kind: "quiet"
                iconName: "x"
                Accessible.name: qsTr("Remove %1").arg(root.effect.name || "")
                onClicked: root.removeRequested()
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 42
            visible: text !== ""
            text: root.effect.problem || ""
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            font.pixelSize: Theme.smallSize
            color: Theme.bad
        }
    }
}
