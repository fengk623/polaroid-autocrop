// Non-modal notifications at the canvas bottom centre, 6 s (errors stay until closed).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

Column {
    id: toasts
    spacing: 6
    // M7: actions are kept by the toast's own id (rows shift when an earlier toast goes)
    property int nextId: 1
    function push(text, kind, action, actionText) {
        const id = nextId++
        if (action) actions[id] = action
        model.append({ text: text, kind: kind, actionText: actionText || "", toastId: id })
    }
    function dismiss(index) {
        delete actions[model.get(index).toastId]
        model.remove(index)
    }
    property var actions: ({})
    ListModel { id: model }
    Repeater {
        model: model
        delegate: Rectangle {
            id: t
            required property string text
            required property string kind
            required property string actionText
            required property int toastId
            required property int index
            objectName: "toast"
            width: Math.min(toasts.width, row.implicitWidth + 24) // L4: never wider than the column
            height: row.implicitHeight + 16
            radius: 6
            color: Theme.surfacePanel
            border.color: kind === "error" ? Theme.error : (kind === "warning" ? Theme.warning : Theme.lineSection)
            anchors.horizontalCenter: parent ? parent.horizontalCenter : undefined
            Timer { running: t.kind !== "error"; interval: 6000; onTriggered: toasts.dismiss(t.index) }
            RowLayout {
                id: row
                anchors.centerIn: parent
                width: Math.min(t.width - 24, implicitWidth)
                spacing: 8
                Icon { name: t.kind === "error" || t.kind === "warning" ? "warning" : "info"; size: 16; color: t.kind === "error" ? Theme.error : (t.kind === "warning" ? Theme.warning : Theme.accent) }
                Text { Layout.maximumWidth: Math.min(420, toasts.width - 120); text: t.text; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontBody; color: Theme.textPrimary }
                FkButton { objectName: "toastAction"; visible: t.actionText.length > 0; text: t.actionText; implicitHeight: 24; onClicked: { const a = toasts.actions[t.toastId]; toasts.dismiss(t.index); if (a) a() } }
                ToolBtn { objectName: "toastClose"; iconName: "close"; tip: qsTr("Close"); implicitWidth: 22; implicitHeight: 22; onClicked: toasts.dismiss(t.index) }
            }
        }
    }
}
