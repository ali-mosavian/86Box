// One row of the Hardware page or of a form: a field's label and help with its
// control, or a heading, a note, a fold or a button. Page rows sit in a line
// each with their control at the right; form rows put the label in a column
// at the left (inForm). Edits and buttons go out with the key they are for,
// as a row can hold a second field: a tick box that turns its part on
// (check) or a field after its control (inline).
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui

Item {
    id: root

    property var field: ({})
    property bool inForm: false
    // Whether its fold is open, for a fold row
    property bool open: false
    // Marked for a moment, as a part the page went to
    property bool marked: false
    // The name of a file dragged over a row that takes it, else ""
    property string dropping: ""
    property var choicesOf: null

    readonly property string kind: field.kind || ""
    readonly property bool folded: (field.fold || "") !== ""
    // Form rows other than things to add put their label in a column
    readonly property bool labelColumn: inForm && kind !== "item"

    signal edited(string key, var value)
    signal acted(string key, string action)
    signal toggled()
    // A note's Go to: the part or section it names
    signal sentTo(string key)

    // Opens the row's list, where it has one
    function openList() {
        const pick = findPick(content.item)
        if (pick)
            pick.openList()
    }

    function findPick(item) {
        if (!item)
            return null
        if (item.objectName === "pick")
            return item
        for (let i = 0; i < item.children.length; i++) {
            const found = findPick(item.children[i])
            if (found)
                return found
        }
        return null
    }

    // Through the Loader: a Text works out its size only when first asked,
    // which inside a binding reads as a binding loop
    implicitHeight: content.implicitHeight
    implicitWidth: content.implicitWidth

    Loader {
        id: content

        width: root.width
        sourceComponent: root.kind === "heading" ? heading
            : root.kind === "note" ? note
            : root.kind === "fold" ? fold
            : root.kind === "button" && !root.inForm ? button
            : root.labelColumn ? formLine : pageLine
    }

    Component {
        id: heading

        Label {
            topPadding: root.inForm ? 10 : 16
            bottomPadding: 6
            text: root.field.label || ""
            font.weight: Theme.weightSemiBold
        }
    }

    Component {
        id: note

        Item {
            implicitHeight: box.implicitHeight + 12
            implicitWidth: box.implicitWidth

            Rectangle {
                id: box

                y: 6
                width: parent.width
                implicitHeight: noteLine.implicitHeight + 16
                radius: Theme.radius
                color: root.field.warn ? Theme.warnSoft : Theme.well

                // The words, and a Go to for a note that names another part
                RowLayout {
                    id: noteLine

                    x: 12
                    y: 8
                    width: parent.width - 24
                    spacing: 12

                    Icon {
                        Layout.alignment: Qt.AlignTop
                        visible: root.field.warn === true
                        name: "alert"
                        small: true
                        color: Theme.warn
                    }

                    Label {
                        Layout.fillWidth: true
                        text: root.field.label || root.field.help || ""
                        color: root.field.warn ? Theme.warn : Theme.fg2
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }

                    LinkButton {
                        visible: (root.field.goTo || "") !== ""
                        text: root.field.goToText || ""
                        onClicked: root.sentTo(root.field.goTo)
                    }
                }
            }
        }
    }

    Component {
        id: fold

        T.AbstractButton {
            implicitHeight: 44
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            onClicked: root.toggled()

            Accessible.role: Accessible.Button
            Accessible.name: root.field.label || ""

            Rectangle {
                width: parent.width
                height: 1
                color: Theme.line
            }

            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: root.open ? "down" : "right"
                    small: true
                    color: Theme.fg2
                }

                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.field.label || ""
                    font.weight: Theme.weightMedium
                }

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.field.changed === true && !root.open
                    width: 6
                    height: 6
                    radius: 3
                    color: Theme.accent
                    Accessible.name: qsTr("Not as it comes")
                }
            }
        }
    }

    Component {
        id: button

        Item {
            implicitHeight: Math.max(52, buttonLine.implicitHeight + 16)

            Rectangle {
                width: parent.width
                height: 1
                color: Theme.line
            }

            DropMark {}

            RowLayout {
                id: buttonLine

                x: root.folded ? 20 : 0
                width: parent.width - x
                anchors.verticalCenter: parent.verticalCenter
                spacing: 12

                Button {
                    visible: !dropLine.visible
                    text: root.field.text || root.field.label || ""
                    iconName: root.field.iconName || "plus"
                    enabled: root.field.enabled !== false
                    onClicked: root.acted(root.field.key, root.field.action || "press")
                }

                Label {
                    Layout.fillWidth: true
                    visible: !dropLine.visible
                    text: root.field.help || ""
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }

                // What a drop does, in place of the button
                Label {
                    id: dropLine

                    Layout.fillWidth: true
                    Layout.minimumHeight: Theme.controlHeight
                    visible: root.dropping !== "" && (root.field.dropText || "") !== ""
                    verticalAlignment: Text.AlignVCenter
                    text: visible ? root.field.dropText.arg(root.dropping) : ""
                    color: Theme.accent
                    font.weight: Theme.weightSemiBold
                }
            }
        }
    }

    // A page row: label and help, then the control and the row's buttons
    Component {
        id: pageLine

        Item {
            implicitHeight: Math.max(52, line.implicitHeight + 16)

            Rectangle {
                width: parent.width
                height: 1
                visible: !root.inForm || root.kind === "item"
                color: Theme.line
            }

            DropMark {}

            // A part the page went to
            Rectangle {
                objectName: "partMark"
                anchors.fill: parent
                anchors.topMargin: 3
                anchors.bottomMargin: 2
                anchors.leftMargin: -10
                anchors.rightMargin: -10
                visible: root.marked
                radius: Theme.radius
                color: Theme.sel
                border.width: 1
                border.color: Theme.accent
            }

            // A row that waits for a restart
            Rectangle {
                anchors.fill: parent
                anchors.topMargin: 3
                anchors.bottomMargin: 2
                anchors.leftMargin: -10
                anchors.rightMargin: -10
                visible: root.field.waiting === true
                radius: Theme.radius
                color: "transparent"
                border.width: 1
                border.color: Theme.warn
            }

            RowLayout {
                id: line

                x: root.folded ? 20 : 0
                width: parent.width - x
                anchors.verticalCenter: parent.verticalCenter
                spacing: 16

                Labels {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 160
                }

                // Left of the control, so every list ends at the same edge
                OptionsButton {}

                FieldControl {
                    id: control

                    field: root.field
                    choicesOf: root.choicesOf
                    onEdited: value => root.edited(root.field.key, value)
                    onActed: action => root.acted(root.field.key, action)
                }

                Inline {}

                MoreButton {}
            }
        }
    }

    // A form row: the label in its column, the control, the help under it
    Component {
        id: formLine

        ColumnLayout {
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                Layout.minimumHeight: Theme.controlHeight + 8
                spacing: 12

                Label {
                    Layout.preferredWidth: 128
                    Layout.alignment: root.kind === "list" || root.kind === "tiles" ? Qt.AlignTop : Qt.AlignVCenter
                    Layout.topMargin: root.kind === "list" || root.kind === "tiles" ? 8 : 0
                    visible: root.kind !== "list" || (root.field.label || "") !== ""
                    text: root.field.label || ""
                    color: Theme.fg2
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }

                FieldControl {
                    Layout.fillWidth: root.kind === "list" || root.kind === "tiles"
                    field: root.field
                    choicesOf: root.choicesOf
                    onEdited: value => root.edited(root.field.key, value)
                    onActed: action => root.acted(root.field.key, action)
                }

                Inline {}

                // Only where it fills, so a list or tiles reach the edge
                Item {
                    Layout.fillWidth: root.kind !== "list" && root.kind !== "tiles"
                    visible: Layout.fillWidth
                }
            }

            HelpLine {
                Layout.fillWidth: true
                Layout.leftMargin: 140
            }
        }
    }

    // The label, with the tick box that turns the part on where it has one,
    // its tag, and the help under it
    component Labels: ColumnLayout {
        spacing: 2

        RowLayout {
            spacing: 8

            CheckBox {
                visible: root.field.check !== undefined
                enabled: root.field.check !== undefined && root.field.check.enabled !== false
                checked: root.field.check !== undefined && root.field.check.value === true
                text: root.field.label || ""
                font.weight: Theme.weightMedium
                onToggled: root.edited(root.field.check.key, checked)
            }

            Label {
                Layout.fillWidth: (root.field.tag || "") === ""
                visible: root.field.check === undefined
                text: root.field.label || ""
                font.weight: Theme.weightMedium
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Tag {
                visible: (root.field.tag || "") !== ""
                text: root.field.tag || ""
                kind: root.field.tagKind || "neutral"
            }

            Item {
                Layout.fillWidth: (root.field.tag || "") !== "" || root.field.check !== undefined
            }
        }

        HelpLine {
            Layout.fillWidth: true
        }
    }

    // The help under the label, ending in its links: Remove for a part that
    // was added, and the row's own, such as Export…
    component HelpLine: Label {
        readonly property var links: (root.field.removable === true ? [{ "key": "remove", "text": qsTr("Remove") }] : [])
            .concat(root.field.links || [])

        function escaped(text) {
            return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
        }

        visible: text !== ""
        textFormat: links.length > 0 ? Text.StyledText : Text.PlainText
        text: {
            const help = root.field.help || ""
            if (links.length === 0)
                return help
            const anchors = links.map(l => "<a href=\"" + escaped(l.key) + "\">" + escaped(l.text) + "</a>")
            return [escaped(help)].concat(anchors).filter(t => t !== "").join(" ")
        }
        mono: root.field.mono === true
        font.pixelSize: Theme.smallSize
        color: root.field.warn ? Theme.warn : Theme.fg3
        linkColor: Theme.accent
        wrapMode: Text.Wrap
        elide: Text.ElideNone
        onLinkActivated: link => root.acted(root.field.key, link)

        HoverHandler {
            cursorShape: parent.hoveredLink !== "" ? Qt.PointingHandCursor : Qt.ArrowCursor
        }
    }

    // The field drawn after the control, such as the years beside a date
    // The tint of a row a dragged file would land on
    component DropMark: Rectangle {
        anchors.fill: parent
        anchors.leftMargin: -10
        anchors.rightMargin: -10
        visible: root.dropping !== ""
        color: Theme.sel
    }

    component Inline: FieldControl {
        visible: root.field.inline !== undefined && (root.field.inline.kind || "") !== ""
        field: root.field.inline || ({})
        choicesOf: root.choicesOf
        onEdited: value => root.edited(root.field.inline.key, value)
        onActed: action => root.acted(root.field.inline.key, action)
    }

    // The part's own options, for parts that have any
    component OptionsButton: Button {
        visible: root.field.options === true
        kind: "quiet"
        iconName: "sliders"
        enabled: root.field.optionsEnabled !== false
        Accessible.name: qsTr("Options of %1").arg(root.field.label || "")
        onClicked: root.acted(root.field.key, "options")
    }

    // More for the part, as a drive's Remove and Make a copy
    component MoreButton: Button {
        id: more

        visible: (root.field.menu || []).length > 0
        kind: "quiet"
        iconName: "more"
        Accessible.name: qsTr("More for %1").arg(root.field.label || "")
        onClicked: menu.popup(more, 0, more.height + 4)

        Menu {
            id: menu

            Instantiator {
                model: root.field.menu || []
                onObjectAdded: (index, object) => menu.insertItem(index, object)
                onObjectRemoved: (index, object) => menu.removeItem(object)

                delegate: MenuItem {
                    required property var modelData

                    text: modelData.text
                    subtext: modelData.subtext || ""
                    enabled: modelData.enabled !== false
                    onTriggered: root.acted(root.field.key, modelData.key)
                }
            }
        }
    }
}
