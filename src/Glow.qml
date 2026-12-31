pragma ComponentBehavior: Bound
import QtQuick

// Stroke-only rings around the card, so a strong glow never tints its inside.
Item {
    id: glow
    required property var cfg
    required property color tone
    required property real curve
    required property real pulse
    required property bool live
    readonly property string look: cfg.glowStyle || "soft"
    readonly property real strength: (cfg.glowStrength ?? 100) / 100
    readonly property real react: (cfg.glowReact ?? 100) / 100 * pulse
    readonly property real spread: look === "neon" ? (cfg.glowSize ?? 14) * 0.6 : cfg.glowSize ?? 14
    readonly property int rings: Math.max(4, Math.ceil(spread / 1.5))
    property real breath: 0
    property real hue: 0
    readonly property color paint: look === "rainbow" ? Qt.hsla(hue, 0.85, 0.62, 1) : tone
    readonly property real level: Math.min(1, strength * (
        look === "neon" ? 0.34 + 0.5 * react
        : look === "breathe" ? 0.08 + 0.3 * breath + 0.25 * react
        : look === "rainbow" ? 0.2 + 0.42 * react
        : 0.12 + 0.42 * react))
    objectName: "glowEffect"

    // Continuous styles repaint only while music plays.
    NumberAnimation on hue {
        from: 0; to: 1; duration: 14000; loops: Animation.Infinite
        running: glow.look === "rainbow"; paused: running && !glow.live
    }
    SequentialAnimation on breath {
        loops: Animation.Infinite
        running: glow.look === "breathe"; paused: running && !glow.live
        NumberAnimation { to: 1; duration: 1900; easing.type: Easing.InOutSine }
        NumberAnimation { to: 0; duration: 2300; easing.type: Easing.InOutSine }
    }

    Item {
        anchors.fill: parent
        opacity: glow.level
        Behavior on opacity { NumberAnimation { duration: glow.live ? 33 : 0 } }
        Repeater {
            model: glow.rings
            Rectangle {
                required property int index
                readonly property real reach: glow.spread * (index + 1) / glow.rings
                anchors.fill: parent
                anchors.margins: -reach
                radius: glow.curve + reach * (glow.curve ? 1 : 0.6)
                color: "transparent"
                border.width: reach
                border.pixelAligned: false
                border.color: glow.paint
                antialiasing: true
                // Rings overlap toward the card and add up to a quadratic falloff.
                opacity: 2 * (1 - (index + 0.5) / glow.rings) / glow.rings
            }
        }
    }
    Rectangle {
        visible: glow.look === "neon"
        anchors.fill: parent
        anchors.margins: -1.5
        radius: glow.curve ? glow.curve + 1.5 : 0
        color: "transparent"
        border.width: 2
        border.color: Qt.lighter(glow.paint, 1.25)
        antialiasing: true
        opacity: Math.min(1, 0.45 + 0.4 * glow.strength * (0.5 + glow.react))
    }
}
