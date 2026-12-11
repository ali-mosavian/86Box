// The list a screen effect is added from, beside the Screen effects panel
// (board 13): the presets found, by their folder, found by typing, and by
// kind where both kinds are there. ↑ and ↓ light one and show it on the
// live picture, Enter or a click adds it, Esc puts the picture back. A
// preset file elsewhere is added with the system's dialog.
// ScreenEffectsPanel opens it from Add an effect.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui

Popover {
    id: root

    property ScreenEffects effects
    // The preset lit by the arrow keys
    property string lit: ""
    // 0 every kind, 1 those that work everywhere, 2 those that need OpenGL
    property int kind: 0

    readonly property var found: effects ? effects.found : []
    // Presets that need a drawing method, and those that don't, are both there
    readonly property bool mixed: found.some(each => each.kind === "") && found.some(each => each.kind !== "")
    // The presets shown, in their order
    readonly property var shown: {
        const words = search.text.trim().toLowerCase()
        return found.filter(each => (kind === 0 || (kind === 1) === (each.kind === ""))
                            && (words === "" || each.name.toLowerCase().includes(words) || each.detail.toLowerCase().includes(words)))
    }
    // The rows of the list: a heading over each folder's presets
    readonly property var rows: {
        const list = []
        let group = ""
        for (const each of shown) {
            if (each.group !== group && each.group !== "")
                list.push({ "heading": each.group.toUpperCase() })
            group = each.group
            list.push(each)
        }
        return list
    }

    // The user wants a preset file from elsewhere
    signal fileWanted

    // Lights the next preset there is to add, up or down, and shows it
    function step(by) {
        const free = shown.filter(each => !each.inUse)
        if (free.length === 0)
            return
        const at = free.findIndex(each => each.path === lit)
        const next = at < 0 ? (by > 0 ? 0 : free.length - 1) : Math.max(0, Math.min(free.length - 1, at + by))
        lit = free[next].path
        list.positionViewAtIndex(rows.findIndex(each => each.path === lit), ListView.Contain)
        effects.preview(lit)
    }

    // The lit preset, else the first there is to add
    function addLit() {
        const first = shown.find(each => !each.inUse)
        addPreset(lit !== "" ? lit : first ? first.path : "")
    }

    function addPreset(path) {
        if (path !== "" && effects.add(path))
            close()
    }

    width: 400
    padding: 8

    onAboutToShow: {
        effects.findPresets()
        search.clear()
        kind = 0
        lit = ""
    }
    onOpened: search.forceActiveFocus()
    // As it starts to go, so the picture is put back at once
    onAboutToHide: {
        lit = ""
        effects.endPreview()
    }

    contentItem: ColumnLayout {
        spacing: 8

        TextField {
            id: search

            Layout.fillWidth: true
            iconName: "search"
            clearable: true
            placeholderText: qsTr("Type to find an effect")
            Keys.onUpPressed: root.step(-1)
            Keys.onDownPressed: root.step(1)
            Keys.onReturnPressed: root.addLit()
            Keys.onEnterPressed: root.addLit()
        }

        Segmented {
            visible: root.mixed
            model: [qsTr("All"), qsTr("Works everywhere"), qsTr("Needs OpenGL")]
            currentIndex: root.kind
            Accessible.name: qsTr("Show")
            onActivated: index => root.kind = index
        }

        ListView {
            id: list

            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 300)
            visible: root.rows.length > 0
            clip: true
            model: root.rows
            boundsBehavior: Flickable.StopAtBounds
            Accessible.role: Accessible.List
            ScrollIndicator.vertical: ScrollIndicator {}

            delegate: Item {
                id: row

                required property var modelData
                readonly property bool heading: modelData.heading !== undefined
                readonly property bool previewing: root.effects && root.effects.previewing === modelData.path

                width: ListView.view.width
                height: heading ? 30 : 44

                SectionLabel {
                    anchors.left: parent.left
                    anchors.leftMargin: 10
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6
                    visible: row.heading
                    text: row.modelData.heading || ""
                }

                ListItem {
                    anchors.fill: parent
                    visible: !row.heading
                    text: row.modelData.name || ""
                    subtext: row.modelData.detail || ""
                    detail: row.modelData.inUse ? qsTr("In use") : row.previewing ? qsTr("Previewing")
                                                                                   : row.modelData.needs ? qsTr("Needs %1").arg(row.modelData.needs) : ""
                    dim: row.modelData.inUse || (row.modelData.needs || "") !== ""
                    highlighted: root.lit !== "" && root.lit === row.modelData.path
                    enabled: !row.heading && !row.modelData.inUse
                    onClicked: root.addPreset(row.modelData.path)
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.margins: 6
            visible: root.rows.length === 0
            text: search.text !== "" ? qsTr("No effect is called that.")
                                     : qsTr("No presets in %1 yet. Put .glslp presets there, or add a preset file.").arg(root.effects ? root.effects.folder : "")
            wrapMode: Text.Wrap
            color: Theme.fg3
            font.pixelSize: Theme.smallSize
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.line
        }

        GridLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 4
            Layout.rightMargin: 4
            columns: 3
            columnSpacing: 8
            rowSpacing: 6

            Row {
                spacing: 4

                KeyHint {
                    text: "↑"
                }

                KeyHint {
                    text: "↓"
                }
            }

            Label {
                text: qsTr("Preview on the live picture")
                font.pixelSize: Theme.smallSize
                color: Theme.fg2
            }

            Row {
                Layout.alignment: Qt.AlignRight
                spacing: 6

                KeyHint {
                    text: qsTr("Enter")
                }

                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Add")
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg2
                }
            }

            KeyHint {
                text: qsTr("Esc")
            }

            Label {
                text: qsTr("Put it back")
                font.pixelSize: Theme.smallSize
                color: Theme.fg2
            }

            LinkButton {
                Layout.alignment: Qt.AlignRight
                text: qsTr("Add a preset file…")
                onClicked: {
                    root.close()
                    root.fileWanted()
                }
            }
        }
    }
}
