pragma ComponentBehavior: Bound
import QtQuick

// Keep the full label (and Qt's shaping, elision and accessibility) at rest.
// Only create individual glyphs for the visible part of a changing line.
Item {
    id: line
    required property string label
    required property bool motion
    property alias text: caption.text
    property alias font: caption.font
    property alias color: caption.color
    // Typed out letter by letter when `script`, the song, changes. `hold` waits for
    // another line to finish first.
    property bool typing: false
    property bool hold: false
    property string script
    property int typed: 0
    readonly property bool busy: typing && typed < text.length
    readonly property real typedWidth: busy ? Math.min(shownWidth, metrics.advanceWidth(text.slice(0, typed))) : shownWidth
    onScriptChanged: typed = 0
    onTypingChanged: typed = 0
    Timer {
        interval: 38; repeat: true
        running: line.busy && !line.hold && line.visible
        onTriggered: line.typed = line.typed + 1 < line.text.length ? line.typed + 1 : 1000000
    }
    Item {
        visible: line.busy
        width: line.typedWidth; height: caption.height
        clip: true
        Text {
            width: line.width
            text: caption.text; font: caption.font; color: caption.color
            maximumLineCount: 1
            elide: Text.ElideRight
            textFormat: Text.PlainText
            Accessible.ignored: true
        }
    }
    implicitHeight: caption.implicitHeight
    clip: settle.running

    Text {
        id: caption
        objectName: line.label
        width: line.width
        visible: !settle.running
        opacity: line.busy ? 0 : 1
        horizontalAlignment: Text.AlignLeft
        maximumLineCount: 1
        elide: Text.ElideRight
        textFormat: Text.PlainText
    }
    FontMetrics { id: metrics; font: caption.font }
    readonly property real shownWidth: Math.min(width, metrics.advanceWidth(text))

    property string previous
    property var letters: []
    readonly property bool animate: motion && visible && !LayoutMirroring.enabled
    onAnimateChanged: reset()
    onWidthChanged: reset()
    onFontChanged: reset()
    Component.onCompleted: reset()
    function reset() {
        previous = text
        settle.stop()
        for (const letter of letters) letter.destroy()
        letters = []
    }
    PauseAnimation {
        id: settle
        duration: 450
        onFinished: line.reset()
    }

    function layout(value: string): var {
        // Restrict splitting to simple LTR scripts. Leave emoji sequences,
        // joining scripts and bidi text to the full Qt text layout.
        if (!value || /[^ -~\u00a0-\u00ac\u00ae-\u02af\u0300-\u0482\u048a-\u052f\u1e00-\u1fff\u2010-\u2027\u3041-\u3096\u30a0-\u30ff\u3400-\u9fff\uac00-\ud7a3]/.test(value))
            return null
        const shown = metrics.elidedText(value, Qt.ElideRight, width)
        const result = []
        // Subtract shaped suffix widths so e.g. AV preserves its kerning.
        const advance = metrics.advanceWidth(shown)
        for (let i = 0; i < shown.length;) {
            const start = i++
            while (i < shown.length && /[\u0300-\u036f]/.test(shown[i])) ++i
            if (shown[start] !== " ")
                result.push({ text: shown.slice(start, i), x: advance - metrics.advanceWidth(shown.slice(start)) })
        }
        return result
    }

    onTextChanged: {
        const before = previous
        previous = text
        if (!animate || !before || width <= 0) return
        const target = layout(text)
        const source = settle.running ? null : layout(before)
        if (!target || (!settle.running && !source)) {
            reset()
            return
        }

        // Consume equal letters in reading order, once each. On interruption
        // reuse the live items: native animations retarget from their current
        // position/opacity, never from the previous song's destination.
        const available = new Map()
        const old = settle.running ? letters : source.map(pos => glyph.createObject(line, pos))
        for (const item of old) {
            if (!available.has(item.text)) available.set(item.text, [])
            available.get(item.text).push(item)
        }
        const next = []
        for (const pos of target) {
            const matches = available.get(pos.text)
            const item = matches && matches.length ? matches.shift()
                : glyph.createObject(line, { text: pos.text, x: pos.x, opacity: 0 })
            item.x = pos.x
            item.opacity = 1
            next.push(item)
        }
        available.forEach(items => {
            for (const item of items) {
                if (item.opacity <= 0.01) item.destroy()
                else {
                    item.opacity = 0
                    next.push(item)
                }
            }
        })
        letters = next
        settle.restart()
    }

    Component {
        id: glyph
        Text {
            font: caption.font
            color: caption.color
            textFormat: Text.PlainText
            Accessible.ignored: true
            visible: settle.running
            Behavior on x {
                NumberAnimation {
                    duration: settle.duration
                    easing.type: Easing.BezierSpline
                    easing.bezierCurve: [0.22, 0.74, 0.22, 1, 1, 1]
                }
            }
            Behavior on opacity {
                id: fade
                NumberAnimation { duration: fade.targetValue ? 310 : 210; easing.type: Easing.InOutSine }
            }
        }
    }
}