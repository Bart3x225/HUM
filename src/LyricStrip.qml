pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: strip
    required property HudCard hud
    required property var lines
    required property bool expanded
    readonly property int cursor: lines.index ?? -1
    readonly property string activeText: lines.current || ""
    readonly property int step: 19
    readonly property int duration: hud.motion ? 240 : 0
    objectName: "lyricsStrip"
    visible: !!hud.cfg.lyrics && cursor >= 0
    clip: true
    x: 14; y: 62; width: 292
    height: Math.max(0, Math.min(expanded ? 60 : 20, hud.height - y - 4))
    Behavior on height { NumberAnimation { duration: strip.duration; easing.type: Easing.OutCubic } }

    // Reuse a row across adjacent timecodes: the next line physically moves
    // to the centre, instead of swapping its text underneath the highlight.
    Repeater {
        model: strip.visible ? 5 : 0
        Text {
            required property int index
            readonly property int distance: ((index - strip.cursor % 5 + 7) % 5) - 2
            readonly property bool current: distance === 0
            width: strip.width
            height: strip.step
            property real travel: distance * strip.step
            y: (strip.height - height) / 2 + travel
            Behavior on travel { NumberAnimation { duration: strip.duration; easing.type: Easing.OutCubic } }
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            textFormat: Text.PlainText
            maximumLineCount: 1
            elide: Text.ElideRight
            text: current ? strip.activeText : distance === -1 ? strip.lines.previous || ""
                : distance === 1 ? strip.lines.next || "" : ""
            font { family: strip.hud.face; pixelSize: 13; weight: Font.Medium }
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 10
            color: strip.hud.ink
            opacity: current ? 1 : (strip.expanded && Math.abs(distance) === 1 ? 0.43 : 0)
            scale: current ? 1 : 0.92
            Behavior on opacity { NumberAnimation { duration: strip.duration } }
            Behavior on scale { NumberAnimation { duration: strip.duration } }
        }
    }
}
