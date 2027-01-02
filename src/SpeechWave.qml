import QtQuick

// A voice: a few horizontal lines that swell with the sound, in place of the bars.
Canvas {
    id: wave
    required property color tone
    required property color ink
    required property bool live // Moves only while something is being said.
    property bool heard: false // Without captured sound (a phone), sway gently instead.
    property real level: 0
    property real phase: 0
    Behavior on level { NumberAnimation { duration: wave.live ? 90 : 0 } }
    readonly property real swell: heard ? 0.1 + 0.9 * Math.min(1, level * 1.7) : 0.34 + 0.14 * Math.sin(phase * 0.6)
    onSwellChanged: if (visible) requestPaint()
    onPhaseChanged: if (visible) requestPaint()
    onToneChanged: requestPaint()
    onInkChanged: requestPaint()
    onVisibleChanged: if (visible) requestPaint()
    FrameAnimation {
        running: wave.live && wave.visible
        onTriggered: wave.phase += Math.min(0.1, frameTime) * 5
    }
    // Height, waves across, speed, width and opacity of each line.
    readonly property var lines: [[0.45, 3.4, -0.7, 1.1, 0.3], [-0.62, 2.7, 1.25, 1.3, 0.45], [0.8, 2.2, 0.85, 1.6, 0.7], [1, 1.7, 1, 2.2, 1]]
    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        ctx.lineCap = ctx.lineJoin = "round"
        const middle = height / 2, reach = middle - 2
        lines.forEach(([size, waves, speed, thick, alpha], i) => {
            ctx.beginPath()
            for (let x = 0; x <= width; x += 3) {
                const t = x / width
                const taper = Math.pow(Math.sin(Math.PI * t), 1.6) // Still at both ends.
                const y = middle + reach * swell * size * taper * Math.sin(2 * Math.PI * waves * t - phase * speed + i * 0.9)
                if (x) ctx.lineTo(x, y)
                else ctx.moveTo(x, y)
            }
            ctx.lineWidth = thick
            ctx.strokeStyle = Qt.alpha(i === 1 ? ink : tone, alpha)
            ctx.stroke()
        })
    }
}
