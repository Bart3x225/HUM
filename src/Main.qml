import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

ApplicationWindow {
    id: win
    title: "HuM"
    visible: false
    color: "transparent"
    width: 352
    height: 176

    readonly property var s: backend.s
    readonly property bool openPanel: s.mode === "pinned" || s.mode === "hover"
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
    HudCard {
        id: card
        objectName: "card"
        x: 16
        y: 16 + (win.openPanel ? 0 : win.s.offset || 0)
        height: win.openPanel ? 144 : 64
        opacity: win.s.mode === "hidden" ? 0 : 1
        scale: (0.965 + 0.035 * opacity) * (1 + (drag.pressed || controls.adjusting ? 0 : 0.048 * pulse))
        cfg: win.s.cfg
        media: win.s.media
        art: win.s.art
        logo: win.s.logo || ""
        frame: win.s.frame
        errorText: win.s.configError ? qsTr("Invalid settings")
                 : win.s.audioError ? qsTr("No audio monitor")
                 : win.s.controlError ? qsTr("Control unavailable") : ""

        hint: controls.hint
        HoverHandler {
            id: pointer
            enabled: win.s.hover && win.s.mode !== "hidden"
        }
        HudControls {
            id: controls
            objectName: "controls"
            hud: card
            y: 63
            opacity: win.openPanel && card.height >= 135 ? 1 : 0
            enabled: win.openPanel && opacity > 0.9
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: card.motion ? 90 : 0 } }
        }

        Behavior on height { NumberAnimation { duration: card.motion ? 185 : 0; easing.type: Easing.OutCubic } }
        Behavior on y { NumberAnimation { duration: card.motion ? 185 : 0; easing.type: Easing.OutCubic } }
        Behavior on opacity { NumberAnimation { duration: card.motion ? 125 : 0 } }
        Behavior on scale { NumberAnimation { duration: card.motion ? 24 : 0; easing.type: Easing.OutQuad } }
    }

    // Never derive drag coordinates from the scaled, pulsing card. On Wayland
    // this input item stays on the original layer for the entire pointer grab.
    MouseArea {
        id: drag
        x: 16; y: 16; width: 320; height: 63
        enabled: win.openPanel
        preventStealing: true
        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        readonly property bool absoluteScreen: Qt.platform.pluginName === "xcb"
        property point origin
        function coords(mx: real, my: real): point {
            return absoluteScreen ? mapToGlobal(mx, my) : Qt.point(mx, my)
        }
        onPressed: mouse => { origin = coords(mouse.x, mouse.y) }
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
