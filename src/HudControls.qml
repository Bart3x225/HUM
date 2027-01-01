pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes

Item {
    id: controls
    required property HudCard hud
    property AbstractButton hinted
    readonly property string hint: hinted && hinted.enabled ? hinted.text : ""
    readonly property bool volumeAvailable: hud.media.volume >= 0
    readonly property real lengthUs: hud.media.length || 0
    readonly property real positionUs: backend.s.position ?? -1
    // A seventh button fits when all of them move closer.
    readonly property bool spotify: !!backend.s.spotify?.connected || !!backend.s.browse
    readonly property bool adjusting: scrub.active || volume.active
    function clock(us: real): string {
        if (us < 0 || !lengthUs) return "–:––"
        const sec = Math.floor(us / 1000000)
        return Math.floor(sec / 60) + ":" + String(sec % 60).padStart(2, "0")
    }
    width: 320
    height: 74
    onEnabledChanged: if (!enabled) hinted = null

    component Icon: Shape {
        antialiasing: true
        preferredRendererType: Shape.CurveRenderer
    }
    component Key: AbstractButton {
        id: key
        required property string cmd
        required property string path
        property bool solid: false
        property bool highlighted: false
        readonly property bool primary: cmd === "play"
        readonly property color pigment: primary && enabled
            ? (controls.hud.accent.hslLightness > 0.56 ? "#111116" : "white") : controls.hud.ink
        objectName: cmd
        width: controls.spotify ? 36 : 42
        height: 36
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        opacity: !enabled ? 0.32 : down ? 0.65 : 1
        Accessible.name: text
        onClicked: backend.command(cmd)
        onHoveredChanged: if (!hovered && controls.hinted === key) controls.hinted = null
        Timer {
            interval: 350
            running: key.hovered && key.enabled
            onTriggered: controls.hinted = key
        }
        background: Item {
            Rectangle {
                anchors.centerIn: parent
                width: key.primary ? 34 : key.height
                height: width
                radius: width / 2
                color: key.highlighted ? Qt.alpha(controls.hud.ink, key.hovered ? 0.30 : 0.20)
                     : key.primary && key.enabled ? controls.hud.accent
                     : Qt.alpha(controls.hud.ink, key.hovered ? 0.13 : key.primary ? 0.14 : 0)
                scale: key.down ? 0.91 : key.hovered && key.enabled ? 1.06 : 1
                Behavior on scale { NumberAnimation { duration: controls.hud.motion ? 90 : 0 } }
            }
        }
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                width: 20; height: 20
                ShapePath {
                    fillColor: key.solid ? key.pigment : "transparent"
                    strokeColor: key.solid ? "transparent" : key.pigment
                    strokeWidth: 1.7
                    capStyle: ShapePath.RoundCap
                    joinStyle: ShapePath.RoundJoin
                    PathSvg { path: key.path }
                }
            }
        }
    }
    Row {
        anchors.left: parent.left
        anchors.leftMargin: 20
        Key {
            cmd: "prev"; text: qsTr("Previous"); enabled: !!controls.hud.media.prev
            solid: true
            path: "M3 5.2Q3 3.8 4.4 3.8Q5.8 3.8 5.8 5.2V14.8Q5.8 16.2 4.4 16.2Q3 16.2 3 14.8Z "
                + "M7.4 11.2Q5.5 10 7.4 8.8L15 4Q17 2.8 17 5.2V14.8Q17 17.2 15 16Z"
        }
        Key {
            cmd: "play"; enabled: !!controls.hud.media.play
            text: controls.hud.media.playing ? qsTr("Pause") : qsTr("Play")
            solid: true
            path: controls.hud.media.playing
                ? "M4.5 5Q4.5 3.5 6 3.5H7Q8.5 3.5 8.5 5V15Q8.5 16.5 7 16.5H6Q4.5 16.5 4.5 15Z "
                  + "M11.5 5Q11.5 3.5 13 3.5H14Q15.5 3.5 15.5 5V15Q15.5 16.5 14 16.5H13Q11.5 16.5 11.5 15Z"
                : "M5.5 4.9Q5.5 2.1 7.9 3.5L16.3 8.5Q18.8 10 16.3 11.5L7.9 16.5Q5.5 17.9 5.5 15.1Z"
        }
        Key {
            cmd: "next"; text: qsTr("Next"); enabled: !!controls.hud.media.next
            solid: true
            path: "M17 5.2Q17 3.8 15.6 3.8Q14.2 3.8 14.2 5.2V14.8Q14.2 16.2 15.6 16.2Q17 16.2 17 14.8Z "
                + "M12.6 11.2Q14.5 10 12.6 8.8L5 4Q3 2.8 3 5.2V14.8Q3 17.2 5 16Z"
        }
    }
    Rectangle {
        x: controls.LayoutMirroring.enabled ? 320 - at : at
        readonly property int at: controls.spotify ? 142 : 160
        y: 9; width: 1; height: 18
        color: Qt.alpha(controls.hud.ink, 0.16)
    }
    Row {
        anchors.right: parent.right
        anchors.rightMargin: 20
        Key {
            cmd: "browse"; text: qsTr("Playlists")
            visible: controls.spotify
            highlighted: !!backend.s.browse
            Accessible.checkable: true
            Accessible.checked: highlighted
            path: "M3 5H13 M3 9.5H13 M3 14H8 M16 8V15 M16 8L18 9 M16 15A2 2 0 1 1 12 15A2 2 0 1 1 16 15"
        }
        Key {
            cmd: "screen"; text: qsTr("Next screen")
            path: "M4 3H16Q18 3 18 5V12Q18 14 16 14H4Q2 14 2 12V5Q2 3 4 3Z M10 14V17 M6.5 17H13.5"
        }
        Key {
            cmd: "settings"; text: qsTr("Settings")
            path: "M3 6H5 M10 6H17 M3 14H10 M15 14H17 M5 6A2.5 2.5 0 1 0 10 6A2.5 2.5 0 1 0 5 6 M10 14A2.5 2.5 0 1 0 15 14A2.5 2.5 0 1 0 10 14"
        }
        Key {
            cmd: "toggleSafe"; objectName: "safe"
            highlighted: !!backend.s.safe
            Accessible.checkable: true
            Accessible.checked: highlighted
            text: highlighted ? qsTr("Turn off safe mode") : qsTr("Safe mode")
            path: highlighted ? "M10 2 L17 5 V9 Q17 15 10 18 Q3 15 3 9 V5 Z M7 10 L9 12 L13 8"
                              : "M4 12.5L10 6.5L16 12.5"
        }
    }

    component Rail: Item {
        id: rail
        required property string command
        required property string label
        required property real current
        readonly property bool active: touch.pressed
        readonly property real ratio: active ? localValue : Math.min(1, Math.max(0, current))
        property real localValue: 0
        property string source: ""
        property string track: ""
        objectName: command
        height: 21
        anchors.horizontalCenter: parent.horizontalCenter
        width: 194
        Accessible.name: label
        Accessible.role: Accessible.Slider
        function submit() {
            if (enabled && source === (controls.hud.media.id || "") && track === (controls.hud.media.track || ""))
                backend.adjust(command, localValue)
        }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width; height: 4; radius: 2
            color: Qt.alpha(controls.hud.ink, 0.18)
            Rectangle {
                anchors.left: parent.left
                width: parent.width * rail.ratio; height: parent.height; radius: 2
                color: controls.hud.accent
            }
            Rectangle {
                visible: rail.enabled
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                anchors.leftMargin: parent.width * rail.ratio - width / 2
                width: rail.active || touch.containsMouse ? 11 : 8; height: width; radius: width / 2
                color: controls.hud.ink
            }
        }
        Timer {
            id: flush
            interval: 70
            onTriggered: if (touch.pressed) rail.submit()
        }
        MouseArea {
            id: touch
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            cursorShape: Qt.PointingHandCursor
            function updateValue(mx: real) {
                const ratio = Math.min(1, Math.max(0, mx / width))
                rail.localValue = rail.LayoutMirroring.enabled ? 1 - ratio : ratio
            }
            onPressed: mouse => {
                rail.source = controls.hud.media.id || ""
                rail.track = controls.hud.media.track || ""
                updateValue(mouse.x)
            }
            onPositionChanged: mouse => {
                if (!pressed) return
                updateValue(mouse.x)
                if (rail.command === "volume" && !flush.running) flush.start()
            }
            onReleased: mouse => { flush.stop(); updateValue(mouse.x); rail.submit() }
            onCanceled: flush.stop()
        }
    }
    component Stamp: Text {
        width: 47; height: 21
        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        font { family: controls.hud.face; pixelSize: 11; weight: Font.Medium }
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 8
        color: controls.hud.ink; opacity: 0.84
    }
    Rail {
        id: scrub; y: 33
        command: "position"; label: qsTr("Track position")
        enabled: !!controls.hud.media.canSeek && controls.lengthUs > 0
        current: controls.lengthUs ? controls.positionUs / controls.lengthUs : 0
    }
    Stamp {
        objectName: "elapsed"; anchors.left: parent.left; anchors.leftMargin: 8; y: scrub.y
        text: controls.clock(scrub.active ? scrub.ratio * controls.lengthUs : Math.min(controls.lengthUs, controls.positionUs))
    }
    Stamp {
        objectName: "duration"; anchors.right: parent.right; anchors.rightMargin: 8; y: scrub.y
        text: controls.clock(controls.lengthUs)
    }
    Rail {
        id: volume; y: 54
        command: "volume"; label: qsTr("Player volume")
        enabled: controls.volumeAvailable
        current: controls.volumeAvailable ? controls.hud.media.volume : 0
    }
    Icon {
        anchors.left: parent.left; anchors.leftMargin: 23; y: 57
        width: 16; height: 16; opacity: controls.volumeAvailable ? 0.88 : 0.4
        ShapePath {
            fillColor: "transparent"; strokeColor: controls.hud.ink; strokeWidth: 1.4
            capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
            PathSvg { path: "M1 6H4L8 3V13L4 10H1Z M11 6Q13 8 11 10 M13 4Q17 8 13 12" }
        }
    }
    Stamp {
        anchors.right: parent.right; anchors.rightMargin: 8; y: volume.y
        text: controls.volumeAvailable ? Math.round(volume.ratio * 100) + "%" : "—"
    }
}
