pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import "scenes.js" as Scenes

// Settings uses this same card with a stationary sample, without input handlers.
Item {
    id: card
    width: 320
    height: 64
    required property var cfg
    property var media: ({})
    property var art: ({})
    property string logo
    property var frame: ({})
    property string hint
    property string errorText
    property var like: ({}) // Empty unless the heart belongs beside the title.
    readonly property bool hearted: like.on !== undefined && !talking
    property alias heart: love
    readonly property bool motion: cfg.motion !== false
    readonly property real pulse: motion ? Math.min(1, Math.max(0, frame.pulse || 0)) : 0
    // The composer of Minecraft's music brings the game's font along.
    readonly property bool minecraft: cfg.surprises !== false && /(^|[^a-z0-9])c418($|[^a-z0-9])/i.test(media.artist || "")
    // Some other songs bring a whole look, and unlock it as a style.
    readonly property string found: cfg.surprises === false ? "" : Scenes.sceneFor(media)
    readonly property string scene: found || (Scenes.sceneLooks[cfg.style] ? cfg.style : "") // Or chosen as a style.
    readonly property var look: scene ? Object.assign({}, Scenes.sceneLooks[scene], cfg.looks?.[scene]) : null
    readonly property bool effect: !!look && look.effect !== false
    readonly property bool typed: !!look?.typed
    readonly property bool soul: scene.startsWith("soul")
    readonly property bool terminal: scene.startsWith("terminal")
    readonly property bool typing: motion && typed && !talking
    readonly property bool drawn: motion && effect && Scenes.sceneDraws(scene) // Instead of the bars.
    readonly property real kick: (look?.kick ?? 100) / 100 // How much harder the card beats.
    readonly property int indent: soul && effect ? 18 : 0 // Room for the heart before the title.
    readonly property string mono: terminal && look?.font !== false ? ["JetBrains Mono", "JetBrainsMono Nerd Font", "Cascadia Mono", "Consolas", "DejaVu Sans Mono",
        "Liberation Mono", "Noto Sans Mono"].find(name => Qt.fontFamilies().includes(name)) || "monospace" : ""
    readonly property string face: minecraft || (look?.face === "pixel" && look?.font !== false) ? "Minecraft HUM" : mono || cfg.fontFamily || "Noto Sans"
    // The DJ on Spotify is talking: no cover and no title, just the logo and a voice.
    readonly property bool talking: !!media.speech && !!media.playing && !hint && !errorText
    // Whether there is sound to draw. Short gaps, as between two songs, do not count.
    readonly property bool loud: (frame.bars || []).some(bar => bar > 0.02)
    property bool sounding: loud
    onLoudChanged: {
        if (loud) { silence.stop(); sounding = true }
        else silence.restart()
    }
    Timer {
        id: silence
        interval: card.media.playing ? 2500 : 450
        onTriggered: card.sounding = false
    }
    readonly property bool painted: !!look && !(look.cover && art.tint) // In the colors of the look.
    readonly property var colors: look ? null : ({
        dusk:   ["#241e3d", "#faf5ff", "#c2a6ff"],
        lagoon: ["#082a34", "#e4fffc", "#59e5d1"],
        peach:  ["#3d2026", "#fff1e9", "#ffab85"],
        matcha: ["#192e29", "#f3ffe5", "#badf88"],
        paper:  ["#fff5df", "#302936", "#9c4442"],
        mono:   ["#141416", "#f7f7fa", "#c5c6cf"]
    })[cfg.palette] || null
    readonly property bool halo: !look && cfg.style === "halo"
    readonly property bool manual: !look && cfg.palette === "manual"
    readonly property bool cover: (look ? !!look.cover : cfg.palette === "cover") && !!art.tint
    readonly property bool glass: !look && cfg.style === "glass"
    readonly property real curve: look ? look.curve : cfg.style === "capsule" ? 32 : halo ? 18 : cfg.style === "duo" ? 16
                                : cfg.style === "sharp" ? 0 : cfg.style === "modern" ? 11
                                : cfg.style === "custom" ? cfg.radius : glass ? 30 : 23
    // Keep the cover's hue instead of burying it under black or white. Nearly grey
    // covers stay neutral: their hue is only noise.
    readonly property color tint: art.tint || "black"
    readonly property real chroma: Math.max(tint.r, tint.g, tint.b) - Math.min(tint.r, tint.g, tint.b)
    readonly property bool vivid: chroma > 0.1
    readonly property color ink: painted ? look.ink : colors ? colors[1] : manual ? cfg.fg : cover ? "white" : theme.foreground
    readonly property color base: painted ? look.base : colors ? colors[0] : manual ? cfg.bg : cover ? (vivid ? Qt.hsla(tint.hslHue, 0.32 + 0.45 * chroma, 0.2, 1) : Qt.tint(tint, "#b4000000")) : theme.background
    readonly property color accent: painted ? look.accent : colors ? colors[2] : manual ? cfg.accent : cover ? (vivid ? Qt.hsla(tint.hslHue, 0.55 + 0.4 * chroma, 0.68, 1) : Qt.tint(tint, "#77ffffff")) : theme.accent
    // Set once the accent is not the look's own, so that the drawings follow it.
    readonly property string tone: look && !Qt.colorEqual(accent, Scenes.sceneLooks[scene].accent) ? String(accent) : ""
    readonly property int solidity: look?.opacity ?? cfg.opacity ?? 95
    readonly property bool hasArt: !!art.image && !talking
    LayoutMirroring.enabled: Qt.locale(translator.language).textDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    // Effects follow the music: nothing repaints while paused or faded out.
    readonly property bool live: motion && !!media.playing && opacity > 0
    Loader {
        anchors.fill: parent
        active: card.cfg.glow !== false
        sourceComponent: Glow {
            cfg: card.cfg; tone: card.accent; curve: card.curve; pulse: card.pulse; live: card.live
        }
    }
    Loader {
        anchors.fill: parent
        active: !!(card.cfg.sparks || card.cfg.ripple)
        sourceComponent: Particles {
            cfg: card.cfg; tone: card.accent; curve: card.curve; pulse: card.pulse; live: card.live
        }
    }
    Rectangle {
        objectName: "surface"
        anchors.fill: parent
        radius: card.curve
        color: card.soul ? Qt.alpha(card.base, card.solidity / 100) : card.base // Its frame stays solid.
        opacity: card.soul ? 1 : card.glass ? 0.8 : card.solidity / 100
        antialiasing: true
        border.width: card.soul ? 3 : card.halo ? 1.5 : 1
        border.color: card.soul ? card.ink : card.halo ? Qt.alpha(card.accent, 0.85) : Qt.alpha(card.ink, card.glass ? 0.34 : 0.12)
        Behavior on color { ColorAnimation { duration: card.motion ? 270 : 0 } }
    }
    Rectangle {
        visible: !card.look && card.cfg.style === "duo"
        anchors.fill: parent
        radius: card.curve
        antialiasing: true
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Qt.alpha(card.accent, 0.32) }
            GradientStop { position: 0.5; color: Qt.alpha(card.accent, 0.03) }
            GradientStop { position: 1; color: Qt.alpha(card.accent, 0.14) }
        }
    }
    Rectangle {
        visible: card.glass
        anchors.fill: parent
        radius: card.curve
        gradient: Gradient {
            GradientStop { position: 0; color: "#30ffffff" }
            GradientStop { position: 0.46; color: "#00ffffff" }
            GradientStop { position: 1; color: "#13ffffff" }
        }
    }

    Image { // Lines of an old screen.
        visible: card.terminal && card.effect
        anchors.fill: parent
        anchors.margins: 2
        opacity: 0.22
        smooth: false
        fillMode: Image.Tile
        source: card.terminal ? "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='3' height='3'><rect width='3' height='1'/></svg>" : ""
    }

    Loader {
        anchors.fill: parent
        active: !!card.cfg.dust
        sourceComponent: Dust { cfg: card.cfg; tone: card.accent; pulse: card.pulse; live: card.live }
    }

    Item {
        anchors.left: parent.left
        anchors.leftMargin: 10
        y: 10
        width: 44
        height: 44
        // The idle record needs no icon font or artwork download.
        Rectangle {
            visible: !card.hasArt && !card.logo
            anchors.fill: parent
            radius: 22
            color: Qt.alpha(card.accent, 0.13)
            border.color: Qt.alpha(card.accent, 0.22)
            Rectangle {
                anchors.centerIn: parent
                width: 32; height: 32; radius: 16
                color: "transparent"
                border.color: Qt.alpha(card.accent, 0.28)
            }
            Rectangle {
                anchors.centerIn: parent
                width: 18; height: 18; radius: 9
                color: card.accent
                Rectangle {
                    anchors.centerIn: parent
                    width: 6; height: 6; radius: 3
                    color: card.base
                }
            }
        }
        // The decoder supplies the aspect ratio with the pixels. Never wait for a
        // second Image to learn the crop bounds: it can finish after the canvas.
        Canvas {
            id: coverImage
            objectName: "artwork"
            anchors.fill: parent
            visible: card.hasArt
            readonly property string source: card.art.image || ""
            property url loaded
            function updateImage() {
                if (loaded.toString() === source) return
                if (loaded.toString()) unloadImage(loaded)
                loaded = source
                if (source) loadImage(loaded)
                requestPaint()
            }
            onSourceChanged: updateImage()
            Component.onCompleted: updateImage()
            onImageLoaded: requestPaint()
            onVisibleChanged: if (visible) requestPaint()
            property real corner: Math.min(14, card.curve * 0.58)
            onCornerChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                if (!visible || !source || !isImageLoaded(loaded)) return
                ctx.beginPath()
                ctx.roundedRect(0, 0, width, height, corner, corner)
                ctx.clip()
                const aspect = card.art.aspect || 1
                const w = Math.max(width, height * aspect)
                const h = Math.max(height, width / aspect)
                ctx.drawImage(loaded, (width - w) / 2, (height - h) / 2, w, h)
            }
        }
        Rectangle {
            visible: !!card.logo
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: card.hasArt ? -3 : 0
            width: card.hasArt ? 20 : 44
            height: width
            radius: width / 2
            color: card.hasArt ? card.base : "transparent"
            Image {
                objectName: "badge"
                anchors.fill: parent
                anchors.margins: card.hasArt ? 2 : 0
                source: card.logo
                cache: false
                fillMode: Image.PreserveAspectFit
            }
        }
    }
    // Beside the bars, or in the middle of the card once they are gone.
    component Label: MorphText {
        motion: card.motion && card.opacity > 0 && !card.typing
        width: (card.sounding ? 160 : 188) - card.indent - 12 * (card.terminal && card.effect)
        typing: card.typing
        script: (card.media.title || "") + "\n" + (card.media.artist || "")
        color: card.ink
        anchors.left: parent.left
        anchors.leftMargin: card.sounding ? 66 + card.indent : 160 + card.indent / 2 - shownWidth / 2
        Behavior on anchors.leftMargin { NumberAnimation { duration: card.motion ? 260 : 0; easing.type: Easing.InOutCubic } }
    }
    Column {
        id: labels
        objectName: "labels"
        width: parent.width
        y: Math.round((64 - height) / 2)
        spacing: 2
        opacity: card.talking ? 0 : 1
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: card.motion ? 180 : 0 } }
        Label {
            id: title
            label: "track"
            width: (card.sounding ? 160 : 188) - card.indent - 12 * (card.terminal && card.effect) - 26 * card.hearted
            text: card.media.title || card.media.desktop || "HUM"
            font { family: card.face; pixelSize: 14; weight: Font.DemiBold }
        }
        Label {
            id: artist
            label: "artist"
            hold: title.busy
            motion: card.motion && card.opacity > 0 && !card.typing && !card.errorText && !card.hint
            text: card.errorText || card.hint || card.media.artist || (card.media.title ? card.media.desktop : "")
                  || (card.media.desktop ? (card.media.playing ? qsTr("Playing") : qsTr("Paused")) : qsTr("No player"))
            opacity: card.errorText || card.hint ? 1 : 0.74
            font { family: card.face; pixelSize: 12 }
        }
    }
    Loader {
        active: card.soul && card.effect
        visible: labels.visible
        opacity: labels.opacity
        x: title.x - 18
        y: labels.y + title.y + (title.height - height) / 2
        sourceComponent: Canvas {
            objectName: "soul"
            width: 14; height: 12
            readonly property color tone: card.accent
            onToneChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                Scenes.sceneHeart(ctx, String(tone), 2)
            }
            scale: 1 + 0.35 * card.pulse
        }
    }
    Rectangle { // The cursor of the terminal, after the last letter.
        id: cursor
        objectName: "cursor"
        property bool lit: true
        readonly property Item line: title.busy ? title : artist
        visible: card.terminal && card.effect && labels.visible && lit
        opacity: labels.opacity
        x: line.x + (line as MorphText).typedWidth + 2
        y: labels.y + line.y + 2
        width: 7; height: line.height - 4
        color: card.ink
        Timer {
            interval: 530; repeat: true
            running: card.terminal && card.effect && card.live
            onTriggered: cursor.lit = !cursor.lit
            onRunningChanged: cursor.lit = true
        }
    }
    AbstractButton {
        id: love
        objectName: "heart"
        readonly property bool on: card.like.on === true
        visible: card.hearted
        x: title.x + title.shownWidth + 3
        y: labels.y + title.y + (title.height - height) / 2
        width: 24; height: 24
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        text: on ? qsTr("Remove from Liked Songs") : qsTr("Add to Liked Songs")
        Accessible.name: text
        Accessible.checkable: true
        Accessible.checked: on
        onClicked: backend.library.ask("like")
        onPressAndHold: backend.library.ask("pick")
        // First what a click does, then the less obvious.
        property bool patient: false
        readonly property string tip: patient ? qsTr("Hold: add to a playlist") : text
        onHoveredChanged: patient = false
        Timer { interval: 1600; running: love.hovered; onTriggered: love.patient = true }
        opacity: down ? 0.6 : 1
        background: null
        contentItem: Item {
            Shape {
                anchors.centerIn: parent
                width: 20; height: 20
                scale: love.hovered ? 0.92 : 0.8
                Behavior on scale { NumberAnimation { duration: card.motion ? 120 : 0 } }
                antialiasing: true
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    fillColor: love.on ? card.accent : "transparent"
                    strokeColor: love.on ? card.accent : card.ink
                    strokeWidth: 1.8
                    joinStyle: ShapePath.RoundJoin
                    PathSvg { path: "M10 17C4.5 13 2 10.2 2 7A4.1 4.1 0 0 1 10 5.2A4.1 4.1 0 0 1 18 7C18 10.2 15.5 13 10 17Z" }
                }
            }
        }
    }
    SpeechWave {
        objectName: "speech"
        anchors.left: parent.left
        anchors.leftMargin: 66
        y: 10
        width: 237; height: 44
        tone: card.accent; ink: card.ink
        live: card.live && card.talking
        heard: card.sounding
        level: card.frame.level || 0
        opacity: card.talking ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: card.motion ? 180 : 0 } }
    }
    Row {
        objectName: "spectrum"
        anchors.right: parent.right
        anchors.rightMargin: 17
        y: 14
        height: 36
        spacing: 3
        opacity: card.sounding && !card.talking ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: card.motion ? 200 : 0 } }
        Repeater {
            model: 12
            Rectangle {
                required property int index
                width: 3
                readonly property real strength: Math.min(1, Math.max(0, (card.frame.bars || [])[index] || 0))
                // Soft gain keeps the tallest bars responsive instead of clipping them.
                height: 3 + 32 * (1 - Math.pow(1 - strength, (card.cfg.sensitivity || 175) / 100))
                y: (36 - height) / 2
                radius: card.look ? 0 : 1.5
                color: card.soul ? card.ink : card.accent
                opacity: card.drawn ? 0 : 1
                Behavior on height { NumberAnimation { duration: card.motion ? 34 : 0 } }
            }
        }
    }
    Loader {
        active: card.drawn
        anchors.right: parent.right
        anchors.rightMargin: 15
        y: 14
        opacity: card.sounding && !card.talking ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: card.motion ? 200 : 0 } }
        sourceComponent: Canvas {
            id: drawing
            objectName: "drawing"
            width: 72; height: 36
            property var memory: ({})
            property real due: 0
            property int steps: 0
            readonly property string scene: card.scene
            onSceneChanged: memory = {}
            FrameAnimation {
                running: card.live && drawing.visible
                onTriggered: {
                    drawing.due += Math.min(0.1, frameTime)
                    if (drawing.due < 1 / 30) return
                    drawing.due %= 1 / 30
                    ++drawing.steps
                    const gain = (card.cfg.sensitivity || 175) / 100
                    Scenes.sceneStep(drawing.scene, drawing.memory, (card.frame.bars || []).map(bar => 1 - Math.pow(1 - Math.min(1, Math.max(0, bar)), gain)))
                    drawing.requestPaint()
                }
            }
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                Scenes.scenePaint(scene, memory, ctx, card.tone)
            }
        }
    }
}
