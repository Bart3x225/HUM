pragma ComponentBehavior: Bound
import QtQuick

// Sparks and waves behind the card. Fixed pools: a beat reuses finished items
// instead of creating new ones while a game is running.
Item {
    id: field
    required property var cfg
    required property color tone
    required property real curve
    required property real pulse
    required property bool live
    readonly property real amount: (cfg.particleAmount ?? 100) / 100
    property real last: 0
    property real wavedAt: 0
    property int nextSpark: 0
    property int nextWave: 0
    property int beats: 0
    objectName: "particlesEffect"

    onPulseChanged: {
        if (live && pulse > 0.2 && pulse > last + 0.06) beat(pulse)
        last = pulse
    }
    function beat(power: real) {
        ++beats
        if (cfg.sparks) {
            const count = Math.max(1, Math.round((2 + 6 * power) * amount))
            for (let i = 0; i < count; ++i) {
                (sparks.itemAt(nextSpark) as Spark).fire(power)
                nextSpark = (nextSpark + 1) % sparks.count
            }
        }
        const now = Date.now()
        if (cfg.ripple && power > 0.45 && now - wavedAt > 260) {
            wavedAt = now;
            (waves.itemAt(nextWave) as Wave).fire(power)
            nextWave = (nextWave + 1) % waves.count
        }
    }
    // A random point on the rounded outline and the direction pointing away from it.
    function outline(): var {
        const r = Math.min(curve, height / 2, width / 2)
        const w = width - 2 * r, h = height - 2 * r, arc = Math.PI * r / 2
        let at = Math.random() * 2 * (w + h + 2 * arc)
        const sides = [[w, r, 0, 1, 0, -Math.PI / 2], [h, width, r, 0, 1, 0],
                       [w, r, height, 1, 0, Math.PI / 2], [h, 0, r, 0, 1, Math.PI]]
        for (const [length, x, y, dx, dy, angle] of sides) {
            if (at < length) return { x: x + dx * at, y: y + dy * at, angle: angle }
            at -= length
        }
        const angle = at / (4 * arc || 1) * 2 * Math.PI
        return { x: (Math.cos(angle) < 0 ? r : width - r) + r * Math.cos(angle),
                 y: (Math.sin(angle) < 0 ? r : height - r) + r * Math.sin(angle), angle: angle }
    }

    component Wave: Rectangle {
        id: wave
        property real t: 1
        property real power: 0
        function fire(strength: real) { power = strength; run.restart() }
        anchors.fill: parent
        anchors.margins: -32 * t
        visible: run.running
        radius: field.curve ? field.curve + 32 * t : 0
        color: "transparent"
        border.width: 2.4 - 1.6 * t
        border.pixelAligned: false
        border.color: field.tone
        antialiasing: true
        opacity: 0.75 * power * (1 - t)
        NumberAnimation on t { id: run; running: false; from: 0; to: 1; duration: 620; easing.type: Easing.OutCubic }
    }
    component Spark: Rectangle {
        id: spark
        property real t: 1
        property point from
        property point way
        property real size: 3
        function fire(power: real) {
            const start = field.outline()
            const angle = start.angle + (Math.random() - 0.5) * 1.3
            const reach = 10 + 22 * Math.random() * (0.5 + 0.5 * power)
            from = Qt.point(start.x, start.y)
            way = Qt.point(Math.cos(angle) * reach, Math.sin(angle) * reach)
            size = 2 + 2.2 * Math.random()
            fly.duration = 380 + 420 * Math.random()
            fly.restart()
        }
        x: from.x + way.x * t - width / 2
        y: from.y + way.y * t - height / 2
        width: size * (1 - 0.6 * t); height: width; radius: width / 2
        visible: fly.running
        color: Qt.lighter(field.tone, 1.2)
        antialiasing: true
        opacity: 1 - t * t
        NumberAnimation on t { id: fly; running: false; from: 0; to: 1; easing.type: Easing.OutQuad }
    }
    Repeater { id: waves; model: field.cfg.ripple ? 3 : 0; Wave { } }
    Repeater { id: sparks; model: field.cfg.sparks ? 48 : 0; Spark { } }
}
