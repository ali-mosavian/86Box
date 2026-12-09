// The library's list of machines: which to show, in what order, and the
// machines themselves. selectedId is the machine picked; arrows move it. One
// of LibraryWindow's two views, with MachineTable.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Beigebox.Ui
import "MachineStates.js" as MachineStates

Rectangle {
    id: root

    required property Library library
    property string selectedId: ""
    // The machines shown, as MachineFilter has it, and what its segments
    // after All show
    property int shownState: MachineStates.all
    readonly property alias shownStates: filter.states
    property string view: "list"

    // The user opened a machine with a double click, asked for its menu with
    // a right click (at a point in the window), or for the library's with
    // one on no machine, or picked what to show
    signal opened(string id)
    signal menuRequested(string id, point at)
    signal libraryMenuRequested(point at)
    signal shownStatePicked(int shownState)
    signal viewPicked(string view)

    color: Theme.panel
    implicitWidth: 408

    SortFilterModel {
        id: shown

        sourceModel: root.library.machines
        filterRoleName: MachineStates.filterRole(root.shownState)
        filterValue: MachineStates.filterValue(root.shownState)
        sortRoleName: order.byName ? "name" : "lastUsed"
        descending: !order.byName
    }

    // Keeps the list's current row on the selected machine, and selects the
    // first machine shown when the selected one is not
    function follow() {
        const row = shown.indexOf("id", selectedId)
        if (row >= 0)
            list.currentIndex = row
        else
            selectedId = shown.count > 0 ? shown.get(0, "id") : ""
    }

    // Selects a machine, showing every machine when it is hidden
    function select(id) {
        if (shown.indexOf("id", id) < 0)
            shownStatePicked(MachineStates.all)
        selectedId = id
    }

    onSelectedIdChanged: follow()

    Connections {
        target: shown

        function onCountChanged() {
            root.follow()
        }

        function onLayoutChanged() {
            root.follow()
        }
    }

    Rectangle {
        anchors.right: parent.right
        width: 1
        height: parent.height
        color: Theme.line
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.rightMargin: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 10
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.bottomMargin: 4

            MachineFilter {
                id: filter

                library: root.library
                shownState: root.shownState
                onPicked: shownState => root.shownStatePicked(shownState)
            }

            Item {
                Layout.fillWidth: true
            }

            ViewToggle {
                view: root.view
                onPicked: view => root.viewPicked(view)
            }
        }

        Button {
            id: order

            property bool byName: false

            Layout.leftMargin: 4
            Layout.bottomMargin: 4
            kind: "quiet"
            size: "small"
            text: byName ? qsTr("By name") : qsTr("Last used first")
            trailingIconName: "down"
            onClicked: orderMenu.popup(order, 0, order.height)

            Menu {
                id: orderMenu

                MenuItem {
                    text: qsTr("Last used first")
                    checkable: true
                    ticked: !order.byName
                    onTriggered: order.byName = false
                }

                MenuItem {
                    text: qsTr("By name")
                    checkable: true
                    ticked: order.byName
                    onTriggered: order.byName = true
                }
            }
        }

        ListView {
            id: list

            Layout.fillWidth: true
            Layout.fillHeight: true
            leftMargin: 8
            rightMargin: 8
            bottomMargin: 8
            spacing: 2
            clip: true
            focus: true
            keyNavigationEnabled: true
            highlightFollowsCurrentItem: false
            boundsBehavior: Flickable.StopAtBounds
            model: shown

            Accessible.role: Accessible.List
            Accessible.name: qsTr("Machines")

            // Space with no machine: the rows take their own right clicks
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: eventPoint => {
                    const at = list.mapFromItem(null, eventPoint.scenePosition)
                    if (!list.itemAt(at.x + list.contentX, at.y + list.contentY))
                        root.libraryMenuRequested(eventPoint.scenePosition)
                }
            }

            onCurrentIndexChanged: {
                if (currentIndex >= 0)
                    root.selectedId = shown.get(currentIndex, "id")
            }

            // Letters jump to a name
            Keys.onPressed: event => event.accepted = finder.take(event)

            delegate: MachineRow {
                required property string id

                width: ListView.view.width - 16
                selected: id === root.selectedId
                onClicked: {
                    list.forceActiveFocus()
                    root.selectedId = id
                }
                onDoubleClicked: root.opened(id)

                // Takes the right button from the row, which would click it
                // too and take the keys back from the menu
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.RightButton
                    onClicked: mouse => {
                        root.selectedId = parent.id
                        root.menuRequested(parent.id, mapToItem(null, mouse.x, mouse.y))
                    }
                }
            }
        }
    }

    NameFinder {
        id: finder

        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: 13
        anchors.bottomMargin: 8
        machines: shown
        onFound: id => root.selectedId = id
    }
}
