// M6: the one themed menu (menu bar menus and every context menu): panel colour, section line, rounded corners,
// light and dark from Theme. Items: FkMenuItem.
// #195: Up with no row marked, or on the first row, closed a menu of the in-window menu bar (Qt hands the key to
// the bar), and the next Up changed the control behind it. Here the marking goes round, as in Windows' own menus.
import QtQuick
import QtQuick.Controls.Basic

Menu {
    id: menu
    property int minWidth: 200
    function stepRow(by) {
        for (let n = 1; n <= count; ++n) {
            const i = currentIndex < 0 ? (by > 0 ? n - 1 : count - n) : (currentIndex + by * n + count * n) % count
            const row = itemAt(i)
            if (row && row.enabled && row.visible && row.activeFocusOnTab) { currentIndex = i; return }
        }
    }
    onOpened: if (currentIndex < 0) contentItem.forceActiveFocus(Qt.PopupFocusReason)
    contentItem: ListView {
        implicitHeight: contentHeight
        model: menu.contentModel
        interactive: Window.window ? contentHeight + menu.topPadding + menu.bottomPadding > menu.height : false
        clip: true
        currentIndex: menu.currentIndex
        keyNavigationEnabled: false
        Keys.onUpPressed: menu.stepRow(-1)
        Keys.onDownPressed: menu.stepRow(1)
        ScrollIndicator.vertical: ScrollIndicator {}
    }
    background: Rectangle {
        objectName: "fkMenuBackground"
        implicitWidth: menu.minWidth
        color: Theme.surfacePanel
        border.color: Theme.lineSection
        radius: Theme.radius
    }
}
