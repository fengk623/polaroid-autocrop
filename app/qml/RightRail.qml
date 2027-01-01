// Right rail "Item": how, for the current print. Tabs Boundaries · Export · Relink (ui-reference §4.10).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import FrameKeeper.Core

Rectangle {
    id: rail
    required property var cmd
    required property var canvas
    color: Theme.surfacePanel
    readonly property var it: App.currentItem
    readonly property var mk: (it && it.mask) ? it.mask : ({}) // UX-08: the current print's mask
    readonly property bool hasItem: it.id !== undefined
    // F17 A9 (spec §4.5): the label column fits the widest label in the current language (+ 8), 84–132; a
    // longer label wraps (FK-009). The list names every FieldRow label of this rail.
    readonly property var labelTexts: [qsTr("Film type"), qsTr("Confidence"), qsTr("Size"), qsTr("Export size"), qsTr("Tilt"), qsTr("Top left"),
        qsTr("Top right"), qsTr("Bottom right"), qsTr("Bottom left"), qsTr("Shape"), qsTr("Print upright"), qsTr("Outward"),
        qsTr("Format"), qsTr("Bit depth"), qsTr("Compression"), qsTr("Quality"), qsTr("Geometry"), qsTr("Folder"),
        qsTr("Profile"), qsTr("Preset"), qsTr("Edge"), qsTr("Feather"), qsTr("Inset"), qsTr("Mode"), qsTr("Unit"),
        qsTr("Top / bottom"), qsTr("Width"), qsTr("Left / right"), qsTr("Ratio"), qsTr("Min margin"), qsTr("Color"), qsTr("Read as")]
    readonly property int widestLabel: {
        let m = 0
        for (const t of labelTexts) m = Math.max(m, labelMetrics.advanceWidth(t))
        return Math.ceil(m)
    }
    readonly property int lw: Math.max(84, Math.min(132, widestLabel + 8))
    FontMetrics { id: labelMetrics; font.pixelSize: Theme.fontBody }

    function reasonText(r) {
        const map = {
            "touching_split": qsTr("touching prints were separated"),
            "touching_neighbour": qsTr("an edge touches a neighbor"),
            "frame_not_visible": qsTr("frame not visible against the background"),
            "low_frame_contrast": qsTr("faint frame edge"),
            "low_contrast": qsTr("low edge contrast"),
            "refine_residual": qsTr("edge not straight everywhere"),
            "size_implausible": qsTr("size matches no film type"),
            "inner_prior_fallback": qsTr("image edge estimated from the film type"),
            "inner_asymmetric": qsTr("image area off-center"),
            "inner_circle_prior": qsTr("round image estimated"),
            "touches_scan_edge": qsTr("touches the scan edge"),
            "print_fills_scan": qsTr("the scan is this print"),
            "film_type_uncertain": qsTr("another film type fits almost as well"),
            "scan_margin_trimmed": qsTr("scanner margin trimmed"),
            "count_mismatch": qsTr("print count differs from expected"),
            "perspective": qsTr("photographed at an angle"),
            "frame_cut_off": qsTr("the card runs out of the photo; only its image area is boxed"),
            "template": qsTr("from template"),
            "template_snap_far": qsTr("template position moved far")
        }
        return map[r] || r
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Item {
            Layout.fillWidth: true
            implicitHeight: Theme.railHeader
            Text {
                id: railTitle
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: rail.hasItem ? qsTr("Item %1").arg(rail.it.label) : qsTr("Item")
                font.pixelSize: Theme.fontRailTitle
                font.weight: Font.DemiBold
                color: Theme.textPrimary
            }
            Text {
                anchors.left: parent.left
                anchors.leftMargin: 12 + railTitle.implicitWidth + 8 // after the title
                anchors.right: steps.left
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                visible: rail.hasItem && width > 24
                text: rail.it.scanName || ""
                elide: Text.ElideMiddle
                font.pixelSize: Theme.fontCaption
                color: Theme.textTertiary
            }
            // UX-06: where this print is in the workflow (one 20 px row of dots, spec §4.5); a click goes to the
            // step
            WorkflowSteps {
                id: steps
                objectName: "workflowSteps"
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                cmd: rail.cmd
                canvas: rail.canvas
            }
        }
        // F17 A9: the tabs span the rail directly under the header
        Segmented {
            objectName: "rightTabs"
            fill: true
            Layout.fillWidth: true
            Layout.leftMargin: Theme.rowInset
            Layout.rightMargin: Theme.rowInset
            Layout.bottomMargin: 8
            value: App.settings.rightTab
            model: [{ text: qsTr("Boundaries"), value: 0 }, { text: qsTr("Export"), value: 1 }, { text: qsTr("Relink"), value: 2 }]
            onActivated: (v) => App.setSetting("rightTab", v)
        }
        Text {
            visible: !rail.hasItem
            Layout.fillWidth: true
            Layout.margins: Theme.rowInset
            wrapMode: Text.WordWrap
            text: qsTr("Select a print in the filmstrip or on the canvas.")
            font.pixelSize: Theme.fontBody
            color: Theme.textTertiary
        }
        Item { visible: !rail.hasItem; Layout.fillHeight: true }
        Flickable {
            id: tabScroll
            visible: rail.hasItem
            Layout.fillWidth: true
            Layout.fillHeight: true
            // L2: the shown tab's height (StackLayout's is the tallest tab's: the others scrolled into blank
            // space), from its top
            contentHeight: stack.currentIndex >= 0 && stack.currentIndex < stack.children.length
                           ? stack.children[stack.currentIndex].implicitHeight : stack.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            StackLayout {
                id: stack
                objectName: "rightTabPages"
                width: rail.width
                height: tabScroll.contentHeight // #173: as tall as the tallest tab, it pulled the rows of the others apart
                currentIndex: App.settings.rightTab
                onCurrentIndexChanged: tabScroll.contentY = 0
                // ---------------- Boundaries ----------------
                ColumnLayout {
                    spacing: 0
                    Section {
                        title: qsTr("Outer")
                        sectionKey: "right.boundaries.outer"
                        note: rail.it.outerSource === "manual" ? qsTr("edited") : (rail.it.outerSource === "template" ? qsTr("template") : qsTr("detected"))
                        resettable: true
                        modified: rail.it.outerSource === "manual" || rail.it.innerSource === "manual"
                        resetTip: qsTr("Reset Outer and Inner to detected")
                        onReset: App.resetToDetected(rail.it.id)
                        FieldRow {
                            label: qsTr("Film type"); labelWidth: rail.lw
                            // values fill the rest of the row and wrap: a fixed-width value would widen the rail (FK-009)
                            Text { Layout.fillWidth: true; wrapMode: Text.Wrap; text: cmd.filmTypeName(rail.it.filmType); font.pixelSize: Theme.fontBody; color: Theme.textPrimary }
                        }
                        FieldRow {
                            label: qsTr("Confidence"); labelWidth: rail.lw
                            Rectangle {
                                width: 10; height: 10; radius: rail.it.confidenceClass === "high" ? 5 : 1
                                rotation: rail.it.confidenceClass === "low" ? 45 : 0
                                color: rail.it.confidenceClass === "high" ? Theme.accent : (rail.it.confidenceClass === "medium" ? Theme.warning : Theme.error)
                            }
                            Text {
                                objectName: "confidenceText"
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                // W-12 wording (#70): a person's review and an automatic acceptance read apart
                                text: (rail.it.confidenceClass === "high" ? qsTr("High") : rail.it.confidenceClass === "medium" ? qsTr("Check recommended") : qsTr("Review required"))
                                      + "  " + Math.round((rail.it.confidence || 0) * 100) + " %"
                                      + (rail.it.reviewed === true ? " · " + qsTr("Reviewed")
                                         // W-12c (#70): an outline edited by hand is no longer the automatic result
                                         : rail.it.outerSource === "manual" || rail.it.innerSource === "manual" ? " · " + qsTr("Edited · not reviewed")
                                         : rail.it.confidenceClass === "high" ? " · " + qsTr("Accepted automatically") : "")
                                font.pixelSize: Theme.fontBody
                                color: Theme.textPrimary
                            }
                        }
                        // Scott 2026-12-18: the review mark sits under the confidence it answers (was in the
                        // collapsed Geometry section); the filmstrip's mark turns into ✓
                        FkCheck {
                            objectName: "reviewedCheck"
                            text: qsTr("Reviewed (checked by me)")
                            checked: rail.it.reviewed === true
                            onToggled: App.setReviewed(rail.it.id, checked)
                            ToolTip.visible: hovered; ToolTip.delay: 600
                            ToolTip.text: qsTr("Mark Reviewed and Go to Next") + "  (" + cmd.mod + "Enter)"
                        }
                        Repeater {
                            model: rail.it.reasons || []
                            Text {
                                required property string modelData
                                visible: modelData !== "count_mismatch" || true
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: "• " + rail.reasonText(modelData)
                                font.pixelSize: Theme.fontCaption
                                color: Theme.textTertiary
                            }
                        }
                        FieldRow {
                            label: qsTr("Size"); labelWidth: rail.lw
                            Text {
                                Layout.fillWidth: true
                                text: (rail.it.outerWidthMm || 0).toFixed(1) + " × " + (rail.it.outerHeightMm || 0).toFixed(1) + " mm"
                                font.pixelSize: Theme.fontBody; font.features: { "tnum": 1 }; color: Theme.textPrimary
                            }
                        }
                        FieldRow {
                            label: ""; labelWidth: rail.lw
                            Text {
                                Layout.fillWidth: true
                                text: Math.round(rail.it.outerWidthPx || 0) + " × " + Math.round(rail.it.outerHeightPx || 0) + " px"
                                font.pixelSize: Theme.fontCaption; font.features: { "tnum": 1 }; color: Theme.textTertiary
                            }
                        }
                        FieldRow {
                            label: qsTr("Tilt"); labelWidth: rail.lw
                            Text { text: (rail.it.angleDeg || 0).toFixed(2) + "°"; font.pixelSize: Theme.fontBody; font.features: { "tnum": 1 }; color: Theme.textPrimary }
                        }
                        // Only where it does something: a print seen straight on has no perspective to correct
                        FkCheck {
                            objectName: "perspectiveCheck"
                            visible: rail.it.perspective === true || (rail.it.perspectiveDeg || 0) >= 1
                            text: qsTr("Correct perspective")
                            checked: rail.it.perspective === true
                            onToggled: App.setPerspective(rail.it.id, checked)
                            ToolTip.visible: hovered; ToolTip.delay: 600
                            ToolTip.text: qsTr("Exports this print as if photographed from straight above. The photo itself is not changed.")
                        }
                        // #153: what the correction makes of this print, before anything is exported
                        Image {
                            objectName: "straightenedPreview"
                            visible: rail.it.perspective === true && status !== Image.Null
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(260, sourceSize.width > 0 ? width * sourceSize.height / sourceSize.width : 200)
                            source: rail.it.straightened || ""
                            fillMode: Image.PreserveAspectFit
                            horizontalAlignment: Image.AlignLeft
                            mipmap: true
                            asynchronous: false
                            retainWhileLoading: true
                            Accessible.role: Accessible.Graphic
                            Accessible.name: qsTr("The print after the correction")
                        }
                        Repeater {
                            model: 4
                            FieldRow {
                                id: cornerRow
                                required property int index
                                // #196: the rows name and place the corners as the canvas shows the scan; the
                                // boundaries stay in file coordinates (RFC-0011 §Whole-scan rotation)
                                readonly property int turns: (App.currentScan.rotation || 0) / 90
                                readonly property int corner: (index - turns + 4) % 4
                                readonly property real scanW: App.currentScan.width || 0
                                readonly property real scanH: App.currentScan.height || 0
                                readonly property real shownX: [pt[0], scanH - pt[1], scanW - pt[0], pt[1]][turns]
                                readonly property real shownY: [pt[1], pt[0], scanH - pt[1], scanW - pt[0]][turns]
                                function moveX(v) {
                                    if (turns % 2 === 0) App.setOuterNumeric(rail.it.id, corner, turns === 0 ? v : scanW - v, pt[1])
                                    else App.setOuterNumeric(rail.it.id, corner, pt[0], turns === 1 ? scanH - v : v)
                                }
                                function moveY(v) {
                                    if (turns % 2 === 0) App.setOuterNumeric(rail.it.id, corner, pt[0], turns === 0 ? v : scanH - v)
                                    else App.setOuterNumeric(rail.it.id, corner, turns === 1 ? v : scanW - v, pt[1])
                                }
                                label: [qsTr("Top left"), qsTr("Top right"), qsTr("Bottom right"), qsTr("Bottom left")][index]
                                labelWidth: rail.lw
                                readonly property var pt: rail.hasItem && rail.it.outer && rail.it.outer.points ? rail.it.outer.points[corner] : [0, 0]
                                // W-6 (#76): as every other value row — double-click the label puts this corner back where
                                // it was detected (one undo step); the dot shows it was moved
                                readonly property var dpt: rail.hasItem && rail.it.detectedOuter && rail.it.detectedOuter.points
                                                           ? rail.it.detectedOuter.points[corner] : null
                                objectName: "cornerRow" + index
                                // #147: the outline of a card that runs out of the photo is an estimate: with the Outer tool only
                                visible: rail.it.outlineEstimated !== true || canvas.tool === "outer"
                                resettable: dpt !== null
                                modified: dpt !== null && (Math.abs(pt[0] - dpt[0]) > 1e-6 || Math.abs(pt[1] - dpt[1]) > 1e-6)
                                onReset: App.resetOuterCorner(rail.it.id, corner)
                                // A23: drag to adjust (the corner moves on release: one undo step), click to type (W-5)
                                NumField { objectName: "cornerX" + index; unit: "x"; decimals: 1; scrubbable: true; value: cornerRow.shownX; onCommitted: (v) => cornerRow.moveX(v) }
                                NumField { objectName: "cornerY" + index; unit: "y"; decimals: 1; scrubbable: true; value: cornerRow.shownY; onCommitted: (v) => cornerRow.moveY(v) }
                            }
                        }
                        RowLayout {
                            spacing: 6
                            FkButton { text: qsTr("Snap to edges"); enabled: rail.it.outlineEstimated !== true; iconName: "snap"; onClicked: App.snapOuter(rail.it.id) }
                            FkButton { text: qsTr("Edit"); iconName: "outer"; onClicked: canvas.tool = "outer" }
                        }
                    }
                    Section {
                        title: qsTr("Inner")
                        sectionKey: "right.boundaries.inner"
                        note: rail.it.innerSource === "manual" ? qsTr("edited") : qsTr("detected")
                        FieldRow {
                            label: qsTr("Shape"); labelWidth: rail.lw
                            Segmented {
                                value: rail.it.inner ? rail.it.inner.kind : "quad"
                                model: [{ text: qsTr("Rectangle"), value: "quad" }, { text: qsTr("Round"), value: "ellipse" }]
                                onActivated: (v) => App.setInnerKind(rail.it.id, v)
                            }
                        }
                        FieldRow {
                            // W-11 remark (#69): the size the image area is exported at (straightened, upright)
                            label: qsTr("Export size"); labelWidth: rail.lw
                            Text { objectName: "innerSizeText"; Layout.fillWidth: true; wrapMode: Text.Wrap; text: (rail.it.innerWidthPx || 0) + " × " + (rail.it.innerHeightPx || 0) + " px"; font.pixelSize: Theme.fontBody; font.features: { "tnum": 1 }; color: Theme.textPrimary }
                        }
                        FkButton { text: qsTr("Edit"); iconName: "inner"; onClicked: canvas.tool = "inner" }
                    }
                    Section {
                        title: qsTr("Geometry")
                        sectionKey: "right.boundaries.geometry"
                        defaultExpanded: false // spec §4.5: the Boundaries tab opens with Outer and Inner
                        FieldRow {
                            label: qsTr("Print upright"); labelWidth: rail.lw
                            ToolBtn { iconName: "rotateLeft"; tip: qsTr("Turn This Print Upright Left"); shortcutText: cmd.mod + "["; onClicked: App.rotateUpright(rail.it.id, -1) }
                            Text { text: (rail.it.upright || 0) + "°"; font.pixelSize: Theme.fontBody; color: Theme.textPrimary; Layout.preferredWidth: 36; horizontalAlignment: Text.AlignHCenter }
                            ToolBtn { iconName: "rotateRight"; tip: qsTr("Turn This Print Upright Right"); shortcutText: cmd.mod + "]"; onClicked: App.rotateUpright(rail.it.id, 1) }
                        }
                        FkCheck { text: qsTr("Exclude from batch"); checked: rail.it.excluded === true; onToggled: App.setExcluded(rail.it.id, checked) }
                    }
                    Section {
                        title: qsTr("Safety margin")
                        sectionKey: "right.boundaries.safetyMargin"
                        defaultExpanded: false
                        note: qsTr("next detection")
                        modified: safetyRow.modified
                        resettable: true
                        resetTip: qsTr("Reset the safety margin")
                        onReset: safetyRow.resetToDefault()
                        FieldRow {
                            id: safetyRow
                            objectName: "safetyMarginRow"
                            label: qsTr("Outward"); labelWidth: rail.lw
                            settingKeys: ["safetyMargin"]
                            NumField { objectName: "safetyMarginField"; unit: "px"; decimals: 1; from: 0; to: 50; step: 0.5; scrubbable: true; value: App.settings.safetyMargin; onCommitted: (v) => App.setSetting("safetyMargin", v) }
                        }
                    }
                }
                // ---------------- Export ----------------
                ColumnLayout {
                    spacing: 0
                    Section {
                        title: qsTr("Export image area")
                        sectionKey: "right.export.imageArea"
                        FieldRow {
                            label: qsTr("Format"); labelWidth: rail.lw
                            FkCombo {
                                Layout.fillWidth: true
                                model: [{ text: "TIFF", value: "tif" }, { text: "PNG", value: "png" }, { text: "JPEG", value: "jpg" }, { text: qsTr("Linear DNG"), value: "dng" }]
                                value: App.settings.exportFormat
                                onPicked: (v) => App.setSetting("exportFormat", v)
                            }
                        }
                        FieldRow {
                            label: qsTr("Bit depth"); labelWidth: rail.lw
                            FkCombo {
                                Layout.fillWidth: true
                                model: [{ text: qsTr("Same as scan"), value: 0 }, { text: qsTr("8-bit"), value: 8 }, { text: qsTr("16-bit"), value: 16 }]
                                value: App.settings.exportBits
                                onPicked: (v) => App.setSetting("exportBits", v)
                            }
                        }
                        FieldRow {
                            visible: App.settings.exportFormat === "tif"
                            label: qsTr("Compression"); labelWidth: rail.lw
                            FkCombo {
                                Layout.fillWidth: true
                                model: [{ text: "LZW", value: "lzw" }, { text: "ZIP", value: "deflate" }, { text: qsTr("None"), value: "none" }]
                                value: App.settings.exportCompression
                                onPicked: (v) => App.setSetting("exportCompression", v)
                            }
                        }
                        FieldRow {
                            visible: App.settings.exportFormat === "jpg"
                            label: qsTr("Quality"); labelWidth: rail.lw
                            settingKeys: ["jpegQuality"]
                            NumField { decimals: 0; from: 50; to: 100; value: App.settings.jpegQuality; onCommitted: (v) => App.setSetting("jpegQuality", Math.round(v)) }
                        }
                        FieldRow {
                            label: qsTr("Geometry"); labelWidth: rail.lw
                            Segmented {
                                objectName: "geometryMode"
                                value: App.settings.geometryMode
                                model: [{ text: qsTr("Straighten"), value: "straighten", tip: qsTr("Rotate the tilt away (Lanczos-3 resampling); the default for the image area") },
                                        { text: qsTr("Pixel crop"), value: "crop", tip: qsTr("Exact scan pixels; no resampling; a tilted print's corners may include frame") }]
                                onActivated: (v) => App.setSetting("geometryMode", v)
                            }
                        }
                        FkCheck { text: qsTr("Apply upright rotation (lossless)"); checked: App.settings.applyUpright; onToggled: App.setSetting("applyUpright", checked) }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: rail.it.frameBitExact ? Theme.textSecondary : Theme.warning
                            text: rail.it.frameBitExact ? qsTr("Pixels stay bit-identical to the scan.")
                                                        : qsTr("Pixels are not bit-identical: %1.").arg(rail.it.notExactReason)
                        }
                        Text {
                            // FK-010 / UX-02: the real output of this print (core plan)
                            readonly property var p: rail.it.exportPlan || ({})
                            visible: p.width !== undefined
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                            text: visible ? qsTr("Output: %1 × %2 px, %3-bit, %4").arg(p.width).arg(p.height).arg(p.bits).arg(p.geometry)
                                            + ((p.notes || []).length ? " · " + p.notes.join(qsTr("; ")) : "") : ""
                        }
                        FieldRow {
                            label: qsTr("Folder"); labelWidth: rail.lw
                            Text {
                                Layout.fillWidth: true
                                text: App.settings.exportFolder || qsTr("next to the scans")
                                elide: Text.ElideMiddle
                                font.pixelSize: Theme.fontCaption
                                color: Theme.textSecondary
                            }
                            FkButton { text: qsTr("Choose…"); onClicked: cmd.chooseExportFolder() }
                        }
                        RowLayout {
                            spacing: 6
                            FkButton { primary: true; text: qsTr("Export this print"); onClicked: cmd.exportImageAreas([rail.it.id]) }
                            FkButton { text: qsTr("Selected (%1)").arg(App.selectedItemIds.length); enabled: App.selectedItemIds.length > 1; onClicked: cmd.exportImageAreas(App.selectedItemIds) }
                        }
                        FkButton { text: qsTr("Export full print with real frame"); onClicked: cmd.exportFullPrints([rail.it.id]) }
                    }
                    Section {
                        title: qsTr("Color")
                        sectionKey: "right.export.colour"
                        FieldRow {
                            label: qsTr("Profile"); labelWidth: rail.lw
                            FkCombo {
                                Layout.fillWidth: true
                                objectName: "exportColorPolicy"
                                // F12 (U066): the working color space by default; any export can differ
                                model: [{ text: qsTr("Working color space (%1)").arg(Theme.workingSpaceName(App.settings.workingSpace)), value: "working" },
                                        { text: qsTr("Keep scan profile"), value: "keep_scan" },
                                        { text: qsTr("Convert to sRGB"), value: "convert_srgb" },
                                        { text: qsTr("Convert to Display P3"), value: "convert_p3" },
                                        { text: qsTr("Convert to Adobe RGB"), value: "convert_adobe" },
                                        { text: qsTr("Convert to ProPhoto RGB"), value: "convert_prophoto" },
                                        { text: qsTr("Untagged (no profile)"), value: "untagged" }]
                                value: App.settings.colorPolicy === "keep" ? "working" : App.settings.colorPolicy
                                onPicked: (v) => App.setSetting("colorPolicy", v)
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                            text: qsTr("Scan profile: %1. Converting happens once, relative colorimetric with black point compensation.").arg(App.currentScan.icc || "")
                        }
                        // F12 (U066): a scan without a profile: how its colors are read (this scan only)
                        FieldRow {
                            visible: App.currentScan.untagged === true
                            label: qsTr("Read as"); labelWidth: rail.lw
                            FkCombo {
                                objectName: "scanColorReadAs"
                                Layout.fillWidth: true
                                model: [{ text: qsTr("Default (%1)").arg(Theme.readAsName(App.settings.untaggedAs)), value: "" },
                                        { text: "sRGB", value: "srgb" },
                                        { text: "Display P3", value: "display_p3" },
                                        { text: "Adobe RGB (1998)", value: "adobe_rgb" },
                                        { text: "ProPhoto RGB", value: "prophoto" },
                                        { text: qsTr("No profile"), value: "none" }]
                                value: App.currentScan.colorReadAs || ""
                                onPicked: (v) => App.setScanColorReadAs(App.currentScan.id, v)
                            }
                        }
                    }
                    Section {
                        title: qsTr("Metadata & privacy")
                        sectionKey: "right.export.metadata"
                        FieldRow {
                            label: qsTr("Preset"); labelWidth: rail.lw
                            FkCombo {
                                Layout.fillWidth: true
                                model: [{ text: qsTr("Keep safe fields"), value: "keep_all_safe" },
                                        { text: qsTr("Remove location"), value: "remove_location" },
                                        { text: qsTr("Remove location and identity"), value: "remove_identity" }]
                                value: App.settings.privacy
                                onPicked: (v) => App.setSetting("privacy", v)
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                            text: App.settings.privacy === "remove_identity" ? qsTr("Removes artist, creator, owner, serial number and computer name. GPS is never copied.")
                                  : qsTr("Scanner make/model, software and dates are kept. GPS is never copied.")
                        }
                        // FK-004: what an export of this scan actually carries, stated explicitly
                        Text {
                            id: writtenList
                            // re-read when the preset, the format or the scan changes
                            readonly property var fields: (App.settings.privacy, App.settings.exportFormat, App.currentScanId, App.currentScan.state, App.privacyPreview())
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textSecondary
                            text: fields.length === 0 ? qsTr("Written: no descriptive fields from the scan.")
                                  : qsTr("Written: %1").arg(fields.map(f => f.name + " “" + f.value + "”" + (f.identity ? " ⚠" : "")).join(" · "))
                        }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                            text: qsTr("Never written: GPS location, camera owner, serial numbers. ⚠ = identifies a person or computer.")
                        }
                    }
                }
                // ---------------- Relink ----------------
                ColumnLayout {
                    spacing: 0
                    Section {
                        title: qsTr("Relink")
                        sectionKey: "right.relink.relink"
                        note: rail.it.relinked ? qsTr("relinked") : (rail.it.edits && rail.it.edits.length ? qsTr("exported") : qsTr("not exported"))
                        Repeater {
                            model: rail.it.edits || []
                            ColumnLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 1
                                Text {
                                    Layout.fillWidth: true
                                    text: qsTr("Version %1 · %2").arg(modelData.version).arg(modelData.format.toUpperCase())
                                    font.pixelSize: Theme.fontBody
                                    color: Theme.textPrimary
                                }
                                Text {
                                    Layout.fillWidth: true
                                    elide: Text.ElideMiddle
                                    text: modelData.relinkedPath ? qsTr("Graded: %1 (by %2)").arg(modelData.relinkedPath).arg(modelData.matchedBy)
                                                                   + (modelData.transformSet && modelData.rotate ? " · " + qsTr("turned %1°, turned back when compositing").arg(modelData.rotate) : "")
                                                                   + (modelData.transformSet && modelData.scaled ? " · " + qsTr("resized, scaled back") : "")
                                          : modelData.path ? qsTr("Exported: %1").arg(modelData.path)
                                          : qsTr("Aligned manually (no export in this project)")
                                    font.pixelSize: Theme.fontCaption
                                    color: modelData.relinkedPath ? Theme.textSecondary : Theme.textTertiary
                                }
                            }
                        }
                        Text {
                            visible: !!(rail.it.relinkCheck && rail.it.relinkCheck.score !== undefined)
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                            text: rail.it.relinkCheck ? qsTr("Content check %1 %").arg(Math.round((rail.it.relinkCheck.score || 0) * 100)) : ""
                        }
                        // FK-009: wraps in a narrow rail instead of widening the tab past the rail (cut buttons)
                        Flow {
                            Layout.fillWidth: true
                            spacing: 6
                            FkButton { text: qsTr("Relink to this print…"); iconName: "relink"; onClicked: cmd.relink(rail.it.id) }
                            FkButton { text: qsTr("Relink graded files…"); onClicked: cmd.relink() }
                        }
                    }
                    Section {
                        title: qsTr("Composite")
                        sectionKey: "right.relink.composite"
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                            text: rail.it.relinked ? qsTr("The graded image replaces only the image area; every frame pixel comes from the original scan.")
                                                   : qsTr("Relink a graded file first.")
                        }
                        RowLayout {
                            spacing: 6
                            FkButton {
                                text: qsTr("Show composite")
                                enabled: rail.it.relinked === true
                                onClicked: { canvas.mode = "composite"; App.requestCompositePreview(rail.it.id) }
                            }
                            FkButton { text: qsTr("Compare"); enabled: rail.it.relinked === true; onClicked: { canvas.mode = "composite"; canvas.compare = true } }
                        }
                    }
                    // UX-08: this print's mask (saved with the print); preview and final output use the same mask
                    Section {
                        title: qsTr("Mask")
                        sectionKey: "right.relink.mask"
                        note: rail.mk.own === false ? qsTr("project setting") : ""
                        FieldRow {
                            label: qsTr("Edge"); labelWidth: rail.lw
                            FkCombo {
                                objectName: "maskModeCombo"
                                Layout.fillWidth: true
                                model: [{ text: qsTr("Soft blend"), value: "feather" },
                                        { text: qsTr("Preserve edge"), value: "preserve_edge" },
                                        { text: qsTr("Hard edge (pixel-exact, for archives)"), value: "hard_edge" }]
                                value: rail.mk.mode || "hard_edge"
                                onPicked: (v) => App.setItemMaskMode(rail.it.id, v)
                            }
                        }
                        FieldRow {
                            visible: (rail.mk.mode || "hard_edge") !== "hard_edge"
                            label: rail.mk.mode === "feather" ? qsTr("Feather") : qsTr("Inset"); labelWidth: rail.lw
                            objectName: "maskWidthRow"
                            // A23: double-click the label = the natural default width (one undo step)
                            resettable: true
                            modified: rail.mk.isDefault === false
                            onReset: App.resetItemMask(rail.it.id)
                            NumField {
                                objectName: "maskWidthField"
                                unit: rail.mk.unit || "px"
                                from: 0; to: rail.mk.unit === "mm" ? 1 : 50
                                step: rail.mk.unit === "mm" ? 0.01 : 0.5
                                decimals: rail.mk.unit === "mm" ? 2 : 1
                                value: rail.mk.width || 0
                                // UX-09: drag left/right to adjust, double-click to type
                                scrubbable: true
                                liveScrub: true
                                onCommitted: (v) => App.setItemMaskWidth(rail.it.id, v)
                                onScrubStarted: App.beginMaskEdit(rail.it.id)
                                onScrubbed: (v) => App.setItemMaskWidthLive(rail.it.id, v)
                                onScrubFinished: (v) => { App.setItemMaskWidthLive(rail.it.id, v); App.endMaskEdit(rail.it.id, true) }
                                onScrubCancelled: App.endMaskEdit(rail.it.id, false)
                            }
                        }
                        Text {
                            visible: (rail.mk.mode || "hard_edge") !== "hard_edge" && rail.mk.unit === "mm"
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: qsTr("≈ %1 px at %2 dpi").arg((rail.mk.px || 0).toFixed(2)).arg(Math.round(rail.mk.dpi || 0))
                            font.pixelSize: Theme.fontCaption; color: Theme.textTertiary
                        }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                            text: rail.mk.mode === "hard_edge" ? qsTr("Every image-area pixel comes from the graded file, every frame pixel from the scan: exact, for archives.")
                                : rail.mk.unit === "px" ? qsTr("This scan has no reliable resolution: the width is in pixels.")
                                : rail.mk.mode === "feather" ? qsTr("The grade fades in over a hair's width inside the image area; the frame is never changed.")
                                : qsTr("A hair's width of the original image is kept along the edge; the frame is never changed.")
                        }
                        Text {
                            objectName: "strongEdgeHint"
                            visible: rail.mk.strongEdgeChange === true
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.warning
                            text: "⚠ " + qsTr("Strong color change at the image edge: check the edge at 100 % and widen the mask or check the alignment if a line shows.")
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 6
                            FkButton {
                                objectName: "maskDefaultButton"
                                text: qsTr("Natural default")
                                enabled: (rail.mk.mode || "hard_edge") !== "hard_edge" && rail.mk.isDefault !== true
                                onClicked: App.resetItemMask(rail.it.id)
                            }
                            FkButton {
                                objectName: "maskApplyButton"
                                visible: App.selectedItemIds.length > 1
                                text: qsTr("Apply to %n selected print(s)", "", App.selectedItemIds.length - 1)
                                onClicked: App.applyMaskToItems(rail.it.id, App.selectedItemIds)
                            }
                        }
                    }
                    Section {
                        title: qsTr("Final output")
                        sectionKey: "right.relink.final"
                        // FK-009: the two choices are too wide beside a label in a 280–300 px rail: label above them
                        Text {
                            text: qsTr("Frame")
                            font.pixelSize: Theme.fontBody
                            color: Theme.textSecondary
                        }
                        Segmented {
                            value: App.settings.finalMode
                            model: [{ text: qsTr("Real scanned frame"), value: "real" }, { text: qsTr("Synthetic frame"), value: "synthetic" }]
                            onActivated: (v) => App.setSetting("finalMode", v)
                        }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                            text: App.settings.finalMode === "real" ? qsTr("Default: the graded image inside the untouched scanned frame.")
                                                                    : qsTr("A generated border around the graded image (no real frame pixels).")
                        }
                        FieldRow {
                            label: qsTr("Format"); labelWidth: rail.lw
                            FkCombo {
                                Layout.fillWidth: true
                                model: [{ text: "TIFF", value: "tif" }, { text: "PNG", value: "png" }, { text: "JPEG", value: "jpg" }]
                                value: App.settings.finalFormat
                                onPicked: (v) => App.setSetting("finalFormat", v)
                            }
                        }
                        ColumnLayout {
                            visible: App.settings.finalMode === "synthetic"
                            Layout.fillWidth: true
                            spacing: 6
                            FieldRow {
                                label: qsTr("Mode"); labelWidth: rail.lw
                                FkCombo {
                                    Layout.fillWidth: true
                                    model: [{ text: qsTr("Four sides"), value: "sides" }, { text: qsTr("Equal width"), value: "equal" }, { text: qsTr("Canvas ratio"), value: "canvas_ratio" }]
                                    value: App.settings.frameMode
                                    onPicked: (v) => App.setSetting("frameMode", v)
                                }
                            }
                            FieldRow {
                                label: qsTr("Unit"); labelWidth: rail.lw
                                Segmented {
                                    value: App.settings.frameUnit
                                    model: [{ text: qsTr("% long edge"), value: "percent" }, { text: "px", value: "px" }]
                                    onActivated: (v) => App.setSetting("frameUnit", v)
                                }
                            }
                            FieldRow {
                                visible: App.settings.frameMode === "sides"
                                label: qsTr("Top / bottom"); labelWidth: rail.lw
                                settingKeys: ["frameTop", "frameBottom"]
                                NumField { decimals: 1; from: 0; to: 5000; scrubbable: true; value: App.settings.frameTop; onCommitted: (v) => App.setSetting("frameTop", v) }
                                NumField { decimals: 1; from: 0; to: 5000; scrubbable: true; value: App.settings.frameBottom; onCommitted: (v) => App.setSetting("frameBottom", v) }
                            }
                            FieldRow {
                                visible: App.settings.frameMode !== "canvas_ratio"
                                label: App.settings.frameMode === "equal" ? qsTr("Width") : qsTr("Left / right")
                                labelWidth: rail.lw
                                settingKeys: App.settings.frameMode === "equal" ? ["frameTop"] : ["frameLeft", "frameRight"]
                                NumField { decimals: 1; from: 0; to: 5000; scrubbable: true; value: App.settings.frameMode === "equal" ? App.settings.frameTop : App.settings.frameLeft
                                           onCommitted: (v) => App.setSetting(App.settings.frameMode === "equal" ? "frameTop" : "frameLeft", v) }
                                NumField { visible: App.settings.frameMode === "sides"; decimals: 1; from: 0; to: 5000; scrubbable: true; value: App.settings.frameRight; onCommitted: (v) => App.setSetting("frameRight", v) }
                            }
                            FieldRow {
                                visible: App.settings.frameMode === "canvas_ratio"
                                label: qsTr("Ratio"); labelWidth: rail.lw
                                FkCombo {
                                    Layout.fillWidth: true
                                    model: [{ text: "4:5", value: "4:5" }, { text: "1:1", value: "1:1" }, { text: "3:4", value: "3:4" }, { text: "2:3", value: "2:3" }, { text: "9:16", value: "9:16" }]
                                    value: App.settings.frameRatioW + ":" + App.settings.frameRatioH
                                    onPicked: (v) => { const p = v.split(":"); App.setSetting("frameRatioW", Number(p[0])); App.setSetting("frameRatioH", Number(p[1])) }
                                }
                            }
                            FieldRow {
                                visible: App.settings.frameMode === "canvas_ratio"
                                label: qsTr("Min margin"); labelWidth: rail.lw
                                settingKeys: ["frameMinMargin"]
                                NumField { decimals: 1; from: 0; to: 5000; scrubbable: true; value: App.settings.frameMinMargin; onCommitted: (v) => App.setSetting("frameMinMargin", v) }
                            }
                            FieldRow {
                                label: qsTr("Color"); labelWidth: rail.lw
                                FkCombo {
                                    Layout.fillWidth: true
                                    model: [{ text: qsTr("Scanned frame color"), value: "scanned" }, { text: qsTr("Custom"), value: "custom" }]
                                    value: App.settings.frameColorSource
                                    onPicked: (v) => App.setSetting("frameColorSource", v)
                                }
                                Rectangle {
                                    visible: App.settings.frameColorSource === "custom"
                                    width: 24; height: 24; radius: Theme.radius
                                    objectName: "frameColorSwatch"
                                    color: App.settings.frameColor
                                    border.color: activeFocus ? Theme.accent : Theme.lineSection
                                    border.width: activeFocus ? 2 : 1
                                    // A-Q-L13: a named button on Tab; Enter / Space open the colour dialog
                                    Accessible.role: Accessible.Button
                                    Accessible.name: qsTr("Frame color")
                                    Accessible.onPressAction: colorDialog.open() // #199
                                    activeFocusOnTab: true
                                    Keys.onPressed: (e) => {
                                        if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space) { colorDialog.open(); e.accepted = true }
                                    }
                                    TapHandler { onTapped: colorDialog.open() }
                                }
                            }
                            ColorDialog {
                                id: colorDialog
                                selectedColor: App.settings.frameColor
                                onAccepted: App.setSetting("frameColor", selectedColor.toString())
                            }
                        }
                        RowLayout {
                            spacing: 6
                            FkButton { primary: true; text: qsTr("Export final"); enabled: rail.it.relinked === true; onClicked: cmd.exportFinal([rail.it.id]) }
                            FkButton { text: qsTr("Selected (%1)").arg(App.selectedItemIds.length); enabled: App.selectedItemIds.length > 1; onClicked: cmd.exportFinal(App.selectedItemIds) }
                        }
                        Text {
                            visible: (rail.it.finalExport || "").length > 0
                            Layout.fillWidth: true
                            elide: Text.ElideMiddle
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textSecondary
                            text: qsTr("Last: %1").arg(rail.it.finalExport || "")
                        }
                    }
                }
            }
        }
    }
}
