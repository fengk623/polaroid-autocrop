// In-window dialog shell (Export, Relink, Final output, Settings on Windows, About on Windows). Its buttons are an
// FkButtonRow (F17 A20): platform order, Enter = default button, Esc = reject (Cancel).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

Dialog {
    id: d
    modal: true
    anchors.centerIn: Overlay.overlay
    padding: 16
    width: Math.min(560, (parent ? parent.width : 800) - 80)
    // M12: never taller than the window (a long content scrolls or shrinks inside, the buttons stay reachable)
    height: Math.min(implicitHeight, (parent ? parent.height : 600) - 40)
    closePolicy: Popup.CloseOnEscape
    // U036: the dialog takes the keyboard focus when it opens (its default button then takes it: FkButtonRow), so
    // Esc reaches it and Tab moves between its controls
    focus: true
    background: Rectangle {
        color: Theme.surfacePanel
        radius: 6
        border.color: Theme.lineSection
    }
    header: Item {
        implicitHeight: 44
        Text {
            anchors.left: parent.left
            anchors.leftMargin: 16
            anchors.verticalCenter: parent.verticalCenter
            text: d.title
            font.pixelSize: Theme.fontDialogTitle
            font.weight: Font.DemiBold
            color: Theme.textPrimary
        }
    }
    Overlay.modal: Rectangle { color: Theme.modalDim }
}
