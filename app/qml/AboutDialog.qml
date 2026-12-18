import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

FkDialog {
    id: d
    title: qsTr("About FrameKeeper")
    contentItem: ColumnLayout {
        spacing: 8
        Image { source: "qrc:/qt/qml/FrameKeeper/resources/icon.png"; sourceSize.width: 64; sourceSize.height: 64; Layout.alignment: Qt.AlignHCenter }
        Text { Layout.alignment: Qt.AlignHCenter; text: "FrameKeeper " + App.version; font.pixelSize: Theme.fontDialogTitle; font.weight: Font.DemiBold; color: Theme.textPrimary }
        // build provenance (FK-014): the exact source of this binary; selectable so it can be copied into reports
        TextEdit {
            Layout.alignment: Qt.AlignHCenter
            readOnly: true
            selectByMouse: true
            font.pixelSize: Theme.fontCaption
            color: Theme.textSecondary
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Commit %1").arg(App.buildCommit) + "\n" + qsTr("Build %1").arg(App.buildId)
        }
        // FK-011: what the canvas converts to (the window's monitor), for checking colour reports
        Text {
            objectName: "aboutDisplayProfile"
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: Theme.fontCaption
            color: Theme.textTertiary
            text: qsTr("Display profile: %1").arg(App.displayProfileName)
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: Theme.fontBody
            color: Theme.textSecondary
            text: qsTr("Finds instant prints in flatbed scans, exports the image area for grading, and puts the graded image back into the real scanned frame.")
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: Theme.fontCaption
            color: Theme.textTertiary
            text: qsTr("Free software under the GNU GPL version 3 (GPL-3.0-only), with no warranty. Uses Qt (LGPL-3.0), LibRaw (LGPL-2.1), libtiff, libpng, libjpeg-turbo, libwebp, zlib, Little CMS and nlohmann/json — see THIRD-PARTY-LICENSES. Not affiliated with Polaroid or Fujifilm.")
        }
        Text {
            objectName: "aboutLink"
            Layout.alignment: Qt.AlignHCenter
            text: "<a href='https://github.com/fengk623/polaroid-autocrop'>github.com/fengk623/polaroid-autocrop</a>"
            font.pixelSize: Theme.fontCaption
            color: Theme.accent
            linkColor: Theme.accent
            onLinkActivated: (l) => Qt.openUrlExternally(l)
            // A-Q-L14: a pointing hand over the link
            HoverHandler { cursorShape: parent.hoveredLink.length > 0 ? Qt.PointingHandCursor : Qt.ArrowCursor }
        }
        FkButtonRow {
            Layout.fillWidth: true
            dialog: d
            showCancel: false
            primaryText: qsTr("OK")
            onAccepted: d.close()
        }
    }
}
