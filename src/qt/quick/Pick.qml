// A drop-down that picks one of many, such as a graphics card. Its popover has
// a search field, the list, and an optional note with a link at the foot.
// model: strings, or objects with text and optionally detail (dim, mono),
// group (a heading over the entries of the group, which come together) and
// fits (false: shown dimmed and not to be picked). The Hardware page and its
// dialogs pick with it.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Beigebox.Ui
import "Entries.js" as Entries

T.Button {
    id: control

    property var model: []
    property int currentIndex: -1
    property bool searchable: true
    property string searchPlaceholder: qsTr("Type to find")
    // The note and link at the foot of the list, such as "Show all cards"
    property string footerText: ""
    property string footerAction: ""
    property int popupWidth: 400
    // Makes the drop-down and its list as wide as the longest entry, so none
    // is cut off, for a short list of sentences such as a preference's
    property bool fitEntries: false
    // The search text, so a caller can open the list with a search under way
    property alias searchText: search.text
    readonly property alias popup: popover

    readonly property string currentText: Entries.at(model, currentIndex).text || ""
    // Model indexes that match the search, in model order
    readonly property var matches: Entries.search(model, search.text)
    // The room the longest entry's text takes, while fitEntries
    readonly property int longestEntry: {
        let widest = 0
        if (fitEntries)
            for (let i = 0; i < Entries.count(model); i++)
                widest = Math.max(widest, metrics.advanceWidth(Entries.at(model, i).text || ""))
        return Math.ceil(widest)
    }

    // The user picked an entry
    signal activated(int index)
    // The user clicked the footer's link
    signal footerActionTriggered()
    // The list is about to open, so a caller can fill a model it makes late
    signal opening()

    function openList() {
        opening()
        popover.open()
    }

    function choose(index) {
        if (Entries.at(model, index).fits === false)
            return
        popover.close()
        if (index < 0 || index === currentIndex)
            return
        currentIndex = index
        activated(index)
    }

    implicitWidth: Math.max(220, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Theme.controlHeight
    leftPadding: 12
    rightPadding: 12
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity
    text: currentText
    font.family: Theme.sans
    font.pixelSize: Theme.textSize

    Accessible.role: Accessible.ComboBox
    Accessible.name: text

    Keys.onDownPressed: openList()
    Keys.onSpacePressed: openList()

    contentItem: RowLayout {
        spacing: 12

        Label {
            Layout.fillWidth: true
            Layout.minimumWidth: control.longestEntry
            text: control.text
            font.pixelSize: control.font.pixelSize
        }

        Icon {
            name: "down"
            small: true
            color: Theme.fg
        }
    }

    background: ButtonFrame {
        implicitWidth: 220
        implicitHeight: Theme.controlHeight
        radius: Theme.radius
        control: control
        open: popover.visible
    }

    onClicked: popover.visible ? popover.close() : openList()

    FontMetrics {
        id: metrics

        font: control.font
    }

    // An empty row of the list: the room a row takes around its text
    ListItem {
        id: emptyRow

        visible: false
        tickSelected: true
    }

    Popover {
        id: popover

        x: control.width - width
        y: control.height + 6
        width: Math.max(control.width, control.popupWidth, control.longestEntry + emptyRow.implicitWidth + leftPadding + rightPadding)

        onAboutToShow: {
            list.currentIndex = Math.max(0, control.matches.indexOf(control.currentIndex))
            if (control.searchable)
                search.forceActiveFocus()
        }
        onClosed: search.clear()

        contentItem: ColumnLayout {
            spacing: 6

            TextField {
                id: search

                Layout.fillWidth: true
                visible: control.searchable
                iconName: "search"
                clearable: true
                placeholderText: control.searchPlaceholder

                Keys.onDownPressed: list.currentIndex = Math.min(list.currentIndex + 1, list.count - 1)
                Keys.onUpPressed: list.currentIndex = Math.max(list.currentIndex - 1, 0)
                Keys.onReturnPressed: control.choose(control.matches[list.currentIndex] ?? -1)
                Keys.onEnterPressed: control.choose(control.matches[list.currentIndex] ?? -1)
                onTextChanged: list.currentIndex = 0
            }

            ListView {
                id: list

                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, 320)
                visible: count > 0
                clip: true
                spacing: 2
                boundsBehavior: Flickable.StopAtBounds
                model: control.matches
                highlightFollowsCurrentItem: false

                delegate: Column {
                    id: row

                    required property int index
                    required property int modelData
                    readonly property var entry: Entries.at(control.model, modelData)
                    readonly property string group: entry.group || ""
                    // The first entry of its group heads it
                    readonly property bool heads: group !== ""
                        && (index === 0 || (Entries.at(control.model, control.matches[index - 1]).group || "") !== group)

                    width: ListView.view.width

                    SectionLabel {
                        visible: row.heads
                        leftPadding: 10
                        topPadding: row.index === 0 ? 4 : 10
                        bottomPadding: 4
                        text: row.group
                    }

                    ListItem {
                        width: parent.width
                        implicitHeight: 40
                        enabled: row.entry.fits !== false
                        text: row.entry.text
                        detail: row.entry.detail || ""
                        detailMono: true
                        selected: row.modelData === control.currentIndex
                        tickSelected: true
                        highlighted: row.ListView.isCurrentItem

                        onClicked: control.choose(row.modelData)
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                visible: list.count === 0
                leftPadding: 10
                text: qsTr("Nothing matches \"%1\"").arg(search.text.trim())
                color: Theme.fg3
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                visible: footer.visible
                color: Theme.line
            }

            RowLayout {
                id: footer

                Layout.fillWidth: true
                Layout.leftMargin: 6
                Layout.rightMargin: 6
                Layout.topMargin: 2
                Layout.bottomMargin: 2
                visible: control.footerText !== "" || control.footerAction !== ""
                spacing: 12

                Label {
                    Layout.fillWidth: true
                    text: control.footerText
                    font.pixelSize: Theme.smallSize
                    color: Theme.fg3
                }

                LinkButton {
                    visible: text !== ""
                    text: control.footerAction
                    font.pixelSize: Theme.smallSize

                    onClicked: control.footerActionTriggered()
                }
            }
        }
    }
}
