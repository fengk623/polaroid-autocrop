// Theme tokens v2 — values from docs/ui-reference.md §4 (each token names its row) and
// docs/design/pro-polish-spec.md §3. No literal colours or font sizes elsewhere in the views:
// tools/check-repo.py fails on them (PRD F17 A2). Chrome greys have zero chroma; colour in the chrome means
// state (accent = current/focus, error/warning, label colours = user labels), never decoration.
pragma Singleton
import QtQuick

QtObject {
    id: t
    // "dark" | "light" — set from App.settings.theme (with "system" resolved in Main.qml)
    property bool dark: true

    // §4.2 surfaces and lines (zero chroma)
    readonly property color lineRegion: dark ? "#141414" : "#B8B8B8"
    readonly property color lineSection: dark ? "#3A3A3A" : "#D2D2D2"
    readonly property color surfaceWell: dark ? "#1E1E1E" : "#D6D6D6"
    readonly property color surfaceGrid: dark ? "#202020" : "#D0D0D0"
    readonly property color surfacePanel: dark ? "#2A2A2A" : "#E8E8E8"
    readonly property color surfacePanelHeader: dark ? "#303030" : "#DFDFDF"
    // §4.2 canvas surround: default, and the user's choices (the selector is a later unit; same list in both themes)
    readonly property color surfaceCanvas: dark ? "#4D4D4D" : "#8C8C8C"
    readonly property var surfaceCanvasChoices: ["#000000", "#262626", "#4D4D4D", "#777777", "#B3B3B3"]
    // §4.9 (U038c) the setting App.settings.canvasSurround (edit canvas; the library single view reuses it):
    // key → colour; "medium" is the theme's own default (surfaceCanvas), the others are fixed greys
    readonly property var surroundKeys: ["black", "dark", "medium", "middle", "light"]
    // in menu order, for the canvas context menu, View ▸ Canvas Surround and Settings
    readonly property var surroundChoices: [
        { text: qsTr("Black"), value: "black" },
        { text: qsTr("Dark Gray"), value: "dark" },
        { text: qsTr("Medium Gray (default)"), value: "medium" },
        { text: qsTr("Middle Gray (18 %)"), value: "middle" },
        { text: qsTr("Light Gray"), value: "light" }]
    // F12 (U066): names of the working color spaces and of how untagged scans are read
    function workingSpaceName(id) {
        return id === "srgb" ? "sRGB" : id === "display_p3" ? "Display P3" : id === "adobe_rgb" ? "Adobe RGB (1998)"
             : id === "prophoto" ? "ProPhoto RGB" : qsTr("follow the scan")
    }
    // Sentences joined with a space: Chinese and Japanese ones have none after their full stop
    function sentences(text) {
        return text.replace(/([。！？；]) +/g, "$1")
    }
    function readAsName(id) {
        return id === "none" ? qsTr("no profile") : workingSpaceName(id || "srgb")
    }
    function surroundColor(key) {
        const i = surroundKeys.indexOf(key)
        return i < 0 || surroundKeys[i] === "medium" ? surfaceCanvas : surfaceCanvasChoices[i]
    }

    // §4.2 cells (grid and filmstrip): rest, hover, selected, current (ring + gap keep it visible on white frames)
    readonly property color cellFill: dark ? "#2C2C2C" : "#E2E2E2"
    readonly property color cellHover: dark ? "#343434" : "#D9D9D9"
    readonly property color cellSelected: dark ? "#3C3C3C" : "#CBCBCB"
    readonly property color cellSelectedBorder: dark ? "#8A8A8A" : "#6E6E6E"
    readonly property color cellCurrent: dark ? "#444444" : "#BDBDBD"
    readonly property color cellCurrentRing: accent
    readonly property color cellCurrentGap: dark ? "#101010" : "#FFFFFF" // light: the dark teal ring already stands out from a white frame; a dark gap failed the 3:1 ring contrast (U030)
    readonly property int cellSelectedBorderWidth: 1
    readonly property int cellCurrentRingWidth: 2
    readonly property int cellCurrentGapWidth: 1

    // §4.2 controls and lists
    readonly property color controlFill: dark ? "#383838" : "#FFFFFF"
    readonly property color controlHover: dark ? "#404040" : "#F2F2F2"
    readonly property color controlStroke: dark ? "transparent" : "#BDBDBD"
    readonly property color selectionFill: dark ? "#2D4644" : "#CCDDDB"
    readonly property color hoverOverlay: Qt.rgba(textPrimary.r, textPrimary.g, textPrimary.b, 0.06)
    readonly property color pressedOverlay: Qt.rgba(textPrimary.r, textPrimary.g, textPrimary.b, 0.12)

    // §4.2 text levels (≥ 4.5:1 on the surfaces they are used on; self-test "U030 contrast")
    readonly property color textPrimary: dark ? "#EDEDED" : "#1C1C1C"
    readonly property color textSecondary: dark ? "#B4B4B4" : "#474747"
    readonly property color textTertiary: dark ? "#A2A2A2" : "#595959"
    readonly property real disabledOpacity: 0.38

    // §4.2 state colours
    readonly property color accent: dark ? "#35B5A8" : "#0B6F66"
    readonly property color textOnAccent: dark ? "#0B1A19" : "#FFFFFF"
    readonly property color focusRing: accent
    // ST-U042-2: the edge of an unchecked check box, ≥ 3:1 on panels and headers (WCAG 1.4.11)
    readonly property color checkStroke: dark ? "#808080" : "#767676"
    readonly property int focusRingWidth: 2
    readonly property int focusRingOffset: 1
    readonly property color error: dark ? "#FF8E80" : "#B3261E"
    readonly property color warning: dark ? "#F2C744" : "#7F5C00"
    // owner 2026-12-18: the "no prints found" triangle on a scan thumbnail, the same in both appearances
    readonly property color warningBadgeFill: "#F2C744"
    readonly property color warningBadgeEdge: "#7F5C00"
    readonly property color warningBadgeMark: "#1A1A1A"

    // §4.2 rating and labels (label hues kept apart from the overlay colours below)
    readonly property color ratingStarFilled: dark ? "#D6D6D6" : "#3A3A3A"
    readonly property color ratingStarEmpty: dark ? "#7A7A7A" : "#808080"
    readonly property color labelRed: dark ? "#E5484D" : "#E1282E"
    readonly property color labelYellow: dark ? "#E8C547" : "#977A13"
    readonly property color labelGreen: dark ? "#46B96A" : "#368E52"
    readonly property color labelBlue: dark ? "#4C8DF6" : "#2776F4"
    readonly property color labelPurple: dark ? "#A36EF2" : "#8A47EF"
    readonly property real labelTint: 0.18 // label colour over cellFill for the optional cell tint
    // colour label value (catalog: "red" … "purple") → its token
    readonly property var labelColors: ({ "red": labelRed, "yellow": labelYellow, "green": labelGreen,
                                          "blue": labelBlue, "purple": labelPurple })

    // §4.2 over images
    readonly property color badgeFill: Qt.rgba(surfacePanel.r, surfacePanel.g, surfacePanel.b, 0.85)
    readonly property color scrim: Qt.rgba(0, 0, 0, 0.55) // gradient end under the status icons of a thumbnail
    readonly property color glyphOnScrim: "#FFFFFF" // status icons on the scrim (§4.9: white)
    readonly property color modalDim: Qt.rgba(0, 0, 0, 0.45) // behind modal dialogs

    // CONTRACT-ui-core §4 overlay colours (normative; the canvas draws them in C++)
    readonly property color overlayOuter: "#3D8BFF"
    readonly property color overlayInner: "#F2C744"
    readonly property color overlayManual: "#FF8A3D"
    readonly property color overlayLow: "#FF4D4D"
    readonly property color overlayRelinked: "#38C172"

    // §4.1 regions
    readonly property int railHeader: 40
    readonly property int topBar: 40
    readonly property int filmstrip: 148
    readonly property int leftRailDefault: 254
    readonly property int leftRailMin: 232
    readonly property int leftRailMax: 380
    readonly property int rightRailDefault: 300
    readonly property int rightRailMin: 280
    readonly property int rightRailMax: 420
    readonly property int minWindowW: 1100
    readonly property int minWindowH: 640     // M15: 1920×1080 at 150 % = 1280×720 logical, ≈ 640 client px under the taskbar and title bar
    readonly property int edgeStrip: 8        // §4.1 Edge strips (UX-10): drawn width
    readonly property int edgeStripReach: 6   // §4.1 Edge strips: extra hit area over a neighbour's empty inset
    readonly property int centreMin: 520      // §4.1 Canvas: the rails narrow (to their minimums) to keep this (UX-06)
    // pro-polish §4.2 / §4.7 (U034) library bar, grid cells, single view
    readonly property int libraryBar: 36
    readonly property int thumbSizeMin: 100
    readonly property int thumbSizeMax: 320
    readonly property int thumbSizeDefault: 176
    readonly property int cellCaption: 21     // §4.6 (U034b): a grid cell's 18 px footer + 3 px label bar under its square picture area
    readonly property int loupeInset: 24      // the single view's picture at fit keeps this from the edges
    readonly property int loupeChevronW: 40   // edge chevrons' hit area
    readonly property int loupeChevronH: 64

    // §4.3 type scale (never below 11 px: Chinese glyphs)
    readonly property int fontCaption: 11
    readonly property int fontBadge: 11
    readonly property int fontBody: 12
    readonly property int fontSectionTitle: 12
    readonly property int fontRailTitle: 13
    readonly property int fontWorkspace: 13
    readonly property int fontCardTitle: 13
    readonly property int fontDialogTitle: 15
    readonly property int fontHud: 15
    readonly property int fontPageTitle: 20
    readonly property int fontRatingGlyph: 20 // text stars in the info panel (until icon-drawn stars replace them)
    readonly property int fontDisplay: 40

    // §4.4 spacing scale
    readonly property int spacing2xs: 2
    readonly property int spacingXs: 4
    readonly property int spacingSm: 6
    readonly property int spacingMd: 8
    readonly property int spacingLg: 12
    readonly property int spacingXl: 16
    readonly property int spacing2xl: 24
    readonly property int spacing3xl: 32

    // §4.4 radius scale
    readonly property int radiusRegion: 0
    readonly property int radiusCell: 2
    readonly property int radiusControl: 4
    readonly property int radiusCard: 6 // dialogs, toasts, home cards

    // §4.4 icon sizes
    readonly property int iconInline: 12
    readonly property int iconStatus: 14
    readonly property int iconButton: 16
    readonly property int iconTool: 18
    readonly property int iconEmpty: 40

    // §4.4 controls
    readonly property int hit: 28
    readonly property int sectionHeader: 28
    readonly property int rowInset: 12
    readonly property int controlH: 24
    readonly property int rowPitch: 28
    readonly property int numFieldW: 64
    readonly property int comboMinW: 120
    readonly property int buttonH: 28
    readonly property int listRow: 26
    readonly property int badgeH: 20
    readonly property int chipH: 20

    // v1 names kept as aliases
    readonly property int radius: radiusControl
    readonly property int padding: spacingLg
    readonly property int gap: spacingXs
    readonly property int clusterGap: spacingXl
    readonly property int toolGlyph: iconTool
}
