// A row of choices of which one is on, such as a filter or the theme. model:
// strings, or objects with text, and optionally count and iconName (an icon-
// only segment needs a label for screen readers in "label"); one with enabled
// false is greyed out, and neither clicks nor keys pick it. The filters, the
// view toggle, NewMachineDialog's ways and the slot list's buses are ones.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import Beigebox.Ui
import "Entries.js" as Entries

FocusScope {
    id: root

    property var model: []
    property int currentIndex: 0

    // The user picked a segment
    signal activated(int index)

    function select(index) {
        if (index < 0 || index >= Entries.count(model) || index === currentIndex || !isOn(index))
            return
        currentIndex = index
        activated(index)
    }

    function isOn(index) {
        return Entries.at(model, index).enabled !== false
    }

    // Picks the nearest segment that is on, a step at a time in a direction
    function step(by) {
        for (let index = currentIndex + by; index >= 0 && index < Entries.count(model); index += by) {
            if (isOn(index)) {
                select(index)
                return
            }
        }
    }

    implicitWidth: frame.implicitWidth
    implicitHeight: frame.implicitHeight
    activeFocusOnTab: true
    opacity: enabled ? 1 : Theme.disabledOpacity

    Accessible.role: Accessible.PageTabList

    Keys.onLeftPressed: step(-1)
    Keys.onRightPressed: step(1)

    Rectangle {
        id: frame

        implicitWidth: row.implicitWidth + 4
        implicitHeight: row.implicitHeight + 4
        radius: Theme.radius
        color: Theme.well

        FocusRing {
            visible: root.activeFocus
            baseRadius: parent.radius
        }

        Row {
            id: row

            x: 2
            y: 2
            spacing: 2

            Repeater {
                id: repeater

                model: Entries.count(root.model)

                delegate: T.AbstractButton {
                    id: segment

                    required property int index
                    readonly property var entry: Entries.at(root.model, index)
                    readonly property bool current: index === root.currentIndex

                    implicitWidth: implicitContentWidth + leftPadding + rightPadding
                    implicitHeight: Theme.controlHeightSmall
                    enabled: root.isOn(index)
                    opacity: enabled ? 1 : Theme.disabledOpacity
                    leftPadding: (entry.text || "") !== "" ? 10 : 6
                    rightPadding: leftPadding
                    focusPolicy: Qt.NoFocus
                    hoverEnabled: true
                    checkable: false
                    font.family: Theme.sans
                    font.pixelSize: Theme.textSize
                    font.weight: Theme.weightMedium

                    Accessible.role: Accessible.PageTab
                    Accessible.name: entry.label || entry.text || ""
                    Accessible.selected: current

                    contentItem: Row {
                        spacing: 6

                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: (segment.entry.iconName || "") !== ""
                            name: segment.entry.iconName || ""
                            color: segment.current || segment.hovered ? Theme.fg : Theme.fg2
                        }

                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: text !== ""
                            text: segment.entry.text || ""
                            font.pixelSize: segment.font.pixelSize
                            font.weight: segment.font.weight
                            color: segment.current || segment.hovered ? Theme.fg : Theme.fg2
                        }

                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: segment.entry.count !== undefined
                            text: segment.entry.count !== undefined ? String(segment.entry.count) : ""
                            font.pixelSize: Theme.tinySize
                            color: Theme.fg3
                        }
                    }

                    // The current segment is a raised surface with a 1 px line around it
                    background: Item {
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: -1
                            visible: segment.current
                            radius: Theme.radiusControl + 1
                            color: Theme.line
                        }

                        Rectangle {
                            anchors.fill: parent
                            radius: Theme.radiusControl
                            color: segment.current ? Theme.surface : "transparent"
                        }
                    }

                    onClicked: root.select(index)
                }
            }
        }
    }
}
