// F17 U033 (pro-polish-spec §4.12): 0–5 stars drawn with the own star icons (14 px in cells, 16 in panels and
// the HUD). Interactive: hovering previews the value under the pointer, a click sets it, a click on the current
// value clears it (picked(0)).
import QtQuick
import QtQuick.Controls.Basic

Row {
    id: root
    objectName: "ratingStars"
    property int value: 0
    property int size: Theme.iconButton
    property bool interactive: false
    property bool showEmpty: true // false: only the set stars (cells with no hover)
    property int preview: -1      // the star under the pointer (1–5), -1 when none
    readonly property int shown: preview >= 0 ? preview : value
    property string tip: ""
    signal picked(int value)
    spacing: size >= Theme.iconButton ? Theme.spacing2xs : 1
    Accessible.role: Accessible.StaticText
    Accessible.name: qsTr("%1 of 5 stars").arg(value)
    onInteractiveChanged: if (!interactive) preview = -1

    Repeater {
        model: 5
        delegate: Item {
            id: star
            required property int index
            objectName: "ratingStar"
            // A-Q-L13: each star a named button on Tab when the stars can be set; Enter / Space as a click
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("%n star(s)", "", starIndex)
            Accessible.onPressAction: if (root.interactive) set() // #199: VoiceOver, Narrator, voice control
            function set() { root.picked(root.value === star.starIndex ? 0 : star.starIndex) }
            activeFocusOnTab: root.interactive
            Keys.onPressed: (e) => {
                if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Space) {
                    star.set()
                    e.accepted = true
                }
            }
            Rectangle { // the keyboard focus
                visible: star.activeFocus
                anchors.fill: parent
                anchors.margins: -1
                radius: 2
                color: "transparent"
                border.width: 2
                border.color: Theme.accent
            }
            readonly property int starIndex: index + 1
            readonly property bool filled: starIndex <= root.shown
            visible: root.showEmpty || filled
            width: root.size
            height: root.size
            // W-2 (#73): one fixed icon per state, made when that state is shown — never one icon recoloured from
            // filled to empty (on Windows the curve renderer kept the filled star's brighter outline on an empty
            // star). Only the shown one exists: hidden Shapes cost time in every cell that has stars.
            Loader {
                anchors.centerIn: parent
                active: !star.filled && root.showEmpty
                sourceComponent: Icon {
                    objectName: "ratingStarEmpty"
                    name: "starOutline"
                    size: root.size
                    stroke: root.size >= Theme.iconButton ? 1.5 : 1.4
                    color: Theme.ratingStarEmpty
                }
            }
            Loader {
                anchors.centerIn: parent
                active: star.filled
                sourceComponent: Icon {
                    objectName: "ratingStarFilled"
                    name: "star"
                    size: root.size
                    stroke: root.size >= Theme.iconButton ? 1.5 : 1.4
                    color: Theme.ratingStarFilled
                }
            }
            MouseArea {
                id: ma
                anchors.fill: parent
                anchors.margins: -1 // the gap between stars belongs to a star (no dead pixel between them)
                enabled: root.interactive
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onContainsMouseChanged: {
                    if (containsMouse) root.preview = star.starIndex
                    else if (root.preview === star.starIndex) root.preview = -1
                }
                onClicked: star.set()
            }
            ToolTip.visible: ma.containsMouse && root.tip.length > 0
            ToolTip.text: root.tip
            ToolTip.delay: 600
        }
    }
}
