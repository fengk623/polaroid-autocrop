// Filmstrip (148): one cell per print, status badges derived from the project (CONTRACT §3, ui-ref §4.9).
// F17 U035b (pro-polish §4.8): the same strip under the Library single view (`library: true`: the library's
// filtered list, following and setting the shown print); cell states as the grid's (§4.6: rest / hover /
// selected + 1 px border / current + 2 px accent ring with a 1 px dark gap around the thumbnail); stars and
// the colour label bar optional (View ▸ Ratings and Labels in Filmstrip, `filmstripRatings`); the height
// drags at the top hairline between 96 and 200 px (`filmstripHeight`, persisted).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: strip
    required property var cmd
    property var canvas: null
    property bool library: false
    property string currentId: ""       // library: the print the single view shows
    signal cellActivated(string id)     // library: a click chose a print (the single view takes the keys back)
    signal openRequested(string id, string kind) // library: double-click opens it
    color: Theme.surfacePanel

    // W-4 (#74): after a jump far along the strip (Home / End) the cells there take their widths as their
    // thumbnails arrive; for a moment the current one is kept wholly in view (End showed the last print cut off).
    // Only then: repositioning on every width change scrolled the strip during ordinary scan switches.
    property bool following: false
    // Any cell before it widening moves it too, and slow machines (Windows CI) take longer than 1.5 s: while
    // widths keep changing it keeps following, for at most 6 s.
    function revealCurrent() {
        following = true
        followEnd.restart()
        followCap.restart()
        list.keepCurrentInView()
    }
    function widthsChanged() {
        if (!following) return
        followEnd.restart()
        Qt.callLater(list.keepCurrentInView)
    }
    Timer { id: followEnd; interval: 1500; onTriggered: strip.following = false }
    Timer { id: followCap; interval: 6000; onTriggered: strip.following = false }
    readonly property int minHeight: 96
    readonly property int maxHeight: 200
    function clampHeight(h) { return Math.round(Math.max(minHeight, Math.min(maxHeight, h))) }
    property real dragHeight: -1 // while the top hairline is dragged
    readonly property int stripHeight: dragHeight >= 0 ? clampHeight(dragHeight)
                                                       : clampHeight(App.settings.filmstripHeight || Theme.filmstrip)
    readonly property bool showRatings: App.settings.filmstripRatings !== false
    implicitHeight: stripHeight
    readonly property var stripModel: library ? App.libraryGrid : App.items
    readonly property int count: stripModel ? stripModel.count : 0

    Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: Theme.lineRegion }
    // the top hairline: drag to change the height (96–200 px), stored when released
    MouseArea {
        id: grip
        objectName: strip.library ? "libraryFilmstripGrip" : "filmstripGrip"
        anchors.top: parent.top
        anchors.topMargin: -2
        width: parent.width
        height: 6
        z: 3
        cursorShape: Qt.SizeVerCursor
        preventStealing: true
        property real startY: 0
        property real startH: 0
        onPressed: (m) => { startY = mapToItem(null, m.x, m.y).y; startH = strip.stripHeight; strip.dragHeight = startH }
        onPositionChanged: (m) => { if (pressed) strip.dragHeight = startH + startY - mapToItem(null, m.x, m.y).y }
        onReleased: {
            const h = strip.clampHeight(strip.dragHeight)
            App.setSetting("filmstripHeight", h)
            strip.dragHeight = -1
        }
        onCanceled: strip.dragHeight = -1
    }

    Text {
        visible: strip.count === 0
        anchors.centerIn: parent
        // ST-INT-9: in the library a print is 相纸 (the shared strip used the edit workspace's words)
        text: strip.library ? qsTr("No prints in this list.") : qsTr("Detected prints appear here.")
        font.pixelSize: Theme.fontBody
        color: Theme.textTertiary
    }

    ListView {
        id: list
        objectName: strip.library ? "libraryFilmstripList" : "filmstripList"
        anchors.fill: parent
        anchors.topMargin: 8
        anchors.bottomMargin: 8
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        orientation: ListView.Horizontal
        spacing: 8
        clip: true
        model: strip.stripModel
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.horizontal: ScrollBar { height: 6 }
        // re-read whenever the library list is rebuilt (a sort, a filter): an index is only valid in its order
        currentIndex: strip.library ? (App.libraryView, App.libraryGrid.indexOf(strip.currentId))
                                    : App.items.indexOf(App.currentItemId)
        onCurrentIndexChanged: keepCurrentInView()
        onContentWidthChanged: strip.widthsChanged()
        function keepCurrentInView() { if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain) }
        readonly property real thumbHeight: Math.max(48, height - 24)

        delegate: AbstractButton {
            id: cell
            objectName: strip.library ? "libraryFilmstripCell" : "filmstripCell"
            required property var model
            // the edit list (App.items) and the library list (App.libraryGrid) name their roles apart
            readonly property string itemId: strip.library ? model.entryId : model.itemId
            readonly property string scanId: model.scanId || ""
            readonly property string kind: strip.library ? (model.kind || "print") : "print"
            readonly property string label: (strip.library ? model.title : model.label) || ""
            readonly property string scanName: (strip.library ? model.subtitle : model.scanName) || ""
            readonly property string thumb: model.thumb || ""
            readonly property string confidence: model.confidence || ""
            readonly property string detection: model.detection || ""
            readonly property bool reviewed: model.reviewed === true
            readonly property bool excluded: model.excluded === true
            readonly property bool exported: model.exported === true
            readonly property bool relinked: model.relinked === true
            readonly property bool composited: model.composited === true
            readonly property bool finalExported: model.finalExported === true
            readonly property bool current: model.current === true
            readonly property bool selected: model.selected === true
            readonly property int rating: model.rating || 0 // U033: the library's rating, pick and colour label
            readonly property string pick: model.pick || ""
            readonly property string colorLabel: model.colorLabel || ""
            // audit-perf #3: a project opens its scans when shown; a print's thumbnail asks for its scan
            // only while it is on screen: the edit workspace's views stay alive behind the library (U020)
            Component.onCompleted: if (visible) App.libraryRequestThumb(scanId)
            onVisibleChanged: if (visible) App.libraryRequestThumb(scanId)
            readonly property real th: list.thumbHeight
            onWidthChanged: strip.widthsChanged()
            width: Math.min(th * 1.5, Math.max(th * 0.67, img.implicitWidth > 0 ? img.implicitWidth * th / Math.max(1, img.implicitHeight) : th * 0.8))
            height: list.height
            hoverEnabled: true
            focusPolicy: Qt.TabFocus // M2: a click leaves the keyboard focus (Space pans the canvas)
            Accessible.name: label + " " + scanName
            ToolTip.visible: hovered
            ToolTip.delay: 600
            // W-12c (#70): the library's filmstrip names the review state too, as Edit's does. W-12d (#70, round
            // 4): the library list has no confidence / reviewed roles, so statusText() read every print as
            // "review required"; it carries the Status row's own text (AppController::libraryPrintStatus)
            readonly property string status: strip.library ? (model.status || "") : cmd.statusText(cell)
            readonly property string tipText: label + (scanName.length ? " · " + scanName : "") + (status.length ? "\n" + status : "")
            ToolTip.text: tipText
            function choose(shift, toggle) {
                if (strip.library) {
                    App.librarySelect(itemId, shift, toggle)
                    strip.cellActivated(itemId)
                } else {
                    App.selectItem(itemId, shift, toggle)
                }
            }
            onClicked: choose(false, false) // the keyboard (Tab, then Space); the mouse: below
            // H1: one handler reads the modifiers (a button click and a modifier tap both ran, the plain click first)
            MouseArea {
                anchors.fill: parent
                z: 1
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: (m) => {
                    if (m.button === Qt.RightButton) {
                        if (!cell.selected) cell.choose(false, false) // else the menu is for all selected ones
                        if (!strip.library) ctx.popup()
                        return
                    }
                    cell.choose((m.modifiers & Qt.ShiftModifier) !== 0,
                                (m.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0)
                }
                onDoubleClicked: (m) => {
                    if (m.button !== Qt.LeftButton) return
                    if (strip.library) strip.openRequested(cell.itemId, cell.kind)
                    else if (strip.canvas) strip.canvas.mode = "print"
                }
            }
            FkMenu {
                id: ctx
                objectName: "filmstripMenu"
                function prints() { return cell.selected ? App.selectedItemIds : [cell.itemId] }
                FkMenuItem { objectName: "filmstripReviewItem"; text: cell.reviewed ? qsTr("Unmark reviewed") : qsTr("Mark reviewed"); onTriggered: App.setReviewedWithSelection(cell.itemId, !cell.reviewed) }
                FkMenuItem { text: cell.excluded ? qsTr("Include") : qsTr("Exclude"); onTriggered: App.setExcludedFor(ctx.prints(), !cell.excluded) }
                FkMenuItem { text: qsTr("Reset to detected"); onTriggered: App.resetPrintsToDetected(ctx.prints()) }
                FkMenuItem { text: qsTr("Export image area…"); onTriggered: cmd.exportImageAreas(ctx.prints()) }
            }
            // §4.6 cell states: rest → hover → selected (+1 px border) → current (ring + gap round the thumbnail)
            background: Rectangle {
                objectName: "filmstripCellFill"
                radius: 2
                color: cell.current ? Theme.cellCurrent
                       : cell.selected ? Theme.cellSelected
                       : cell.hovered ? Theme.cellHover : Theme.cellFill
                border.width: cell.selected && !cell.current ? Theme.cellSelectedBorderWidth : 0
                border.color: Theme.cellSelectedBorder
            }
            readonly property int ringOut: Theme.cellCurrentRingWidth + Theme.cellCurrentGapWidth
            contentItem: ColumnLayout {
                spacing: 4
                Item {
                    id: well
                    Layout.fillWidth: true
                    Layout.preferredHeight: cell.th
                    Image {
                        id: img
                        objectName: "filmstripThumb"
                        anchors.fill: parent
                        anchors.margins: cell.ringOut + 1 // room for the current ring and its gap
                        source: cell.thumb
                        fillMode: Image.PreserveAspectFit
                        opacity: cell.excluded || cell.pick === "rejected" ? 0.45 : 1
                        // U038d (audit-perf #5): read and scaled on the image loader thread; the picture stays until the
                        // next revision is ready, and a cell scrolled back into view takes it from the pixmap cache at once
                        asynchronous: true
                        retainWhileLoading: true
                        cache: true
                        // the drawn picture inside the image item (PreserveAspectFit)
                        readonly property real pw: paintedWidth > 0 ? paintedWidth : width
                        readonly property real ph: paintedHeight > 0 ? paintedHeight : height
                        readonly property real px: (width - pw) / 2
                        readonly property real py: (height - ph) / 2
                    }
                    // status icons over a scrim (max 4 + "+n"), on the picture's bottom edge
                    Rectangle {
                        x: img.x + img.px
                        y: img.y + img.py + img.ph - height
                        width: img.pw
                        height: 20
                        gradient: Gradient {
                            GradientStop { position: 0; color: "transparent" }
                            GradientStop { position: 1; color: Theme.scrim }
                        }
                        visible: !strip.library
                        Row {
                            anchors.left: parent.left
                            anchors.leftMargin: 4
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 3
                            spacing: 3
                            Icon { visible: cell.confidence === "low" && !cell.reviewed; name: "warning"; size: 14; color: Theme.overlayLow }
                            Icon { visible: cell.confidence === "medium" && !cell.reviewed; name: "warning"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.reviewed; name: "check"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.detection === "manual"; name: "pencil"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.detection === "template"; name: "grid"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.exported && !cell.relinked; name: "export"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.relinked && !cell.finalExported; name: "link"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.finalExported; name: "checks"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.excluded; name: "excluded"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                        }
                    }
                    Icon { // U033: pick flag, top left of the picture
                        objectName: "cellFlag"
                        visible: cell.pick === "picked" || cell.pick === "rejected"
                        x: img.x + img.px + 3
                        y: img.y + img.py + 3
                        name: cell.pick === "picked" ? "flag" : "reject"
                        size: Theme.iconStatus
                        stroke: 1.4
                        color: cell.pick === "picked" ? Theme.glyphOnScrim : Theme.error
                        fill: cell.pick === "picked" ? Theme.glyphOnScrim : "transparent"
                    }
                    Rectangle { // U033 / §4.8 (c): 3 px colour label bar along the picture's bottom edge (optional)
                        objectName: "filmstripLabelBar"
                        visible: strip.showRatings && cell.colorLabel.length > 0 && cell.colorLabel !== "none"
                        x: img.x + img.px
                        y: img.y + img.py + img.ph - height
                        width: img.pw
                        height: 3
                        color: Theme.labelColors[cell.colorLabel] || "transparent"
                    }
                    // the current print: a 1 px dark gap, then a 2 px accent ring, round the picture itself
                    Rectangle {
                        objectName: "filmstripRingGap"
                        visible: cell.current
                        x: img.x + img.px - Theme.cellCurrentGapWidth
                        y: img.y + img.py - Theme.cellCurrentGapWidth
                        width: img.pw + 2 * Theme.cellCurrentGapWidth
                        height: img.ph + 2 * Theme.cellCurrentGapWidth
                        color: "transparent"
                        border.width: Theme.cellCurrentGapWidth
                        border.color: Theme.cellCurrentGap
                    }
                    Rectangle {
                        objectName: "filmstripRing"
                        visible: cell.current
                        x: img.x + img.px - cell.ringOut
                        y: img.y + img.py - cell.ringOut
                        width: img.pw + 2 * cell.ringOut
                        height: img.ph + 2 * cell.ringOut
                        color: "transparent"
                        border.width: Theme.cellCurrentRingWidth
                        border.color: Theme.cellCurrentRing
                    }
                    Icon { visible: cell.selected && !cell.current; name: "check"; size: 14; anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 3 }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 16
                    Layout.leftMargin: 3
                    Layout.rightMargin: 3
                    spacing: Theme.spacingXs
                    Text {
                        Layout.fillWidth: true
                        text: cell.scanName.length ? cell.label + " · " + cell.scanName : cell.label
                        elide: Text.ElideMiddle
                        font.pixelSize: Theme.fontCaption
                        color: cell.confidence === "low" && !cell.reviewed ? Theme.error : (cell.current ? Theme.textPrimary : Theme.textSecondary)
                    }
                    RatingStars { // U033 / §4.8 (c): icon stars, only the set ones (optional)
                        objectName: "cellRating"
                        visible: strip.showRatings && cell.rating > 0
                        value: cell.rating
                        size: Theme.iconInline
                        showEmpty: false
                    }
                }
            }
        }
    }
    // W-4 (#74): the mouse wheel scrolls the strip — a vertical wheel (a mouse) moves it sideways; a mostly
    // sideways gesture (a trackpad, a tilt wheel) is left to the list itself (its own smooth scrolling)
    MouseArea {
        objectName: strip.library ? "libraryFilmstripWheel" : "filmstripWheel"
        anchors.fill: list
        z: 2
        acceptedButtons: Qt.NoButton // clicks and hover reach the cells
        function scrollBy(dx) {
            const max = Math.max(list.originX, list.originX + list.contentWidth - list.width)
            list.contentX = Math.max(list.originX, Math.min(max, list.contentX + dx))
        }
        onWheel: (w) => {
            const vertical = Math.abs(w.angleDelta.y) > Math.abs(w.angleDelta.x)
            if (!vertical || list.contentWidth <= list.width) { w.accepted = false; return }
            const step = w.pixelDelta.y !== 0 ? -w.pixelDelta.y : -w.angleDelta.y / 120 * list.thumbHeight
            scrollBy(step)
            w.accepted = true
        }
    }
}
