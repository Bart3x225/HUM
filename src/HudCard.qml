pragma ComponentBehavior: Bound
import QtQuick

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
    readonly property bool motion: cfg.motion !== false
    readonly property real pulse: motion ? Math.min(1, Math.max(0, frame.pulse || 0)) : 0
    readonly property bool manual: cfg.palette === "manual"
    readonly property bool cover: cfg.palette === "cover" && !!art.tint
    readonly property bool glass: cfg.style === "glass"
    readonly property real curve: cfg.style === "sharp" ? 0 : cfg.style === "modern" ? 11
                                : cfg.style === "custom" ? cfg.radius : glass ? 30 : 23
    readonly property color ink: manual ? cfg.fg : cover ? "white" : theme.foreground
    readonly property color base: manual ? cfg.bg : cover ? Qt.tint(art.tint, "#b4000000") : theme.background
    readonly property color accent: manual ? cfg.accent : cover ? Qt.tint(art.tint, "#77ffffff") : theme.accent
    readonly property bool hasArt: !!art.image
    LayoutMirroring.enabled: Qt.locale(translator.language).textDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    Repeater {
        model: card.cfg.glow === false ? 0 : 6
        Rectangle {
            required property int index
            anchors.fill: parent
            anchors.margins: -1.2 * (index + 1)
            radius: card.curve ? card.curve - anchors.margins : 0
            color: card.accent
            opacity: (0.014 + 0.04 * card.pulse) * (1 - index / 6)
            Behavior on opacity { NumberAnimation { duration: card.motion ? 33 : 0 } }
        }
    }
    Rectangle {
        objectName: "surface"
        anchors.fill: parent
        radius: card.curve
        color: card.base
        opacity: card.glass ? 0.8 : (card.cfg.opacity || 95) / 100
        border.color: Qt.alpha(card.ink, card.glass ? 0.34 : 0.12)
        Behavior on color { ColorAnimation { duration: card.motion ? 270 : 0 } }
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
        Image {
            id: sourceImage
            visible: false
            cache: false
            source: card.art.image || ""
        }
        // Crop once per cover, not on spectrum frames. Canvas also works on Qt's software renderer.
        Canvas {
            id: coverImage
            objectName: "artwork"
            anchors.fill: parent
            visible: card.hasArt
            property url loaded
            function updateImage() {
                if (loaded.toString()) unloadImage(loaded)
                loaded = sourceImage.source
                if (loaded.toString()) loadImage(loaded)
                requestPaint()
            }
            onImageLoaded: requestPaint()
            Connections {
                target: sourceImage
                function onSourceChanged() { coverImage.updateImage() }
            }
            Component.onCompleted: updateImage()
            property real corner: Math.min(14, card.curve * 0.58)
            onCornerChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                if (!visible || !isImageLoaded(loaded)) return
                ctx.beginPath()
                ctx.roundedRect(0, 0, width, height, corner, corner)
                ctx.clip()
                const w = sourceImage.sourceSize.width
                const h = sourceImage.sourceSize.height
                const side = Math.min(w, h)
                ctx.drawImage(loaded, (w-side)/2, (h-side)/2, side, side, 0, 0, width, height)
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
    Column {
        anchors.left: parent.left
        anchors.leftMargin: 66
        width: 160
        y: Math.round((64 - height) / 2)
        spacing: 2
        Text {
            objectName: "track"
            horizontalAlignment: Text.AlignLeft
            width: parent.width
            text: card.media.title || card.media.desktop || qsTr("System audio")
            maximumLineCount: 1
            elide: Text.ElideRight
            textFormat: Text.PlainText
            color: card.ink
            font { family: "Noto Sans"; pixelSize: 14; weight: Font.DemiBold }
        }
        Text {
            objectName: "artist"
            horizontalAlignment: Text.AlignLeft
            width: parent.width
            text: card.errorText || card.hint || card.media.artist || (card.media.title ? card.media.desktop : "")
                  || (card.media.desktop ? (card.media.playing ? qsTr("Playing") : qsTr("Paused")) : qsTr("No player"))
            maximumLineCount: 1
            elide: Text.ElideRight
            textFormat: Text.PlainText
            color: card.ink
            opacity: card.errorText || card.hint ? 1 : 0.74
            font { family: "Noto Sans"; pixelSize: 12 }
        }
    }
    Row {
        objectName: "spectrum"
        anchors.right: parent.right
        anchors.rightMargin: 17
        y: 14
        height: 36
        spacing: 3
        Repeater {
            model: 12
            Rectangle {
                required property int index
                width: 3
                readonly property real strength: Math.min(1, Math.max(0, (card.frame.bars || [])[index] || 0))
                // Soft gain keeps the tallest bars responsive instead of clipping them.
                height: 3 + 32 * (1 - Math.pow(1 - strength, (card.cfg.sensitivity || 150) / 100))
                y: (36 - height) / 2
                radius: 1.5
                color: card.accent
                Behavior on height { NumberAnimation { duration: card.motion ? 34 : 0 } }
            }
        }
    }
}
