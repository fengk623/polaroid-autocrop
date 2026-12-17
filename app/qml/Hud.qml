// F17 U033 (A12, pro-polish-spec §4.12): the on-image confirmation of a rating, colour label or pick applied with
// a key — a capsule centred low over the image (fontHud, badgeFill) for about a second, drawn with the same star,
// swatch and flag icons, and saying to how many prints (or scans) it was applied.
import QtQuick

Rectangle {
    id: hud
    property string kind: ""      // "rating", "label" or "pick"
    property int stars: 0
    property string colorLabel: "none"
    property string pick: "none"
    property int count: 0
    property bool scans: false    // applied to scans (the library's scans list)
    property int duration: 1000
    readonly property string countText: scans ? (count === 1 ? qsTr("1 scan") : qsTr("%1 scans").arg(count))
                                              : (count === 1 ? qsTr("1 print") : qsTr("%1 prints").arg(count))
    readonly property string labelText: ({ "none": qsTr("No colour label"), "red": qsTr("Red label"),
                                           "yellow": qsTr("Yellow label"), "green": qsTr("Green label"),
                                           "blue": qsTr("Blue label"), "purple": qsTr("Purple label") })[colorLabel] || ""
    readonly property string pickText: pick === "picked" ? qsTr("Picked") : pick === "rejected" ? qsTr("Rejected")
                                                                                                 : qsTr("Unflagged")
    readonly property string what: kind === "rating" ? (stars === 0 ? qsTr("No stars")
                                                        : stars === 1 ? qsTr("1 star") : qsTr("%1 stars").arg(stars))
                                 : kind === "label" ? labelText : pickText
    /// The HUD's words (the stars are drawn, not written): "3 stars · 2 prints", "Red label · 1 print".
    readonly property string message: what + " · " + countText

    /// Shows what `values` (libraryApplyKey's keys: rating, colorLabel or pick) did to `n` entries.
    function show(values, n, toScans) {
        if (values.rating !== undefined) { kind = "rating"; stars = values.rating }
        else if (values.colorLabel !== undefined) { kind = "label"; colorLabel = values.colorLabel }
        else if (values.pick !== undefined) { kind = "pick"; pick = values.pick }
        count = n
        scans = !!toScans
        opacity = 1
        hideTimer.restart()
    }

    implicitWidth: row.implicitWidth + 2 * Theme.spacingXl
    implicitHeight: 36
    radius: height / 2
    color: Theme.badgeFill
    opacity: 0
    visible: opacity > 0
    // appears at once, fades out (an animation that starts from 0 would delay the confirmation)
    Behavior on opacity { enabled: hud.opacity > 0; NumberAnimation { duration: 180 } }
    Accessible.role: Accessible.AlertMessage
    Accessible.name: message
    Timer { id: hideTimer; interval: hud.duration; onTriggered: hud.opacity = 0 }

    Row {
        id: row
        anchors.centerIn: parent
        spacing: Theme.spacingMd
        RatingStars {
            visible: hud.kind === "rating"
            anchors.verticalCenter: parent.verticalCenter
            value: hud.stars
            size: Theme.iconButton
        }
        Rectangle {
            objectName: "hudSwatch"
            visible: hud.kind === "label"
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.iconButton
            height: Theme.iconButton
            radius: width / 2
            color: Theme.labelColors[hud.colorLabel] || "transparent"
            border.width: hud.colorLabel === "none" ? 1 : 0
            border.color: Theme.textSecondary
        }
        Icon {
            objectName: "hudFlag"
            visible: hud.kind === "pick"
            anchors.verticalCenter: parent.verticalCenter
            name: hud.pick === "picked" ? "flag" : hud.pick === "rejected" ? "reject" : "unflag"
            size: Theme.iconButton
            stroke: 1.5
            color: hud.pick === "rejected" ? Theme.error : Theme.textPrimary
            fill: hud.pick === "picked" ? Theme.textPrimary : "transparent"
        }
        Text {
            objectName: "hudText"
            anchors.verticalCenter: parent.verticalCenter
            text: hud.kind === "rating" ? "· " + hud.countText : hud.message
            font.pixelSize: Theme.fontHud
            font.weight: Font.DemiBold
            color: Theme.textPrimary
        }
    }
}
