// UX-05 (U019): left rail of the Library workspace — the workspace switch, the known libraries (the open one
// marked) and what to do with libraries; inside a library its folders, and import / export at the bottom (U020).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: rail
    required property var cmd
    property bool home: true
    signal homeRequested(bool home)
    color: Theme.surfacePanel

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        // F17 A4/A5 (U031): the workspace switch on the left, the activity indicator (background jobs) at the end
        Item {
            id: header
            Layout.fillWidth: true
            implicitHeight: Theme.railHeader
            WorkspaceSwitch {
                id: switcher
                objectName: "libraryWorkspaceSwitch"
                anchors.left: parent.left
                anchors.leftMargin: Theme.padding
                anchors.verticalCenter: parent.verticalCenter
            }
            ActivityIndicator {
                objectName: "activityLibrary"
                cmd: rail.cmd
                popoverEdge: "left"
                compact: header.width - switcher.width - 2 * Theme.padding - Theme.spacingSm < fullWidth
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingSm
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: col.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            ColumnLayout {
                id: col
                width: rail.width
                spacing: 0
                Section {
                    title: qsTr("Libraries")
                    sectionKey: "libraryLeft.libraries"
                    Rectangle {
                        objectName: "allLibraries"
                        // A-Q-L13: a named button on Tab; Enter / Space as a click
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr("All Libraries")
                        Accessible.onPressAction: rail.homeRequested(true) // #199
                        activeFocusOnTab: true
                        border.width: activeFocus ? 2 : 0
                        border.color: Theme.accent
                        Keys.onPressed: (e) => {
                            if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space) { rail.homeRequested(true); e.accepted = true }
                        }
                        // one row is selected: the one whose content is on screen (the home page here)
                        readonly property bool highlighted: rail.home
                        Layout.fillWidth: true
                        implicitHeight: 28
                        radius: Theme.radius
                        color: highlighted ? Theme.selectionFill : (hma.containsMouse ? Theme.hoverOverlay : "transparent")
                        Text {
                            anchors.left: parent.left
                            anchors.leftMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("All Libraries")
                            font.pixelSize: Theme.fontBody
                            font.weight: rail.home ? Font.DemiBold : Font.Normal
                            color: Theme.textPrimary
                        }
                        MouseArea { id: hma; anchors.fill: parent; hoverEnabled: true; onClicked: rail.homeRequested(true) }
                    }
                    note: App.libraryCards.length > 0 ? qsTr("%n known", "", App.libraryCards.length) : ""
                    Repeater {
                        model: App.libraryCards
                        delegate: Rectangle {
                            required property var modelData
                            objectName: "libraryRow"
                            // A-Q-L13: a named button on Tab; Enter / Space as a click
                            Accessible.role: Accessible.Button
                            Accessible.name: modelData.name + (modelData.exists ? "" : " " + qsTr("(missing)"))
                            // #199: one press opens it (there is no double press for assistive tools)
                            Accessible.onPressAction: if (modelData.current) rail.homeRequested(false); else if (modelData.exists) rail.cmd.enterLibrary(modelData.folder)
                            activeFocusOnTab: true
                            border.width: activeFocus ? 2 : 0
                            border.color: Theme.accent
                            Keys.onPressed: (e) => {
                                if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space) { if (e.key === Qt.Key_Space) { if (modelData.current) rail.homeRequested(false) } else if (modelData.exists) rail.cmd.enterLibrary(modelData.folder); e.accepted = true }
                            }
                            // the open library is selected while its grid is shown; on the home page it keeps
                            // only its bold name and the dot (one selected row, not two)
                            readonly property bool highlighted: modelData.current && !rail.home
                            Layout.fillWidth: true
                            implicitHeight: 28
                            radius: Theme.radius
                            color: highlighted ? Theme.selectionFill : (ma.containsMouse ? Theme.hoverOverlay : "transparent")
                            Rectangle {
                                objectName: "libraryOpenDot"
                                visible: modelData.current
                                anchors.right: parent.right
                                anchors.rightMargin: 10
                                anchors.verticalCenter: parent.verticalCenter
                                width: 6; height: 6; radius: 3
                                color: Theme.accent
                            }
                            Text {
                                anchors.left: parent.left
                                anchors.leftMargin: 8
                                anchors.right: parent.right
                                anchors.rightMargin: 22
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.name + (modelData.exists ? "" : "  " + qsTr("(missing)"))
                                elide: Text.ElideRight
                                font.pixelSize: Theme.fontBody
                                font.weight: modelData.current ? Font.DemiBold : Font.Normal
                                color: modelData.exists ? Theme.textPrimary : Theme.textTertiary
                            }
                            MouseArea {
                                id: ma
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: if (modelData.current) rail.homeRequested(false)
                                onDoubleClicked: if (modelData.exists) rail.cmd.enterLibrary(modelData.folder)
                            }
                        }
                    }
                    Text {
                        visible: App.libraryCards.length === 0
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: qsTr("No libraries yet.")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textTertiary
                    }
                }
                // U020: the open library's folders (references; clicking one shows only its scans)
                Section {
                    visible: App.isLibrary
                    title: qsTr("Folders")
                    sectionKey: "libraryLeft.folders"
                    note: App.isLibrary ? qsTr("%1 scans · %2 prints").arg(App.counts.scans).arg(App.counts.prints) : ""
                    Repeater {
                        model: App.isLibrary ? [{ path: "", name: qsTr("All folders"), scans: App.counts.scans, exists: true }].concat(App.libraryFolders()) : []
                        delegate: Rectangle {
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: 26
                            radius: Theme.radius
                            objectName: "libraryFolderRow"
                            // A-Q-L13: a named button on Tab; Enter / Space as a click
                            Accessible.role: Accessible.Button
                            Accessible.name: modelData.name
                            Accessible.onPressAction: { App.setLibraryView("folder", modelData.path); rail.homeRequested(false) }
                            activeFocusOnTab: true
                            border.width: activeFocus ? 2 : 0
                            border.color: Theme.accent
                            Keys.onPressed: (e) => {
                                if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space) { App.setLibraryView("folder", modelData.path); rail.homeRequested(false); e.accepted = true }
                            }
                            readonly property bool highlighted: !rail.home && App.libraryView.folder === modelData.path
                            color: highlighted ? Theme.selectionFill : (fma.containsMouse ? Theme.hoverOverlay : "transparent")
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.name + (modelData.exists ? "" : "  " + qsTr("(missing)"))
                                    elide: Text.ElideMiddle
                                    font.pixelSize: Theme.fontBody
                                    color: modelData.exists ? Theme.textPrimary : Theme.textTertiary
                                }
                                Text { text: String(modelData.scans); font.pixelSize: Theme.fontCaption; color: Theme.textTertiary }
                            }
                            MouseArea {
                                id: fma
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: { App.setLibraryView("folder", modelData.path); rail.homeRequested(false) }
                            }
                        }
                    }
                }
                Section {
                    title: qsTr("Manage")
                    sectionKey: "libraryLeft.manage"
                    FkButton { Layout.fillWidth: true; text: qsTr("New Library…"); onClicked: rail.cmd.newLibrary() }
                    FkButton { Layout.fillWidth: true; text: qsTr("Open Library…"); onClicked: rail.cmd.openLibrary() }
                    FkButton { Layout.fillWidth: true; text: qsTr("Import Project…"); onClicked: rail.cmd.importProjectAsLibrary() }
                    // UX-06 part 2 (U021): project files (Q3: they keep opening directly) are managed here too
                    FkButton { objectName: "libraryOpenProject"; Layout.fillWidth: true; text: qsTr("Open Project…"); onClicked: rail.cmd.openProject() }
                    FkButton { objectName: "libraryNewProject"; Layout.fillWidth: true; text: qsTr("New Project"); onClicked: rail.cmd.newProjectToEdit() }
                }
            }
        }
        // U020: import and export at the bottom (the requirement's place)
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.lineSection; visible: App.isLibrary }
        RowLayout {
            visible: App.isLibrary
            Layout.fillWidth: true
            Layout.margins: 10
            spacing: 6
            FkButton {
                objectName: "libraryImport"
                Layout.fillWidth: true
                text: qsTr("Import…"); iconName: "import"
                enabled: !App.readOnly
                onClicked: rail.cmd.importScans()
            }
            FkButton {
                objectName: "libraryExport"
                Layout.fillWidth: true
                text: qsTr("Export…"); iconName: "export"
                enabled: rail.Window.window ? rail.Window.window.chosenPrints.length > 0 : false
                onClicked: rail.cmd.exportImageAreas()
            }
        }
    }
}
