// The Screen effects panel at the side of a machine's window (board 13):
// the effects its picture is drawn through, top to bottom, each ticked on
// or off, moved or taken out, the picture changing as it goes; the effect
// selected shows its settings. Effects are added from EffectPicker, tried
// on the picture first. A notice says which wait for OpenGL, the picture
// given to the effects folds away under them, and the foot says whether
// the list is this machine's or every machine's. MachineWindow opens it
// from More › Screen › Screen effects… and the macOS menu.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Rectangle {
    id: root

    property ScreenEffects effects

    readonly property int count: effects ? effects.count : 0
    readonly property var selectedEffect: effects && effects.selected >= 0 ? effects.effects[effects.selected] : null
    // The names of the effects that wait for a drawing method
    readonly property var waiting: effects ? effects.effects.filter(each => each.needs !== "").map(each => each.name) : []
    // The sizes of the picture given to the effects, times the machine's
    readonly property var scales: {
        const list = [0.5, 1, 1.5, 2, 3, 4]
        if (effects && !list.includes(effects.scale))
            list.push(effects.scale)
        return list.sort((a, b) => a - b)
    }

    signal closeRequested

    implicitWidth: 360
    color: Theme.panel

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Screen effects")

    // Escape puts back an effect being tried first, with its list
    Keys.onEscapePressed: event => {
        if (picker.visible)
            picker.close()
        else
            root.closeRequested()
    }

    // The line between it and the picture
    Rectangle {
        width: 1
        height: parent.height
        color: Theme.line
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 1
        spacing: 0

        Flickable {
            id: view

            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: body.implicitHeight + 24
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollIndicator.vertical: ScrollIndicator {}

            ColumnLayout {
                id: body

                x: 12
                y: 12
                width: view.width - 24
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Screen effects")
                        font.pixelSize: Theme.headingSize
                        font.weight: Theme.weightSemiBold
                    }

                    Button {
                        objectName: "closeScreenEffects"
                        size: "small"
                        kind: "quiet"
                        iconName: "x"
                        Accessible.name: qsTr("Close screen effects")
                        onClicked: root.closeRequested()
                    }
                }

                Label {
                    Layout.fillWidth: true
                    Layout.topMargin: -6
                    text: qsTr("Applied from top to bottom. The picture changes as you go.")
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }

                Label {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    visible: root.count === 0
                    text: qsTr("No effects: the picture is drawn as the machine makes it.")
                    wrapMode: Text.Wrap
                    color: Theme.fg2
                }

                Column {
                    Layout.fillWidth: true
                    Layout.topMargin: 4

                    // By count, so a row stays while its effect changes, as
                    // under a drag
                    Repeater {
                        model: root.count

                        EffectRow {
                            required property int index

                            width: parent.width
                            place: index
                            effect: root.effects.effects[index] || ({})
                            count: root.count
                            selected: root.effects.selected === index
                            onSelectRequested: root.effects.selected = index
                            onToggled: on => root.effects.setOn(index, on)
                            onMoveRequested: to => root.effects.move(index, to)
                            onRemoveRequested: root.effects.remove(index)
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: root.waiting.length > 0
                    implicitHeight: notice.implicitHeight + 16
                    radius: Theme.radius
                    color: Theme.warnSoft

                    RowLayout {
                        id: notice

                        x: 10
                        y: 8
                        width: parent.width - 20
                        spacing: 8

                        Icon {
                            Layout.alignment: Qt.AlignTop
                            name: "alert"
                            small: true
                            color: Theme.warn
                        }

                        Label {
                            Layout.fillWidth: true
                            text: root.effects && root.effects.openGLNext
                                  ? qsTr("OpenGL from this machine's next start.")
                                  : (root.waiting.length === 1 ? qsTr("%1 needs OpenGL, so it is skipped for now.")
                                                               : qsTr("%1 need OpenGL, so they are skipped for now."))
                                    .arg(root.waiting.length > 1 ? qsTr("%1 and %2").arg(root.waiting.slice(0, -1).join(", ")).arg(root.waiting[root.waiting.length - 1])
                                                                 : root.waiting.join(""))
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.smallSize
                        }

                        LinkButton {
                            Layout.alignment: Qt.AlignTop
                            visible: root.effects !== null && !root.effects.openGLNext
                            text: qsTr("Draw with OpenGL")
                            onClicked: root.effects.drawWithOpenGL()
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    spacing: 10

                    Button {
                        id: add

                        iconName: "plus"
                        text: qsTr("Add an effect")
                        enabled: root.effects !== null && root.count < root.effects.most
                        onClicked: {
                            picker.y = add.mapToItem(root, 0, 0).y
                            picker.open()
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: root.effects ? qsTr("%1 of %2").arg(root.count).arg(root.effects.most) : ""
                        font.pixelSize: Theme.smallSize
                        color: Theme.fg3
                    }

                    LinkButton {
                        visible: root.count > 0
                        text: qsTr("Remove all")
                        onClicked: root.effects.removeAll()
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    visible: root.selectedEffect !== null
                    implicitHeight: 1
                    color: Theme.line
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: root.selectedEffect !== null
                    spacing: 6

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.fillWidth: true
                            text: root.selectedEffect ? root.selectedEffect.name : ""
                            elide: Text.ElideRight
                            font.weight: Theme.weightSemiBold
                        }

                        LinkButton {
                            visible: root.selectedEffect !== null && root.selectedEffect.changed
                            text: qsTr("Reset this effect")
                            onClicked: root.effects.resetEffect()
                        }
                    }

                    Repeater {
                        model: root.effects ? root.effects.settings.length : 0

                        EffectSetting {
                            required property int index

                            Layout.fillWidth: true
                            setting: root.effects.settings[index] || ({})
                            onChosen: value => root.effects.setValue(setting.id, value)
                            onReset: root.effects.resetValue(setting.id)
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: root.effects && root.effects.settings.length > 0
                              ? qsTr("Arrow keys move one step. Each value keeps to its own range.")
                              : qsTr("%1 has no settings.").arg(root.selectedEffect ? root.selectedEffect.name : "")
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.smallSize
                        color: Theme.fg3
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    implicitHeight: 1
                    color: Theme.line
                }

                Fold {
                    Layout.fillWidth: true
                    text: qsTr("Picture given to the effects")
                    note: root.effects && !root.effects.drawsOpenGL ? qsTr("Needs OpenGL") : ""

                    GridLayout {
                        width: parent.width
                        columns: 2
                        columnSpacing: 12
                        rowSpacing: 8

                        Label {
                            text: qsTr("Size")
                        }

                        Pick {
                            Layout.fillWidth: true
                            searchable: false
                            popupWidth: width
                            model: root.scales.map(scale => qsTr("%1× the machine's picture").arg(scale))
                            currentIndex: root.effects ? root.scales.indexOf(root.effects.scale) : -1
                            Accessible.name: qsTr("Size")
                            onActivated: index => root.effects.scale = root.scales[index]
                        }

                        Label {
                            text: qsTr("Shape")
                        }

                        Pick {
                            Layout.fillWidth: true
                            searchable: false
                            popupWidth: width
                            model: [qsTr("Keep the shape"), qsTr("4:3, as a tube monitor")]
                            currentIndex: root.effects && root.effects.tube ? 1 : 0
                            Accessible.name: qsTr("Shape")
                            onActivated: index => root.effects.tube = index === 1
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.line
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 12
            spacing: 6

            Icon {
                name: "check"
                small: true
                color: Theme.ok
            }

            Label {
                Layout.fillWidth: true
                text: root.effects && root.effects.own ? qsTr("Saved for this machine") : qsTr("Same as every machine")
                elide: Text.ElideRight
                font.pixelSize: Theme.smallSize
                color: Theme.fg2
            }

            LinkButton {
                visible: root.effects !== null && !root.effects.everyMachines
                text: qsTr("Use for every machine")
                onClicked: root.effects.useForEveryMachine()
            }

            Label {
                visible: root.effects !== null && root.effects.own && root.effects.everyMachines
                text: qsTr("Used for every machine")
                font.pixelSize: Theme.smallSize
                color: Theme.fg3
            }
        }
    }

    EffectPicker {
        id: picker

        x: -width - 8
        effects: root.effects
        onFileWanted: files.ask()
    }

    PathPickerLoader {
        id: files

        folder: false
        title: qsTr("Add a preset file")
        nameFilters: [qsTr("Shader presets (*.glslp)"), qsTr("All files (*)")]
        currentFolder: root.effects ? root.effects.folderUrl : ""
        onPicked: path => root.effects.addFile(path)
    }
}
