// Numeric field 64×24 with unit suffix; arrows step (Shift ×10); commits on Enter / focus loss.
// `scrubbable` (UX-09; F17 A23: every geometry and margin field): press and drag left/right to change the value
// (2 logical px per step; Shift ×10, Alt ×0.1), past a 4 px threshold so a click is never a drag. With
// `liveScrub` the value shows live and `scrubbed` reports it at most every 100 ms; release = `scrubFinished`
// (one undo step), Esc = `scrubCancelled`. Without it (settings, corner coordinates) the drag shows the value in
// the field and release commits it once (`committed`). A click (W-5, #75: one click, then type), a double-click
// or Enter with the focus opens keyboard input with the value selected: Enter or focus loss commits, Esc
// cancels, invalid characters are refused by the validator; Ctrl/⌘+A then selects the field's text.
// The mouse wheel steps the value only while the field has the keyboard focus (A23: scrolling the rail over a
// field never changes it); a wheel gesture on a live field is one scrub (one undo step).
import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: f
    property real value: 0
    property real step: 1
    property int decimals: 1
    property real from: -1e9
    property real to: 1e9
    property string unit: ""
    property bool scrubbable: false
    property bool liveScrub: false
    property real pixelsPerStep: 2
    readonly property int dragThreshold: 4
    property bool editing: !scrubbable
    property bool scrubbing: false
    property real liveValue: value
    signal committed(real value)
    signal scrubStarted()
    signal scrubbed(real value)
    signal scrubFinished(real value)
    signal scrubCancelled()
    // W-10 (#80): the unit's own width decides the room it gets ("0.05" ran into "mm")
    readonly property real unitRoom: unit.length ? unitText.implicitWidth + 6 + 4 : 0
    implicitWidth: Theme.numFieldW + (unit.length ? Math.max(16, unitRoom - 6) : 0)
    implicitHeight: Theme.controlH
    font.pixelSize: Theme.fontBody
    font.features: { "tnum": 1 }
    color: Theme.textPrimary
    selectByMouse: !scrubbable || editing
    readOnly: scrubbable && !editing
    horizontalAlignment: TextInput.AlignRight
    rightPadding: unit.length ? Math.max(22, unitRoom) : 6
    leftPadding: 6
    topPadding: 0
    bottomPadding: 0
    validator: DoubleValidator { bottom: f.from; top: f.to; decimals: f.decimals; notation: DoubleValidator.StandardNotation }
    text: Number(scrubbing ? liveValue : value).toFixed(decimals)
    function clamp(v) { return Math.min(f.to, Math.max(f.from, v)) }
    function showValue() { text = Qt.binding(function() { return Number(f.scrubbing ? f.liveValue : f.value).toFixed(f.decimals) }) }
    property double editStartedAt: 0
    function startEditing() {
        editStartedAt = Date.now()
        editing = true
        forceActiveFocus()
        selectAll()
    }
    onEditingFinished: {
        if (scrubbable && !editing) return // read-only display: nothing typed
        // U029 (freeze C04): the field shows the value rounded to `decimals`; leaving it without changing the
        // text must not commit that rounded value (it moved a corner and marked the boundary edited)
        if (text === Number(f.value).toFixed(f.decimals)) {
            showValue()
            if (scrubbable) editing = false
            return
        }
        const v = Number(text.replace(",", "."))
        if (text.length > 0 && !isNaN(v)) f.committed(clamp(v))
        showValue()
        if (scrubbable) editing = false
    }
    // focus leaves during a drag: cancelled; after a wheel gesture: its value is kept
    onActiveFocusChanged: if (!activeFocus && scrubbing) { if (wheelSettle.running) finishScrub(); else cancelScrub() }
    function finishScrub() {
        throttle.stop()
        wheelSettle.stop()
        const v = f.liveValue
        if (f.liveScrub) f.scrubFinished(v)
        else if (v !== f.value) f.committed(v)
        f.scrubbing = false
    }
    function cancelScrub() {
        scrubbing = false
        throttle.stop()
        wheelSettle.stop()
        liveValue = value
        if (liveScrub) scrubCancelled()
    }
    Keys.onUpPressed: (e) => { f.committed(clamp(f.value + f.step * (e.modifiers & Qt.ShiftModifier ? 10 : 1))) }
    Keys.onDownPressed: (e) => { f.committed(clamp(f.value - f.step * (e.modifiers & Qt.ShiftModifier ? 10 : 1))) }
    // Esc belongs to a drag or to keyboard input: Main's Escape shortcut (Select tool) stands aside then. A
    // read-only field is no longer "typing" (A-Q-M4) and TextInput ignores ShortcutOverride while read-only,
    // so the field cannot claim the key itself.
    readonly property bool takesEscape: scrubbing || (scrubbable && editing)
    Keys.onEscapePressed: (e) => {
        if (f.scrubbing) {
            f.cancelScrub()
        } else if (f.scrubbable && f.editing) {
            f.editing = false // keyboard input cancelled: the value is unchanged
            f.showValue()
        } else {
            e.accepted = false
            return
        }
        e.accepted = true
    }
    Keys.onReturnPressed: (e) => { if (f.scrubbable && !f.editing) { f.startEditing(); e.accepted = true } else e.accepted = false }
    Keys.onEnterPressed: (e) => { if (f.scrubbable && !f.editing) { f.startEditing(); e.accepted = true } else e.accepted = false }

    // A23: the wheel only with the focus; one notch = one step (Shift ×10). A live field gathers a gesture into
    // one scrub that ends 400 ms after the last notch.
    property real wheelRest: 0
    function wheelStep(delta, modifiers) {
        wheelRest += delta
        const notches = wheelRest > 0 ? Math.floor(wheelRest / 120) : Math.ceil(wheelRest / 120)
        if (notches === 0) return
        wheelRest -= notches * 120
        const mult = (modifiers & Qt.ShiftModifier) ? 10 : 1
        if (f.scrubbable && f.liveScrub) {
            if (!f.scrubbing) {
                f.liveValue = f.value
                f.scrubbing = true
                f.scrubStarted()
            }
            const v = Number(f.clamp(f.liveValue + notches * f.step * mult).toFixed(f.decimals))
            if (v !== f.liveValue) {
                f.liveValue = v
                if (!throttle.running) throttle.start()
            }
            wheelSettle.restart()
        } else {
            const v = Number(f.clamp(f.value + notches * f.step * mult).toFixed(f.decimals))
            if (v !== f.value) f.committed(v)
        }
    }
    // W-5: a click opens keyboard input with everything selected; the second click of a double-click lands on the
    // text itself and would select only a word: everything stays selected
    TapHandler {
        enabled: f.scrubbable && f.editing
        onTapped: if (Date.now() - f.editStartedAt < Qt.styleHints.mouseDoubleClickInterval + 100) f.selectAll()
    }
    Timer {
        id: wheelSettle
        interval: 400
        onTriggered: if (f.scrubbing) f.finishScrub()
    }
    WheelHandler {
        objectName: "numFieldWheel"
        enabled: f.activeFocus && f.enabled
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: (ev) => f.wheelStep(ev.angleDelta.y !== 0 ? ev.angleDelta.y : ev.angleDelta.x, ev.modifiers)
    }
    Timer {
        id: throttle
        interval: 100 // live updates at most every 100 ms: no backlog of previews while dragging
        onTriggered: f.scrubbed(f.liveValue)
    }
    MouseArea {
        id: scrub
        objectName: "scrubArea"
        anchors.fill: parent
        enabled: f.scrubbable && !f.editing && f.enabled
        cursorShape: Qt.SizeHorCursor
        preventStealing: true
        property real x0: 0
        property real v0: 0
        onPressed: (m) => {
            f.forceActiveFocus()
            x0 = m.x
            v0 = f.value
        }
        onPositionChanged: (m) => {
            const dx = m.x - x0
            if (!f.scrubbing) {
                if (Math.abs(dx) < f.dragThreshold) return
                f.liveValue = v0
                f.scrubbing = true
                if (f.liveScrub) f.scrubStarted()
            }
            const mult = (m.modifiers & Qt.ShiftModifier) ? 10 : (m.modifiers & Qt.AltModifier) ? 0.1 : 1
            const steps = Math.round(dx / f.pixelsPerStep)
            const v = Number(f.clamp(v0 + steps * f.step * mult).toFixed(f.decimals))
            if (v !== f.liveValue) {
                f.liveValue = v
                if (f.liveScrub && !throttle.running) throttle.start()
            }
        }
        onReleased: {
            if (!f.scrubbing) { f.startEditing(); return } // W-5: a click opens keyboard input (no change yet)
            f.finishScrub()
        }
        onCanceled: if (f.scrubbing) f.cancelScrub()
        onDoubleClicked: f.startEditing()
    }

    background: Rectangle {
        radius: Theme.radius
        color: Theme.controlFill
        border.width: f.activeFocus ? 2 : (Theme.dark ? 0 : 1)
        border.color: f.activeFocus ? (f.editing || !f.scrubbable ? Theme.accent : Theme.textTertiary) : Theme.controlStroke
        Text {
            id: unitText
            objectName: "numFieldUnit"
            visible: f.unit.length > 0
            text: f.unit
            anchors.right: parent.right
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            font.pixelSize: Theme.fontCaption
            color: Theme.textTertiary
        }
    }
}
