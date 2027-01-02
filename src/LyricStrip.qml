pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: strip
    required property HudCard hud
    required property var lines
    required property bool expanded
    required property real reveal
    property real drop: 0 // Below the controls when the card is open.
    // Keep the last line on screen until the row has closed.
    property var shown: ({})
    onLinesChanged: if ((lines.index ?? -1) >= 0) shown = lines
    readonly property int cursor: shown.index ?? -1
    readonly property string activeText: shown.current || ""
    readonly property int step: 19
    readonly property int duration: hud.motion ? 240 : 0
    objectName: "lyricsStrip"
    visible: !!hud.cfg.lyrics && cursor >= 0 && reveal > 0
    opacity: reveal
    clip: true
    x: 14; y: 62 + drop; width: 292
    property real rows: expanded ? 60 : 20
    height: Math.max(0, Math.min(rows, hud.height - y - 4))
    Behavior on rows { NumberAnimation { duration: strip.duration; easing.type: Easing.OutCubic } }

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
            text: current ? strip.activeText : distance === -1 ? strip.shown.previous || ""
                : distance === 1 ? strip.shown.next || "" : ""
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
