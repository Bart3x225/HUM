pragma ComponentBehavior: Bound
import QtQuick

// Calm specks rising inside the card, underneath its text.
Item {
    id: dust
    required property var cfg
    required property color tone
    required property real pulse
    required property bool live
    objectName: "dustEffect"
    Repeater {
        model: dust.cfg.dust ? Math.round(16 * (dust.cfg.particleAmount ?? 100) / 100) : 0
        Rectangle {
            id: speck
            property real phase
            readonly property real start: Math.random()
            readonly property real way: (phase + start) % 1
            readonly property real column: Math.random()
            readonly property real sway: 3 + 6 * Math.random()
            readonly property real glint: 0.25 + 0.35 * Math.random()
            width: 1.6 + 2 * Math.random(); height: width; radius: width / 2
            x: 14 + column * (dust.width - 28) + sway * Math.sin(way * 2 * Math.PI)
            y: (dust.height - height) * (1 - way)
            color: dust.tone
            antialiasing: true
            opacity: Math.sin(way * Math.PI) * Math.min(1, glint + 0.4 * dust.pulse)
            NumberAnimation on phase {
                from: 0; to: 1; loops: Animation.Infinite
                duration: 5000 + 6000 * Math.random()
                paused: !dust.live
            }
        }
    }
}
