// M6: the one themed menu (menu bar menus and every context menu): panel colour, section line, rounded corners,
// light and dark from Theme. Items: FkMenuItem.
import QtQuick
import QtQuick.Controls.Basic

Menu {
    id: menu
    property int minWidth: 200
    background: Rectangle {
        objectName: "fkMenuBackground"
        implicitWidth: menu.minWidth
        color: Theme.surfacePanel
        border.color: Theme.lineSection
        radius: Theme.radius
    }
}
