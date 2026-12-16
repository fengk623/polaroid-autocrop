// F17 U033 (pro-polish-spec §4.12): the colour label as 16 px swatches — "none" is an outlined circle with a slash
// (icon), then red, yellow, green, blue (keys 6–9) and purple. The current one has an accent ring.
import QtQuick
import QtQuick.Controls.Basic

Row {
    id: root
    objectName: "colorLabelPicker"
    property string value: "none"
    property int size: Theme.iconButton
    property bool interactive: true
    signal picked(string value)
    spacing: Theme.spacing2xs

    Repeater {
        model: [{ c: "none", text: qsTr("No colour label"), key: "" },
                { c: "red", text: qsTr("Red"), key: "6" },
                { c: "yellow", text: qsTr("Yellow"), key: "7" },
                { c: "green", text: qsTr("Green"), key: "8" },
                { c: "blue", text: qsTr("Blue"), key: "9" },
                { c: "purple", text: qsTr("Purple"), key: "" }]
        delegate: Item {
            id: sw
            required property var modelData
            objectName: "labelSwatch"
            readonly property string labelValue: modelData.c
            readonly property bool current: (root.value || "none") === labelValue
            width: root.size + 8 // ring (2) and gap (2) around the swatch
            height: root.size + 8
            Accessible.role: Accessible.Button
            Accessible.name: modelData.text
            Rectangle { // current: accent ring with a gap
                anchors.fill: parent
                radius: width / 2
                color: "transparent"
                border.width: sw.current ? 2 : 0
                border.color: Theme.accent
            }
            Rectangle {
                visible: sw.labelValue !== "none"
                anchors.centerIn: parent
                width: root.size
                height: root.size
                radius: width / 2
                color: Theme.labelColors[sw.labelValue] || "transparent"
                opacity: ma.containsMouse && !sw.current ? 0.8 : 1
            }
            Icon {
                objectName: "labelNoneIcon"
                visible: sw.labelValue === "none"
                anchors.centerIn: parent
                name: "labelNone"
                size: root.size
                stroke: 1.4
                color: ma.containsMouse ? Theme.textPrimary : Theme.textSecondary
            }
            MouseArea {
                id: ma
                anchors.fill: parent
                enabled: root.interactive
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.picked(sw.labelValue)
            }
            ToolTip.visible: ma.containsMouse
            ToolTip.text: sw.modelData.key.length ? qsTr("%1 (%2)").arg(sw.modelData.text).arg(sw.modelData.key) : sw.modelData.text
            ToolTip.delay: 600
        }
    }
}
