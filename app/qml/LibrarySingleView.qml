// F17 A17–A19 (U034, pro-polish §4.7): the library's single view as a loupe. The picture sits on the image
// surround (Settings ▸ canvas surround, shared with the edit canvas). Z or a click toggles Fit ↔ 100 % about
// the pointer (100 % = one scan pixel per device pixel); Space held shows 100 % for as long as it is held; a
// drag pans at 100 %. At 100 % the shown part is read at full resolution off the UI thread (one patch,
// libraryRequestDetail) while the preview stays under it. Edge chevrons appear on hover; I cycles the info
// overlay Off → basic → extended, and a new print shows the basic overlay for 1.5 s while it is Off.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: sv
    objectName: "librarySingle"
    required property string currentId
    required property bool scansList
    required property int rev
    required property bool typing // the window's typing guard (single-key shortcuts)
    signal stepRequested(int delta)
    signal openRequested()

    // the surround chosen for the image (U038c's canvasSurround; the theme's default until that is set)
    readonly property color surround: typeof Theme.surroundColor === "function"
                                      ? Theme.surroundColor(App.settings.canvasSurround) : Theme.surfaceCanvas
    color: surround

    readonly property int index: { App.libraryView; return App.libraryGrid.indexOf(currentId) }
    readonly property int count: App.libraryGrid.count
    readonly property var info: { rev; App.libraryView; return currentId.length ? App.libraryLoupe(currentId) : ({}) }
    readonly property real pw: info.width || 0
    readonly property real ph: info.height || 0
    readonly property real dpr: Screen.devicePixelRatio > 0 ? Screen.devicePixelRatio : 1

    // ---- zoom: fit or 100 %, and the pan at 100 % (offset of the picture's centre from the stage's)
    property bool zoomed: false
    property bool spaceHeld: false
    readonly property bool full: zoomed || spaceHeld
    readonly property real fitScale: pw > 0 && ph > 0
                                     ? Math.max(0.01, Math.min((stage.width - 2 * Theme.loupeInset) / pw,
                                                               (stage.height - 2 * Theme.loupeInset) / ph)) : 1
    readonly property real fullScale: 1 / dpr
    readonly property real scale: full ? fullScale : fitScale
    readonly property real zoomPercent: scale * dpr * 100
    property real panX: 0
    property real panY: 0
    property point pointer: Qt.point(-1, -1) // last pointer position over the stage (-1: not over it)

    /// The pan that keeps the picture point under `p` (stage coordinates) under it at scale `to`.
    function panAbout(p, to) {
        const from = sv.scale
        const qx = (p.x - picture.x) / from, qy = (p.y - picture.y) / from
        const w = pw * to, h = ph * to
        const maxX = Math.max(0, (w - stage.width) / 2), maxY = Math.max(0, (h - stage.height) / 2)
        return Qt.point(Math.max(-maxX, Math.min(maxX, p.x - qx * to - (stage.width - w) / 2)),
                        Math.max(-maxY, Math.min(maxY, p.y - qy * to - (stage.height - h) / 2)))
    }
    function anchorPoint(p) {
        return p && p.x >= 0 ? p : (pointer.x >= 0 ? pointer : Qt.point(stage.width / 2, stage.height / 2))
    }
    /// Fit ↔ 100 % (Z, a click) about `p`, or about the pointer / the middle.
    function toggleZoom(p) {
        if (pw <= 0) return
        const a = anchorPoint(p)
        if (!zoomed && !spaceHeld) {
            const n = panAbout(a, fullScale)
            panX = n.x; panY = n.y
            zoomed = true
        } else {
            zoomed = false
            spaceHeld = false
            panX = 0; panY = 0
        }
    }
    /// Space held: 100 % about the pointer for as long as it is held.
    function hold(on) {
        if (pw <= 0) return
        if (on && !full) {
            const n = panAbout(anchorPoint(null), fullScale)
            panX = n.x; panY = n.y
            spaceHeld = true
        } else if (!on && spaceHeld) {
            spaceHeld = false
            if (!zoomed) { panX = 0; panY = 0 }
        }
    }
    function clampPan() {
        const maxX = Math.max(0, (picture.width - stage.width) / 2), maxY = Math.max(0, (picture.height - stage.height) / 2)
        panX = Math.max(-maxX, Math.min(maxX, panX))
        panY = Math.max(-maxY, Math.min(maxY, panY))
    }

    // ---- the full-resolution patch at 100 %
    property rect detailRect: Qt.rect(0, 0, 0, 0)
    property string detailSource: ""
    property bool detailPending: false
    function releaseDetail() {
        detailTimer.stop()
        if (detailSource.length || detailPending) App.libraryReleaseDetail()
        detailSource = ""
        detailPending = false
    }
    function requestDetail() {
        if (!full || !visible || currentId.length === 0 || (info.proxyScale || 1) <= 1) return
        const x0 = Math.max(0, -picture.x / scale), y0 = Math.max(0, -picture.y / scale)
        const x1 = Math.min(pw, (stage.width - picture.x) / scale), y1 = Math.min(ph, (stage.height - picture.y) / scale)
        if (x1 <= x0 || y1 <= y0) return
        detailPending = true
        App.libraryRequestDetail(currentId, Math.floor(x0), Math.floor(y0), Math.ceil(x1 - x0), Math.ceil(y1 - y0))
    }
    Timer { id: detailTimer; interval: 150; onTriggered: sv.requestDetail() }
    onFullChanged: if (full) detailTimer.restart(); else releaseDetail()
    onPanXChanged: if (full) detailTimer.restart()
    onPanYChanged: if (full) detailTimer.restart()
    onWidthChanged: { clampPan(); if (full) detailTimer.restart() }
    onHeightChanged: { clampPan(); if (full) detailTimer.restart() }
    onCurrentIdChanged: {
        releaseDetail()
        panX = 0; panY = 0
        if (full) detailTimer.restart()
        if (App.settings.loupeInfo === 0 && currentId.length) { briefInfo = true; briefTimer.restart() }
    }
    onVisibleChanged: if (!visible) { releaseDetail(); zoomed = false; spaceHeld = false; panX = 0; panY = 0 }
    Connections {
        target: App
        function onLibraryDetailReady(id, x, y, w, h, gen) {
            if (id !== sv.currentId || !sv.full) return
            sv.detailRect = Qt.rect(x, y, w, h)
            sv.detailSource = "image://fk/loupe/" + id + "?" + gen
            sv.detailPending = false
        }
    }

    // ---- info overlay: 0 off, 1 basic, 2 extended (persisted); basic shown briefly on a new print while off
    readonly property int infoLevel: App.settings.loupeInfo || 0
    property bool briefInfo: false
    readonly property bool infoShown: currentId.length > 0 && (infoLevel > 0 || briefInfo)
    function cycleInfo() {
        briefTimer.stop()
        briefInfo = false
        App.setSetting("loupeInfo", (infoLevel + 1) % 3)
    }
    Timer { id: briefTimer; objectName: "loupeBriefTimer"; interval: 1500; onTriggered: sv.briefInfo = false }

    Shortcut { sequence: "Z"; enabled: sv.visible && !sv.typing; onActivated: sv.toggleZoom(null) }
    Shortcut { sequence: "I"; enabled: sv.visible && !sv.typing; onActivated: sv.cycleInfo() }
    Keys.onLeftPressed: sv.stepRequested(-1)
    Keys.onRightPressed: sv.stepRequested(1)
    Keys.onReturnPressed: sv.openRequested()
    Keys.onPressed: (e) => {
        if (e.key !== Qt.Key_Space) return
        if (!e.isAutoRepeat) sv.hold(true)
        e.accepted = true
    }
    Keys.onReleased: (e) => {
        if (e.key !== Qt.Key_Space) return
        if (!e.isAutoRepeat) sv.hold(false)
        e.accepted = true
    }

    HoverHandler { id: hover }

    Item {
        id: stage
        objectName: "loupeStage"
        anchors.fill: parent
        clip: true
        Item {
            id: picture
            objectName: "loupePicture"
            width: sv.pw * sv.scale
            height: sv.ph * sv.scale
            x: Math.round((stage.width - width) / 2 + sv.panX)
            y: Math.round((stage.height - height) / 2 + sv.panY)
            Image {
                id: base
                objectName: "loupeImage"
                anchors.fill: parent
                fillMode: Image.Stretch
                asynchronous: true
                cache: false
                smooth: true
                source: sv.currentId.length === 0 ? ""
                        : sv.scansList ? "image://fk/scanview/" + sv.currentId + "?" + sv.rev
                        : "image://fk/print/" + sv.currentId + "?" + sv.rev
            }
            Image {
                objectName: "loupeDetail"
                visible: sv.full && sv.detailSource.length > 0
                x: sv.detailRect.x * sv.scale
                y: sv.detailRect.y * sv.scale
                width: sv.detailRect.width * sv.scale
                height: sv.detailRect.height * sv.scale
                fillMode: Image.Stretch
                asynchronous: true
                cache: false
                smooth: false
                source: sv.detailSource
            }
        }
        MouseArea {
            id: ma
            anchors.fill: parent
            enabled: sv.currentId.length > 0
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton
            cursorShape: sv.full ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.PointingHandCursor
            property point start
            property point startPan
            property bool moved: false
            onPositionChanged: (m) => {
                sv.pointer = Qt.point(m.x, m.y)
                if (!pressed || !sv.full) return
                if (!moved && Math.abs(m.x - start.x) + Math.abs(m.y - start.y) < 4) return
                moved = true
                sv.panX = startPan.x + m.x - start.x
                sv.panY = startPan.y + m.y - start.y
                sv.clampPan()
            }
            onPressed: (m) => {
                sv.forceActiveFocus()
                start = Qt.point(m.x, m.y)
                startPan = Qt.point(sv.panX, sv.panY)
                moved = false
            }
            onReleased: (m) => { if (!moved) sv.toggleZoom(Qt.point(m.x, m.y)) }
            onExited: sv.pointer = Qt.point(-1, -1)
            onWheel: (w) => {
                if (!sv.full) { w.accepted = false; return }
                sv.panX += w.angleDelta.x / 2
                sv.panY += w.angleDelta.y / 2
                sv.clampPan()
            }
        }
    }

    // ---- info overlay (top left)
    Rectangle {
        id: infoBox
        objectName: "loupeInfo"
        visible: sv.infoShown
        readonly property int level: sv.infoLevel > 0 ? sv.infoLevel : 1
        x: Theme.spacingLg
        y: Theme.spacingLg
        readonly property real maxTextW: Math.max(80, sv.width - 2 * Theme.spacingLg - 2 * Theme.spacingMd)
        width: infoCol.width + 2 * Theme.spacingMd
        height: infoCol.height + 2 * Theme.spacingSm
        radius: Theme.radiusControl
        color: Theme.badgeFill
        Column {
            id: infoCol
            x: Theme.spacingMd
            y: Theme.spacingSm
            spacing: Theme.spacing2xs
            Row {
                spacing: Theme.spacingSm
                Text {
                    objectName: "loupeInfoBasic"
                    width: Math.min(implicitWidth, infoBox.maxTextW - (labelDot.visible ? labelDot.width + labelName.implicitWidth + 2 * Theme.spacingSm : 0))
                    elide: Text.ElideMiddle
                    text: {
                        const i = sv.info
                        const parts = [i.title || ""]
                        if (i.kind === "print" && i.scanName) parts.push(i.scanName)
                        if (i.pick === "picked") parts.push(qsTr("Picked"))
                        else if (i.pick === "rejected") parts.push(qsTr("Rejected"))
                        return parts.filter((p) => p.length > 0).join("  ·  ")
                    }
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.textPrimary
                }
                RatingStars { // U033: icon-drawn stars, never a ★ glyph (F17 A10)
                    objectName: "loupeInfoStars"
                    visible: (sv.info.rating || 0) > 0
                    y: (parent.height - height) / 2
                    value: sv.info.rating || 0
                    showEmpty: false
                    size: Theme.iconInline
                }
                Rectangle {
                    id: labelDot
                    visible: !!Theme.labelColors[sv.info.colorLabel]
                    y: (parent.height - height) / 2
                    width: 10
                    height: 10
                    radius: 5
                    color: Theme.labelColors[sv.info.colorLabel] || Theme.textTertiary
                }
                Text {
                    id: labelName
                    visible: labelDot.visible
                    text: ({ "red": qsTr("Red"), "yellow": qsTr("Yellow"), "green": qsTr("Green"),
                             "blue": qsTr("Blue"), "purple": qsTr("Purple") })[sv.info.colorLabel] || ""
                    font.pixelSize: Theme.fontCaption
                    color: Theme.textSecondary
                }
            }
            Text {
                objectName: "loupeInfoExtended"
                visible: infoBox.level >= 2
                width: Math.min(implicitWidth, infoBox.maxTextW)
                elide: Text.ElideRight
                text: [sv.pw > 0 ? qsTr("%1 × %2 px").arg(sv.pw).arg(sv.ph) : "", sv.info.dpi || "",
                       sv.info.status || ""].filter((p) => p.length > 0).join("  ·  ")
                font.pixelSize: Theme.fontCaption
                color: Theme.textSecondary
            }
        }
    }

    // ---- loading (top right): the preview being read, or the full-resolution patch at 100 %
    Badge {
        objectName: "loupeLoading"
        visible: sv.currentId.length > 0 && (sv.info.loading === true || base.status === Image.Loading
                                             || (sv.full && sv.detailPending))
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Theme.spacingLg
        text: qsTr("Loading…")
        textColor: Theme.textSecondary
    }

    // ---- zoom and position (bottom)
    Badge {
        objectName: "loupePosition"
        visible: sv.index >= 0
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: Theme.spacingLg
        text: (sv.full ? qsTr("100 %") : qsTr("Fit")) + "  ·  " + qsTr("%1 of %2").arg(sv.index + 1).arg(sv.count)
        textColor: Theme.textSecondary
    }

    // ---- edge chevrons (shown on hover)
    component Chevron: AbstractButton {
        id: chev
        property string iconName
        property string tip
        width: Theme.loupeChevronW
        height: Theme.loupeChevronH
        anchors.verticalCenter: parent.verticalCenter
        hoverEnabled: true
        focusPolicy: Qt.NoFocus
        opacity: hover.hovered && enabled ? 1 : 0
        visible: opacity > 0
        Accessible.name: tip
        ToolTip.visible: hovered
        ToolTip.text: tip
        ToolTip.delay: 600
        background: Rectangle {
            radius: Theme.radiusControl
            color: chev.down ? Theme.surfacePanel : Theme.badgeFill
        }
        contentItem: Item {
            Icon { anchors.centerIn: parent; name: chev.iconName; size: Theme.iconButton; color: Theme.textPrimary }
        }
    }
    Chevron {
        objectName: "loupePrev"
        anchors.left: parent.left
        anchors.leftMargin: Theme.spacingSm
        iconName: "chevronLeft"
        tip: qsTr("Previous (←)")
        enabled: sv.index > 0
        onClicked: sv.stepRequested(-1)
    }
    Chevron {
        objectName: "loupeNext"
        anchors.right: parent.right
        anchors.rightMargin: Theme.spacingSm
        iconName: "chevronRight"
        tip: qsTr("Next (→)")
        enabled: sv.index >= 0 && sv.index < sv.count - 1
        onClicked: sv.stepRequested(1)
    }

    // ---- nothing chosen yet
    EmptyState {
        objectName: "loupeEmpty"
        anchors.centerIn: parent
        visible: sv.currentId.length === 0
        iconName: "single"
        title: sv.scansList ? qsTr("No scan selected") : qsTr("No print selected")
        text: sv.scansList ? qsTr("Select a scan in the grid.") : qsTr("Select a print in the grid.")
        primaryText: qsTr("Show Grid")
        onPrimaryClicked: App.setLibraryView("mode", "grid")
    }
}
