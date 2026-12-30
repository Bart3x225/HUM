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
    readonly property string percent: {
        const locale = Qt.locale(translator.language)
        return Math.round(hud.media.volume * 100).toLocaleString(locale, "f", 0) + "%"
    }
    width: 320
    height: 74
    onEnabledChanged: if (!enabled) hinted = null

    component Key: AbstractButton {
        id: key
        required property string cmd
        required property string path
        property bool solid: false
        readonly property bool primary: cmd === "play"
        readonly property color pigment: primary && enabled
            ? (controls.hud.accent.hslLightness > 0.56 ? "#111116" : "white") : controls.hud.ink
        objectName: cmd
        width: 42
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
                color: key.primary && key.enabled ? controls.hud.accent
                     : Qt.alpha(controls.hud.ink, key.hovered ? 0.13 : key.primary ? 0.14 : 0)
                scale: key.down ? 0.91 : key.hovered && key.enabled ? 1.06 : 1
                Behavior on scale { NumberAnimation { duration: controls.hud.motion ? 90 : 0 } }
            }
        }
        contentItem: Item {
            Shape {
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
            solid: true; path: "M3 4H5.5V16H3Z M6 10L16 3.5V16.5Z"
        }
        Key {
            cmd: "play"; enabled: !!controls.hud.media.play
            text: controls.hud.media.playing ? qsTr("Pause") : qsTr("Play")
            solid: true
            path: controls.hud.media.playing ? "M4.5 3.5H8.5V16.5H4.5Z M11.5 3.5H15.5V16.5H11.5Z"
                                            : "M5.5 2.5L17.5 10L5.5 17.5Z"
        }
        Key {
            cmd: "next"; text: qsTr("Next"); enabled: !!controls.hud.media.next
            solid: true; path: "M14.5 4H17V16H14.5Z M14 10L4 3.5V16.5Z"
        }
    }
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        y: 9; width: 1; height: 18
        color: Qt.alpha(controls.hud.ink, 0.16)
    }
    Row {
        anchors.right: parent.right
        anchors.rightMargin: 20
        Key {
            cmd: "screen"; text: qsTr("Next screen")
            path: "M4 3H16Q18 3 18 5V12Q18 14 16 14H4Q2 14 2 12V5Q2 3 4 3Z M10 14V17 M6.5 17H13.5"
        }
        Key {
            cmd: "settings"; text: qsTr("Settings")
            path: "M3 6H5 M10 6H17 M3 14H10 M15 14H17 M5 6A2.5 2.5 0 1 0 10 6A2.5 2.5 0 1 0 5 6 M10 14A2.5 2.5 0 1 0 15 14A2.5 2.5 0 1 0 10 14"
        }
        Key { cmd: "safe"; text: qsTr("Safe mode"); path: "M4 12.5L10 6.5L16 12.5" }
    }

    component Volume: Rectangle {
        id: group
        required property bool player
        readonly property string label: player ? qsTr("Player") : qsTr("System mix")
        y: 42
        width: 142
        height: 30
        color: Qt.alpha(controls.hud.ink, 0.065)
        radius: Math.min(15, controls.hud.curve)
        Key {
            width: 30; height: 30
            anchors.left: parent.left
            cmd: group.player ? "quieter" : "sys-"
            text: qsTr("Lower %1 volume").arg(group.label)
            path: "M5 10H15"
        }
        Text {
            anchors.centerIn: parent
            width: 84
            text: group.player && controls.volumeAvailable ? group.label + "  " + controls.percent : group.label
            horizontalAlignment: Text.AlignHCenter
            font { family: "Noto Sans"; pixelSize: 11; weight: Font.Medium }
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 9
            elide: Text.ElideRight
            color: controls.hud.ink
            opacity: group.enabled ? 0.9 : 0.45
        }
        Key {
            width: 30; height: 30
            anchors.right: parent.right
            cmd: group.player ? "louder" : "sys+"
            text: qsTr("Raise %1 volume").arg(group.label)
            path: "M5 10H15 M10 5V15"
        }
    }
    Volume {
        anchors.left: parent.left
        anchors.leftMargin: 12
        player: true
        enabled: controls.volumeAvailable
    }
    Volume {
        anchors.right: parent.right
        anchors.rightMargin: 12
        player: false
    }
}
