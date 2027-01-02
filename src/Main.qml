import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

ApplicationWindow {
    id: win
    title: "HUM"
    visible: false
    color: "transparent"
    width: Math.round(content.width * hudScale)
    height: Math.round(content.height * hudScale)

    readonly property var s: backend.s
    readonly property bool tidal: win.s.service === "tidal"
    readonly property string found: s.media.playing ? card.found : ""
    onFoundChanged: if (found) backend.discover(found)
    readonly property bool openPanel: s.mode === "pinned" || s.mode === "hover"
    readonly property real hudScale: Math.min(160, Math.max(75, s.cfg.scale ?? 100)) / 100
    readonly property bool showLyrics: s.cfg.lyrics === true && (s.lyrics?.index ?? -1) >= 0
    // Transparent room around the card, matching HudLayout::edge + bleed.
    readonly property int room: 40
    // The native buffer keeps space for lyrics, so a line can come and go smoothly.
    property real words: showLyrics ? 1 : 0
    Behavior on words { NumberAnimation { duration: card.motion ? 280 : 0; easing.type: Easing.InOutCubic } }
    readonly property real compactHeight: 64 + 24 * words
    readonly property bool browsing: !!s.browse
    // Opens gradually. Closing is instant, as the native buffer shrinks right away.
    property real shelf: 0
    onBrowsingChanged: {
        grow.stop()
        if (browsing && card.motion) grow.start()
        else shelf = browsing ? 232 : 0
    }
    NumberAnimation { id: grow; target: win; property: "shelf"; to: 232; duration: 185; easing.type: Easing.OutCubic }
    readonly property real expandedHeight: 144 + 64 * words + shelf
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.background: card.base
    Material.foreground: card.ink
    Material.accent: card.accent

    Timer {
        interval: 180
        running: win.s.hover && win.s.mode === "compact" && pointer.hovered
        onTriggered: backend.command("enter")
    }
    Timer {
        interval: 350
        running: win.s.mode === "hover" && !pointer.hovered && !drag.pressed
        onTriggered: backend.command("leave")
    }

    // Only the content moves. The native adapter owns visibility and input.
    Item {
        id: content
        objectName: "hudContent"
        width: 320 + 2 * win.room
        height: (win.s.cfg.lyrics === true ? 208 : 144) + (win.browsing ? 232 : 0) + 2 * win.room
        transformOrigin: Item.TopLeft
        scale: win.hudScale

        HudCard {
            id: card
            objectName: "card"
            x: win.room
            property real reveal: win.openPanel ? 1 : 0
            y: win.room + (1 - reveal) * (win.s.offset || 0) / win.hudScale
            height: win.compactHeight + reveal * (win.expandedHeight - win.compactHeight)
            opacity: win.s.mode === "hidden" || win.s.moving ? 0 : 1
            scale: (0.965 + 0.035 * opacity) * (1 + (drag.pressed || controls.adjusting ? 0 : 0.048 * pulse * kick))
            cfg: win.s.cfg
            media: win.s.media
            art: win.s.art
            logo: win.s.logo || ""
            frame: win.s.frame
            errorText: win.s.configError ? qsTr("Invalid settings")
                     : win.s.audioError ? qsTr("No audio monitor")
                     : win.s.controlError ? qsTr("Control unavailable")
                     : win.s.like?.error === "scope" ? (win.tidal ? qsTr("Reconnect Tidal") : qsTr("Reconnect Spotify"))
                     : win.s.like?.error ? (win.tidal ? qsTr("Tidal did not save it") : qsTr("Spotify did not save it")) : ""
            like: win.openPanel ? win.s.like || ({}) : ({})

            readonly property string notice: ({
                liked: qsTr("Added to Liked Songs"),
                already: qsTr("Already in Liked Songs"),
                nothing: win.tidal ? qsTr("Tidal does not know this song") : qsTr("No Spotify song is playing"),
                connect: win.tidal ? qsTr("Connect Tidal in Settings") : qsTr("Connect Spotify in Settings"),
                failed: win.tidal ? qsTr("Tidal did not save it") : qsTr("Spotify did not save it"),
                unlocked: qsTr("New style unlocked"),
                queued: qsTr("Added to the queue"),
                added: qsTr("Added to the playlist")
            })[win.s.notice] || ""
            hint: controls.hint || notice || (heart.visible && heart.hovered ? heart.tip : "")
            HoverHandler {
                id: pointer
                enabled: win.s.hover && win.s.mode !== "hidden"
            }
            LyricStrip {
                hud: card
                lines: win.s.lyrics || ({})
                expanded: win.openPanel
                reveal: win.words
                drop: card.reveal * (80 + win.shelf)
            }
            HudControls {
                id: controls
                objectName: "controls"
                hud: card
                y: 63
                readonly property bool fits: card.height >= y + height + 60 * win.words
                opacity: win.openPanel && fits ? 1 : 0
                enabled: win.openPanel && visible && opacity > 0.9
                visible: fits && opacity > 0
                Behavior on opacity { NumberAnimation { duration: card.motion ? 90 : 0 } }
            }
            Playlists {
                objectName: "playlists"
                hud: card
                y: controls.y + 78
                width: card.width
                height: Math.max(0, card.height - y - 12 - 64 * win.words)
                visible: win.browsing && controls.visible && height > 0
                enabled: controls.enabled
            }

            Behavior on reveal { NumberAnimation { duration: card.motion ? 185 : 0; easing.type: Easing.OutCubic } }
            Behavior on opacity { NumberAnimation { duration: card.motion ? 125 : 0 } }
            Behavior on scale { NumberAnimation { duration: card.motion ? 24 : 0; easing.type: Easing.OutQuad } }
        }
    }

    // Never derive drag coordinates from the scaled, pulsing card. On Wayland
    // this input item stays on the original layer for the entire pointer grab.
    MouseArea {
        id: drag
        x: win.room * win.hudScale
        y: win.room * win.hudScale
        width: 320 * win.hudScale
        height: 63 * win.hudScale
        enabled: win.openPanel
        preventStealing: true
        cursorShape: pressed ? Qt.ClosedHandCursor : card.heart.visible && card.heart.hovered ? Qt.PointingHandCursor : Qt.OpenHandCursor
        readonly property bool absoluteScreen: Qt.platform.pluginName === "xcb" || Qt.platform.pluginName === "windows"
        property point origin
        function coords(mx: real, my: real): point {
            return absoluteScreen ? mapToGlobal(mx, my) : mapToItem(null, mx, my)
        }
        onPressed: mouse => {
            // The heart lies under this area; let it have its clicks.
            if (card.heart.visible && card.heart.contains(mapToItem(card.heart, mouse.x, mouse.y))) mouse.accepted = false
            else origin = coords(mouse.x, mouse.y)
        }
        onPositionChanged: mouse => {
            if (!pressed) return
            const pt = coords(mouse.x, mouse.y)
            const dx = Math.round(pt.x - origin.x), dy = Math.round(pt.y - origin.y)
            if (absoluteScreen) origin = Qt.point(origin.x + dx, origin.y + dy)
            backend.moveBy(dx, dy, false)
        }
        onReleased: backend.moveBy(0, 0, true)
        onCanceled: backend.moveBy(0, 0, true)
    }
}
